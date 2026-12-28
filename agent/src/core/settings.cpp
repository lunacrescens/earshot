#include "settings.h"

#include "apps.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QStandardPaths>

namespace {
QString resolve(const QString &path)
{
    const QString file = path.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/earshot.ini"
        : QFileInfo(path).absoluteFilePath();
    QDir().mkpath(QFileInfo(file).path());
    return file;
}

QString appKey(const QString &appId)
{
    // Slashes and percent signs have a meaning in QSettings keys.
    return "apps/" + QString::fromLatin1(appId.toUtf8().toBase64(QByteArray::Base64UrlEncoding));
}
}

Settings::Settings(const QString &path) : m_store(resolve(path), QSettings::IniFormat)
{
    save();
}

void Settings::save()
{
    m_store.sync();
    QFile::setPermissions(m_store.fileName(), QFile::ReadOwner | QFile::WriteOwner);
}

QString Settings::server() const { return m_store.value("server").toString(); }
QString Settings::token() const { return m_store.value("token").toString(); }

void Settings::setConnection(const QString &server, const QString &token)
{
    m_store.setValue("server", server);
    m_store.setValue("token", token);
    save();
}

QString Settings::embedCode() const
{
    return QString("<script src=\"%1/widget.js\" defer></script>\n<now-playing></now-playing>").arg(server());
}

bool Settings::sharingPaused() const { return m_store.value("paused", false).toBool(); }

void Settings::setSharingPaused(bool paused)
{
    m_store.setValue("paused", paused);
    save();
}

bool Settings::lookUpArtwork() const { return m_store.value("lookUpArtwork", true).toBool(); }

void Settings::setLookUpArtwork(bool on)
{
    m_store.setValue("lookUpArtwork", on);
    save();
}

Sharing Settings::sharing(const QString &appId) const
{
    const QVariant share = m_store.value(appKey(appId) + "/share");
    if (share.isValid()) return share.toBool() ? Sharing::Share : Sharing::Ignore;
    return isKnownMusicApp(appId) ? Sharing::Share : Sharing::Unknown;
}

void Settings::setSharing(const QString &appId, const QString &name, bool share)
{
    const QString key = appKey(appId);
    m_store.setValue(key + "/id", appId);
    m_store.setValue(key + "/name", name.isEmpty() ? appId : name);
    m_store.setValue(key + "/share", share);
    save();
}

void Settings::rememberApp(const QString &appId, const QString &name)
{
    if (!m_store.contains(appKey(appId) + "/id")) setSharing(appId, name, true);
}

QList<Settings::App> Settings::apps() const
{
    QList<App> apps;
    for (const QString &key : m_store.allKeys()) {
        if (!key.startsWith("apps/") || !key.endsWith("/id")) continue;
        const QString base = key.chopped(3);
        apps.append({m_store.value(key).toString(), m_store.value(base + "/name").toString(),
                     m_store.value(base + "/share").toBool()});
    }
    std::sort(apps.begin(), apps.end(), [](const App &a, const App &b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    return apps;
}

QUrl Settings::parseServer(const QString &text, QString *error)
{
    const auto fail = [&](const char *reason) {
        if (error) *error = QString::fromLatin1(reason);
        return QUrl();
    };
    QString address = text.trimmed();
    if (address.isEmpty()) return fail("Enter your server URL.");
    if (!address.contains("://")) address.prepend("https://");
    QUrl url(address, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty()) return fail("That is not a valid URL.");
    const bool local = url.host() == "localhost" || QHostAddress(url.host()).isLoopback();
    // Plain HTTP would send the device token readable by anyone on the way.
    if (url.scheme() != "https" && !(url.scheme() == "http" && local))
        return fail("The server URL must start with https://.");
    QUrl clean;
    clean.setScheme(url.scheme());
    clean.setHost(url.host());
    clean.setPort(url.port());
    return clean;
}
