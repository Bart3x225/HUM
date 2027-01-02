#include "surface.h"
#include "backend.h"

#include <QGuiApplication>
#include <QPlatformSurfaceEvent>
#include <QQuickWindow>
#include <QQuickItem>
#include <QScreen>
#include <QUrl>
#include <cstdlib>
#include <cstring>
#ifdef Q_OS_WIN
#include "windows/nolayer.h"
#include <windows.h>
#else
#include <LayerShellQt/Window>
#include <wayland-client.h>
#include <xcb/shape.h>
#endif

using Layer = LayerShellQt::Window;

static HudLayout hudLayout(const QVariantMap &state)
{
    const auto cfg = state.value("cfg").toMap();
    const int percent = qBound(75, cfg.value("scale", 100).toInt(), 160);
    const bool lyrics = cfg.value("lyrics").toBool();
    return {percent, lyrics, lyrics && state.value("lyrics").toMap().value("index", -1).toInt() >= 0,
        state.value("browse").toBool()};
}

#ifndef Q_OS_WIN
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

bool needsX11()
{
    // GNOME has no layer shell, but shows X11 programs, which can stay on top there.
    if (qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") || qEnvironmentVariableIsEmpty("DISPLAY")
        || !qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        return false;
    auto *display = wl_display_connect(nullptr);
    const bool missing = display && !probeLayer(display);
    if (display)
        wl_display_disconnect(display);
    return missing;
}

bool hasLayer()
{
    if (!qGuiApp || !QGuiApplication::platformName().startsWith("wayland"))
        return false;
    auto *native = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    static const bool supported = native && native->display() && probeLayer(native->display());
    return supported;
}

#else
bool hasLayer() { return false; }
#endif

QString screenKey(const QScreen *screen)
{
#ifdef Q_OS_WIN
    // Windows names monitors by model, so twins need their place to tell them apart.
    auto name = screen->name();
    int same = 0;
    for (const auto *other : qGuiApp->screens())
        same += other->name() == name;
    if (same > 1)
        name += QString("@%1,%2").arg(screen->geometry().x()).arg(screen->geometry().y());
    return QString::fromLatin1(QUrl::toPercentEncoding(name));
#else
    return screen->name();
#endif
}

Surface::Surface(QQuickWindow &win, Backend &b, QString filename)
    : window(win), backend(b), store(filename, QSettings::IniFormat), layout(hudLayout(b.data))
{
    const auto platform = QGuiApplication::platformName();
    auto flags = Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus
        | Qt::WindowStaysOnTopHint;
    if (platform == "xcb")
        flags |= Qt::X11BypassWindowManagerHint;
    else
        flags |= Qt::WindowTransparentForInput;
    window.setFlags(flags);
    window.resize(layout.buffer());
    window.setColor(Qt::transparent);

    if (platform.startsWith("wayland")) {
        if (!hasLayer() || !(layer = Layer::get(&window)))
            qFatal("HUM: Wayland layer shell required");
        layer->setScope("hum");
        layer->setLayer(Layer::LayerOverlay);
        layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
        layer->setActivateOnShow(false);
        layer->setExclusiveZone(-1);
        layer->setAnchors({Layer::AnchorLeft, Layer::AnchorTop});
        layer->setDesiredSize(layout.buffer());
        layer->setCloseOnDismissed(false);
#ifdef Q_OS_WIN
    } else if (platform == "windows") {
        // Qt shows the window without activating it, like WS_EX_NOACTIVATE.
        window.setProperty("_q_showWithoutActivating", true);
        desktop = true;
        pointer.setInterval(30);
        connect(&pointer, &QTimer::timeout, this, &Surface::trackPointer);
        raise.setInterval(2000);
        connect(&raise, &QTimer::timeout, this, [this] {
            // Another topmost window, such as a borderless game, may have covered the card.
            if (window.isVisible())
                SetWindowPos(HWND(window.winId()), HWND_TOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        });
        raise.start();
#else
    } else if (platform == "xcb") {
        auto *native = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
        if (!native || !(xcb = native->connection()))
            qFatal("HUM: no X11 connection");
        auto *v = xcb_shape_query_version_reply(xcb, xcb_shape_query_version(xcb), nullptr);
        const bool ok = v && (v->major_version > 1 || (v->major_version == 1 && v->minor_version >= 1));
        std::free(v);
        if (!ok)
            qFatal("HUM: X11 Shape 1.1 required");
        window.installEventFilter(this);
        applyInput(); // A hidden QML window can already own an XID.
#endif
    } else if (platform != "offscreen") {
        qFatal("HUM: unsupported display");
    }
    travel.setSingleShot(true);
    connect(&travel, &QTimer::timeout, this, &Surface::arrive);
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
        if (!saved.isEmpty() && saved == screenKey(s))
            selected = s;
    }
    selectScreen(selected);
}

QPoint Surface::remembered(QScreen *on) const
{
    const QPoint initial(on->size().width() - layout.size().width() - 28, 48);
    return store.value("pos/" + screenKey(on), initial).toPoint();
}

void Surface::selectScreen(QScreen *next)
{
    selectScreen(next, next ? remembered(next) : QPoint());
}

void Surface::selectScreen(QScreen *next, QPoint at)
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
        if (!screen->size().isEmpty()) {
            if (preview)
                placePreview(target);
            else
                place(preferred);
        }
        sync();
    });
    preferred = at;
    if (!screen->size().isEmpty())
        place(preferred);
    sync();
}

