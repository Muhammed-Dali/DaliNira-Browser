/* DaliNira Gecko Host default preferences (M0 prototype).
 *
 * Loaded from $app/defaults/preferences/ (modules/libpref/Preferences.cpp).
 * Firefox's browser/defaults/preferences/firefox.js is NOT loaded for this
 * application, so every security default it carries must be restated here.
 * See artifacts/pref-audit.md for the full comparison.
 */

// --- Application shell -----------------------------------------------------
// Opened by toolkit/components/DefaultCLH.sys.mjs at startup.
pref("toolkit.defaultChromeURI", "chrome://dng/content/display.xhtml");
pref("toolkit.defaultChromeFeatures", "chrome,dialog=no,all");
pref("toolkit.singletonWindowType", "dalinira:geckohost");
// Qt owns context popups. Generate Gecko's context-menu intent after the
// native button release, when GTK no longer owns an implicit pointer grab.
pref("ui.context_menus.after_mouseup", true);

// Full tab sleep keeps sessionStorage in the native in-memory snapshot.
// Gecko's 2 KiB session-restore collection default would silently omit whole
// origins above that size. Match its normal 5 MiB per-origin storage quota.
pref("browser.sessionstore.dom_storage_limit", 5242880);

// --- Security: Linux sandbox (verbatim from firefox.js, Linux block) --------
// The GRE default is 0 (modules/libpref/init/StaticPrefList.yaml) and Linux
// enforces no minimum (security/sandbox/common/SandboxSettings.cpp), so
// without these lines content processes would run unsandboxed.
pref("security.sandbox.content.level", 6);
pref("security.sandbox.content.write_path_whitelist", "");
pref("security.sandbox.content.read_path_whitelist", "");
pref("security.sandbox.content.syscall_whitelist", "");
pref("security.sandbox.socket.process.level", 2);

// --- Security: other firefox.js defaults restated (see pref-audit.md) -------
pref("security.allow_parent_unrestricted_js_loads", false);
pref("browser.tabs.remote.separatePrivilegedContentProcess", true);
pref("browser.tabs.remote.separatePrivilegedMozillaWebContentProcess", true);
pref("extensions.webextensions.remote", true);
pref("dom.disable_open_during_load", true);
pref("security.mixed_content.block_active_content", true);
pref("network.cookie.cookieBehavior", 5);
pref("network.cookie.cookieBehavior.pbmode", 5);
pref("xpinstall.signatures.required", true);
pref("extensions.langpacks.signatures.required", true);
pref("extensions.experiments.enabled", false);
pref("extensions.autoDisableScopes", 15);
// WebExtensions (curated, signed extensions only, DaliNiraExtensionPolicy.sys.mjs).
// Bundled extensions are preinstalled by extensions.js, which honours the
// user's removal (dalinira.extensions.removed.<id>). Gecko's own distribution
// installer reinstalls XREAppDist/extensions/*.xpi on every application
// version change regardless of a removal, so it stays off.
pref("extensions.installDistroAddons", false);
// This Gecko is built without MOZ_REQUIRE_SIGNING (ESR), so the pref above
// decides signing; installs and updates also require the certificates built
// into Gecko (the ESR default is false).
pref("extensions.install.requireBuiltInCerts", true);
pref("extensions.update.requireBuiltInCerts", true);
// No unsolicited AMO metadata cache or Mozilla system add-on downloads.
pref("extensions.getAddons.cache.enabled", false);
pref("extensions.systemAddon.update.enabled", false);
// Automatic updates for the curated, AMO-signed extensions
// through Gecko's AddonManager + UpdateTimerManager. Uses Mozilla's HTTPS
// VersionCheck endpoint with Firefox Desktop's appID so AMO serves signed
// Gecko updates; TLS requires Gecko's built-in root certificates above, and
// AddonManager + DaliNiraExtensionPolicy enforce signature and ID checks.
pref("extensions.update.enabled", true);
pref("extensions.update.autoUpdateDefault", true);
pref("extensions.update.interval", 86400);
pref("extensions.update.url", "https://versioncheck.addons.mozilla.org/update/VersionCheck.php?reqVersion=%REQ_VERSION%&id=%ITEM_ID%&version=%ITEM_VERSION%&maxAppVersion=%ITEM_MAXAPPVERSION%&status=%ITEM_STATUS%&appID=%7Bec8030f7-c20a-464f-9b0e-13a3a9e97384%7D&appVersion=%APP_VERSION%&appOS=%APP_OS%&appABI=%APP_ABI%&locale=%APP_LOCALE%&currentAppVersion=%CURRENT_APP_VERSION%&updateType=%UPDATE_TYPE%&compatMode=%COMPATIBILITY_MODE%");
pref("extensions.update.background.url", "https://versioncheck-bg.addons.mozilla.org/update/VersionCheck.php?reqVersion=%REQ_VERSION%&id=%ITEM_ID%&version=%ITEM_VERSION%&maxAppVersion=%ITEM_MAXAPPVERSION%&status=%ITEM_STATUS%&appID=%7Bec8030f7-c20a-464f-9b0e-13a3a9e97384%7D&appVersion=%APP_VERSION%&appOS=%APP_OS%&appABI=%APP_ABI%&locale=%APP_LOCALE%&currentAppVersion=%CURRENT_APP_VERSION%&updateType=%UPDATE_TYPE%&compatMode=%COMPATIBILITY_MODE%");
pref("privacy.authPromptSpoofingProtection", true);
pref("privacy.trackingprotection.cryptomining.enabled", true);
// Containers: Gecko's ContextualIdentityService keeps the list. Never turn
// this off at runtime: Gecko then closes every container tab and deletes
// all container data.
pref("privacy.userContext.enabled", true);
pref("privacy.trackingprotection.fingerprinting.enabled", true);
pref("privacy.trackingprotection.harmfuladdon.enabled", true);
pref("privacy.globalprivacycontrol.pbmode.enabled", true);

