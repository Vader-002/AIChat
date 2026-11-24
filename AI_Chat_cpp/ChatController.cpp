//维护会话列表、活动会话与内存历史，把用户消息和 AI 回复落库，并转发界面信号

#include "ChatController.h"

#include "AIProvider.h"
#include "DatabaseManager.h"

#include <QDateTime>
#include <QUuid>

//构造函数，先接好 AI 回调管线，再从数据库恢复会话
//m_provider 以 this 为父对象，随本对象析构；转发逻辑很短，用 lambda 就地写，省去只为转发的槽函数
ChatController::ChatController(QObject *parent)
    : QObject(parent)
    //new 一个 AIProvider
    , m_provider(new AIProvider(this))
{
    //连接m_provider，当收到chunkReceived流式回复到达时候，发信号执行代码
    connect(m_provider, &AIProvider::chunkReceived,
            this, [this](const QString &chunk) {
                //chunk存进m_pendingAiContent
                m_pendingAiContent += chunk;

                //存进去后发信号
                emit aiChunkReceived(chunk);
            });

    //连接m_provider，当收到finished流式回复结束时候，发信号执行代码
    connect(m_provider, &AIProvider::finished,
            this, [this]() {
                //获取当前正在看的会话activeSession()，流式期间用户可能已切换会话。
                Session *s = activeSession();

                //有会话且确实收到了内容才生成消息；空回复（出错/立即取消）只做收尾
                if (s && !m_pendingAiContent.isEmpty()) {
                    //时间戳沿用发送时刻 m_aiStartedAt，所以 AI 消息与用户消息时间相同，不是回复完成的时刻
                    qint64 ts = m_aiStartedAt;

                    //组装整个ai的回复
                    QJsonObject aiMsg;
                    aiMsg["role"]      = "assistant";
                    aiMsg["content"]   = m_pendingAiContent;
                    aiMsg["timestamp"] = QString::number(ts);

                    //先写内存历史，界面之后的重绘都读内存数据。
                    s->messages.append(aiMsg);

                    //再整体存进数据库，用当前攒好的完整内容写一次，而不是逐块写
                    DatabaseManager::insertMessage(
                        s->id, "assistant", m_pendingAiContent, ts);

                    //只有真的生成了回复才通知界面重绘，出错时界面已经追加了错误行，
                    //这时重绘会按历史重建，把刚显示的错误行抹掉

                    //发送完成型号
                    emit aiMessageFinished();
                }

                //清空累积缓冲，准备下一轮对话
                m_pendingAiContent.clear();

                //0 表示当前没有在途回复。
                m_aiStartedAt = 0;
            });

    //连接m_provider，当收到errorOccurred出现错误时候，发信号提示错误
    connect(m_provider, &AIProvider::errorOccurred,
            this, &ChatController::errorOccurred);

    // 启动时一次性加载全部会话及其消息（当前实现不分页）。
    m_sessions = DatabaseManager::loadAllSessions();

    if (m_sessions.isEmpty()) {
        //空库（首次启动）先建一个默认会话，保证界面永远有可用的会话。
        createSession();
    }
    else {
        //没有持久化"上次激活的是谁"，应用重启后固定选第一个
        m_activeId = m_sessions.first().id;

        //通知界面重建左侧列表、更新当前会话高亮
        emit sessionsChanged();
        emit activeSessionChanged(m_activeId);

        //这里不发 sessionLoaded：本对象构造期间界面还没连接信号，发了也收不到。
        //首屏历史由 MainWindow 构造函数末尾补加载（见 mainwindow.cpp）。
    }
}

// 设置apikey、apiurl和model，交给AIProvider.cpp做
void ChatController::setApiKey(const QString &key)  { m_provider->setApiKey(key); }
void ChatController::setApiUrl(const QString &url)  { m_provider->setApiUrl(url); }
void ChatController::setModel(const QString &model) { m_provider->setModel(model); }

// ---------- 会话管理 ----------

//线性查找会话
Session *ChatController::findSession(const QString &id)
{
    //返回指针便于就地修改
    for (Session &s : m_sessions) if (s.id == id) return &s;
    //找不到返回 nullptr
    return nullptr;
}

//const供只读接口使用的线性查找会话
const Session *ChatController::findSession(const QString &id) const
{
    for (const Session &s : m_sessions) if (s.id == id) return &s;
    return nullptr;
}

//当前活动会话的指针
Session *ChatController::activeSession()
{
    return findSession(m_activeId);
}

//新建会话并立即切换过去，返回新会话 id
QString ChatController::createSession()
{
    Session s;

    //生成一段极长极复杂的UUID，并去掉两端的大括号，作为新建的对话的独一无二的id
    s.id    = QUuid::createUuid().toString(QUuid::WithoutBraces);

    //默认标题按当前会话数 +1 编号；删除过会话后可能与已有标题重名，但不影响按 id 操作。
    //%1是占位，.arg()进行替换，m_sessions.size()是对话数
    s.title = QString("新会话 %1").arg(m_sessions.size() + 1);

    //先加内存再落库，界面刷新列表只读内存，数据库负责重启后的恢复。
    m_sessions.append(s);
    DatabaseManager::insertSession(s);

    //切到新会话，用户新建后立刻就能在它里面发消息（switchSession 会清空聊天区）。
    switchSession(s.id);

    //切换完成后再通知界面重建列表，refreshSessionList 是按 m_activeId 算高亮行的，
    //切换前就发的话高亮会算成旧会话，表现为新建成功后左侧还停在原来那一行。
    emit sessionsChanged();

    return s.id;
}

