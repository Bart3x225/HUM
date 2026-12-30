#pragma once
#include "backend.h"
#include "autostart.h"
#include <QtCore>
class Prefs : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool autostart READ autostart NOTIFY updated)
    Q_PROPERTY(QStringList occupied READ occupied NOTIFY occupiedChanged)
    Q_PROPERTY(QVariantMap values READ values NOTIFY updated)
public:
    Backend& b;
    QString path;
    Autostart login;
    bool autostart() const { return login.enabled(); }
    QFileSystemWatcher watch;
    const QVariantMap defaults { { "style", "rounded" }, { "palette", "cover" }, { "bg", "#191622" },
        { "fg", "#ffffff" }, { "accent", "#a78bfa" }, { "radius", 22 }, { "opacity", 95 }, { "sensitivity", 150 },
        { "pulseBands", 7 }, { "pulseSensitivity", 100 },
        { "expandKey", "SUPER+SHIFT+M" }, { "toggleKey", "SUPER+SHIFT+CTRL+M" },
        { "motion", true }, { "hover", false }, { "https", true }, { "glow", true } };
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
    void readBindings(const QJsonArray &bindings)
    {
        taken.clear();
        for (const auto &item : bindings) {
            auto bind = item.toObject();
            auto name = bind["description"].toString();
            if (name.startsWith("HuM:") || !bind["submap"].toString().isEmpty()) continue;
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
        if (!QStringList { "sharp", "modern", "rounded", "glass", "custom" }.contains(c["style"].toString()) || !QStringList { "cover", "omarchy", "manual" }.contains(c["palette"].toString()))
            return false;
        for (auto k : { "bg", "fg", "accent" })
            if (!QRegularExpression("^#[0-9a-fA-F]{6}\\z").match(c[k].toString()).hasMatch())
                return false;
        for (auto k : { "motion", "hover", "https", "glow" })
            if (c[k].typeId() != QMetaType::Bool)
                return false;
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
        for (auto key : {"sensitivity", "expandKey", "toggleKey", "pulseBands", "pulseSensitivity"})
            if (!data.contains(key)) data.insert(key, defaults.value(key));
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
