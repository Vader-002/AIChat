#include "AppIcon.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStringList>

namespace {

// 上次 load() 选中的图片来源，供 sourcePath() 返回。
QString &lastSourcePath()
{
    static QString path;
    return path;
}

// 支持的扩展名，按优先级排列：ico 在 Windows 标题栏/任务栏最清晰，png/svg 次之。
const QStringList &supportedSuffixes()
{
    static const QStringList suffixes{"ico", "png", "svg", "jpg", "jpeg", "bmp", "webp"};
    return suffixes;
}

// 在目录里挑一张图标：先找固定名 app.<后缀>（README 里约定的第一优先级），
// 再按扩展名优先级找该格式下文件名排序第一的图，保证同一目录多次启动结果稳定。
QString pickIconFile(const QDir &dir)
{
    if (!dir.exists())
        return {};

    for (const QString &suffix : supportedSuffixes()) {
        const QFileInfo preferred(dir.filePath(QStringLiteral("app.") + suffix));
        if (preferred.isFile())
            return preferred.absoluteFilePath();
    }

    for (const QString &suffix : supportedSuffixes()) {
        const QStringList files = dir.entryList({QStringLiteral("*.") + suffix},
                                                QDir::Files | QDir::Readable, QDir::Name);
        if (!files.isEmpty())
            return dir.absoluteFilePath(files.first());
    }
    return {};
}

// 开发时的图标目录：exe 可能在 build/<kit>/<build-type>/ 这类深层目录里，
// 所以从 exe 所在目录向上最多找 5 层，命中项目根下的 AI_Chat_icon 就返回。
QDir findIconDirNearExecutable()
{
    QDir dir(QCoreApplication::applicationDirPath());
    for (int depth = 0; depth < 5; ++depth) {
        const QDir candidate(dir.absoluteFilePath(QStringLiteral("AI_Chat_icon")));
        if (candidate.exists())
            return candidate;
        if (!dir.cdUp())
            break;
    }
    return {};
}

// 编译期由 CMake 的 qt_add_resources 嵌进 exe 的资源目录；没配置图标时它不存在。
QDir findIconDirInResources()
{
    const QDir dir(QStringLiteral(":/AI_Chat_icon"));
    return dir.exists() ? dir : QDir();
}

// 用图片路径构造图标并记录来源；图片读不出来（格式插件缺失、文件损坏）就当没找到。
bool tryLoadFrom(const QString &file, QIcon *icon)
{
    if (file.isEmpty())
        return false;
    const QIcon candidate(file);
    if (candidate.isNull())
        return false;
    *icon = candidate;
    lastSourcePath() = file;
    return true;
}

} // namespace

namespace AppIcon {

QIcon load()
{
    QIcon icon;

    // 先磁盘后资源：往 AI_Chat_icon 里换图后直接重跑 exe 就能看到效果，不用重新编译。
    if (tryLoadFrom(pickIconFile(findIconDirNearExecutable()), &icon))
        return icon;

    // 发行版只拷 exe 时没有外部目录，退回编译时嵌入的资源。
    if (tryLoadFrom(pickIconFile(findIconDirInResources()), &icon))
        return icon;

    lastSourcePath().clear();
    return {};
}

QString sourcePath()
{
    return lastSourcePath();
}

} // namespace AppIcon
