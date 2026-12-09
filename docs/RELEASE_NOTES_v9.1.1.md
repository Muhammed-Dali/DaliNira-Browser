# DaliNira Browser 9.1.1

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

## What is new in 9.1.1

DaliNira Browser 9.1.1 is about tabs and memory. It starts faster, uses less
memory at startup, shows what DaliNira really uses, and can show a picture of
a tab when you hover over it.

## Faster startup

- Only the tab you were on loads when DaliNira opens. Your other tabs keep
  their title and icon and load when you select them, as in Chrome and
  Firefox.
- Sites on the "never sleep" list follow the same rule. Once you open them,
  they are never put to sleep.

## Tab previews

- **Tab preview images** (Settings > Performance) shows a small picture of
  the page in the card that appears when you hover over a tab. The New Tab
  page has one too.
- The picture is taken when you leave a tab and is refreshed when the page
  has changed. It is kept in memory only and removed when the tab closes.
- No picture is taken of Tor tabs or of DaliNira's own pages.
- Off until you switch it on.

## Memory

- Settings > Performance shows how much memory DaliNira uses: the window, and
  the pages, extensions and engine together.
- When the computer runs low on memory, the engine frees its caches.
- The sleep timer list shows the default for your memory mode, for example
  "Default (5 minutes)".
- System Monitor lists the engine as **dalinira-engine** instead of
  "firefox".

## Tabs

- The loading ring around a tab's icon lasts until the page has finished
  loading.
- The selected tab and the dark colours look closer to Chrome.

## Fixes

- In the "never sleep" list, site names were written twice and the remove
  button was cut off.
- Tabs on the "never sleep" list could be put back to sleep at startup.
