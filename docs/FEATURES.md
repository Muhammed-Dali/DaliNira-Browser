# DaliNira Browser features

This page lists everything DaliNira can do and tells you which features you
have to turn on yourself after installing it. Many features are **off by
default**: DaliNira starts as a plain, quiet browser, and you choose what to
add.

All settings are on one page: open **Settings** from the main menu or go to
`dalinira://settings`. **Settings → Features** has an on/off switch for each
major DaliNira feature, so it is the quickest place to start.

- [First start: what to turn on](#first-start-what-to-turn-on)
- [Simple mode](#simple-mode)
- [Tabs, layouts and windows](#tabs-layouts-and-windows)
- [Split view (tab tiling)](#split-view-tab-tiling)
- [Workspaces and containers](#workspaces-and-containers)
- [Tab archive](#tab-archive)
- [Sound effects and audio](#sound-effects-and-audio)
- [Microphone, camera and calls](#microphone-camera-and-calls)
- [Privacy and security](#privacy-and-security)
- [Lang Password](#lang-password)
- [Tor tabs](#tor-tabs)
- [Web apps and Smart Quick Access](#web-apps-and-smart-quick-access)
- [Downloads, PDF and page tools](#downloads-pdf-and-page-tools)
- [Performance and memory](#performance-and-memory)
- [Extensions and themes](#extensions-and-themes)
- [Languages and settings](#languages-and-settings)

## First start: what to turn on

The welcome screen asks for your language, layout, theme, search engine and
privacy choices, and offers to import data from another browser. It also asks
whether you want the full browser or [simple mode](#simple-mode). After that,
these features are still off. Turn on the ones you want:

| Feature | Default | Where to turn it on |
| --- | --- | --- |
| Sound effects (equalizer and effects) | Off | **Settings → Features → Sound effects**, or the switch on the Sound effects page (`dalinira://audio-effects`) |
| Microphone noise reduction | Off | **Settings → Features → Microphone noise reduction**, or Sound effects → Microphone |
| Spatial audio | Off | Sound effects → Spatial audio |
| Workspaces | Off | **Settings → Features → Workspaces** |
| Simple mode | Off | **Settings → Features → Simple mode** |
| Notes | Off | **Settings → Features → Notes** |
| Tab archive | Off | **Settings → Performance → Tab archive → Archive unused tabs** |
| Compress the memory of sleeping tabs | Off | **Settings → Performance → Sleep timing** (needs zram; takes effect after a restart) |
| Battery saver | Off | **Settings → Performance → Power and battery** |
| Tab preview images | Off | **Settings → Features → Tab preview images**, or **Settings → Performance** |
| Translucent side panel | Off | **Settings → Appearance → Translucent side panel** (side layouts) |
| Icons while the side panel is hidden | Off | **Settings → Appearance → Show icons while hidden (narrow strip)** (needs **Auto-hide side tabs**) |
| Bookmarks in the side panel | Off | **Settings → Appearance → Show bookmarks in the side panel** |
| Auto-hide top bar (classic layout) | Off | **Settings → Appearance → Auto-hide top bar** |
| Compact top bar (classic layout) | Off | **Settings → Appearance → Show address bar and tabs on the same row (Compact mode)** |
| DRM / protected video (Widevine) | Off | **Settings → Privacy and security → DRM & Protected Content** |
| HTTPS-Only Mode | Off | **Settings → Privacy and security** |
| Secure DNS (DNS over HTTPS) | System default | **Settings → Privacy and security → Secure DNS mode** |
| Strict fingerprinting resistance | Off | **Settings → Privacy and security** |
| Adult content protection | Off | **Settings → Privacy and security → Adult Content Protection** |
| Lang Password vault | Not set up | Open `dalinira://passwords` and create a master password |

These are **on** from the start, and each one can be turned off:

| Feature | Where to turn it off |
| --- | --- |
| uBlock Origin ad and tracker blocking | Its toolbar button (turn it off for one site) |
| Enhanced Tracking Protection (Strict) | **Settings → Privacy and security → Enhanced Tracking Protection** |
| Tab sleeping | **Settings → Features → Tab sleeping**, or **Settings → Performance** |
| Split view (tab tiling) | **Settings → Features → Tab tiling** |
| Desktop media controls (MPRIS) | **Settings → Features → Media controls** |
| Web app quick launcher | **Settings → Features → Web app quick launcher** |
| Password autofill (after the vault is set up) | **Settings → Features → Password autofill** |
| PDF viewer | **Settings → Site Settings and Permissions → PDF documents** |

## Simple mode

One switch for people who only want a browser. It is **off by default**: turn
it on under **Settings → Features → Simple mode**, or choose **Simple** during
the first start.

- **Turned off by it:** sound effects, microphone noise reduction, desktop media
  controls, the web app quick launcher, page translation, workspaces, tab
  tiling, tab preview images and notes. Their toolbar buttons are hidden, the
  main menu shows only the basic rows, and New Tab shows only the search box and
  your shortcuts.
- **Not touched:** tabs, address bar, bookmarks, history, downloads, uBlock
  Origin, the privacy and security settings, Lang Password, tab sleeping and
  extensions. Tor tabs open from the main menu.
- **You can still turn on a single feature** under **Settings → Features** while
  simple mode is on.
- **Nothing is lost.** Your own settings are never overwritten, so they are back
  as they were when you turn simple mode off, also after a crash. The tabs of
  all workspaces stay in the window in the meantime, and tiled tabs are tiled
  again afterwards.

## Tabs, layouts and windows

- **Three layouts:** classic tabs on top, or a side tab panel on the left or
  right. Choose one under **Settings → Appearance → Browser Layout & Panels**.
- **Auto-hide side tabs:** the side panel hides on websites and slides in
  when the pointer reaches the window edge. The window buttons appear when the
  pointer reaches the top edge, so pages use the whole window (compact mode).
- **Icon strip:** with auto-hide on, a narrow strip of tab icons can stay
  visible while the panel is hidden.
- **Translucent side panel:** a frosted-glass panel that shows the page
  behind it, blurred, with adjustable opacity and blur. The top window-button
  strip follows the same setting.
- **Pinned grid and folders:** in the side panel, pinned tabs and saved sites
  appear as a grid of icons at the top, and tab groups appear as folders.
- **Auto-hiding top bar:** in the classic layout, the tabs, address bar and
  bookmarks bar can hide together on web pages. Rest the pointer on the top
  edge and they slide over the page; the page is not moved or resized. New Tab,
  Settings and other DaliNira pages always show them.
- **Compact top bar:** in the classic layout, the address bar and the tabs can
  share one row. Drag the handle between them to resize; double-click it to
  reset.
- **Bookmarks bar** with several visibility modes, including a floating bar
  (**Alt+Shift+B**).
- **Tab styles:** rounded, square and other shapes for the tabs at the top and
  in the side panel, under **Settings → Appearance**.
- **New tab shortcut:** **Ctrl+T** adds a new tab in the background and keeps
  you on the current page, with its text cursor and full screen; each press adds
  one. The **+** button and the menus switch to the new tab. In a web app window
  **Ctrl+T** opens a normal browser window.
- **Tab groups**, tab search, duplicate and pinned tabs, and reopening closed
  tabs.
- **Close duplicate tabs:** right-click a tab to close the tabs of the current
  workspace that show the same address in the same container; one of each stays
  open. The menu shows how many will close. Pinned and split view tabs are left
  alone.
- **Dragging tabs between windows:** on KDE Plasma 6.1 or later (Wayland), a
  dragged-out tab moves its new window with the pointer.
- **Themes:** light, dark or system, DaliNira's own themes, and installed
  Firefox themes.
- **New Tab page** with a search box, shortcuts, an analog clock and built-in
  or custom wallpapers.
- **Media card on New Tab** (off by default; **Customize → Cards**): what plays
  in your tabs, with cover, title, a progress bar to drag, and buttons for
  previous, play or pause and next. Previous and next are dimmed where a site
  offers none; on YouTube and YouTube Music they do what the player's own two
  buttons do. Social networks (TikTok, Instagram, Facebook, X, Reddit and the
  like) are left out. Click the title to go to the tab, or the site name to
  choose between several sources. With sound effects on, the live spectrum bars
  play above it. The gear next to the card's switch has sliders for the card's
  background and the bars. The card is hidden while nothing plays; private
  windows and Tor tabs have none and never appear in one.
- **Keyboard shortcuts:** every shortcut can be changed under **Settings →
  Keyboard Shortcuts**, with conflict detection and reset.

## Split view (tab tiling)

Show up to four tabs side by side in one window.

- Right-click a tab and choose **Tile** to put it beside the current tab, or
  **New tiled tab** to open an empty one. **Untile** takes it back out.
- Right-click a link, bookmark, history entry or New Tab shortcut and choose
  **Open link in split tab**.
- **Alt+T** opens a new tiled tab. The **Tiled tabs** toolbar button shows how
  many tabs are tiled.
- Choose the arrangement under **Layout** in the tab menu, and drag the
  dividers to resize the panes.
- Inactive panes can sleep to save memory; click a sleeping pane to wake it.

## Workspaces and containers

- **Containers** keep sites apart: each container has its own cookies and site
  data, so you can be signed in to the same site with different accounts at
  once. Right-click a tab and choose **Open in another container**, or
  right-click a link and choose **Open link in container**. Containers are
  managed under **Settings → Workspaces and containers**.
- **Workspaces** (turn on under **Settings → Features**) group your tabs into
  separate spaces, such as Work and Personal. Each workspace can use its own
  container and keeps its own pinned tabs and folders. Switch with
  **Alt+Page Down** and **Alt+Page Up**, or move a tab with **Move to
  workspace** in its menu.
- **Switch workspaces by swiping:** a two-finger sideways swipe over the side
  panel goes to the next or previous workspace. Off by default; turn it on under
  **Settings → Workspaces and containers**.

## Tab archive

Move tabs you have not used for a while out of the tab bar without losing
them. The archive is **off by default**: turn on **Settings → Performance →
Tab archive → Archive unused tabs**.

- **It always asks first.** When tabs have not been used for the waiting time
  (1, 3, 7, 14 or 30 days; 7 at first), a strip under the toolbar asks about
  them, at most once a day. Archive them all, choose some, or keep them.
  Without an answer nothing is archived.
- **These tabs stay open:** tabs on screen, pinned, grouped or in split view,
  tabs playing media or with paused media, tabs with a running download or an
  open question, and tabs with detected unsaved text.
- **Text you typed cannot always be detected**, and neither can countdowns or
  live collaboration. Add the sites where you write to **Sites never
  archived**. Sites on the never-sleep list are not archived either.
- **Open the archive** from the main menu (**Tab archive**), from the strip
  after archiving, or at `dalinira://archive`. Search by name, address or
  date, and open or delete tabs one by one or as a group.
- **An archived tab opens in its own container and workspace.** It leaves the
  archive only after it has opened. The archive keeps the address and title,
  not the page's back history, scroll position or form text.
- **Private windows and Tor tabs** are never archived.
- To delete the archive, use **Delete all** on its page or **Clear browsing
  data** in Privacy and security. Deleting a container also deletes its
  archived tabs.

## Sound effects and audio

Open the Sound effects page from the toolbar or at `dalinira://audio-effects`.

- A **32-band equalizer** with AutoEQ headphone presets, a parametric EQ, tone
  controls and a stereo widener.
- **Equalizer presets** in one list with filters: music presets, corrections
  for about 1,100 headphones (AutoEQ, with a choice of who measured them), and
  your own saved sounds. A click applies a preset and can be undone; starred
  favorites can also be chosen on the equalizer page.
- **Live spectrum bars** above the equalizer sliders show the sound after the
  effects. The small buttons at the top right switch them on or off and choose
  the style (bars, LED, turbine, center bass) and the colour. They need the
  native PipeWire connection and stop completely while the equalizer is not on
  screen. **Center bass** puts the strongest bass in one bar in the middle and
  higher frequencies outwards on both sides.
- A compressor, a limiter and automatic gain; a bass enhancer, an exciter and
  reverb; crossfeed; dialogue clarity, levelling and night mode.
- **Spatial audio:** headphones (speakers in front), wide speakers, or 8D /
  rotating sound.
- **Site profiles:** music, film and speech presets chosen per site.
  **Whitelist mode** (Site profiles → *Run only on allowed sites*) applies the
  effects only to the sites in your lists.
- On Linux with **PipeWire**, the effects process DaliNira's own audio in a
  private sink. This works on every site, including DRM-protected players, and
  leaves other applications untouched. It reconnects by itself if PipeWire
  restarts.
- **Pulse** recognizes the song that is playing. It sends only an audio
  fingerprint, made on your computer, to Shazam's recognition service.

## Microphone, camera and calls

- Sites ask before they can use the microphone or camera. The prompt shows a
  camera preview and a microphone level bar; you pick the device and how long
  to remember the answer.
- The address bar shows when a site is using the microphone or camera, and a
  red mark on the tab shows which tab is recording.
- **Microphone noise reduction** (RNNoise) removes keyboard, fan and room noise
  in calls. It runs locally.

## Privacy and security

- **uBlock Origin** is bundled and blocks ads and trackers.
- **Enhanced Tracking Protection** runs in Strict mode by default.
- Tracking parameters such as `utm_*`, `fbclid` and `gclid` are removed from
  links.
- Third-party cookies and insecure (mixed) content are blocked by default.
- **Global Privacy Control** (`Sec-GPC`) is sent to sites.
- Optional: HTTPS-Only Mode, Secure DNS, strict fingerprinting resistance with
  a standard font set, and adult content protection.
- **DRM / protected content** (Google Widevine) is off until you turn it on.
  Widevine is downloaded from Google only then, and each site must be allowed.
  Tor tabs never get DRM.
- **Private windows** keep nothing on disk.
- Per-site permissions and site data can be reviewed and removed under
  **Settings → Site Settings and Permissions**.
- **Restore defaults** in Privacy and security resets the privacy settings and
  keeps your data.

## Lang Password

Lang Password is DaliNira's local password vault (`dalinira://passwords`).
Your passwords are encrypted on your computer and never sent to a server. A
one-time **recovery key** restores access if you forget the master password.
Once the vault is set up, DaliNira can fill saved logins into sign-in forms.

## Tor tabs

Open **New Tor Tab** from the main menu to browse through the bundled Tor
client. Tor tabs use a separate engine process and profile, cut off from your
normal tabs and from Lang Password. **New Identity** starts a fresh Tor
session. Tor tabs are not Tor Browser: use Tor Browser when you need its full
anonymity protections.

## Web apps and Smart Quick Access

- Sites with a web app manifest (YouTube, for example) can be installed from
  the address bar. An installed app has its own window, icon and taskbar
  entry.
- **Smart Quick Access:** a small button on the edge of a web app window opens
  a ring of shortcuts: other web apps, downloads, Pulse, sound effects and
  settings. Switching platforms happens in the same window, and the platform
  you leave is paused.
- Configure the ring under **Settings → Web apps → Quick Access**.

## Downloads, PDF and page tools

- **Downloads** (`dalinira://downloads`) with parallel segments, resume and
  retries.
- **Media downloads** from supported sites, when `yt-dlp` and `ffmpeg` are
  installed.
- **PDF viewer:** PDFs open in a tab. You can search them with **Ctrl+F**, print
  them, or save them. To download PDFs instead, change **Settings → Site
  Settings and Permissions → PDF documents**.
- **Printing** and **Save as PDF** for any page (**Ctrl+P**).
- **Media Player** (main menu): music and videos from your computer or your
  downloads, in one tab. **Open** adds several files or a folder; you can also
  drop them on the page. The see-through list at the top right plays an entry
  with a click and goes on by itself; ✕ removes an entry from the list, never
  the file. The list (up to 500 files) ends with its tab. Common formats play
  directly; others (AVI, WMV, FLV, MPEG, TS, WMA, AIFF and more) are converted
  by `ffmpeg` while they play, if it is installed. Nothing is remembered about
  the files, and DaliNira never becomes the system's default player. Songs can
  show live bars that mirror those above the equalizer, in the colour chosen
  there; they are off until you switch them on with the bars button, which also
  chooses the style.
- **Notes** (main menu, off by default): a small panel beside the page with
  plain-text notes, for **This site** or **General**. Notes save themselves, can
  be searched, deleted (with undo) and exported as a text file. They stay on this
  computer, without encryption, so do not write passwords there; websites and
  extensions cannot read them. In a private window or a Tor tab, notes are not
  saved and your saved notes are not shown. A keyboard shortcut can be assigned;
  none is by default.
- **Page translation** with Google, Google Cloud, DeepL or LibreTranslate.
- **Find in page** (**Ctrl+F**) and saving pages.
- **Desktop media controls:** play, pause and skip from your desktop's media
  player (MPRIS), with the cover image.

## Performance and memory

- **Tab sleeping:** unused tabs give their memory back in two stages: light sleep
  eases the processor, full sleep frees the memory. Each has its own time in
  **Settings → Performance → Sleep timing**. Tabs with
  unsaved form input are never put to sleep automatically. Sites you add to the
  never-sleep list stay awake, and so do tabs that play audio or video unless
  you allow it there. **Sleep this tab** in a tab's menu works on any of them,
  also while it plays.
- **Compress the memory of sleeping tabs** (off by default, **Settings →
  Performance → Sleep timing**): tabs in light sleep use less RAM and come back
  without reloading. It needs zram (swap in RAM), takes effect after a restart
  and never asks for a password; without zram the switch is unavailable and says
  why. The tab in use, private windows, Tor tabs, tabs that play audio or video
  and calls are left alone. If the system does not allow the memory groups,
  nothing is moved and the browser works as before.
- At startup only the tab you were on loads; the other tabs load when you open
  them.
- **Battery saver** (**Settings → Performance → Power and battery**): off, on
  battery or always. Background tabs enter light sleep after one minute at the
  latest, the spectrum bars and the live glass are drawn less often, and sites
  send video that the graphics card can decode instead of AV1 if the card
  cannot decode AV1. Off by default.
- **Settings → Performance** shows how much memory DaliNira is using.
- **Native Wayland** with GPU drawing (Intel and AMD through Mesa) when it is
  available, and an X11 fallback.

## Extensions and themes

- Install Firefox extensions (`.xpi`) and themes from the add-on store or from
  a file. Manage them at `dalinira://extensions`.
- Pin extension buttons to the toolbar from the Extensions (puzzle) menu.
- Extensions can update themselves; you can turn that off.

## Languages and settings

- The interface is available in English, Turkish, Arabic and French. You can
  change the language without restarting.
- **Settings → Reset settings** returns DaliNira to its defaults.
- Import your data from another browser during the first start. Bookmarks
  can also be imported later from an HTML file under **Settings → Bookmarks**.

Back to the [README](../README.md).
