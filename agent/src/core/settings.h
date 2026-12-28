#pragma once

#include <QList>
#include <QSettings>
#include <QString>
#include <QUrl>

enum class Sharing { Unknown, Share, Ignore };

/// Stored in one INI file, readable only by its owner because it holds the
/// device token.
class Settings {
public:
    /// An empty path means the usual place for this operating system.
    explicit Settings(const QString &path = {});

    struct App {
        QString id;
        QString name;
        bool share;
    };

    QString server() const;
    QString token() const;
    void setConnection(const QString &server, const QString &token);
    bool isConfigured() const { return !server().isEmpty() && !token().isEmpty(); }

    /// The HTML that puts the box on a website.
    QString embedCode() const;

    bool sharingPaused() const;
    void setSharingPaused(bool paused);
    bool lookUpArtwork() const;
    void setLookUpArtwork(bool on);

    Sharing sharing(const QString &appId) const;
    void setSharing(const QString &appId, const QString &name, bool share);
    /// Lists an app that is shared by default, keeping any choice made before.
    void rememberApp(const QString &appId, const QString &name);
    /// Every app seen so far.
    QList<App> apps() const;

    QString path() const { return m_store.fileName(); }

    /// Accepts what people type, such as "earshot.me.workers.dev/". Returns an
    /// invalid URL and explains why if the address cannot be used safely.
    static QUrl parseServer(const QString &text, QString *error = nullptr);

private:
    void save();
    QSettings m_store;
};
