#pragma once

class QWindow;
class QString;
class QIcon;

namespace dalinira::engine::wayland {

// Qt's Wayland client ignores QWindow::raise() for child windows (only a
// shell surface is raised): a native child's wl_subsurface keeps the place it
// got when it was created, the top of its siblings at that time. A page whose
// native window is created (or re-created by a reparent) after an overlay
// therefore covers that overlay for good.
//
// Places `overlay`'s subsurface directly above `below`'s and commits the
// parent so the order applies. Both must be shown native child windows of the
// same parent, `topLevel` (checked: the protocol forbids any other
// reference). Returns false, changing nothing, when that does not hold or the
// platform is not Wayland.
bool placeNativeChildAbove(QWindow *overlay, QWindow *below, QWindow *topLevel);

// The same, placing `window`'s subsurface directly below `above`'s.
bool placeNativeChildBelow(QWindow *window, QWindow *above, QWindow *topLevel);

// Update this top-level shell role's launcher ID and use it on future remaps.
void setTopLevelAppId(QWindow *window, const QString &appId);

// Push a live per-window icon via xdg_toplevel_icon_v1 on Wayland.
void setTopLevelIcon(QWindow *window, const QIcon &icon);

}  // namespace dalinira::engine::wayland
