#include "platform/mac/mac_source.h"

#import <AppKit/AppKit.h>
#import <ImageIO/ImageIO.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QOperatingSystemVersion>

namespace {
constexpr int FirstRestart = 2'000;
constexpr int LongestRestart = 10 * 60 * 1000;
constexpr int FailuresBeforeScripts = 3;
/// A stream that ran this long was healthy.
constexpr qint64 HealthyRun = 60'000;
/// How long the stream may stay silent after a player says it is playing.
constexpr int SilenceLimit = 10'000;
constexpr int ScriptInterval = 10'000;

constexpr int BackgroundInterval = 15'000;

const QString Perl = "/usr/bin/perl";
const QString Spotify = "com.spotify.client";
const QString Music = "com.apple.Music";

QString appName(const QString &bundleId)
{
    static QHash<QString, QString> names;
    if (const auto it = names.constFind(bundleId); it != names.constEnd()) return *it;
    @autoreleasepool {
        NSURL *url = [NSWorkspace.sharedWorkspace
            URLForApplicationWithBundleIdentifier:bundleId.toNSString()];
        NSString *name = url ? [NSFileManager.defaultManager displayNameAtPath:url.path] : nil;
        QString result = name ? QString::fromNSString(name) : bundleId;
        if (result.endsWith(".app")) result.chop(4);
        return names[bundleId] = result;
    }
}

bool isRunning(const QString &bundleId)
{
    @autoreleasepool {
        return [NSRunningApplication
                   runningApplicationsWithBundleIdentifier:bundleId.toNSString()].count > 0;
    }
}
}

// --- mediaremote-adapter -------------------------------------------------------

MediaRemoteStream::MediaRemoteStream(QObject *parent) : QObject(parent)
{
    connect(&m_process, &QProcess::readyReadStandardOutput, this, [this] {
        while (m_process.canReadLine()) {
            if (!applyLine(m_process.readLine(), m_state)) continue;
            if (!m_state.isEmpty()) m_delivered = true;
            emit state(m_state);
        }
    });
    // Anything here is harmless unless the process also exits.
    connect(&m_process, &QProcess::readyReadStandardError, this,
            [this] { m_process.readAllStandardError(); });
    connect(&m_process, &QProcess::finished, this, [this](int code) {
        if (!m_stopping) emit failed(QString("exited with code %1").arg(code));
    });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) emit failed("could not start perl");
    });
}

MediaRemoteStream::~MediaRemoteStream() { stop(); }

QStringList MediaRemoteStream::arguments(const QStringList &command)
{
    const QDir contents(QCoreApplication::applicationDirPath() + "/..");
    const QString script = QDir::cleanPath(contents.absoluteFilePath("Resources/mediaremote-adapter.pl"));
    const QString framework =
        QDir::cleanPath(contents.absoluteFilePath("Frameworks/MediaRemoteAdapter.framework"));
    if (!QFileInfo::exists(script) || !QFileInfo::exists(framework)) return {};
    return QStringList{script, framework} + command;
}

void MediaRemoteStream::start()
{
    m_state = {};
    m_delivered = false;
    m_stopping = false;
    const QStringList arguments = MediaRemoteStream::arguments({"stream", "--micros", "--debounce=100"});
    if (arguments.isEmpty()) emit failed("is missing from the app");
    else m_process.start(Perl, arguments);
}

void MediaRemoteStream::stop()
{
    m_stopping = true;
    if (!isRunning()) return;
    m_process.terminate();
    if (!m_process.waitForFinished(1000)) {
        m_process.kill();
        m_process.waitForFinished(1000);
    }
}

bool MediaRemoteStream::applyLine(const QByteArray &line, QJsonObject &state)
{
    const QJsonObject message = QJsonDocument::fromJson(line).object();
    if (message.value("type").toString() != "data") return false;
    const QJsonObject payload = message.value("payload").toObject();
    if (!message.value("diff").toBool()) state = {};
    for (auto it = payload.begin(); it != payload.end(); ++it) {
        if (it->isNull()) state.remove(it.key());
        else state.insert(it.key(), *it);
    }
    return true;
}

