// 主窗口，只负责界面显示和事件转发，不碰网络请求也不碰数据库

#include "mainwindow.h"
#include "ChatController.h"
#include "SettingsManager.h"
#include "SettingsDialog.h"


// 控件和布局类只在 .cpp 里 include；mainwindow.h 用前置声明，避免给每个包含者都拖进 QtWidgets 头。
#include <QWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QSplitter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTextBrowser>
#include <QListWidget>
#include <QScrollBar>
#include <QTextCursor>
#include <QMessageBox>
#include <QInputDialog>
#include <QJsonObject>
#include <QDateTime>
#include <QTextDocument>
#include <QTextDocumentFragment>
#include <QDateTime>
#include <QDate>


// 构造函数固定按「建控件 → 连信号 → 首次配置 → 刷列表」的顺序执行，
// 保证信号接好之后才可能出现由 controller 引发的界面刷新。
MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    //将要用到的界面组件的指针全部先置为 nullpter，避免野指针
    , m_inputEdit(nullptr)
    , m_sendButton(nullptr)
    , m_settingsButton(nullptr)
    , m_systemPromptButton(nullptr)
    , m_newSessionButton(nullptr)
    , m_delSessionButton(nullptr)
    , m_chatView(nullptr)
    , m_sessionList(nullptr)
    //new 一个 ChatController 对象，把它的地址赋值给指针 m_controller，以 this 为父对象，随着窗口销毁时候销毁
    , m_controller(new ChatController(this))
{
    // 设置窗口的标题文字
    setWindowTitle("AI Chat");

    // 创建一个空白的白板，叫central
    auto *central = new QWidget(this);
    // 把白板铺满整个主窗口
    setCentralWidget(central);

    //水平布局，把东西从左到右排成一排，铺在central上
    auto *outerLayout = new QHBoxLayout(central);
    //一个可以左右可以拖拽的分割器，将界面分为左右两边的一条线
    auto *splitter = new QSplitter(Qt::Horizontal, this);
    //分割线放进水平布局
    outerLayout->addWidget(splitter);

    // 左侧：上方 新建/删除 按钮行，下方会话列表占满剩余高度。
    //新建左侧框架
    auto *leftWidget = new QWidget(this);
    //采用垂直布局
    auto *leftLayout = new QVBoxLayout(leftWidget);
    //布局边缘到布局内部子控件之间的空白距离设为 0
    leftLayout->setContentsMargins(0, 0, 0, 0);

    //左侧 新建/删除 按钮行框架，水平布局
    auto *leftTop = new QHBoxLayout();
    //创建按钮
    m_newSessionButton = new QPushButton("新建", this);
    m_delSessionButton = new QPushButton("删除", this);
    //按钮放进按钮行框架
    leftTop->addWidget(m_newSessionButton);
    leftTop->addWidget(m_delSessionButton);
    //按钮行框架放进左侧框架
    leftLayout->addLayout(leftTop);

    //准备左侧的聊天列表框架
    m_sessionList = new QListWidget(this);
    //把聊天列表框架放进左侧框架
    leftLayout->addWidget(m_sessionList, 1);

    //把整个左侧框架放进分割器
    splitter->addWidget(leftWidget);

    // 右侧：顶部工具栏（系统提示词 / 设置） 中间聊天显示区  底部输入区，
    // 聊天区拉伸因子为 1，窗口变大时多出来的空间全给它。
    auto *rightWidget = new QWidget(this);
    auto *rightLayout = new QVBoxLayout(rightWidget);
    rightLayout->setContentsMargins(0, 0, 0, 0);

    // 顶部工具栏：按钮靠右排列，左边留空。
    // 这是一个“弹簧”，把后面的按钮往右边挤，实现按钮靠右
    auto *topLayout = new QHBoxLayout();
    topLayout->addStretch();
    //创建按钮
    m_systemPromptButton = new QPushButton("系统提示词", this);
    topLayout->addWidget(m_systemPromptButton);
    m_settingsButton = new QPushButton("设置", this);
    topLayout->addWidget(m_settingsButton);
    //把顶部工具栏放进右侧框架
    rightLayout->addLayout(topLayout);

    // 聊天显示区：只读，但允许点开消息里的链接（默认会拦掉外部链接）。
    // 用来显示聊天记录的控件
    m_chatView = new QTextBrowser(this);
    //设置为只读
    m_chatView->setReadOnly(true);
    // 允许点击里面的网页链接
    m_chatView->setOpenExternalLinks(true);
    //把聊天显示区放进右侧框架，设置伸缩因子为1，使得窗口变大时，大小变大的部分全是聊天区
    rightLayout->addWidget(m_chatView, 1);

    // 输入区：输入框固定 80px 高，回车不直接发送，发送功能统一走「发送」按钮，避免想换行结果发送了
    // 输入框和发送按钮横向排
    auto *inputLayout = new QHBoxLayout();
    // 多行输入框，用QPlainTextEdit()
    m_inputEdit  = new QPlainTextEdit(this);
    //新建按钮
    m_sendButton = new QPushButton("发送", this);
    // 没字的时候，输入框显示的灰色提示
    m_inputEdit->setPlaceholderText("输入消息……");
    // 固定高度 80 像素
    m_inputEdit->setFixedHeight(80);
    //放进右侧框架
    inputLayout->addWidget(m_inputEdit);
    inputLayout->addWidget(m_sendButton);
    rightLayout->addLayout(inputLayout);
    //右侧框架放进分割器
    splitter->addWidget(rightWidget);

    // 左侧（索引0）：不随窗口变大而变宽
    splitter->setStretchFactor(0, 0);
    // 右侧（索引1）：吃掉所有多出来的宽度
    splitter->setStretchFactor(1, 1);
    // 初始大小：左边 200 像素，右边 600 像素，中等大小窗口
    splitter->setSizes({200, 600});

    // 按钮 → 窗口槽函数：全部在构造函数里一次接好，运行期不再动态连接。

    //发送按钮被点击发送clicked，窗口收到后调用onSendClicked函数，下面类似
    connect(m_sendButton, &QPushButton::clicked,
            this, &MainWindow::onSendClicked);
    //设置按钮
    connect(m_settingsButton, &QPushButton::clicked,
            this, &MainWindow::onOpenSettings);
    //提示词按钮
    connect(m_systemPromptButton, &QPushButton::clicked,
            this, &MainWindow::onEditSystemPrompt);
    //新建对话按钮
    connect(m_newSessionButton, &QPushButton::clicked,
            this, &MainWindow::onNewSession);
    //删除按钮
    connect(m_delSessionButton, &QPushButton::clicked,
            this, &MainWindow::onDeleteSession);


    // 列表单击（currentRowChanged）切换会话，双击信号只给 item、拿不到行号，
    //单击会话按钮
    connect(m_sessionList, &QListWidget::currentRowChanged,
            this, &MainWindow::onSessionItemClicked);
    //双击会话按钮，但用lambda表达式
    connect(m_sessionList, &QListWidget::itemDoubleClicked,
            this, [this](QListWidgetItem *) {
                onSessionItemDoubleClicked(m_sessionList->currentRow());
            });

    // controller → 界面：会话列表变化、切换加载历史、一次对话从开始到结束的各个阶段，各接一个槽。


    // 删除当前会话时 sessionsChanged 先发、活动会话后换，只靠上面那个信号会算出 -1 高亮行；
    // 再听 activeSessionChanged 补一次刷新，切会话/删会话后的高亮才对得上。

    // 当后台的会话列表发生改变时（新建/删除/改名），刷新左边的列表
    connect(m_controller, &ChatController::sessionsChanged,
            this, &MainWindow::refreshSessionList);
    // 当当前打开的对话发生改变时，刷新左边的列表
    connect(m_controller, &ChatController::activeSessionChanged,
            this, &MainWindow::refreshSessionList);
    // 当后台成功加载了某个会话的历史记录时，把聊天区重绘
    connect(m_controller, &ChatController::sessionLoaded,
            this, &MainWindow::onSessionLoaded);
    // 用户点击发送后，将用户已发送的消息，以聊天气泡显示在历史聊天界面里
    connect(m_controller, &ChatController::userMessageAdded,
            this, &MainWindow::onUserMessageAdded);
    //  AI 接到问题，刚开始准备回答，新建一个空白的聊天气泡
    connect(m_controller, &ChatController::aiMessageStarted,
            this, &MainWindow::onAiMessageStarted);
    // 把刚收到的AI回复的Chunk，贴到AI回复空白聊天气泡的最后面，这里在实际实现流式输出的效果
    connect(m_controller, &ChatController::aiChunkReceived,
            this, &MainWindow::onAiChunkReceived);
    // AI回复失败的报错
    connect(m_controller, &ChatController::errorOccurred,
            this, &MainWindow::onError);
    // AI回复的Chunk全部输出完毕后，再一次性把回复的渲染成
    connect(m_controller, &ChatController::aiMessageFinished,
            this, &MainWindow::onAiMessageFinished);


    // 首次使用：没有 API Key 就提示并直接弹设置窗口；用户取消也照常启动，只是发送时会报错。
    if (SettingsManager::apiKey().isEmpty()) {
        QMessageBox::information(this, "首次使用",
                                 "还没有配置 API Key，请先在设置里填写。");
        onOpenSettings();
    }
    // 把配置塞给后台
    applySettingsToController();

    // 启动时先按已有会话刷新左栏
    refreshSessionList();

    // 首屏历史：ChatController 构造时界面还没连信号，那次 sessionLoaded 没人接收；
    // 这里按当前活动会话主动加载一次，否则启动后聊天区会一直是空白。
    if (!m_controller->activeSessionId().isEmpty()) {
        onSessionLoaded(
            m_controller->sessionMessages(m_controller->activeSessionId()));
    }
    //设置默认窗口初始大小
    resize(950, 650);
}

