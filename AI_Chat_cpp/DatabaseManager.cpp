// SQLite 存储层实现：连接管理、建表迁移和全部 SQL 都集中在这里。
// 调用关系：main.cpp 只调 init()；其余接口由 ChatController 在会话增删改和消息收发时调用。
// 实现要点：SQL 一律 prepare + addBindValue 绑定参数防注入；单次写失败只 qWarning，
// 不抛异常，界面流程不会因一次落库失败而中断。
#include "DatabaseManager.h"

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QStandardPaths>
#include <QDir>
#include <QDateTime>
#include <QJsonObject>
#include <QDebug>

// Qt 的数据库连接按名字区分，项目统一用这一条主连接；
// const char* 是字面量，不必在静态初始化阶段构造 QString。
static const char *kConnName = "aichat_main";

// 数据库文件放在应用数据目录（Windows 为 %APPDATA%\MyCompany\AIChat\aichat.db）。
// 目录名由 main.cpp 设置的组织名/应用名决定，所以 init() 必须在那之后调用。
QString DatabaseManager::dbPath()
{
    // 平台各自的可写目录：Linux 为 ~/.local/share/...，macOS 为 ~/Library/Application Support/...。
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);

    // 首次启动目录还不存在，先递归创建，否则 SQLite 无法创建数据库文件。
    QDir().mkpath(dir);

    return dir + "/aichat.db";
}

// 建连接、打开库、建表并做旧库迁移；启动时调用一次，失败返回 false 交给 main 处理。
bool DatabaseManager::init()
{
    // 同名连接只注册一次，重复 addDatabase 会产生警告。
    if (!QSqlDatabase::contains(kConnName)) {
        // "QSQLITE" 是 Qt 自带的 SQLite 驱动名；连接按名字登记到 Qt 内部。
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", kConnName);

        // db 只是局部句柄，真正持久的是 Qt 按连接名保存的那份连接。
        db.setDatabaseName(dbPath());
    }

    // 取回已登记的连接句柄，后面的查询都基于它。
    QSqlDatabase db = QSqlDatabase::database(kConnName);

    // 打开失败通常是目录不可写或驱动缺失；返回 false 由 main 弹框并退出。
    if (!db.open()) {
        qWarning() << "打开数据库失败:" << db.lastError().text();
        return false;   // 交给 main.cpp 提示后退出
    }

    QSqlQuery q(db);

    // 会话表：id 用 UUID 字符串主键，不依赖自增，导入/恢复时不会与既有行冲突；
    // system_prompt 每个会话独立；两个秒级时间戳用于列表排序。
    if (!q.exec("CREATE TABLE IF NOT EXISTS sessions ("
                "id TEXT PRIMARY KEY,"
                "title TEXT NOT NULL,"
                "system_prompt TEXT DEFAULT '',"
                "created_at INTEGER,"
                "updated_at INTEGER)")) {
        qWarning() << "建表 sessions 失败:" << q.lastError().text();
        return false;
    }

    // 旧库迁移：早期版本的 sessions 表没有 system_prompt 列，
    // 而 CREATE TABLE IF NOT EXISTS 不会给已存在的表补列，因此这里手动检测并 ALTER。
    bool hasSystemPrompt = false;

    // PRAGMA table_info 每行描述一列，value(1) 是列名。
    if (q.exec("PRAGMA table_info(sessions)")) {
        while (q.next()) {
            // 找到即说明已迁移过，不用再改表结构。
            if (q.value(1).toString() == "system_prompt") {
                hasSystemPrompt = true;
                break;
            }
        }
    }

    // 补列失败只告警不中断：迁移失败也尽量让老库能继续用。
    if (!hasSystemPrompt) {
        if (!q.exec("ALTER TABLE sessions ADD COLUMN system_prompt "
                    "TEXT DEFAULT ''")) {
            qWarning() << "加列 system_prompt 失败:" << q.lastError().text();
        }
    }

    // 消息表：id 自增，保证同一会话内按写入顺序排序；session_id 对应 sessions.id；
    // role 取 "user"/"assistant"；created_at 记录发送时间。
    if (!q.exec("CREATE TABLE IF NOT EXISTS messages ("
                "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                "session_id TEXT NOT NULL,"
                "role TEXT NOT NULL,"
                "content TEXT NOT NULL,"
                "created_at INTEGER)")) {
        qWarning() << "建表 messages 失败:" << q.lastError().text();
        return false;
    }

    // 按会话查消息是最高频操作，索引把全表扫描变成定向定位；
    // IF NOT EXISTS 使这条语句每次启动都能安全重复执行。
    q.exec("CREATE INDEX IF NOT EXISTS idx_messages_session "
           "ON messages(session_id)");

    return true;   // 建表与迁移全部完成
}