void Surface::place(QPoint requested, bool moved)
{
    const auto [top, dy] = position(requested, screen->size(), layout);
    compact = top + QPoint(0, dy);
    // A temporary lyric row or scale change must not overwrite the user's anchor.
    if (moved)
        preferred = compact;
    offset = dy;
    if (layer) {
        const auto at = top - layout.margin();
        layer->setMargins({at.x(), at.y(), 0, 0});
        if (window.isVisible())
            window.update();
    } else {
        window.setPosition(screen->geometry().topLeft() + top - layout.margin());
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
            place(compact + QPoint(dx, dy ? dy - offset : 0), true);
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
        dragged = window.findChild<QQuickItem *>("hudContent");
        if (!dragged || !dragged->parentItem())
            return;
        originalParent = dragged->parentItem();
        preview = new QQuickWindow;
        preview->setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus
            | Qt::WindowTransparentForInput | Qt::WindowStaysOnTopHint);
        preview->setScreen(screen);
        preview->setColor(Qt::transparent);
        preview->resize(layout.buffer());
        auto *ghost = Layer::get(preview);
        ghost->setScope("hum-drag");
        ghost->setScreen(screen);
        ghost->setLayer(Layer::LayerOverlay);
        ghost->setAnchors({Layer::AnchorLeft, Layer::AnchorTop});
        ghost->setExclusiveZone(-1);
        ghost->setActivateOnShow(false);
        ghost->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
        ghost->setDesiredSize(layout.buffer());
        ghost->setCloseOnDismissed(false);
        dragged->setParentItem(preview->contentItem());
    }
    placePreview(compact + QPoint(dx, dy ? dy - offset : 0));
}

void Surface::placePreview(QPoint requested)
{
    const auto [top, extra] = position(requested, screen->size(), layout);
    target = top + QPoint(0, extra);
    const auto at = top - layout.margin();
    Layer::get(preview)->setMargins({at.x(), at.y(), 0, 0});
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
        place(target, true);
        save();
    }
}

void Surface::save()
{
    if (!screen)
        return;
    store.setValue("screen", screenKey(screen));
    store.setValue("pos/" + screenKey(screen), preferred);
    if (!app.isEmpty() && !home.isEmpty()) {
        // Keyed by the app's monitor: the card may be kept on the other one.
        store.setValue(appKey() + home + "/screen", screenKey(screen));
        store.setValue(appKey() + home + "/pos", preferred);
        if (screenKey(screen) == home)
            store.setValue(appKey() + "pos", preferred);
    }
    store.sync();
    if (store.status() != QSettings::NoError)
        qWarning("HUM: could not save the HUD position");
}

QString Surface::appKey() const
{
    return "apps/" + QString::fromLatin1(QUrl::toPercentEncoding(app)) + '/';
}

void Surface::follow()
{
    if (!backend.data.value("cfg").toMap().value("follow").toBool()) {
        app.clear();
        home.clear();
        seen.clear();
        if (travel.isActive()) {
            travel.stop();
            backend.put("moving", false);
        }
        return;
    }
    const auto focus = backend.data.value("focus").toMap();
    // Never pull the card from under the pointer; catch up once it is released.
    if (focus.isEmpty() || focus == seen || preview || backend.data.value("mode") == "hover")
        return;
    seen = focus;
    app = focus.value("app").toString();
    home = focus.value("screen").toString();
    auto named = [](const QString &name) -> QScreen * {
        for (auto *s : qGuiApp->screens())
            if (screenKey(s) == name && !s->size().isEmpty())
                return s;
        return nullptr;
    };
    auto *next = named(home);
    if (!next)
        return;
    QPoint at;
    if (!app.isEmpty() && store.contains(appKey() + home + "/pos")) {
        at = store.value(appKey() + home + "/pos").toPoint();
        if (auto *kept = named(store.value(appKey() + home + "/screen").toString()))
            next = kept;
    } else if (!app.isEmpty() && store.contains(appKey() + "pos")) {
        at = store.value(appKey() + "pos").toPoint();
    } else if (app.isEmpty() && next == screen) {
        return; // An empty workspace is no reason to move.
    } else {
        at = remembered(next);
    }
    const bool there = next == screen && at == preferred;
    if (there && !travel.isActive())
        return;
    goal = next;
    goalPos = at;
    const auto cfg = backend.data.value("cfg").toMap();
    if (there || !window.isVisible() || backend.data.value("mode") == "hidden" || !cfg.value("motion", true).toBool()) {
        travel.stop();
        arrive();
    } else {
        travel.start(130);
        backend.put("moving", true);
    }
}

void Surface::arrive()
{
    if (goal && !preview) {
        if (goal != screen) {
            selectScreen(goal, goalPos);
        } else if (goalPos != preferred) {
            preferred = goalPos;
            place(preferred);
        }
    }
    backend.put("moving", false);
}

