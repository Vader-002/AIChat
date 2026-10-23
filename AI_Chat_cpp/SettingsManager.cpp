#include "SettingsManager.h"

#include <QSettings>

// 组织名/应用名必须和 main.cpp 里 setOrganizationName/setApplicationName 一致，
// 否则读写的位置对不上。
static const char *kOrg = "MyCompany";
static const char *kApp = "AIChat";

// 默认指向 DeepSeek 的 OpenAI 兼容接口；用户在设置里可以改成任意兼容服务。
QString SettingsManager::defaultApiUrl()
{
    return "https://api.deepseek.com/chat/completions";
}

QString SettingsManager::defaultModel()
{
    return "deepseek-flash";
}

// API Key 没有默认值：返回空串就代表"还没配置"，启动时会据此弹设置窗口。
QString SettingsManager::apiKey()
{
    QSettings s(kOrg, kApp);
    return s.value("api/key").toString();
}

void SettingsManager::setApiKey(const QString &key)
{
    QSettings s(kOrg, kApp);
    s.setValue("api/key", key);
}

// 读的时候带默认值，所以用户清空输入也不会让程序没有可用接口。
QString SettingsManager::apiUrl()
{
    QSettings s(kOrg, kApp);
    return s.value("api/url", defaultApiUrl()).toString();
}

void SettingsManager::setApiUrl(const QString &url)
{
    QSettings s(kOrg, kApp);
    s.setValue("api/url", url);
}

QString SettingsManager::model()
{
    QSettings s(kOrg, kApp);
    return s.value("api/model", defaultModel()).toString();
}

void SettingsManager::setModel(const QString &model)
{
    QSettings s(kOrg, kApp);
    s.setValue("api/model", model);
}
