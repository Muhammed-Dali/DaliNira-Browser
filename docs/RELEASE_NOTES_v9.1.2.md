# DaliNira Browser 9.1.2

Released on 10 December 2026.

## What is DaliNira?

DaliNira is an independent desktop browser for Linux. Pages are drawn by
Mozilla Gecko, the engine behind Firefox, inside a native Qt interface written
in C++. There is no account and no built-in telemetry: your data stays in your
profile on your computer.

- **Privacy and security:** uBlock Origin is built in, and Gecko's Enhanced
  Tracking Protection runs in Strict mode by default. The engine runs in its
  own sandboxed process. Tor tabs are isolated and use a bundled Tor. Lang
  Password keeps your passwords in a local vault, with a recovery key.
- **Performance and memory:** tabs you are not using go to sleep and give
  their memory back (after 5 minutes by default, or sooner in Memory Saver
  mode). Sites you choose can stay awake. Startup loads only the tab you were
  on.
- **Sound:** effects for web audio and video, such as a parametric equalizer,
  volume levelling, night mode and dialogue clarity, with a sound profile for
  each site. All effects are off until you switch them on.
- **Web apps:** install sites as apps with their own window and icon, and
  reach them from Quick Access.
- **Desktop:** native Wayland with an X11 fallback, in English, French,
  Turkish and Arabic.

## What is new in 9.1.2

DaliNira Browser 9.1.2 makes browsing on native Wayland smoother: pages are
drawn by the graphics card, scrolling follows the wheel exactly, tabs no longer
freeze when you come back to them, and windows can be dragged by their tabs
again.

## Smoother pages

- Pages are drawn by the graphics card when it can be used: Intel and AMD
  graphics through Mesa, including new Ryzen processors with built-in
  graphics. With both, the built-in graphics are used, so a separate graphics
  card is not woken up.
- NVIDIA graphics on their own keep the processor path, as before.
- When the graphics card cannot be used, DaliNira draws with the processor
  as before, without an error.
- To keep the processor path, start DaliNira with
  `DALINIRA_NATIVE_WAYLAND_GPU=0`.

## Scrolling

- Every step of a mouse wheel or touchpad now scrolls the page. Small steps
  were lost before, which made scrolling feel heavy and uneven.

## Tabs and windows

- Drag a tab out of a window and the new window follows the pointer. Drag a
  window by its only tab and the whole window follows. Drop it on a tab strip
  and it becomes a tab there again, as in Chrome.
- This needs a desktop that supports window dragging by tabs on Wayland
  (xdg-toplevel-drag), for example KDE Plasma 6.1 or later. On other
  desktops the window is moved by the desktop, and a window's tab can still be
  dropped on another window's tab strip.

## Fixes

- A tab you came back to could stay frozen until you reloaded it.
- In a window made by dragging a tab out, the tab search button showed a box
  of squares instead of its arrow.
- Dragging a tab across DaliNira windows on native Wayland showed a forbidden
  cursor instead of the hand cursor.
