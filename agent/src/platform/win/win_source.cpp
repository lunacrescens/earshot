// Before any Qt header, because Qt's keyword macros can break these.
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>

#include "platform/win/win_source.h"

#include <QTimer>
#include <chrono>
#include <map>
#include <memory>

namespace {
using namespace std::chrono_literals;
namespace foundation = winrt::Windows::Foundation;
namespace streams = winrt::Windows::Storage::Streams;
using namespace winrt::Windows::Media::Control;
using Manager = GlobalSystemMediaTransportControlsSessionManager;
using Session = GlobalSystemMediaTransportControlsSession;
using PlaybackStatus = GlobalSystemMediaTransportControlsSessionPlaybackStatus;

constexpr uint32_t LargestImage = 10 * 1024 * 1024;

QString toQString(const winrt::hstring &text) { return QString::fromWCharArray(text.c_str(), int(text.size())); }

qint64 toMs(const foundation::TimeSpan &span)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(span).count();
}

QString message(const winrt::hresult_error &error)
{
    return QString("0x%1 %2").arg(uint32_t(error.code()), 8, 16, QChar('0')).arg(toQString(error.message()));
}

/// Waits, but not forever: a hung player must not hang Earshot.
template <typename Operation>
auto finish(const Operation &operation, std::chrono::seconds limit = 5s)
{
    if (operation.wait_for(limit) != foundation::AsyncStatus::Completed) {
        operation.Cancel();
        throw winrt::hresult_canceled();
    }
    return operation.GetResults();
}
}

/// Lives in its own thread, where waiting for Windows is harmless. Events come
/// in on arbitrary threads and are passed on to this one.
class SmtcWorker : public QObject {
    Q_OBJECT
public:
    void start()
    {
        winrt::init_apartment();
        m_refresh = new QTimer(this);
        m_refresh->setSingleShot(true);
        m_refresh->setInterval(100ms);  // Changes come in bursts.
        connect(m_refresh, &QTimer::timeout, this, &SmtcWorker::refresh);
        try {
            m_manager = finish(Manager::RequestAsync(), 30s);
            m_sessionsChanged = m_manager.SessionsChanged(winrt::auto_revoke, [this](auto &&, auto &&) {
                QMetaObject::invokeMethod(this, &SmtcWorker::listSessions, Qt::QueuedConnection);
            });
            listSessions();
        } catch (const winrt::hresult_error &error) {
            emit failed("Media controls are not available: " + message(error));
        }
    }

    void stop()
    {
        m_sessionsChanged.revoke();
        m_sessions.clear();
        m_manager = nullptr;
    }

signals:
    void updated(const Media &media);
    void removed(const QString &session);
    void failed(const QString &reason);

private:
    struct Watched {
        Session session{nullptr};
        Media media;
        bool propertiesChanged = true;
        bool changed = true;
        Session::MediaPropertiesChanged_revoker properties;
        Session::PlaybackInfoChanged_revoker playback;
        Session::TimelinePropertiesChanged_revoker timeline;
    };

    void listSessions()
    {
        if (!m_manager) return;
        std::map<QString, std::unique_ptr<Watched>> sessions;
        try {
            for (const Session &session : m_manager.GetSessions()) {
                const QString appId = toQString(session.SourceAppUserModelId());
                // Sessions have no ID of their own, so number those of one app.
                QString key;
                for (int i = 0; key.isEmpty() || sessions.contains(key); ++i)
                    key = appId + '#' + QString::number(i);
                sessions.emplace(key, watch(session, appId, key));
            }
        } catch (const winrt::hresult_error &) {
            // A player closed while we looked. Another event follows.
        }
        for (const auto &[key, watched] : m_sessions)
            if (!sessions.contains(key)) emit removed(key);
        m_sessions = std::move(sessions);
        refresh();
    }

    std::unique_ptr<Watched> watch(const Session &session, const QString &appId, const QString &key)
    {
        auto watched = std::make_unique<Watched>();
        watched->session = session;
        watched->media.session = key;
        watched->media.appId = appId;
        watched->media.appName = WinSource::appName(appId);
        const auto notify = [this, key](bool properties) {
            QMetaObject::invokeMethod(this, [this, key, properties] { markChanged(key, properties); },
                                      Qt::QueuedConnection);
        };
        watched->properties = session.MediaPropertiesChanged(
            winrt::auto_revoke, [notify](auto &&, auto &&) { notify(true); });
        watched->playback = session.PlaybackInfoChanged(
            winrt::auto_revoke, [notify](auto &&, auto &&) { notify(false); });
        watched->timeline = session.TimelinePropertiesChanged(
            winrt::auto_revoke, [notify](auto &&, auto &&) { notify(false); });
        return watched;
    }

