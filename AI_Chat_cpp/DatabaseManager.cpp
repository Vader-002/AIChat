//SQLite 存储，连接管理、建表迁移和全部 SQL 都集中在这里

#include "DatabaseManager.h"

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QStandardPaths>
#include <QDir>
#include <QDateTime>
#include <QJsonObject>
#include <QDebug>

//定义数据库连接名常量
static const char *kConnName = "aichat_main";

// 数据库文件放在应用数据目录（Windows 为 %APPDATA%\MyCompany\AIChat\aichat.db）
// 目录名由 main.cpp 设置的组织名/应用名决定，所以 init() 必须在那之后调用
QString DatabaseManager::dbPath()
{
    //找到当前用户专属的、绝对可写的应用数据目录
    //平台各自的可写目录：Linux 为 ~/.local/share/...，macOS 为 ~/Library/Application Support/...
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);

    //首次启动目录还不存在，先递归创建，否则 SQLite 无法创建数据库文件
    QDir().mkpath(dir);

    //把刚才建好的目录，拼上文件名 aichat.db，返回绝对路径
    //如 C:\Users\张三\AppData\Roaming\MyCompany\AIChat\aichat.db
    return dir + "/aichat.db";
}

// 建连接、打开库、建表并做旧库迁移；启动时调用一次，失败返回 false 交给 main 处理
bool DatabaseManager::init()
{
    //检测是否已有kConnName
    //同名连接只注册一次，重复 addDatabase 会产生警告
    if (!QSqlDatabase::contains(kConnName)) {
        //向 Qt 的全局数据库连接列表中添加一个 SQLite 数据库连接，并把这个连接对象取回来赋给变量 db
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", kConnName);

        //把 dbPath() 返回的路径，设置为 db 连接要使用的 SQLite 数据库文件
        db.setDatabaseName(dbPath());
    }

    //拿着之前登记好的kConnName，去 Qt 的全局后台里，把数据库连接给重新取出来
    QSqlDatabase db = QSqlDatabase::database(kConnName);

    //kConnName打开失败，在后台打印错误日志，并返回 false
    if (!db.open()) {
        qWarning() << "打开数据库失败:" << db.lastError().text();
        return false;   // 交给 main.cpp 提示后退出
    }

    //new 一个 QSqlQuery，来给调用SQLite
    QSqlQuery q(db);


    //在数据库里建立一张名为 sessions（会话表）的表格，专门用来记录聊天列表里的每一个“聊天窗口”的属性信息
    //CREATE TABLE IF NOT EXISTS sessions是SQLite 的 建表语句，
    //即如果名为 sessions 的表不存在，就创建它；如果已经存在，就什么都不做、也不报错
    if (!q.exec("CREATE TABLE IF NOT EXISTS sessions ("
                //对话的id
                "id TEXT PRIMARY KEY,"
                //对话的标题名
                "title TEXT NOT NULL,"
                //对话的系统提示词
                "system_prompt TEXT DEFAULT '',"
                //对话创建的时间
                "created_at INTEGER,"
                //对话更新的时间
                "updated_at INTEGER)")) {
        //建表失败报错
        qWarning() << "建表 sessions 失败:" << q.lastError().text();
        return false;
    }

    // 早期版本的 sessions 表没有 system_prompt 列，进行迁移
    // 而 CREATE TABLE IF NOT EXISTS 不会给已存在的表补列，因此这里手动检测并 ALTER

    //设置hasSystemPrompt，标记是否补全
    bool hasSystemPrompt = false;

    // PRAGMA table_info SQLite 是特有的元数据查询命令，
    //作用是：查询 sessions 这张表的结构信息，也就是它有哪些列、每列的类型、是否允许 NULL、默认值、是否主键等
    if (q.exec("PRAGMA table_info(sessions)")) {
        //q.next() 把刚才扫描出来的报表，一行一行往下读
        while (q.next()) {
            //一行一行对比，如果发现某行的名字叫 system_prompt，那就把 hasSystemPrompt设为 true，然后 break 跳出循环
            if (q.value(1).toString() == "system_prompt") {
                hasSystemPrompt = true;
                break;
            }
        }
    }

    // 补列失败只告警不中断：迁移失败也尽量让老库能继续用。
    if (!hasSystemPrompt) {
        //ALTER TABLE 是标准 SQL，用来加列、删列、改列、重命名表
        //ADD COLUMN system_prompt 意思是新增一列"system_prompt",类型为 TEXT，默认值为空字符串 ''
        if (!q.exec("ALTER TABLE sessions ADD COLUMN system_prompt "
                    "TEXT DEFAULT ''")) {
            //失败报错
            qWarning() << "加列 system_prompt 失败:" << q.lastError().text();
        }
    }


    //在数据库里建立第二张表——messages（消息表），专门用来存放发出去的每一句话和 AI 回复的每一句话
    if (!q.exec("CREATE TABLE IF NOT EXISTS messages ("
                //一次对话输入或输出的id，插入数据时如果没给值，SQLite 会自动分配一个递增的整数
                //自增 ID，天然就带了顺序，查询的时候按 ID 排序，而且整数占用的空间比 UUID 字符串小得多，几万条聊天记录查起来也飞快
                "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                //对应的对话id
                "session_id TEXT NOT NULL,"
                //对应的角色
                "role TEXT NOT NULL,"
                //消息的具体内容
                "content TEXT NOT NULL,"
                //发送的时间戳（秒数）
                "created_at INTEGER)")) {
        //建表失败报错
        qWarning() << "建表 messages 失败:" << q.lastError().text();
        return false;
    }


    //CREATE INDEX 建立索引，方便根据窗口ID（session_id）去翻找聊天记录，否则程序就会把存的所有对话都找一次，极其浪费时间
    q.exec("CREATE INDEX IF NOT EXISTS idx_messages_session "
           //针对 messages 表里的 session_id 这一列建目录
           "ON messages(session_id)");

    return true;
}