void Surface::sync()
{
    if (!screen || unmapping)
        return;
    if (screen->size().isEmpty()) {
        window.hide();
        return;
    }
    follow();
    const auto updated = hudLayout(backend.data);
    const bool resized = updated.size() != layout.size();
    layout = updated;
    if (resized) {
        if (layer)
            layer->setDesiredSize(layout.buffer());
        window.resize(layout.buffer());
        if (preview) {
            // Keep the grab origin fixed even if lyrics arrive during a drag.
            Layer::get(preview)->setDesiredSize(layout.buffer());
            preview->resize(layout.buffer());
            placePreview(target);
        } else {
            place(preferred);
        }
    }
    auto mode = backend.data.value("mode").toString();
    if (preview && mode != "pinned" && mode != "hover") {
        finishDrag(false);
        place(preferred); // Replay any resize deferred during the grab.
        mode = backend.data.value("mode").toString();
    }
    const auto next = hit(mode, backend.data.value("hover").toBool(), offset, layout);
    if (next != region) {
        region = next;
        applyInput();
    }
    takeKeys(mode == "pinned" && backend.data.value("typing").toBool());
    if (mode == "hidden") {
        if (window.isVisible() && !fade.isActive())
            fade.start(145);
    } else {
        fade.stop();
        if (!window.isVisible())
            window.show();
    }
}

// The card never has the keyboard, except while you type into the search.
void Surface::takeKeys(bool on)
{
    if (on == keys)
        return;
    keys = on;
    window.setFlag(Qt::WindowDoesNotAcceptFocus, !on);
    if (layer) {
        layer->setKeyboardInteractivity(on ? Layer::KeyboardInteractivityExclusive : Layer::KeyboardInteractivityNone);
        window.update();
        return;
    }
#ifdef Q_OS_WIN
    if (!desktop)
        return;
    if (on) {
        before = quintptr(GetForegroundWindow());
        window.requestActivate();
    } else if (GetForegroundWindow() == HWND(window.winId())) {
        SetForegroundWindow(HWND(before));
    }
#else
    if (!xcb)
        return;
    // No window manager looks after this window, so hand over the focus by hand.
    if (on) {
        auto *focus = xcb_get_input_focus_reply(xcb, xcb_get_input_focus(xcb), nullptr);
        before = focus ? focus->focus : 0;
        std::free(focus);
    }
    const auto target = on ? xcb_window_t(window.winId()) : xcb_window_t(before);
    if (target)
        xcb_set_input_focus(xcb, XCB_INPUT_FOCUS_POINTER_ROOT, target, XCB_CURRENT_TIME);
    xcb_flush(xcb);
#endif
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

#ifdef Q_OS_WIN
void Surface::trackPointer()
{
    if (!window.handle())
        return;
    // Windows has no input region. The whole window lets the pointer through
    // until it is over the card, and a held drag keeps it.
    const auto handle = HWND(window.winId());
    const auto style = GetWindowLongPtrW(handle, GWL_EXSTYLE);
    const bool through = style & WS_EX_TRANSPARENT;
    bool wanted = true;
    POINT at {};
    RECT frame {};
    if (!region.isEmpty() && GetCursorPos(&at) && GetWindowRect(handle, &frame)) {
        const auto ratio = window.devicePixelRatio();
        wanted = !QRectF(region).contains(QPointF(at.x - frame.left, at.y - frame.top) / ratio)
            && !(!through && (GetAsyncKeyState(VK_LBUTTON) & 0x8000));
    }
    if (wanted != through)
        SetWindowLongPtrW(handle, GWL_EXSTYLE, wanted ? style | WS_EX_TRANSPARENT : style & ~LONG_PTR(WS_EX_TRANSPARENT));
}
#endif

void Surface::applyInput()
{
#ifdef Q_OS_WIN
    if (desktop) {
        // Qt drops every mouse event of a window with this flag, even those that
        // Windows delivers. trackPointer() handles the space around the card.
        window.setFlag(Qt::WindowTransparentForInput, region.isEmpty());
        region.isEmpty() ? pointer.stop() : pointer.start();
        trackPointer();
        return;
    }
#endif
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
#ifndef Q_OS_WIN
    if (!window.handle())
        return; // SurfaceCreated installs the initial shape before the XCB map.
    const auto pixels = hit(backend.data.value("mode").toString(), backend.data.value("hover").toBool(),
                            offset, layout, window.devicePixelRatio());
    const xcb_rectangle_t rect { int16_t(pixels.x()), int16_t(pixels.y()),
        uint16_t(pixels.width()), uint16_t(pixels.height()) };
    const auto cookie = xcb_shape_rectangles_checked(xcb, XCB_SHAPE_SO_SET, XCB_SHAPE_SK_INPUT,
        XCB_CLIP_ORDERING_UNSORTED, window.winId(), 0, 0, region.isEmpty() ? 0 : 1, &rect);
    auto *error = xcb_request_check(xcb, cookie);
    if (error || xcb_connection_has_error(xcb)) {
        std::free(error);
        qFatal("HUM: could not set X11 input shape");
    }
#endif
}
