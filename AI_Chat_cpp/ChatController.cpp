// 业务层实现：维护会话列表、活动会话与内存历史，把用户消息和 AI 回复落库，并转发界面信号。
// 调用关系：MainWindow 调本类接口、收本类信号；网络请求委托给 AIProvider，
//           持久化委托给 DatabaseManager，界面不直接接触这两者。
// 实现要点：会话用 id 定位；流式增量攒完整后才落库；切换会话先 cancel 在途请求再重绘历史；
//           发给 API 的报文单独组装（system 置顶、去掉 timestamp），不改动内部历史。
#include "ChatController.h"

#include "AIProvider.h"
#include "DatabaseManager.h"

#include <QDateTime>
#include <QUuid>

// 构造函数：先接好 AI 回调管线，再从数据库恢复会话。
// m_provider 以 this 为父对象，随本对象析构；转发逻辑很短，用 lambda 就地写，省去只为转发的槽函数。
ChatController::ChatController(QObject *parent)
    : QObject(parent)
    , m_provider(new AIProvider(this))
{
    // AI 流式增量：先在内存里累积完整回复，再原样转发给界面做打字机效果。
    connect(m_provider, &AIProvider::chunkReceived,
            this, [this](const QString &chunk) {
                // 逐段攒起来：流式期间不写库，等 finished 一次性落库，减少数据库操作。
                m_pendingAiContent += chunk;

                emit aiChunkReceived(chunk);
            });

    // AI 回复结束（成功、失败、取消都会广播 finished），在这里统一收尾。
    connect(m_provider, &AIProvider::finished,
            this, [this]() {
                // 用 activeSession() 而不是 m_sessions.last()：流式期间用户可能已切换会话。
                Session *s = activeSession();

                // 有会话且确实收到了内容才生成消息；空回复（出错/立即取消）只做收尾。
                if (s && !m_pendingAiContent.isEmpty()) {
                    // 时间戳沿用发送时刻 m_aiStartedAt，所以 AI 消息与用户消息时间相同，
                    // 不是回复完成的时刻（当前实现如此）。
                    qint64 ts = m_aiStartedAt;

                    // 与用户消息同构，只把 role 换成 assistant；timestamp 存字符串，与库中格式一致。
                    QJsonObject aiMsg;
                    aiMsg["role"]      = "assistant";
                    aiMsg["content"]   = m_pendingAiContent;
                    aiMsg["timestamp"] = QString::number(ts);

                    // 先写内存历史：界面之后的重绘都读内存数据。
                    s->messages.append(aiMsg);

                    // 再整体落库：用攒好的完整内容写一次，而不是逐块写。
                    DatabaseManager::insertMessage(
                        s->id, "assistant", m_pendingAiContent, ts);

                    // 只有真的生成了回复才通知界面重绘：出错时界面已经追加了错误行，
                    // 这时重绘会按历史重建，把刚显示的错误行抹掉。
                    emit aiMessageFinished();
                }

                // 清空累积缓冲，准备下一轮对话。
                m_pendingAiContent.clear();

                // 0 表示当前没有在途回复。
                m_aiStartedAt = 0;
            });

    // 错误直接透传成自己的信号，界面显示为一行错误。
    connect(m_provider, &AIProvider::errorOccurred,
            this, &ChatController::errorOccurred);

    // 启动时一次性加载全部会话及其消息（当前实现不分页）。
    m_sessions = DatabaseManager::loadAllSessions();

    if (m_sessions.isEmpty()) {
        // 空库（首次启动）先建一个默认会话，保证界面永远有可用的会话。
        createSession();
    } else {
        // 没有持久化"上次激活的是谁"，重启后固定选第一个。
        m_activeId = m_sessions.first().id;

        // 通知界面重建左侧列表、更新当前会话高亮。
        emit sessionsChanged();
        emit activeSessionChanged(m_activeId);

        // 这里不发 sessionLoaded：本对象构造期间界面还没连接信号，发了也收不到。
        // 首屏历史由 MainWindow 构造函数末尾补加载（见 mainwindow.cpp）。
    }
}

