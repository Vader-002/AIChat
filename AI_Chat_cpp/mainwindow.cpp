// 主窗口：只负责界面显示和事件转发，不碰网络请求也不碰数据库。
// 调用关系：用户操作 → 这里调用 ChatController；ChatController 的信号 → 这里刷新界面。
// 实现要点：左右分栏布局全部手写（mainwindow.ui 未参与构建，见 CMakeLists.txt）；
// 控件信号在构造函数里一次接好；聊天区在流式阶段只做纯文本追加，回复结束后再整体按 Markdown 重绘。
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
// 成员指针在初始化列表里置空，m_controller 以 this 为父对象 new 出来，随窗口一起销毁。
MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_inputEdit(nullptr)
    , m_sendButton(nullptr)
    , m_settingsButton(nullptr)
    , m_systemPromptButton(nullptr)
    , m_newSessionButton(nullptr)
    , m_delSessionButton(nullptr)
    , m_chatView(nullptr)
    , m_sessionList(nullptr)
    , m_controller(new ChatController(this))
{
    setWindowTitle("AI Chat");

    auto *central = new QWidget(this);
    setCentralWidget(central);

    auto *outerLayout = new QHBoxLayout(central);
    auto *splitter = new QSplitter(Qt::Horizontal, this);
    outerLayout->addWidget(splitter);

    // 左侧：上方「新建/删除」按钮行，下方会话列表占满剩余高度。
    auto *leftWidget = new QWidget(this);
    auto *leftLayout = new QVBoxLayout(leftWidget);
    leftLayout->setContentsMargins(0, 0, 0, 0);

    auto *leftTop = new QHBoxLayout();
    m_newSessionButton = new QPushButton("新建", this);
    m_delSessionButton = new QPushButton("删除", this);
    leftTop->addWidget(m_newSessionButton);
    leftTop->addWidget(m_delSessionButton);
    leftLayout->addLayout(leftTop);

    m_sessionList = new QListWidget(this);
    leftLayout->addWidget(m_sessionList, 1);

    splitter->addWidget(leftWidget);

    // 右侧：顶部工具栏（系统提示词 / 设置）→ 聊天显示区 → 底部输入区，
    // 聊天区拉伸因子为 1，窗口变大时多出来的空间全给它。
    auto *rightWidget = new QWidget(this);
    auto *rightLayout = new QVBoxLayout(rightWidget);
    rightLayout->setContentsMargins(0, 0, 0, 0);

    // 顶部工具栏：按钮靠右排列，左边留空。
    auto *topLayout = new QHBoxLayout();
    topLayout->addStretch();
    m_systemPromptButton = new QPushButton("系统提示词", this);
    topLayout->addWidget(m_systemPromptButton);
    m_settingsButton = new QPushButton("设置", this);
    topLayout->addWidget(m_settingsButton);
    rightLayout->addLayout(topLayout);

    // 聊天显示区：只读，但允许点开消息里的链接（默认会拦掉外部链接）。
    m_chatView = new QTextBrowser(this);
    m_chatView->setReadOnly(true);
    m_chatView->setOpenExternalLinks(true);
    rightLayout->addWidget(m_chatView, 1);

    // 输入区：输入框固定 80px 高，回车不直接发送，统一走「发送」按钮。
    auto *inputLayout = new QHBoxLayout();
    m_inputEdit  = new QPlainTextEdit(this);
    m_sendButton = new QPushButton("发送", this);
    m_inputEdit->setPlaceholderText("输入消息……");
    m_inputEdit->setFixedHeight(80);
    inputLayout->addWidget(m_inputEdit);
    inputLayout->addWidget(m_sendButton);
    rightLayout->addLayout(inputLayout);

    // 左栏宽度不随窗口变化，右栏吃掉多余宽度；setSizes 只是初始比例。
    splitter->addWidget(rightWidget);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({200, 600});

    // 按钮 → 窗口槽函数：全部在构造函数里一次接好，运行期不再动态连接。
    connect(m_sendButton, &QPushButton::clicked,
            this, &MainWindow::onSendClicked);
    connect(m_settingsButton, &QPushButton::clicked,
            this, &MainWindow::onOpenSettings);
    connect(m_systemPromptButton, &QPushButton::clicked,
            this, &MainWindow::onEditSystemPrompt);
    connect(m_newSessionButton, &QPushButton::clicked,
            this, &MainWindow::onNewSession);
    connect(m_delSessionButton, &QPushButton::clicked,
            this, &MainWindow::onDeleteSession);

    // 列表单击（currentRowChanged）切换会话；双击信号只给 item、拿不到行号，
    // 所以用 lambda 转 currentRow() 再调重命名槽。
    connect(m_sessionList, &QListWidget::currentRowChanged,
            this, &MainWindow::onSessionItemClicked);
    connect(m_sessionList, &QListWidget::itemDoubleClicked,
            this, [this](QListWidgetItem *) {
                onSessionItemDoubleClicked(m_sessionList->currentRow());
            });

    // controller → 界面：会话列表变化、切换加载历史、一次对话从开始到结束的各个阶段，各接一个槽。
    connect(m_controller, &ChatController::sessionsChanged,
            this, &MainWindow::refreshSessionList);
    // 删除当前会话时 sessionsChanged 先发、活动会话后换，只靠上面那个信号会算出 -1 高亮行；
    // 再听 activeSessionChanged 补一次刷新，切会话/删会话后的高亮才对得上。
    connect(m_controller, &ChatController::activeSessionChanged,
            this, &MainWindow::refreshSessionList);
    connect(m_controller, &ChatController::sessionLoaded,
            this, &MainWindow::onSessionLoaded);
    connect(m_controller, &ChatController::userMessageAdded,
            this, &MainWindow::onUserMessageAdded);
    connect(m_controller, &ChatController::aiMessageStarted,
            this, &MainWindow::onAiMessageStarted);
    connect(m_controller, &ChatController::aiChunkReceived,
            this, &MainWindow::onAiChunkReceived);
    connect(m_controller, &ChatController::errorOccurred,
            this, &MainWindow::onError);
    connect(m_controller, &ChatController::aiMessageFinished,
            this, &MainWindow::onAiMessageFinished);

    // 首次使用：没有 API Key 就提示并直接弹设置窗口；用户取消也照常启动，只是发送时会报错。
    if (SettingsManager::apiKey().isEmpty()) {
        QMessageBox::information(this, "首次使用",
                                 "还没有配置 API Key，请先在设置里填写。");
        onOpenSettings();
    }
    applySettingsToController();

    // 启动时先按已有会话刷新左栏；此时 m_updatingList 会挡住 setCurrentRow 引发的切换。
    refreshSessionList();

    // 首屏历史：ChatController 构造时界面还没连信号，那次 sessionLoaded 没人接收；
    // 这里按当前活动会话主动加载一次，否则启动后聊天区会一直是空白。
    if (!m_controller->activeSessionId().isEmpty()) {
        onSessionLoaded(
            m_controller->sessionMessages(m_controller->activeSessionId()));
    }

    resize(950, 650);
}

