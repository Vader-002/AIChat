// 会话的数据结构：ChatController 在内存中持有全部 Session，DatabaseManager 负责读写。
// 界面只通过 ChatController 取数据，不直接碰这个结构。
#pragma once

#include <QString>
#include <QJsonObject>
#include <QList>

struct Session {
    // 唯一且稳定的标识。切换/删除/重命名都用 id 而不是列表行号，因为行号会随增删变化。
    QString id;

    // 左侧列表的显示名，双击可改；默认 "新会话 N"。
    QString title;

    // 每个会话独立的系统提示词。发送请求时插在消息列表最前面（role=system），
    // 所以不同会话可以有不同人设，互不影响。
    QString systemPrompt;

    // 消息历史用 JSON 对象保存（role/content/timestamp），和 API 报文格式基本一致，
    // 发送时只需去掉 timestamp，不用做结构转换。
    QList<QJsonObject> messages;
};
