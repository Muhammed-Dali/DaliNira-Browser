# DaliNira Browser 9.1.4

Released on 22 December 2026.

## What is DaliNira?

DaliNira is an independent desktop browser for Linux. Pages are drawn by Mozilla Gecko, the engine behind Firefox, inside a native Qt interface written in C++. There is no account and no built-in telemetry: your data stays in your profile on your computer.

- **Privacy and security:** uBlock Origin is built in, and Gecko's Enhanced Tracking Protection runs in Strict mode by default. The engine runs in its own sandboxed process. Tor tabs are isolated and use a bundled Tor. Lang Password keeps your passwords in a local vault, with a recovery key.
- **Performance and memory:** tabs you are not using go to sleep and give their memory back. Sites you choose can stay awake.
- **Sound:** effects for web audio and video, with a sound profile for each site. All effects are off until you switch them on.
- **Desktop:** native Wayland with an X11 fallback, in English, French, Turkish and Arabic.

## What is new in 9.1.4

DaliNira Browser 9.1.4 is built from your feedback. It adds split view, workspaces and containers, a PDF viewer, and new ways to use the side panel. It uses less memory, and every new feature can be turned off.

Many features are off until you turn them on. The [feature list](https://github.com/Muhammed-Dali/DaliNira-Browser/blob/main/docs/FEATURES.md) shows all of them and tells you what to turn on after installing.

The Gecko engine stays on Firefox ESR 153.9.0.

## Split view

- Show up to four tabs side by side in one window.
- Right-click a tab and choose **Tile**, or **New tiled tab**. **Untile** takes a tab back out.
- Right-click a link, bookmark, history entry or New Tab shortcut and choose **Open link in split tab**.
- **Alt+T** opens a new tiled tab. The **Tiled tabs** toolbar button shows how many tabs are tiled.
- Panes you are not using can sleep. Click a sleeping pane to wake it.
- Split view is on by default. Turn it off under Settings > Features > Tab tiling.

## Workspaces and containers

- **Containers** keep sites apart. Each container has its own cookies and site data, so you can be signed in to the same site with two accounts at once. Use **Open in another container** on a tab or **Open link in container** on a link. Manage containers under Settings > Workspaces and containers.
- **Workspaces** group your tabs into separate spaces, such as Work and Personal. Each workspace can use its own container, and it keeps its own pinned tabs and folders. Switch with **Alt+Page Down** and **Alt+Page Up**.
- Workspaces are off by default. Turn them on under Settings > Features.

## PDF viewer and printing

- PDFs open in a tab, for example the ones you get in WhatsApp Web. You can search them with Ctrl+F, print them, or save them.
- PDF scripts and forms stay off, for security.
- To download PDFs instead of opening them, go to Settings > Site Settings and Permissions > PDF documents.
- Sites' own print buttons and **Ctrl+P** open the print dialog.

## Side panel

- **Compact mode:** in the side panel layouts, the page reaches the top of the window. The window buttons appear when the pointer reaches the top edge.
- **Pinned grid:** saved sites and pinned tabs appear as icons at the top of the panel. Drag a tab onto the grid to pin it.
- **Folders:** tab groups appear as folders. Click a folder to fold it, and drop a tab on it to add the tab.
- **Icon strip:** while the side panel is hidden, a narrow strip of tab icons can stay visible. Rest the pointer on it to open the panel. This is off by default (Settings > Appearance, under Auto-hide side tabs).
- **Translucent side panel:** a frosted-glass panel that shows the page behind it, blurred, even while a video plays. The opacity and blur can be adjusted, and the window-button strip follows the same setting. This is off by default (Settings > Appearance).
- **Bookmarks in the side panel** can be shown or hidden. They are hidden by default.
- Settings > Appearance has three layout cards: Classic, Left and Right. The Auto-hide side tabs box decides whether the panel hides.

## Classic layout

- **Compact top bar:** the address bar and the tabs can share one row. Drag the handle between them to resize; double-click it to reset. This is off by default (Settings > Appearance).

## Sound effects

- **Whitelist mode:** in Sound effects > Site profiles, the effects can run only on the sites in your lists. It is off by default.

## Web apps and media

- Every web app window shares one launcher in the taskbar, and the launcher reopens the last app you used.
- The quick launcher can stay on top, copy the link, open the page in the browser and find text in the page. It now catches the pointer, so the page below no longer reacts while you move over it.
- **Media controls:** play, pause, skip and seek from your desktop's media player, with the cover image. You can turn this off under Settings > Features > Media controls.

## Every feature can be turned off

- Settings > Features has a **DaliNira features** card with an on/off switch for sound effects, microphone noise reduction, tab previews, tab sleeping, translation offers, workspaces, password autofill, media controls, the web app quick launcher and split view.
- On new installs, adult content protection is off by default. Profiles that already used DaliNira keep their setting.

## Less memory

- New Tab pages share one engine process instead of one each.
- Fewer pages are kept in the back/forward cache, and fewer page frames are kept in memory.
- On computers with two graphics cards, the interface no longer loads the second card's graphics libraries.
- The side panel wallpaper is loaded at the size it is shown.
- On our test system, the interface used about 283 MB instead of 340 MB, and New Tab pages about 101 MB instead of 164 MB.

## New Tab

- 13 new DaliNira wallpapers.
- The items of the New Tab right-click menu work again.

## Fixes

- YouTube showed an ad when a video page was loaded fresh, for example in a web app or from a pasted link. uBlock Origin's site fixes now run on every load.
- With the floating side panel, duplicating a tab could leave the page black.
- Pinning a tab did not always update the side panel.
- In split view, the side panel no longer opens and closes repeatedly over a tiled New Tab.
