#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QUrl>

#include <functional>

/// Connects this computer to a server that already exists. The agent makes up
/// its own device token, and the owner approves it in the browser, so the token
/// itself is never shown or copied.
class Pairing : public QObject {
    Q_OBJECT
public:
    explicit Pairing(QNetworkAccessManager *network, QObject *parent = nullptr, int pollMs = 2'000);

    void start(const QUrl &server, const QString &computer);
    void cancel();

signals:
    /// Open this page. The server shows the same code.
    void approve(const QUrl &page, const QString &code);
    void failed(const QString &reason);
    void done(const QUrl &server, const QString &deviceToken);

private:
    void ask(const QString &path, std::function<void(int status, const QJsonObject &)> next);
    void poll();

    QNetworkAccessManager *m_network;
    QUrl m_server;
    QString m_token;
    int m_generation = 0;
    QTimer m_poll;
    qint64 m_giveUpAt = 0;
};
