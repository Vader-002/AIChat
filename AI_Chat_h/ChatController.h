// 业务层：管理会话列表与当前活动会话，负责消息落库、把 AI 流式增量转成界面信号。
// 调用关系：MainWindow 只和本类打交道（调接口、收信号）；网络请求委托给内部 AIProvider，
//           持久化委托给 DatabaseManager，界面不直接接触这两者。
// 实现要点：所有会话用 id 而不是行号标识；切换会话先 cancel 在途请求再加载历史；
//           流式片段在内存里攒完整后才落库；System 提示词按会话保存，发请求时插到最前面。
#pragma once

#include <QObject>
#include <QJsonObject>
#include <QList>
#include <QString>
#include "Session.h"

class AIProvider;

class ChatController : public QObject
{
    Q_OBJECT
public:
    explicit ChatController(QObject *parent = nullptr);

    // API 配置由 MainWindow 从 SettingsManager 读出后转发进来，再透传给 AIProvider。
    // MainWindow 不知道 AIProvider 的存在，这就是这一层封装的意义。
    void setApiKey(const QString &key);
    void setApiUrl(const QString &url);
    void setModel(const QString &model);

    // 会话增删改切。全部以 id 为参数：id 唯一且稳定，列表行号会随增删漂移。
    QString createSession();
    void switchSession(const QString &id);
    void deleteSession(const QString &id);
    void renameSession(const QString &id, const QString &title);

    // 系统提示词按会话独立保存，修改后立即落库。
    QString activeSystemPrompt() const;
    void setActiveSystemPrompt(const QString &prompt);

    // 只读查询接口：sessions() 返回内部列表的常量引用（界面刷新列表用，避免拷贝）；
    // sessionMessages() 返回拷贝，界面改不到内部历史。
    QString activeSessionId() const { return m_activeId; }
    const QList<Session> &sessions() const { return m_sessions; }
    QString sessionTitle(const QString &id) const;
    QList<QJsonObject> sessionMessages(const QString &id) const;

    // 用户发消息的入口：追加用户消息并落库、发信号让界面显示，
    // 再把 system + 全部历史组装成 API 报文交给 AIProvider::send()。
    // clearActiveHistory() 清空当前会话历史但保留会话本身，同时中止在途请求。
    void sendUserMessage(const QString &text);
    void clearActiveHistory();

signals:
    // 会话列表发生变化（新建/删除/重命名），界面据此重建左侧列表。
    void sessionsChanged();
    // 活动会话切换，界面可用于高亮。
    void activeSessionChanged(const QString &id);
    // 某个会话的历史就绪，界面清空对话区并按 Markdown 重绘。
    void sessionLoaded(const QList<QJsonObject> &history);

    // 用户消息已入历史，界面追加显示。
    void userMessageAdded(const QString &content, qint64 timestamp);
    // AI 开始回复，界面先画一个占位行，等下面的增量往里填。
    void aiMessageStarted(qint64 timestamp);
    // 每收到一小段文字转发一次，界面追加到当前行，形成打字机效果。
    void aiChunkReceived(const QString &chunk);
    // 回复结束（成功/失败/取消都发），界面整体重绘：把流式期间的原始 Markdown 排好版。
    void aiMessageFinished();
    // 网络或鉴权错误，界面显示为一行错误信息。
    void errorOccurred(const QString &error);

private:
    // 按 id 查会话。const 重载供只读接口使用（const 成员函数不能调非 const 版本）；
    // activeSession() 就是 findSession(m_activeId) 的简写。
    Session *findSession(const QString &id);
    const Session *findSession(const QString &id) const;
    Session *activeSession();

    // m_pendingAiContent 累积流式片段，等 finished 时一次性落库；
    // m_aiStartedAt 是本次回复沿用的时间戳（发送时刻），0 表示当前没有在途回复。
    AIProvider *m_provider;
    QList<Session> m_sessions;
    QString m_activeId;
    QString m_pendingAiContent;
    qint64  m_aiStartedAt = 0;
};
