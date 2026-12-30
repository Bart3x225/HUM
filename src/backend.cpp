#include "backend.h"

void Backend::put(QString k, QVariant v)
{
    if (data.value(k) == v)
        return;
    data.insert(k, v);
    emit changed();
}

void Backend::command(QString c)
{
    auto m = data.value("mode").toString();
    if (c == "toggle")
        m = m == "hidden" ? "compact" : "hidden";
    else if (c == "expand")
        m = m == "pinned" ? "compact" : "pinned";
    else if (c == "safe" || c == "toggleSafe") {
        // Keep `hum safe` idempotent for game launchers. Only the UI toggles.
        const bool wasSafe = data.value("safe").toBool();
        const bool safe = c == "safe" || !wasSafe;
        data["safe"] = safe;
        data["hover"] = !safe && data.value("cfg").toMap().value("hover").toBool();
        if (m != "hidden")
            data["mode"] = "compact";
        if (wasSafe != safe)
            emit safeChanged(safe);
        emit changed();
        return;
    } else if (c == "enter" && m == "compact" && data["hover"].toBool())
        m = "hover";
    else if (c == "leave" && m == "hover")
        m = "compact";
    else if (QStringList { "play", "next", "prev", "louder", "quieter", "sys+", "sys-", "settings", "screen" }.contains(c)) {
        emit action(c);
        return;
    }
    put("mode", m);
}
