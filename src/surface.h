#pragma once

#include <QObject>
#include <QPointer>
#include <QRect>
#include <QSettings>
#include <QTimer>

class Backend;
class QQuickWindow;
class QScreen;
namespace LayerShellQt { class Window; }
struct xcb_connection_t;

bool hasLayer();

class Surface final : public QObject {
public:
    Surface(QQuickWindow &win, Backend &b, QString filename);
    QRect region;

private:
    void selectScreen(QScreen *next);
    void place(QPoint requested);
    void moveBy(int dx, int dy, bool end);
    void save();
    void sync();
    void applyInput();
    bool eventFilter(QObject *watched, QEvent *event) override;

    QQuickWindow &window;
    Backend &backend;
    QSettings store;
    QTimer fade;
    bool unmapping = false;
    LayerShellQt::Window *layer = nullptr;
    xcb_connection_t *xcb = nullptr;
    QPointer<QScreen> screen;
    QPoint compact;
    int offset = 0;
};
