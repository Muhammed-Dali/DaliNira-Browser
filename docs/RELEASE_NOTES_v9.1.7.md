# DaliNira Browser 9.1.7

Released on 30 December 2026.

## What is DaliNira?

DaliNira is an independent desktop browser for Linux. Pages are drawn by Mozilla Gecko, the engine behind Firefox, inside a native Qt interface written in C++. There is no account and no built-in telemetry: your data stays in your profile on your computer.

- **Privacy and security:** uBlock Origin is built in, and Gecko's Enhanced Tracking Protection runs in Strict mode by default. The engine runs in its own sandboxed process. Tor tabs are isolated and use a bundled Tor. Lang Password keeps your passwords in a local vault, with a recovery key.
- **Performance and memory:** tabs you are not using go to sleep and give their memory back. Sites you choose can stay awake.
- **Sound:** effects for web audio and video, with a sound profile for each site. All effects are off until you switch them on.
- **Desktop:** native Wayland with an X11 fallback, in English, French, Turkish and Arabic.

## What is new in 9.1.7

DaliNira Browser 9.1.7 can close duplicate tabs, shows live spectrum bars above the 32-band equalizer, and puts all equalizer presets in one list.

Sound effects are off until you turn them on. The [feature list](https://github.com/Muhammed-Dali/DaliNira-Browser/blob/main/docs/FEATURES.md) shows every feature and tells you what to turn on after installing.

The Gecko engine stays on Firefox ESR 153.9.0.

## Close duplicate tabs

- Right-click a tab and choose **Close duplicate tabs**. The menu shows how many tabs will close ([#64](https://github.com/Muhammed-Dali/DaliNira-Browser/issues/64)).
- It closes tabs of the current workspace that show the same address in the same container, and keeps one of each.
- Pinned tabs and split view tabs stay open.

## Live spectrum bars

- Bars above the 32-band equalizer move with the sound, in line with the sliders. They show the sound after the effects.
- Choose bars, LED blocks, a wave or a turbine, in five colours or a moving rainbow.
- They are on by default and can be switched off with one button.
- **They need the native PipeWire connection**, and they work only while the equalizer is on screen.

## Equalizer presets

- All presets are in one list, with one search box and filters: Favorites, All, Music and Headphones.
- One click applies and saves a preset. **Undo** brings back the sound you had before.
- Press the star of a preset to make it a favorite. You can also choose your favorites directly on the equalizer page.
- **+ Save my sound** keeps the current 32 bands as a favorite of your own. You can rename and delete it.
- Each headphone is one row, with a choice of who measured it.
- Headphone data is read in the background, so the page opens faster.
- Presets you saved earlier keep working.