// 子控件和 controller 都以 this 为父对象，Qt 自动销毁，这里不需要手动清理。
MainWindow::~MainWindow() {}

// ---------- 发送 / 设置：把用户动作转给 ChatController ----------

// 取输入框纯文本并去掉首尾空白，空消息直接忽略（也避免误触发送产生空请求）。
void MainWindow::onSendClicked()
{
    // 获取文本并去掉首尾空格
    QString text = m_inputEdit->toPlainText().trimmed();
    // 空消息不处理
    if (text.isEmpty()) return;

    // 清空输入框
    m_inputEdit->clear();
    // 发送给后台
    m_controller->sendUserMessage(text);
}

// 设置对话框是模态的；只有点「确定」返回 Accepted 才同步给 controller，取消则保持原配置。
void MainWindow::onOpenSettings()
{
    // 在栈上创建弹窗对象
    SettingsDialog dlg(this);
    // 此处阻塞运行，直到用户操作完设置，避免设置中途用户进行别的以外操作
    if (dlg.exec() == QDialog::Accepted) {
        // 如果点了“确定”，同步设置
        applySettingsToController();
    }
}

// 按会话设置系统提示词：先回填当前值，确定后写回 controller；留空表示该会话不用系统提示词。
void MainWindow::onEditSystemPrompt()
{
    // 获取本次修改前的提示词
    QString current = m_controller->activeSystemPrompt();

    bool ok = false;
    // 弹出一个多行输入框
    QString text = QInputDialog::getMultiLineText(
        this,
        "系统提示词",
        "为该会话设定 AI 的角色（留空则不使用）：",
        current, &ok);

    if (ok) {
        m_controller->setActiveSystemPrompt(text.trimmed());
    }
}

