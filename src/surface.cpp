#include "surface.h"
#include "backend.h"
#include "layout.h"

#include <LayerShellQt/Window>
#include <QGuiApplication>
#include <QPlatformSurfaceEvent>
#include <QQuickWindow>
#include <QQuickItem>
#include <QScreen>
#include <cstdlib>
#include <cstring>
#include <wayland-client.h>
#include <xcb/shape.h>

using Layer = LayerShellQt::Window;

static bool probeLayer(wl_display *display)
{
    // Query Qt's actual connection without dispatching callbacks from its GUI queue.
    auto *queue = wl_display_create_queue(display);
    if (!queue)
        return false;
    auto *wrapper = static_cast<wl_display *>(wl_proxy_create_wrapper(display));
    if (!wrapper) {
        wl_event_queue_destroy(queue);
        return false;
    }
    wl_proxy_set_queue(reinterpret_cast<wl_proxy *>(wrapper), queue);
    auto *registry = wl_display_get_registry(wrapper);
    wl_proxy_wrapper_destroy(wrapper);
    bool found = false;
    if (registry) {
        const wl_registry_listener listener {
            [](void *data, wl_registry *, uint32_t, const char *name, uint32_t) {
                if (std::strcmp(name, "zwlr_layer_shell_v1") == 0)
                    *static_cast<bool *>(data) = true;
            },
            [](void *, wl_registry *, uint32_t) {}
        };
        if (wl_registry_add_listener(registry, &listener, &found) < 0
            || wl_display_roundtrip_queue(display, queue) < 0)
            found = false;
        wl_registry_destroy(registry);
    }
    wl_event_queue_destroy(queue);
    return found;
}

bool hasLayer()
{
    if (!qGuiApp || !QGuiApplication::platformName().startsWith("wayland"))
        return false;
    auto *native = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    static const bool supported = native && native->display() && probeLayer(native->display());
    return supported;
}

Surface::Surface(QQuickWindow &win, Backend &b, QString filename)
    : window(win), backend(b), store(filename, QSettings::IniFormat)
{
    const auto platform = QGuiApplication::platformName();
    auto flags = Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus
        | Qt::WindowStaysOnTopHint;
    if (platform == "xcb")
        flags |= Qt::X11BypassWindowManagerHint;
    else
        flags |= Qt::WindowTransparentForInput;
    window.setFlags(flags);
    window.resize(hudSize);
    window.setColor(Qt::transparent);

    if (platform.startsWith("wayland")) {
        if (!hasLayer() || !(layer = Layer::get(&window)))
            qFatal("HuM: Wayland layer shell required");
        layer->setScope("hum");
        layer->setLayer(Layer::LayerOverlay);
        layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
        layer->setActivateOnShow(false);
        layer->setExclusiveZone(-1);
        layer->setAnchors({Layer::AnchorLeft, Layer::AnchorTop});
        layer->setDesiredSize(hudSize);
        layer->setCloseOnDismissed(false);
    } else if (platform == "xcb") {
        auto *native = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
        if (!native || !(xcb = native->connection()))
            qFatal("HuM: no X11 connection");
        auto *v = xcb_shape_query_version_reply(xcb, xcb_shape_query_version(xcb), nullptr);
        const bool ok = v && (v->major_version > 1 || (v->major_version == 1 && v->minor_version >= 1));
        std::free(v);
        if (!ok)
            qFatal("HuM: X11 Shape 1.1 required");
        window.installEventFilter(this);
        applyInput(); // A hidden QML window can already own an XID.
    } else if (platform != "offscreen") {
        qFatal("HuM: unsupported display");
    }
    fade.setSingleShot(true);
    connect(&fade, &QTimer::timeout, this, [this] {
        if (backend.data.value("mode") != "hidden")
            return;
        // Qt emits visibleChanged(false) before the platform has unmapped.
        // Finish that transition before acting on a synchronous reopen.
        unmapping = true;
        window.hide();
        unmapping = false;
        sync();
    });
    connect(&backend, &Backend::changed, this, &Surface::sync);
    connect(&backend, &Backend::moved, this, &Surface::moveBy);
    connect(&backend, &Backend::action, this, [this](const QString &cmd) {
        if (cmd != "screen")
            return;
        const auto all = qGuiApp->screens();
        if (all.isEmpty())
            return;
        auto *next = all.at((all.indexOf(screen.data()) + 1) % all.size());
        if (next != screen)
            selectScreen(next);
        save();
    });
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this](QScreen *removed) {
        if (screen && screen != removed)
            return;
        auto remaining = qGuiApp->screens();
        remaining.removeAll(removed);
        selectScreen(remaining.value(0));
    });
    connect(qGuiApp, &QGuiApplication::screenAdded, this, [this](QScreen *added) {
        if (!screen || screen->size().isEmpty())
            selectScreen(added);
    });
    const auto saved = store.value("screen").toString();
    auto *selected = qGuiApp->primaryScreen();
    for (auto *s : qGuiApp->screens()) {
        if (!saved.isEmpty() && saved == s->name())
            selected = s;
    }
    selectScreen(selected);
}

void Surface::selectScreen(QScreen *next)
{
    // The layer-shell output is fixed at creation. Unmap before changing it,
    // ignoring any drag cancellation generated by tearing down the old role.
    finishDrag(false);
    fade.stop();
    if (screen)
        disconnect(screen, nullptr, this, nullptr);
    screen.clear();
    window.hide();
    if (layer)
        layer->setScreen(next);
    if (!next) {
        region = {};
        applyInput();
        return;
    }
    window.setScreen(next);
    screen = next;
    connect(screen, &QScreen::geometryChanged, this, [this] {
        if (!screen->size().isEmpty())
            place(compact);
        sync();
    });
    const QPoint initial(screen->size().width() - 380, 48);
    compact = store.value("pos/" + screen->name(), initial).toPoint();
    if (!screen->size().isEmpty())
        place(compact);
    sync();
}

