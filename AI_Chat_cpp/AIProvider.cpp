// 网络层实现：把完整对话历史 POST 到 OpenAI 兼容的 chat/completions 接口，按 SSE 流式取回增量文字。
// 调用关系：由 ChatController 创建，配置和消息都来自它的转发；结果通过 chunkReceived / finished /
//           errorOccurred 三个信号回到 ChatController，MainWindow 不直接接触本类。
// 实现要点：readyRead 里先累积到缓冲区，再按空行切出完整 SSE 事件，逐行解析 "data: " 后的 JSON；
//           send 前先 cancel 旧请求；成功、失败、主动中止都只由 onReplyFinished 统一释放并发 finished。
#include "AIProvider.h"

#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QJsonDocument>
#include <QJsonArray>
#include <QUrl>

// parent 用于挂进 Qt 对象树；m_net 也以 this 为父对象，
// 因此本对象析构时网络管理器随之释放，不需要手动 delete。
AIProvider::AIProvider(QObject *parent)
    : QObject(parent), m_net(new QNetworkAccessManager(this))
{
}

// 析构前先 cancel()：若还有请求在途，避免它的回调在对象销毁后继续访问成员。
AIProvider::~AIProvider()
{
    cancel();
}

// 配置由 MainWindow 在启动时和关闭设置窗口后经 ChatController 透传进来，本层只保存、不校验。
void AIProvider::setApiKey(const QString &key)   { m_apiKey = key; }
void AIProvider::setApiUrl(const QString &url)   { m_apiUrl = url; }
void AIProvider::setModel(const QString &model)  { m_model  = model; }

// 发出一次完整对话。进入时先取消上一次未完成的请求，保证同一时刻只有一个在途 reply。
void AIProvider::send(const QList<QJsonObject> &messages)
{
    // 上一次请求可能还在流式返回中（例如用户连发两条），先中止再发新的。
    cancel();

    // 请求体三字段：model 选模型，stream 固定 true 让服务端按 SSE 逐段返回，
    // messages 是完整历史（system 置顶、去 timestamp 由 ChatController 组装好）。
    QJsonObject root;
    root["model"]  = m_model;
    root["stream"] = true;

    // API 的 messages 是 JSON 数组，QList 不能直接序列化，逐项拷进 QJsonArray。
    QJsonArray arr;
    for (const QJsonObject &m : messages) {
        arr.append(m);
    }
    // 整段历史一起发过去，模型才能延续上下文。
    root["messages"] = arr;

    // 序列化成 UTF-8 JSON 字节，作为 POST body。
    QJsonDocument doc(root);

    // URL 为空时请求会失败并走 errorOccurred，这里不做前置校验。
    QNetworkRequest req{QUrl(m_apiUrl)};

    // 声明 body 是 JSON，缺了它部分服务端会直接拒绝。
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    // OpenAI 兼容接口用 "Bearer <key>" 鉴权；HTTP 头是字节流，所以 key 要 toUtf8()。
    req.setRawHeader("Authorization", "Bearer " + m_apiKey.toUtf8());

    // 清掉上一次残留的粘包数据，避免旧数据混进新请求的解析。
    m_buffer.clear();

    // post() 是异步的：立刻返回 reply 句柄，网络收发由事件循环驱动，不阻塞界面。
    m_reply = m_net->post(req, doc.toJson());

    // 数据分多次到达，每次有增量都会触发 readyRead。
    connect(m_reply, &QNetworkReply::readyRead,
            this, &AIProvider::onReadyRead);

    // 成功、失败、abort 都会触发 finished，统一在 onReplyFinished 收尾。
    connect(m_reply, &QNetworkReply::finished,
            this, &AIProvider::onReplyFinished);
}

// 中止在途请求。切换会话、清空历史、关闭窗口、对象析构前都靠它停掉流式输出。
void AIProvider::cancel()
{
    if (m_reply) {
        // abort() 中断传输；之后用 deleteLater 让对象在事件循环空闲时销毁，
        // 不能立即 delete，否则可能正在信号处理中销毁 sender。
        m_reply->abort();
        m_reply->deleteLater();
        // 先置空，此后迟到的 finished 会在 onReplyFinished 开头的判空处直接返回，不会重复收尾。
        m_reply = nullptr;
    }
}

// 解析流式数据。一次 readyRead 只保证"有数据"，不保证是一个完整 SSE 事件，
// 所以先累积到 m_buffer，再按事件分隔符（空行）逐块切分。
void AIProvider::onReadyRead()
{
    if (!m_reply) return;

    // 追加本次到达的字节；不同服务端/代理可能用 \r\n，统一成 \n 便于查找空行。
    m_buffer.append(m_reply->readAll());
    m_buffer.replace("\r\n", "\n");

    // 循环取出所有已完整的事件；剩下的半截留在缓冲区，等下一次 readyRead。
    while (true) {
        int idx = m_buffer.indexOf("\n\n");
        if (idx < 0) break;

        // 事件体：从缓冲区头部到第一个空行之前。
        QByteArray event = m_buffer.left(idx);

        // 把已消费的"事件 + 两个换行"从缓冲区移除。
        m_buffer.remove(0, idx + 2);

        // 一个事件可能带多行 data:（如多行 JSON），逐行处理；注释行等非 data 行跳过。
        for (const QByteArray &line : event.split('\n')) {
            if (!line.startsWith("data: ")) continue;

            // 去掉 "data: " 前缀（6 个字节）和首尾空白，剩下的是 JSON。
            QByteArray data = line.mid(6).trimmed();

            // [DONE] 表示服务端流结束；但清理 m_reply、发 finished 统一交给 onReplyFinished，
            // 这里只停止本次解析。
            if (data == "[DONE]") {
                return;
            }

            // 解析失败得到空对象，下面的 choices 判空会自然跳过这一行。
            QJsonDocument d = QJsonDocument::fromJson(data);
            QJsonObject obj = d.object();

            // 兼容格式：choices 是候选列表，流式通常只有一个。
            QJsonArray choices = obj["choices"].toArray();
            if (choices.isEmpty()) continue;

            // delta 是本段"增量"而不是完整回复，流式正文全靠它拼接。
            QJsonObject delta = choices[0].toObject()["delta"].toObject();

            // 有些块只带 role / finish_reason 而没有 content，必须过滤；
            // content 也可能是空串（心跳），同样不发信号。
            if (delta.contains("content")) {
                QString chunk = delta["content"].toString();

                if (!chunk.isEmpty()) {
                    emit chunkReceived(chunk);
                }
            }
        }
    }
}

// 请求结束统一入口：成功、HTTP 错误、超时、主动 abort 都会走到这里。
// 顺序是先报错误、再释放 reply，最后才广播 finished，保证下游收到 finished 时内部状态已干净。
void AIProvider::onReplyFinished()
{
    // cancel() 已把 m_reply 置空时，迟到的 finished 直接忽略，避免重复释放和重复收尾。
    if (!m_reply) return;

    // 网络层错误（含 4xx/5xx）都通过 errorString() 原文交给界面显示。
    if (m_reply->error() != QNetworkReply::NoError) {
        emit errorOccurred(m_reply->errorString());
    }

    // 交给事件循环销毁，之后本对象还可能继续发新请求。
    m_reply->deleteLater();
    m_reply = nullptr;

    // 无论成败都发一次，ChatController 在这里落库已收到的内容并通知界面结束。
    emit finished();
}