// 设置窗口关闭后调用：把 SettingsManager设置的最新值（apikey、apiurl和model等）推给 controller。controller 再转给 AIProvider。
void MainWindow::applySettingsToController()
{
    m_controller->setApiKey(SettingsManager::apiKey());
    m_controller->setApiUrl(SettingsManager::apiUrl());
    m_controller->setModel (SettingsManager::model());
}

// ---------- 会话列表：增删改之后统一由 refreshSessionList 重建 ----------

// 新建会话，交给ChatController.cpp做
void MainWindow::onNewSession()
{
    m_controller->createSession();
}

// 删除当前会话：先确认有选中项，确认框里带上标题，防止误删别的会话。
void MainWindow::onDeleteSession()
{
    //获取当前会话的id，如果没有选中会话就返回避免乱删东西出错
    QString id = m_controller->activeSessionId();
    if (id.isEmpty()) return;

    //获取这个聊天的名字，再向用户确认是否删除
    QString title = m_controller->sessionTitle(id);
    auto ret = QMessageBox::question(this, "删除会话",
                                     QString("确定删除「%1」吗？").arg(title));
    //如果用户点的是“是（Yes）”，那就真正执行删除操作如果用户点的是“是（Yes）”，那就真正执行删除操作
    if (ret == QMessageBox::Yes) {
        m_controller->deleteSession(id);
    }
}

