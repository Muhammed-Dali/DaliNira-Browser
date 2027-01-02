# Changelog

All notable release-facing changes to DaliNira Browser are documented here.

## [Unreleased]

## [9.1.8] - 2027-01-02

### Added

- Battery saver (Settings > Performance > Power and battery): Off, On battery or Always; off by default. While it saves, background tabs enter light sleep after 1 minute at the latest, the live spectrum bars and the live glass are drawn less often, and sites are not offered AV1 video on computers whose graphics card decodes VP9 but not AV1, so they send a format that the card decodes instead of the processor. Full sleep keeps its own time, tab sleep stays off if you turned it off, and Tor tabs are not changed. The card says whether it saves now or the computer is plugged in; on a laptop the choice can be changed only while it runs on battery. On computers without a battery it is called "Power saver" and offers Off and Always.
- "Center bass" style for the live spectrum bars: one bar in the middle shows the strongest bass, and higher frequencies run outwards the same way on both sides. It fills the visible width and is not in line with the sliders.
- Live spectrum bars in the media player for audio files, below the controls. With sound effects on they mirror the bars above the equalizer: the same sound after the effects, at the same moment, in the same colour. Without effects they follow the file itself. They are off by default: the bars button switches them on or off and chooses the style, center bass at first; the choice is remembered. They work only while the file plays and the tab is visible.
- Playlist in the Media Player: add several files or a whole folder (its audio and video files by name, without the folders in it) with the new "Open" button, or drop them on the page. Adding does not interrupt what plays. The see-through list opens at the top right below that button and can be closed: click an entry to play it, ✕ takes it out of the list and never deletes the file. Previous and next buttons, also in the desktop's media controls; the next entry starts by itself, and a file that cannot be opened is marked and skipped. Up to 500 files, songs and videos mixed. The list lives as long as its tab and is never saved.
- Media card on the New Tab page (Customize > Cards, off by default): shows what plays in your tabs with cover, title, artist, site and time, a progress bar you can drag, and buttons for previous, play or pause and next, like the media controls in the system tray. Previous and next work where the site offers them; on YouTube and YouTube Music also where only the player's own buttons do. Jumping or going to the next song keeps the music playing in its tab. Social networks (TikTok, Instagram, Facebook, X, Reddit and the like) are left out. A click on the title goes to the tab. With several sources (websites and the Media Player) the site name is a list to choose from; the source you choose or pause on the card stays there. With sound effects on, the live spectrum bars play above it in the style and colour of the equalizer's bars. The card's background is see-through at first; its settings have one slider for the background and one for the bars. Private windows and Tor tabs have no card and never appear in one, and nothing about what plays is saved.

### Changed

- The Media Player is one tab per window at `dalinira://media-player`: the menu, the shortcut, the address and "Open" in Downloads all use it, and changing the song no longer opens a tab.
- Songs in a video's container (M4A, or MP4 and WebM with only sound or a cover) open as songs, with their cover and the live bars, instead of as a video without a picture. MP4 and WebM files need the installed ffprobe for this.
- The reload button's icon has a larger, filled arrowhead that is easy to see.

- Less work in the background: a page that changed nothing is not drawn again for every one of its frame requests, tabs nobody sees are checked once a second instead of five times, and the password vault's lock timer runs only while the vault is open. The automatic lock works as before.

### Removed

- The wave style of the live spectrum bars. If it was your choice, the bars style is used instead.

### Fixed

- The whole window was drawn again at every screen refresh after the first page had loaded, even when nothing moved, because a hidden waiting animation never ended. This cost processor and graphics power all the time, most noticeably on battery.
- "Sleep this tab" now also works on a tab that plays music or video: the sound stops, and the tab leaves the media card. Before, nothing happened.
- "Also put tabs playing audio or video to sleep" (Settings > Performance, off by default) now really works for full sleep. Sites you never let sleep stay awake by the clock.
- Putting a tab to sleep by hand asks about unsaved changes only if the page objects or has typed text, not on every site that merely could, such as YouTube.
- KDE System Monitor lists DaliNira among the applications again, as one row with all its memory, when "Compress the memory of sleeping tabs" is on.

## [9.1.7] - 2026-12-30

### Added

