#include "core/tracker.h"

#include <QTest>

namespace {
constexpr qint64 T0 = 1'800'000'000'000;

struct Harness {
    qint64 now = T0;
    QList<Report> sent;
    QStringList blocked{"browser"};
    Tracker tracker{[this](const QString &app) { return !blocked.contains(app); },
                    [this](const Report &report) { sent.append(report); }};

    void play(const QString &title, qint64 position = 0, bool playing = true,
              const QString &app = "music", qint64 duration = 200'000)
    {
        Media media;
        media.session = media.appId = app;
        media.title = title;
        media.artist = "Artist";
        media.durationMs = duration;
        if (position >= 0) media.positionMs = position;
        media.playing = playing;
        tracker.update(media, now);
    }
    void pause(const QString &title, qint64 position = 0) { play(title, position, false); }

    /// Moves time forward the way the real timer does.
    void wait(qint64 ms)
    {
        const qint64 end = now + ms;
        while (true) {
            const qint64 wake = tracker.nextWake(now);
            if (wake == 0 || wake > end) break;
            QVERIFY2(wake > now, "nextWake() must move forward");
            now = wake;
            tracker.tick(now);
        }
        now = end;
    }
    QString last() const
    {
        if (sent.isEmpty()) return "nothing";
        const Report &report = sent.last();
        return report.media.title + (report.playing ? " playing" : " paused") + (report.counted ? " counted" : "");
    }
};
}

class TrackerTest : public QObject {
    Q_OBJECT
private slots:
    void announcesAfterFiveSeconds()
    {
        Harness h;
        h.play("A");
        h.wait(4'999);
        QCOMPARE(h.sent.size(), 0);
        h.wait(1);
        QCOMPARE(h.last(), "A playing");
        QCOMPARE(h.sent.last().positionMs, 5'000);
    }

    void skippedSongsAreNeverSent()
    {
        Harness h;
        for (const char *title : {"A", "B", "C"}) {
            h.play(title);
            h.wait(3'000);
        }
        QCOMPARE(h.sent.size(), 0);
    }

    void countsAfterThirtySeconds()
    {
        Harness h;
        h.play("A");
        h.wait(29'999);
        QCOMPARE(h.last(), "A playing");
        h.wait(1);
        QCOMPARE(h.last(), "A playing counted");
        QCOMPARE(h.sent.size(), 2);
    }

    void countsAfterHalfOfAShortSong()
    {
        Harness h;
        h.play("A", 0, true, "music", 40'000);
        h.wait(19'999);
        QVERIFY(!h.sent.last().counted);
        h.wait(1);
        QVERIFY(h.sent.last().counted);
    }

    void timeSpentPausedDoesNotCount()
    {
        Harness h;
        h.play("A");
        h.wait(20'000);
        h.pause("A", 20'000);
        h.wait(60'000);
        QCOMPARE(h.last(), "A paused");
        h.play("A", 20'000);
        QCOMPARE(h.last(), "A playing");
        h.wait(9'999);
        QCOMPARE(h.last(), "A playing");
        h.wait(1);
        QCOMPARE(h.last(), "A playing counted");
    }

    void timeAsleepDoesNotCount()
    {
        Harness h;
        h.play("A");
        h.wait(6'000);
        h.now += 3'600'000;
        h.tracker.tick(h.now);
        QVERIFY(!h.sent.last().counted);
    }

    void sendsAHeartbeatEveryMinute()
    {
        Harness h;
        h.play("A", 0, true, "music", 900'000);
        h.wait(30'000);
        h.sent.clear();
        h.wait(180'000);
        QCOMPARE(h.sent.size(), 3);
        QCOMPARE(h.sent[0].at - T0, 90'000);
        QCOMPARE(h.sent[0].positionMs, 90'000);
    }

    void bridgesTheGapBetweenSongs()
    {
        Harness h;
        h.play("A");
        h.wait(30'000);
        h.tracker.remove("music", h.now);
        h.wait(1'500);
        h.play("B");
        h.wait(5'000);
        QCOMPARE(h.last(), "B playing");
        for (const Report &report : h.sent) QVERIFY(report.playing);
    }

    void reportsAPauseAtTheRightPosition()
    {
        Harness h;
        h.play("A");
        h.wait(10'000);
        h.pause("A", 10'000);
        h.wait(2'000);
        QCOMPARE(h.last(), "A paused");
        QCOMPARE(h.sent.last().positionMs, 10'000);
        QCOMPARE(h.sent.last().at, T0 + 10'000);
        QCOMPARE(h.tracker.nextWake(h.now), 0);
    }

    void loopedSongIsANewPlay()
    {
        Harness h;
        h.play("A", 0, true, "music", 60'000);
        h.wait(60'000);
        const QString first = h.sent.last().playId;
        h.play("A", 0, true, "music", 60'000);
        h.wait(5'000);
        QVERIFY(h.sent.last().playId != first);
        QVERIFY(!h.sent.last().counted);
    }

    void loopIsNoticedWithoutPositions()
    {
        Harness h;
        h.play("A", -1, true, "music", 60'000);
        h.wait(59'000);
        const QString first = h.sent.last().playId;
        h.wait(20'000);
        QVERIFY(h.sent.last().playId != first);
    }

    void seekingIsSentAtOnceAsTheSamePlay()
    {
        Harness h;
        h.play("A");
        h.wait(10'000);
        const Report before = h.sent.last();
        h.play("A", 90'000);
        QCOMPARE(h.sent.last().positionMs, 90'000);
        QCOMPARE(h.sent.last().playId, before.playId);
        const auto count = h.sent.size();
        h.play("A", 90'500);  // Ordinary jitter.
        QCOMPARE(h.sent.size(), count);
    }

    void unsharedAppsStayPrivate()
    {
        Harness h;
        h.play("Cat video", 0, true, "browser");
        h.wait(120'000);
        QCOMPARE(h.sent.size(), 0);
        QVERIFY(!h.tracker.current());
        h.blocked.clear();
        h.tracker.tick(h.now);
        h.wait(5'000);
        QCOMPARE(h.last(), "Cat video playing");
        h.blocked = {"browser"};
        h.tracker.tick(h.now);
        h.wait(2'000);
        QCOMPARE(h.last(), "Cat video paused");
    }

    void unsharedAppDoesNotInterruptMusic()
    {
        Harness h;
        h.play("A");
        h.wait(6'000);
        h.play("Cat video", 0, true, "browser");
        h.wait(20'000);
        QCOMPARE(h.last(), "A playing");
    }

    void newestPlayerWins()
    {
        Harness h;
        h.play("A");
        h.wait(6'000);
        h.play("B", 0, true, "other");
        h.wait(6'000);
        QCOMPARE(h.last(), "B playing");
        h.play("B", 6'000, false, "other");
        QCOMPARE(h.last(), "A playing");
    }

    void adsAndEmptyTitlesAreSkipped()
    {
        Harness h;
        Media ad;
        ad.session = ad.appId = "music";
        ad.title = "Buy things";
        ad.playing = ad.isAd = true;
        h.tracker.update(ad, h.now);
        h.wait(60'000);
        h.play("");
        h.wait(60'000);
        QCOMPARE(h.sent.size(), 0);
    }

    void hiddenSongStaysHiddenUntilTheNextOne()
    {
        Harness h;
        h.play("Secret");
        h.wait(40'000);
        h.sent.clear();
        QCOMPARE(h.tracker.hideCurrent(h.now)->title, "Secret");
        QVERIFY(h.tracker.isCurrentHidden());
        h.wait(100'000);
        h.pause("Secret", 140'000);
        h.wait(5'000);
        h.play("Secret", 140'000);
        h.wait(10'000);
        QCOMPARE(h.sent.size(), 0);
        h.play("Open");
        h.wait(5'000);
        QCOMPARE(h.last(), "Open playing");
        QVERIFY(!h.tracker.isCurrentHidden());
    }

    void hidingANewSongStillEndsTheOldOne()
    {
        Harness h;
        h.play("Fine");
        h.wait(6'000);
        h.play("Secret");
        h.wait(1'000);
        h.tracker.hideCurrent(h.now);
        h.wait(3'000);
        QCOMPARE(h.last(), "Fine paused");
    }

    void pausedSharingSendsNothing()
    {
        Harness h;
        h.play("A");
        h.wait(6'000);
        h.tracker.setPaused(true, h.now);
        QCOMPARE(h.last(), "A paused");
        h.sent.clear();
        h.play("B");
        h.wait(60'000);
        QCOMPARE(h.sent.size(), 0);
        h.tracker.setPaused(false, h.now);
        QCOMPARE(h.last(), "B playing counted");
    }
};

QTEST_GUILESS_MAIN(TrackerTest)
#include "tracker_test.moc"
