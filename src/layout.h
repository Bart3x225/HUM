#pragma once

#include <QPair>
#include <QRect>
#include <QString>

// Design units are scaled into Qt screen coordinates. Only X Shape needs
// a second conversion to physical pixels, so retain fractional card edges.
struct HudLayout {
    int percent = 100;
    bool lyrics = false;

    qreal scale() const { return percent / 100.0; }
    int compactHeight() const { return lyrics ? 88 : 64; }
    int expandedHeight() const { return lyrics ? 208 : 144; }
    QSize size() const { return QSize(352, expandedHeight() + 32) * scale(); }

    QRectF card(bool expanded, int offset) const
    {
        const auto s = scale();
        return {16 * s, 16 * s + (expanded ? 0 : offset), 320 * s,
                (expanded ? expandedHeight() : compactHeight()) * s};
    }
};

// Store the compact origin. Only the buffer slides up to make room for expansion.
inline QPair<QPoint, int> position(QPoint requested, QSize screen, HudLayout layout = {})
{
    const auto size = layout.size();
    const int compact = qRound((layout.compactHeight() + 32) * layout.scale());
    const int x = qBound(0, requested.x(), qMax(0, screen.width() - size.width()));
    const int y = qBound(0, requested.y(), qMax(0, screen.height() - compact));
    const int top = qMin(y, qMax(0, screen.height() - size.height()));
    return {QPoint(x, top), y - top};
}

inline QRect hit(const QString &mode, bool hover, int offset, HudLayout layout = {}, qreal dpr = 1)
{
    const bool expanded = mode == "pinned" || (mode == "hover" && hover);
    if (!expanded && !(mode == "compact" && hover))
        return {};
    const auto rect = layout.card(expanded, offset);
    const auto top = (rect.topLeft() * dpr).toPoint();
    const auto end = (rect.bottomRight() * dpr).toPoint();
    return {top, QSize(end.x() - top.x(), end.y() - top.y())};
}