    void markChanged(const QString &key, bool properties)
    {
        const auto it = m_sessions.find(key);
        if (it == m_sessions.end()) return;
        it->second->changed = true;
        it->second->propertiesChanged |= properties;
        if (!m_refresh->isActive()) m_refresh->start();
    }

    void refresh()
    {
        for (const auto &[key, watched] : m_sessions) {
            if (!watched->changed) continue;
            watched->changed = false;
            try {
                // Text and artwork are slow to read, and rarely change.
                if (std::exchange(watched->propertiesChanged, false)) readProperties(*watched);
                readPlayback(*watched);
                emit updated(watched->media);
            } catch (const winrt::hresult_error &) {
                // The player closed or did not answer. Its next event tries again.
            }
        }
    }

    static void readProperties(Watched &watched)
    {
        const auto properties = finish(watched.session.TryGetMediaPropertiesAsync());
        watched.media.title = toQString(properties.Title());
        watched.media.artist = toQString(properties.Artist());
        watched.media.album = toQString(properties.AlbumTitle());
        watched.media.artwork.clear();
        try {
            if (const auto thumbnail = properties.Thumbnail()) watched.media.artwork = readAll(thumbnail);
        } catch (const winrt::hresult_error &) {
            // Covers are optional.
        }
    }

    static QByteArray readAll(const streams::IRandomAccessStreamReference &reference)
    {
        const auto stream = finish(reference.OpenReadAsync());
        const uint64_t size = stream.Size();
        if (size == 0 || size > LargestImage) return {};
        const streams::Buffer buffer{uint32_t(size)};
        const auto filled = finish(stream.ReadAsync(buffer, uint32_t(size), streams::InputStreamOptions::None));
        return QByteArray(reinterpret_cast<const char *>(filled.data()), qsizetype(filled.Length()));
    }

    static void readPlayback(Watched &watched)
    {
        Media &media = watched.media;
        const auto info = watched.session.GetPlaybackInfo();
        media.playing = info && info.PlaybackStatus() == PlaybackStatus::Playing;

        media.durationMs = 0;
        media.positionMs.reset();
        const auto timeline = watched.session.GetTimelineProperties();
        if (!timeline) return;
        media.durationMs = std::max<qint64>(0, toMs(timeline.EndTime() - timeline.StartTime()));
        // Players without a timeline leave the time at its zero value, in 1601.
        const auto taken = timeline.LastUpdatedTime();
        if (taken.time_since_epoch().count() <= 0) return;
        qint64 position = toMs(timeline.Position() - timeline.StartTime());
        if (media.playing) position += std::max<qint64>(0, toMs(winrt::clock::now() - taken));
        if (media.durationMs > 0) position = std::min(position, media.durationMs);
        media.positionMs = std::max<qint64>(0, position);
    }

    Manager m_manager{nullptr};
    Manager::SessionsChanged_revoker m_sessionsChanged;
    std::map<QString, std::unique_ptr<Watched>> m_sessions;
    QTimer *m_refresh = nullptr;
};

WinSource::WinSource(QObject *parent) : MediaSource(parent), m_worker(new SmtcWorker)
{
    qRegisterMetaType<Media>();
    m_worker->moveToThread(&m_thread);
    connect(m_worker, &SmtcWorker::updated, this, &MediaSource::updated);
    connect(m_worker, &SmtcWorker::removed, this, &MediaSource::removed);
    connect(m_worker, &SmtcWorker::failed, this, [this](const QString &reason) {
        m_failed = true;
        emit warning(reason);
        emit methodChanged();
    });
}

WinSource::~WinSource()
{
    if (!m_thread.isRunning()) return;
    QMetaObject::invokeMethod(m_worker, &SmtcWorker::stop, Qt::BlockingQueuedConnection);
    m_thread.quit();
    m_thread.wait();
    // The worker is left alone on purpose. This only runs as the program ends,
    // and a Windows event that is still being delivered may yet refer to it.
}

void WinSource::start()
{
    m_thread.start();
    QMetaObject::invokeMethod(m_worker, &SmtcWorker::start, Qt::QueuedConnection);
}

QString WinSource::method() const
{
    return m_failed ? "None: media controls are not available" : "Windows media controls (all apps)";
}

QString WinSource::appName(const QString &appId)
{
    if (appId.contains("AppleMusic", Qt::CaseInsensitive)) return "Apple Music";
    // "SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify" becomes "Spotify".
    if (const auto bang = appId.indexOf('!'); bang >= 0) {
        const QString app = appId.mid(bang + 1).section('.', -1);
        if (app.compare("App", Qt::CaseInsensitive) != 0) return app;
        return appId.left(bang).section('_', 0, 0).section('.', -1);
    }
    QString name = appId.section('\\', -1);
    if (name.endsWith(".exe", Qt::CaseInsensitive)) name.chop(4);
    return name;
}

std::unique_ptr<MediaSource> createPlatformSource() { return std::make_unique<WinSource>(); }

#include "win_source.moc"
