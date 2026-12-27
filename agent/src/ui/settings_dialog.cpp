#include "ui/settings_dialog.h"

#include "platform/autostart.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QVBoxLayout>

SettingsDialog::SettingsDialog(Agent &agent, QWidget *parent) : QDialog(parent), m_agent(agent)
{
    setWindowTitle("Earshot Settings");
    setMinimumWidth(460);
    const Settings &settings = agent.settings();

    m_server = new QLineEdit(settings.server());
    m_server->setPlaceholderText("https://earshot.example.workers.dev");
    m_token = new QLineEdit(settings.token());
    m_token->setEchoMode(QLineEdit::Password);
    m_token->setPlaceholderText("Create one on your server's /setup page");
    m_connect = new QPushButton("Connect");
    m_status = new QLabel;
    m_status->setWordWrap(true);

    m_method = new QLabel;
    m_method->setWordWrap(true);
    // Plain checkboxes, because Qt 6.8 fails to draw the ticks of list items
    // on current macOS versions.
    auto *appList = new QWidget;
    m_apps = new QVBoxLayout(appList);
    m_apps->setAlignment(Qt::AlignTop);
    auto *appArea = new QScrollArea;
    appArea->setWidget(appList);
    appArea->setWidgetResizable(true);
    appArea->setFixedHeight(130);
    auto *hint = new QLabel("Only ticked apps appear on your site. Players show up here once they have played something.");
    hint->setWordWrap(true);

    m_autostart = new QCheckBox("Start Earshot when I log in");
    m_autostart->setChecked(autostartEnabled());
    auto *lookUp = new QCheckBox("Look up missing covers with Apple's iTunes Search");
    lookUp->setChecked(settings.lookUpArtwork());

    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    form->addRow("Server URL", m_server);
    form->addRow("Device token", m_token);
    form->addRow("", m_connect);
    form->addRow("Status", m_status);
    form->addRow("Detection", m_method);
    form->addRow("Share from", appArea);
    form->addRow("", hint);
    form->addRow("", m_autostart);
    form->addRow("", lookUp);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    auto *layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(buttons);

    connect(m_connect, &QPushButton::clicked, this, &SettingsDialog::connectToServer);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(lookUp, &QCheckBox::toggled, this,
            [this](bool on) { m_agent.settings().setLookUpArtwork(on); });
    connect(m_autostart, &QCheckBox::toggled, this, [this](bool on) {
        if (setAutostart(on)) return;
        const QSignalBlocker blocker(m_autostart);
        m_autostart->setChecked(autostartEnabled());
    });
    connect(&m_agent, &Agent::changed, this, &SettingsDialog::refresh);
    refresh();
}

void SettingsDialog::connectToServer()
{
    QString error;
    const QUrl url = Settings::parseServer(m_server->text(), &error);
    const QString token = m_token->text().trimmed();
    if (url.isEmpty() || token.isEmpty()) {
        m_status->setText(url.isEmpty() ? error : "Enter the device token.");
        return;
    }
    m_server->setText(url.toString());
    m_agent.settings().setConnection(url.toString(), token);
    m_agent.reconnect();
}

void SettingsDialog::refresh()
{
    switch (m_agent.reporter().status()) {
    case Reporter::Status::NotSetUp: m_status->setText("Not set up yet"); break;
    case Reporter::Status::Connecting: m_status->setText("Connecting…"); break;
    case Reporter::Status::Ok: m_status->setText("Connected"); break;
    case Reporter::Status::Offline: m_status->setText("Cannot reach the server. Trying again soon."); break;
    case Reporter::Status::BadToken: m_status->setText("The server does not accept this token."); break;
    }
    m_method->setText(m_agent.detectionMethod());
    fillApps();
}

void SettingsDialog::fillApps()
{
    for (const Settings::App &app : m_agent.settings().apps()) {
        QCheckBox *&box = m_appBoxes[app.id];
        if (!box) {
            box = new QCheckBox(QString(app.name).replace('&', "&&"));
            box->setToolTip(app.id);
            m_apps->addWidget(box);
            connect(box, &QCheckBox::toggled, this, [this, app](bool share) {
                m_agent.setAppShared(app.id, app.name, share);
            });
        }
        const QSignalBlocker blocker(box);
        box->setChecked(app.share);
    }
}