// --- Performance: one preallocated content process (firefox.js keeps 3) -----
// With site isolation a new site's document moves to a new content process
// when its response arrives. Without a spare process Gecko starts one then:
// ~320 ms before the page's first subresource request (amazon.com,
// 2026-12-12, vs ~80 ms in Firefox). One spare keeps that speed for the
// common case at the memory of one idle content process.
pref("dom.ipc.processPrelaunch.enabled", true);
pref("dom.ipc.processPrelaunch.fission.number", 1);

// The "web" remote type holds about:dalinira-newtab, the only non-isolated
// web content here (Fission sites use webIsolated and are unaffected; see
// ContentParent::GetMaxProcessCount / GetMaxWebProcessCount). By default it
// opens up to 8 processes, one per New Tab, each decoding the wallpaper again
// (~35-50 MB each, measured 2026-12-22). One shared process is enough.
pref("dom.ipc.processCount", 1);

// Back/forward cache: Gecko's -1 default sizes it from RAM (8 on 16 GB); each
// cached page keeps its whole DOM and, with Fission, its process alive.
pref("browser.sessionhistory.max_total_viewers", 4);

// --- Network: a configured proxy is never bypassed --------------------------
// Gecko lets its own services go DIRECT when a proxy fails: Remote Settings
// retries a failed proxied request with bypassProxy (services/settings/
// Utils.sys.mjs, honoured while network.proxy.allow_bypass is true), and
// "be conservative" system requests fail over to DIRECT
// (nsHttpChannel::ProxyFailover, network.proxy.failover_direct). With a proxy
// configured, every host request now uses it or fails; with no proxy neither
// pref has any effect.
pref("network.proxy.allow_bypass", false);
pref("network.proxy.failover_direct", false);

// --- Prototype: no data upload, no background updates ----------------------
pref("datareporting.healthreport.uploadEnabled", false);
pref("datareporting.policy.dataSubmissionEnabled", false);
pref("toolkit.telemetry.enabled", false);
// app.update.enabled is ignored by this Gecko. DisableAppUpdate is applied
// by the stock policy engine using our application policy modules; the
// launcher supplies its profile-local alternatePath before engine startup.

// --- Prototype diagnostics (logging only; no security effect) ---------------
pref("browser.dom.window.dump.enabled", true);
pref("devtools.console.stdout.chrome", true);

// Route content window requests into the host's native browserDOMWindow tab
// implementation. Gecko still enforces its popup/user-activation policy.
pref("browser.link.open_newwindow", 3);
pref("browser.link.open_newwindow.restriction", 0);

