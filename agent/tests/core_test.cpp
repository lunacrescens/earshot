#include "core/apps.h"
#include "core/artwork.h"
#include "core/settings.h"

#include <QBuffer>
#include <QFileInfo>
#include <QImage>
#include <QTemporaryDir>
#include <QTest>

class CoreTest : public QObject {
    Q_OBJECT
private slots:
    void knownApps_data()
    {
        QTest::addColumn<QString>("id");
        QTest::addColumn<bool>("known");
        for (const char *id : {"com.spotify.client", "Spotify.exe", "SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify",
                               "com.apple.Music", "AppleInc.AppleMusicWin_nzyj5cx40ttqa!App", "com.tidal.desktop",
                               "org.kde.elisa", "foobar2000.exe", "strawberry"})
            QTest::newRow(id) << id << true;
        for (const char *id : {"com.apple.Safari", "Chrome", "firefox.exe", "org.videolan.vlc", "vlc", "mpv",
                               "Microsoft.ZuneVideo_8wekyb3d8bbwe!Microsoft.ZuneVideo", "com.google.Chrome",
                               "com.apple.podcasts", "", "com.example.music"})
            QTest::newRow(*id ? id : "empty") << id << false;
    }
    void knownApps()
    {
        QFETCH(QString, id);
        QTEST(isKnownMusicApp(id), "known");
    }

    void splitsAppleMusicArtist()
    {
        Media media;
        media.appId = "AppleInc.AppleMusicWin_nzyj5cx40ttqa!App";
        media.title = "Song";
        media.artist = QString::fromUtf8("The Artist \u2014 The Album \u2014 Deluxe");
        Media fixed = fixUp(media);
        QCOMPARE(fixed.artist, "The Artist");
        QCOMPARE(fixed.album, QString::fromUtf8("The Album \u2014 Deluxe"));

        media.artist = QString::fromUtf8("A \u2014 B \u2014 Album");
        media.album = "Album";
        QCOMPARE(fixUp(media).artist, QString::fromUtf8("A \u2014 B"));

        media.appId = "Spotify.exe";
        QCOMPARE(fixUp(media).artist, media.artist);
    }

    void recognisesAds()
    {
        Media media;
        media.appId = "com.spotify.client";
        media.title = "Great Deals";
        QVERIFY(fixUp(media).isAd);
        media.artist = "Somebody";
        QVERIFY(!fixUp(media).isAd);
        media.title = "Advertisement";
        QVERIFY(fixUp(media).isAd);
    }

    void serverUrls()
    {
        QCOMPARE(Settings::parseServer(" earshot.me.workers.dev/ ").toString(), "https://earshot.me.workers.dev");
        QCOMPARE(Settings::parseServer("https://a.b/setup?x=1").toString(), "https://a.b");
        QCOMPARE(Settings::parseServer("http://127.0.0.1:8787").toString(), "http://127.0.0.1:8787");
        QString error;
        QVERIFY(Settings::parseServer("http://earshot.example.com", &error).isEmpty());
        QVERIFY(error.contains("https"));
        QVERIFY(Settings::parseServer("").isEmpty());
        QVERIFY(Settings::parseServer("ftp://a.b").isEmpty());
    }

    void settingsAreSavedPrivately()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("sub/earshot.ini");
        const QString odd = "Weird/App%20!Name";
        {
            Settings settings(path);
            settings.setConnection("https://a.b", "es_token");
            QCOMPARE(settings.sharing(odd), Sharing::Unknown);
            QCOMPARE(settings.sharing("com.spotify.client"), Sharing::Share);
            settings.setSharing(odd, "Weird", true);
            settings.setSharing("com.spotify.client", "Spotify", false);
        }
        Settings settings(path);
        QVERIFY(settings.isConfigured());
        QCOMPARE(settings.sharing(odd), Sharing::Share);
        QCOMPARE(settings.sharing("com.spotify.client"), Sharing::Ignore);
        settings.rememberApp("com.spotify.client", "Spotify");
        QCOMPARE(settings.sharing("com.spotify.client"), Sharing::Ignore);
        QCOMPARE(settings.apps().size(), 2);
        QCOMPARE(settings.apps().last().id, odd);
#ifndef Q_OS_WIN
        QCOMPARE(int(QFileInfo(path).permissions() & (QFile::ReadGroup | QFile::ReadOther)), 0);
#endif
    }

    void artworkBecomesASmallJpeg()
    {
        QImage image(1200, 700, QImage::Format_RGB32);
        image.fill(Qt::red);
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");
        const Artwork art = ArtworkFinder::fromBytes(png);
        QVERIFY(art.jpeg.startsWith("\xff\xd8\xff"));
        QCOMPARE(QImage::fromData(art.jpeg).size(), QSize(300, 300));
        QCOMPARE(art.hash.size(), 64);
        QCOMPARE(ArtworkFinder::fromBytes(png).hash, art.hash);
        QVERIFY(ArtworkFinder::fromBytes("not an image").jpeg.isEmpty());

        ArtworkFinder finder(nullptr);
        Media media;
        media.artUrl = "data:image/png;base64," + QString::fromLatin1(png.toBase64());
        QByteArray hash;
        finder.find(media, false, [&](const Artwork &found) { hash = found.hash; });
        QCOMPARE(hash, art.hash);
    }

    void picksTheRightSearchResult()
    {
        // moc cannot read a raw string that contains "//".
        const QByteArray json = QByteArray(
            "{'results':["
            "{'trackName':'Song (Karaoke)','artistName':'Cover Band','artworkUrl100':'https://x/1/100x100bb.jpg'},"
            "{'trackName':'Song','artistName':'The Artist','collectionName':'Hits',"
            "'artworkUrl100':'https://x/2/100x100bb.jpg','trackViewUrl':'https://music.apple.com/2'},"
            "{'trackName':'Song','artistName':'The Artist','collectionName':'Real Album',"
            "'artworkUrl100':'https://x/3/100x100bb.jpg','trackViewUrl':'https://music.apple.com/3'}]}")
            .replace('\'', '"');
        Media media;
        media.title = "Song (feat. Guest)";
        media.artist = "The Artist";
        QCOMPARE(ArtworkFinder::parseSearch(json, media).first.toString(), "https://x/2/300x300bb.jpg");
        media.album = "Real Album";
        QCOMPARE(ArtworkFinder::parseSearch(json, media).second, "https://music.apple.com/3");
        media.artist = "Somebody Else";
        QVERIFY(ArtworkFinder::parseSearch(json, media).first.isEmpty());
        QVERIFY(ArtworkFinder::parseSearch("garbage", media).first.isEmpty());
    }
};

QTEST_GUILESS_MAIN(CoreTest)
#include "core_test.moc"
