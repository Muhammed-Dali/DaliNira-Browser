# DaliNira Browser 9.1.6

Released on 26 December 2026.

## What is DaliNira?

DaliNira is an independent desktop browser for Linux. Pages are drawn by Mozilla Gecko, the engine behind Firefox, inside a native Qt interface written in C++. There is no account and no built-in telemetry: your data stays in your profile on your computer.

- **Privacy and security:** uBlock Origin is built in, and Gecko's Enhanced Tracking Protection runs in Strict mode by default. The engine runs in its own sandboxed process. Tor tabs are isolated and use a bundled Tor. Lang Password keeps your passwords in a local vault, with a recovery key.
- **Performance and memory:** tabs you are not using go to sleep and give their memory back. Sites you choose can stay awake.
- **Sound:** effects for web audio and video, with a sound profile for each site. All effects are off until you switch them on.
- **Desktop:** native Wayland with an X11 fallback, in English, French, Turkish and Arabic.

## What is new in 9.1.6

DaliNira Browser 9.1.6 can compress the memory of sleeping tabs, changes what Ctrl+T does, and fixes sites such as Wikipedia that did not go to full sleep.

Memory compression is off until you turn it on. The [feature list](https://github.com/Muhammed-Dali/DaliNira-Browser/blob/main/docs/FEATURES.md) shows every feature and tells you what to turn on after installing.

The Gecko engine stays on Firefox ESR 153.9.0.

## Memory of sleeping tabs

- Tabs in light sleep can use less RAM and come back without reloading the page. Turn it on under Settings > Performance > Sleep timing; it takes effect after a restart.
- **It needs zram** (swap in RAM). It never asks for a password. Without zram the switch is unavailable and says why.
- Measured on one computer with eight tabs (YouTube, Reddit, GitHub, Amazon, Wikipedia and three local test pages) in light sleep for 10 minutes, three runs: **589 to 834 MB less RAM**, after subtracting what zram itself uses.
- The tabs came back without reloading. The median time to a usable real site was 130 ms (97 ms with the setting off).
- Not moved: the tab in use, private windows, Tor tabs, tabs that play audio or video, and calls.
- If the system does not allow the memory groups, nothing is moved and the browser works as before.

## New tabs with Ctrl+T

- Ctrl+T now adds the new tab in the background and keeps the current page, its text cursor and full screen. Each press adds one tab.
- The + button and the menus still switch to the new tab.
- In a web app window, Ctrl+T still opens a normal browser window.

## Fixes

- Wikipedia and other sites whose own script sets their switches now reach automatic full sleep. A choice the page made by itself no longer counts as unsaved input; your own choices and typed text still keep the tab awake.
