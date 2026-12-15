# DaliNira — Secure DRM / Google Widevine CDM Integration

**Status:** Implemented, guarded-built (`dalinira-browser`), and manually verified on native Wayland (HTML5 4K60, Widevine CDM install, Bitmovin Widevine DASH playback, Spotify Web Player, per-site prompt, and Tor fail-closed EME isolation).
**Date:** 2026-12-11
**Target Runtime:** Mozilla Gecko ESR **153.9.0** (`BuildID=20261202000000`, `Linux_x86_64-gcc3`; verified first on 153.7.0) on native **Wayland** + Qt 6.

> This document is the single technical reference for auditing DaliNira's opt-in DRM / Google Widevine CDM integration without re-discovering the implementation from scratch.

---

## 1. Architecture Summary

DaliNira preserves its existing **Gecko-only + native Qt + native Wayland** architecture with zero new browser engines, zero X11/XWayland fallbacks, and zero proprietary binaries bundled in the repository.

- **EME & GMP Runtime:** Uses Mozilla Gecko's compiled-in Encrypted Media Extensions (EME), `MediaKeySystemAccessPermissionRequest` (`media-key-system-access`), and Gecko Media Plugin (`GMPProvider` / `GMPInstallManager`) infrastructure.
- **CDM Distribution:** Downloads Google Widevine CDM strictly on demand from Google/Mozilla's official GMP/CRX3 distribution path (`https://update.googleapis.com/service/update2/crx?...` + Balrog ContentSignature + SHA-512 hash verification + `GMPExtractor.worker.js`). No proprietary Widevine binary is redistributed in this repository.
- **Sandbox & Isolation:** Preserves Gecko content sandbox Level 6 (`security.sandbox.content.level = 6`), socket sandbox Level 2, and Linux GMP seccomp-bpf sandboxing (`plugin-container` / `SetMediaPluginSandbox`). `MOZ_DISABLE_GMP_SANDBOX` is never set.
- **Wayland Presentation:** No changes to native Wayland subsurface stacking, GPU/presentation adapter, or frame synchronization. Hardware/Wayland rendering remains untouched.
- **Single Source of Truth for Permissions:** All per-site DRM rules live in `BrowserProfileService` (`customPermissions/protectedContent/*`) shared between **Settings → Privacy & Security → DRM and Protected Content**, **Settings → Content / Site Permissions → Protected Content**, and the per-site permission prompt bubble.

---

## 2. Opt-In & Auto-Update Policy

| Browser State | Widevine Network Traffic | EME / CDM State |
|---|---|---|
| **Default / DRM OFF** | **Zero** Google or Balrog requests; no background download or update check | `media.eme.enabled = false`, `media.gmp-widevinecdm.enabled = false`, `media.gmp-widevinecdm.autoupdate = false`, `media.gmp-manager.updateEnabled = false` |
| **User enables DRM** (Settings toggle or Allow on site DRM prompt) | Automatically downloads & verifies Widevine CDM if missing or corrupted | `media.eme.enabled = true`, `media.gmp-widevinecdm.enabled = true`, per-site approval still enforced (`media.eme.require-app-approval = true`) |
| **Subsequent normal startup while DRM is ON** | Non-blocking `DngDrm.runStartupAutoUpdate()` runs once ~2.5s after `drm-v1` negotiation; updates Widevine only if a newer valid compatible version exists (never downgrades; silent on transient offline failure) | `media.gmp-manager.updateEnabled` stays `false` outside the scoped Widevine check so unrelated GMP plugins (e.g., OpenH264) are never touched |
| **User disables DRM or removes Widevine** | Stops all update checks; Remove deletes profile `gmp-widevinecdm/<version>` files and resets GMP prefs | `media.eme.enabled = false`, `media.gmp-widevinecdm.enabled = false` |
| **Private Browsing window** | Inherits profile Widevine binary if DRM is enabled; **never persists** per-site DRM rules to disk ("Always allow" hidden; grants are tab-session-only) | Ephemeral tab-session grants only |
| **Tor session** | **Zero** DRM/Widevine requests; fail-closed | Hard-disabled in `tor_gecko_profile.cpp`, `tor_ipc_guard.cpp`, `tor_jailed_gecko_host.cpp` (`cfg.drm = false`), `drm.js` (`isTorMode()`), `core.js`, and `browser_window.cpp` |

