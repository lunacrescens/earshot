#include "core/reporter.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>

namespace {
/// Just enough HTTP to stand in for the Worker.
class FakeServer : public QTcpServer {
public:
    struct Request {
        QByteArray line;
        QByteArray body;
        QByteArray head;
        QJsonObject json() const { return QJsonDocument::fromJson(body).object(); }
    };
    QList<Request> requests;
    QByteArray status = "200 OK";
    QByteArray reply = R"({"ok":true})";

    FakeServer()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *socket = nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
                QByteArray data = socket->property("data").toByteArray() + socket->readAll();
                socket->setProperty("data", data);
                const auto end = data.indexOf("\r\n\r\n");
                if (end < 0) return;
                const QByteArray head = data.left(end);
                qsizetype length = 0;
                for (const QByteArray &line : head.split('\n'))
                    if (line.toLower().startsWith("content-length:")) length = line.mid(15).trimmed().toInt();
                if (data.size() < end + 4 + length) return;
                requests.append({head.left(head.indexOf(" HTTP")), data.mid(end + 4), head});
                socket->write("HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Length: "
                              + QByteArray::number(reply.size()) + "\r\n\r\n" + reply);
                socket->disconnectFromHost();
            });
        });
    }
    QUrl url() const { return QUrl(QString("http://127.0.0.1:%1").arg(serverPort())); }
};

Report report(const QString &title, bool playing = true)
{
    Report report;
    report.playing = playing;
    report.playId = title;
    report.positionMs = 5'000;
    report.at = Reporter::now();
    report.media.title = title;
    report.media.artist = "Artist";
    return report;
}
}

class ReporterTest : public QObject {
    Q_OBJECT
private slots:
    void sendsTheTokenAndTheSong()
    {
        FakeServer server;
        QNetworkAccessManager network;
        Reporter reporter(&network, nullptr, 600);
        reporter.setServer(server.url(), "es_secret");
        QTRY_COMPARE(server.requests.size(), 1);
        QCOMPARE(server.requests[0].line, "GET /api/status");
        QTRY_COMPARE(reporter.status(), Reporter::Status::Ok);

        // Connecting again has to show progress, even if nothing changed.
        QSignalSpy changed(&reporter, &Reporter::statusChanged);
        reporter.setServer(server.url(), "es_secret");
        QCOMPARE(reporter.status(), Reporter::Status::Connecting);
        QTRY_COMPARE(reporter.status(), Reporter::Status::Ok);
        QCOMPARE(changed.size(), 2);
        server.requests.remove(1);

        Report late = report("A");
        late.at -= 7'000;
        reporter.submit(late);
        QTRY_COMPARE(server.requests.size(), 2);
        const auto request = server.requests[1];
        QCOMPARE(request.line, "POST /api/update");
        QVERIFY(request.head.toLower().contains("authorization: bearer es_secret"));
        QCOMPARE(request.json()["track"].toObject()["title"].toString(), "A");
        // The position is corrected for the delay.
        QVERIFY(std::abs(request.json()["positionMs"].toInteger() - 12'000) < 500);
    }

    void uploadsArtworkOnlyWhenAsked()
    {
        FakeServer server;
        QNetworkAccessManager network;
        Reporter reporter(&network, nullptr, 600);
        reporter.setServer(server.url(), "t");
        QTRY_VERIFY(reporter.isIdle() && server.requests.size() == 1);
        Artwork art;
        art.jpeg = "jpeg bytes";
        art.hash = QCryptographicHash::hash(art.jpeg, QCryptographicHash::Sha256).toHex();
        server.reply = R"({"ok":true,"needArt":true})";
        reporter.setArtwork("A", art);
        reporter.submit(report("A"));
        QTRY_COMPARE(server.requests.size(), 3);
        QCOMPARE(server.requests[2].line, "PUT /art/" + art.hash);
        QCOMPARE(server.requests[2].body, art.jpeg);
        server.reply = R"({"ok":true,"needArt":false})";
        QTRY_VERIFY(reporter.isIdle());
        reporter.submit(report("A"));
        QTRY_VERIFY(reporter.isIdle());
        QTest::qWait(100);
        QCOMPARE(server.requests.size(), 4);
    }

    void keepsOnlyTheLatestStateWhileOffline()
    {
        QNetworkAccessManager network;
        Reporter reporter(&network, nullptr, 600);
        FakeServer server;
        server.status = "503 Service Unavailable";
        reporter.setServer(server.url(), "t");
        QTRY_COMPARE(reporter.status(), Reporter::Status::Offline);
        const auto before = server.requests.size();
        reporter.submit(report("A"));
        reporter.submit(report("B"));
        reporter.submit(report("C", false));
        QTest::qWait(200);
        QCOMPARE(server.requests.size(), before);  // Waiting before the next try.
        server.status = "200 OK";
        QTRY_COMPARE(reporter.status(), Reporter::Status::Ok);
        QTRY_VERIFY(reporter.isIdle());
        QList<QByteArray> updates;
        for (const auto &request : server.requests)
            if (request.line.startsWith("POST")) updates.append(request.body);
        QCOMPARE(updates.size(), 1);
        QVERIFY(updates[0].contains("\"C\"") && updates[0].contains("paused"));
    }

    void hidesASongEvenAfterAFailure()
    {
        FakeServer server;
        QNetworkAccessManager network;
        Reporter reporter(&network, nullptr, 600);
        server.status = "500 Oops";
        reporter.setServer(server.url(), "t");
        QTRY_COMPARE(reporter.status(), Reporter::Status::Offline);
        reporter.submit(report("Secret"));
        reporter.hide(report("Secret").media);
        server.status = "200 OK";
        QTRY_COMPARE(reporter.status(), Reporter::Status::Ok);
        QTRY_VERIFY(reporter.isIdle());
        QStringList hidden;
        for (const auto &request : server.requests) {
            QVERIFY(!request.line.startsWith("POST"));
            if (request.line == "DELETE /api/current") hidden.append(request.json()["title"].toString());
        }
        QCOMPARE(hidden, QStringList{"Secret"});
    }

    void reportsABadTokenAndSpotify()
    {
        FakeServer server;
        QNetworkAccessManager network;
        Reporter reporter(&network, nullptr, 600);
        server.status = "401 Unauthorized";
        server.reply = R"({"error":"unknown device token"})";
        reporter.setServer(server.url(), "t");
        QTRY_COMPARE(reporter.status(), Reporter::Status::BadToken);
        server.status = "200 OK";
        server.reply = R"({"ok":true,"spotify":"reconnect"})";
        reporter.setServer(server.url(), "t2");
        QTRY_VERIFY(reporter.spotifyNeedsReconnect());
        QCOMPARE(reporter.status(), Reporter::Status::Ok);
    }

    void aLoginPageIsNotTheServer()
    {
        FakeServer server;
        server.reply = "<html>Welcome to Hotel Wi-Fi</html>";
        QNetworkAccessManager network;
        Reporter reporter(&network, nullptr, 600);
        reporter.setServer(server.url(), "t");
        QTRY_COMPARE(reporter.status(), Reporter::Status::Offline);
    }
};

QTEST_GUILESS_MAIN(ReporterTest)
#include "reporter_test.moc"
