#pragma once

#include "core/source.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QProcess>
#include <QTimer>

/// Reads mediaremote-adapter's JSON stream. Every app that shows up in Control
/// Center is covered, but only the one macOS considers "now playing".
class MediaRemoteStream : public QObject {
    Q_OBJECT
public:
    explicit MediaRemoteStream(QObject *parent = nullptr);
    ~MediaRemoteStream() override;

    void start();
    void stop();
    bool isRunning() const { return m_process.state() != QProcess::NotRunning; }
    /// True once macOS has reported any player since the last start.
    bool hasDelivered() const { return m_delivered; }

    /// Arguments for /usr/bin/perl, or none if the app is incomplete.
    static QStringList arguments(const QStringList &command);
    /// Applies one line of the stream to `state`. Returns false for other lines.
    static bool applyLine(const QByteArray &line, QJsonObject &state);
    /// Everything except the artwork, which is costly to convert.
    static Media toMedia(const QJsonObject &state, qint64 nowMs);
    /// macOS often delivers TIFF, whatever type it claims, and Qt cannot read
    /// that. Returns PNG or JPEG, or nothing if the data is not an image.
    static QByteArray readableImage(const QByteArray &bytes);

signals:
    void state(const QJsonObject &state);
    void failed(const QString &reason);

private:
    QProcess m_process;
    QJsonObject m_state;
    bool m_delivered = false;
    bool m_stopping = false;
};

/// Asks Spotify and Music directly. Only used while the stream does not work.
class ScriptPoller : public QObject {
    Q_OBJECT
public:
    explicit ScriptPoller(QObject *parent = nullptr);
    void start();
    void stop();
    bool isActive() const { return m_timer.isActive(); }
    void poll();

    static Media parse(const QString &appId, const QString &output);

signals:
    void updated(const Media &media);
    void removed(const QString &session);
    void warning(const QString &text);

private:
    void ask(const QString &appId);
    QTimer m_timer;
    QHash<QString, QProcess *> m_running;
    QSet<QString> m_known;
    bool m_warned = false;
};

class MacSource : public MediaSource {
    Q_OBJECT
public:
    explicit MacSource(QObject *parent = nullptr);
    ~MacSource() override;
    void start() override;
    QString method() const override;

private:
    void onState(const QJsonObject &state);
    void onStreamFailed(const QString &reason);
    void useScripts(const QString &why);
    void useStream();
    void onPlayerNotification(bool playing);
    /// macOS only streams one app. When another takes over, for example a video
    /// in a browser, music may well go on, so keep asking about that app.
    void followInBackground(const QString &appId);
    void checkBackground();
    void leaveBackground();

    MediaRemoteStream m_stream;
    ScriptPoller m_scripts;
    QTimer m_restart;
    QTimer m_silence;
    QTimer m_background;
    QProcess m_backgroundCheck;
    QString m_backgroundApp;
    Media m_current;
    QElapsedTimer m_uptime;
    int m_failures = 0;
    QString m_artworkSource;
    QByteArray m_artwork;
    void *m_observers = nullptr;
};
