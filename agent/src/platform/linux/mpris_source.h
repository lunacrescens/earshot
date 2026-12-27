#pragma once

#include "core/source.h"

#include <QDBusConnection>
#include <QDBusContext>
#include <QHash>
#include <QVariantMap>

/// Watches every MPRIS2 player on a D-Bus session bus.
class MprisSource : public MediaSource, protected QDBusContext {
    Q_OBJECT
public:
    explicit MprisSource(const QDBusConnection &bus, QObject *parent = nullptr);
    void start() override;
    QString method() const override;

    /// `player` holds the properties of org.mpris.MediaPlayer2.Player.
    static Media toMedia(const QString &service, const QString &desktopEntry,
                         const QString &identity, const QVariantMap &player);
    /// "org.mpris.MediaPlayer2.vlc.instance123" becomes "vlc".
    static QString shortName(const QString &service);
    static bool isPlayer(const QString &service);

private slots:
    void onOwnerChanged(const QString &service, const QString &before, const QString &after);
    void onPropertiesChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);
    void onSeeked(qlonglong position);

private:
    struct Player {
        QString desktopEntry;
        QString identity;
        QString owner;
    };
    void add(const QString &service);
    void drop(const QString &service);
    void refresh(const QString &service);
    void refreshSender();

    QDBusConnection m_bus;
    QHash<QString, Player> m_players;
};
