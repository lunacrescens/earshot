#pragma once

#include <QByteArray>
#include <QString>
#include <optional>

/// What one player is doing right now, as reported by the operating system.
struct Media {
    QString session;  ///< Tells apart several players, or windows of one player.
    QString appId;    ///< Bundle ID, AppUserModelID or MPRIS name.
    QString appName;  ///< For people to read.
    QString title;
    QString artist;
    QString album;
    QString url;      ///< The song's public page, if the player gives one.
    qint64 durationMs = 0;               ///< 0 when unknown.
    std::optional<qint64> positionMs;    ///< Position now, if the player gives one.
    bool playing = false;
    bool isAd = false;
    QByteArray artwork;                  ///< Encoded image bytes.
    QString artUrl;                      ///< Used when `artwork` is empty.

    bool sameSong(const Media &other) const
    {
        return title == other.title && artist == other.artist;
    }
};

/// What the server should be told.
struct Report {
    bool playing = false;
    QString playId;
    bool counted = false;
    qint64 positionMs = 0;
    qint64 at = 0;  ///< When this was true, so a delayed report can be corrected.
    Media media;
};