---

## 3. Complete File Manifest

### New Gecko Host Files (`browser/resources/gecko-host/`)
- `chrome/content/DaliNiraEncryptedMediaChild.sys.mjs` — Content-process `JSWindowActorChild` listening to Gecko's `mediakeys-request` observer and forwarding sanitized `{ status, keySystem }` notices to the parent actor.
- `chrome/content/DaliNiraEncryptedMediaParent.sys.mjs` — Parent-process `JSWindowActorParent` forwarding validated notices to `DngDrm.onMediaKeysRequest(...)`.
- `chrome/content/drm.js` — `DngDrm` controller (`drm-v1` IPC feature): Widevine status inspection (`libwidevinecdm.so` + `manifest.json` + ABI check), explicit install (`installWidevine`), update check/install (`checkUpdates`), opt-in startup auto-update (`runStartupAutoUpdate`), safe removal (`removeWidevine`), GMP crash observation (`gmp-plugin-crash`), and Tor fail-closed guards.

### Modified Gecko Host Files (`browser/resources/gecko-host/`)
- `defaults/preferences/dng-host.js` — Declares opt-in DRM defaults (`media.eme.enabled = false`, `media.eme.require-app-approval = true`, `media.gmp-provider.enabled = true`, `media.gmp-widevinecdm.visible = true`, `media.gmp-widevinecdm.enabled = false`, `media.gmp-widevinecdm.autoupdate = false`, `media.gmp-manager.updateEnabled = false`, official Chromium CRX3 GUID & update URL, OpenH264 hidden/disabled).
- `chrome/content/core.js` — Maps Gecko's `media-key-system-access` content permission request to `protected-content` through DaliNira's `nsIContentPermissionPrompt` implementation (`DngCore`).
- `chrome/content/page-tools.js` — Allowlists `media.eme.enabled` and `media.gmp-widevinecdm.enabled` in `LIVE_PREFS`.
- `chrome/content/host.xhtml`, `chrome/content/host.js`, `chrome/content/ipc.js`, `chrome/content/tabs.js` — Loads `drm.js`, registers `DngDrm` in `DaliNiraHostRegistry`, advertises `drm-v1` (normal non-Tor sessions only), routes `drm_status` / `drm_install_widevine` / `drm_check_updates` / `drm_remove_widevine` commands, and retires per-tab EME dedupe state on tab close.

### Modified Native C++ Files (`browser/native/`)
- **Defaults & Permissions:**
  - `core/privacy_defaults.h` — `kDefaultProtectedContentEnabled = false`, `protectedContentEnabledKey()`.
  - `core/site_permission.h` — Adds `SitePermission::PermissionType::ProtectedContent`.
  - `core/browser_permission_policy.cpp` — Localized label for `ProtectedContent`.
  - `core/browser_profile_service.cpp` — Maps `ProtectedContent` ↔ `"protectedContent"`, enforces opt-in default (`false`), returns `OriginPolicyResult::Prompt` when no explicit rule exists (or when global DRM is off), and exposes `"protectedContent"` in `sitePermissions()`.
  - `core/site_permission_prompt_bubble.{h,cpp}` — Adds `detailLabel_` (explains proprietary Widevine CDM, download requirement, device info exposure, and deny option) and `allowPersistent` flag (hides "Always allow" in private browsing).
