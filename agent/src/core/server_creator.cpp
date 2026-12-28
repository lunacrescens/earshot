#include "server_creator.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QHostAddress>
#include <QHttpMultiPart>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QUrlQuery>

namespace {
constexpr auto Name = "earshot";
constexpr int NotFound = 10007;

QByteArray bundled(const char *file)
{
    QFile resource(QString(":/server/") + file);
    return resource.open(QIODevice::ReadOnly) ? resource.readAll() : QByteArray();
}

QString randomText(int length)
{
    // Without characters that look alike.
    static constexpr char Letters[] = "abcdefghjkmnpqrstuvwxyz23456789";
    QString text;
    for (int i = 0; i < length; ++i)
        text += QLatin1Char(Letters[QRandomGenerator::system()->bounded(int(sizeof Letters) - 1)]);
    return text;
}

void addPart(QHttpMultiPart *parts, const QString &name, const QString &fileName,
             const QByteArray &type, const QByteArray &content)
{
    QHttpPart part;
    QString disposition = QString("form-data; name=\"%1\"").arg(name);
    if (!fileName.isEmpty()) disposition += QString("; filename=\"%1\"").arg(fileName);
    part.setHeader(QNetworkRequest::ContentDispositionHeader, disposition);
    part.setHeader(QNetworkRequest::ContentTypeHeader, type);
    part.setBody(content);
    parts->append(part);
}
}

ServerCreator::Cloud ServerCreator::cloudflare()
{
    // Lets a developer rehearse the whole setup against a stand-in on the same
    // computer. Any other address is ignored, because tokens are sent there.
    const QUrl standIn(qEnvironmentVariable("EARSHOT_CLOUDFLARE_STAND_IN"));
    if (QHostAddress(standIn.host()).isLoopback())
        return {QUrl(standIn.toString() + "/client/v4"), [standIn](const QString &) { return standIn; }};
    return {QUrl("https://api.cloudflare.com/client/v4"), [](const QString &subdomain) {
                return QUrl(QString("https://%1.%2.workers.dev").arg(Name, subdomain));
            }};
}

ServerCreator::ServerCreator(QNetworkAccessManager *network, QObject *parent, Cloud cloud)
    : QObject(parent), m_network(network), m_cloud(std::move(cloud))
{
    m_poll.setSingleShot(true);
    connect(&m_poll, &QTimer::timeout, this, &ServerCreator::waitForServer);
}

QString ServerCreator::suggestPassword()
{
    QStringList groups;
    for (int i = 0; i < 5; ++i) groups += randomText(4);
    return groups.join('-');
}

QUrl ServerCreator::tokenPage()
{
    // Encoded by hand, because the page expects exactly this form.
    const QByteArray permissions = QByteArray(
        R"([{"key":"workers_scripts","type":"edit"},{"key":"account_settings","type":"read"}])").toPercentEncoding();
    return QUrl::fromEncoded("https://dash.cloudflare.com/profile/api-tokens?permissionGroupKeys="
                             + permissions + "&accountId=%2A&zoneId=all&name=Earshot%20setup");
}

void ServerCreator::start(const QString &cloudflareToken, const QString &password, const QString &computer)
{
    cancel();
    m_token = cloudflareToken;
    m_password = password;
    m_computer = computer;
    m_exists = false;
    listAccounts();
}

void ServerCreator::cancel()
{
    ++m_generation;
    m_poll.stop();
    m_token.clear();
    m_password.clear();
}

// --- The steps, in order -------------------------------------------------------

void ServerCreator::listAccounts()
{
    emit progress("Signing in to Cloudflare…");
    call("GET", "/accounts?per_page=50", {}, [this](const Answer &answer) {
        if (!answer.ok) return fail(answer);
        QList<Account> accounts;
        for (const QJsonValue &account : answer.result.toArray())
            accounts.append({account["id"].toString(), account["name"].toString()});
        if (accounts.isEmpty())
            return stop("This token cannot see a Cloudflare account. Create a new one with the button above, "
                        "and leave the settings on that page as they are.");
        if (accounts.size() == 1) useAccount(accounts.first().id);
        else emit chooseAccount(accounts);
    });
}

void ServerCreator::useAccount(const QString &id)
{
    m_account = id;
    lookForServer();
}