// 单击切换会话。m_updatingList 为 true 表示选中项是程序改的（refreshSessionList 正在重建），
// 不能当成用户点击，否则会自己触发一次切换。
// 真实 id 存在 UserRole 里：行号会随增删变化，不能拿来标识会话。
void MainWindow::onSessionItemClicked(int row)
{
    // refreshSessionList()重建列表会自动触发选中事件。为了防止“重建列表”被误认为是“用户点击了”，用一个布尔变量开关挡住进行防抖
    if (m_updatingList) return;
    //只要行号小于0，说明没点到有效目标，如点在了列表下方的空白区域，直接结束
    if (row < 0) return;

    // 点了一个合法的行号，去列表（m_sessionList）里，获取对应的那个“列表项实体”（item），不存在就结束
    auto *item = m_sessionList->item(row);
    if (!item) return;

    // 从 UserRole 里取真实的 ID
    QString id = item->data(Qt::UserRole).toString();
    //切换到对应 ID的对话
    m_controller->switchSession(id);
}

// 双击重命名：整行双击后弹输入框，空名字不提交（trimmed 后为空则忽略）。
void MainWindow::onSessionItemDoubleClicked(int row)
{
    //同上类似
    if (row < 0) return;
    auto *item = m_sessionList->item(row);
    if (!item) return;

    QString id   = item->data(Qt::UserRole).toString();
    QString name = item->text();

    //弹出单行输入框，判断用户点了确定且新名字不是空字符串，然后修改
    bool ok = false;
    QString newName = QInputDialog::getText(
        this, "重命名会话", "会话名：",
        QLineEdit::Normal, name, &ok);
    // !newName.trimmed().isEmpty()检测是否为空
    if (ok && !newName.trimmed().isEmpty()) {
        m_controller->renameSession(id, newName.trimmed());
    }
}

// 列表整体重建：clear() 和 setCurrentRow() 都会发 currentRowChanged，
// 所以先置 m_updatingList 挡住，重建完再恢复，避免刷新过程中触发 switchSession。
void MainWindow::refreshSessionList()
{
    // 把防抖开关打开
    m_updatingList = true;
    // 清空列表
    m_sessionList->clear();

    // 获得当前在看哪个会话的ID
    QString activeId = m_controller->activeSessionId();
    // 获取后台所有会话的列表数据
    const auto &sessions = m_controller->sessions();

    // 用来记录当前选中的是第几行对话，为for循环里的i
    int activeRow = -1;
    for (int i = 0; i < sessions.size(); ++i) {
        auto *item = new QListWidgetItem(sessions[i].title, m_sessionList);
        item->setData(Qt::UserRole, sessions[i].id);
        if (sessions[i].id == activeId) {
            activeRow = i;
        }
    }

    // 点亮当前行对话
    if (activeRow >= 0) {
        m_sessionList->setCurrentRow(activeRow);
    }
    // 把防抖开关关上
    m_updatingList = false;
}

