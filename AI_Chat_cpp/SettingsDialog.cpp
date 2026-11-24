//设置界面，控制设置
#include "SettingsDialog.h"
#include "SettingsManager.h"

#include <QFormLayout>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QDialogButtonBox>
#include <QLabel>


//设置窗口
SettingsDialog::SettingsDialog(QWidget *parent)
    //继承自 QDialog（对话框基类）
    : QDialog(parent)
{
    //窗口标题和大小
    setWindowTitle("设置");
    setMinimumWidth(480);

    //三个输入内容（QLineEdit），apikey、apiurl和model

    //aiapikey
    //SettingsManager::apiKey() 是初始值（弹窗打开时，会从本地配置里读取上次保存的 key 填进去）
    m_apiKeyEdit = new QLineEdit(SettingsManager::apiKey(), this);
    //输入框变成了“密码模式”，输入的内容会变成黑圆点 ••••••，防偷看到 API Key
    m_apiKeyEdit->setEchoMode(QLineEdit::Password);
    //setPlaceholderText(...)，设置占位符，sk-...是常见aiapikey格式
    m_apiKeyEdit->setPlaceholderText("sk-...");

    //apiurl
    m_apiUrlEdit = new QLineEdit(SettingsManager::apiUrl(), this);
    m_apiUrlEdit->setPlaceholderText(
        "例：https://api.deepseek.com/chat/completions");

    //model
    m_modelEdit = new QLineEdit(SettingsManager::model(), this);
    m_modelEdit->setPlaceholderText("例：deepseek-flash");

    //QFormLayout（表单布局），“左边文字标签，右边输入框”排版
    //addRow(标签, 控件)，添加标签和控件
    auto *form = new QFormLayout();
    form->addRow("API Key:", m_apiKeyEdit);
    form->addRow("API URL:", m_apiUrlEdit);
    form->addRow("模型名:",  m_modelEdit);

    //底部提示文字
    auto *tip = new QLabel(
        "提示：修改后立即生效。API Key 目前以明文保存在本机。", this);
    tip->setWordWrap(true);
    //用类似CSS的语法设置灰色小字
    tip->setStyleSheet("color: #888; font-size: 11px;");


    //QDialogButtonBox()，标准按钮组
    auto *buttons = new QDialogButtonBox(
        //ok和cancel按钮
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    //连接两个按钮的信号
    //点“ok”发 accepted 信号，交给onAccepted 处理；点“cancel”发 rejected 信号，交给 reject()
    connect(buttons, &QDialogButtonBox::accepted,
            this, &SettingsDialog::onAccepted);
    connect(buttons, &QDialogButtonBox::rejected,
            this, &SettingsDialog::reject);


    //将三个部分组装成整体
    auto *mainLayout = new QVBoxLayout(this);
    mainLayout->addLayout(form);
    mainLayout->addWidget(tip);
    mainLayout->addWidget(buttons);
}

//点ok后进行修改
void SettingsDialog::onAccepted()
{

    //获取用户填写的字符串，
    //.trimmed() 非常重要，自动去掉用户复制粘贴时不小心带入的首尾空格。
    //API Key 里如果混入了一个空格，发给服务器会错误
    SettingsManager::setApiKey(m_apiKeyEdit->text().trimmed());
    SettingsManager::setApiUrl(m_apiUrlEdit->text().trimmed());
    SettingsManager::setModel (m_modelEdit->text().trimmed());

    //关闭弹窗，并返回 QDialog::Accepted 状态
    accept();
}
