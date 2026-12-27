#include "platform/mac/mac_source.h"

#include <QImage>
#include <QTest>

class MacTest : public QObject {
    Q_OBJECT
private slots:
    void appliesFullAndPartialUpdates()
    {
        QJsonObject state;
        QVERIFY(MediaRemoteStream::applyLine(R"({"type":"data","diff":false,"payload":{
            "bundleIdentifier":"com.spotify.client","title":"A","artist":"B","playing":true,
            "durationMicros":200000000,"elapsedTimeMicros":10000000,"timestampEpochMicros":1000000000}})", state));
        Media media = MediaRemoteStream::toMedia(state, 1'003'000);
        QCOMPARE(media.title, "A");
        QCOMPARE(media.durationMs, 200'000);
        QCOMPARE(*media.positionMs, 13'000);
        QVERIFY(media.playing);

        QVERIFY(MediaRemoteStream::applyLine(R"({"type":"data","diff":true,"payload":{"title":"C","artist":null,"playing":false}})", state));
        media = MediaRemoteStream::toMedia(state, 1'003'000);
        QCOMPARE(media.title, "C");
        QVERIFY(media.artist.isEmpty());
        QCOMPARE(*media.positionMs, 10'000);

        QVERIFY(MediaRemoteStream::applyLine(R"({"type":"data","diff":false,"payload":{}})", state));
        QVERIFY(state.isEmpty());
        QVERIFY(!MediaRemoteStream::applyLine("noise\n", state));
    }

    void prefersTheParentApp()
    {
        const Media media = MediaRemoteStream::toMedia(
            {{"bundleIdentifier", "com.apple.WebKit.GPU"}, {"parentApplicationBundleIdentifier", "com.apple.Safari"}}, 0);
        QCOMPARE(media.appId, "com.apple.Safari");
    }

    void convertsTiffArtwork()
    {
        // A 2×2 grey TIFF. macOS hands covers over in this format.
        const QByteArray tiff = QByteArray::fromHex(
            "4d4d002a0000000c8080808000080100000300000001000200000101000300000001000200000102000300000001"
            "000800000103000300000001000100000106000300000001000100000111000400000001000000080116000300000001"
            "0002000001170004000000010000000400000000");
        QVERIFY(QImage::fromData(tiff).isNull());
        QCOMPARE(QImage::fromData(MediaRemoteStream::readableImage(tiff)).size(), QSize(2, 2));
        QVERIFY(MediaRemoteStream::readableImage("not an image").isEmpty());
    }

    void parsesAppleScriptOutput()
    {
        const QString output = QStringList{"playing", "A", "B", "C", "200000", "15000", "https://i.scdn.co/x",
                                           "spotify:track:abc"}.join(QChar(31)) + '\n';
        const Media media = ScriptPoller::parse("com.spotify.client", output);
        QVERIFY(media.playing);
        QCOMPARE(media.album, "C");
        QCOMPARE(*media.positionMs, 15'000);
        QCOMPARE(media.url, "https://open.spotify.com/track/abc");
        QVERIFY(ScriptPoller::parse("com.apple.Music", "stopped\n").title.isEmpty());
    }
};

QTEST_GUILESS_MAIN(MacTest)
#include "mac_test.moc"
