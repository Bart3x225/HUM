#pragma once

#include <QRect>
#include <QString>
#include <QPair>

inline constexpr QSize hudSize(352, 176);

// Store the compact origin. Only the buffer slides up to make room for expansion.
inline QPair<QPoint, int> position(QPoint requested, QSize screen)
{
    const int x = qBound(0, requested.x(), qMax(0, screen.width() - hudSize.width()));
    const int y = qBound(0, requested.y(), qMax(0, screen.height() - 96));
    const int top = qMin(y, qMax(0, screen.height() - hudSize.height()));
    return {QPoint(x, top), y - top};
}

inline QRect hit(const QString &mode, bool hover, int offset)
{
    if (mode == "pinned" || (mode == "hover" && hover))
        return {16, 16, 320, 144};
    if (mode == "compact" && hover)
        return {16, 16 + offset, 320, 64};
    return {};
}
