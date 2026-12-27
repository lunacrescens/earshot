#include "artwork.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QPainter>
#include <QPointer>
#include <QRegularExpression>
#include <QUrlQuery>

namespace {
constexpr int Side = 300;
constexpr qint64 LargestImage = 10 * 1024 * 1024;

QByteArray decodeDataUrl(const QString &url)
{
    const auto comma = url.indexOf(',');
    if (comma < 0) return {};
    const QByteArray data = url.mid(comma + 1).toUtf8();
    return url.left(comma).endsWith(";base64", Qt::CaseInsensitive)
        ? QByteArray::fromBase64(QByteArray::fromPercentEncoding(data))
        : QByteArray::fromPercentEncoding(data);
}

/// Letters and digits only, without "(feat. …)" and similar additions.
QString simplify(const QString &text)
{
    static const QRegularExpression extra("[(\\[].*?[)\\]]|\\s-\\s.*$");
    static const QRegularExpression other("[^\\p{L}\\p{N}]+");
    QString simple = text.toLower().remove(extra).remove(other);
    return simple.isEmpty() ? text.toLower().trimmed() : simple;
}
}

ArtworkFinder::ArtworkFinder(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), m_network(network)
{
    QImageReader::setAllocationLimit(128);
}

QByteArray ArtworkFinder::toJpeg(const QByteArray &bytes)
{
    if (bytes.isEmpty() || bytes.size() > LargestImage) return {};
    const QImage image = QImage::fromData(bytes);
    if (image.isNull()) return {};
    const QImage scaled =
        image.scaled(Side, Side, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    QImage square(Side, Side, QImage::Format_RGB32);
    square.fill(Qt::black);
    QPainter(&square).drawImage((Side - scaled.width()) / 2, (Side - scaled.height()) / 2, scaled);

    QByteArray jpeg;
    QBuffer buffer(&jpeg);
    buffer.open(QIODevice::WriteOnly);
    return square.save(&buffer, "JPEG", 85) ? jpeg : QByteArray();
}

Artwork ArtworkFinder::fromBytes(const QByteArray &bytes)
{
    Artwork artwork;
    artwork.jpeg = toJpeg(bytes);
    if (!artwork.jpeg.isEmpty())
        artwork.hash = QCryptographicHash::hash(artwork.jpeg, QCryptographicHash::Sha256).toHex();
    return artwork;
}

void ArtworkFinder::find(const Media &media, bool lookUp, Done done)
{
    if (!media.artwork.isEmpty()) {
        if (const Artwork art = fromBytes(media.artwork); !art.jpeg.isEmpty()) return done(art);
    }

    const auto orSearch = [this, media, lookUp, done](const QByteArray &bytes) {
        const Artwork art = fromBytes(bytes);
        if (!art.jpeg.isEmpty() || !lookUp) return done(art);
        search(media, done);
    };
    const QUrl url(media.artUrl);
    if (media.artUrl.startsWith("data:", Qt::CaseInsensitive)) {
        orSearch(decodeDataUrl(media.artUrl));
    } else if (url.isLocalFile()) {
        QFile file(url.toLocalFile());
        const bool ok = file.size() <= LargestImage && file.open(QIODevice::ReadOnly);
        orSearch(ok ? file.readAll() : QByteArray());
    } else if (url.scheme() == "https") {
        download(url, orSearch);
    } else {
        orSearch({});
    }
}

void ArtworkFinder::download(const QUrl &url, std::function<void(const QByteArray &)> done)
{
    QNetworkRequest request(url);
    request.setTransferTimeout(15'000);
    QNetworkReply *reply = m_network->get(request);
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64) {
        if (received > LargestImage) reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [reply, done] {
        reply->deleteLater();
        done(reply->error() == QNetworkReply::NoError ? reply->readAll() : QByteArray());
    });
}

void ArtworkFinder::search(const Media &media, Done done)
{
    // Without an artist a match would be a guess.
    if (media.artist.isEmpty()) return done({});
    const QString key = media.artist + '\n' + media.title;
    if (const Artwork *known = m_found.object(key)) return done(*known);

    QUrlQuery query;
    query.addQueryItem("term", QString::fromLatin1(QUrl::toPercentEncoding(media.artist + ' ' + media.title)));
    query.addQueryItem("media", "music");
    query.addQueryItem("entity", "song");
    query.addQueryItem("limit", "10");
    QUrl url("https://itunes.apple.com/search");
    url.setQuery(query);

    QNetworkRequest request(url);
    request.setTransferTimeout(15'000);
    QNetworkReply *reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, media, key, done] {
        reply->deleteLater();
        // Do not remember failures of the network, only the lack of a match.
        if (reply->error() != QNetworkReply::NoError) return done({});
        const auto [image, page] = parseSearch(reply->readAll(), media);
        if (image.isEmpty()) {
            m_found.insert(key, new Artwork);
            return done({});
        }
        download(image, [this, key, page, done](const QByteArray &bytes) {
            Artwork art = fromBytes(bytes);
            art.songUrl = page;
            if (!art.jpeg.isEmpty()) m_found.insert(key, new Artwork(art));
            done(art);
        });
    });
}

std::pair<QUrl, QString> ArtworkFinder::parseSearch(const QByteArray &json, const Media &media)
{
    const QString title = simplify(media.title);
    const QString artist = simplify(media.artist);
    const QJsonArray results = QJsonDocument::fromJson(json).object().value("results").toArray();
    QJsonObject best;
    for (const QJsonValue &value : results) {
        const QJsonObject song = value.toObject();
        const QString foundArtist = simplify(song.value("artistName").toString());
        if (simplify(song.value("trackName").toString()) != title || foundArtist.isEmpty()) continue;
        if (!foundArtist.contains(artist) && !artist.contains(foundArtist)) continue;
        if (best.isEmpty()) best = song;
        // The same song is often on several albums, so prefer the right one.
        if (!media.album.isEmpty()
            && simplify(song.value("collectionName").toString()) == simplify(media.album)) {
            best = song;
            break;
        }
    }
    QString image = best.value("artworkUrl100").toString();
    image.replace("100x100", "300x300");
    const QUrl url(image);
    if (url.scheme() != "https") return {};
    return {url, best.value("trackViewUrl").toString()};
}
