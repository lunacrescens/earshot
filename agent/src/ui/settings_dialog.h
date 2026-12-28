#pragma once

#include "core/agent.h"

#include <QDialog>

class QCheckBox;
class QLabel;
class QPushButton;
class QVBoxLayout;

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(Agent &agent, QWidget *parent = nullptr);

signals:
    void setupWanted();

private:
    void refresh();
    void fillApps();

    Agent &m_agent;
    QLabel *m_server;
    QPushButton *m_copy;
    QLabel *m_status;
    QLabel *m_method;
    QVBoxLayout *m_apps;
    QHash<QString, QCheckBox *> m_appBoxes;
    QCheckBox *m_autostart;
};
