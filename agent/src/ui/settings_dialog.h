#pragma once

#include "core/agent.h"

#include <QDialog>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(Agent &agent, QWidget *parent = nullptr);

private:
    void connectToServer();
    void refresh();
    void fillApps();

    Agent &m_agent;
    QLineEdit *m_server;
    QLineEdit *m_token;
    QPushButton *m_connect;
    QLabel *m_status;
    QLabel *m_method;
    QVBoxLayout *m_apps;
    QHash<QString, QCheckBox *> m_appBoxes;
    QCheckBox *m_autostart;
};
