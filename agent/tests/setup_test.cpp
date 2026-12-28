#include "core/pairing.h"
#include "core/server_creator.h"

#include "fake_server.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTest>
#include <QUrlQuery>

namespace {
const QString Password = "a-long-enough-password";

QByteArray success(const QByteArray &result) { return R"({"success":true,"errors":[],"result":)" + result + "}"; }
QByteArray error(int code, const QByteArray &message)
{
    return R"({"success":false,"result":null,"errors":[{"code":)" + QByteArray::number(code) + R"(,"message":")"
        + message + "\"}]}";
}

/// Cloudflare's API and the server it starts, both on one port.
class FakeCloudflare : public FakeServer {
public:
    QByteArray accounts = R"([{"id":"acc1","name":"Mine"}])";
    QByteArray bindings;  ///< Of the Worker that is there already, if any.
    bool hasSubdomain = true;
    bool knowsWidget = false;
    int silentFor = 0;  ///< How often the new server does not answer yet.
    std::pair<int, QByteArray> uploadAnswer{200, success("{}")};

    FakeCloudflare()
    {
        answer = [this](const Request &request) { return reply(request); };
    }
    ServerCreator::Cloud cloud(int patienceMs = 5'000)
    {
        return {QUrl(url().toString() + "/v4"),
                [this](const QString &name) { subdomain = name; return url(); }, 20, patienceMs};
    }
    QByteArray lines() const
    {
        QByteArray all;
        for (const Request &request : requests) all += request.line + '\n';
        return all;
    }
    const Request &find(const QByteArray &line) const
    {
        for (const Request &request : requests)
            if (request.line == line) return request;
        qFatal("No request %s", line.constData());
    }
    QString subdomain;

private:
    std::pair<int, QByteArray> reply(const Request &request)
    {
        const QByteArray &line = request.line;
        const QByteArray script = "/v4/accounts/acc1/workers/scripts/earshot";
        if (line == "GET /v4/accounts?per_page=50") return {200, success(accounts)};
        if (line == "GET " + script + "/settings")
            return bindings.isEmpty() ? std::pair{404, error(10007, "This Worker does not exist on your account.")}
                                      : std::pair{200, success(R"({"bindings":)" + bindings + "}")};
        if (line == "GET /v4/accounts/acc1/workers/subdomain")
            return hasSubdomain ? std::pair{200, success(R"({"subdomain":"mine"})")}
                                : std::pair{404, error(10007, "No subdomain")};
        if (line == "PUT /v4/accounts/acc1/workers/subdomain")
            return {200, success(QJsonDocument(request.json()).toJson())};
        if (line == "POST " + script + "/assets-upload-session")
            return {200, success(knowsWidget ? R"({"jwt":"complete","buckets":[]})"
                                             : R"({"jwt":"session","buckets":[["x"]]})")};
        if (line == "POST /v4/accounts/acc1/workers/assets/upload?base64=true")
            return {201, success(R"({"jwt":"complete"})")};
        if (line == "PUT " + script) return uploadAnswer;
        if (line == "POST " + script + "/subdomain") return {200, success(R"({"enabled":true})")};
        if (line == "POST /setup/devices")
            return silentFor-- > 0 ? std::pair{404, QByteArray("nothing here yet")}
                                   : std::pair{201, QByteArray(R"({"token":"es_new"})")};
        return {500, "{}"};
    }
};

QJsonObject metadata(const FakeServer::Request &upload)
{
    const auto start = upload.body.indexOf("\r\n\r\n", upload.body.indexOf("name=\"metadata\"")) + 4;
    return QJsonDocument::fromJson(upload.body.mid(start, upload.body.indexOf("\r\n--", start) - start)).object();
}
}

