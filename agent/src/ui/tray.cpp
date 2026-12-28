#include "ui/tray.h"

#include "ui/icons.h"
#include "ui/settings_dialog.h"
#include "ui/setup_dialog.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QMessageBox>
#include <QPushButton>
#include <QStyleHints>

namespace {
/// Menus read "&" as a shortcut marker, and long titles make them huge.
QString forMenu(const QString &text)
{
    QString shown = text.size() > 60 ? text.left(59) + QChar(0x2026) : text;
    return shown.replace('&', "&&");
}

void bringUp(QWidget *window)
{
    window->show();
    window->raise();
    window->activateWindow();
}
}

Tray::Tray(Agent &agent, QObject *parent) : QObject(parent), m_agent(agent)
{
    m_track = m_menu.addAction(QString());
    m_track->setEnabled(false);
    m_problem = m_menu.addAction(QString());
    connect(m_problem, &QAction::triggered, this, &Tray::openSettings);
    m_spotify = m_menu.addAction("Reconnect Spotify…");
    connect(m_spotify, &QAction::triggered, this, [this] {
        QDesktopServices::openUrl(QUrl(m_agent.settings().server() + "/setup"));
    });
    m_menu.addSeparator();
    m_pause = m_menu.addAction("Pause sharing");
    m_pause->setCheckable(true);
    connect(m_pause, &QAction::toggled, &m_agent, &Agent::setSharingPaused);
    m_hide = m_menu.addAction("Hide current track");
    connect(m_hide, &QAction::triggered, &m_agent, &Agent::hideCurrentTrack);
    m_menu.addSeparator();
    m_copy = m_menu.addAction("Copy website code");
    connect(m_copy, &QAction::triggered, this,
            [this] { QGuiApplication::clipboard()->setText(m_agent.settings().embedCode()); });
    connect(m_menu.addAction("Settings…"), &QAction::triggered, this, &Tray::openSettings);
    connect(m_menu.addAction("Quit Earshot"), &QAction::triggered, qApp, &QCoreApplication::quit);

    m_icon.setContextMenu(&m_menu);
    connect(&m_agent, &Agent::changed, this, &Tray::refresh);
    connect(&m_agent, &Agent::newApp, this, &Tray::ask);
    connect(qApp->styleHints(), &QStyleHints::colorSchemeChanged, this, &Tray::refresh);
    refresh();
}

void Tray::show()
{
    m_icon.show();
    if (!m_agent.settings().isConfigured()) openSetup();
}

void Tray::refresh()
{
    const auto song = m_agent.tracker().current();
    const bool hidden = m_agent.tracker().isCurrentHidden();
    const bool paused = m_agent.settings().sharingPaused();
    QString text = "Nothing playing";
    if (song) {
        text = song->artist.isEmpty() ? song->title : song->title + " by " + song->artist;
        if (hidden) text.prepend("Hidden: ");
        else if (!m_agent.tracker().isPlaying()) text.prepend("Last: ");
    }
    m_track->setText(forMenu(text));

    const Reporter::Status status = m_agent.reporter().status();
    const bool fine = status == Reporter::Status::Ok || status == Reporter::Status::Connecting;
    m_problem->setVisible(!fine);
    m_problem->setText(status == Reporter::Status::NotSetUp ? "Set up Earshot…"
                       : status == Reporter::Status::BadToken ? "This computer is no longer connected…"
                                                              : "Offline, trying again soon…");
    m_spotify->setVisible(m_agent.reporter().spotifyNeedsReconnect());
    {
        const QSignalBlocker blocker(m_pause);
        m_pause->setChecked(paused);
    }
    m_hide->setEnabled(song && !hidden);
    m_copy->setEnabled(m_agent.settings().isConfigured());
    m_icon.setIcon(trayIcon(!paused && fine));
    m_icon.setToolTip(paused ? "Earshot: sharing paused" : "Earshot: " + text);
}

void Tray::openSettings()
{
    if (!m_agent.settings().isConfigured()) return openSetup();
    if (!m_settings) {
        m_settings = new SettingsDialog(m_agent);
        m_settings->setAttribute(Qt::WA_DeleteOnClose);
        connect(m_settings, &SettingsDialog::setupWanted, this, &Tray::openSetup);
    }
    bringUp(m_settings);
}

void Tray::openSetup()
{
    if (!m_setup) {
        m_setup = new SetupDialog(m_agent);
        m_setup->setAttribute(Qt::WA_DeleteOnClose);
    }
    bringUp(m_setup);
}

void Tray::ask(const QString &appId, const QString &name)
{
    auto *box = new QMessageBox(QMessageBox::Question, "Earshot",
                                QString("Share what %1 plays on your site?").arg(name));
    box->setTextFormat(Qt::PlainText);
    box->setInformativeText("You can change this later in Settings.");
    QAbstractButton *share = box->addButton("Share", QMessageBox::AcceptRole);
    QPushButton *ignore = box->addButton("Don't Share", QMessageBox::RejectRole);
    box->setDefaultButton(ignore);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setWindowFlag(Qt::WindowStaysOnTopHint);
    // Do not take the keyboard away from whatever the person is doing.
    box->setAttribute(Qt::WA_ShowWithoutActivating);
    connect(box, &QMessageBox::finished, &m_agent, [this, box, share, appId, name] {
        if (box->clickedButton() == share) m_agent.setAppShared(appId, name, true);
    });
    box->show();
}
