/* Opt-in DRM / EME & Google Widevine CDM controller for DaliNira Gecko Host (drm-v1).
 *
 * Security & privacy invariants:
 * - DRM is OFF by default (media.eme.enabled = false, media.gmp-widevinecdm.enabled = false).
 * - Per-site approval is enforced by Gecko (media.eme.require-app-approval = true)
 *   through core.js's nsIContentPermissionPrompt ("media-key-system-access").
 * - When DRM is OFF (the default) or in Tor mode (dalinira.tor.mode = true), zero
 *   network requests are made for Widevine and no automatic downloads or updates run.
 * - When the user explicitly enables DRM (in Settings or via a site permission prompt),
 *   missing Widevine is installed automatically, and on subsequent normal-session startups
 *   while DRM remains ON, a non-blocking compatible update check runs automatically.
 * - Downloads use Gecko's official GMPInstallManager (Balrog ContentSignature +
 *   official Google CRX3 URLs + SHA-512 hash verification + GMPExtractor.worker.js).
 * - Linux GMP seccomp-bpf sandboxing (plugin-container / SetMediaPluginSandbox) is
 *   preserved and never weakened.
 * - In Tor mode (dalinira.tor.mode = true), this module stays completely inert.
 */
"use strict";

const DngDrm = (() => {
  const feature = "drm-v1";
  const WIDEVINE_ID = "gmp-widevinecdm";
  const ALLOWED_EME_STATUSES = new Set([
    "api-disabled",
    "cdm-disabled",
    "cdm-not-installed",
    "cdm-not-supported",
    "cdm-created",
    "available",
  ]);
  const VALID_KEY_SYSTEM = /^[a-zA-Z0-9._-]{1,128}$/;
  const STARTUP_UPDATE_INTERVAL_SEC = 24 * 60 * 60;
  // GMPWrapper honours these only as user values (see dng-host.js sticky_pref).
  const GMP_AUTOUPDATE_PREFS = ["media.gmp-widevinecdm.autoupdate", "media.gmp-gmpopenh264.autoupdate"];

  let enabled = false;
  let installed = false;
  let startupUpdateChecked = false;
  let busyOp = ""; // "", "installing", "checking"
  let lastError = "";
  let availableVersion = "";
  let updateAvailable = false;
  const reportedByDoc = new Map(); // tabId -> { documentId, statuses: Set }

  function isTorMode() {
    try {
      return Services.prefs.getBoolPref("dalinira.tor.mode", false);
    } catch (_) {
      return true;
    }
  }

  function gmpModules() {
    const { GMPPrefs, GMPUtils } = ChromeUtils.importESModule("resource://gre/modules/GMPUtils.sys.mjs");
    const { GMPInstallManager } = ChromeUtils.importESModule("resource://gre/modules/GMPInstallManager.sys.mjs");
    const { AddonManager } = ChromeUtils.importESModule("resource://gre/modules/AddonManager.sys.mjs");
    return { GMPPrefs, GMPUtils, GMPInstallManager, AddonManager };
  }

  function gmpService() {
    return Cc["@mozilla.org/gecko-media-plugin-service;1"].getService(Ci.mozIGeckoMediaPluginChromeService);
  }

  function isPlatformSupported(GMPUtils) {
    try {
      return !!GMPUtils._isPluginSupported({ id: WIDEVINE_ID, isEME: true });
    } catch (_) {
      return false;
    }
  }

  function widevineDirectoryFor(version) {
    if (!version || /[\\/]|\.\./.test(version)) {
      return "";
    }
    try {
      const profDir = Services.dirsvc.get("ProfD", Ci.nsIFile).path;
      return PathUtils.join(profDir, WIDEVINE_ID, version);
    } catch (_) {
      return "";
    }
  }

  async function inspectInstalledFiles(version) {
    const dir = widevineDirectoryFor(version);
    if (!dir) {
      return { exists: false, valid: false, reason: "missing-version" };
    }
    const libPath = PathUtils.join(dir, "libwidevinecdm.so");
    const manifestPath = PathUtils.join(dir, "manifest.json");
    try {
      const libStat = await IOUtils.stat(libPath);
      const manifestStat = await IOUtils.stat(manifestPath);
      if (libStat.type !== "regular" || libStat.size <= 0 || manifestStat.type !== "regular" || manifestStat.size <= 0) {
        return { exists: false, valid: false, reason: "corrupted-files" };
      }
      const raw = await IOUtils.readUTF8(manifestPath);
      const manifest = JSON.parse(raw);
      if (!manifest || typeof manifest !== "object" || typeof manifest.version !== "string" || !manifest.version) {
        return { exists: true, valid: false, reason: "corrupted-manifest" };
      }
      return { exists: true, valid: true, dir, manifestVersion: manifest.version };
    } catch (_) {
      return { exists: false, valid: false, reason: "missing-or-corrupted-files" };
    }
  }

  async function ensureGmpProviderReady(AddonManager) {
    try {
      await AddonManager.readyPromise;
    } catch (_) {}
    try {
      // Trigger GMPProvider loading/registration if no content process has fired
      // ipc:first-content-process-created yet.
      if (!AddonManager.hasProvider("GMPProvider")) {
        ChromeUtils.importESModule("resource://gre/modules/addons/GMPProvider.sys.mjs");
        Services.obs.notifyObservers(null, "ipc:first-content-process-created");
      }
    } catch (_) {}
  }

  async function buildStatus() {
    const sandboxed = !Services.env.exists("MOZ_DISABLE_GMP_SANDBOX");
    if (isTorMode()) {
      return {
        supported: false,
        enabled: false,
        widevineEnabled: false,
        installed: false,
        valid: false,
        state: "tor-blocked",
        version: "",
        availableVersion: "",
        updateAvailable: false,
        sandboxed,
        lastError: "tor-mode-blocked",
        lastUpdated: 0,
        lastChecked: 0,
      };
    }

    const { GMPPrefs, GMPUtils } = gmpModules();
    const supported = isPlatformSupported(GMPUtils);
    const emeEnabled = Services.prefs.getBoolPref("media.eme.enabled", false);
    const widevineEnabled = GMPPrefs.getBool(GMPPrefs.KEY_PLUGIN_ENABLED, false, WIDEVINE_ID);
    const version = GMPPrefs.getString(GMPPrefs.KEY_PLUGIN_VERSION, "", WIDEVINE_ID) || "";
    const abi = GMPPrefs.getString(GMPPrefs.KEY_PLUGIN_ABI, "", WIDEVINE_ID) || "";
    const expectedAbi = GMPUtils._expectedABI({ id: WIDEVINE_ID });
    const lastUpdated = Math.max(0, GMPPrefs.getInt(GMPPrefs.KEY_PLUGIN_LAST_UPDATE, 0, WIDEVINE_ID));
    const lastChecked = Math.max(0, GMPPrefs.getInt(GMPPrefs.KEY_UPDATE_LAST_CHECK, 0));

    let state = "not-installed";
    let isInstalled = false;
    let valid = false;
    let err = lastError;

    if (!supported) {
      state = "unsupported";
    } else if (busyOp === "installing") {
      state = "installing";
    } else if (busyOp === "checking") {
      state = "checking";
    } else if (version) {
      if (abi && expectedAbi && abi !== expectedAbi) {
        state = "incompatible";
        err = err || "abi-mismatch";
      } else {
        const files = await inspectInstalledFiles(version);
        if (files.valid) {
          isInstalled = true;
          valid = true;
          state = emeEnabled && widevineEnabled ? "installed" : "disabled";
        } else {
          state = "corrupted";
          err = err || files.reason || "corrupted-installation";
        }
      }
    } else if (err) {
      state = "error";
    }

    return {
      supported,
      enabled: emeEnabled,
      widevineEnabled,
      installed: isInstalled,
      valid,
      state,
      version: isInstalled ? version : "",
      availableVersion: availableVersion.slice(0, 64),
      updateAvailable: !!updateAvailable,
      sandboxed,
      lastError: String(err || "").slice(0, 160),
      lastUpdated,
      lastChecked,
    };
  }

  async function publishStatus() {
    if (!enabled || isTorMode() || !DngIpc.connected || DngIpc.protocol !== 3) {
      return;
    }
    try {
      const status = await buildStatus();
      DngIpc.send("drm-status", status);
    } catch (_) {}
  }

  function sanitizeErrorReason(err) {
    if (!err) return "unknown-error";
    if (typeof err === "string") return err.slice(0, 160);
    if (typeof err === "object") {
      if (typeof err.type === "string" && err.type) {
        const detail = typeof err.status === "number" && err.status > 0 ? `${err.type}:http-${err.status}` : err.type;
        return detail.slice(0, 160);
      }
      if (typeof err.message === "string" && err.message) {
        return err.message.slice(0, 160);
      }
    }
    return String(err).slice(0, 160);
  }

  async function installWidevine() {
    if (isTorMode()) throw new Error("tor-mode-blocked");
    if (busyOp) throw new Error("operation-in-progress");

    const { GMPPrefs, GMPUtils, GMPInstallManager, AddonManager } = gmpModules();
    if (!isPlatformSupported(GMPUtils)) throw new Error("unsupported-platform");

    busyOp = "installing";
    lastError = "";
    await publishStatus();

    const installManager = new GMPInstallManager();
    try {
      await ensureGmpProviderReady(AddonManager);
      Services.prefs.setBoolPref("media.gmp-provider.enabled", true);
      Services.prefs.setBoolPref("media.gmp-widevinecdm.visible", true);
      Services.prefs.setBoolPref("media.gmp-widevinecdm.enabled", true);
      Services.prefs.setBoolPref("media.eme.enabled", true);
      Services.prefs.setBoolPref("media.gmp-manager.updateEnabled", true);

      const { addons } = await installManager.checkForAddons();
      const widevine = Array.isArray(addons) ? addons.find(a => a && a.id === WIDEVINE_ID) : null;
      if (!widevine) {
        throw new Error("cdm-unavailable");
      }
      if (!widevine.isValid) {
        throw new Error("cdm-invalid-metadata");
      }

      const currentVersion = GMPPrefs.getString(GMPPrefs.KEY_PLUGIN_VERSION, "", WIDEVINE_ID) || "";
      const currentFiles = currentVersion ? await inspectInstalledFiles(currentVersion) : { valid: false };
      const needsInstall = !currentFiles.valid || !widevine.isInstalled ||
        (currentVersion && Services.vc.compare(widevine.version, currentVersion) > 0);

      if (needsInstall) {
        if (widevine.usedFallback && currentFiles.valid && currentVersion &&
            Services.vc.compare(widevine.version, currentVersion) <= 0) {
          // Never downgrade a newer valid CDM from fallback metadata.
        } else {
          await installManager.installAddon(widevine);
        }
      }

      const finalVersion = GMPPrefs.getString(GMPPrefs.KEY_PLUGIN_VERSION, "", WIDEVINE_ID) || "";
      const verified = await inspectInstalledFiles(finalVersion);
      if (!verified.valid) {
        throw new Error(verified.reason || "cdm-verification-failed");
      }

      // Ensure the GMP service knows about the verified plugin directory immediately.
      try {
        gmpService().addPluginDirectory(verified.dir);
      } catch (_) {}

      availableVersion = finalVersion;
      updateAvailable = false;
      lastError = "";
    } catch (e) {
      lastError = sanitizeErrorReason(e);
    } finally {
      try { Services.prefs.setBoolPref("media.gmp-manager.updateEnabled", false); } catch (_) {}
      try { installManager.uninit(); } catch (_) {}
      busyOp = "";
      await publishStatus();
    }
    return buildStatus();
  }

  async function checkUpdates(installIfAvailable = false, silentOnFailure = false) {
    if (isTorMode()) throw new Error("tor-mode-blocked");
    if (busyOp) throw new Error("operation-in-progress");

    const { GMPPrefs, GMPUtils, GMPInstallManager, AddonManager } = gmpModules();
    if (!isPlatformSupported(GMPUtils)) throw new Error("unsupported-platform");

    busyOp = "checking";
    if (!silentOnFailure) {
      lastError = "";
    }
    await publishStatus();

    const installManager = new GMPInstallManager();
    try {
      await ensureGmpProviderReady(AddonManager);
      Services.prefs.setBoolPref("media.gmp-manager.updateEnabled", true);
      const { addons } = await installManager.checkForAddons();
      const widevine = Array.isArray(addons) ? addons.find(a => a && a.id === WIDEVINE_ID) : null;
      const now = Math.round(Date.now() / 1000);
      GMPPrefs.setInt(GMPPrefs.KEY_UPDATE_LAST_CHECK, now);

      if (!widevine || !widevine.isValid) {
        throw new Error("cdm-unavailable");
      }

      const currentVersion = GMPPrefs.getString(GMPPrefs.KEY_PLUGIN_VERSION, "", WIDEVINE_ID) || "";
      const currentFiles = currentVersion ? await inspectInstalledFiles(currentVersion) : { valid: false };
      const newer = !currentFiles.valid || !currentVersion || Services.vc.compare(widevine.version, currentVersion) > 0;
      availableVersion = widevine.version || "";
      updateAvailable = newer && !(widevine.usedFallback && currentFiles.valid && currentVersion &&
        Services.vc.compare(widevine.version, currentVersion) <= 0);

      if (installIfAvailable && updateAvailable) {
        busyOp = "installing";
        await publishStatus();
        Services.prefs.setBoolPref("media.gmp-widevinecdm.visible", true);
        Services.prefs.setBoolPref("media.gmp-widevinecdm.enabled", true);
        Services.prefs.setBoolPref("media.eme.enabled", true);
        await installManager.installAddon(widevine);
        const finalVersion = GMPPrefs.getString(GMPPrefs.KEY_PLUGIN_VERSION, "", WIDEVINE_ID) || "";
        const verified = await inspectInstalledFiles(finalVersion);
        if (!verified.valid) {
          throw new Error(verified.reason || "cdm-verification-failed");
        }
        try { gmpService().addPluginDirectory(verified.dir); } catch (_) {}
        availableVersion = finalVersion;
        updateAvailable = false;
      }
      lastError = "";
    } catch (e) {
      if (!silentOnFailure) {
        lastError = sanitizeErrorReason(e);
      }
    } finally {
      try { Services.prefs.setBoolPref("media.gmp-manager.updateEnabled", false); } catch (_) {}
      try { installManager.uninit(); } catch (_) {}
      busyOp = "";
      await publishStatus();
    }
    return buildStatus();
  }

  async function runStartupAutoUpdate() {
    if (!enabled || isTorMode() || busyOp || startupUpdateChecked) {
      return;
    }
    const emeEnabled = Services.prefs.getBoolPref("media.eme.enabled", false);
    const widevineEnabled = Services.prefs.getBoolPref("media.gmp-widevinecdm.enabled", false);
    if (!emeEnabled || !widevineEnabled) {
      return;
    }
    startupUpdateChecked = true;
    // Like Firefox, ask Balrog/Google at most once a day while a valid CDM is
    // installed. A missing or broken CDM is repaired at once.
    const { GMPPrefs } = gmpModules();
    const version = GMPPrefs.getString(GMPPrefs.KEY_PLUGIN_VERSION, "", WIDEVINE_ID) || "";
    const files = version ? await inspectInstalledFiles(version) : { valid: false };
    const lastChecked = Math.max(0, GMPPrefs.getInt(GMPPrefs.KEY_UPDATE_LAST_CHECK, 0));
    const sinceLastCheck = Math.round(Date.now() / 1000) - lastChecked;
    if (files.valid && lastChecked > 0 && sinceLastCheck >= 0 && sinceLastCheck < STARTUP_UPDATE_INTERVAL_SEC) {
      return;
    }
    if (!enabled || isTorMode() || busyOp) {
      return;
    }
    // Non-blocking opt-in startup update: only runs when DRM is already ON in a normal
    // session. Offline/transient network failures never break existing valid CDM playback.
    await checkUpdates(true, true);
  }

  async function removeWidevine() {
    if (isTorMode()) throw new Error("tor-mode-blocked");
    if (busyOp) throw new Error("operation-in-progress");

    const { GMPPrefs, AddonManager } = gmpModules();
    try {
      await ensureGmpProviderReady(AddonManager);
      const version = GMPPrefs.getString(GMPPrefs.KEY_PLUGIN_VERSION, "", WIDEVINE_ID) || "";
      const dir = widevineDirectoryFor(version);
      if (dir) {
        try {
          gmpService().removeAndDeletePluginDirectory(dir, true);
        } catch (_) {}
      }
      // Best-effort cleanup of the profile's gmp-widevinecdm directory.
      try {
        const rootDir = PathUtils.join(Services.dirsvc.get("ProfD", Ci.nsIFile).path, WIDEVINE_ID);
        if (await IOUtils.exists(rootDir)) {
          await IOUtils.remove(rootDir, { recursive: true, ignoreAbsent: true });
        }
      } catch (_) {}

      GMPPrefs.setBool(GMPPrefs.KEY_PLUGIN_ENABLED, false, WIDEVINE_ID);
      GMPPrefs.reset(GMPPrefs.KEY_PLUGIN_VERSION, WIDEVINE_ID);
      GMPPrefs.reset(GMPPrefs.KEY_PLUGIN_HASHVALUE, WIDEVINE_ID);
      GMPPrefs.reset(GMPPrefs.KEY_PLUGIN_ABI, WIDEVINE_ID);
      GMPPrefs.reset(GMPPrefs.KEY_PLUGIN_LAST_UPDATE, WIDEVINE_ID);
      GMPPrefs.reset(GMPPrefs.KEY_PLUGIN_LAST_DOWNLOAD, WIDEVINE_ID);
      GMPPrefs.reset(GMPPrefs.KEY_PLUGIN_LAST_DOWNLOAD_FAIL_REASON, WIDEVINE_ID);
      GMPPrefs.reset(GMPPrefs.KEY_PLUGIN_LAST_INSTALL_FAIL_REASON, WIDEVINE_ID);
      lastError = "";
      availableVersion = "";
      updateAvailable = false;
    } catch (e) {
      lastError = sanitizeErrorReason(e);
    }
    await publishStatus();
    return buildStatus();
  }

  function webOriginFrom(windowGlobal) {
    const principal = windowGlobal?.documentPrincipal;
    if (!principal || principal.isSystemPrincipal || !principal.isContentPrincipal) {
      return "";
    }
    if (!(principal.schemeIs("https") || principal.schemeIs("http"))) {
      return "";
    }
    const origin = principal.originNoSuffix || "";
    return origin.length > 0 && origin.length <= 2048 ? origin : "";
  }

  function onMediaKeysRequest(browser, windowGlobal, keySystem, status) {
    if (isTorMode() || !enabled || !DngIpc.connected || DngIpc.protocol !== 3) {
      return;
    }
    if (!ALLOWED_EME_STATUSES.has(status)) {
      return;
    }
    // ClearKey is W3C's unencrypted test key system, not proprietary DRM.
    if (keySystem === "org.w3.clearkey") {
      return;
    }
    if (keySystem && !VALID_KEY_SYSTEM.test(keySystem)) {
      return;
    }
    const tab = DngTabs.tabForBrowser(browser);
    if (!tab || tab.crashed) {
      return;
    }
    const origin = webOriginFrom(windowGlobal);
    if (!origin) {
      return;
    }
    const documentId = String(windowGlobal?.innerWindowId || DngTabs.documentId(tab) || "");
    if (!documentId || documentId.length > 64) {
      return;
    }

    // Deduplicate identical statuses for the same tab document so polling scripts
    // do not flood IPC or re-trigger prompts endlessly.
    let seen = reportedByDoc.get(tab.id);
    if (!seen || seen.documentId !== documentId) {
      seen = { documentId, statuses: new Set() };
      reportedByDoc.set(tab.id, seen);
    }
    if (seen.statuses.has(status)) {
      return;
    }
    seen.statuses.add(status);

    DngIpc.send("drm-event", {
      tabId: tab.id,
      documentId,
      origin,
      keySystem: keySystem || "com.widevine.alpha",
      status,
    });
  }

  const observer = {
    observe(subject, topic, data) {
      if (isTorMode()) return;
      if (topic === "gmp-plugin-crash") {
        lastError = "gmp-crashed";
        publishStatus().catch(() => {});
        const activeTab = DngTabs.active;
        if (enabled && activeTab && !activeTab.crashed && DngIpc.connected && DngIpc.protocol === 3) {
          const wg = activeTab.browser?.browsingContext?.currentWindowGlobal;
          const origin = webOriginFrom(wg);
          const documentId = String(wg?.innerWindowId || DngTabs.documentId(activeTab) || "");
          if (origin && documentId && documentId.length <= 64) {
            DngIpc.send("drm-event", {
              tabId: activeTab.id,
              documentId,
              origin,
              keySystem: "com.widevine.alpha",
              status: "gmp-crashed",
            });
          }
        }
        return;
      }
      if (topic === "nsPref:changed") {
        publishStatus().catch(() => {});
      }
    },
  };

  function install() {
    if (installed || isTorMode()) return;
    installed = true;
    // Pin background GMP auto-update off as a user value, so AddonManager's
    // periodic check (which runs when extension auto-update is on) never
    // downloads or updates a CDM; only this module's scoped checks do.
    for (const pref of GMP_AUTOUPDATE_PREFS) {
      try { Services.prefs.setBoolPref(pref, false); } catch (_) {}
    }
    try {
      ChromeUtils.registerWindowActor("DaliNiraEncryptedMedia", {
        safeForUntrustedWebProcess: true,
        allFrames: true,
        includeChrome: false,
        messageManagerGroups: ["browsers"],
        parent: { esModuleURI: "chrome://dng/content/DaliNiraEncryptedMediaParent.sys.mjs" },
        child: {
          esModuleURI: "chrome://dng/content/DaliNiraEncryptedMediaChild.sys.mjs",
          observers: ["mediakeys-request"],
        },
      });
    } catch (e) {
      console.warn("DngDrm: actor registration failed:", e);
    }
    for (const pref of [
      "media.eme.enabled",
      "media.gmp-widevinecdm.enabled",
      "media.gmp-widevinecdm.version",
    ]) {
      try { Services.prefs.addObserver(pref, observer); } catch (_) {}
    }
    try { Services.obs.addObserver(observer, "gmp-plugin-crash"); } catch (_) {}
  }

  function retire(tab) {
    if (tab) reportedByDoc.delete(tab.id);
  }

  function negotiate(features) {
    enabled = !isTorMode() && Array.isArray(features) && features.includes(feature);
    if (enabled) {
      // Register already-installed Widevine on session start. Network update check runs
      // ONLY when the user has already opted into DRM (never when DRM is OFF, never in Tor).
      const { AddonManager } = gmpModules();
      ensureGmpProviderReady(AddonManager)
        .then(() => publishStatus())
        .then(() => {
          if (enabled && !isTorMode() &&
              Services.prefs.getBoolPref("media.eme.enabled", false) &&
              Services.prefs.getBoolPref("media.gmp-widevinecdm.enabled", false)) {
            setTimeout(() => { runStartupAutoUpdate().catch(() => {}); }, 2500);
          }
        })
        .catch(() => {});
    }
  }

  return {
    feature,
    get enabled() { return enabled; },
    install,
    negotiate,
    retire,
    onMediaKeysRequest,
    getStatus: buildStatus,
    installWidevine,
    checkUpdates,
    removeWidevine,
  };
})();
window.DngDrm = DngDrm;
