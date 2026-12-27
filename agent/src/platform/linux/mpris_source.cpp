#include "platform/linux/mpris_source.h"

#include "core/apps.h"

#include <QDBusArgument>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QRegularExpression>

namespace {
const QString Prefix = "org.mpris.MediaPlayer2.";
const QString Path = "/org/mpris/MediaPlayer2";
const QString RootInterface = "org.mpris.MediaPlayer2";
const QString PlayerInterface = "org.mpris.MediaPlayer2.Player";
const QString PropertiesInterface = "org.freedesktop.DBus.Properties";

QDBusMessage getAll(const QString &service, const QString &interface)
{
    QDBusMessage message = QDBusMessage::createMethodCall(service, Path, PropertiesInterface, "GetAll");
    message << interface;
    return message;
}

QVariantMap toMap(const QVariant &value)
{
    return value.canConvert<QDBusArgument>() ? qdbus_cast<QVariantMap>(value.value<QDBusArgument>())
                                             : value.toMap();
}

QString trackId(const QVariant &value)
{
    return value.canConvert<QDBusObjectPath>() ? value.value<QDBusObjectPath>().path() : value.toString();
}
}

MprisSource::MprisSource(const QDBusConnection &bus, QObject *parent) : MediaSource(parent), m_bus(bus) {}

QString MprisSource::method() const
{
    return m_bus.isConnected() ? "MPRIS (all apps)" : "None: no D-Bus session bus";
}

bool MprisSource::isPlayer(const QString &service)
{
    // playerctld repeats what the real players say.
    return service.startsWith(Prefix) && service != Prefix + "playerctld";
}

QString MprisSource::shortName(const QString &service)
{
    static const QRegularExpression instance("\\.instance[^.]*$");
    return service.mid(Prefix.size()).remove(instance);
}

void MprisSource::start()
{
    if (!m_bus.isConnected()) {
        emit warning("No D-Bus session bus. Start Earshot inside your user session.");
        return;
    }
    m_bus.connect("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameOwnerChanged",
                  this, SLOT(onOwnerChanged(QString, QString, QString)));
    // An empty service name listens to every player at once.
    m_bus.connect(QString(), Path, PropertiesInterface, "PropertiesChanged",
                  this, SLOT(onPropertiesChanged(QString, QVariantMap, QStringList)));
    m_bus.connect(QString(), Path, PlayerInterface, "Seeked", this, SLOT(onSeeked(qlonglong)));

    auto *names = new QDBusPendingCallWatcher(m_bus.interface()->asyncCall("ListNames"), this);
    connect(names, &QDBusPendingCallWatcher::finished, this, [this, names] {
        names->deleteLater();
        const QDBusPendingReply<QStringList> reply = *names;
        if (reply.isError()) return;
        for (const QString &service : reply.value())
            if (isPlayer(service)) add(service);
    });
}

void MprisSource::onOwnerChanged(const QString &service, const QString &, const QString &after)
{
    if (!isPlayer(service)) return;
    drop(service);
    if (!after.isEmpty()) add(service);
}

void MprisSource::add(const QString &service)
{
    // Signals name the sender by its unique address, so remember that.
    auto *owner = new QDBusPendingCallWatcher(m_bus.interface()->asyncCall("GetNameOwner", service), this);
    connect(owner, &QDBusPendingCallWatcher::finished, this, [this, owner, service] {
        owner->deleteLater();
        const QDBusPendingReply<QString> address = *owner;
        if (address.isError()) return;
        m_players[service] = {{}, shortName(service), address.value()};

        auto *root = new QDBusPendingCallWatcher(m_bus.asyncCall(getAll(service, RootInterface), 5000), this);
        connect(root, &QDBusPendingCallWatcher::finished, this, [this, root, service] {
            root->deleteLater();
            const auto player = m_players.find(service);
            if (player == m_players.end()) return;
            const QDBusPendingReply<QVariantMap> reply = *root;
            if (!reply.isError()) {
                player->desktopEntry = reply.value().value("DesktopEntry").toString();
                const QString identity = reply.value().value("Identity").toString();
                if (!identity.isEmpty()) player->identity = identity;
            }
            refresh(service);
        });
    });
}

void MprisSource::drop(const QString &service)
{
    if (m_players.remove(service)) emit removed(service);
}

void MprisSource::refreshSender()
{
    const QString sender = message().service();
    for (auto it = m_players.cbegin(); it != m_players.cend(); ++it)
        if (it->owner == sender) refresh(it.key());
}

void MprisSource::onPropertiesChanged(const QString &interface, const QVariantMap &, const QStringList &)
{
    // Players differ in what they include here, so always read everything.
    if (interface == PlayerInterface) refreshSender();
}

void MprisSource::onSeeked(qlonglong) { refreshSender(); }

void MprisSource::refresh(const QString &service)
{
    auto *call = new QDBusPendingCallWatcher(m_bus.asyncCall(getAll(service, PlayerInterface), 5000), this);
    connect(call, &QDBusPendingCallWatcher::finished, this, [this, call, service] {
        call->deleteLater();
        const auto player = m_players.constFind(service);
        const QDBusPendingReply<QVariantMap> reply = *call;
        if (player == m_players.constEnd() || reply.isError()) return;
        emit updated(toMedia(service, player->desktopEntry, player->identity, reply.value()));
    });
}

Media MprisSource::toMedia(const QString &service, const QString &desktopEntry,
                           const QString &identity, const QVariantMap &player)
{
    const QVariantMap metadata = toMap(player.value("Metadata"));
    Media media;
    media.session = service;
    media.appId = desktopEntry.isEmpty() ? shortName(service) : desktopEntry;
    media.appName = identity;
    media.playing = player.value("PlaybackStatus").toString() == "Playing";
    media.title = metadata.value("xesam:title").toString();
    // Usually a list, but some players send plain text.
    media.artist = metadata.value("xesam:artist").toStringList().join(", ");
    media.album = metadata.value("xesam:album").toString();
    media.durationMs = std::max<qint64>(0, metadata.value("mpris:length").toLongLong() / 1000);
    if (player.contains("Position"))
        media.positionMs = std::max<qint64>(0, player.value("Position").toLongLong() / 1000);
    media.artUrl = metadata.value("mpris:artUrl").toString();
    const QString track = trackId(metadata.value("mpris:trackid"));
    media.isAd = track.startsWith("spotify:ad:") || track.startsWith("/com/spotify/ad/");
    // For browsers this is the address of the page, which is nobody's business.
    const QString url = metadata.value("xesam:url").toString();
    if (isKnownMusicApp(media.appId) && url.startsWith("https://")) media.url = url;
    return media;
}
