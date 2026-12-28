#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QUrl>

#include <functional>

class QHttpMultiPart;

/// Puts Earshot's server on a person's own Cloudflare account, so that nobody
/// needs a command line. The Cloudflare token is only kept while this runs.
class ServerCreator : public QObject {
    Q_OBJECT
public:
    struct Account {
        QString id;
        QString name;
    };
    /// Where to reach Cloudflare, and the address a new server gets. Tests
    /// use their own.
    struct Cloud {
        QUrl api;
        std::function<QUrl(const QString &subdomain)> server;
        int pollMs = 3'000;
        int patienceMs = 5 * 60'000;
    };
    static Cloud cloudflare();

    explicit ServerCreator(QNetworkAccessManager *network, QObject *parent = nullptr,
                           Cloud cloud = cloudflare());

    static constexpr int ShortestPassword = 16;
    static QString suggestPassword();
    /// Cloudflare's page for new tokens, with everything filled in.
    static QUrl tokenPage();

    void start(const QString &cloudflareToken, const QString &password, const QString &computer);
    /// The answer to chooseAccount().
    void useAccount(const QString &id);
    /// The answer to alreadyThere(). Stored songs and connected computers stay.
    void update();
    void cancel();

signals:
    void progress(const QString &text);
    void chooseAccount(const QList<ServerCreator::Account> &accounts);
    void alreadyThere();
    void failed(const QString &reason);
    void done(const QUrl &server, const QString &deviceToken);

private:
    struct Answer {
        int http = 0;  ///< 0 when Cloudflare could not be reached.
        bool ok = false;
        int code = 0;
        QString message;
        QJsonValue result;
    };
    using Next = std::function<void(const Answer &)>;

    void listAccounts();
    void lookForServer();
    void findSubdomain();
    void uploadWidget();
    void uploadServer(const QString &assetsToken);
    void makePublic();
    void waitForServer();

    QNetworkRequest request(const QUrl &url, const QString &token) const;
    QUrl apiUrl(const QString &path) const;
    void call(const QByteArray &verb, const QString &path, const QJsonObject &body, Next next);
    void call(const QByteArray &verb, const QUrl &url, QHttpMultiPart *parts, const QString &token, Next next);
    void onAnswer(QNetworkReply *reply, Next next);
    void fail(const Answer &answer);
    void stop(const QString &reason);

    QNetworkAccessManager *m_network;
    const Cloud m_cloud;
    QString m_token;
    QString m_password;
    QString m_computer;
    QString m_account;
    QUrl m_server;
    bool m_exists = false;
    int m_generation = 0;  ///< Ignores replies that arrive after cancel().
    QTimer m_poll;
    qint64 m_giveUpAt = 0;
};
