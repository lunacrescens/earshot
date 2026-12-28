#include "ui/setup_dialog.h"

#include "platform/autostart.h"

#include <QCheckBox>
#include <QClipboard>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QSysInfo>
#include <QVBoxLayout>

namespace {
QString computerName()
{
    const QString name = QSysInfo::machineHostName().section('.', 0, 0);
    return name.isEmpty() ? QString("My computer") : name;
}

QLabel *text(const QString &content)
{
    auto *label = new QLabel(content);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    return label;
}

QLabel *heading(const QString &content, qreal scale = 1.4)
{
    QLabel *label = text(content);
    QFont font = label->font();
    font.setPointSizeF(font.pointSizeF() * scale);
    font.setBold(true);
    label->setFont(font);
    return label;
}

QHBoxLayout *row(std::initializer_list<QWidget *> widgets, int stretch)
{
    auto *layout = new QHBoxLayout;
    int index = 0;
    for (QWidget *widget : widgets) layout->addWidget(widget, index++ == stretch ? 1 : 0);
    return layout;
}

/// Buttons at the bottom right, the way dialogs have them. Return presses the last.
QHBoxLayout *buttons(std::initializer_list<QPushButton *> widgets)
{
    auto *layout = new QHBoxLayout;
    layout->addStretch();
    for (QPushButton *button : widgets) {
        const bool last = button == *(widgets.end() - 1);
        button->setAutoDefault(last);
        button->setProperty("main", last);
        layout->addWidget(button);
    }
    layout->setContentsMargins(0, 12, 0, 0);
    return layout;
}

QPushButton *copyButton(const QString &label, std::function<QString()> content)
{
    auto *button = new QPushButton(label);
    button->setAutoDefault(false);
    QObject::connect(button, &QPushButton::clicked, button, [button, label, content] {
        QGuiApplication::clipboard()->setText(content());
        button->setText("Copied");
        QTimer::singleShot(1500, button, [button, label] { button->setText(label); });
    });
    return button;
}
}

SetupDialog::SetupDialog(Agent &agent, QWidget *parent)
    : QDialog(parent), m_agent(agent), m_creator(&m_network), m_pairing(&m_network)
{
    setWindowTitle("Set up Earshot");
    setFixedWidth(500);
    m_pages = new QStackedWidget;
    m_pages->addWidget(welcomePage());
    m_pages->addWidget(createPage());
    m_pages->addWidget(existingPage());
    m_pages->addWidget(new QWidget);  // Filled in once there is a server.
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_pages);

    connect(&m_creator, &ServerCreator::progress, m_createStatus, &QLabel::setText);
    connect(&m_creator, &ServerCreator::chooseAccount, this, &SetupDialog::chooseAccount);
    connect(&m_creator, &ServerCreator::alreadyThere, this, &SetupDialog::confirmUpdate);
    connect(&m_creator, &ServerCreator::failed, this, [this](const QString &reason) {
        setBusy(false);
        m_createStatus->setText(reason);
    });
    connect(&m_creator, &ServerCreator::done, this, &SetupDialog::finish);
    connect(&m_pairing, &Pairing::approve, this, [this](const QUrl &page, const QString &code) {
        m_connectStatus->setText("Your browser opened your server. Sign in there and compare this code:");
        m_code->setText(code);
        QDesktopServices::openUrl(page);
    });
    connect(&m_pairing, &Pairing::failed, this, [this](const QString &reason) {
        setBusy(false);
        m_code->clear();
        m_connectStatus->setText(reason);
    });
    connect(&m_pairing, &Pairing::done, this, &SetupDialog::finish);
    goTo(Welcome);
}

void SetupDialog::goTo(Page page)
{
    m_creator.cancel();
    m_pairing.cancel();
    setBusy(false);
    m_createStatus->clear();
    m_connectStatus->clear();
    m_code->clear();
    m_pages->setCurrentIndex(page);
    for (auto *button : m_pages->currentWidget()->findChildren<QPushButton *>())
        if (button->property("main").toBool()) button->setDefault(true);
    QWidget *first = page == Create ? static_cast<QWidget *>(m_cloudflareToken) : page == Existing ? m_address : nullptr;
    if (first) first->setFocus();
}