Media MediaRemoteStream::toMedia(const QJsonObject &state, qint64 nowMs)
{
    Media media;
    // Browsers play through helper processes, so prefer the app people know.
    media.appId = state.value("parentApplicationBundleIdentifier").toString();
    if (media.appId.isEmpty()) media.appId = state.value("bundleIdentifier").toString();
    media.session = "mediaremote:" + media.appId;
    media.title = state.value("title").toString();
    media.artist = state.value("artist").toString();
    media.album = state.value("album").toString();
    media.playing = state.value("playing").toBool();
    media.isAd = state.value("isAdvertisement").toBool();
    media.durationMs = qint64(state.value("durationMicros").toDouble() / 1000);
    if (state.contains("elapsedTimeMicros")) {
        qint64 position = qint64(state.value("elapsedTimeMicros").toDouble() / 1000);
        const qint64 taken = qint64(state.value("timestampEpochMicros").toDouble() / 1000);
        if (media.playing && taken > 0) position += std::max<qint64>(0, nowMs - taken);
        if (media.durationMs > 0) position = std::min(position, media.durationMs);
        media.positionMs = position;
    }
    return media;
}

QByteArray MediaRemoteStream::readableImage(const QByteArray &bytes)
{
    if (bytes.isEmpty() || bytes.startsWith("\xff\xd8\xff") || bytes.startsWith("\x89PNG")) return bytes;
    @autoreleasepool {
        NSData *data = [NSData dataWithBytes:bytes.constData() length:NSUInteger(bytes.size())];
        CGImageSourceRef source = CGImageSourceCreateWithData((__bridge CFDataRef)data, nil);
        if (!source) return {};
        NSDictionary *options = @{
            (id)kCGImageSourceCreateThumbnailFromImageAlways : @YES,
            (id)kCGImageSourceThumbnailMaxPixelSize : @600,
        };
        CGImageRef image = CGImageSourceCreateThumbnailAtIndex(source, 0, (__bridge CFDictionaryRef)options);
        CFRelease(source);
        if (!image) return {};
        NSBitmapImageRep *bitmap = [[NSBitmapImageRep alloc] initWithCGImage:image];
        CGImageRelease(image);
        return QByteArray::fromNSData([bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}]);
    }
}

// --- AppleScript ----------------------------------------------------------------

ScriptPoller::ScriptPoller(QObject *parent) : QObject(parent)
{
    m_timer.setInterval(ScriptInterval);
    connect(&m_timer, &QTimer::timeout, this, &ScriptPoller::poll);
}

void ScriptPoller::start()
{
    m_timer.start();
    poll();
}

void ScriptPoller::stop()
{
    m_timer.stop();
    for (const QString &app : std::as_const(m_known)) emit removed("applescript:" + app);
    m_known.clear();
}

void ScriptPoller::poll()
{
    for (const QString &app : {Spotify, Music}) {
        // Asking an app that is not running would launch it.
        if (isRunning(app)) ask(app);
        else if (m_known.remove(app)) emit removed("applescript:" + app);
    }
}

void ScriptPoller::ask(const QString &appId)
{
    if (m_running.contains(appId)) return;
    // Fields are separated by a character that cannot be typed in a title.
    const QString script = QString(R"(
        set sep to character id 31
        tell application id "%1"
            if player state is stopped then return "stopped"
            set t to current track
            set d to duration of t
            set extra to ""
            %2
            return (player state as text) & sep & (name of t) & sep & (artist of t) & sep & (album of t) & sep & ((d * %3) as integer) & sep & ((player position * 1000) as integer) & sep & extra
        end tell)").arg(appId,
             appId == Spotify ? "set extra to (artwork url of t) & sep & (spotify url of t)" : "",
             appId == Spotify ? "1" : "1000");  // Spotify counts in milliseconds.
    auto *process = new QProcess(this);
    m_running.insert(appId, process);
    connect(process, &QProcess::finished, this, [this, process, appId](int code) {
        m_running.remove(appId);
        process->deleteLater();
        if (!m_timer.isActive()) return;
        if (code != 0) {
            if (!m_warned)
                emit warning("AppleScript failed: " + QString::fromUtf8(process->readAllStandardError()).trimmed());
            m_warned = true;
            if (m_known.remove(appId)) emit removed("applescript:" + appId);
            return;
        }
        const Media media = parse(appId, QString::fromUtf8(process->readAllStandardOutput()));
        m_known.insert(appId);
        if (media.title.isEmpty()) emit removed(media.session);
        else emit updated(media);
    });
    QTimer::singleShot(8000, process, &QProcess::kill);
    process->start("/usr/bin/osascript", {"-e", script});
}

