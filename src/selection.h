#pragma once

#include <QVariantMap>
#include <cmath>

#ifndef Q_OS_WIN
#include <QDBusArgument>
#include <QDBusObjectPath>
#endif


inline bool lyricsVisible(const QVariantMap &state)
{
    const auto enabled = state.value("cfg").toMap().value("lyrics");
    const auto mode = state.value("mode");
    return enabled.typeId() == QMetaType::Bool && enabled.toBool()
        && (mode == "compact" || mode == "hover" || mode == "pinned")
        && !state.value("media").toMap().value("stopped").toBool();
}

inline QVariantList trackKey(const QVariantMap &media)
{
    return { media.value("id"), media.value("track"), media.value("title"),
        media.value("artist"), media.value("album"), media.value("length") };
}

// KDE Connect exposes a phone's player here, with a delay and without local sound.
inline bool onPhone(const QString &id)
{
    return id.startsWith("org.mpris.MediaPlayer2.kdeconnect.");
}

// Between songs Spotify's DJ talks, as a track by "DJ X" called "Up next" in the
// language of the app. Elsewhere, as in a browser, the title has to fit as well.
inline bool djTalks(const QString &player, const QString &title, const QString &artist)
{
    return artist.trimmed().compare("DJ X", Qt::CaseInsensitive) == 0
        && (player.contains("spotify", Qt::CaseInsensitive)
            || QStringList {"up next", QStringLiteral("następnie")}.contains(title.trimmed().toLower()));
}

inline QVariantMap choose(const QMap<QString, QVariantMap> &players, const QString &current)
{
    QString id;
    int best = -1;
    for (auto i = players.cbegin(); i != players.cend(); ++i) {
        const auto status = i.value().value("PlaybackStatus").toString();
        // A phone mirrored by KDE Connect has no local sound, so it only leads
        // when nothing on this computer is in the same state.
        const bool local = !onPhone(i.key());
        const int score = (status == "Playing" ? 8 : status == "Paused" ? 4 : 0) + 2 * local + (i.key() == current);
        if (score > best) {
            best = score;
            id = i.key();
        }
    }
    if (id.isEmpty())
        return {};
    const auto p = players.value(id);
    const bool playing = p.value("PlaybackStatus") == "Playing";
    const bool control = p.value("CanControl").toBool();
    const auto raw = p.value("Metadata");
    auto meta = raw.toMap();
#ifndef Q_OS_WIN
    if (raw.metaType() == QMetaType::fromType<QDBusArgument>()) {
        const auto argument = raw.value<QDBusArgument>();
        if (argument.currentSignature() == "a{sv}")
            meta = qdbus_cast<QVariantMap>(argument);
    }
#endif
    auto desktop = p.value("DesktopEntry").toString();
    if (desktop.isEmpty())
        desktop = id.section('.', 3, 3);
    const auto track = meta.value("mpris:trackid");
#ifndef Q_OS_WIN
    const auto trackId = track.canConvert<QDBusObjectPath>() ? track.value<QDBusObjectPath>().path() : track.toString();
#else
    const auto trackId = track.toString();
#endif
    const qint64 length = qMax<qint64>(0, meta.value("mpris:length").toLongLong());
    const auto rawVolume = p.value("Volume");
    const double volume = rawVolume.typeId() == QMetaType::Double ? rawVolume.toDouble() : -1.0;
    const auto title = meta.value("xesam:title").toString(), artist = meta.value("xesam:artist").toStringList().join(", ");
    return { { "id", id }, { "playing", playing }, { "desktop", desktop },
        { "stopped", p.value("PlaybackStatus") == "Stopped" },
        { "length", length }, { "canSeek", length > 0 && control && p.value("CanSeek").toBool() },
        { "title", title },
        { "speech", djTalks(id + ' ' + desktop, title, artist) },
        { "album", meta.value("xesam:album").toString() },
        { "artist", artist },
        { "track", trackId },
        { "url", meta.value("mpris:artUrl").toString() },
        { "play", control && p.value(playing ? "CanPause" : "CanPlay").toBool() },
        { "next", control && p.value("CanGoNext").toBool() },
        { "prev", control && p.value("CanGoPrevious").toBool() },
        { "volume", control && std::isfinite(volume) && volume >= 0 ? volume : -1.0 } };
}
