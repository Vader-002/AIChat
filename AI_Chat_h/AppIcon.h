#pragma once

#include <QIcon>
#include <QString>

// 应用图标的加载入口：把 AI_Chat_icon 目录里的任意一张图片变成窗口图标。
// 调用关系：main.cpp 创建 QApplication 后调用一次 load()，setWindowIcon 给应用，
// 之后所有窗口/对话框/任务栏都用这张图，界面代码里不需要再关心图标。
// 实现要点：运行时先扫 exe 附近的 AI_Chat_icon 目录（换图不用重新编译），
// 再退回编译期嵌入的 Qt 资源（发行版只拷 exe 时靠它）。
namespace AppIcon {

// 返回可用的图标；目录里没有图或图片读不出来时返回空 QIcon，此时保持 Qt 默认图标。
QIcon load();

// 返回 load() 实际选中的图片来源（磁盘路径或 ":/AI_Chat_icon/文件名"），用于排查问题；
// 没有选中任何图片时返回空字符串。
QString sourcePath();

} // namespace AppIcon
