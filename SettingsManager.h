// 配置存储：全局唯一（不属于任何会话），键值由 QSettings 落到系统里
// （Windows 上是注册表 HKCU\Software\MyCompany\AIChat）。
// 调用关系：SettingsDialog 负责写；MainWindow::applySettingsToController 读出后交给 ChatController。
// 实现要点：全部 static，不需要实例；url/model 没配置过时有默认值兜底。
#pragma once

#include <QString>

class SettingsManager
{
public:
    // 三个配置项，各自的 get/set 都直接读写 QSettings。
    static QString apiKey();
    static void setApiKey(const QString &key);

    static QString apiUrl();
    static void setApiUrl(const QString &url);

    static QString model();
    static void setModel(const QString &model);

    // 默认值集中在这里，换默认接口时只改这两个函数即可。
    static QString defaultApiUrl();
    static QString defaultModel();
};
