// 数据持久层：把会话与消息落到 SQLite，界面和网络层都不直接接触 SQL。
// 调用关系：main.cpp 启动时调 init() 建库建表；ChatController 在增删会话、收发消息时
// 调用其余接口，并在构造时用 loadAllSessions() 恢复全部会话。
// 实现要点：全部 static（无实例状态），内部共用一条名为 aichat_main 的连接。
#pragma once

#include <QString>
#include <QList>
#include "Session.h"

class DatabaseManager
{
public:
    // 打开数据库、建表并做旧库迁移。启动时调用一次；失败返回 false，由 main 提示后退出。
    static bool init();

    // 一次读出所有会话及其消息，供 ChatController 构造时恢复内存状态。
    static QList<Session> loadAllSessions();

    // 会话的增删改：id 由 ChatController 生成并维护，这里只负责落库。
    static void insertSession(const Session &s);
    static void renameSession(const QString &id, const QString &title);
    // 删除会话时一并删掉它的消息，不留孤儿数据。
    static void deleteSession(const QString &id);
    // 每个会话独立的系统提示词，用户编辑时由 ChatController::setActiveSystemPrompt 写入。
    static void updateSystemPrompt(const QString &id, const QString &prompt);

    // 消息写接口：createdAt 是调用方给的秒级时间戳（界面显示用），不是数据库生成时间。
    static void insertMessage(const QString &sessionId,
                              const QString &role,
                              const QString &content,
                              qint64 createdAt);
    // 清空某个会话的消息但保留会话本身，配合 ChatController::clearActiveHistory 使用。
    static void clearMessages(const QString &sessionId);

private:
    // 数据库文件路径：AppDataLocation 下固定的 aichat.db，目录不存在时顺带创建。
    static QString dbPath();
};