// --- Pages -----------------------------------------------------------------------

QWidget *SetupDialog::welcomePage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->addWidget(heading("Show your site what you are listening to"));
    layout->addWidget(text("Earshot watches the music players on this computer and puts the current song in a box "
                           "on your website. Songs go to a small server that belongs to you, not to us."));
    layout->addWidget(text("Creating that server is free and takes about two minutes. You do not need to know "
                           "anything about servers."));
    layout->addStretch();
    auto *existing = new QPushButton("I already have a server");
    auto *create = new QPushButton("Create my server");
    connect(existing, &QPushButton::clicked, this, [this] { goTo(Existing); });
    connect(create, &QPushButton::clicked, this, [this] { goTo(Create); });
    layout->addLayout(buttons({existing, create}));
    return page;
}

QWidget *SetupDialog::createPage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->addWidget(heading("Create my server"));

    layout->addWidget(heading("1. Get a token from Cloudflare", 1.05));
    layout->addWidget(text("Cloudflare runs your server, on its free plan. Sign in or sign up, then choose "
                           "\"Continue to summary\", \"Create Token\" and \"Copy\". Everything is filled in already. "
                           "If you had to sign up first, press this button again afterwards."));
    auto *open = new QPushButton("Open Cloudflare");
    open->setAutoDefault(false);
    connect(open, &QPushButton::clicked, this, [] { QDesktopServices::openUrl(ServerCreator::tokenPage()); });
    layout->addLayout(row({open, new QWidget}, 1));

    layout->addWidget(heading("2. Paste the token here", 1.05));
    m_cloudflareToken = new QLineEdit;
    m_cloudflareToken->setEchoMode(QLineEdit::Password);
    m_cloudflareToken->setPlaceholderText("Cloudflare token");
    m_cloudflareToken->setAccessibleName("Cloudflare token");
    layout->addWidget(m_cloudflareToken);
    layout->addWidget(text("Earshot uses it once and does not save it."));

    layout->addWidget(heading("3. Save your setup password", 1.05));
    m_password = new QLineEdit(ServerCreator::suggestPassword());
    m_password->setAccessibleName("Setup password");
    layout->addLayout(row({m_password, copyButton("Copy", [this] { return m_password->text(); })}, 0));
    layout->addWidget(text("You need it to connect another computer or Spotify. Keep this one or type your own."));

    m_createStatus = text({});
    m_createStatus->setMinimumHeight(m_createStatus->fontMetrics().lineSpacing() * 3);
    m_createStatus->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    layout->addWidget(m_createStatus);
    layout->addStretch();
    auto *back = new QPushButton("Back");
    connect(back, &QPushButton::clicked, this, [this] { goTo(Welcome); });
    m_create = new QPushButton("Create my server");
    connect(m_create, &QPushButton::clicked, this, &SetupDialog::createServer);
    layout->addLayout(buttons({back, m_create}));
    return page;
}

QWidget *SetupDialog::existingPage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->addWidget(heading("Connect to my server"));
    layout->addWidget(text("Enter its address. On a computer that is connected already, "
                           "you find it in Earshot's Settings."));
    m_address = new QLineEdit(m_agent.settings().server());
    m_address->setPlaceholderText("https://earshot.example.workers.dev");
    m_address->setAccessibleName("Server address");
    layout->addWidget(m_address);
    m_connectStatus = text({});
    layout->addWidget(m_connectStatus);
    m_code = heading({}, 2);
    m_code->setAlignment(Qt::AlignCenter);
    layout->addWidget(m_code);
    layout->addStretch();
    auto *back = new QPushButton("Back");
    connect(back, &QPushButton::clicked, this, [this] { goTo(Welcome); });
    m_connect = new QPushButton("Connect");
    connect(m_connect, &QPushButton::clicked, this, &SetupDialog::connectToExisting);
    layout->addLayout(buttons({back, m_connect}));
    return page;
}

