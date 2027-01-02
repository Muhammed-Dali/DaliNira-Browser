# DaliNira Browser 9.1.8

Released on 2 January 2027.

## What is DaliNira?

DaliNira is an independent desktop browser for Linux. Pages are drawn by Mozilla Gecko, the engine behind Firefox, inside a native Qt interface written in C++. There is no account and no built-in telemetry: your data stays in your profile on your computer.

- **Privacy and security:** uBlock Origin is built in, and Gecko's Enhanced Tracking Protection runs in Strict mode by default. The engine runs in its own sandboxed process. Tor tabs are isolated and use a bundled Tor. Lang Password keeps your passwords in a local vault, with a recovery key.
- **Performance and memory:** tabs you are not using go to sleep and give their memory back. Sites you choose can stay awake.
- **Sound:** effects for web audio and video, with a sound profile for each site. All effects are off until you switch them on.
- **Desktop:** native Wayland with an X11 fallback, in English, French, Turkish and Arabic.

## What is new in 9.1.8

DaliNira Browser 9.1.8 uses less power, turns the Media Player into a player with a playlist, and can show what plays on the New Tab page.

The battery saver, the media card and the bars in the Media Player are off until you turn them on. The [feature list](https://github.com/Muhammed-Dali/DaliNira-Browser/blob/main/docs/FEATURES.md) shows every feature and tells you what to turn on after installing.

The Gecko engine stays on Firefox ESR 153.9.0.

## Less power

- **Fixed:** the whole window was drawn again at every screen refresh after the first page had loaded, even when nothing moved. This cost processor and graphics power all the time.
- Pages that changed nothing are not drawn again, and tabs nobody sees are checked less often.
- **Battery saver** (**Settings → Performance → Power and battery**): off, on battery or always. Background tabs go to sleep earlier, moving decorations are drawn less often, and sites send video that your graphics card can decode if it cannot decode AV1.

## Media Player

- **Playlist:** add several files or a whole folder, or drop them on the page. Previous and next also work from the desktop's media controls. The list is never saved.
- **One tab per window:** changing the song no longer opens a new tab.
- **Live spectrum bars** for audio files, off by default. The bars button switches them on and chooses the style.
- Songs in M4A, MP4 and WebM files open as songs, with their cover.

## Media card on New Tab

- Shows what plays in your tabs, with cover, title, time and buttons for previous, play or pause and next. Turn it on under **Customize → Cards**.
- Social networks are left out. Private windows and Tor tabs have no card and never appear in one.

## Also in this release

- **Center bass**, a new style for the live spectrum bars. The wave style is gone.
- "Sleep this tab" also works on a tab that plays music or video.
- Putting a tab to sleep asks about unsaved changes only when there may be some.
- KDE System Monitor shows DaliNira as one application again when the memory of sleeping tabs is compressed.
- The reload button's icon is easier to see.
