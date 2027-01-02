#pragma once
#include "backend.h"
#include "autostart.h"
#include "theme.h"
#include <QtCore>
#include <QFontDatabase>
class Prefs : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList fonts READ fonts CONSTANT)
    Q_PROPERTY(bool canFollow READ canFollow CONSTANT)
    Q_PROPERTY(bool omarchy MEMBER omarchy CONSTANT)
    Q_PROPERTY(QString command READ command CONSTANT)
    Q_PROPERTY(bool autostart READ autostart NOTIFY updated)
    Q_PROPERTY(QStringList occupied READ occupied NOTIFY occupiedChanged)
    Q_PROPERTY(QVariantMap values READ values NOTIFY updated)
public:
    static QStringList availableFonts()
    {
        // Built in, so that it is there on every system.
        static const int pixel = QFontDatabase::addApplicationFont(":/MinecraftHUM.ttf");
        const auto minecraft = QFontDatabase::applicationFontFamilies(pixel).value(0);
        auto all = QFontDatabase::families(QFontDatabase::Latin);
        all.removeAll(minecraft);
        QStringList result;
        for (auto family : {"JetBrains Mono", "JetBrainsMono Nerd Font", "Noto Sans", "Inter", "Segoe UI", "DejaVu Sans"})
            if (all.removeAll(family)) result << family;
        // Never first: the first one is the default.
        if (result.isEmpty()) result << (all.isEmpty() ? QString("Sans Serif") : all.takeFirst());
        if (!minecraft.isEmpty()) result << minecraft;
        result.append(all);
        return result;
    }
    QStringList fonts() const {
        auto list = installed;
        const auto chosen = cfg.value("fontFamily").toString();
        if (!list.contains(chosen)) list.prepend(chosen);
        return list;
    }
#ifdef Q_OS_WIN
    static constexpr auto expandDefault = "CTRL+ALT+M", toggleDefault = "SHIFT+CTRL+ALT+M";
    bool canFollow() const { return true; }
    bool omarchy = false;
#else
    static constexpr auto expandDefault = "SUPER+SHIFT+M", toggleDefault = "SUPER+SHIFT+CTRL+M";
    // Focus events come from Hyprland; other desktops have no common protocol.
    bool hyprland = !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE");
    bool canFollow() const { return hyprland; }
    bool omarchy = Theme::omarchy();