class SetupTest : public QObject {
    Q_OBJECT
    QNetworkAccessManager m_network;

private slots:
    void createsAServer()
    {
        FakeCloudflare cloudflare;
        cloudflare.silentFor = 3;
        ServerCreator creator(&m_network, nullptr, cloudflare.cloud());
        QSignalSpy done(&creator, &ServerCreator::done);
        QSignalSpy failed(&creator, &ServerCreator::failed);
        creator.start("cf-token", Password, "Laptop");
        QTRY_COMPARE(done.size() + failed.size(), 1);
        QCOMPARE(failed.size(), 0);
        QCOMPARE(done[0][0].toUrl(), cloudflare.url());
        QCOMPARE(done[0][1].toString(), "es_new");
        QCOMPARE(cloudflare.subdomain, "mine");

        const QByteArray script = "/v4/accounts/acc1/workers/scripts/earshot";
        // The widget goes up with the session's own token, as base64.
        const auto &widget = cloudflare.find("POST /v4/accounts/acc1/workers/assets/upload?base64=true");
        QVERIFY(widget.head.contains("authorization: Bearer session"));
        const QJsonObject session = cloudflare.find("POST " + script + "/assets-upload-session").json();
        const QJsonObject manifest = session["manifest"]["/widget.js"].toObject();
        const QByteArray hash = manifest["hash"].toString().toLatin1();
        QCOMPARE(hash.size(), 32);
        QVERIFY(widget.body.contains("name=\"" + hash + "\""));
        const auto start = widget.body.indexOf("\r\n\r\n") + 4;
        const QByteArray sent = QByteArray::fromBase64(widget.body.mid(start, widget.body.indexOf("\r\n--", start) - start));
        QVERIFY(sent.contains("now-playing"));
        QCOMPARE(manifest["size"].toInt(), sent.size());

        const auto &upload = cloudflare.find("PUT " + script);
        QVERIFY(upload.head.contains("authorization: Bearer cf-token"));
        QVERIFY(upload.head.contains("multipart/form-data; boundary="));
        QVERIFY(upload.body.contains("name=\"index.js\"; filename=\"index.js\""));
        QVERIFY(upload.body.toLower().contains("content-type: application/javascript+module"));
        const QJsonObject meta = metadata(upload);
        QCOMPARE(meta["main_module"].toString(), "index.js");
        QCOMPARE(meta["assets"]["jwt"].toString(), "complete");
        QVERIFY(meta["assets"]["config"]["_headers"].toString().contains("Access-Control-Allow-Origin"));
        QCOMPARE(meta["migrations"]["new_tag"].toString(), "v1");
        QVERIFY(!meta.contains("keep_bindings"));
        QCOMPARE(meta["bindings"][0]["class_name"].toString(), "NowPlaying");
        QCOMPARE(meta["bindings"][1]["name"].toString(), "ADMIN_TOKEN");
        QCOMPARE(meta["bindings"][1]["text"].toString(), Password);

        // The person's Cloudflare token stays between the app and Cloudflare.
        for (const auto &request : cloudflare.requests)
            if (!request.line.contains("/v4/")) QVERIFY(!request.head.contains("cf-token"));
        const auto &computer = cloudflare.find("POST /setup/devices");
        QVERIFY(computer.head.contains(Password.toLatin1()));
        QCOMPARE(computer.json()["name"].toString(), "Laptop");
    }

    void givesANewAccountAnAddress()
    {
        FakeCloudflare cloudflare;
        cloudflare.hasSubdomain = false;
        cloudflare.knowsWidget = true;
        ServerCreator creator(&m_network, nullptr, cloudflare.cloud());
        QSignalSpy done(&creator, &ServerCreator::done);
        creator.start("cf-token", Password, "Laptop");
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(QRegularExpression("^music-[a-z0-9]{8}$").match(cloudflare.subdomain).hasMatch());
        QVERIFY(!cloudflare.lines().contains("assets/upload?"));
    }

    void asksBeforeUpdatingAndKeepsSecrets()
    {
        FakeCloudflare cloudflare;
        cloudflare.accounts = R"([{"id":"other","name":"Work"},{"id":"acc1","name":"Mine"}])";
        cloudflare.bindings = R"([{"type":"durable_object_namespace","name":"EARSHOT"}])";
        ServerCreator creator(&m_network, nullptr, cloudflare.cloud());
        QSignalSpy choose(&creator, &ServerCreator::chooseAccount);
        QSignalSpy there(&creator, &ServerCreator::alreadyThere);
        QSignalSpy done(&creator, &ServerCreator::done);
        creator.start("cf-token", Password, "Laptop");
        QTRY_COMPARE(choose.size(), 1);
        creator.useAccount("acc1");
        QTRY_COMPARE(there.size(), 1);
        QTest::qWait(50);
        QVERIFY(!cloudflare.lines().contains("PUT "));
        creator.update();
        QTRY_COMPARE(done.size(), 1);
        const QJsonObject meta = metadata(cloudflare.find("PUT /v4/accounts/acc1/workers/scripts/earshot"));
        QVERIFY(!meta.contains("migrations"));
        QCOMPARE(meta["keep_bindings"].toArray(), QJsonArray{"secret_text"});
    }

    void leavesAnotherWorkerAlone()
    {
        FakeCloudflare cloudflare;
        cloudflare.bindings = R"([{"type":"kv_namespace","name":"SHOP"}])";
        ServerCreator creator(&m_network, nullptr, cloudflare.cloud());
        QSignalSpy failed(&creator, &ServerCreator::failed);
        creator.start("cf-token", Password, "Laptop");
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(failed[0][0].toString().contains("not this app's server"));
        QVERIFY(!cloudflare.lines().contains("PUT "));
        QVERIFY(!cloudflare.lines().contains("POST "));
    }

