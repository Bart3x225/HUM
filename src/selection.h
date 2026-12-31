#pragma once

#include <QDBusArgument>
#include <QDBusObjectPath>
#include <QVariantMap>
#include <cmath>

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

inline QVariantMap choose(const QMap<QString, QVariantMap> &players, const QString &current)
{
    QString id;
    int best = -1;
    for (auto i = players.cbegin(); i != players.cend(); ++i) {
        const auto status = i.value().value("PlaybackStatus").toString();
        const int score = (status == "Playing" ? 4 : status == "Paused" ? 2 : 0) + (i.key() == current);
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
    if (raw.metaType() == QMetaType::fromType<QDBusArgument>()) {
        const auto argument = raw.value<QDBusArgument>();
        if (argument.currentSignature() == "a{sv}")
            meta = qdbus_cast<QVariantMap>(argument);
    }
    auto desktop = p.value("DesktopEntry").toString();
    if (desktop.isEmpty())
        desktop = id.section('.', 3, 3);
    const auto track = meta.value("mpris:trackid");
    const qint64 length = qMax<qint64>(0, meta.value("mpris:length").toLongLong());
    const auto rawVolume = p.value("Volume");
    const double volume = rawVolume.typeId() == QMetaType::Double ? rawVolume.toDouble() : -1.0;
    return { { "id", id }, { "playing", playing }, { "desktop", desktop },
        { "stopped", p.value("PlaybackStatus") == "Stopped" },
        { "length", length }, { "canSeek", length > 0 && control && p.value("CanSeek").toBool() },
        { "title", meta.value("xesam:title").toString() },
        { "album", meta.value("xesam:album").toString() },
        { "artist", meta.value("xesam:artist").toStringList().join(", ") },
        { "track", track.canConvert<QDBusObjectPath>() ? track.value<QDBusObjectPath>().path() : track.toString() },
        { "url", meta.value("mpris:artUrl").toString() },
        { "play", control && p.value(playing ? "CanPause" : "CanPlay").toBool() },
        { "next", control && p.value("CanGoNext").toBool() },
        { "prev", control && p.value("CanGoPrevious").toBool() },
        { "volume", control && std::isfinite(volume) && volume >= 0 ? volume : -1.0 } };
}