- **Gecko IPC & Backend:**
  - `engine/gecko/gecko_ipc_server.{h,cpp}` — Adds `drm-v1` negotiation (`setDrmEnabled` / `supportsDrm`), strict schema validators `isValidDrmStatusEvent` and `isValidDrmEvent`, and allows `kind == "protected-content"` on `permission-request`.
  - `engine/gecko/gecko_session.{h,cpp}` — Adds `Config::drm`, `supportsDrm()`, `queryDrmStatus()`, `installWidevine()`, `checkWidevineUpdates()`, `removeWidevine()`, `drmStatusChanged` signal, and `GeckoSessionView::drmEventReported`.
  - `engine/gecko/gecko_backend.{h,cpp}` — Exposes DRM status cache and management methods on `GeckoBackend`; disables `session.drm` on isolated hosts (`session.drm = !config_.isolated`).
  - `engine/gecko/gecko_engine_view.{h,cpp}` — Forwards `drmEventReported` filtered by active `documentId`.
  - `engine/gecko/gecko_host_process.cpp` — Projects `content/protectedContentEnabled` (default `false`) to both `media.eme.enabled` and `media.gmp-widevinecdm.enabled` in `livePreferencesFor()` and `user.js`.
- **Browser Window & Settings UI:**
  - `browser_window.{h,cpp}` — Wires `drmEventReported` and `permissionRequested("protected-content")`, queues DRM activation prompts when a site requests EME while DRM is off, respects previously denied sites without re-prompting, auto-installs Widevine on user approval and reloads the tab, blocks Tor tabs, and keeps private-window grants ephemeral.
  - `settings/settings_ui_helpers.h` — Text and icon mapping (`BrowserIcon::ProtectedContent`) for `ProtectedContent`.
  - `settings/settings_content_section.cpp` — Enables per-site exception management on the Protected Content detail subpage (removing old "recommended" label).
  - `settings/settings_privacy_section.cpp` — Adds **Card 5B: DRM and Protected Content** inside Privacy & Security settings: opt-in toggle (auto-installs Widevine when turned ON if missing), live status & sandbox indicator, installed CDM version, manual Install / Check Updates / Remove buttons, privacy notice, and per-site Allow / Deny / Remove manager with compact site favicons (`32x32`, bounded RAM cache pruned on refresh/remove and squeezed when empty).
  - `newtab/new_tab_scheme.{h,cpp}` — Adds `evictNewTabFavicon(profileData, page, removeFromDisk)` so removing a site from the DRM list immediately evicts its favicon from RAM (`sharedFavicons`) and removes its cached disk PNG unless still referenced by a bookmark.
- **Tor Isolation:**
  - `tor/tor_gecko_profile.cpp` — Locks `media.eme.enabled`, `media.gmp-provider.enabled`, `media.gmp-widevinecdm.*`, and `media.gmp-manager.updateEnabled` to `false` (and `media.eme.require-app-approval = true`).
  - `tor/tor_ipc_guard.cpp` — Blocks inbound `drm-status` / `drm-event` and outbound `drm_status` / `drm_install_widevine` / `drm_check_updates` / `drm_remove_widevine` in Tor sessions.
  - `tor/tor_jailed_gecko_host.cpp` — Sets `cfg.drm = false`.
- **Translations (4 locales, verified 100% key parity via `scripts/i18n_audit.py` — 2673 keys):**
  - `i18n/translations/{en,tr,ar,fr}.json`
- **Unit Test Sources (updated, not executed per user no-automated-test policy):**
  - `tests/gecko_adapter_test.cpp`
  - `tests/site_permission_system_test.cpp`
  - `tests/tor_f3_isolation_test.cpp`

### Health-Recovery Audit Chain Upgrade (`scripts/health_recovery.py` only)
- During the guarded build phase, Epoch 2 hit its `MAX_CHAIN = 31` limit on a `same-boot STOP` (`command failed with exit 1`, caused by a 4-line duplicate in `gecko_ipc_server.cpp`, immediately fixed).
- Following the documented operator-approved `prepare-code-upgrade` / `activate-code-upgrade` workflow (`20261211-stopped-limit-epoch-seal`, status `COMMITTED`), `scripts/health_recovery.py` received a `+46/-10`-line fail-closed `--stopped-at-limit` option on `prepare-epoch` (restricted strictly to `chain_links == MAX_CHAIN == 31`, same-boot, clean live journal gate, distinct `EPOCH_STOPPED_LIMIT_STATEMENT`, STOP remains latched until separately recovered).
- `scripts/system-health-guard.py` was **not modified** (`44cfef59bbbe6b641af8442c20d9829c0ded88d54f574323de2fbce219e1e27a`).
- Epoch 3 was sealed and verified (`EPOCHS VERIFIED: 3`), and guarded builds proceed cleanly under Epoch 3.

