# DaliNira Browser 9.1.5

Released on 25 December 2026.

## What is DaliNira?

DaliNira is an independent desktop browser for Linux. Pages are drawn by Mozilla Gecko, the engine behind Firefox, inside a native Qt interface written in C++. There is no account and no built-in telemetry: your data stays in your profile on your computer.

- **Privacy and security:** uBlock Origin is built in, and Gecko's Enhanced Tracking Protection runs in Strict mode by default. The engine runs in its own sandboxed process. Tor tabs are isolated and use a bundled Tor. Lang Password keeps your passwords in a local vault, with a recovery key.
- **Performance and memory:** tabs you are not using go to sleep and give their memory back. Sites you choose can stay awake.
- **Sound:** effects for web audio and video, with a sound profile for each site. All effects are off until you switch them on.
- **Desktop:** native Wayland with an X11 fallback, in English, French, Turkish and Arabic.

## What is new in 9.1.5

DaliNira Browser 9.1.5 is again built from your feedback. It adds a simple mode, notes, a tab archive and a media player, lets the top bar hide, and fixes downloaded music and videos that stayed silent.

Simple mode, notes, the tab archive, the auto-hiding top bar and workspace swiping are off until you turn them on. The [feature list](https://github.com/Muhammed-Dali/DaliNira-Browser/blob/main/docs/FEATURES.md) shows every feature and tells you what to turn on after installing.

The Gecko engine stays on Firefox ESR 153.9.0.

## Simple mode

- One switch turns off the extra features and hides their buttons: sound effects, microphone noise reduction, media controls, the web app quick launcher, page translation, workspaces, tab tiling, tab preview images and notes.
- The main menu shows only the basic rows, and New Tab shows only the search box and your shortcuts.
- Tabs, bookmarks, history, downloads, uBlock Origin, the privacy settings, Lang Password, tab sleeping and extensions stay as they are. Tor tabs open from the main menu.
- When you turn it off, all your settings are back as they were, and no tab or note is lost.
- You can still turn on a single feature while simple mode is on.
- Turn it on under Settings > Features, or choose **Simple** during the first start.

## Notes

- A small panel beside the page for plain-text notes. **This site** keeps notes for the site you are on, and **General** keeps the others.
- Notes save themselves. You can search them, delete them, undo a deletion and export them as a text file.
- Notes stay on your computer. Websites and extensions cannot read them.
- **Notes are not encrypted.** Do not write passwords there; use Lang Password for those.
- In private windows and Tor tabs, notes are not saved and your saved notes are not shown.
- Turn them on under Settings > Features > Notes, then open them from the main menu.

## Tab archive

- Tabs you have not used for a while can move out of the tab bar into a searchable archive. DaliNira always asks first, and without an answer nothing is archived.
- Pinned, grouped and tiled tabs, tabs that play media and tabs with detected unsaved text are left alone. Private windows and Tor tabs are never archived.
- Open the archive from the main menu or at `dalinira://archive`. A tab opens again in its own container and workspace.
- Turn it on under Settings > Performance > Tab archive.

## Media Player

- The new Media Player in the main menu plays music and videos from your computer and your downloads. Choose a file or drop it on the page.
- **Some formats need ffmpeg.** AVI, WMV, FLV, MPEG, TS, WMA, AIFF and some MKV and MOV files are converted by `ffmpeg` while they play. Without it, the player says so and offers to open the file in another application.
- Websites cannot open the player or see where a file is stored. Nothing is remembered about the files you open.
- DaliNira does not become your system's default player.

## Tabs and top bar

- **Auto-hide top bar:** in the classic layout, the tabs, address bar and bookmarks bar can hide together on web pages. Rest the pointer on the top edge to bring them back. This is off by default (Settings > Appearance).
- **Square tabs:** a new tab style with right-angled corners (Settings > Appearance).
- **Workspace swipe:** a two-finger sideways swipe over the side panel switches workspaces. This is off by default (Settings > Workspaces and containers).
- Settings > Workspaces and containers has a clearer page.
- Bookmarks opened with Ctrl+click or the middle button now open in the background.

## Tab sleeping

- Choose when unused tabs go to full sleep and free their memory (Settings > Performance > Sleep timing).
- Large sites such as YouTube, GitHub, Reddit and Facebook now go to full sleep too.
- Unsent text is found in more kinds of editors and forms, so those tabs stay awake.

## Ad blocking and Tor

- Web pages wait at start-up until ad blocking is ready, for 30 seconds at most. If you do not want to wait, choose **Open without waiting**.
- Tor waits as long as a slow network makes progress, tries again once by itself, and explains in plain words when it cannot connect. Tor tabs still never connect directly.

## Fixes

- Downloaded music and videos play again. They could stay silent at 00:00 while sound effects were on.
- Sound effects now apply from the first moment of the next video on YouTube.
- Names and buttons in the New Tab customization panel no longer cover each other.
- Tabs opened after a fully sleeping tab no longer stay black.
- A tab that is duplicated while it is still loading opens its page instead of an empty New Tab.
- Several addresses given to DaliNira while it is closed now all open.
- Two crashes while closing DaliNira are fixed.
- Hyprland with NVIDIA graphics: a fix for the mouse pointer that was torn into stripes over pages. **It has not been tried on a real Hyprland and NVIDIA computer yet.** If you have one, please tell us whether it works.
