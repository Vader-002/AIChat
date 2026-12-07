
#pragma once

#include <QString>
#include <QList>
#include "Session.h"

class DatabaseManager
{
public:

    static bool init();


    static QList<Session> loadAllSessions();


    static void insertSession(const Session &s);
    static void renameSession(const QString &id, const QString &title);

    static void deleteSession(const QString &id);

    static void updateSystemPrompt(const QString &id, const QString &prompt);


    static void insertMessage(const QString &sessionId,
                              const QString &role,
                              const QString &content,
                              qint64 createdAt);

    static void clearMessages(const QString &sessionId);

private:

    static QString dbPath();
};