// 子控件和 controller 都以 this 为父对象，Qt 自动销毁，这里不需要手动清理。
MainWindow::~MainWindow() {}

// ---------- 发送 / 设置：把用户动作转给 ChatController ----------

// 取输入框纯文本并去掉首尾空白，空消息直接忽略（也避免误触发送产生空请求）。
void MainWindow::onSendClicked()
{
    QString text = m_inputEdit->toPlainText().trimmed();
    if (text.isEmpty()) return;

    m_inputEdit->clear();
    m_controller->sendUserMessage(text);
}

// 设置对话框是模态的；只有点「确定」返回 Accepted 才同步给 controller，取消则保持原配置。
void MainWindow::onOpenSettings()
{
    SettingsDialog dlg(this);
    if (dlg.exec() == QDialog::Accepted) {
        applySettingsToController();
    }
}

// 按会话设置系统提示词：先回填当前值，确定后写回 controller；留空表示该会话不用系统提示词。
void MainWindow::onEditSystemPrompt()
{
    QString current = m_controller->activeSystemPrompt();

    bool ok = false;
    QString text = QInputDialog::getMultiLineText(
        this,
        "系统提示词",
        "为该会话设定 AI 的角色（留空则不使用）：",
        current, &ok);

    if (ok) {
        m_controller->setActiveSystemPrompt(text.trimmed());
    }
}