// 先一次查出所有会话，再逐个会话查消息；不用 JOIN 是为了避免会话行被重复拉取。
QList<Session> DatabaseManager::loadAllSessions()
{
    QList<Session> result;

    QSqlDatabase db = QSqlDatabase::database(kConnName);
    QSqlQuery q(db);

    // 按创建时间升序，界面上先建的会话排在前面。
    if (!q.exec("SELECT id, title, system_prompt FROM sessions "
                "ORDER BY created_at ASC")) {
        qWarning() << "读取会话失败:" << q.lastError().text();
        return result;   // 读不到就当空库，界面会新建默认会话
    }

    // 列顺序与下面 value(0..2) 一一对应。
    while (q.next()) {
        Session s;
        s.id           = q.value(0).toString();
        s.title        = q.value(1).toString();
        s.systemPrompt = q.value(2).toString();
        result.append(s);
    }

    // 释放这条查询的语句资源，同一连接紧接着还要跑消息查询。
    q.finish();

    // 引用遍历，直接填充 result 里的对象，避免拷贝 Session。
    for (Session &s : result) {
        QSqlQuery mq(db);

        // 用占位符绑定而不是拼接字符串：消息正文里的引号不会破坏 SQL，也避免注入。
        // created_at 一并取出，界面重绘历史时要用它显示每条消息的时间。
        mq.prepare("SELECT role, content, created_at FROM messages "
                   "WHERE session_id = ? ORDER BY id ASC");
        mq.addBindValue(s.id);

        if (!mq.exec()) {
            qWarning() << "读取消息失败:" << mq.lastError().text();
            continue;   // 单个会话读失败不影响其它会话
        }

        while (mq.next()) {
            // 消息用 QJsonObject 保存：字段与 API 报文一致，发送时不必再转换结构。
            QJsonObject obj;
            obj["role"]    = mq.value(0).toString();
            obj["content"] = mq.value(1).toString();

            // 时间戳统一转成字符串，JSON 序列化后没有整数/浮点歧义。
            obj["timestamp"] = QString::number(mq.value(2).toLongLong());

            s.messages.append(obj);
        }
    }

    return result;
}

// 整行写入新会话。INSERT OR REPLACE 让同 id 重复插入变成覆盖，不会报主键冲突。
void DatabaseManager::insertSession(const Session &s)
{
    QSqlDatabase db = QSqlDatabase::database(kConnName);
    QSqlQuery q(db);

    q.prepare("INSERT OR REPLACE INTO sessions"
              "(id, title, system_prompt, created_at, updated_at) "
              "VALUES(?, ?, ?, ?, ?)");

    // 时间戳取秒级，和界面消息时间保持同一口径。
    qint64 now = QDateTime::currentSecsSinceEpoch();

    // 绑定顺序必须与 VALUES 里的 ? 一致；新建时 updated_at 与 created_at 相同。
    q.addBindValue(s.id);
    q.addBindValue(s.title);
    q.addBindValue(s.systemPrompt);
    q.addBindValue(now);
    q.addBindValue(now);

    if (!q.exec()) {
        qWarning() << "插入会话失败:" << q.lastError().text();
    }
}

// 改名同时刷新 updated_at，保留按最近修改时间排序的可能。
void DatabaseManager::renameSession(const QString &id, const QString &title)
{
    QSqlDatabase db = QSqlDatabase::database(kConnName);
    QSqlQuery q(db);

    q.prepare("UPDATE sessions SET title = ?, updated_at = ? WHERE id = ?");
    q.addBindValue(title);
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    q.addBindValue(id);

    if (!q.exec()) {
        qWarning() << "重命名会话失败:" << q.lastError().text();
    }
}

// 与 renameSession 同构，只改 system_prompt 列。
void DatabaseManager::updateSystemPrompt(const QString &id,
                                         const QString &prompt)
{
    QSqlDatabase db = QSqlDatabase::database(kConnName);
    QSqlQuery q(db);

    q.prepare("UPDATE sessions SET system_prompt = ?, updated_at = ? "
              "WHERE id = ?");
    q.addBindValue(prompt);
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    q.addBindValue(id);

    if (!q.exec()) {
        qWarning() << "更新系统提示词失败:" << q.lastError().text();
    }
}

// 先删消息再删会话：表间没有外键级联，反过来会留下无主消息白占空间。
void DatabaseManager::deleteSession(const QString &id)
{
    QSqlDatabase db = QSqlDatabase::database(kConnName);
    QSqlQuery q(db);

    q.prepare("DELETE FROM messages WHERE session_id = ?");
    q.addBindValue(id);
    q.exec();   // 空会话删 0 条属正常，不检查返回值

    q.prepare("DELETE FROM sessions WHERE id = ?");
    q.addBindValue(id);
    if (!q.exec()) {
        qWarning() << "删除会话失败:" << q.lastError().text();
    }
}

// 不指定 id，交给 AUTOINCREMENT 生成；createdAt 由调用方传入，与界面显示时间同源。
void DatabaseManager::insertMessage(const QString &sessionId,
                                    const QString &role,
                                    const QString &content,
                                    qint64 createdAt)
{
    QSqlDatabase db = QSqlDatabase::database(kConnName);
    QSqlQuery q(db);

    q.prepare("INSERT INTO messages(session_id, role, content, created_at) "
              "VALUES(?, ?, ?, ?)");
    q.addBindValue(sessionId);
    q.addBindValue(role);
    q.addBindValue(content);
    q.addBindValue(createdAt);

    if (!q.exec()) {
        qWarning() << "插入消息失败:" << q.lastError().text();
    }
}

// 只删消息、保留会话行，配合 ChatController 清空当前会话的内存历史；删 0 条同样不算错。
void DatabaseManager::clearMessages(const QString &sessionId)
{
    QSqlDatabase db = QSqlDatabase::database(kConnName);
    QSqlQuery q(db);

    q.prepare("DELETE FROM messages WHERE session_id = ?");
    q.addBindValue(sessionId);
    q.exec();
}
