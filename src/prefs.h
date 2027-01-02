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
    Q_PROPERTY(int hidden READ hidden CONSTANT)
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
    static constexpr auto expandDefault = "CTRL+ALT+M", toggleDefault = "SHIFT+CTRL+ALT+M", likeDefault = "CTRL+ALT+L";
    bool canFollow() const { return true; }
    bool omarchy = false;
#else
    static constexpr auto expandDefault = "SUPER+SHIFT+M", toggleDefault = "SUPER+SHIFT+CTRL+M", likeDefault = "SUPER+SHIFT+L";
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
        { "expandKey", expandDefault }, { "toggleKey", toggleDefault }, { "likeKey", likeDefault },
        { "motion", true }, { "hover", true }, { "https", true }, { "glow", true },
        { "glowStyle", "soft" }, { "glowStrength", 100 }, { "glowSize", 14 }, { "glowReact", 100 },
        { "sparks", false }, { "dust", false }, { "ripple", false }, { "particleAmount", 100 },
        { "follow", false }, { "language", "auto" }, { "updates", true }, { "stream", false }, { "gameSafe", true }, { "surprises", true }, { "looks", QVariantMap { } } };
    QVariantMap cfg = defaults;
    QVariantMap values() const { return cfg; }
    // Styles that appear in the settings only after their song has played once. They are
    // kept beside the settings, so they survive an update or a new installation.
    static QStringList secrets() { return { "soul", "soul-blue", "fire", "terminal", "terminal-blue", "blocks" }; }
    int hidden() const { return int(secrets().size()); }
    QStringList known;
    QString knownFile() const { return QFileInfo(path).absolutePath() + "/unlocked.json"; }
    Q_INVOKABLE QStringList found() const { return unlocked(); }
    QStringList unlocked() const
    {
        auto list = known;
        const auto style = cfg.value("style").toString();
        if (secrets().contains(style) && !list.contains(style))
            list << style; // In use already.
        return list;
    }
    void readUnlocked()
    {
        QFile f(knownFile());
        if (!f.open(QIODevice::ReadOnly) || f.size() > 4096)
            return;
        auto list = known;
        for (const auto value : QJsonDocument::fromJson(f.readAll()).array())
            if (const auto name = value.toString(); secrets().contains(name) && !list.contains(name))
                list << name;
        if (list == known)
            return;
        known = list;
        emit unlockedChanged();
    }
    void discover(const QString &style)
    {
        readUnlocked();
        if (!secrets().contains(style) || known.contains(style))
            return;
        known << style;
        QSaveFile f(knownFile());
        if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(QJsonArray::fromStringList(known)).toJson()) < 0 || !f.commit())
            qWarning("HUM: could not save the unlocked style");
        emit unlockedChanged();
        // The card has just asked for this while updating itself, so let it finish.
        QTimer::singleShot(0, this, [this] { b.put("notice", "unlocked"); });
        QTimer::singleShot(4500, this, [this] {
            if (b.data.value("notice") == "unlocked")
                b.put("notice", QString());
        });
    }
    Prefs(Backend& owner, QString file, QString loginFile = {})
        : b(owner)
        , path(file)
        , login(loginFile)
    {
        auto dir = QFileInfo(path).absolutePath();
        QDir().mkpath(dir);
        watch.addPath(dir);
        connect(&watch, &QFileSystemWatcher::directoryChanged, this, &Prefs::load);
        connect(&watch, &QFileSystemWatcher::directoryChanged, this, &Prefs::readUnlocked);
        connect(&b, &Backend::discovered, this, &Prefs::discover);
        readUnlocked();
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
    // What the user changed in the looks of songs: {"fire": {"accent": "#33ff66"}}.
    static bool validLooks(const QVariant &value)
    {
        if (value.typeId() != QMetaType::QVariantMap)
            return false;
        static const QRegularExpression color("^#[0-9a-fA-F]{6}\\z");
        const auto looks = value.toMap();
        for (auto look = looks.cbegin(); look != looks.cend(); ++look) {
            if (!secrets().contains(look.key()) || look->typeId() != QMetaType::QVariantMap)
                return false;
            const auto own = look->toMap();
            for (auto i = own.cbegin(); i != own.cend(); ++i) {
                const auto &key = i.key();
                const auto number = QJsonValue::fromVariant(*i);
                auto within = [&](int low, int high) {
                    return number.isDouble() && number.toDouble() == number.toInt() && number.toInt() >= low && number.toInt() <= high;
                };
                const bool fine = QStringList { "base", "ink", "accent" }.contains(key) ? color.match(i->toString()).hasMatch()
                    : QStringList { "cover", "font", "effect", "typed" }.contains(key) ? i->typeId() == QMetaType::Bool
                    : key == "curve" ? within(0, 32) : key == "opacity" ? within(70, 100) : key == "kick" && within(0, 300);
                if (!fine)
                    return false;
            }
        }
        return true;
    }
    bool valid(const QVariantMap& c) const
    {
        if (c.keys() != defaults.keys() || !validLooks(c["looks"]))
            return false;
        auto expand = c["expandKey"].toString(), toggle = c["toggleKey"].toString();
        if (expand.isEmpty() || toggle.isEmpty() || expand == toggle || chord(expand) != expand || chord(toggle) != toggle)
            return false;
        // This one may be empty, which turns it off.
        const auto like = c["likeKey"].toString();
        if (!like.isEmpty() && (chord(like) != like || like == expand || like == toggle))
            return false;
        if ((!QStringList { "sharp", "modern", "rounded", "glass", "capsule", "halo", "duo", "custom" }.contains(c["style"].toString()) && !secrets().contains(c["style"].toString())) || !QStringList { "cover", "omarchy", "dusk", "lagoon", "peach", "matcha", "paper", "mono", "manual" }.contains(c["palette"].toString()))
            return false;
        for (auto k : { "bg", "fg", "accent" })
            if (!QRegularExpression("^#[0-9a-fA-F]{6}\\z").match(c[k].toString()).hasMatch())
                return false;
        for (auto k : { "motion", "hover", "https", "glow", "autoHide", "lyrics",
                       "sparks", "dust", "ripple", "follow", "updates", "pulsePeak", "stream", "gameSafe", "surprises" })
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
    // A look as a short code to send to a friend. Nothing else of the settings goes in.
    static constexpr auto themeMark = "HUM1-";
    static QStringList lookKeys()
    {
        return { "style", "palette", "bg", "fg", "accent", "radius", "opacity", "fontFamily", "glow", "glowStyle", "glowStrength",
                 "glowSize", "glowReact", "sparks", "dust", "ripple", "particleAmount" };
    }
    Q_INVOKABLE QString shareLook(const QVariantMap &c) const
    {
        QJsonObject look;
        for (const auto &key : lookKeys())
            if (key == "fontFamily" || c[key] != defaults[key]) // The default font differs between computers.
                look[key] = QJsonValue::fromVariant(c[key]);
        // A style from a song takes along what was changed in it.
        if (const auto own = c["looks"].toMap().value(c["style"].toString()).toMap(); !own.isEmpty())
            look["own"] = QJsonObject::fromVariantMap(own);
        return themeMark + QString::fromLatin1(QJsonDocument(look).toJson(QJsonDocument::Compact)
            .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    }
    // The settings with that look, or nothing when the code is damaged.
    Q_INVOKABLE QVariantMap readLook(const QString &text, QVariantMap c) const
    {
        const auto code = text.simplified().remove(' ');
        if (!code.startsWith(themeMark) || code.size() > 2000)
            return {};
        const auto raw = QByteArray::fromBase64Encoding(code.mid(int(qstrlen(themeMark))).toLatin1(),
            QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
        const auto look = raw ? QJsonDocument::fromJson(*raw).object() : QJsonObject();
        if (look.isEmpty())
            return {};
        for (const auto &key : lookKeys())
            if (key != "fontFamily")
                c[key] = look.contains(key) ? look[key].toVariant() : defaults[key];
        if (const auto style = c["style"].toString(); secrets().contains(style)) {
            auto looks = c["looks"].toMap();
            if (look.contains("own"))
                looks[style] = look["own"].toVariant();
            else
                looks.remove(style);
            c["looks"] = looks;
        }
        // A font or system colors this computer does not have would only look broken.
        if (const auto font = look["fontFamily"].toString(); installed.contains(font))
            c["fontFamily"] = font;
#ifndef Q_OS_WIN
        if (!omarchy && c["palette"] == "omarchy")
            c["palette"] = defaults["palette"];
#endif
        return valid(c) ? c : QVariantMap();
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
                         "particleAmount", "follow", "language", "updates", "stream", "gameSafe", "surprises", "looks"})
            if (!data.contains(key)) data.insert(key, defaults.value(key));
        // Older settings may already use the new shortcut for something else.
        if (!data.contains("likeKey")) {
            const auto like = defaults["likeKey"];
            data["likeKey"] = like == data["expandKey"] || like == data["toggleKey"] ? QVariant(QString()) : like;
        }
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
        bool changed = false;
        for (auto key : {"expandKey", "toggleKey", "likeKey"})
            changed |= c[key] != cfg[key];
        for (auto key : {"expandKey", "toggleKey", "likeKey"})
            if (changed && taken.contains(c[key].toString()) && (c[key] != cfg[key] || QString(key) != "likeKey"))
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
    void unlockedChanged();
    void shortcutsSaved();
};