void ServerCreator::lookForServer()
{
    emit progress("Looking for an Earshot server…");
    call("GET", QString("/accounts/%1/workers/scripts/%2/settings").arg(m_account, Name), {},
         [this](const Answer &answer) {
             if (answer.code == NotFound || answer.http == 404) return findSubdomain();
             if (!answer.ok) return fail(answer);
             // Never replace something that merely has the same name.
             for (const QJsonValue &binding : answer.result["bindings"].toArray()) {
                 if (binding["name"].toString() != "EARSHOT") continue;
                 m_exists = true;
                 emit alreadyThere();
                 return;
             }
             stop("Your Cloudflare account already has a Worker named \"earshot\" that is not this app's server. "
                  "Rename or delete it in Cloudflare, then try again.");
         });
}

void ServerCreator::update() { findSubdomain(); }

void ServerCreator::findSubdomain()
{
    emit progress("Preparing your address…");
    const QString path = QString("/accounts/%1/workers/subdomain").arg(m_account);
    call("GET", path, {}, [this, path](const Answer &answer) {
        const QString subdomain = answer.result["subdomain"].toString();
        if (!subdomain.isEmpty()) {
            m_server = m_cloud.server(subdomain);
            return uploadWidget();
        }
        if (!answer.ok && answer.code != NotFound && answer.http != 404) return fail(answer);
        // A new account has no address yet. It can be renamed in Cloudflare.
        const QString wanted = "music-" + randomText(8);
        call("PUT", path, {{"subdomain", wanted}}, [this, wanted](const Answer &created) {
            if (!created.ok) return fail(created);
            m_server = m_cloud.server(created.result["subdomain"].toString(wanted));
            uploadWidget();
        });
    });
}

void ServerCreator::uploadWidget()
{
    emit progress("Uploading your server…");
    const QByteArray widget = bundled("widget.js");
    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash(widget + "js", QCryptographicHash::Sha256).toHex().left(32));
    const QJsonObject manifest{{"/widget.js", QJsonObject{{"hash", hash}, {"size", widget.size()}}}};
    call("POST", QString("/accounts/%1/workers/scripts/%2/assets-upload-session").arg(m_account, Name),
         {{"manifest", manifest}}, [this, widget, hash](const Answer &answer) {
             if (!answer.ok) return fail(answer);
             const QString session = answer.result["jwt"].toString();
             // Cloudflare already has this very file.
             if (answer.result["buckets"].toArray().isEmpty()) return uploadServer(session);
             auto *parts = new QHttpMultiPart(QHttpMultiPart::FormDataType);
             addPart(parts, hash, hash, "text/javascript", widget.toBase64());
             call("POST", apiUrl(QString("/accounts/%1/workers/assets/upload?base64=true").arg(m_account)),
                  parts, session, [this](const Answer &uploaded) {
                      if (!uploaded.ok) return fail(uploaded);
                      uploadServer(uploaded.result["jwt"].toString());
                  });
         });
}

void ServerCreator::uploadServer(const QString &assetsToken)
{
    QJsonObject metadata = QJsonDocument::fromJson(bundled("metadata.json")).object();
    QJsonArray bindings = metadata["bindings"].toArray();
    bindings.append(QJsonObject{{"type", "secret_text"}, {"name", "ADMIN_TOKEN"}, {"text", m_password}});
    metadata["bindings"] = bindings;
    QJsonObject assets = metadata["assets"].toObject();
    assets["jwt"] = assetsToken;
    metadata["assets"] = assets;
    if (m_exists) {
        // Its storage is there already. Keep secrets such as Spotify's.
        metadata.remove("migrations");
        metadata["keep_bindings"] = QJsonArray{"secret_text"};
    }
    auto *parts = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    addPart(parts, "metadata", {}, "application/json", QJsonDocument(metadata).toJson(QJsonDocument::Compact));
    addPart(parts, "index.js", "index.js", "application/javascript+module", bundled("index.js"));
    call("PUT", apiUrl(QString("/accounts/%1/workers/scripts/%2").arg(m_account, Name)), parts, m_token,
         [this](const Answer &answer) { answer.ok ? makePublic() : fail(answer); });
}

