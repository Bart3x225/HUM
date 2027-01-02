#include "backend.h"

Backend::Backend(QObject *parent) : QObject(parent)
{
    idle.setObjectName("idleDeadline");
    idle.setSingleShot(true);
    idle.setTimerType(Qt::PreciseTimer);
    connect(&idle, &QTimer::timeout, this, [this] {
        automatic = true;
        put("mode", "hidden");
    });
}

void Backend::syncIdle()
{
    const auto cfg = data.value("cfg").toMap();
    const bool playing = data.value("media").toMap().value("playing").toBool();
    const bool waiting = cfg.value("autoHide", true).toBool() && !playing;
    if (data.value("mode") != "hidden") automatic = pending = false;
    if ((!waiting && automatic) || (playing && pending)) {
        automatic = pending = false;
        data["mode"] = "compact";
    }
    if (!waiting || data.value("mode") == "hidden") {
        idle.stop();
        return;
    }
    const int delay = 60000 * qBound(1, cfg.value("idleMinutes", 5).toInt(), 60);
    if (!idle.isActive() || idle.interval() != delay) idle.start(delay);
}

void Backend::awaitMedia()
{
    pending = data.value("mode") == "hidden";
    syncIdle();
    emit changed();
}

void Backend::put(QString k, QVariant v)
{
    if (data.value(k) == v)
        return;
    data.insert(k, v);
    if (k == "mode" && v != "pinned" && v != "hover")
        data["browse"] = false;
    if (k == "cfg" || k == "media" || k == "mode") syncIdle();
    emit changed();
}

void Backend::setSafe(bool safe)
{
    const bool wasSafe = data.value("safe").toBool();
    data["safe"] = safe;
    data["hover"] = !safe && data.value("cfg").toMap().value("hover").toBool();
    data["browse"] = false;
    if (data.value("mode") != "hidden")
        data["mode"] = "compact";
    if (wasSafe != safe)
        emit safeChanged(safe);
    emit changed();
}

void Backend::command(QString c)
{
    auto m = data.value("mode").toString();
    if (c == "toggle")
        m = m == "hidden" ? "compact" : "hidden";
    else if (c == "browse") {
        if (m == "pinned" || m == "hover")
            put("browse", !data.value("browse").toBool());
        return;
    } else if (c == "expand")
        m = m == "pinned" ? "compact" : "pinned";
    else if (c == "safe" || c == "toggleSafe") {
        // Keep `hum safe` idempotent for game launchers. Only the UI toggles.
        const bool safe = c == "safe" || !data.value("safe").toBool();
        emit safeAsked(safe, c == "safe");
        setSafe(safe);
        return;
    } else if (c == "enter" && m == "compact" && data["hover"].toBool())
        m = "hover";
    else if (c == "leave" && m == "hover")
        m = "compact";
    else if (QStringList { "play", "next", "prev", "louder", "quieter", "sys+", "sys-", "settings", "screen", "like", "update", "checkUpdate" }.contains(c)) {
        emit action(c);
        return;
    }
    put("mode", m);
}
