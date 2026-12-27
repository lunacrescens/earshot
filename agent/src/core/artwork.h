#pragma once

#include "media.h"

#include <QCache>
#include <QNetworkAccessManager>
#include <QObject>
#include <functional>

struct Artwork {
    QByteArray jpeg;   ///< 300×300, or empty if there is none.
    QByteArray hash;   ///< SHA-256 of `jpeg`, in hex.
    QString songUrl;   ///< Found while looking the song up, if at all.
};

/// Finds a cover: from the player if possible, otherwise from iTunes Search.
class ArtworkFinder : public QObject {
    Q_OBJECT
public:
    using Done = std::function<void(const Artwork &)>;

    explicit ArtworkFinder(QNetworkAccessManager *network, QObject *parent = nullptr);

    /// `done` may be called before this returns.
    void find(const Media &media, bool lookUp, Done done);

    /// Crops to a square and scales. Empty if `bytes` is not a readable image.
    static QByteArray toJpeg(const QByteArray &bytes);
    static Artwork fromBytes(const QByteArray &bytes);
    /// Picks the matching song from an iTunes Search response.
    static std::pair<QUrl, QString> parseSearch(const QByteArray &json, const Media &media);

private:
    void download(const QUrl &url, std::function<void(const QByteArray &)> done);
    void search(const Media &media, Done done);

    QNetworkAccessManager *m_network;
    QCache<QString, Artwork> m_found{50};
};
