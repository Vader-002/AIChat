# AIChat 构建配置：找 Qt6 → 登记源文件 → 链接模块 → 安装与部署规则。
# 只有构建逻辑，不含运行时配置；程序参数和 API 设置由 SettingsManager 负责。
cmake_minimum_required(VERSION 3.19)
# 项目名 AIChat，使用 C++（CXX 即 C++）；下面 Qt 的 CMake API 需要 3.19 以上。
project(AIChat LANGUAGES CXX)

# 依赖 Qt6 的三个模块：
# Widgets 负责桌面界面，Network 发 HTTP 请求对接 AI API，Sql 负责会话和消息的持久化。
# REQUIRED：任一模块找不到就直接配置失败；成功后得到 Qt6::Widgets / Qt6::Network / Qt6::Sql 供后面链接。
find_package(Qt6 REQUIRED COMPONENTS Widgets Network Sql)

# 统一项目标准与 Qt 自动处理：默认 C++17；
# AUTOMOC 处理 Q_OBJECT（生成 moc_*.cpp），AUTOUIC 处理 .ui 文件，AUTORCC 处理 .qrc 资源。
# 本项目没有用 .ui（布局全部手写），但开启自动处理无害，以后加资源文件也不用改配置。
qt_standard_project_setup()

# 可执行目标及其源文件。
# WIN32：Windows 下按 GUI 子系统链接，运行时不弹控制台窗口；MACOSX_BUNDLE：macOS 下生成 .app。
# 头文件也列进来，CMake 编译不需要它们，但 IDE 会把它们显示在项目树里，方便跳转。
qt_add_executable(AIChat
    WIN32 MACOSX_BUNDLE
    AI_Chat_cpp/main.cpp
    AI_Chat_cpp/mainwindow.cpp
    AI_Chat_h/mainwindow.h
    AI_Chat_h/AIProvider.h
    AI_Chat_cpp/AIProvider.cpp
    AI_Chat_h/ChatController.h
    AI_Chat_cpp/ChatController.cpp
    AI_Chat_h/SettingsManager.h
    AI_Chat_cpp/SettingsManager.cpp
    AI_Chat_h/SettingsDialog.h
    AI_Chat_cpp/SettingsDialog.cpp
    AI_Chat_h/Session.h
    AI_Chat_h/AppIcon.h
    AI_Chat_cpp/AppIcon.cpp
    AI_Chat_h/DatabaseManager.h
    AI_Chat_cpp/DatabaseManager.cpp

)

# 头文件统一放在 AI_Chat_h，源码里用 #include "xxx.h" 直接引用，
# 所以把该目录加进搜索路径，.cpp 和 .h 才能分目录存放。
target_include_directories(AIChat PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/AI_Chat_h
)

# 图标目录：配置时把 AI_Chat_icon 里的图片整体嵌进 Qt 资源（路径保持 ":/AI_Chat_icon/文件名"），
# 发行版只拷 exe 也能显示图标；运行时 AppIcon 会优先读磁盘目录，换图可以不重新编译。
# CONFIGURE_DEPENDS：以后增删图片，构建时会自动重新执行一次 CMake 配置。
file(GLOB APP_ICON_FILES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/AI_Chat_icon/*.ico"
    "${CMAKE_CURRENT_SOURCE_DIR}/AI_Chat_icon/*.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/AI_Chat_icon/*.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/AI_Chat_icon/*.jpg"
    "${CMAKE_CURRENT_SOURCE_DIR}/AI_Chat_icon/*.jpeg"
    "${CMAKE_CURRENT_SOURCE_DIR}/AI_Chat_icon/*.bmp"
    "${CMAKE_CURRENT_SOURCE_DIR}/AI_Chat_icon/*.webp"
)
if (APP_ICON_FILES)
    qt_add_resources(AIChat "app_icon"
        PREFIX "/"
        BASE "${CMAKE_CURRENT_SOURCE_DIR}/AI_Chat_icon"
        FILES ${APP_ICON_FILES}
    )
endif()

# 链接 find_package 找到的三个模块；PRIVATE 表示只本目标使用，不向依赖者传播。
target_link_libraries(AIChat PRIVATE
    Qt6::Widgets
    Qt6::Network
    Qt6::Sql
)

# 安装规则：Windows 可执行文件放到 ${CMAKE_INSTALL_BINDIR}（bin），
# macOS 的 .app 放到安装根目录，动态库放到 ${CMAKE_INSTALL_LIBDIR}（lib）。
install(TARGETS AIChat
    BUNDLE  DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

# 生成部署脚本：把可执行文件依赖的 Qt DLL（Windows）/ dylib（macOS）复制到安装目录，
# 让装好的程序在没有 Qt 的机器上也能直接运行。
# OUTPUT_SCRIPT 指定生成的脚本变量名；NO_UNSUPPORTED_PLATFORM_ERROR 让不支持的平台静默跳过而不是报错。
qt_generate_deploy_app_script(
    TARGET AIChat
    OUTPUT_SCRIPT deploy_script
    NO_UNSUPPORTED_PLATFORM_ERROR
)
# 把部署脚本挂到安装阶段执行，必须放在 install(TARGETS) 之后，否则目标还没安装。
install(SCRIPT ${deploy_script})