// M3-B6 downloads: Gecko never saves or opens a download itself. Every
// download asks the helper-app dialog, which the host replaces (core.js) to
// hand it to DaliNira's download manager; no type is saved or opened
// silently, PDFs are not handled internally, and the transfer's temporary
// file stays in the host's private TMPDIR.
pref("browser.download.always_ask_before_handling_new_types", true);
pref("browser.download.start_downloads_in_tmp_dir", true);
pref("browser.download.useDownloadDir", false);
pref("browser.download.open_pdf_attachments_inline", false);
pref("browser.helperApps.neverAsk.saveToDisk", "");
pref("browser.helperApps.neverAsk.openFile", "");
// The PDF viewer (pdf.js, pdfviewer.js) stays off until DaliNira's live
// "Open PDFs in DaliNira" setting turns it on; a PDF never runs scripts or
// XFA forms, and the viewer follows the system light/dark theme.
pref("pdfjs.disabled", true);
pref("pdfjs.enableScripting", false);
pref("pdfjs.enableXfa", false);
pref("pdfjs.viewerCssTheme", 0);

// M3-B6 find in page: results go to DaliNira's find bar; no system sound.
pref("accessibility.typeaheadfind.enablesound", false);

// M3-B6 permissions: decided by DaliNira (core.js), never granted without
// asking; camera/microphone/screen capture are denied.
pref("media.navigator.permission.disabled", false);
pref("geo.prompt.testing", false);
pref("geo.prompt.testing.allow", false);
// No network location service: Gecko's default is Google's, which needs an
// API key DaliNira does not ship (and would receive Wi-Fi scans). A granted
// geolocation request uses the system's location service, if any.
pref("geo.provider.network.url", "");

// --- DRM / EME & GMP Widevine CDM (opt-in, user-controlled) -----------------
// DRM is OFF by default and requires explicit user opt-in plus per-site
// approval via MediaKeySystemAccessPermissionRequest (media-key-system-access).
// Firefox's browser/defaults/preferences/firefox.js is not loaded for this app,
// so the GMP provider and Widevine metadata preferences are declared explicitly
// here. Background auto-update stays off so DaliNira never phones out for CDMs
// until the user explicitly requests installation or an update check.
pref("media.eme.enabled", false);
pref("media.eme.require-app-approval", true);
pref("media.gmp-provider.enabled", true);
pref("media.gmp-widevinecdm.visible", true);
pref("media.gmp-widevinecdm.enabled", false);
// Gecko's GMPWrapper reads autoupdate only when it has a *user* value
// (prefHasUserValue); otherwise it follows the extensions auto-update default,
// so AddonManager's background update could still fetch the CDM. Sticky keeps
// the user value that drm.js writes at startup even though it equals the default.
sticky_pref("media.gmp-widevinecdm.autoupdate", false);
pref("media.gmp-widevinecdm.chromium-guid", "oimompecagnajdejgnnjijobebaeigek");
pref("media.gmp-widevinecdm.allow-chromium-update", true);
pref("media.gmp-widevinecdm.force-chromium-update", false);
pref("media.gmp-widevinecdm.force-chromium-beta", false);
pref("media.gmp-manager.chromium-update-url", "https://update.googleapis.com/service/update2/crx?response=redirect&x=id%3D%GUID%%26uc&acceptformat=crx3&updaterversion=999");
pref("media.gmp-manager.updateEnabled", false);
pref("media.gmp-manager.allowLocalSources", true);
pref("media.gmp.insecure.allow", false);
// Keep OpenH264 hidden/non-autoupdating so enabling GMPProvider does not trigger
// unsolicited third-party plugin downloads at startup.
pref("media.gmp-gmpopenh264.visible", false);
pref("media.gmp-gmpopenh264.enabled", false);
sticky_pref("media.gmp-gmpopenh264.autoupdate", false);

// Element fullscreen (fullscreen-v1, fullscreen.js): the display window is a
// native child of DaliNira's window, so Gecko never resizes its widget
// itself. The page's document and the host's chrome document enter DOM
// fullscreen only, and DaliNira takes its own window fullscreen.
pref("full-screen-api.ignore-widgets", true);
pref("full-screen-api.transition-duration.enter", "0 0");
pref("full-screen-api.transition-duration.leave", "0 0");
// DaliNira owns Linux MPRIS2 integration natively on the Qt side
// (DngMediaControl -> MprisService). Keep Gecko's built-in MPRIS handler off
// so it never competes on D-Bus or clears artwork/CanSeek on YouTube.
pref("media.hardwaremediakeys.enabled", false);

// Content JS console output stays off in normal runs to avoid per-page stdout
// I/O overhead (e.g. YouTube web app).
pref("devtools.console.stdout.content", false);
