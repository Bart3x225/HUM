#pragma once

#include <QMargins>
#include <QScreen>
#include <QWindow>

// Windows has no layer shell. Surface keeps its layer pointer null there, so
// none of this ever runs; it only lets the shared positioning code compile.
namespace LayerShellQt {
struct Window {
    enum Layer { LayerOverlay };
    enum KeyboardInteractivity { KeyboardInteractivityNone, KeyboardInteractivityExclusive };
    enum Anchor { AnchorLeft = 1, AnchorTop = 2 };
    Q_DECLARE_FLAGS(Anchors, Anchor)
    static Window *get(QWindow *) { return nullptr; }
    void setScope(const QString &) { }
    void setLayer(Layer) { }
    void setKeyboardInteractivity(KeyboardInteractivity) { }
    void setActivateOnShow(bool) { }
    void setExclusiveZone(int) { }
    void setAnchors(Anchors) { }
    void setDesiredSize(QSize) { }
    void setCloseOnDismissed(bool) { }
    void setScreen(QScreen *) { }
    void setMargins(const QMargins &) { }
};
}
Q_DECLARE_OPERATORS_FOR_FLAGS(LayerShellQt::Window::Anchors)