// 包装一层以隐藏 AIProvider：MainWindow 只认识 ChatController。
void ChatController::setApiKey(const QString &key)  { m_provider->setApiKey(key); }
void ChatController::setApiUrl(const QString &url)  { m_provider->setApiUrl(url); }
void ChatController::setModel(const QString &model) { m_provider->setModel(model); }

// ---------- 会话管理 ----------

// 线性查找即可：会话数量小，O(n) 开销可忽略；返回指针便于就地修改。
// 找不到返回 nullptr，所有调用方都要判空。
Session *ChatController::findSession(const QString &id)
{
    for (Session &s : m_sessions) if (s.id == id) return &s;
    return nullptr;
}

// const 重载供只读接口使用：C++ 的 const 成员函数不能调用非 const 版本。
const Session *ChatController::findSession(const QString &id) const
{
    for (const Session &s : m_sessions) if (s.id == id) return &s;
    return nullptr;
}

// 当前活动会话的指针，实质就是 findSession(m_activeId)。
Session *ChatController::activeSession()
{
    return findSession(m_activeId);
}

// 新建会话并立即切换过去，返回新会话 id。
QString ChatController::createSession()
{
    Session s;

    // UUID 去掉大括号：唯一且稳定，可直接当数据库主键，也适合存进列表项的 UserRole。
    s.id    = QUuid::createUuid().toString(QUuid::WithoutBraces);

    // 默认标题按当前会话数 +1 编号；删除过会话后可能与已有标题重名，但不影响按 id 操作。
    s.title = QString("新会话 %1").arg(m_sessions.size() + 1);

    // 先加内存再落库：界面刷新列表只读内存，数据库负责重启后的恢复。
    m_sessions.append(s);

    DatabaseManager::insertSession(s);

    // 切到新会话，用户新建后立刻就能在它里面发消息（switchSession 会清空聊天区）。
    switchSession(s.id);

    // 切换完成后再通知界面重建列表：refreshSessionList 是按 m_activeId 算高亮行的，
    // 切换前就发的话高亮会算成旧会话，表现为新建成功后左侧还停在原来那一行。
    emit sessionsChanged();

    return s.id;
}

// 切换活动会话：先中止旧会话的在途请求，避免它的流式输出继续混进新会话的界面；
// 再更新 id 并把历史推给界面重绘。
void ChatController::switchSession(const QString &id)
{
    // id 不存在、或已经是当前会话时什么都不做，避免重复发信号触发无谓重绘。
    if (!findSession(id)) return;
    if (m_activeId == id) return;

    // 不 cancel 的话，旧会话请求后续的 chunk 会继续往新会话对话区里追加。
    m_provider->cancel();

    m_activeId = id;

    emit activeSessionChanged(id);

    // sessionMessages() 返回拷贝，界面渲染时改不到内部历史。
    emit sessionLoaded(sessionMessages(id));
}

// 删除会话：内存和数据库一起删；删空时自动补一个新会话，保证界面永远至少有一个会话。
void ChatController::deleteSession(const QString &id)
{
    for (int i = 0; i < m_sessions.size(); ++i) {
        if (m_sessions[i].id == id) {
            m_sessions.removeAt(i);
            break;
        }
    }

    // DatabaseManager 内部先删消息再删会话（表间没有外键级联）。
    DatabaseManager::deleteSession(id);

    // 删到空列表时 createSession() 自己会处理刷新和切换，这里直接返回。
    if (m_sessions.isEmpty()) {
        createSession();
        return;
    }

    emit sessionsChanged();

    // 删掉的正好是活动会话时切到列表第一个，避免 m_activeId 指向已不存在的会话。
    if (m_activeId == id) {
        switchSession(m_sessions.first().id);
    }
}