    void explainsFailures()
    {
        const auto reason = [this](FakeCloudflare &cloudflare, int patience = 5'000) {
            ServerCreator creator(&m_network, nullptr, cloudflare.cloud(patience));
            QSignalSpy failed(&creator, &ServerCreator::failed);
            creator.start("cf-token", Password, "Laptop");
            if (failed.isEmpty()) failed.wait();
            return failed.isEmpty() ? QString() : failed[0][0].toString();
        };
        {
            FakeCloudflare cloudflare;
            cloudflare.answer = [](const auto &) { return std::pair{403, error(9109, "Invalid access token")}; };
            QVERIFY(reason(cloudflare).contains("does not accept this token"));
        }
        {
            FakeCloudflare cloudflare;  // A Wi-Fi login page.
            cloudflare.answer = [](const auto &) { return std::pair{200, QByteArray("<html>")}; };
            QVERIFY(reason(cloudflare).contains("Cannot reach Cloudflare"));
        }
        {
            FakeCloudflare cloudflare;
            cloudflare.accounts = "[]";
            QVERIFY(reason(cloudflare).contains("cannot see a Cloudflare account"));
        }
        {
            FakeCloudflare cloudflare;
            cloudflare.uploadAnswer = {400, error(10034, "Verify your email address")};
            QCOMPARE(reason(cloudflare), "Cloudflare says: Verify your email address (code 10034)");
        }
        {
            FakeCloudflare cloudflare;
            cloudflare.silentFor = 1'000'000;
            QVERIFY(reason(cloudflare, 200).contains(cloudflare.url().toString()));
        }
    }

    void cancelStopsEverything()
    {
        FakeCloudflare cloudflare;
        cloudflare.silentFor = 1'000'000;
        ServerCreator creator(&m_network, nullptr, cloudflare.cloud());
        QSignalSpy done(&creator, &ServerCreator::done);
        QSignalSpy failed(&creator, &ServerCreator::failed);
        creator.start("cf-token", Password, "Laptop");
        QTRY_VERIFY(!cloudflare.requests.isEmpty());
        creator.cancel();
        // One request may have been on its way already.
        const auto most = cloudflare.requests.size() + 1;
        QTest::qWait(200);
        QVERIFY(cloudflare.requests.size() <= most);
        QCOMPARE(done.size() + failed.size(), 0);
    }

    void tokenPageAndPassword()
    {
        const QUrlQuery query(ServerCreator::tokenPage());
        const auto keys = QJsonDocument::fromJson(
            query.queryItemValue("permissionGroupKeys", QUrl::FullyDecoded).toUtf8()).array();
        QCOMPARE(keys.size(), 2);
        QCOMPARE(keys[0].toObject(), (QJsonObject{{"key", "workers_scripts"}, {"type", "edit"}}));
        const QString password = ServerCreator::suggestPassword();
        QVERIFY(password.size() >= ServerCreator::ShortestPassword);
        QVERIFY(password != ServerCreator::suggestPassword());
        QCOMPARE(ServerCreator::cloudflare().server("me"), QUrl("https://earshot.me.workers.dev"));
        qputenv("EARSHOT_CLOUDFLARE_STAND_IN", "https://evil.test");
        QCOMPARE(ServerCreator::cloudflare().api.host(), "api.cloudflare.com");
        qunsetenv("EARSHOT_CLOUDFLARE_STAND_IN");
    }

    void pairsAfterApproval()
    {
        FakeServer server;
        bool approved = false;
        server.answer = [&](const FakeServer::Request &request) {
            if (request.line == "GET /api/now") return std::pair{200, QByteArray(R"({"state":"none"})")};
            return approved ? std::pair{200, QByteArray(R"({"ok":true})")}
                            : std::pair{401, QByteArray(R"({"error":"unauthorized"})")};
        };
        Pairing pairing(&m_network, nullptr, 20);
        QSignalSpy approve(&pairing, &Pairing::approve);
        QSignalSpy done(&pairing, &Pairing::done);
        pairing.start(server.url(), "Ada's + Mac");
        QTRY_COMPARE(approve.size(), 1);
        QTRY_VERIFY(server.requests.size() > 3);
        QCOMPARE(done.size(), 0);
        approved = true;
        QTRY_COMPARE(done.size(), 1);

        const QString token = done[0][1].toString();
        const QString hash = QString::fromLatin1(QCryptographicHash::hash(token.toUtf8(), QCryptographicHash::Sha256).toHex());
        const QUrl page = approve[0][0].toUrl();
        QCOMPARE(page.path(), "/setup");
        QCOMPARE(page.query(QUrl::FullyEncoded), "pair=" + hash + "&name=Ada%27s%20%2B%20Mac");
        QCOMPARE(approve[0][1].toString().remove(' '), hash.left(6).toUpper());
        QVERIFY(!page.toString().contains(token));
        QVERIFY(!server.requests[0].head.toLower().contains("authorization"));
        QVERIFY(server.requests.last().head.contains("Bearer " + token.toLatin1()));
        const auto count = server.requests.size();
        QTest::qWait(80);
        QCOMPARE(server.requests.size(), count);
    }

    void pairingNeedsAnEarshotServer()
    {
        FakeServer server;
        server.reply = "<html>";
        Pairing pairing(&m_network, nullptr, 20);
        QSignalSpy approve(&pairing, &Pairing::approve);
        QSignalSpy failed(&pairing, &Pairing::failed);
        pairing.start(server.url(), "x");
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(approve.size(), 0);
    }
};

QTEST_GUILESS_MAIN(SetupTest)
#include "setup_test.moc"
