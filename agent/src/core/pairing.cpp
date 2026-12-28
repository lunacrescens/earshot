#include "pairing.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QRandomGenerator>

namespace {
constexpr qint64 Patience = 15 * 60'000;
}

Pairing::Pairing(QNetworkAccessManager *network, QObject *parent, int pollMs)
    : QObject(parent), m_network(network)
{
    m_poll.setSingleShot(true);
    m_poll.setInterval(pollMs);
    connect(&m_poll, &QTimer::timeout, this, &Pairing::poll);
}

void Pairing::cancel()
{
    ++m_generation;
    m_poll.stop();
    m_token.clear();
}

void Pairing::start(const QUrl &server, const QString &computer)
{
    cancel();
    m_server = server;
    quint32 random[6];
    QRandomGenerator::system()->fillRange(random);
    m_token = "es_" + QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(random), sizeof random)
                                              .toBase64(QByteArray::Base64UrlEncoding));
    m_giveUpAt = QDateTime::currentMSecsSinceEpoch() + Patience;

    // Do not send people to a page that is not an Earshot server.
    ask("/api/now", [this, computer](int, const QJsonObject &answer) {
        if (!answer.contains("state")) {
            const QString host = m_server.host();
            cancel();
            emit failed(QString("There is no Earshot server at %1. Check the address and your internet connection.").arg(host));
            return;
        }
        const QByteArray hash = QCryptographicHash::hash(m_token.toUtf8(), QCryptographicHash::Sha256).toHex();
        const QByteArray code = hash.left(6).toUpper();
        QUrl page = m_server;
        page.setPath("/setup");
        // Encoded by hand: QUrlQuery leaves "+" alone, which servers read as a space.
        page.setQuery(QString::fromLatin1("pair=" + hash + "&name=" + computer.toUtf8().toPercentEncoding()));
        m_poll.start();
        emit approve(page, QString::fromLatin1(code.left(3) + ' ' + code.mid(3)));
    });
}

void Pairing::poll()
{
    ask("/api/status", [this](int status, const QJsonObject &answer) {
        if (status == 200 && answer["ok"].toBool()) {
            const QString token = m_token;
            cancel();
            emit done(m_server, token);
        } else if (QDateTime::currentMSecsSinceEpoch() < m_giveUpAt) {
            m_poll.start();
        } else {
            cancel();
            emit failed("This took too long. Try again.");
        }
    });
}

void Pairing::ask(const QString &path, std::function<void(int, const QJsonObject &)> next)
{
    QUrl url = m_server;
    url.setPath(path);
    QNetworkRequest request(url);
    request.setTransferTimeout(15'000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    // The first question needs no token, and may reach a mistyped address.
    if (path != "/api/now") request.setRawHeader("Authorization", "Bearer " + m_token.toUtf8());
    QNetworkReply *reply = m_network->get(request);
    const int generation = m_generation;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, next = std::move(next)] {
        reply->deleteLater();
        if (generation != m_generation) return;
        next(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(),
             QJsonDocument::fromJson(reply->readAll()).object());
    });
}
