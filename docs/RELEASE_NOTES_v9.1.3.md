# DaliNira Browser 9.1.3

Released on 16 December 2026.

## What is DaliNira?

DaliNira is an independent desktop browser for Linux. Pages are drawn by Mozilla Gecko, the engine behind Firefox, inside a native Qt interface written in C++. There is no account and no built-in telemetry: your data stays in your profile on your computer.

- **Privacy and security:** uBlock Origin is built in, and Gecko's Enhanced Tracking Protection runs in Strict mode by default. The engine runs in its own sandboxed process. Tor tabs are isolated and use a bundled Tor. Lang Password keeps your passwords in a local vault, with a recovery key.
- **Performance and memory:** tabs you are not using go to sleep and give their memory back. Sites you choose can stay awake.
- **Sound:** effects for web audio and video, with a sound profile for each site. All effects are off until you switch them on.
- **Desktop:** native Wayland with an X11 fallback, in English, French, Turkish and Arabic.

## What is new in 9.1.3

DaliNira Browser 9.1.3 brings Mozilla's latest Gecko security fixes. Sites can now use your camera, with a clear prompt and an address bar indicator. Pages open faster, and there are new sound and microphone tools.

## Security: Gecko ESR 153.9

The Gecko engine moves from Firefox ESR 153.7.0 to 153.9.0. That brings the fixes from two Mozilla security advisories:

- MFSA 2026-133 (ESR 153.8);
- MFSA 2026-138 (ESR 153.9, rated high). Among its fixes are use-after-free bugs in the JavaScript garbage collector and in page navigation.

The source archive was verified against Mozilla's signing key. The runtime is built offline with the same pinned Debian 12 builder and the same DaliNira patch as before.

## Camera and microphone

- **Camera.** Sites can use your camera for video calls and live streams.
- **The prompt.** When a site asks for the camera or microphone:
  - you can see a preview of your camera and a level bar for your microphone;
  - you can pick the device;
  - you choose how long to remember your answer: until you close the site, 24 hours, 1 week, or always.
- **While a site uses them.** The address bar shows "Using camera" or "Using microphone", as in Chrome, and a site using the microphone gets a red mark on its tab. This works on every desktop: KDE Plasma, GNOME, COSMIC and others.
- **Controls.** The site controls bubble has Microphone and Camera rows. Turning a switch off, or resetting the permission, stops the capture at once.

## Microphone noise suppression

- In meetings, noise suppression removes keyboard, fan and room noise from your microphone. It is based on RNNoise.
- Meters show your voice as it reaches DaliNira and as it is sent to the site. A Try button opens the microphone for 10 seconds.
- It only affects sites opened in DaliNira. Find it in Sound effects > Microphone; it is off by default.

## Spatial Audio

- A new sound effect moves the sound out of your head. It has three modes:
  - **Headphones:** speakers in front of you;
  - **Wide speakers;**
  - **8D / Rotating sound.**
- Headphones are recommended. Crossfeed is off while Spatial Audio is on, and its settings are kept.

## DRM playback (opt-in)

- Protected streaming video and music can be played with Google Widevine.
- To turn it on, go to Settings > Privacy & Security > DRM & Protected Content.
- It is off by default. Widevine is downloaded from Google only when you turn it on.
- Every site must be allowed first. Tor tabs never use DRM.

## Faster pages

- Sites that use a Service Worker, such as YouTube, are no longer slowed down by a cancelled early request. A YouTube video starts in about 1.6 seconds after a reload, where it took about 3 seconds before.
- A spare engine process is kept ready, so a new site opens sooner.

## Desktop

- The pointer over pages now keeps your desktop's cursor theme and size, instead of a longer default pointer.
- Changing the cursor theme or colour while DaliNira is open changes it inside DaliNira too.
- On native Wayland, page frames are shown as soon as the engine draws them.

## Fixes

- With native sound effects, sound now comes back about half a second after PipeWire restarts. Before, it stayed silent until you reloaded the page.
- Quiet Listening follows the page volume with native sound effects.
- A volume saved by another app is no longer applied to DaliNira's sound at startup.
- The Reverb effect is a real room reverb instead of a single echo.
- On first start, a restored YouTube tab could show ads until it was reloaded.
- Leaving fullscreen on a page, such as a YouTube video, no longer makes a maximized window smaller on KDE Plasma (Wayland).
- In Settings, you add sites to permission and cookie exception lists in place, instead of in a dialog.
