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
    else if (c == "safe") {
        put("hover", false);
        if (m != "hidden")
            m = "compact";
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
