#pragma once

#include "core/agent.h"

#include <QMenu>
#include <QPointer>
#include <QSystemTrayIcon>

class SettingsDialog;
class SetupDialog;

class Tray : public QObject {
    Q_OBJECT
public:
    explicit Tray(Agent &agent, QObject *parent = nullptr);
    void show();
    void openSettings();
    void openSetup();

private:
    void refresh();
    void ask(const QString &appId, const QString &name);

    Agent &m_agent;
    QSystemTrayIcon m_icon;
    QMenu m_menu;
    QAction *m_track;
    QAction *m_problem;
    QAction *m_spotify;
    QAction *m_pause;
    QAction *m_hide;
    QAction *m_copy;
    QPointer<SettingsDialog> m_settings;
    QPointer<SetupDialog> m_setup;
};