---

## 4. Security & Privacy Threat Model Notes

1. **CDM Process Compromise:** Widevine executes inside Gecko's isolated GMP child process (`plugin-container`) with Linux seccomp-bpf sandboxing enabled (`sandboxed: true` reported by `DngDrm`).
2. **Malicious / Corrupted CDM Updates:** Downloads use Mozilla's `GMPInstallManager` (Balrog ContentSignature + HTTPS CRX3 + SHA-512 hash verification). `drm.js` additionally verifies `libwidevinecdm.so`, `manifest.json`, and ABI (`Linux_x86_64-gcc3`), refuses downgrades from fallback metadata, and surfaces `corrupted` / `incompatible` states cleanly without crashing the browser.
3. **Fingerprinting & Privacy Limitations of Widevine Itself:** Widevine is proprietary third-party software. Once DRM is enabled and a site is granted protected-content access, EME capability probing and license exchange can expose device/CDM characteristics and **do not provide anonymity**. This limitation is explicitly disclosed in both the Settings privacy notice and the site permission prompt.
4. **Network & Proxy Honoring:** `network.proxy.allow_bypass = false` and `network.proxy.failover_direct = false` remain in force; CDM downloads never bypass configured proxies and never run in Tor sessions.
5. **Private Browsing & Tor Boundaries:** Private browsing never writes site DRM grants to profile storage; Tor sessions disable EME/GMP at the profile, host, IPC, and UI layers simultaneously.

---

## 5. Validation Record

### Static Verification (Executed)
- `node --check` on all modified/new Gecko host JS/MJS files — **PASS**.
- `tools/package_gecko_host.py ... test-hooks=off` — **PASS** (`build/gecko-host/omni.ja`, 83 entries including all 3 new DRM files).
- `python3 scripts/i18n_audit.py` — **PASS** (2673 keys in 100% parity across `tr`, `en`, `ar`, `fr`).
- `SitePermission::PermissionType` switch exhaustiveness audit — **PASS**.

### Guarded Build (Executed under `system-health-guard.py`)
- Command: `python3 -I scripts/system-health-guard.py --state <EPOCH3_STATE_JSON> -- nice -n 19 ionice -c3 cmake --build build --target dalinira-browser`
- Result: **PASS** (exit code `0`, 0 errors, 0 warnings, `Native Wayland transport: ON`, `health-guard: command passed; journal clean through final check`).

### Automated Tests (Intentionally Not Executed)
- Per user policy to conserve usage limits, CTest and unit test executables were not run by the agent.

### Live Manual Verification (Executed by Operator on Native Wayland)
- **Normal HTML5 (DRM OFF):** YouTube Big Buck Bunny 4K 60fps — **PASS**.
- **Settings UI & Official Widevine Download:** Toggled DRM ON, installed Widevine CDM **`4.10.3112.0`** (`Yüklü ve etkin (yalıtılmış)`) — **PASS**.
- **Per-Site Permission Prompt:** DaliNira prompted on first site DRM access — **PASS**.
- **Real Widevine EME Playback (Wayland):** Bitmovin DRM Stream Test (`art-of-motion_drm`, Widevine DASH + `cwip-shaka-proxy`) — **PASS** (`MSE supported`, `EME supported: widevine`, video decrypted and played).
- **Real Streaming Service:** Spotify Web Player in normal tab — **PASS**.
- **Tor Isolation:** `bitmovin.com/demos/drm` in Tor tab — **PASS** (`No DRM`, `EME is not supported by your current browser`, `widevine` disabled).

