#include "agent.h"

#include "apps.h"

#include <QEventLoop>
#include <QLoggingCategory>

namespace {
Q_LOGGING_CATEGORY(log, "earshot.agent", QtInfoMsg)

QString artKey(const Report &report)
{
    const Media &media = report.media;
    const QString own = media.artwork.isEmpty() ? media.artUrl : QString::number(qHash(media.artwork));
    return report.playId + '\n' + own;
}
}

Agent::Agent(Settings &settings, std::unique_ptr<MediaSource> source, QObject *parent)
    : QObject(parent),
      m_settings(settings),
      m_source(std::move(source)),
      m_reporter(&m_network),
      m_artwork(&m_network),
      m_tracker([this](const QString &id) { return m_settings.sharing(id) == Sharing::Share; },
                [this](const Report &report) { onReport(report); })
{
    connect(m_source.get(), &MediaSource::updated, this, &Agent::onUpdated);
    connect(m_source.get(), &MediaSource::removed, this, [this](const QString &session) {
        m_tracker.remove(session, Reporter::now());
        reschedule();
    });
    connect(m_source.get(), &MediaSource::methodChanged, this, [this] {
        qCInfo(log) << "Detection method:" << m_source->method();
        emit changed();
    });
    connect(m_source.get(), &MediaSource::warning, this,
            [](const QString &text) { qCWarning(log).noquote() << text; });
    connect(&m_reporter, &Reporter::statusChanged, this, &Agent::changed);

    m_wake.setSingleShot(true);
    connect(&m_wake, &QTimer::timeout, this, [this] {
        m_tracker.tick(Reporter::now());
        reschedule();
    });
    // Notices a lost Spotify connection even when nothing plays here.
    m_statusTimer.setInterval(60 * 60 * 1000);
    connect(&m_statusTimer, &QTimer::timeout, &m_reporter, &Reporter::check);
}

void Agent::start()
{
    m_tracker.setPaused(m_settings.sharingPaused(), Reporter::now());
    reconnect();
    m_statusTimer.start();
    m_source->start();
    qCInfo(log) << "Detection method:" << m_source->method();
}

void Agent::reconnect()
{
    m_reporter.setServer(Settings::parseServer(m_settings.server()), m_settings.token());
}

void Agent::shutDown()
{
    m_tracker.setPaused(true, Reporter::now());
    if (m_reporter.isIdle() || m_reporter.status() != Reporter::Status::Ok) return;
    QEventLoop loop;
    connect(&m_reporter, &Reporter::idle, &loop, &QEventLoop::quit);
    QTimer::singleShot(2000, &loop, &QEventLoop::quit);
    loop.exec();
}

void Agent::onUpdated(Media media)
{
    media = fixUp(std::move(media));
    const bool audible = media.playing && !media.title.isEmpty();
    // Register every player once, so Settings can list it.
    if (audible && m_settings.sharing(media.appId) == Sharing::Unknown) {
        m_settings.setSharing(media.appId, media.appName, false);
        qCInfo(log).noquote() << "New player, not shared:" << media.appId;
        emit newApp(media.appId, media.appName.isEmpty() ? media.appId : media.appName);
    } else if (audible && isKnownMusicApp(media.appId)) {
        m_settings.rememberApp(media.appId, media.appName);
    }
    m_tracker.update(media, Reporter::now());
    // A cover often arrives a moment after the song was announced.
    if (m_reported.playing && media.sameSong(m_reported.media)) {
        m_reported.media.artwork = media.artwork;
        m_reported.media.artUrl = media.artUrl;
        findArtwork(m_reported);
    }
    reschedule();
}

void Agent::onReport(const Report &report)
{
    qCInfo(log).noquote() << (report.playing ? "Playing:" : "Paused:")
                          << report.media.artist + " - " + report.media.title
                          << (report.counted ? "(counted)" : "");
    m_reported = report;
    m_reporter.submit(report);
    if (report.playing) findArtwork(report);
}

void Agent::findArtwork(const Report &report)
{
    const QString key = artKey(report);
    if (key == m_artworkFor) return;
    m_artworkFor = key;
    m_artwork.find(report.media, m_settings.lookUpArtwork(),
                   [this, key, playId = report.playId](const Artwork &artwork) {
                       if (key == m_artworkFor) m_reporter.setArtwork(playId, artwork);
                   });
}

void Agent::reschedule()
{
    const qint64 now = Reporter::now();
    const qint64 wake = m_tracker.nextWake(now);
    if (wake) {
        m_wake.start(int(std::max<qint64>(1, wake - now)));
    } else {
        m_wake.stop();
    }
    emit changed();
}

void Agent::setSharingPaused(bool paused)
{
    m_settings.setSharingPaused(paused);
    m_tracker.setPaused(paused, Reporter::now());
    reschedule();
}

void Agent::hideCurrentTrack()
{
    if (const auto song = m_tracker.hideCurrent(Reporter::now())) {
        m_reported = {};
        m_reporter.hide(*song);
    }
    reschedule();
}

void Agent::setAppShared(const QString &appId, const QString &name, bool share)
{
    m_settings.setSharing(appId, name, share);
    m_tracker.tick(Reporter::now());
    reschedule();
}