// 设置窗口关闭后调用：把 SettingsManager 的最新值推给 controller，controller 再转给 AIProvider。
void MainWindow::applySettingsToController()
{
    m_controller->setApiKey(SettingsManager::apiKey());
    m_controller->setApiUrl(SettingsManager::apiUrl());
    m_controller->setModel (SettingsManager::model());
}

// ---------- 会话列表：增删改之后统一由 refreshSessionList 重建 ----------

// 新建会话：controller 建好后会发 sessionsChanged，左栏由 refreshSessionList 重建。
void MainWindow::onNewSession()
{
    m_controller->createSession();
}

// 删除当前会话：先确认有选中项，确认框里带上标题，防止误删别的会话。
void MainWindow::onDeleteSession()
{
    QString id = m_controller->activeSessionId();
    if (id.isEmpty()) return;

    QString title = m_controller->sessionTitle(id);
    auto ret = QMessageBox::question(this, "删除会话",
                                     QString("确定删除「%1」吗？").arg(title));
    if (ret == QMessageBox::Yes) {
        m_controller->deleteSession(id);
    }
}

// 单击切换会话。m_updatingList 为 true 表示选中项是程序改的（refreshSessionList 正在重建），
// 不能当成用户点击，否则会自己触发一次切换。
// 真实 id 存在 UserRole 里：行号会随增删变化，不能拿来标识会话。
void MainWindow::onSessionItemClicked(int row)
{
    if (m_updatingList) return;
    if (row < 0) return;

    auto *item = m_sessionList->item(row);
    if (!item) return;

    QString id = item->data(Qt::UserRole).toString();
    m_controller->switchSession(id);
}

// 双击重命名：整行双击后弹输入框，空名字不提交（trimmed 后为空则忽略）。
void MainWindow::onSessionItemDoubleClicked(int row)
{
    if (row < 0) return;
    auto *item = m_sessionList->item(row);
    if (!item) return;

    QString id   = item->data(Qt::UserRole).toString();
    QString name = item->text();

    bool ok = false;
    QString newName = QInputDialog::getText(
        this, "重命名会话", "会话名：",
        QLineEdit::Normal, name, &ok);
    if (ok && !newName.trimmed().isEmpty()) {
        m_controller->renameSession(id, newName.trimmed());
    }
}

// 列表整体重建：clear() 和 setCurrentRow() 都会发 currentRowChanged，
// 所以先置 m_updatingList 挡住，重建完再恢复，避免刷新过程中触发 switchSession。
void MainWindow::refreshSessionList()
{
    m_updatingList = true;
    m_sessionList->clear();

    QString activeId = m_controller->activeSessionId();
    const auto &sessions = m_controller->sessions();

    int activeRow = -1;
    for (int i = 0; i < sessions.size(); ++i) {
        auto *item = new QListWidgetItem(sessions[i].title, m_sessionList);
        item->setData(Qt::UserRole, sessions[i].id);
        if (sessions[i].id == activeId) {
            activeRow = i;
        }
    }

    if (activeRow >= 0) {
        m_sessionList->setCurrentRow(activeRow);
    }
    m_updatingList = false;
}