Media ScriptPoller::parse(const QString &appId, const QString &output)
{
    Media media;
    media.session = "applescript:" + appId;
    media.appId = appId;
    media.appName = appId == Spotify ? "Spotify" : "Music";
    const QStringList fields = output.trimmed().split(QChar(31));
    if (fields.size() < 6) return media;
    media.playing = fields[0] == "playing";
    media.title = fields[1];
    media.artist = fields[2];
    media.album = fields[3];
    media.durationMs = fields[4].toLongLong();
    media.positionMs = fields[5].toLongLong();
    if (fields.size() > 6) media.artUrl = fields[6];
    if (fields.size() > 7) {
        const QStringList uri = fields[7].split(':');
        if (uri.size() == 3 && uri[1] == "track") media.url = "https://open.spotify.com/track/" + uri[2];
        else if (uri.value(1) == "ad") media.isAd = true;
    }
    return media;
}

// --- Choosing between the two ------------------------------------------------------

MacSource::MacSource(QObject *parent) : MediaSource(parent)
{
    m_restart.setSingleShot(true);
    connect(&m_restart, &QTimer::timeout, this, &MacSource::useStream);
    connect(&m_stream, &MediaRemoteStream::state, this, &MacSource::onState);
    connect(&m_stream, &MediaRemoteStream::failed, this, &MacSource::onStreamFailed);
    connect(&m_scripts, &ScriptPoller::updated, this, &MediaSource::updated);
    connect(&m_scripts, &ScriptPoller::removed, this, &MediaSource::removed);
    connect(&m_scripts, &ScriptPoller::warning, this, &MediaSource::warning);

    m_background.setSingleShot(true);
    m_background.setInterval(BackgroundInterval);
    connect(&m_background, &QTimer::timeout, this, &MacSource::checkBackground);
    connect(&m_backgroundCheck, &QProcess::finished, this, [this] {
        const QByteArray output = m_backgroundCheck.readAllStandardOutput();
        if (m_backgroundApp.isEmpty()) return;
        for (const QJsonValue &value : QJsonDocument::fromJson(output).array()) {
            const QJsonObject state = value.toObject();
            Media media = MediaRemoteStream::toMedia(state, QDateTime::currentMSecsSinceEpoch());
            if (media.appId != m_backgroundApp || !media.playing) continue;
            media.appName = appName(media.appId);
            media.artwork = MediaRemoteStream::readableImage(
                QByteArray::fromBase64(state.value("artworkData").toString().toLatin1()));
            emit updated(media);
            return;
        }
        leaveBackground();
    });

    m_silence.setSingleShot(true);
    m_silence.setInterval(SilenceLimit);
    connect(&m_silence, &QTimer::timeout, this, [this] {
        // Apple may one day let the stream run but hand it nothing.
        if (!m_stream.hasDelivered()) useScripts("macOS no longer reports players to it");
    });
}

MacSource::~MacSource()
{
    m_backgroundCheck.disconnect(this);
    m_backgroundCheck.kill();
    m_backgroundCheck.waitForFinished(1000);
    for (id observer in (__bridge_transfer NSArray *)m_observers)
        [NSDistributedNotificationCenter.defaultCenter removeObserver:observer];
}

