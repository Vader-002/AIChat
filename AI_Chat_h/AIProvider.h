// 网络层：把完整对话历史 POST 到 OpenAI 兼容接口，并按 SSE 流式返回增量文字。
// 调用关系：由 ChatController 创建并调用 send()/cancel()，界面不直接接触。
// 实现要点：readyRead 里先缓冲，按空行切出完整 SSE 事件，再逐行取 "data: " 后的 delta.content。
#pragma once

#include <QObject>
#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>

class QNetworkAccessManager;
class QNetworkReply;

class AIProvider : public QObject
{
    Q_OBJECT
public:
    explicit AIProvider(QObject *parent = nullptr);
    ~AIProvider();

    // 配置来自 SettingsDialog；每次发送前由 ChatController 同步进来。
    void setApiKey(const QString &key);
    void setApiUrl(const QString &url);
    void setModel(const QString &model);

    // send 会先取消上一次未完成的请求；cancel 用于切换会话/退出时中止流式输出。
    void send(const QList<QJsonObject> &messages);
    void cancel();

signals:
    // 每收到一段增量文字发一次（流式打字机效果）。
    void chunkReceived(const QString &chunk);
    // 请求结束（无论成功失败）发一次，由 ChatController 负责收尾落库。
    void finished();
    // 网络/鉴权等错误；到界面后显示为一行"错误"。
    void errorOccurred(const QString &error);

private slots:
    void onReadyRead();
    void onReplyFinished();

private:
    QNetworkAccessManager *m_net;
    QNetworkReply *m_reply = nullptr;
    // 跨 readyRead 的粘包缓冲：SSE 事件可能被拆在多次回调里。
    QByteArray m_buffer;

    QString m_apiKey;
    QString m_apiUrl;
    QString m_model;
};
