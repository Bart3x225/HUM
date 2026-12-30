"""Read ShapeInput from our own mapped X window; never synthesize input."""
import sys
from Xlib import X, Xatom, display
from Xlib.ext import shape

pid, mode = int(sys.argv[1]), sys.argv[2]
d = display.Display()
assert d.has_extension("SHAPE")
windows = []
for win in d.screen().root.query_tree().children:
    prop = win.get_full_property(d.intern_atom("_NET_WM_PID"), Xatom.CARDINAL)
    if prop and prop.value[0] == pid and win.get_attributes().map_state == X.IsViewable:
        windows.append(win)
assert len(windows) == 1, len(windows)
hud = windows[0]
assert hud.get_attributes().override_redirect
assert d.get_input_focus().focus != hud
rects = hud.shape_get_rectangles(shape.SK.Input).rectangles
print(mode, "ShapeInput:", [(r.x, r.y, r.width, r.height) for r in rects])
if mode == "compact":
    assert not rects
else:
    assert mode == "pinned" and len(rects) == 1
    assert rects[0].width > 0 and rects[0].height > 0
    assert rects[0].width < hud.get_geometry().width
    assert rects[0].height < hud.get_geometry().height