void Surface::place(QPoint requested)
{
    const auto [top, dy] = position(requested, screen->size());
    compact = top + QPoint(0, dy);
    offset = dy;
    if (layer) {
        layer->setMargins({top.x(), top.y(), 0, 0});
        if (window.isVisible())
            window.update();
    } else {
        window.setPosition(screen->geometry().topLeft() + top);
    }
    // Publish last: changed() may synchronously trigger another command.
    backend.put("offset", offset);
}

void Surface::moveBy(int dx, int dy, bool end)
{
    const auto mode = backend.data.value("mode");
    if (!screen || (mode != "pinned" && mode != "hover"))
        return;
    if (!layer) {
        // X11 provides global coordinates; QML sends incremental screen deltas.
        if (dx || dy)
            place(compact + QPoint(dx, dy ? dy - offset : 0));
        if (end)
            save();
        return;
    }
    if (end) {
        finishDrag(true);
        return;
    }
    if (!preview) {
        if (!dx && !dy)
            return;
        // Keep the grab surface stationary. Wayland pointer coordinates refer
        // to that surface, not the last margins sent to the compositor.
        dragged = window.findChild<QQuickItem *>("card");
        if (!dragged || !dragged->parentItem())
            return;
        originalParent = dragged->parentItem();
        preview = new QQuickWindow;
        preview->setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus
            | Qt::WindowTransparentForInput | Qt::WindowStaysOnTopHint);
        preview->setScreen(screen);
        preview->setColor(Qt::transparent);
        preview->resize(hudSize);
        auto *ghost = Layer::get(preview);
        ghost->setScope("hum-drag");
        ghost->setScreen(screen);
        ghost->setLayer(Layer::LayerOverlay);
        ghost->setAnchors({Layer::AnchorLeft, Layer::AnchorTop});
        ghost->setExclusiveZone(-1);
        ghost->setActivateOnShow(false);
        ghost->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
        ghost->setDesiredSize(hudSize);
        ghost->setCloseOnDismissed(false);
        dragged->setParentItem(preview->contentItem());
    }
    const auto desired = compact + QPoint(dx, dy ? dy - offset : 0);
    const auto [top, extra] = position(desired, screen->size());
    target = top + QPoint(0, extra);
    Layer::get(preview)->setMargins({top.x(), top.y(), 0, 0});
    if (!preview->isVisible())
        preview->show();
    preview->update();
}

Surface::~Surface()
{
    finishDrag(false);
}

void Surface::finishDrag(bool commit)
{
    if (!preview)
        return;
    auto *old = preview.data();
    preview.clear();
    if (dragged && originalParent)
        dragged->setParentItem(originalParent);
    old->hide();
    old->deleteLater();
    if (commit && screen) {
        place(target);
        save();
    }
}

void Surface::save()
{
    if (!screen)
        return;
    store.setValue("screen", screen->name());
    store.setValue("pos/" + screen->name(), compact);
    store.sync();
    if (store.status() != QSettings::NoError)
        qWarning("HuM: could not save the HUD position");
}

void Surface::sync()
{
    if (!screen || unmapping)
        return;
    if (screen->size().isEmpty()) {
        window.hide();
        return;
    }
    const auto mode = backend.data.value("mode").toString();
    if (mode != "pinned" && mode != "hover")
        finishDrag(false);
    const auto next = hit(mode, backend.data.value("hover").toBool(), offset);
    if (next != region) {
        region = next;
        applyInput();
    }
    if (mode == "hidden") {
        if (window.isVisible() && !fade.isActive())
            fade.start(145);
    } else {
        fade.stop();
        if (!window.isVisible())
            window.show();
    }
}

bool Surface::eventFilter(QObject *watched, QEvent *event)
{
    // X input shapes belong to the XID, not the QWindow. Install before each map.
    if (watched == &window && ((event->type() == QEvent::PlatformSurface
        && static_cast<QPlatformSurfaceEvent *>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceCreated)
        || event->type() == QEvent::DevicePixelRatioChange))
        applyInput();
    return false;
}

void Surface::applyInput()
{
    if (!xcb) {
        // Qt Wayland uses set_input_region, not a graphics clip. Install the card
        // before clearing transparency: a null mask alone means *all* input.
        if (layer && !region.isEmpty())
            window.setMask(region);
        window.setFlag(Qt::WindowTransparentForInput, region.isEmpty());
        if (layer && window.isVisible())
            window.update(); // Commit the new input even if the artwork is static.
        return;
    }
    if (!window.handle())
        return; // SurfaceCreated installs the initial shape before the XCB map.
    const auto d = window.devicePixelRatio();
    const xcb_rectangle_t rect { int16_t(qRound(region.x() * d)), int16_t(qRound(region.y() * d)),
        uint16_t(qRound(region.width() * d)), uint16_t(qRound(region.height() * d)) };
    const auto cookie = xcb_shape_rectangles_checked(xcb, XCB_SHAPE_SO_SET, XCB_SHAPE_SK_INPUT,
        XCB_CLIP_ORDERING_UNSORTED, window.winId(), 0, 0, region.isEmpty() ? 0 : 1, &rect);
    auto *error = xcb_request_check(xcb, cookie);
    if (error || xcb_connection_has_error(xcb)) {
        std::free(error);
        qFatal("HuM: could not set X11 input shape");
    }
}
