#pragma once

#include "core/agent.h"
#include "core/pairing.h"
#include "core/server_creator.h"

#include <QDialog>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;

/// Leads from a fresh install to a working widget. Opens by itself the first
/// time Earshot starts.
class SetupDialog : public QDialog {
    Q_OBJECT
public:
    explicit SetupDialog(Agent &agent, QWidget *parent = nullptr);

private:
    enum Page { Welcome, Create, Existing, Done };

    QWidget *welcomePage();
    QWidget *createPage();
    QWidget *existingPage();
    QWidget *donePage();
    void goTo(Page page);

    void createServer();
    void chooseAccount(const QList<ServerCreator::Account> &accounts);
    void confirmUpdate();
    void connectToExisting();
    void setBusy(bool busy);
    void finish(const QUrl &server, const QString &deviceToken);

    Agent &m_agent;
    QNetworkAccessManager m_network;
    ServerCreator m_creator;
    Pairing m_pairing;

    QStackedWidget *m_pages;
    QLineEdit *m_cloudflareToken;
    QLineEdit *m_password;
    QPushButton *m_create;
    QLabel *m_createStatus;
    QLineEdit *m_address;
    QPushButton *m_connect;
    QLabel *m_connectStatus;
    QLabel *m_code;
    QCheckBox *m_autostart;
};
