// 程序入口，设置应用标识、初始化数据库，然后进入主界面的事件循环
//
#include "AppIcon.h"
#include "mainwindow.h"
#include "DatabaseManager.h"

#include <QApplication>
#include <QMessageBox>

int main(int argc, char *argv[])
{
    // Qt 6 默认启用高 DPI 缩放，不需要再设置 AA_EnableHighDpiScaling 之类的属性。
    QApplication a(argc, argv);

    // 决定 QSettings 的注册表位置与 QStandardPaths::AppDataLocation，必须先于建库和读配置执行。
    QApplication::setOrganizationName("MyCompany");
    QApplication::setApplicationName("AIChat");

    // 设给 QApplication 后主窗口、对话框和任务栏共用同一图标；AppIcon 自己会找磁盘目录或嵌入资源。
    QApplication::setWindowIcon(AppIcon::load());

    // 数据库打不开（目录不可写、驱动缺失等）程序无法工作：提示后返回1退出码。
    if (!DatabaseManager::init()) {
        //弹出一个独立带有红色错误图标的对话框，表示数据库初始化失败
        QMessageBox::critical(nullptr, "启动失败",
                              "无法初始化数据库，程序无法运行。");
        return 1;
    }

    // MainWindow 构造时从数据库加载会话；首次运行没有 API Key 会先弹设置对话框。
    MainWindow w;
    w.show();
    return QApplication::exec();
}