// 切换会话或回复结束时都会走到这里：清空聊天区，按历史顺序重绘整段对话。
// 重绘用 Markdown 渲染（appendMarkdownMessage），所以历史消息和刚结束的回复排版一致。
void MainWindow::onSessionLoaded(const QList<QJsonObject> &history)
{
    // 先清空屏幕，准备迎接新的历史记录
    clearChatView();

    // 遍历 history 的 JSON 数组
    for (const QJsonObject &m : history) {
        // 提取角色：是用户还是AI？
        QString role    = m["role"].toString();

        // 提取聊天内容：说了什么话？
        QString content = m["content"].toString();

        // 显示聊天记录的发送时间
        // timestamp 在 JSON 里存成字符串形式的秒级时间戳
        // 添加记录聊天记录前的功能前，部分对话的时间是缺失的，或者别的原因丢失了时间的数据，时间缺字段则为 0，渲染时不显示时间。
        qint64 ts = 0;
        if (m.contains("timestamp")) {
            ts = m["timestamp"].toString().toLongLong();
        }

        // 只显示 user/assistant；system 等其余角色不进入聊天区。
        QString roleDisplay;
        if (role == "user")           roleDisplay = "你";
        else if (role == "assistant") roleDisplay = "AI";

        // 跳过 system 等
        else                          continue;

        // 把内容画到屏幕上
        appendMarkdownMessage(roleDisplay, content, ts);
    }

    // 调用 scrollToBottom()，把滚动条强制拉到最下面，一眼就能看到最新的一句话
    scrollToBottom();
}

// ---------- 消息显示：两种渲染方式 ----------
// 流式阶段用纯文本追加（appendLine / appendToCurrentLine），开销小、不用反复解析 Markdown；
// 回复结束后用 appendMarkdownMessage 整体重绘，排版才和最终效果一致。

// 用户消息立即显示
void MainWindow::onUserMessageAdded(const QString &content, qint64 timestamp)
{
    appendLine("你", content, timestamp);
}

// AI 开始回复，先追加一行"AI [时间]:"占位，后续 chunk 都接在它后面，形成打字机效果。
void MainWindow::onAiMessageStarted(qint64 timestamp)
{
    appendLine("AI", "", timestamp);
}

// 每个流式 chunk 直接插到当前行尾，不做 HTML/Markdown 解析，避免整篇文档重复重排。
void MainWindow::onAiChunkReceived(const QString &chunk)
{
    appendToCurrentLine(chunk);
}

// 流式结束：从 controller 取整个会话历史重绘一遍，
// 把流式期间的纯文本换成 Markdown 排版（代码块、列表、加粗等这时才生效）。
void MainWindow::onAiMessageFinished()
{
    onSessionLoaded(
        m_controller->sessionMessages(m_controller->activeSessionId()));
}

// 把一条消息以 Markdown 形式插到文档末尾。调用前文档要么为空、要么已是历史前缀，
// 这里只追加不重建，所以重建整段对话时开销是线性的。
void MainWindow::appendMarkdownMessage(const QString &role,
                                       const QString &markdown,
                                       qint64 timestamp)
{
    //创建了一个光标对象，名字叫 cursor，并把它绑定到聊天框底层的文档数据上且是文档最末尾处
    QTextCursor cursor(m_chatView->document());
    cursor.movePosition(QTextCursor::End);

    // 非首条消息前插一个空块，给相邻两条消息留出视觉间隔。
    if (!m_chatView->document()->isEmpty()) {
        cursor.insertBlock();
    }

    // 角色前缀：今天的消息只显示时分，非今天的带上日期，避免旧消息看不出是哪天。
    //先创建一个空字符串timeStr来准备显示时间
    QString timeStr;
    //大于0说明有真实时间所以显示，若为0则不显示
    if (timestamp > 0) {
        //fromSecsSinceEpoch()拿着获得的timestamp在时间轴上量一下，算出具体的年月日时分秒
        QDateTime dt = QDateTime::fromSecsSinceEpoch(timestamp);
        //剥离出日期部分并且获取电脑当前真实的日期（今天），看是否一样
        QString t = (dt.date() == QDate::currentDate())
                        //一样，是今天，转化显示"HH:mm"
                        ? dt.toString("HH:mm")
                        //不一样，不是今天，转化显示"yyyy-MM-dd HH:mm"
                        : dt.toString("yyyy-MM-dd HH:mm");
        //以html形式显示，用<span>标签，把文字颜色（color）设为 #999（浅灰色），把字体大小设为 11px，比较小的字号
        timeStr = QString(" <span style='color:#999; font-size:11px;'>[%1]</span>")
                      .arg(t);
    }

    //把名字和时间写出，%1为角色，%2为前面处理出来的时间timeStr
    cursor.insertHtml(QString("<b>%1</b>%2:").arg(
        role.toHtmlEscaped(), timeStr));

    // 正文：先交给临时 QTextDocument 解析 Markdown，再以 fragment 插入主文档，
    // 这样不用把整个聊天区重新 setHtml，已显示的内容不会被整体替换掉。
    if (!markdown.isEmpty()) {
        // 换行，准备写正文
        cursor.insertBlock();

        //拿一张“草稿纸”
        QTextDocument tmp;
        //在草稿纸上解析 Markdown格式得到tmp
        tmp.setMarkdown(markdown);
        //把 tmp 里的所有文字、排版、格式，全部提取并打包进一个名叫 frag 的片段对象
        QTextDocumentFragment frag(&tmp);
        //把frag写出
        cursor.insertFragment(frag);
    }
}