QWidget *SetupDialog::donePage()
{
    const Settings &settings = m_agent.settings();
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->addWidget(heading("You are connected"));
    layout->addWidget(text("Play a song. After about five seconds it shows up in your box."));
    auto *look = new QPushButton("See it live");
    look->setAutoDefault(false);
    connect(look, &QPushButton::clicked, this,
            [url = settings.server() + "/overlay"] { QDesktopServices::openUrl(QUrl(url)); });
    layout->addLayout(row({look, new QWidget}, 1));

    layout->addWidget(heading("Put it on your website", 1.05));
    layout->addWidget(text("Paste this code where the box should appear. Most site builders call this "
                           "\"Custom HTML\" or \"Embed\"."));
    auto *code = new QPlainTextEdit(settings.embedCode());
    code->setReadOnly(true);
    code->setAccessibleName("Website code");
    code->setFixedHeight(code->fontMetrics().lineSpacing() * 5);
    layout->addWidget(code);
    layout->addLayout(row({copyButton("Copy code", [text = settings.embedCode()] { return text; }), new QWidget}, 1));

    m_autostart = new QCheckBox("Start Earshot when I log in");
    m_autostart->setChecked(true);
    layout->addWidget(m_autostart);
#ifdef Q_OS_MACOS
    layout->addWidget(text("Earshot stays in the menu bar at the top of your screen."));
#else
    layout->addWidget(text("Earshot stays next to the clock, as a small icon."));
#endif
    layout->addStretch();
    auto *finished = new QPushButton("Finish");
    connect(finished, &QPushButton::clicked, this, [this] {
        if (m_autostart->isChecked() != autostartEnabled()) setAutostart(m_autostart->isChecked());
        accept();
    });
    layout->addLayout(buttons({finished}));
    return page;
}

// --- What the buttons do ---------------------------------------------------------

void SetupDialog::setBusy(bool busy)
{
    for (QWidget *widget : std::initializer_list<QWidget *>{m_create, m_cloudflareToken, m_password, m_connect, m_address})
        widget->setEnabled(!busy);
}

void SetupDialog::createServer()
{
    const QString token = m_cloudflareToken->text().trimmed();
    const QString password = m_password->text().trimmed();
    if (token.isEmpty()) {
        m_createStatus->setText("Paste the token from Cloudflare first.");
    } else if (password.size() < ServerCreator::ShortestPassword) {
        m_createStatus->setText(QString("The setup password needs at least %1 characters.")
                                    .arg(ServerCreator::ShortestPassword));
    } else {
        setBusy(true);
        m_creator.start(token, password, computerName());
    }
}

void SetupDialog::chooseAccount(const QList<ServerCreator::Account> &accounts)
{
    QStringList names;
    for (const auto &account : accounts) names += account.name;
    bool ok = false;
    const QString name = QInputDialog::getItem(this, "Earshot", "Which Cloudflare account should run your server?",
                                               names, 0, false, &ok);
    if (ok) m_creator.useAccount(accounts.at(names.indexOf(name)).id);
    else goTo(Create);
}

void SetupDialog::confirmUpdate()
{
    QMessageBox box(QMessageBox::Question, "Earshot", "You already have an Earshot server. Update it?",
                    QMessageBox::NoButton, this);
    box.setInformativeText("Your song history and connected computers stay. "
                           "The setup password changes to the one shown here.");
    QPushButton *update = box.addButton("Update", QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() == update) m_creator.update();
    else goTo(Create);
}

void SetupDialog::connectToExisting()
{
    QString error;
    const QUrl server = Settings::parseServer(m_address->text(), &error);
    if (server.isEmpty()) {
        m_connectStatus->setText(error);
        return;
    }
    m_address->setText(server.toString());
    m_connectStatus->setText("Connecting…");
    setBusy(true);
    m_pairing.start(server, computerName());
}

void SetupDialog::finish(const QUrl &server, const QString &deviceToken)
{
    m_cloudflareToken->clear();
    m_agent.settings().setConnection(server.toString(), deviceToken);
    m_agent.reconnect();
    QWidget *old = m_pages->widget(Done);
    m_pages->removeWidget(old);
    old->deleteLater();
    m_pages->insertWidget(Done, donePage());
    goTo(Done);
    raise();
    activateWindow();
}
