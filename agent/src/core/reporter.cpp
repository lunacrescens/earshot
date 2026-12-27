#include "reporter.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QNetworkReply>

Reporter::Reporter(QNetworkAccessManager *network, QObject *parent, int firstRetryMs)
    : QObject(parent), m_network(network), m_firstRetry(firstRetryMs), m_retry(firstRetryMs)
{
    m_retryTimer.setSingleShot(true);
    connect(&m_retryTimer, &QTimer::timeout, this, &Reporter::pump);
}

qint64 Reporter::now() { return QDateTime::currentMSecsSinceEpoch(); }

void Reporter::setServer(const QUrl &server, const QString &token)
{
    ++m_generation;
    m_server = server;
    m_token = token;
    m_busy = false;
    m_retry = m_firstRetry;
    m_retryTimer.stop();
    m_spotifyReconnect = false;
    if (server.isEmpty() || token.isEmpty()) {
        setStatus(Status::NotSetUp);
        return;
    }
    setStatus(Status::Connecting);
    check();
}

void Reporter::submit(const Report &report)
{
    m_latest = report;
    m_pending = report;
    pump();
}

void Reporter::setArtwork(const QString &playId, const Artwork &artwork)
{
    if (artwork.jpeg.isEmpty() || (m_artPlayId == playId && m_art.hash == artwork.hash)) return;
    m_artPlayId = playId;
    m_art = artwork;
    // Already announced without a cover, so announce it again.
    if (m_latest.playId == playId && m_latest.playing && !m_pending) {
        m_pending = m_latest;
        pump();
    }
}

void Reporter::hide(const Media &song)
{
    if (m_pending && m_pending->media.sameSong(song)) m_pending.reset();
    if (m_latest.media.sameSong(song)) m_latest = {};
    m_hides.append(song);
    pump();
}

void Reporter::check()
{
    m_checkWanted = true;
    pump();
}

QByteArray Reporter::body(const Report &report) const
{
    const Media &media = report.media;
    const bool hasArt = m_artPlayId == report.playId;
    const qint64 age = std::max<qint64>(0, now() - report.at);
    const QString url = media.url.isEmpty() && hasArt ? m_art.songUrl : media.url;
    const QJsonObject track{
        {"title", media.title},
        {"artist", media.artist},
        {"album", media.album},
        {"durationMs", media.durationMs},
        {"url", url.isEmpty() ? QJsonValue() : QJsonValue(url)},
    };
    return QJsonDocument(QJsonObject{
        {"state", report.playing ? "playing" : "paused"},
        {"playId", report.playId},
        {"counted", report.counted},
        {"positionMs", report.positionMs + (report.playing ? age : 0)},
        {"ageMs", report.playing ? 0 : age},
        {"art", hasArt ? QJsonValue(QString::fromLatin1(m_art.hash)) : QJsonValue()},
        {"track", track},
    }).toJson(QJsonDocument::Compact);
}

void Reporter::pump()
{
    if (m_busy || m_retryTimer.isActive() || m_server.isEmpty() || m_token.isEmpty()) return;
    if (!m_hides.isEmpty()) {
        const Media song = m_hides.first();
        const QJsonObject body{{"title", song.title}, {"artist", song.artist}};
        send("DELETE", "/api/current", QJsonDocument(body).toJson(QJsonDocument::Compact),
             "application/json", [this](int status, const QJsonObject &) {
                 const bool delivered = status > 0 && status != 401;
                 if (delivered) m_hides.removeFirst();
                 finish(delivered);
             });
    } else if (m_pending) {
        sendReport();
    } else if (m_checkWanted) {
        send("GET", "/api/status", {}, nullptr, [this](int status, const QJsonObject &) {
            const bool delivered = status > 0 && status != 401;
            if (delivered) m_checkWanted = false;
            finish(delivered);
        });
    } else {
        emit idle();
    }
}

void Reporter::sendReport()
{
    const Report report = *m_pending;
    m_pending.reset();
    send("POST", "/api/update", body(report), "application/json",
         [this, report](int status, const QJsonObject &reply) {
             if (status <= 0 || status == 401) {
                 // Keep it, unless something newer came along.
                 if (!m_pending && m_latest.playId == report.playId) m_pending = m_latest;
                 finish(false);
             } else if (reply.value("needArt").toBool() && m_artPlayId == report.playId) {
                 uploadArtwork();
             } else {
                 finish(true);
             }
         });
}

void Reporter::uploadArtwork()
{
    send("PUT", "/art/" + QString::fromLatin1(m_art.hash), m_art.jpeg, "image/jpeg",
         // A cover is not worth retrying: the next heartbeat asks for it again.
         [this](int, const QJsonObject &) { finish(true); });
}

void Reporter::send(const QByteArray &verb, const QString &path, const QByteArray &body,
                    const char *contentType, std::function<void(int, const QJsonObject &)> done)
{
    m_busy = true;
    QUrl url = m_server;
    url.setPath(path);
    QNetworkRequest request(url);
    request.setTransferTimeout(15'000);
    // Never carry the token to another address.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setRawHeader("Authorization", "Bearer " + m_token.toUtf8());
    if (contentType) request.setHeader(QNetworkRequest::ContentTypeHeader, contentType);

    QNetworkReply *reply = m_network->sendCustomRequest(request, verb, body);
    const int generation = m_generation;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, done] {
        reply->deleteLater();
        if (generation != m_generation) return;
        m_busy = false;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonObject answer = QJsonDocument::fromJson(reply->readAll()).object();
        // Only this server answers with JSON. A hotel Wi-Fi login page does not.
        const bool unusable = status == 0 || status == 404 || status == 429 || status >= 500
            || answer.isEmpty();
        if (unusable) {
            setStatus(Status::Offline);
        } else if (status == 401) {
            setStatus(Status::BadToken);
        } else {
            const bool reconnect = answer.contains("spotify")
                ? answer.value("spotify").toString() == "reconnect"
                : m_spotifyReconnect;
            const bool changed = reconnect != m_spotifyReconnect;
            m_spotifyReconnect = reconnect;
            setStatus(Status::Ok);
            if (changed) emit statusChanged();
        }
        done(unusable ? 0 : status, answer);
    });
}

void Reporter::finish(bool delivered)
{
    if (delivered) {
        m_retry = m_firstRetry;
        pump();
        return;
    }
    m_retryTimer.start(m_retry);
    m_retry = std::min(m_retry * 2, LongestRetry);
}

void Reporter::setStatus(Status status)
{
    if (status == m_status) return;
    m_status = status;
    emit statusChanged();
}
