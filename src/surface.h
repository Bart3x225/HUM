#pragma once

#include "layout.h"
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QSettings>
#include <QTimer>
#include <QVariantMap>

class Backend;
class QQuickWindow;
class QQuickItem;
class QScreen;
namespace LayerShellQt { class Window; }
struct xcb_connection_t;

bool hasLayer();
#ifndef Q_OS_WIN
bool needsX11();
#endif
// How saved positions and focus reports name a monitor.
QString screenKey(const QScreen *screen);

class Surface final : public QObject {
public:
    Surface(QQuickWindow &win, Backend &b, QString filename);
    ~Surface() override;
    QRect region;

private:
    void selectScreen(QScreen *next);
    void selectScreen(QScreen *next, QPoint at);
    QPoint remembered(QScreen *on) const;
    void follow();
    void arrive();
    QString appKey() const;
    void place(QPoint requested, bool moved = false);
    void placePreview(QPoint requested);
    void moveBy(int dx, int dy, bool end);
    void save();
    void finishDrag(bool commit);
    QPointer<QQuickWindow> preview;
    QPointer<QQuickItem> dragged;
    QPointer<QQuickItem> originalParent;
    QPoint target;
    void sync();
    void applyInput();
    void takeKeys(bool on);
    bool eventFilter(QObject *watched, QEvent *event) override;

    QQuickWindow &window;
    Backend &backend;
    QSettings store;
    QTimer fade, travel;
#ifdef Q_OS_WIN
    void trackPointer();
    QTimer pointer, raise;
    bool desktop = false;
#endif
    QVariantMap seen;       // Last focus acted on.
    QString app, home;      // Focused app and its monitor, while following.
    QPointer<QScreen> goal; // Where the fading card reappears.
    QPoint goalPos;
    bool unmapping = false;
    bool keys = false;      // The search has the keyboard.
    quintptr before = 0;    // Who had it until then.
    LayerShellQt::Window *layer = nullptr;
    xcb_connection_t *xcb = nullptr;
    QPointer<QScreen> screen;
    HudLayout layout;
    QPoint preferred;
    QPoint compact;
    int offset = 0;
};
