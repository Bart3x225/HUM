#pragma once
#include "backend.h"
#include <QtCore>
class Prefs : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap values READ values NOTIFY updated)
public:
    Backend& b;
    QString path;
    QFileSystemWatcher watch;
    const QVariantMap defaults { { "style", "rounded" }, { "palette", "cover" }, { "bg", "#191622" },
        { "fg", "#ffffff" }, { "accent", "#a78bfa" }, { "radius", 22 }, { "opacity", 95 }, { "sensitivity", 150 },
        { "motion", true }, { "hover", false }, { "https", false }, { "glow", true } };
    QVariantMap cfg = defaults;
    QVariantMap values() const { return cfg; }
    Prefs(Backend& owner, QString file)
        : b(owner)
        , path(file)
    {
        auto dir = QFileInfo(path).absolutePath();
        QDir().mkpath(dir);
        watch.addPath(dir);
        connect(&watch, &QFileSystemWatcher::directoryChanged, this, &Prefs::load);
        connect(&watch, &QFileSystemWatcher::fileChanged, this, &Prefs::load);
        apply(defaults);
        if (QFile::exists(path))
            load();
        else if (!save(defaults))
            b.put("configError", true);
    }
    bool valid(const QVariantMap& c) const
    {
        if (c.keys() != defaults.keys())
            return false;
        if (!QStringList { "sharp", "modern", "rounded", "glass", "custom" }.contains(c["style"].toString()) || !QStringList { "cover", "omarchy", "manual" }.contains(c["palette"].toString()))
            return false;
        for (auto k : { "bg", "fg", "accent" })
            if (!QRegularExpression("^#[0-9a-fA-F]{6}\\z").match(c[k].toString()).hasMatch())
                return false;
        for (auto k : { "motion", "hover", "https", "glow" })
            if (c[k].typeId() != QMetaType::Bool)
                return false;
        const int sensitivity = QJsonValue::fromVariant(c["sensitivity"]).toInt(-1);
        if (sensitivity < 50 || sensitivity > 300)
            return false;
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
            b.put("hover", cfg["hover"]);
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
        if (!data.contains("sensitivity"))
            data.insert("sensitivity", defaults.value("sensitivity"));
        apply(data);
    }
    Q_INVOKABLE bool save(QVariantMap c)
    {
        if (!valid(c) || QFileInfo(path).isSymLink())
            return false;
        QSaveFile f(path);
        f.setDirectWriteFallback(false);
        auto bytes = QJsonDocument::fromVariant(c).toJson();
        if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit())
            return false;
        apply(c);
        return true;
    }
signals:
    void updated();
};