#endif
    // What to put in a desktop's own shortcut settings; those rarely search ~/.local/bin.
    QString command() const
    {
        const auto link = QDir::homePath() + "/.local/bin/hum";
        return QFileInfo::exists(link) ? link : QCoreApplication::applicationFilePath();
    }
    const QStringList installed = availableFonts();
    Backend& b;
    QString path;
    Autostart login;
    bool autostart() const { return login.enabled(); }
    QFileSystemWatcher watch;
    const QVariantMap defaults { { "style", "rounded" }, { "palette", "cover" }, { "bg", "#191622" },
        { "fg", "#ffffff" }, { "accent", "#a78bfa" }, { "radius", 22 }, { "opacity", 80 }, { "sensitivity", 175 },
        { "pulseBands", 3 }, { "pulseSensitivity", 150 }, { "pulsePeak", false },
        { "autoHide", true }, { "idleMinutes", 5 }, { "scale", 100 },
        { "lyrics", false }, { "fontFamily", installed.first() },
        { "expandKey", expandDefault }, { "toggleKey", toggleDefault },
        { "motion", true }, { "hover", true }, { "https", true }, { "glow", true },
        { "glowStyle", "soft" }, { "glowStrength", 100 }, { "glowSize", 14 }, { "glowReact", 100 },
        { "sparks", false }, { "dust", false }, { "ripple", false }, { "particleAmount", 100 },
        { "follow", false }, { "language", "auto" }, { "updates", true } };
    QVariantMap cfg = defaults;
    QVariantMap values() const { return cfg; }
    Prefs(Backend& owner, QString file, QString loginFile = {})
        : b(owner)
        , path(file)
        , login(loginFile)
    {
        auto dir = QFileInfo(path).absolutePath();
        QDir().mkpath(dir);
        watch.addPath(dir);
        connect(&watch, &QFileSystemWatcher::directoryChanged, this, &Prefs::load);
        connect(&watch, &QFileSystemWatcher::fileChanged, this, &Prefs::load);
        // An unreadable existing file may contain an explicit opt-out.
        auto fallback = defaults;
        fallback["https"] = false;
        apply(fallback);
        if (QFile::exists(path))
            load();
        else if (!save(defaults))
            b.put("configError", true);
    }
    Q_INVOKABLE QString chord(QString input) const
    {
        auto parts = input.toUpper().split('+');
        if (parts.size() < 2 || parts.size() > 5)
            return {};
        auto key = parts.takeLast().trimmed();
        static const QRegularExpression allowed("^([A-Z0-9]|F([1-9]|1[0-9]|2[0-4]))$");
        if (!allowed.match(key).hasMatch())
            return {};
        for (auto &part : parts) {
            part = part.trimmed();
            if (part == "CONTROL") part = "CTRL";
            if (part == "WIN") part = "SUPER";
        }
        QStringList result;
        for (auto mod : {"SUPER", "SHIFT", "CTRL", "ALT"})
            if (parts.removeOne(mod)) result << mod;
        if (!parts.isEmpty() || result == QStringList{"SHIFT"})
            return {};
        return (result << key).join('+');
    }
    QStringList taken;
    QStringList occupied() const { return taken; }
    void setOccupied(const QStringList &combos)
    {
        taken = combos;
        emit occupiedChanged();
    }
    void readBindings(const QJsonArray &bindings)
    {
        taken.clear();
        for (const auto &item : bindings) {
            auto bind = item.toObject();
            auto name = bind["description"].toString();
            if (name.startsWith("HUM:", Qt::CaseInsensitive) || !bind["submap"].toString().isEmpty()) continue;
            const int mask = bind["modmask"].toInt();
            if (mask & ~(64 | 1 | 4 | 8)) continue;
            QStringList parts;
            if (mask & 64) parts << "SUPER";
            if (mask & 1) parts << "SHIFT";
            if (mask & 4) parts << "CTRL";
            if (mask & 8) parts << "ALT";
            auto combo = chord((parts << bind["key"].toString()).join('+'));
            if (combo.isEmpty() || (combo == defaults["expandKey"] && name == "OmaSpotify")) continue;
            taken << combo;
        }
        emit occupiedChanged();
    }
    bool valid(const QVariantMap& c) const
    {
        if (c.keys() != defaults.keys())
            return false;
        auto expand = c["expandKey"].toString(), toggle = c["toggleKey"].toString();
        if (expand.isEmpty() || toggle.isEmpty() || expand == toggle || chord(expand) != expand || chord(toggle) != toggle)
            return false;
        if (!QStringList { "sharp", "modern", "rounded", "glass", "capsule", "halo", "duo", "custom" }.contains(c["style"].toString()) || !QStringList { "cover", "omarchy", "dusk", "lagoon", "peach", "matcha", "paper", "mono", "manual" }.contains(c["palette"].toString()))
            return false;
        for (auto k : { "bg", "fg", "accent" })
            if (!QRegularExpression("^#[0-9a-fA-F]{6}\\z").match(c[k].toString()).hasMatch())
                return false;
        for (auto k : { "motion", "hover", "https", "glow", "autoHide", "lyrics",
                       "sparks", "dust", "ripple", "follow", "updates", "pulsePeak" })
            if (c[k].typeId() != QMetaType::Bool)
                return false;
        const int minutes = QJsonValue::fromVariant(c["idleMinutes"]).toInt();
        const int scale = QJsonValue::fromVariant(c["scale"]).toInt();
        const auto face = c["fontFamily"].toString();
        if (minutes < 1 || minutes > 60 || scale < 75 || scale > 160
            || c["fontFamily"].typeId() != QMetaType::QString || face.trimmed().isEmpty()
            || face.size() > 160 || face.contains(QRegularExpression("[\\x00-\\x1f]"))) return false;
        if (!QStringList { "soft", "neon", "rainbow", "breathe" }.contains(c["glowStyle"].toString())
            || !QStringList { "auto", "en", "pl", "da" }.contains(c["language"].toString()))
            return false;
        struct Range { const char *key; int low, high; };
        for (auto r : { Range { "glowStrength", 25, 300 }, Range { "glowSize", 4, 32 },
                        Range { "glowReact", 0, 200 }, Range { "particleAmount", 25, 200 } }) {
            const auto v = QJsonValue::fromVariant(c[r.key]);
            if (!v.isDouble() || v.toDouble() != v.toInt() || v.toInt() < r.low || v.toInt() > r.high)
                return false;
        }
        const int bands = QJsonValue::fromVariant(c["pulseBands"]).toInt(-1);
        if (bands < 0 || bands > 4095)
            return false;
        for (auto k : {"sensitivity", "pulseSensitivity"}) {
            const int sensitivity = QJsonValue::fromVariant(c[k]).toInt(-1);
            if (sensitivity < 50 || sensitivity > 300)
                return false;
        }
        for (auto k : { "radius", "opacity" }) {
            auto v = QJsonValue::fromVariant(c[k]);
            if (!v.isDouble() || v.toDouble() != v.toInt() || v.toInt() < (QString(k) == "radius" ? 0 : 70) || v.toInt() > (QString(k) == "radius" ? 32 : 100))
                return false;
        }
        return true;
    }
    void apply(QVariantMap next)
    {
        if (!watch.files().contains(path) && QFile::exists(path))
            watch.addPath(path);
        if (!valid(next)) {
            b.put("configError", true);
            return;
        }
        bool reset = next["hover"] != cfg["hover"] || b.data["cfg"].toMap().isEmpty();
        cfg = next;
        b.put("cfg", cfg);
        b.put("configError", false);
        if (reset) {
            b.put("hover", !b.data.value("safe").toBool() && cfg["hover"].toBool());
            b.command("leave");
        }
        emit updated();
    }
    void load()
    {
        QFile f(path);
        if (!QFileInfo(path).isFile() || !f.open(QIODevice::ReadOnly) || f.size() > 16384) {
            b.put("configError", true);
            return;
        }
        auto data = QJsonDocument::fromJson(f.readAll()).object().toVariantMap();
        for (auto key : {"sensitivity", "expandKey", "toggleKey", "pulseBands", "pulseSensitivity", "pulsePeak",
                         "autoHide", "idleMinutes", "fontFamily", "scale", "lyrics",
                         "glowStyle", "glowStrength", "glowSize", "glowReact", "sparks", "dust", "ripple",
                         "particleAmount", "follow", "language", "updates"})
            if (!data.contains(key)) data.insert(key, defaults.value(key));
#ifndef Q_OS_WIN // There the same value stands for the Windows colors.
        if (!omarchy && data["palette"] == "omarchy")
            data["palette"] = defaults["palette"];
#endif
        apply(data);
    }
    bool save(QVariantMap c) { return saveSettings(c, autostart()); }
    Q_INVOKABLE bool saveSettings(QVariantMap c, bool launchAtLogin)
    {
        if (!valid(c) || QFileInfo(path).isSymLink())
            return false;
        bool changed = c["expandKey"] != cfg["expandKey"] || c["toggleKey"] != cfg["toggleKey"];
        if (changed && (taken.contains(c["expandKey"].toString()) || taken.contains(c["toggleKey"].toString())))
            return false;
        QSaveFile f(path);
        f.setDirectWriteFallback(false);
        auto bytes = QJsonDocument::fromVariant(c).toJson();
        if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size())
            return false;
        const bool previous = autostart();
        if (previous != launchAtLogin && !login.setEnabled(launchAtLogin))
            return false;
        if (!f.commit()) {
            if (previous != launchAtLogin) login.setEnabled(previous);
            return false;
        }
        apply(c);
        if (changed) emit shortcutsSaved();
        return true;
    }
signals:
    void updated();
    void occupiedChanged();
    void shortcutsSaved();
};