void ServerCreator::makePublic()
{
    call("POST", QString("/accounts/%1/workers/scripts/%2/subdomain").arg(m_account, Name),
         {{"enabled", true}, {"previews_enabled", false}}, [this](const Answer &answer) {
             if (!answer.ok) return fail(answer);
             m_token.clear();  // Everything else happens on the new server.
             m_giveUpAt = QDateTime::currentMSecsSinceEpoch() + m_cloud.patienceMs;
             emit progress("Starting your server. The first time, this can take a few minutes…");
             waitForServer();
         });
}

void ServerCreator::waitForServer()
{
    QUrl url = m_server;
    url.setPath("/setup/devices");
    // Adding this computer is also the test: it only works once the new
    // version, with the new password, is the one that answers.
    QNetworkReply *reply = m_network->post(
        request(url, m_password), QJsonDocument(QJsonObject{{"name", m_computer}}).toJson(QJsonDocument::Compact));
    const int generation = m_generation;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation] {
        reply->deleteLater();
        if (generation != m_generation) return;
        const QString token = QJsonDocument::fromJson(reply->readAll()).object()["token"].toString();
        if (!token.isEmpty()) {
            const QUrl server = m_server;
            cancel();
            emit done(server, token);
        } else if (QDateTime::currentMSecsSinceEpoch() < m_giveUpAt) {
            m_poll.start(m_cloud.pollMs);
        } else {
            stop(QString("Your server was created at %1, but it does not answer yet. Wait a few minutes, then "
                         "choose \"I already have a server\" and enter that address.").arg(m_server.toString()));
        }
    });
}

// --- Talking to Cloudflare -------------------------------------------------------

QUrl ServerCreator::apiUrl(const QString &path) const { return QUrl(m_cloud.api.toString() + path); }

QNetworkRequest ServerCreator::request(const QUrl &url, const QString &token) const
{
    QNetworkRequest request(url);
    request.setTransferTimeout(60'000);
    // Never carry a token or password to another address.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setRawHeader("Authorization", "Bearer " + token.toUtf8());
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    return request;
}

void ServerCreator::call(const QByteArray &verb, const QString &path, const QJsonObject &body, Next next)
{
    const QByteArray json = body.isEmpty() ? QByteArray() : QJsonDocument(body).toJson(QJsonDocument::Compact);
    onAnswer(m_network->sendCustomRequest(request(apiUrl(path), m_token), verb, json), std::move(next));
}

void ServerCreator::call(const QByteArray &verb, const QUrl &url, QHttpMultiPart *parts,
                         const QString &token, Next next)
{
    QNetworkRequest multipart = request(url, token);
    multipart.setHeader(QNetworkRequest::ContentTypeHeader, QVariant());  // Set with its boundary by Qt.
    QNetworkReply *reply = m_network->sendCustomRequest(multipart, verb, parts);
    parts->setParent(reply);
    onAnswer(reply, std::move(next));
}

void ServerCreator::onAnswer(QNetworkReply *reply, Next next)
{
    const int generation = m_generation;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, next = std::move(next)] {
        reply->deleteLater();
        if (generation != m_generation) return;
        const QJsonObject body = QJsonDocument::fromJson(reply->readAll()).object();
        const QJsonValue error = body["errors"].toArray().at(0);
        Answer answer;
        // Anything but Cloudflare's JSON is a proxy or a Wi-Fi login page.
        if (body.contains("success"))
            answer.http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        answer.ok = answer.http >= 200 && answer.http < 300 && body["success"].toBool();
        answer.code = error["code"].toInt();
        answer.message = error["message"].toString();
        answer.result = body["result"];
        next(answer);
    });
}

void ServerCreator::fail(const Answer &answer)
{
    if (answer.http == 0) return stop("Cannot reach Cloudflare. Check your internet connection and try again.");
    // 6003: not shaped like a token. 9109 and 10000: unknown, expired or without the permission.
    if (answer.http == 401 || answer.http == 403 || answer.code == 6003 || answer.code == 9109 || answer.code == 10000)
        return stop("Cloudflare does not accept this token. Copy it again, or create a new one with the button above.");
    stop(QString("Cloudflare says: %1 (code %2)")
             .arg(answer.message.isEmpty() ? "something went wrong" : answer.message).arg(answer.code));
}

void ServerCreator::stop(const QString &reason)
{
    cancel();
    emit failed(reason);
}