// 先一次查出所有会话，再逐个会话查消息；不用 JOIN 是为了避免会话行被重复拉取
QList<Session> DatabaseManager::loadAllSessions()
{
    //准备列表 result 装会话
    QList<Session> result;

    //拿到数据库连接
    QSqlDatabase db = QSqlDatabase::database(kConnName);
    //new 一个 QSqlQuery，来给调用SQLite
    QSqlQuery q(db);

    //执行 SQL，查 id、标题、提示词，并按创建时间升序排列
    //SELECT为查找，FROM为来源
    //按created_at排序，ASC表示升序
    if (!q.exec("SELECT id, title, system_prompt FROM sessions "
                "ORDER BY created_at ASC")) {
        //读取失败报错
        qWarning() << "读取会话失败:" << q.lastError().text();
        return result;   // 读不到就当空库，界面会新建默认会话
    }

    //遍历查出来的每一行数据
    while (q.next()) {
        //实例化一个Session
        Session s;

        //把s的每个属性和读出来的数据对应
        s.id           = q.value(0).toString();
        s.title        = q.value(1).toString();
        s.systemPrompt = q.value(2).toString();

        //把s放进result
        result.append(s);
    }

    // 释放掉q，一会还要使用
    q.finish();

    // 引用遍历，直接填充 result 里的对象，避免拷贝 Session。
    for (Session &s : result) {
        //再new 一个 QSqlQuery
        QSqlQuery mq(db);


        //预准备，查属于这个 id 的所有消息，并按 id 升序
        //用prepare 不会把值拼进 SQL 文本里，而是把值单独交给数据库驱动，由驱动按“数据”处理
        //这样避免SQL被影响，导致代码运行错误
        mq.prepare("SELECT role, content, created_at FROM messages "
                   "WHERE session_id = ? ORDER BY id ASC");
        //把?替换为s.id
        mq.addBindValue(s.id);

        //读取失败报错，然后读下一条
        if (!mq.exec()) {
            qWarning() << "读取消息失败:" << mq.lastError().text();
            continue;   // 单个会话读失败不影响其它会话
        }


        //把查出来的消息，一行行遍历
        while (mq.next()) {
            //消息用 QJsonObject 保存，字段与 API 报文一致，发送时不必再转换结构
            QJsonObject obj;

            //角色和内容
            obj["role"]    = mq.value(0).toString();
            obj["content"] = mq.value(1).toString();

            //时间戳统一转成字符串，避免 JSON 精度丢失
            obj["timestamp"] = QString::number(mq.value(2).toLongLong());


            s.messages.append(obj);
        }
    }

    return result;
}

