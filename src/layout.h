#pragma once

#include <QPair>
#include <QRect>
#include <QString>

// Design units are scaled into Qt screen coordinates. Only X Shape needs
// a second conversion to physical pixels, so retain fractional card edges.
struct HudLayout {
    // Positions and clamping use the card plus this margin.
    static constexpr int edge = 16;
    // Extra transparent room for glow and particles. It may hang off the screen
    // and never moves the card, so saved positions keep their meaning.
    static constexpr int bleed = 24;

    int percent = 100;
    bool lyrics = false; // Room is reserved as long as lyrics are enabled.
    bool words = lyrics; // A line is on the card right now.
    bool browse = false; // The playlists are open below the controls.
    static constexpr int shelf = 232;

    qreal scale() const { return percent / 100.0; }
    int compactHeight() const { return words ? 88 : 64; }
    int expandedHeight() const { return (words ? 208 : 144) + (browse ? shelf : 0); }
    int roomHeight(bool expanded) const { return expanded ? (lyrics ? 208 : 144) + (browse ? shelf : 0) : (lyrics ? 88 : 64); }
    QSize size() const { return QSize(320 + 2 * edge, roomHeight(true) + 2 * edge) * scale(); }
    QSize buffer() const
    {
        return QSize(320 + 2 * (edge + bleed), roomHeight(true) + 2 * (edge + bleed)) * scale();
    }
    QPoint margin() const { return QPoint(1, 1) * qRound(bleed * scale()); }

    QRectF card(bool expanded, int offset) const
    {
        const auto s = scale(), at = (edge + bleed) * s;
        return {at, at + (expanded ? 0 : offset), 320 * s, (expanded ? expandedHeight() : compactHeight()) * s};
    }
};

// Store the compact origin. Only the buffer slides up to make room for expansion.
inline QPair<QPoint, int> position(QPoint requested, QSize screen, HudLayout layout = {})
{
    const auto size = layout.size();
    const int compact = qRound((layout.roomHeight(false) + 2 * HudLayout::edge) * layout.scale());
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
