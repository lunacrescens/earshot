#pragma once

#include "artwork.h"
#include "reporter.h"
#include "settings.h"
#include "source.h"
#include "tracker.h"

#include <QObject>
#include <QSet>
#include <QTimer>

/// Connects a media source to the server. The tray and the headless mode are
/// both thin layers over this.
class Agent : public QObject {
    Q_OBJECT
public:
    Agent(Settings &settings, std::unique_ptr<MediaSource> source, QObject *parent = nullptr);

    void start();
    /// Tells the server the music stopped, waiting briefly for the answer.
    void shutDown();

    void setSharingPaused(bool paused);
    void hideCurrentTrack();
    void setAppShared(const QString &appId, const QString &name, bool share);
    /// Call after the server URL or token changed.
    void reconnect();

    Settings &settings() { return m_settings; }
    const Tracker &tracker() const { return m_tracker; }
    const Reporter &reporter() const { return m_reporter; }
    QString detectionMethod() const { return m_source->method(); }

signals:
    void changed();
    /// Emitted once per unknown app. Nothing is shared unless the answer is yes.
    void newApp(const QString &appId, const QString &name);

private:
    void onUpdated(Media media);
    void onReport(const Report &report);
    void findArtwork(const Report &report);
    void reschedule();

    Settings &m_settings;
    std::unique_ptr<MediaSource> m_source;
    QNetworkAccessManager m_network;
    Reporter m_reporter;
    ArtworkFinder m_artwork;
    Tracker m_tracker;
    QTimer m_wake;
    QTimer m_statusTimer;
    QString m_artworkFor;
    Report m_reported;
};