//整行写入新会话，INSERT OR REPLACE 让同 id 重复插入变成覆盖，不会报主键冲突。
void DatabaseManager::insertSession(const Session &s)
{
    //建立链接
    QSqlDatabase db = QSqlDatabase::database(kConnName);
    //new 一个 QSqlQuery，来给调用SQLite
    QSqlQuery q(db);

    //INSERT OR REPLACE INTO sessions,插入或者替换，即如果有这个聊天记录，就覆盖更新；如果没有，就新建一个
    q.prepare("INSERT OR REPLACE INTO sessions"
              "(id, title, system_prompt, created_at, updated_at) "
              "VALUES(?, ?, ?, ?, ?)");

    //获取现在的时间
    qint64 now = QDateTime::currentSecsSinceEpoch();

    //进行逐个绑定
    //绑定顺序必须与 VALUES 里的 ? 一致，新建时 updated_at 与 created_at 相同
    q.addBindValue(s.id);
    q.addBindValue(s.title);
    q.addBindValue(s.systemPrompt);
    q.addBindValue(now);
    q.addBindValue(now);

    //插入失败报错
    if (!q.exec()) {
        qWarning() << "插入会话失败:" << q.lastError().text();
    }
}

//重命名会话
void DatabaseManager::renameSession(const QString &id, const QString &title)
{
    //建立链接
    QSqlDatabase db = QSqlDatabase::database(kConnName);
    //new 一个 QSqlQuery，来给调用SQLite
    QSqlQuery q(db);

    //用 UPDATE 语句，只更新名字（title）和更新时间（updated_at），其他字段保持原样不动
    q.prepare("UPDATE sessions SET title = ?, updated_at = ? WHERE id = ?");
    q.addBindValue(title);
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    q.addBindValue(id);

    //重命名会话失败报错
    if (!q.exec()) {
        qWarning() << "重命名会话失败:" << q.lastError().text();
    }
}

//修改提示词
void DatabaseManager::updateSystemPrompt(const QString &id,const QString &prompt)
{
    //建立链接
    QSqlDatabase db = QSqlDatabase::database(kConnName);
    //new 一个 QSqlQuery，来给调用SQLite
    QSqlQuery q(db);

    //更新提示词和更新时间
    q.prepare("UPDATE sessions SET system_prompt = ?, updated_at = ? "
              "WHERE id = ?");
    q.addBindValue(prompt);
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    q.addBindValue(id);

    //更新提示词失败报错
    if (!q.exec()) {
        qWarning() << "更新系统提示词失败:" << q.lastError().text();
    }
}


//删除对话
void DatabaseManager::deleteSession(const QString &id)
{
    //建立链接
    QSqlDatabase db = QSqlDatabase::database(kConnName);
    //new 一个 QSqlQuery，来给调用SQLite
    QSqlQuery q(db);

    //先删除对应对话内容，再删对话整体

    //用DELETE语句删除对话内容
    q.prepare("DELETE FROM messages WHERE session_id = ?");
    q.addBindValue(id);
    //此处不检测是否失败，因为有可能删除一个没有任何对话内容的对话，
    //因为用户可能误新建或者还没对话就不想要这个对话了
    q.exec();

    //删除整个对话
    q.prepare("DELETE FROM sessions WHERE id = ?");
    q.addBindValue(id);
    //删除整个对话失败
    if (!q.exec()) {
        qWarning() << "删除会话失败:" << q.lastError().text();
    }
}

//往数据库存聊天记录
void DatabaseManager::insertMessage(const QString &sessionId,
                                    const QString &role,
                                    const QString &content,
                                    qint64 createdAt)
{
    //建立链接
    QSqlDatabase db = QSqlDatabase::database(kConnName);
    //new 一个 QSqlQuery，来给调用SQLite
    QSqlQuery q(db);

    //存进数据库
    q.prepare("INSERT INTO messages(session_id, role, content, created_at) "
              "VALUES(?, ?, ?, ?)");
    q.addBindValue(sessionId);
    q.addBindValue(role);
    q.addBindValue(content);
    q.addBindValue(createdAt);

    //存入失败报错
    if (!q.exec()) {
        qWarning() << "插入消息失败:" << q.lastError().text();
    }
}

//只删消息内容，保留对话，配合 ChatController 清空当前会话的内存历史；删 0 条同样不算错。
void DatabaseManager::clearMessages(const QString &sessionId)
{
    //建立链接
    QSqlDatabase db = QSqlDatabase::database(kConnName);
    //new 一个 QSqlQuery，来给调用SQLite
    QSqlQuery q(db);

    //用DELETE语句删除对话内容
    q.prepare("DELETE FROM messages WHERE session_id = ?");
    q.addBindValue(sessionId);
    q.exec();
}