// 切换会话或回复结束时都会走到这里：清空聊天区，按历史顺序重绘整段对话。
// 重绘用 Markdown 渲染（appendMarkdownMessage），所以历史消息和刚结束的回复排版一致。
void MainWindow::onSessionLoaded(const QList<QJsonObject> &history)
{
    clearChatView();

    for (const QJsonObject &m : history) {
        QString role    = m["role"].toString();
        QString content = m["content"].toString();

        // timestamp 在 JSON 里存成字符串形式的秒级时间戳；缺字段则为 0，渲染时不显示时间。
        qint64 ts = 0;
        if (m.contains("timestamp")) {
            ts = m["timestamp"].toString().toLongLong();
        }

        // 只显示 user/assistant；system 等其余角色不进入聊天区。
        QString roleDisplay;
        if (role == "user")           roleDisplay = "你";
        else if (role == "assistant") roleDisplay = "AI";
        else                          continue;   // 跳过 system 等

        appendMarkdownMessage(roleDisplay, content, ts);
    }

    scrollToBottom();
}

// ---------- 消息显示：两种渲染方式 ----------
// 流式阶段用纯文本追加（appendLine / appendToCurrentLine），开销小、不用反复解析 Markdown；
// 回复结束后用 appendMarkdownMessage 整体重绘，排版才和最终效果一致。

// 用户消息立即显示：先纯文本追加一行（已做 HTML 转义），等 AI 回复结束时再整体重绘。
void MainWindow::onUserMessageAdded(const QString &content, qint64 timestamp)
{
    appendLine("你", content, timestamp);
}

// AI 开始回复：先追加一行"AI [时间]:"占位，后续 chunk 都接在它后面，形成打字机效果。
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
    QTextCursor cursor(m_chatView->document());
    cursor.movePosition(QTextCursor::End);

    // 非首条消息前插一个空块，给相邻两条消息留出视觉间隔。
    if (!m_chatView->document()->isEmpty()) {
        cursor.insertBlock();
    }

    // 角色前缀：今天的消息只显示时分，非今天的带上日期，避免旧消息看不出是哪天。
    QString timeStr;
    if (timestamp > 0) {
        QDateTime dt = QDateTime::fromSecsSinceEpoch(timestamp);
        QString t = (dt.date() == QDate::currentDate())
                        ? dt.toString("HH:mm")
                        : dt.toString("yyyy-MM-dd HH:mm");
        timeStr = QString(" <span style='color:#999; font-size:11px;'>[%1]</span>")
                      .arg(t);
    }

    cursor.insertHtml(QString("<b>%1</b>%2:").arg(
        role.toHtmlEscaped(), timeStr));

    // 正文：先交给临时 QTextDocument 解析 Markdown，再以 fragment 插入主文档，
    // 这样不用把整个聊天区重新 setHtml，已显示的内容不会被整体替换掉。
    if (!markdown.isEmpty()) {
        cursor.insertBlock();

        QTextDocument tmp;
        tmp.setMarkdown(markdown);

        QTextDocumentFragment frag(&tmp);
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
    QString timeStr;
    if (timestamp > 0) {
        QString t = QDateTime::fromSecsSinceEpoch(timestamp).toString("yyyy-MM-dd HH:mm");
        timeStr = QString(" <span style='color:#999; font-size:11px;'>[%1]</span>")
                      .arg(t);
    }

    QString safe = content.toHtmlEscaped().replace("\n", "<br>");
    QString html = QString("<p><b>%1</b>%2: %3</p>")
                       .arg(role.toHtmlEscaped(), timeStr, safe);

    m_chatView->append(html);
    scrollToBottom();
}

// 不换行，直接插到文档末尾（也就是当前行行尾），用于流式输出。
void MainWindow::appendToCurrentLine(const QString &text)
{
    QTextCursor cursor(m_chatView->document());
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(text);
    scrollToBottom();
}

void MainWindow::clearChatView()
{
    m_chatView->clear();
}

// QTextBrowser 追加内容后滚动条不会自动跟随到底，手动把滚动条拉到最大值。
void MainWindow::scrollToBottom()
{
    auto *bar = m_chatView->verticalScrollBar();
    bar->setValue(bar->maximum());
}