---

## 6. Remaining External / Platform Dependencies

- **Widevine Redistribution Licensing:** Google Widevine CDM cannot be bundled directly inside DaliNira installers without a separate commercial Google distribution license; first-time user opt-in download via official Google/Mozilla endpoints is the legally compliant mechanism.
- **Widevine Security Level (L3 on Linux Desktop):** Standard Linux x86_64 desktop Gecko EME uses Widevine L3 (software CDM inside GMP sandbox). Some streaming services cap resolution (e.g., 720p/1080p vs 4K) or apply service-side browser/OS policies outside DaliNira's control (Netflix, Prime Video, Disney+, Apple TV web playback should be verified individually per account/region).
- **Platform Codecs:** Hardware/software H.264/AAC decoding depends on host FFmpeg/VA-API libraries available to Gecko on the target Linux distribution.

---

## 7. Native PipeWire DSP Bridge, Exact DALI Parity & Audio Effects UI

Because W3C EME / Gecko intentionally silences `AudioContext.createMediaElementSource()` on DRM-protected media elements (`element.mediaKeys`) to prevent JS PCM extraction, DaliNira routes normal (non-Tor) Gecko audio through a dedicated, two-layer native DSP pipeline:

1. **Layer 1 — Platform-Independent Real-Time C++20 DSP (`browser/native/audio/audio_dsp_engine.{h,cpp}`):**
   - Pure C++20 stereo float32 processor (zero Qt/PipeWire dependencies — portable to future WASAPI / CoreAudio / WASM targets, wait-free triple-buffered parameter updates, zero RT heap allocations).
   - Faithfully reproduces **DaliNira's exact original `audio_effects_runtime.js.in` and `browser/dali/*.dl` signal chain order and DSP formulas**:
     1. `-1.5 dB` EQ reference headroom + 32-band Graphic EQ (`Q = 4.32`) + 6-band Parametric EQ
     2. Stage-2 Safety Guard (`-0.8 dB`, ratio `20`, `60 ms` release)
     3. Dynamic Compressor (soft-knee, threshold, ratio, attack, release, makeup, signed `<= 0 dB` gain-reduction readout matching `DynamicsCompressorNode.reduction`)
     4. Tone Controls (`100 Hz` low-shelf, `1200 Hz` peak, `10 kHz` high-shelf + bass headroom trim)
     5. DALI Bass Enhancer (`web-bass-enhancer.dl` template: `-4.5 dB` preamp, `+9 dB` low-shelf, `+5 dB` sub peak, `+2.2 dB` presence peak, `tanh` harmonic saturation, body dip, output trim)
     6. Exciter (`dry * (1 - 0.4 * wet) + HP(tanh(4 * drive * HP(x))) * (wet / tanh(k))`)
     7. BASS_FX Reverb (stereo feedback delay `10–280 ms` + HF lowpass `900 + hfRatio * 12000 Hz` + damping feedback + `wetDryDb` / `inputGainDb`, buffer cleared on disable)
     8. Stereo Expander & Balance
     9. Dialogue Clarity (Mid/Side: Mid `-6 dB @ 150 Hz` + `+8 dB @ 2500 Hz Q=0.9`, Side `-6 dB`, `-3 dB` trim)
     10. Headphone Crossfeed (delayed lowpass L↔R bleed)
     11. K-Weighted BS.1770 Levelling (`38 Hz` HP + `+4 dB @ 1681 Hz` shelf, `+1.5 dB/s` rise, `-8 dB/s` fall, `-1 dBFS` ceiling; takes priority over Auto Gain) & Auto Gain
     12. Dedicated Night Mode (`-6 dB @ 120 Hz` low-shelf + dedicated `-24 dB` compressor + output trim)
     13. AutoEq Loudness (32-band Sony WF-1000XM4 curve + `-1 dBFS` guard)
     14. User Lookahead Limiter (drive + ceiling + release + signed `<= 0 dB` reduction readout)
     15. Master Output Preamp at end of chain
