//把完整对话历史 POST 到 OpenAI 兼容的 chat/completions 接口，按 SSE 流式取回增量文字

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

// 析构前先 cancel()：若还有请求在途，避免它的回调在对象销毁后继续错误地访问成员。
AIProvider::~AIProvider()
{
    cancel();
}

//根据ChatController.cpp发来的数据设置后台的三个数据，aiapikey、apiurl和model
void AIProvider::setApiKey(const QString &key)   { m_apiKey = key; }
void AIProvider::setApiUrl(const QString &url)   { m_apiUrl = url; }
void AIProvider::setModel(const QString &model)  { m_model  = model; }

//发出一次完整对话。进入时先取消上一次未完成的请求，保证同一时刻只有一个在途回复 reply
void AIProvider::send(const QList<QJsonObject> &messages)
{
    //上一次请求可能还在流式返回中（例如用户连发两条），先中止再发新的
    cancel();

    //创建一个 QJsonObject，命名为root，把模型名字放进去，JSON格式存东西
    //同时把 stream 设为 true，告诉AI供应商的服务器，要流式输出
    QJsonObject root;
    root["model"]  = m_model;
    root["stream"] = true;

    // API 的 messages 是 JSON 数组，QList 不能直接序列化，逐项拷进 QJsonArray
    //创建一个QJsonrray，命名为arr，JSON数组形式存聊天记录
    QJsonArray arr;
    for (const QJsonObject &m : messages) {
        arr.append(m);
    }
    // 把arr存的整段历史放进root
    root["messages"] = arr;

    // 把root序列化成 UTF-8 JSON 字节来发送
    QJsonDocument doc(root);

    // 创建请求对象req，写明接收地址
    QNetworkRequest req{QUrl(m_apiUrl)};

    // 声明是 JSON，缺了它部分服务端会直接拒绝
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    //Authorization为html标准标头，表示进行apikey身份验证鉴权
    //Bearer是OpenAI 规定的固定格式
    //把apikey转成 UTF-8 编码的字节数组
    req.setRawHeader("Authorization", "Bearer " + m_apiKey.toUtf8());

    // 清掉上一次残留的粘包数据，避免旧数据混进新请求的解析。
    m_buffer.clear();

    // m_net拿着之前准备好的req和包裹doc.toJson()，正式向服务器发送了一个 POST 请求
    //服务器会先返回一个空的QNetworkReply 对象，给到m_reply，数据会不断传输到这里
    m_reply = m_net->post(req, doc.toJson());

    // 数据分多次到达，每次有增量都会触发 readyRead
    connect(m_reply, &QNetworkReply::readyRead,
            this, &AIProvider::onReadyRead);

    // 成功、失败、abort中断都会触发 finished，统一在 onReplyFinished 收尾
    connect(m_reply, &QNetworkReply::finished,
            this, &AIProvider::onReplyFinished);
}

// 中止在途请求，切换会话、清空历史、关闭窗口、对象析构前都靠它停掉流式输出
void AIProvider::cancel()
{
    //调用时候用m_reply看是否在传输，如果没有就什么也不用做
    if (m_reply) {
        //abort()中断传输，之后用 deleteLater 让对象在事件循环空闲时销毁
        //直接delete可能在某些时刻导致某些错误，用deleteLater更保险
        m_reply->abort();
        m_reply->deleteLater();
        //置空m_reply
        m_reply = nullptr;
    }
}

// 解析流式数据，一次 readyRead 只保证"有数据"
// 所以先累积到 m_buffer，再按事件分隔符（空行）逐块切分
void AIProvider::onReadyRead()
{
    //判断是否在接受回复
    if (!m_reply) return;

    //读出来本次到达的字节，塞进m_buffer
    //不同服务端/代理可能用 \r\n，统一成 \n 便于查找空行
    m_buffer.append(m_reply->readAll());
    m_buffer.replace("\r\n", "\n");

    // 循环取出所有已完整的事件；剩下的半截留在缓冲区，等下一次 readyRead。
    while (true) {
        //在m_buffer里找\n\n，没找到就是数据还没传完，break，等下一波网络数据
        int idx = m_buffer.indexOf("\n\n");
        if (idx < 0) break;

        //事件体，从m_buffer头部切出一部分完整数据包（用\n\n分割）
        QByteArray event = m_buffer.left(idx);

        //移除掉切除的部分和分割用的\n\n
        m_buffer.remove(0, idx + 2);

        //用\n切分event
        for (const QByteArray &line : event.split('\n')) {
            //如果这一行不是以 data: 开头的，直接跳过
            //AI 服务器发的流式数据，必须符合 SSE（Server-Sent Events） 的协议标准
            if (!line.startsWith("data: ")) continue;

            // 去掉 "data: " 前缀（6 个字节）和首尾空白，剩下的是 JSON
            QByteArray data = line.mid(6).trimmed();

            // [DONE] 表示服务端流结束；但清理 m_reply、发 finished 统一交给 onReplyFinished
            // 这里只停止本次解析
            if (data == "[DONE]") {
                return;
            }

            //转化为JSON格式，然后提取出最外层的大括号 {}
            QJsonDocument d = QJsonDocument::fromJson(data);
            QJsonObject obj = d.object();

            //AI 接口的标准格式规定，回答都放在 choices里
            //把它提取成数组。如果数组是空的，直接跳过，看下一条
            QJsonArray choices = obj["choices"].toArray();
            if (choices.isEmpty()) continue;

            //取 choices 的第 0 个元素，通常流式输出只有一个
            QJsonObject delta = choices[0].toObject()["delta"].toObject();

            // 有些块只带 role / finish_reason 而没有 content，必须过滤
            if (delta.contains("content")) {
                QString chunk = delta["content"].toString();

            // content 也可能是空串（心跳），同样不发信号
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

    //只要状态不是 NoError，就把错误原因转成文字（errorString()，通过 emit errorOccurred，通知界面弹出一个错误提示框
    if (m_reply->error() != QNetworkReply::NoError) {
        emit errorOccurred(m_reply->errorString());
    }

    // 交给事件循环销毁，之后本对象还可能继续发新请求。
    m_reply->deleteLater();
    m_reply = nullptr;

    // 无论成败都发一次，ChatController 在这里落库已收到的内容并通知界面结束。
    emit finished();
}