// 重命名会话：只改标题并落库，然后刷新列表。
void ChatController::renameSession(const QString &id, const QString &title)
{
    Session *s = findSession(id);
    if (!s) return;

    // 空标题会让列表出现空白项，用"未命名"兜底。
    s->title = title.isEmpty() ? "未命名" : title;

    DatabaseManager::renameSession(id, s->title);

    emit sessionsChanged();
}

// 找不到会话时返回空串，调用方不用单独判空。
QString ChatController::sessionTitle(const QString &id) const
{
    const Session *s = findSession(id);
    return s ? s->title : QString();
}

// 返回拷贝而不是引用：界面渲染期间不会误改到内部历史。
QList<QJsonObject> ChatController::sessionMessages(const QString &id) const
{
    const Session *s = findSession(id);
    return s ? s->messages : QList<QJsonObject>();
}

// 读当前会话的 system 提示词；没有会话时返回空串。
QString ChatController::activeSystemPrompt() const
{
    const Session *s = findSession(m_activeId);
    return s ? s->systemPrompt : QString();
}

// 更新当前会话的 system 提示词并落库，下一次发消息时生效；空串表示不使用 system 消息。
void ChatController::setActiveSystemPrompt(const QString &prompt)
{
    Session *s = activeSession();
    if (!s) return;

    s->systemPrompt = prompt;

    DatabaseManager::updateSystemPrompt(s->id, prompt);
}

// ---------- 对话 ----------

// 用户发消息的完整链路：写历史 → 落库 → 通知界面 → 组装 API 报文 → 发起请求。
// 先发界面信号再发网络请求，用户消息和 AI 占位行能立刻出现，不会有空等感。
void ChatController::sendUserMessage(const QString &text)
{
    Session *s = activeSession();
    if (!s) return;

    // 秒级 Unix 时间戳：界面显示和数据库存的是同一个值。
    qint64 now = QDateTime::currentSecsSinceEpoch();

    // 消息对象与 API 报文同构，只多一个 timestamp，重绘历史时可直接复用。
    QJsonObject userMsg;
    userMsg["role"]      = "user";
    userMsg["content"]   = text;
    // timestamp 存成字符串，JSON 序列化后没有整数/浮点歧义。
    userMsg["timestamp"] = QString::number(now);

    s->messages.append(userMsg);

    DatabaseManager::insertMessage(s->id, "user", text, now);

    emit userMessageAdded(text, now);

    // 清掉上一轮可能残留的片段，开始接收本次回复。
    m_pendingAiContent.clear();

    // 发送时刻就是本次 AI 消息最终使用的时间戳。
    m_aiStartedAt = now;

    // 先画占位行，后面的 chunk 会追加到这一行上。
    emit aiMessageStarted(now);

    // 组装 API 报文：system 置顶，其余历史去掉 timestamp（API 不认这个字段）。
    // 复制一份再改，绝不能直接动 s->messages 里的对象。
    QList<QJsonObject> forApi;

    // 每个会话的 system 提示词独立，只有非空时才作为第一条消息插入。
    if (!s->systemPrompt.isEmpty()) {
        QJsonObject sys;
        sys["role"]    = "system";
        sys["content"] = s->systemPrompt;
        forApi.append(sys);
    }

    // 逐条复制并移除 timestamp，原始历史保持不变。
    for (const QJsonObject &m : s->messages) {
        QJsonObject copy = m;
        copy.remove("timestamp");
        forApi.append(copy);
    }

    // 转交网络层；之后由 AIProvider 的 chunkReceived / finished 驱动后续流程。
    m_provider->send(forApi);
}

// 清空当前会话的历史：内存、待落库缓冲、在途请求、数据库消息一起清，但保留会话本身。
void ChatController::clearActiveHistory()
{
    Session *s = activeSession();
    if (!s) return;

    s->messages.clear();

    m_pendingAiContent.clear();

    // 先中断请求，避免清空后还有 chunk 追加进来。
    m_provider->cancel();

    DatabaseManager::clearMessages(s->id);

    // 推一个空历史让界面重绘成空对话区。
    emit sessionLoaded({});
}