2. **Layer 2 — DaliNira-Only Linux PipeWire Adapter (`browser/native/audio/pipewire_audio_bridge.{h,cpp}`):**
   - Linked against `libpipewire-0.3` (`DALINIRA_HAS_PIPEWIRE=1` in `CMakeLists.txt`).
   - Creates a private, virtual, non-default PipeWire `Audio/Sink` (`dalinira-audio-effects-<pid>`, `priority.session=0`, `priority.driver=0`, `node.virtual=true`) paired in the same `node.link-group` with an auto-connected `Stream/Output/Audio` playback stream targeting the user's real hardware output (Realtek/USB/Bluetooth/HDMI).
   - **Isolation:** Only DaliNira's normal Gecko host process (`gecko_host_process.{h,cpp}`, `gecko_session.{h,cpp}`, `gecko_backend.{h,cpp}`, `main.cpp`) receives `PULSE_SINK` / `PIPEWIRE_NODE`; other OS applications are untouched, Tor sessions keep `audioSinkName` empty (`tor_jailed_gecko_host.cpp`), and when PipeWire is active, `WebAudioEffectsController` bypasses in-page Web Audio to prevent double-EQ.
   - **Graceful Fallback:** If PipeWire is unavailable (headless/offscreen/legacy ALSA), `PipeWireAudioBridge::start()` returns `false` and the existing Web Audio path remains active unchanged.
3. **Controller Integration, Site Profiles & Teardown Safety (`browser/native/audio/web_audio_effects_controller.{h,cpp}`):**
   - Wires `attachNativePipeWireBridge()`, `buildDspParams()`, `syncNativePipeWireParams()`, `updateNativePipeWireStatus()`, live compressor/limiter reduction meters (`requestCompressorGainReduction`, `requestLimiterReduction`, `requestPlatformReduction`), and per-site profiles (`general / music / film / speech / off`) tracked via the currently audible tab (`activeAudiblePage_` / `activeAudibleUrl_`).
   - **Shutdown crash fix:** Inside the `QObject::destroyed` handler for registered `EngineView` pages, explicitly removes the destroyed pointer from `pages_` (because Qt clears `QPointer` guards *after* emitting `destroyed`) and defers `refreshActiveAudibleUrl()` via `QTimer::singleShot(0, this, ...)` so half-destroyed `GeckoEngineView`s are never dereferenced during `BrowserWindow::~BrowserWindow()`.
4. **Master Gain (`PreampDial`) Visual Update (`browser/native/audio/audio_effects_page.cpp`):**
   - Replaced the plain `QDial` on **Audio Effects → Audio Output (Audiophile) → Master Gain (Preamp)** with a custom `PreampDial final : public QDial` subclass.
   - Preserves the original muted steel-blue metallic knob body (`#84b3ca → #76a2b8 → #648ca0`) while lighting up **only the reached outer radial tick marks** smoothly along an emerald-green → lime → yellow → orange → red ramp (`60 FPS` smooth interpolation via `sliderChange` so drags, wheel, keyboard, and Reset animate fluidly), and matches the inner circular indicator dot fill to the active level color.
5. **Live Verification & Build Record (Audio Effects + PreampDial):**
   - **Spotify Web Player Live Verification (by operator):** All 11 Audio Effects tabs + Site Profiles verified working live over PipeWire on Spotify Web Player (`48.0 kHz`, `Web DSP: Açık • Aktif: 1`).
   - **Latest Guarded Build (Epoch 3, Link 3 — `sessions/1bf4126fbcdae79b27c766474c2ec014/state.json`):** `cmake --build build --target dalinira-browser` — **PASS** (`exit code 0`, 0 errors, 0 warnings, `health-guard: command passed; journal clean through final check`).
   - **Pending Manual Visual Check:** Operator to visually inspect `PreampDial` tick/indicator color sweep and verify clean window close after the latest rebuild.