void MacSource::start()
{
    // Both players announce changes. That wakes the AppleScript fallback at
    // once, and reveals a stream that has gone silent.
    NSMutableArray *observers = [NSMutableArray array];
    for (NSString *name in @[ @"com.spotify.client.PlaybackStateChanged", @"com.apple.Music.playerInfo" ]) {
        [observers addObject:[NSDistributedNotificationCenter.defaultCenter
                                 addObserverForName:name
                                             object:nil
                                              queue:NSOperationQueue.mainQueue
                                         usingBlock:^(NSNotification *note) {
                                             onPlayerNotification(
                                                 [note.userInfo[@"Player State"] isEqual:@"Playing"]);
                                         }]];
    }
    m_observers = (__bridge_retained void *)observers;
    useStream();
}

QString MacSource::method() const
{
    if (!m_scripts.isActive()) return "MediaRemote (all apps)";
    const bool partial = QOperatingSystemVersion::current()
        >= QOperatingSystemVersion(QOperatingSystemVersion::MacOS, 26);
    return partial
        ? "AppleScript, partial (Spotify, and Music only for songs in your library)"
        : "AppleScript, partial (Spotify and Music only)";
}

void MacSource::useStream()
{
    m_uptime.start();
    m_stream.start();
}

void MacSource::onState(const QJsonObject &state)
{
    if (m_scripts.isActive()) {
        // Wait for real data before trusting the stream again.
        if (state.isEmpty()) return;
        m_scripts.stop();
        m_failures = 0;
        emit methodChanged();
    }
    if (!state.isEmpty()) m_silence.stop();

    const Media before = m_current;
    m_current = state.isEmpty() ? Media() : MediaRemoteStream::toMedia(state, QDateTime::currentMSecsSinceEpoch());
    if (!before.session.isEmpty() && before.session != m_current.session) {
        if (before.playing && !state.isEmpty()) followInBackground(before.appId);
        else emit removed(before.session);
    }
    if (state.isEmpty()) return;
    if (m_current.appId == m_backgroundApp) {
        m_background.stop();
        m_backgroundApp.clear();
    }

    m_current.appName = appName(m_current.appId);
    // The same cover comes with every update, so convert it only once.
    const QString artwork = state.value("artworkData").toString();
    if (artwork != m_artworkSource) {
        m_artworkSource = artwork;
        m_artwork = MediaRemoteStream::readableImage(QByteArray::fromBase64(artwork.toLatin1()));
    }
    m_current.artwork = m_artwork;
    emit updated(m_current);
}

void MacSource::followInBackground(const QString &appId)
{
    leaveBackground();
    m_backgroundApp = appId;
    checkBackground();
}

void MacSource::leaveBackground()
{
    m_background.stop();
    if (!m_backgroundApp.isEmpty()) emit removed("mediaremote:" + m_backgroundApp);
    m_backgroundApp.clear();
}

void MacSource::checkBackground()
{
    if (m_backgroundApp.isEmpty()) return;
    m_background.start();
    if (m_backgroundCheck.state() != QProcess::NotRunning) return;
    m_backgroundCheck.start(Perl, MediaRemoteStream::arguments({"get", "--micros", "--bundle-id=" + m_backgroundApp}));
}

void MacSource::onStreamFailed(const QString &reason)
{
    if (!m_current.session.isEmpty()) emit removed(m_current.session);
    m_current = {};
    leaveBackground();
    if (m_uptime.elapsed() > HealthyRun) m_failures = 0;
    ++m_failures;
    emit warning("mediaremote-adapter " + reason);
    if (m_failures >= FailuresBeforeScripts) useScripts(reason);
    const int delay = int(std::min<qint64>(LongestRestart, qint64(FirstRestart) << std::min(m_failures - 1, 16)));
    m_restart.start(delay);
}

void MacSource::useScripts(const QString &why)
{
    if (m_scripts.isActive()) return;
    emit warning("Using AppleScript, because " + why);
    m_scripts.start();
    emit methodChanged();
}

void MacSource::onPlayerNotification(bool playing)
{
    if (m_scripts.isActive()) m_scripts.poll();
    else if (playing && !m_stream.hasDelivered() && !m_silence.isActive()) m_silence.start();
}

std::unique_ptr<MediaSource> createPlatformSource() { return std::make_unique<MacSource>(); }
