#pragma once

#include "artwork.h"
#include "media.h"

#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QUrl>

/// Talks to the server, one request at a time. While offline it keeps only
/// the newest state, plus songs that still have to be hidden.
class Reporter : public QObject {
    Q_OBJECT
public:
    enum class Status { NotSetUp, Connecting, Ok, Offline, BadToken };

    explicit Reporter(QNetworkAccessManager *network, QObject *parent = nullptr,
                      int firstRetryMs = 5'000);

    void setServer(const QUrl &server, const QString &token);
    void submit(const Report &report);
    /// Adds a cover to the play it belongs to, once it has been found.
    void setArtwork(const QString &playId, const Artwork &artwork);
    void hide(const Media &song);
    /// Asks how things are, without changing anything.
    void check();

    Status status() const { return m_status; }
    bool spotifyNeedsReconnect() const { return m_spotifyReconnect; }
    bool isIdle() const { return !m_busy && !m_pending && m_hides.isEmpty(); }

    static constexpr int LongestRetry = 120'000;
    static qint64 now();

signals:
    void statusChanged();
    void idle();

private:
    void pump();
    void send(const QByteArray &verb, const QString &path, const QByteArray &body,
              const char *contentType, std::function<void(int status, const QJsonObject &)> done);
    void sendReport();
    void uploadArtwork();
    void finish(bool delivered);
    void setStatus(Status status);
    QByteArray body(const Report &report) const;

    QNetworkAccessManager *m_network;
    QUrl m_server;
    QString m_token;
    Status m_status = Status::NotSetUp;
    bool m_spotifyReconnect = false;

    std::optional<Report> m_pending;
    Report m_latest;
    QString m_artPlayId;
    Artwork m_art;
    QList<Media> m_hides;
    bool m_checkWanted = false;

    bool m_busy = false;
    int m_generation = 0;  ///< Ignores replies from an earlier server setting.
    const int m_firstRetry;
    int m_retry;
    QTimer m_retryTimer;
};
