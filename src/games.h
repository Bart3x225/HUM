#pragma once

#include "backend.h"
#include <QSettings>
#include <QUrl>

// Remembers safe mode for each app: on in a game played with the cursor, off in the
// next one. Needs the focus reports, so it works on Hyprland and Windows.
class Games final : public QObject {
public:
    Games(Backend &owner, const QString &file) : b(owner), store(file, QSettings::IniFormat)
    {
        connect(&b, &Backend::safeAsked, this, [this](bool safe, bool always) {
            held = safe && (always || app.isEmpty());
            if (always || app.isEmpty() || !enabled())
                return;
            if (safe)
                store.setValue(key(), true);
            else
                store.remove(key());
            store.sync();
        });
        connect(&b, &Backend::changed, this, &Games::sync);
        sync();
    }

private:
    bool enabled() const { return b.data.value("cfg").toMap().value("gameSafe").toBool(); }
    QString key() const { return "safe/" + QString::fromLatin1(QUrl::toPercentEncoding(app)); }
    void sync()
    {
        const auto next = enabled() ? b.data.value("focus").toMap().value("app").toString() : QString();
        if (next == app)
            return;
        app = next;
        if (!enabled() || held)
            return;
        if (const bool safe = !app.isEmpty() && store.contains(key()); safe != b.data.value("safe").toBool())
            b.setSafe(safe);
    }

    Backend &b;
    QSettings store;
    QString app;
    bool held = false;
};