- Close duplicate tabs (tab context menu): closes the tabs of the current workspace that show the same address as another tab in the same container, and keeps one of each. The menu shows how many will close. Pinned and split view tabs stay open (#64).
- Live spectrum bars above the 32-band equalizer (Sound effects page): they show the sound after the effects, in line with the sliders, as bars, LED blocks, a wave or a turbine mirrored around the middle, in five colours or a moving rainbow. On by default; they need the native PipeWire connection and work only while the equalizer is on screen.
- Equalizer favorites: press the star of any preset, and choose your favorites directly on the equalizer page. "+ Save my sound" keeps the current 32 bands as a favorite of your own, which can be renamed and deleted.

### Changed

- The equalizer Presets page is one list with filters (Favorites, All, Music, Headphones) and one search box. A click applies and saves a preset at once and can be undone. Each headphone is one row with a choice of who measured it. Headphone data is read in the background, so the page opens faster. Presets saved earlier keep working.

## [9.1.6] - 2026-12-26

### Added

- Compress the memory of sleeping tabs (Settings > Performance > Sleep timing, off by default): tabs in light sleep use less RAM and come back without reloading. It needs swap in RAM (zram), leaves private windows and Tor tabs alone, and takes effect after a restart.

### Changed

- Ctrl+T (the New tab shortcut) now adds the new tab without switching to it: you stay on the current page, and each press adds one more tab. The + button and menus still switch to the new tab.

### Fixed

- Wikipedia and other sites whose own script sets their switches now reach automatic full sleep. A choice the page made by itself no longer counts as unsaved input; your own choices and typed text still keep the tab awake.

## [9.1.5] - 2026-12-25

### Added

- Tab archive: tabs you have not used for a while can move out of the tab bar into an archive. DaliNira always asks first and closes a tab only once its archive entry is saved; without an answer nothing is archived. Pinned, grouped and split view tabs, tabs that play media, tabs with detected unsaved text, private windows and Tor tabs are left alone. Off by default (Settings > Performance > Tab archive).
- Tab archive page (main menu > Tab archive, or `dalinira://archive`): search by name, address and date, and open or delete tabs one by one or as a group. A tab opens in its own container and workspace.
- Switch workspaces by swiping: a two-finger sideways swipe over the side panel goes to the next or previous workspace, one per swipe. Off by default (Settings > Workspaces and containers).
- Full sleep time (Settings > Performance > Sleep timing): choose when unused tabs free their memory, or only when memory is low. Light sleep has its own time. The page also shows how many tabs are in light and full sleep, and what keeps the others awake.
- Square tab style (Settings > Appearance > tab styles): right-angled corners for the tabs at the top and in the side panel, also under the pointer.
- Media Player (main menu > Media Player; a keyboard shortcut can be assigned, none is by default): plays music and videos from this computer. Choose a file, drop one on the page, or pick from your downloads. Only files you choose yourself are opened, and only if their content really is audio or video; websites cannot open the player or see a file's path. Nothing is remembered about the files you open. DaliNira does not become the system's default player.
- Formats the engine cannot play (WMA, AIFF, AVI, WMV, FLV, MPEG, TS, 3GP, MKV and MOV with older codecs) are converted by the installed ffmpeg while they play, without waiting and without temporary files; seeking works. Where possible only the container is changed. Without ffmpeg the player says so and offers "Open in external application".
- Auto-hide top bar (Settings > Appearance, classic layout, off by default): on web pages the tabs, address bar and bookmarks bar hide together and the page uses the whole window. Rest the pointer on the window's top edge, or move it out of the window over that edge (to a system panel above it), and they slide down over the page without moving it; if the pointer does not come back they hide after about 1.5 seconds. They stay open while you type an address or a menu, prompt, extension window or find bar is open, and show briefly when you change tabs or the site changes.
- Simple mode (Settings > Features, also asked on the first start as "Full" or "Simple"; off by default): one switch turns off sound effects, media controls, the web app quick launcher, page translation, workspaces, tab tiling, tab preview images and notes, hides their toolbar buttons, shortens the main menu and leaves only the search box and shortcuts on New Tab. Tabs, bookmarks, history, downloads, uBlock Origin, privacy settings, Lang Password, tab sleeping and extensions stay as they are, and Tor tabs open from the main menu. Your own settings are never overwritten: turning it off brings them all back, also after a crash, and no tab, workspace, tile group or note is lost. A single feature can still be turned on by hand.
- Notes (Settings > Features > Notes, off by default): a small plain-text panel beside the page with notes for this site and general notes, opened from the main menu; a keyboard shortcut can be assigned. Notes save themselves and can be searched, deleted, restored and exported as a text file. They stay on this computer; websites and extensions cannot read them or tell that they exist. In private windows and Tor tabs nothing is saved, saved notes are not shown, and the panel says so.
- "Clear browsing data" can also delete the tab archive. Deleting a container also deletes its archived tabs and says how many.

### Changed

- Settings > Workspaces and containers: a clearer page with lists, colors and labelled buttons. Creating, renaming and deleting use the same windows here and in the side panel.

- Web pages wait at start-up until ad blocking is ready. If that takes longer than a moment, the page area says "Preparing ad blocking" and offers "Open without waiting". New Tab, Settings and the address bar do not wait, and a page never waits longer than 30 seconds.

### Fixed

- Downloaded music and videos play again. Since 9.1.3 the player stayed at 00:00 while sound effects were on: it waited for a message that no longer came. If effects are not ready within two seconds, the file now plays without them, and if playback does not start the player says why.
- A file you open in the player starts by itself, and "Open in external application" follows the player's look.
- New Tab customization panel: names and buttons no longer cover each other, as on the Shortcuts page. Buttons that do not fit go to the next line, on every page of the panel, in every language, in narrow windows and with large text.
- Tor mode no longer gives up on a slow network after a fixed 90 seconds. It waits as long as the download continues, starts again once by itself after a minute without any progress, and ends after five minutes at most. The downloaded relay lists are reused until the browser is closed, so switching Tor on again is faster; they are kept in memory only. If Tor cannot connect, the panel says so in plain words, with a "Try again" button and the technical reason below. Tor tabs still never connect directly.
- "Save as PDF" in the main menu has an icon.
- Auto-hide side tabs: the panel also opens when a fast pointer leaves the window over the panel's own edge. If the pointer does not come back, it hides after about 1.5 seconds.
- Bookmarks opened with Ctrl+click or the middle button (bookmarks bar, folders and side panel) now open in the background and keep the current tab selected, as on the New Tab page. Ctrl+Shift+click switches to the new tab and Shift+click opens a new window. A background tab shows the site's address until its title arrives, not "New Tab".
- The first page opened after installing DaliNira no longer loads before ad blocking works.
- Sound effects apply from the first moment of the next video. With the audio site list or a site's own audio profile, the start of each new video on YouTube played without effects.
- Several addresses given to DaliNira while it is closed all open now, not only the first.
- The mouse pointer over a page is no longer torn into stripes on Hyprland with NVIDIA graphics (not yet tried on a real device).
- After a restart, restored tabs that were not loaded yet are no longer shown as "The page is busy" under Settings > Performance. They are counted as not loaded yet, and are not asked to sleep.
- Sites never archived: an incomplete name such as "gmail", which matched no site, now shows a warning with the right address and can be corrected with one click.
- The appearance reset under Settings > Reset now also works when the Appearance page was not opened first.
- Large sites such as YouTube, GitHub, Reddit and Facebook now go to full sleep. A page that listens for closing is asked quietly, without a window; it stays awake if it objects or does not answer. Tabs with unsaved text, media, an open prompt and pinned tabs stay protected.
- A tab that cannot sleep is no longer asked every second: the wait grows, and starts over when you use the tab.
- Full sleep and the tab archive no longer miss unsent text in rich text editors, page components, code editors, embedded frames and forms that track their own changes.
- DaliNira no longer sometimes crashes at the very end of closing.
- The engine no longer crashes while DaliNira closes when it needs more than a few seconds to finish.
- Tabs opened after a fully slept tab no longer stay black.
- A tab duplicated, reopened in another container or reopened in another workspace's container while it is still loading opens its page instead of an empty New Tab.

## [9.1.4] - 2026-12-22

### Added

- Split view (tab tiling): up to four tabs side by side in one window. Tab menu: Tile, New tiled tab, Untile, Layout; Alt+T opens a new tiled tab; the Tiled tabs toolbar button shows the count. Inactive panes can sleep and wake on click. On by default (Settings > Features > Tab tiling).
- "Open link in split tab" in the link, bookmark, History and New Tab shortcut menus.
- Containers: each container has its own cookies and site data. "Open in another container" (tab menu), "Open link in container" (link menu), and a manager under Settings > Workspaces and containers.
- Workspaces: separate spaces for tabs, each with its own container, pinned tabs and folders; Alt+Page Down / Alt+Page Up to switch, "Move to workspace" in the tab and group menus. Off by default (Settings > Features).
- PDF viewer (Gecko's pdf.js, PDF scripts and XFA forms off): search, print and save PDFs. Settings > Site Settings and Permissions > PDF documents chooses between opening and downloading. Site print buttons and Ctrl+P open the print dialog.
- Side panel compact mode: the page reaches the window top in side layouts; the window buttons appear when the pointer reaches the top edge.
- Side panel pinned grid (saved sites and pinned tabs as icons) and tab groups as folders.
- Side panel icon strip: tab icons stay visible while the auto-hidden panel is closed (Settings > Appearance; off by default).
- Translucent side panel with live page glass: the page behind the panel shows through, blurred, with adjustable opacity and blur; the window-button strip follows it (Settings > Appearance; off by default).
- "Show bookmarks in the side panel" (Settings > Appearance; off by default).
- Classic layout compact top bar: address bar and tabs on one row with a draggable divider (Settings > Appearance; off by default).
- Sound effects whitelist mode: effects run only on the sites in your lists (Sound effects > Site profiles; off by default).
- Settings > Features: a "DaliNira features" card with an on/off switch for ten features.
- Native MPRIS media controls with artwork and seeking (Settings > Features > Media controls).
- Web app hub: all web app windows share one taskbar launcher, which reopens the last app. Quick launcher: stay on top, copy link, open in browser, find in page.
- 13 DaliNira New Tab wallpapers.
- docs/FEATURES.md lists every feature and what to turn on after installing; the README links to it.

### Changed

- Less memory: New Tab pages share one content process, a smaller back/forward cache, fewer cached page frames, the Mesa EGL vendor is preferred for the interface on hybrid-GPU systems, and the side panel wallpaper is decoded at its shown size.
- Settings > Appearance has Classic, Left and Right layout cards; the Auto-hide side tabs box decides whether the panel hides.
- Adult content protection is off by default on new installs; existing profiles keep their setting.
- The quick launcher arc takes pointer input, so the page under it no longer reacts.

### Fixed

- YouTube showed a pre-roll ad on a fresh watch-page load: webNavigation listeners never fired, so uBlock Origin's site scriptlets were not registered.
- The New Tab right-click menu items did nothing.
- With the floating side panel, duplicating a tab could leave the page black.
- Pinning a tab already in its place did not refresh the side panel.
- In split view, the side panel flipped open and closed over a tiled New Tab.

## [9.1.3] - 2026-12-16

### Security

- Gecko engine updated from Firefox ESR 153.7.0 to 153.9.0. This brings the security fixes of MFSA 2026-133 (ESR 153.8) and MFSA 2026-138 (ESR 153.9, high). The runtime is built with the same pinned Debian 12 builder and DaliNira patch as before.

### Added

- Camera for sites (video calls, live streams). A new camera and microphone prompt can show a preview of your camera and a microphone level bar. In it you choose the device and how long to remember your decision: until the site is closed, 24 hours, 1 week or always.
- Address bar permission chip: it asks "Use microphone?" or "Use camera?", then shows "Using microphone" or "Using camera" while a site uses them, on every desktop. A red mark on the tab shows a site using the microphone.
- The site controls bubble has Microphone and Camera rows: switch, status (Always allowed, This time only, Blocked), Reset permission, and a page with a level bar and device choice. Turning the switch off stops the capture at once.
- Microphone noise suppression (RNNoise) for meetings, with input and output meters and a 10-second Try button (Sound effects > Microphone; off by default).
- Spatial Audio sound effect: Headphones (speakers in front), Wide speakers and 8D / Rotating sound (off by default).
- Opt-in DRM playback with Google Widevine (Settings > Privacy & Security > DRM & Protected Content). Off by default. Widevine is downloaded from Google only when you turn it on. Each site must be allowed. Never in Tor tabs.

### Changed

- Pages open faster: Service Worker navigation preload is no longer cancelled (YouTube video start about 1.6 s instead of about 3 s), and a spare content process is kept ready for new sites.
- The pointer over pages keeps your desktop's cursor theme and size and follows changes made while DaliNira is open.
- Smoother scrolling on native Wayland: page frames are shown as soon as the engine draws them.
- The Reverb effect is a real room reverb instead of a single echo.
- In Settings, sites are added to permission and cookie exception lists in place, with an address field, instead of a dialog.

### Fixed

- Native sound effects: sound came back about half a second after PipeWire restarted, instead of staying silent until a reload.
- Native sound effects: Quiet Listening follows the page volume. A volume saved by another app is no longer applied to DaliNira's effect stream at startup.
- On first start, a restored YouTube tab could show ads until it was reloaded.
- Leaving page fullscreen (for example a YouTube video) no longer shrinks a maximized window on KDE Plasma (Wayland).
- Arch packages depend on libpipewire.

## [9.1.2] - 2026-12-10

### Changed

- Native Wayland: pages are drawn by the graphics card (Intel and AMD, through Mesa) when it can be used, and by the processor otherwise. `DALINIRA_NATIVE_WAYLAND_GPU=0` keeps the processor path.
- Native Wayland: dragging a tab out of a window, or a window by its only tab, moves the window with the pointer; dropping it on a tab strip makes it a tab again (needs a compositor with xdg-toplevel-drag, e.g. KDE Plasma 6.1 or later).

### Fixed

- Mouse wheel and touchpad scrolling was uneven on native Wayland: small wheel steps were lost.
- A tab you came back to could stay frozen until reloaded on native Wayland.
- The tab search button in a window made by dragging a tab out showed a box of squares instead of its arrow.
- Dragging a tab across DaliNira windows on native Wayland showed a forbidden cursor instead of the move/hand cursor.

## [9.1.1] - 2026-12-10

### Added

- Tab preview images: a picture of the page in the tab hover card, New Tab included (Settings > Performance, off by default; memory only, never for Tor tabs or DaliNira pages).
- DaliNira's memory use in Settings > Performance (window, and pages, extensions and engine).
- The engine frees its caches when the computer runs low on memory.

### Changed

- Startup loads only the tab you were on; other tabs load when selected.
- System Monitor lists the engine process as dalinira-engine.
- The sleep timer list shows the memory mode's default, e.g. "Default (5 minutes)".
- The tab loading ring lasts until the page has loaded; the selected tab and dark colours follow Chrome more closely.

### Fixed

- Never-sleep list: site names written twice and a cut-off remove button.
- Never-sleep tabs could be put back to sleep at startup.

## [9.1.0] - 2026-12-08

### Added

- Web sound effects: 6-band Parametric EQ, Crossfeed, Exciter, Dialogue Clarity, Volume Levelling, Night Mode and Quiet Listening (bass and treble follow the page volume). All are off by default.
- Per-site sound profiles (general, music, film, speech, off), with your own sites and their icons from the local cache.
- Icons on the buttons that set several dials at once.

### Changed

- Compressor and Limiter meters are green segments; Reset buttons are no longer red.
- Levelling, Night Mode and Quiet Listening sit side by side; switches show a focus ring only for keyboard use.

### Fixed

- The stereo stage no longer drops the right channel of mono sound or the centre of surround sound.
- The leave-page prompt on closing and quitting is translated.
- The AutoEq presets ship with their MIT licence text.

## [9.0.2] - 2026-12-07

### Changed

- Find in Page is in the menu (and Ctrl+F) only; its toolbar button is removed. The find bar opens below the toolbar.
- Development builds use the reviewed release Gecko runtime when none is configured or the configured one is missing (`scripts/fetch-gecko-runtime.sh`, `packaging/gecko-runtime.pin`).

### Fixed

- Native Wayland in the installed packages: the published Gecko runtime lacked the Wayland frame seal, so pages and the New Tab page were blank, low resolution or unresponsive on Wayland. The frame-seal patch is now part of the reproducible Gecko build recipe and the runtime is rebuilt with it; a runtime without it makes DaliNira use the X11 transport (XWayland) instead of showing blank pages.
- Page translation: translating again after in-page navigation no longer shows the same language on both sides; the original text is restored and used for language detection, and fragment-only URL changes keep a translation.

## [9.0.1] - 2026-12-06

### Added

- Extensions manager (`dalinira://extensions`): install signed extensions from addons.mozilla.org or from an `.xpi` file, enable, disable, remove, open options, check for updates and choose automatic updates. Extensions run in the Gecko host; a tested list (uBlock Origin, ClearURLs, Dark Reader, Decentraleyes, Privacy Badger, SponsorBlock, Simple Translate, Violentmonkey) is allowed by default, all Mozilla-signed extensions optionally. No extensions in Tor tabs.
- Extensions toolbar: a puzzle panel with every extension, pinned extension buttons, extension context menus, sidebars, page actions and keyboard commands.
- Firefox themes: signed themes from addons.mozilla.org or a file colour the tab strip, toolbar and address bar and paint their background images behind them, animated (APNG, GIF, WebP) ones included. Choosing a DaliNira theme switches a Firefox theme off.

### Changed

- First-run setup asks before making DaliNira the default browser (an unticked option).
- New profiles start with uBlock Origin's default filter lists.

### Fixed

- Arch binary packages (`dalinira-bin`, pacman repository `dalinira`) are built from the Arch source recipe with the native Wayland transport (`dalinira-browser-<version>-arch-x86_64.tar.zst`); in 9.0.0 they repacked the Debian 12 archive, which has no native Wayland, so Tor tabs could not start. The Arch build now requires the transport and the package checks fail without it.
- Lang Password: login forms with hidden decoy fields (GitHub) are detected; the key appears on field click, not on page load; no fill offer without a saved login or when already signed in; save prompt only after submit; masked account names; the inline key unlocks and fills in one step; specific unlock error messages.
- Tor popup: fixed size while connecting; shows why Tor is unavailable on X11/XWayland instead of silently switching off.
- Smart Quick Access overlays are smooth and translucent on X11/XWayland.
- Custom search engines show their site icon in the address bar suggestions.

### Changed

- Lang Password vault backups use the binary, encrypted `.dlvault` format (AES-256-GCM, scrypt, padded) with its own MIME type and file icon; old backups still import. New backup, import and re-authentication dialogs.
- Lang Password auto-lock defaults to 60 seconds, adjustable up to 3 minutes.
- When Tor reaches 100%, one Tor tab opens automatically; Tor tabs use the tab accent line in Tor colour.
- Settings show search engine icons and fetch the icon of an added engine.

## [9.0.0] - 2026-12-03

### Changed

- Mozilla Gecko is DaliNira's only engine. It runs in a dedicated, sandboxed Gecko host; the Chromium (QtWebEngine) and WebKitGTK engines, the private WebKitGTK runtime and their packaging were removed.
- Native Wayland presentation through DaliNira's nested Wayland compositor is used on Wayland sessions, with the X11 transport as fallback (`DALINIRA_NATIVE_WAYLAND=0`). An optional dmabuf GPU presentation path is available at build time (`-DDALINIRA_NATIVE_WAYLAND_GPU=ON`).

### Added

- Installable web apps: install a site with a web app manifest from the address bar; it opens in its own window with its own launcher, name and icon in the taskbar (Wayland app ID, X11 window class).
- Smart Quick Access for web app windows: a curved, animated shortcut ring on the window edge with platform shortcuts, single-window platform switching, media-aware pausing, downloads, Pulse, live sound effects and settings, opened as in-window panels over the playing page.
- Tor tabs: a bundled C Tor client and a separate, jailed Gecko host and profile per Tor session, with New Identity. Tor tabs do not provide Tor Browser-equivalent anonymity.
- uBlock Origin 1.76.4 bundled with the Gecko host for ad and tracker blocking; Gecko's Enhanced Tracking Protection runs in Strict mode by default.

### Removed

- The native DaliNira filter engine (`dalinira://blocker`) and its bundled rulesets; blocking is provided by uBlock Origin and Gecko's tracking protection.
- Lang Password recovery key for a forgotten master password.
- Bundled standard fonts (Noto, Liberation) for consistent page rendering.

### Fixed

- The Gecko "Leave page?" dialog's buttons are localized.
- Going back on a same-document navigation (for example from a YouTube video page to its home feed) no longer leaves a native Wayland page frozen.
- Native overlays (side panel, Quick Access) stay above the Gecko page on native Wayland.

## [8.0.2] - 2026-10-13

### Fixed

- Installed packages: DaliNira is started through the `/usr/bin/dalinira-browser` symbolic link and looked for its own files (WebKit web-process extension, browser policy, blocker lists, EQ presets, translations, New Tab assets) in `/usr/bin`. On WebKit this left the tab hover card at "Memory usage: measuring…" and turned off network-level blocking and the Web Audio output tuning. DaliNira now resolves its executable's real directory (`/proc/self/exe`).
- Chromium engine: Google sign-in rejected DaliNira ("This browser or app may not be secure") because its User-Agent claims Chrome without the `QtWebEngine` token. `accounts.google.com` now gets the engine's own User-Agent; other sites keep the shortened one.
- Pacman repository workflow: the release commit's CI run is polled once a minute instead of every few seconds, which exhausted the GitHub API rate limit.

## [8.0.1] - 2026-10-12

8.0.1 is the first published release of the 8.0 series. The v8.0.0 tag was
created, but its release build failed before anything was published; 8.0.1
contains all of 8.0.0 below plus these fixes.

### Fixed

- Debian 12 and Ubuntu 24.04 (Qt 6.4) build again: Qt 6.8-only client-hints code is version-guarded and `QTimeZone::UTC` became `QTimeZone::utc()`; CMake accepts FindSQLite3's pre-4.1 target name (`SQLite::SQLite3`).
- Fedora: the private WebKitGTK runtime check asked `dladdr()` for a function address, which in a non-PIE executable names the browser itself, so the WebKit engine was disabled although the private libraries were loaded. The check now asks the dynamic loader (`dlopen(RTLD_NOLOAD)` + `dlinfo`).
- The launcher of Chromium's helper processes no longer links WebKitGTK, X11, libpsl and libsecret; without `--as-needed` (Fedora) these were unresolvable NEEDED entries.
- Private WebKitGTK runtime build: the generated `WebKitDirectoryInputStreamData.h` is built before the parallel build (WebKitGTK 2.54.1 does not order it before its use in WebKitNetworkProcess), and the DT_RPATH check no longer fails at random under `pipefail`.
- Release packaging: Debian 12 builds the runtime with clang-18 (clang-16 rejects WebKitGTK 2.54's ANGLE), the runtime and native package jobs install gettext and libavif, Arch CI jobs build without a `-debug` split package, the Arch source job installs git before checkout, and fresh-install tests keep `/usr/share/doc` so the license files are checked.
- Tests: the popup-blocking integration test waits for its own opener page, and the hover-card test accepts a shortened title with the full title in its tooltip.

## [8.0.0] - 2026-10-11 (tagged, not published)

### Added

- **Dual-engine architecture**: Chromium (Qt WebEngine) and WebKitGTK behind a shared `EngineView`/`EngineBackend` abstraction, selectable in onboarding and Settings → System, with a separate tab/session workspace per engine.
- **Onboarding**: language, engine, layout and theme, search engine and privacy options, and browser data import.
- **Layouts**: vertical tabs on the left or right and a floating sidebar, alongside the classic tab strip.
- **Auto-hiding side tabs**: visible on New Tab, hidden on websites, revealed by hovering the window edge, with a pin toggle (Settings → Appearance → Auto-hide side tabs); left, right and floating layouts; navigation controls and the main menu move into the panel; a background-aware glass look beside New Tab; event-driven pointer tracking on WebKitGTK; parity-tested on both engines.
- **Keyboard Shortcuts** (Settings → Keyboard Shortcuts): customizable bindings with conflict detection and reassignment, reset one or reset all, live updates in every window, reserved text-editing keys, DaliNira's own key names (e.g. Ctrl+⇧+Y), and the same behavior on Chromium and WebKitGTK.
- **Private WebKitGTK runtime**: the WebKit engine runs on DaliNira's own build of WebKitGTK 2.54.1 under `/usr/lib/dalinira-browser/webkit/`, with a fix for an `AcceleratedSurface` web-process crash (unpatched 3/40 window lifetimes crashed; patched 0/500, packaged runtime 0/500). License texts, the patch and a source notice are installed; the corresponding source is published with the release.
- **Native window movement**: dragging by the tab strip or title area uses the window manager's move, so KDE Plasma snaps, tiles and maximizes DaliNira like other windows; new windows open at a screen-based size, centered.
- **Unified developer build**: `./scripts/build-dalinira.sh` checks or builds the private runtime (first run: pinned download, SHA-256 check, patch, at most 3 jobs) and then builds the dual-engine application.
- **Tab sleeping**: two-stage light/full sleep, unsaved-input protection, a sleeping-tab indicator, Wake actions, and per-tab memory in the hover card where it can be measured exactly.
- **Privacy**: Global Privacy Control, HTTPS by default with a one-time fallback, link debouncing (`$urlskip`), fingerprinting noise, WebKitGTK third-party cookie blocking with ITP, and Chromium cache/connection partitioning.
- **Find in page**: redesigned find bar, toolbar button, Ctrl+G / Ctrl+Shift+G.
- **Shortcut row**: drag-and-drop reordering of Quick Access shortcuts.
- **Feedback**: Settings → About links to the GitHub bug-report and feature-request forms, plus a **Send Email** action that opens a reviewable draft in the user's mail application (version and engine only); no browsing data is attached.
- French interface translation; live language switching for all four interface languages (English, Turkish, Arabic, French).
- Engine-parity, onboarding, window-platform, and feedback-link regression suites; a localization audit; a GUI test safety runner.
- Packaging and CI jobs that build and fresh-install the portable archive and the `.deb`, `.rpm` and Arch packages.

### Known issues

- Builds against Qt older than 6.8 (Debian 12 and Ubuntu 24.04 `.deb`, the portable archive and the Arch binary packages that repackage it) have no Secure DNS setting, no saved-site-permissions list, keep the OS version in client hints and detect light/dark only through the palette. The Fedora `.rpm` and the Arch source package have all features.
- WebKitGTK 2.54.1 (upstream): when the `<video>` element itself is made fullscreen (native video controls, or `requestFullscreen()` on the video), playback stops advancing until fullscreen ends. Container fullscreen, as on YouTube, windowed playback and the Chromium engine are not affected.

### Changed

- The DaliNira blocker runs natively in both engines. Tracking parameters are now stripped in a single pass using an extended built-in list.
- The page-translation popup no longer blocks the page.
- Refined New Tab page, tab strip, toolbar icons, context menus, and settings pages.

### Fixed

- WebKitGTK X11 error handling, keyboard focus handover, and stacking of native overlays.
- Clean shutdown of retained WebKitGTK web processes such as service workers.
- Windows opened for links, popups and detached tabs are released on close, together with their WebKit tabs and web processes.
- Ad-blocking scripts on page-initiated cross-site navigations in Chromium.
- New Tab page no longer scrolls.
- Settings → About names the engine actually running (WebKitGTK and its version under WebKit) and shows the product name correctly.
- The WebKit New Tab page uses the profile's search engine, as the address bar does.
- Translation target and preferred languages default to the interface language instead of Turkish.
- Onboarding icons load from the application resources on every installation.
- The tab-sleep timing row in Settings → Performance no longer squeezes its label.

## [7.2.1] - 2026-09-23

### Fixed

- **TikTok Media Page URL Resolver**: Improved candidate extraction to reliably handle modern DOM layouts, photo slideshows (`/photo/`), video ID patterns, rehydration data payloads, and explicit media anchors.
- **Platform Feed URL Protection**: Added `isGenericPlatformFeedUrl` checks across the browser UI and download manager to prevent generic home/feed pages (e.g. `tiktok.com`, `tiktok.com/foryou`, `tiktok.com/explore`) from incorrectly triggering single-media download suggestions and auto-analysis.
- **Adult Content Protection**: Fixed false-positive adult content classifications on download manager requests and non-navigation file transfers.
- **Search Suggestions / New Tab**: Corrected search suggestion queries and New Tab omnibox search handling for smooth suggestion navigation.

### Added

- Added automated regression tests for modern TikTok media extraction, slideshow resolution, and generic platform feed URL detection across the native download infrastructure.

## [7.2.0] - 2026-09-21

### Added

- Added the **DaliNira Bağlantılı** tab style with a connected active-tab accent, made it the default for new profiles, and exposed persistent tab-style selection in Settings.
- Added Linux Secret Service-backed device keyring integration for stronger local credential-vault protection and migration coverage.
- Added focused contributor, architecture, build, testing, debugging, security, and issue-reporting documentation.

### Changed

- Refined tab geometry, drag/layout behavior, loading indicators, toolbar icons, keyboard shortcuts, and Reload/Stop state transitions for clearer navigation feedback.
- Expanded New Tab customization with separate download/protection card controls, counter scopes, improved search-history suggestions, and persistent custom backgrounds synchronized across open New Tab pages.
- Improved page translation provider handling, dynamic-content translation, translated-content restoration, target-language selection, and protected translation-secret storage.
- Refined settings, downloads, local media playback, audio effects, and Pulse song-recognition behavior.
- Split large browser-window and settings implementations into smaller subsystem-focused modules to make maintenance and review easier.

### Fixed

- Fixed custom New Tab background upload, preview, immediate application, replacement, removal, restart persistence, and safe PNG/JPEG/WebP validation without exposing unrestricted local-file access.
- Prevented DaliNira Blocker from breaking normal YouTube playback by narrowing ad-stream matching and suppressing destabilizing YouTube procedural/scriptlet behavior.
- Hardened credential autofill, save prompts, vault migration, origin validation, private-profile isolation, and sensitive-memory cleanup.
- Corrected blocker accounting and ruleset updates, session restoration, translation lifecycle handling, and several asynchronous WebEngine lifetime paths.
- Expanded deterministic regression coverage across passwords, translation, blocker, media, audio, tabs, performance settings, omnibox, and internal pages.

## [7.1.2] - 2026-09-13

### Added

- Added internal media player support (`dalinira://player`) and local media routing for downloaded audio and video files.
- Enabled DALI Web Audio DSP processing and equalizer effects for internal playback of downloaded media.
- Added launcher wrapper and taskbar icon grouping integration via `StartupWMClass=DaliNiraBrowser` and default browser prompt handling.

### Fixed

- Resolved download manager progress delta and status reporting for streaming downloads.
- Improved persistence of download jobs, thumbnails, and origin metadata.

## [7.1.1] - 2026-09-13

### Fixed

- Corrected New Tab asset discovery for installed Linux packages whose executable lives under `/usr/lib/dalinira-browser` while runtime assets live under `/usr/share/dalinira-browser`.
- Added embedded fallbacks for the New Tab logo, background, search-engine artwork, and interface icons so a missing external asset can no longer produce broken-image placeholders.
- Added installed, portable, and build-tree asset-layout regression coverage.

## [7.1.0] - 2026-09-13

### Changed

- Set DuckDuckGo as default search engine and enhanced the New Tab experience with custom search history, quick engine switching, and privacy metrics.
- Hardened password autofill and New Tab integration test suites for high reliability across Linux CI distributions (Ubuntu, Debian, Fedora, Arch Linux).

## [7.0.1] - 2026-09-11

### Fixed

- Removed a late-callback lifetime hazard from the Qt WebEngine JavaScript test
  helper and made JavaScript polling honor one bounded deadline.
- Made the new-tab suggestion selection retry path tolerate transient renderer
  timing without bypassing its final correctness assertions.
- Made the changed-resource download resume regression deterministic while
  preserving strict checks for progress, pause/resume state transitions,
  notifications, and byte-for-byte replacement content.

## [7.0.0] - 2026-09-11

### Added

- **GeneralDownloadManager Engine**: High-performance adaptive multi-connection segmented download pipeline with 1 → 2 → 4 → 8 parallel streams, dynamic work stealing, chunk pre-allocation, pause/resume/cancel/part-level retry, and 429 throttling backoff.
- **Download Management UI**: Dedicated toolbar download popup (`DownloadToolbarUI`) with live speed metering and an updated internal downloads page (`dalinira://downloads`).
- **Smart Omnibox Navigation**: Composite navigation ranking aggregating history, bookmarks, and frequent sites with domain normalizer and real-time search suggestions (DuckDuckGo, Google, Brave, Bing).
- **Granular Site Permissions**: `SiteControlsBubble` and `SitePermissionPromptBubble` providing per-origin toggles for Camera, Microphone, Geolocation, Notifications, Popups, Insecure Content, and JavaScript optimization.
- **Encrypted Local Credential Vault**: Zero-cloud password management with AES-256-GCM encryption, PBKDF2-HMAC-SHA256 key derivation, in-page autofill controller, save bubbles, and vault unlock dialogs.
- **Hardware-Accelerated WebEngine**: Zero-copy video decoding pipelines, early GPU runtime flags, subprocess memory policy, tab memory hover cards, and tab memory pressure monitor.
- **AutoEQ Presets Integration**: Bundled 1,757 calibrated AutoEQ headphone correction profiles for audiophile hardware in `browser/resources/eq-presets/autoeq` and CMake install rules.
- **CMake & Packaging Integration**: Complete `GNUInstallDirs` support, unified `.desktop` specification, full hicolor icon resolution suite (16px to 1024px), and updated PKGBUILDs for Arch Linux and AUR.
- **DaliNira Listen**: PipeWire/PulseAudio discovery, ffmpeg-backed 16 kHz mono capture, live input levels, persistent settings, dedicated `dalinira://listen` pages, and single-instance tab integration.
- **Media Downloader**: yt-dlp analysis, metadata and thumbnails, selectable audio/video formats, adaptive-stream merging, conversion, embedded metadata and cover art, subtitles, ranges, playlists, queues, retry, cancellation, history, and export.
- **Desktop Tab Architecture**: Detach/attach, cross-window drag sessions, groups, search, animations, hover cards, audible/fullscreen state, memory-pressure handling, and lifecycle-safe restore.
- **Languages & Translation**: Centralized English, Turkish, and Arabic catalogs, runtime switching, system-locale detection, persistent preferences, RTL/LTR metadata, preferred-language ordering, spell check, custom dictionary, and page translation providers.
- **Official Website**: Security-first static English, Turkish, and Arabic site with responsive RTL support, real product screenshots, local-only assets, CSP/security headers, SEO, and no tracking.

### Changed

- Updated version metadata to 7.0.0 across CMake, application runtime, package manifests, and Arch/AUR packaging.
- Enhanced resource search paths to reliably locate AutoEQ presets and AdBlock rulesets in portable, build, and system-installed `/usr/share/dalinira-browser/` environments.
- Enforced strict assertions (`-UNDEBUG`) across all automated test suites.
- Expanded the verified suite to 29 CTest targets covering blocker accounting, song finding, downloads, permissions, omnibox behavior, translation, i18n, tab lifecycle, performance, credentials, and security.

### Fixed

- Made blocker hit statistics tab-scoped and thread-safe, prevented duplicate cosmetic counts, preserved SPA counters, corrected subdomain and initiator handling, and cleaned state on tab close.
- Corrected cosmetic blocking totals shown in browser UI and expanded Facebook, Reels, article, and sponsored-content filtering.
- Preserved the Qt 6.4 build baseline by guarding newer WebEngine and color-scheme APIs and fixing complete-type and permission-bubble declarations.

## [6.1.2] - 2026-08-24

### Changed

- Displays the installed application name as `DaliNira` in desktop launchers.
- Installs the verified DaliNira bee-shield icon under the `dalinira` icon identity.
- Standardized package manifests for Arch Linux, AUR, and the pacman repository.

## [6.0.1] - 2026-08-24

### Changed

- Clarified that DaliNira Blocker is DaliNira Browser's built-in advertising and
  tracker protection engine, while third-party filter and ruleset resources
  retain separate attribution in `NOTICE.txt`.
- Added the Qt image-format runtime dependency required for bundled WebP
  handling in Arch Linux packages.
- Stabilized GitHub CI and release builds with an Xvfb-backed Qt test
  environment and explicit release re-run support.

### Fixed

- Corrected release automation and Arch package metadata discovered during the
  6.0.0 publication verification.

## [6.0.0] - 2026-08-24

### Changed

- Rebuilt DaliNira as a native Qt 6 and C++20 desktop browser.
- Reorganized the browser into modular core, tabs, settings, audio, blocker,
  password, Pulse, sidebar, and session components.
- Migrated the Linux desktop integration and Arch packaging to the
  `dalinira-browser` executable and product identity.

### Added

- DaliNira Blocker with local request filtering, cosmetic filtering, rule-set
  controls, per-site controls, and inspection tools.
- DaliNira Pulse music recognition using system audio or microphone capture.
- An encrypted local credential vault and password-management interface.
- Custom new-tab, audio effects, 32-band equalizer presets, tab workspaces,
  and redesigned browser settings.

### Migration note

DaliNira Browser 6.0.0 is a major architectural transition from
DaliNira-WebMedia 5.5.2. Existing user-data migration is not guaranteed.
