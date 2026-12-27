#include "apps.h"

#include <QRegularExpression>
#include <QSet>

bool isKnownMusicApp(const QString &appId)
{
    // Whole IDs whose parts are too generic to match alone.
    static const QSet<QString> ids{
        "com.apple.music", "com.amazon.music", "amazon music.exe", "com.roon.roon",
        "org.gnome.music", "com.github.th-ch.youtube-music", "youtube-music",
        "earshot.simulator",
    };
    // Distinctive names, matched against the parts of an ID. This covers
    // "com.spotify.client", "Spotify.exe" and
    // "SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify" with one entry.
    static const QSet<QString> names{
        "spotify", "spotifyd", "ncspot", "psst", "itunes", "applemusic", "applemusicwin",
        "tidal", "deezer", "qobuz", "amazonmusic", "plexamp", "cider", "feishin", "supersonic",
        "foobar2000", "musicbee", "aimp", "winamp", "vox", "swinsian", "doppler",
        "strawberry", "clementine", "rhythmbox", "lollypop", "elisa", "amberol", "audacious",
        "deadbeef", "cantata", "quodlibet", "gmusicbrowser", "sayonara", "tauon", "tauonmb",
        "mpd", "mpdris2", "cmus", "moc", "g4music", "gapless", "nuclear", "harmonoid", "shortwave",
    };
    static const QRegularExpression separators("[^a-z0-9]+");

    const QString id = appId.toLower();
    if (ids.contains(id)) return true;
    const QStringList parts = id.split(separators, Qt::SkipEmptyParts);
    return std::any_of(parts.begin(), parts.end(),
                       [](const QString &part) { return names.contains(part); });
}

Media fixUp(Media media)
{
    media.title = media.title.simplified();
    media.artist = media.artist.simplified();
    media.album = media.album.simplified();
    const QString id = media.appId.toLower();

    // Apple Music for Windows reports "Artist — Album" as the artist.
    if (id.contains("applemusicwin")) {
        const QString dash = QStringLiteral(" \u2014 ");
        const QString suffix = dash + media.album;
        if (!media.album.isEmpty() && media.artist.endsWith(suffix)) {
            media.artist.chop(suffix.size());
        } else if (const auto at = media.artist.indexOf(dash); at > 0) {
            if (media.album.isEmpty()) media.album = media.artist.mid(at + dash.size());
            media.artist.truncate(at);
        }
    }

    const QString title = media.title.toLower();
    const bool nameless = media.artist.isEmpty() && media.album.isEmpty();
    if (title == "advertisement" || (id.contains("spotify") && nameless)) media.isAd = true;
    return media;
}
