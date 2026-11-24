//给程序挂上应用图标，而不是默认图标
#include "AppIcon.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStringList>

namespace {

// 上次 load() 选中的图片来源，供 sourcePath() 返回。
QString &lastSourcePath()
{
    //用static，让path一直存在
    static QString path;
    return path;
}

// 支持的扩展名列表，按优先级排列：ico 在 Windows 标题栏/任务栏最清晰，png/svg 次之。
const QStringList &supportedSuffixes()
{
    static const QStringList suffixes{"ico", "png", "svg", "jpg", "jpeg", "bmp", "webp"};
    return suffixes;
}

// 在当前的实际目录里挑一张图标：先找固定名 app.<后缀>，
// 再按扩展名优先级找该格式下文件名排序第一的图，保证同一目录多次启动结果稳定。
QString pickIconFile(const QDir &dir)
{
    //传进来的文件夹不存在则直接返回空{}
    if (!dir.exists())
        return {};

    //对比是否存在app.<后缀>的图片文件
    for (const QString &suffix : supportedSuffixes()) {
        //filePath()把文件夹路径dir和文件名 QStringLiteral("app.") + suffix) 连起来形成文件路径
        const QFileInfo preferred(dir.filePath(QStringLiteral("app.") + suffix));
        //如果存在就返回这个路径
        if (preferred.isFile())
            return preferred.absoluteFilePath();
    }

    //上面找不到app.<后缀>，就接下来找别的图片
    //在文件夹里把所有后缀符合的图片按首字母排个队，找出排在第一名的
    for (const QString &suffix : supportedSuffixes()) {
        //用.entryList读取文件夹里的内容，并给列出一份名单，同时有条件
        //条件一，只要格式符合{QStringLiteral("*.") + suffix}的
        //条件二，只要具体文件（QDir::Files）而不是文件夹，且有权限读取（QDir::Readable）
        //条件三，按文件名的字母 A-Z 顺序排序
        const QStringList files = dir.entryList({QStringLiteral("*.") + suffix},
                                                QDir::Files | QDir::Readable, QDir::Name);
        //如果名单不是空的，拿出排在第一名的那个文件，返回他的绝对路径
        if (!files.isEmpty())
            return dir.absoluteFilePath(files.first());
    }

    //没找到任何图片，返回空{}
    return {};
}

// 开发时的发行版图标目录，exe 可能在 build/<kit>/<build-type>/ 这类深层目录里，
// 所以从 exe 所在目录向上最多找 5 层，命中项目根下的 AI_Chat_icon 就返回。
QDir findIconDirNearExecutable()
{
    //applicationDirPath()来获取当前运行的这个 .exe 文件所在的绝对路径
    QDir dir(QCoreApplication::applicationDirPath());

    //往上级找AI_Chat_icon，最多找五层，避免循环
    for (int depth = 0; depth < 5; ++depth) {
        //把当前所在的路径 + AI_Chat_icon 拼在一起，形成candidate
        const QDir candidate(dir.absoluteFilePath(QStringLiteral("AI_Chat_icon")));
        //存在就返回candidate，不存在就再往上一层找
        if (candidate.exists())
            return candidate;
        //不能再往上找了，比如到硬盘的最顶部，那就break结束循环
        if (!dir.cdUp())
            break;
    }
    //最后找不到，返回空}{}
    return {};
}

// 编译期由 CMake 的 qt_add_resources 嵌进 exe 的资源目录；没配置图标时它不存在。
QDir findIconDirInResources()
{
    //设定路径 :/AI_Chat_icon 为 dir
    const QDir dir(QStringLiteral(":/AI_Chat_icon"));
    // 存在这个内部目录 dir返回本身，不存在就返回一个空的QDir()
    return dir.exists() ? dir : QDir();
}

// 用图片路径构造图标并记录来源；图片读不出来（格式插件缺失、文件损坏）就当没找到。
bool tryLoadFrom(const QString &file, QIcon *icon)
{
    //如果传了空{}，就不存在，返回
    if (file.isEmpty())
        return false;

    //按给的路径找图
    const QIcon candidate(file);
    //查看找到的图文件是否为空，有无损坏
    if (candidate.isNull())
        return false;

    //将找到的图片放进传进来的*icon，再用lastSourcePath()传路径，同时返回true
    *icon = candidate;
    lastSourcePath() = file;
    return true;
}

}

namespace AppIcon {

QIcon load()
{
    QIcon icon;

    //先在实际位置找.exe，再找图片文件
    if (tryLoadFrom(pickIconFile(findIconDirNearExecutable()), &icon))
        return icon;

    //如果没找到，发行版只拷 exe 时没有外部目录，退回编译时嵌入的资源。
    if (tryLoadFrom(pickIconFile(findIconDirInResources()), &icon))
        return icon;

    //实在找不到，就放弃，清空掉存的路径
    lastSourcePath().clear();
    return {};
}

//对外提供的查询lastSourcePath()的接口
QString sourcePath()
{
    return lastSourcePath();
}

}