//切换活动会话：先中止旧会话的在途请求，避免它的流式输出继续混进新会话的界面；
//再更新 id 并把历史推给界面重绘。
void ChatController::switchSession(const QString &id)
{
    //id 不存在、或已经是当前会话时什么都不做，避免重复发信号触发无谓重绘
    if (!findSession(id)) return;
    if (m_activeId == id) return;

    //不 cancel 的话，旧会话在AI服务提供商发来后续的 chunk 会继续往新会话对话区里追加，会出现文字错误
    m_provider->cancel();
    //变更当前聊天的id
    m_activeId = id;

    //通知界面重画
    emit activeSessionChanged(id);

    //sessionMessages() 返回拷贝，界面渲染时改不到内部历史
    emit sessionLoaded(sessionMessages(id));
}

//删除会话，内存和数据库一起删；删空时自动补一个新会话，保证界面永远至少有一个会话
void ChatController::deleteSession(const QString &id)
{
    //找出对应id的m_sessions，然后删掉对应的现在内存中存储的对话
    for (int i = 0; i < m_sessions.size(); ++i) {
        if (m_sessions[i].id == id) {
            m_sessions.removeAt(i);
            break;
        }
    }

    //让DatabaseManager删掉存在硬盘数据库的对话
    DatabaseManager::deleteSession(id);

    //删到列表为空，也就是说没有任何一个对话时 createSession() 创建一个新对话避免对话列表为空
    if (m_sessions.isEmpty()) {
        createSession();
        return;
    }

    //发信号重画界面
    emit sessionsChanged();

    //删掉的正好是活动对话时切到列表第一个，避免 m_activeId 指向已不存在的会话产生错误
    if (m_activeId == id) {
        switchSession(m_sessions.first().id);
    }
}

//重命名对话，只改标题并落库，然后刷新列表
void ChatController::renameSession(const QString &id, const QString &title)
{
    //找到要该的id，没找到就返回
    Session *s = findSession(id);
    if (!s) return;

    //替换标题为更改后标题，如果没填就默认为"未命名"
    s->title = title.isEmpty() ? "未命名" : title;

    //存进数据库
    DatabaseManager::renameSession(id, s->title);

    //发信号重绘界面
    emit sessionsChanged();
}

//读对话的标题
QString ChatController::sessionTitle(const QString &id) const
{
    //调用了 const 版本的 findSession找id
    const Session *s = findSession(id);
    //返回对话标题
    return s ? s->title : QString();
}

//读对话的聊天记录
QList<QJsonObject> ChatController::sessionMessages(const QString &id) const
{
    //调用了 const 版本的 findSession找id
    const Session *s = findSession(id);
    //返回对话的聊天记录
    return s ? s->messages : QList<QJsonObject>();
}

//读当前会话的 system 提示词
QString ChatController::activeSystemPrompt() const
{
    //调用了 const 版本的 findSession找id
    const Session *s = findSession(m_activeId);
    //返回提示词
    return s ? s->systemPrompt : QString();
}

//更新当前会话的 system 提示词并落库，下一次发消息时生效
void ChatController::setActiveSystemPrompt(const QString &prompt)
{
    //获取当前对话
    Session *s = activeSession();
    //为空，直接返回
    if (!s) return;

    //更改提示词
    s->systemPrompt = prompt;

    //数据库更新提示词
    DatabaseManager::updateSystemPrompt(s->id, prompt);
}

// ---------- 对话 ----------

//用户发消息和准备接ai回复
void ChatController::sendUserMessage(const QString &text)
{
    //获取当前对话
    Session *s = activeSession();
    //为空，直接返回
    if (!s) return;


    //获取当前时间
    qint64 now = QDateTime::currentSecsSinceEpoch();

    //用户发的消息具体信息
    //这里复制之后再存进s->messages，避免错误更改
    QJsonObject userMsg;
    userMsg["role"]      = "user";
    userMsg["content"]   = text;
    //timestamp 存成字符串
    userMsg["timestamp"] = QString::number(now);

    //加进内存里对话的聊天记录
    s->messages.append(userMsg);

    //往数据库存聊天记录
    DatabaseManager::insertMessage(s->id, "user", text, now);

    //发用户发送信息了的信号
    emit userMessageAdded(text, now);

    //清掉上一轮可能残留ai回复的片段，开始接收本次回复
    m_pendingAiContent.clear();

    //发送时刻就是本次 AI 消息最终使用的时间戳
    m_aiStartedAt = now;

    //ai发的消息开始接收
    emit aiMessageStarted(now);

    //组装 API 报文system 置顶，其余历史去掉 timestamp
    //依然是复制一份再改，绝不能直接动 s->messages 里的对象
    QList<QJsonObject> forApi;

    //每个会话的 system 提示词独立，只有非空时才作为第一条消息插入
    if (!s->systemPrompt.isEmpty()) {
        QJsonObject sys;
        sys["role"]    = "system";
        sys["content"] = s->systemPrompt;
        forApi.append(sys);
    }

    //逐条复制原有聊天记录并移除 timestamp，原始历史保持不变
    for (const QJsonObject &m : s->messages) {
        QJsonObject copy = m;
        copy.remove("timestamp");
        forApi.append(copy);
    }

    //转交AIProvider去做
    m_provider->send(forApi);
}

//清空当前会话的历史，内存、待落库缓冲、在途请求、数据库消息一起清，但保留会话本身
//尚未用到，暂时保留
void ChatController::clearActiveHistory()
{
    Session *s = activeSession();
    if (!s) return;

    s->messages.clear();

    m_pendingAiContent.clear();

    //先中断请求，避免清空后还有 chunk 追加进来。
    m_provider->cancel();

    DatabaseManager::clearMessages(s->id);

    //推一个空历史让界面重绘成空对话区。
    emit sessionLoaded({});
}
