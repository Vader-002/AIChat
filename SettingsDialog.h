// 设置对话框：只收集三个文本值（API Key / URL / 模型名），点"确定"后写进 SettingsManager。
// 调用关系：MainWindow::onOpenSettings 里 exec()，返回 Accepted 时才把新配置同步给 controller。
// 实现要点：三个 QLineEdit 在构造函数里建好；Key 用密码模式显示；Ok/Cancel 用 QDialogButtonBox。
#pragma once

#include <QDialog>

class QLineEdit;

class SettingsDialog : public QDialog
{
    Q_OBJECT
public:
    explicit SettingsDialog(QWidget *parent = nullptr);

private slots:
    // 把三个输入框当前内容（去掉首尾空白）写进 SettingsManager，然后关闭对话框。
    void onAccepted();

private:
    QLineEdit *m_apiKeyEdit;
    QLineEdit *m_apiUrlEdit;
    QLineEdit *m_modelEdit;
};