// 错误也走普通消息通道，用"错误"当角色名；不弹窗，避免打断用户正在看的对话。
void MainWindow::onError(const QString &error)
{
    appendLine("错误", error);
}

// 纯文本追加一行：先做 HTML 转义防注入，再把换行转成 <br>，
// 时间统一用完整格式（重绘成 Markdown 时才会切换成"今天只显时分"）。
void MainWindow::appendLine(const QString &role, const QString &content,
                            qint64 timestamp)
{
    //先创建一个空字符串timeStr来准备显示时间
    QString timeStr;
    //大于0说明有真实时间所以显示，若为0则不显示
    if (timestamp > 0) {
        //fromSecsSinceEpoch()拿着获得的timestamp在时间轴上量一下，算出具体的年月日时分秒
        QString t = QDateTime::fromSecsSinceEpoch(timestamp).toString("yyyy-MM-dd HH:mm");
        //以html形式显示，用<span>标签，把文字颜色（color）设为 #999（浅灰色），把字体大小设为 11px，比较小的字号
        timeStr = QString(" <span style='color:#999; font-size:11px;'>[%1]</span>")
                      .arg(t);
    }

    //把用户输入内容的所有的特殊符号（<、>、&、"）转义成安全的纯文本，避免识别为html标签去执行
    //同时把纯文本的换行符 \n，替换成 HTML 的专属换行标签 <br>。这样，聊天框才能正确识别出换行
    QString safe = content.toHtmlEscaped().replace("\n", "<br>");
    //显示输出
    QString html = QString("<p><b>%1</b>%2: %3</p>")
                       .arg(role.toHtmlEscaped(), timeStr, safe);
    m_chatView->append(html);
    //滚动到底部
    scrollToBottom();
}

// 不换行，直接插到文档末尾（也就是当前行行尾），用于流式输出。
void MainWindow::appendToCurrentLine(const QString &text)
{
    //创建了一个光标对象，名字叫 cursor，并把它绑定到聊天框底层的文档数据上且是文档最末尾处
    QTextCursor cursor(m_chatView->document());
    cursor.movePosition(QTextCursor::End);
    //把输入的流式内容写到已有内容末尾
    cursor.insertText(text);
    //滚动到底部
    scrollToBottom();
}

void MainWindow::clearChatView()
{
    m_chatView->clear();
}

// QTextBrowser 追加内容后滚动条不会自动跟随到底，手动把滚动条拉到最大值。
void MainWindow::scrollToBottom()
{
    //把verticalScrollBar()（垂直滚动条）交给bar控制
    auto *bar = m_chatView->verticalScrollBar();
    //强行把滚动条的当前位置，设置成最大值
    //对于verticalScrollBar()，最大为底部，0为顶部，则此处为划到底部
    bar->setValue(bar->maximum());
}
