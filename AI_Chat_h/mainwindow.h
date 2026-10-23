// 主窗口：只做"显示 + 转发"，不处理网络和数据库。
// 调用关系：用户操作 → 调 m_controller；m_controller 发信号 → 这里更新界面。
// 实现要点：布局全部手写（mainwindow.ui 并未使用），控件信号在构造函数里一次接好。
#pragma once

#include <QMainWindow>
#include <QString>

// 前置声明，避免头文件互相包含；具体控件在 .cpp 里 include。
class QPlainTextEdit;
class QPushButton;
class QTextBrowser;
class QListWidget;
class ChatController;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

private slots:
    // 用户动作 → 交给 ChatController 处理。
    void onSendClicked();
    void onOpenSettings();
    void onEditSystemPrompt();

    // ChatController → 界面。流式期间用纯文本追加，结束后再整体 Markdown 重排。
    void onUserMessageAdded(const QString &content, qint64 timestamp);
    void onAiMessageStarted(qint64 timestamp);
    void onAiChunkReceived(const QString &chunk);
    void onAiMessageFinished();
    void onError(const QString &error);

    // 会话列表：增删改后重建列表；单击切换、双击重命名；切换后重绘历史。
    void onNewSession();
    void onDeleteSession();
    void onSessionItemClicked(int row);
    void onSessionItemDoubleClicked(int row);
    void refreshSessionList();
    void onSessionLoaded(const QList<QJsonObject> &history);

private:
    // 三个显示原语：
    // appendLine —— 纯文本转义后追加一行，用于普通消息；
    // appendMarkdownMessage —— 用 QTextDocument 解析 Markdown 后插入，用于回复结束后的重绘；
    // appendToCurrentLine —— 不换行，直接接在当前行尾，用于流式打字机效果。
    void appendLine(const QString &role, const QString &content,qint64 timestamp = 0);
    void appendToCurrentLine(const QString &text);
    void appendMarkdownMessage(const QString &role,
                               const QString &markdown,
                               qint64 timestamp);
    void clearChatView();
    void scrollToBottom();
    // 把 SettingsManager 里的最新配置同步给 controller（设置窗口关闭后调用）。
    void applySettingsToController();

    QPlainTextEdit *m_inputEdit;
    QPushButton    *m_sendButton;
    QPushButton    *m_settingsButton;
    QPushButton    *m_systemPromptButton;
    QPushButton    *m_newSessionButton;
    QPushButton    *m_delSessionButton;
    QTextBrowser   *m_chatView;
    QListWidget    *m_sessionList;
    ChatController *m_controller;
    // 刷新列表时会触发 currentRowChanged，用它标记"这次是程序改的，不是用户点击"。
    bool            m_updatingList = false;
};
