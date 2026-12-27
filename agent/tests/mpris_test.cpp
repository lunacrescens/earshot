#include "platform/linux/mpris_source.h"

#include <QDBusAbstractAdaptor>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QSignalSpy>
#include <QTest>

/// A stand-in for a real player, on its own bus connection.
class RootAdaptor : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2")
    Q_PROPERTY(QString Identity READ identity)
    Q_PROPERTY(QString DesktopEntry READ desktopEntry)
public:
    explicit RootAdaptor(QObject *parent) : QDBusAbstractAdaptor(parent) {}
    QString identity() const { return "Strawberry"; }
    QString desktopEntry() const { return "org.strawberrymusicplayer.strawberry"; }
};

class PlayerAdaptor : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2.Player")
    Q_PROPERTY(QString PlaybackStatus READ status)
    Q_PROPERTY(QVariantMap Metadata READ metadata)
    Q_PROPERTY(qlonglong Position READ position)
public:
    explicit PlayerAdaptor(QObject *parent) : QDBusAbstractAdaptor(parent) {}
    QString status() const { return m_status; }
    QVariantMap metadata() const { return m_metadata; }
    qlonglong position() const { return m_position; }
    QString m_status = "Playing";
    QVariantMap m_metadata{{"xesam:title", "Song"}, {"xesam:artist", QStringList{"A", "B"}},
                           {"mpris:length", qlonglong(200'000'000)}};
    qlonglong m_position = 5'000'000;
};

class MprisTest : public QObject {
    Q_OBJECT
private slots:
    void readsProperties()
    {
        const QVariantMap metadata{
            {"xesam:title", "Song"}, {"xesam:artist", QStringList{"A", "B"}}, {"xesam:album", "Album"},
            {"mpris:length", qulonglong(200'000'000)}, {"mpris:artUrl", "file:///tmp/a.png"},
            {"xesam:url", "https://open.spotify.com/track/1"},
            {"mpris:trackid", QVariant::fromValue(QDBusObjectPath("/com/spotify/track/1"))}};
        QVariantMap player{{"PlaybackStatus", "Playing"}, {"Metadata", metadata}, {"Position", qlonglong(1'500'000)}};
        Media media = MprisSource::toMedia("org.mpris.MediaPlayer2.spotify", "spotify", "Spotify", player);
        QCOMPARE(media.artist, "A, B");
        QCOMPARE(media.durationMs, 200'000);
        QCOMPARE(*media.positionMs, 1'500);
        QCOMPARE(media.url, "https://open.spotify.com/track/1");
        QVERIFY(media.playing && !media.isAd);

        media = MprisSource::toMedia("org.mpris.MediaPlayer2.firefox.instance_1_2", {}, "Firefox", player);
        QCOMPARE(media.appId, "firefox");
        QVERIFY(media.url.isEmpty());

        QVariantMap ad = metadata;
        ad["mpris:trackid"] = "spotify:ad:1";
        player["Metadata"] = ad;
        QVERIFY(MprisSource::toMedia("org.mpris.MediaPlayer2.spotify", "spotify", "Spotify", player).isAd);
    }

    void ignoresPlayerctld()
    {
        QVERIFY(MprisSource::isPlayer("org.mpris.MediaPlayer2.vlc.instance12"));
        QVERIFY(!MprisSource::isPlayer("org.mpris.MediaPlayer2.playerctld"));
        QVERIFY(!MprisSource::isPlayer("org.freedesktop.Notifications"));
        QCOMPARE(MprisSource::shortName("org.mpris.MediaPlayer2.vlc.instance12"), "vlc");
    }

    void followsARealBus()
    {
        const QDBusConnection bus = QDBusConnection::sessionBus();
        if (!bus.isConnected()) QSKIP("Needs a session bus: run under dbus-run-session");
        qRegisterMetaType<Media>();
        MprisSource source(bus);
        QSignalSpy updated(&source, &MediaSource::updated);
        QSignalSpy removed(&source, &MediaSource::removed);
        source.start();

        QDBusConnection other = QDBusConnection::connectToBus(QDBusConnection::SessionBus, "fake-player");
        QObject object;
        new RootAdaptor(&object);
        auto *player = new PlayerAdaptor(&object);
        QVERIFY(other.registerObject("/org/mpris/MediaPlayer2", &object));
        const QString service = "org.mpris.MediaPlayer2.strawberry";
        QVERIFY(other.registerService(service));

        QTRY_VERIFY(!updated.isEmpty());
        Media media = updated.last().first().value<Media>();
        QCOMPARE(media.title, "Song");
        QCOMPARE(media.artist, "A, B");
        QCOMPARE(media.appId, "org.strawberrymusicplayer.strawberry");
        QCOMPARE(*media.positionMs, 5'000);

        player->m_status = "Paused";
        QDBusMessage changed = QDBusMessage::createSignal(
            "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties", "PropertiesChanged");
        changed << "org.mpris.MediaPlayer2.Player" << QVariantMap{{"PlaybackStatus", "Paused"}} << QStringList();
        other.send(changed);
        QTRY_VERIFY(!updated.last().first().value<Media>().playing);

        other.unregisterService(service);
        QTRY_COMPARE(removed.size(), 1);
        QCOMPARE(removed.first().first().toString(), service);
    }
};

QTEST_GUILESS_MAIN(MprisTest)
#include "mpris_test.moc"
