#include "ui/settings_dialog.h"

#include "platform/autostart.h"

#include <QCheckBox>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGuiApplication>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QVBoxLayout>

SettingsDialog::SettingsDialog(Agent &agent, QWidget *parent) : QDialog(parent), m_agent(agent)
{
    setWindowTitle("Earshot Settings");
    setMinimumWidth(460);
    const Settings &settings = agent.settings();

    m_server = new QLabel;
    m_server->setTextFormat(Qt::PlainText);
    m_server->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    auto *change = new QPushButton("Change server…");
    m_copy = new QPushButton("Copy website code");
    auto *serverButtons = new QHBoxLayout;
    serverButtons->addWidget(change);
    serverButtons->addWidget(m_copy);
    serverButtons->addStretch();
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
    form->addRow("Server", m_server);
    form->addRow("Status", m_status);
    form->addRow("", serverButtons);
    form->addRow("Detection", m_method);
    form->addRow("Share from", appArea);
    form->addRow("", hint);
    form->addRow("", m_autostart);
    form->addRow("", lookUp);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    auto *layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(buttons);

    connect(change, &QPushButton::clicked, this, &SettingsDialog::setupWanted);
    connect(m_copy, &QPushButton::clicked, this,
            [this] { QGuiApplication::clipboard()->setText(m_agent.settings().embedCode()); });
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

void SettingsDialog::refresh()
{
    m_server->setText(m_agent.settings().isConfigured() ? m_agent.settings().server() : "None");
    m_copy->setEnabled(m_agent.settings().isConfigured());
    switch (m_agent.reporter().status()) {
    case Reporter::Status::NotSetUp: m_status->setText("Not set up yet"); break;
    case Reporter::Status::Connecting: m_status->setText("Connecting…"); break;
    case Reporter::Status::Ok: m_status->setText("Connected"); break;
    case Reporter::Status::Offline: m_status->setText("Cannot reach the server. Trying again soon."); break;
    case Reporter::Status::BadToken: m_status->setText("The server no longer knows this computer. Choose Change server to connect it again."); break;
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
