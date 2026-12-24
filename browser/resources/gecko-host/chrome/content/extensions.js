/* WebExtensions in the DaliNira Gecko host: signed extensions only, as
 * DaliNiraExtensionPolicy.sys.mjs allows them (its tested list by default,
 * every signed extension once the user allows it, none in a Tor profile).
 * Every allowed extension is handled alike; no code path here names one
 * extension.
 * - addons.mozilla.org's "Add to Firefox" (mozAddonManager or its .xpi
 *   links) reaches DaliNira's own consent dialog; installs from any other
 *   web page are refused (onPermissionPrompt).
 *
 * - Every install or update of an extension the policy does not allow is
 *   cancelled before it is written (onInstallStarted returning false).
 * - At startup, an active extension the policy does not allow is disabled
 *   (a profile edited outside DaliNira), and in a Tor profile every
 *   extension is disabled. Built-in and system add-ons are Gecko's own and
 *   are left alone.
 * - Signatures are verified by Gecko's AddonManager against the AMO root
 *   (xpinstall.signatures.required); an install is accepted only once Gecko
 *   reports the add-on as signed.
 * - Bundled extensions (<app>/distribution/extensions/<id>.xpi, Mozilla
 *   signed; today uBlock Origin) are preinstalled once into a profile through
 *   AddonManager's signed install path, so Gecko's update mechanism can
 *   upgrade them in place while preserving user settings. Gecko's own
 *   distribution installer is off (dng-host.js extensions.installDistroAddons).
 * - The user may install an allowed, signed extension from an .xpi file
 *   (prepareFileInstall / commitFileInstall): Gecko's signed install path,
 *   the permissions confirmed by the user in between.
 * - Any extension may be removed. A removed extension is recorded in the
 *   profile (dalinira.extensions.removed.<id>) and is never preinstalled
 *   again.
 * - The embedder sees one generic inventory (extensions-list) and generic
 *   update notices (extension-update, with the add-on id).
 * - Firefox themes (static: colors and images, no code) may be installed
 *   from addons.mozilla.org or a file when Mozilla signed them, never in a
 *   Tor profile; the extension allow list does not apply to them. The
 *   inventory reports each theme's colors; DaliNira paints its own tab
 *   strip, toolbar and address bar with the active one. The worn theme's
 *   images (PNG/APNG, JPEG, GIF, WebP; never SVG) are written, bounded, to
 *   <profile>/dng-theme/<32 hex> when DaliNira asks (exportThemeImages):
 *   the only place it reads them from.
 */
"use strict";
const DngExtensions = (() => {
  const { DaliNiraExtensionPolicy, UBLOCK_ORIGIN_ID, POLICY_MODES, POLICY_PREF } = ChromeUtils.importESModule(
    "chrome://dng/content/DaliNiraExtensionPolicy.sys.mjs"
  );
  const { DaliNiraHostRegistry } = ChromeUtils.importESModule("chrome://dng/content/DaliNiraHostRegistry.sys.mjs");
  const { AddonManager } = ChromeUtils.importESModule("resource://gre/modules/AddonManager.sys.mjs");
  const { ExtensionPermissions } = ChromeUtils.importESModule("resource://gre/modules/ExtensionPermissions.sys.mjs");
  const { NetUtil: DngExtensionsNetUtil } = ChromeUtils.importESModule("resource://gre/modules/NetUtil.sys.mjs");
  const { ExtensionParent: DngExtensionParent } = ChromeUtils.importESModule(
    "resource://gre/modules/ExtensionParent.sys.mjs");
  const SIGNED = new Set([AddonManager.SIGNEDSTATE_SIGNED, AddonManager.SIGNEDSTATE_PRELIMINARY]);
  // Per add-on id. "preinstalled": a bundled extension was installed into this
  // profile once (also written by older builds). "removed": the user removed
  // it. "approvedVersion": a version the user chose from an update notice.
  const PREINSTALLED_PREFIX = "dalinira.extensions.preinstalled.";
  const REMOVED_PREFIX = "dalinira.extensions.removed.";
  const APPROVED_PREFIX = "dalinira.extensions.approvedVersion.";
  // "policyDisabled": the policy (not the user) switched it off; it runs
  // again once the policy allows it.
  const POLICY_DISABLED_PREFIX = "dalinira.extensions.policyDisabled.";
  const PRIVATE_BROWSING_PERMS = { permissions: ["internal:privateBrowsingAllowed"], origins: [] };
  const MAX_EXTENSIONS = 32;
  const MAX_URL = 512;
  // One extension icon (a PNG) and all icons of one extensions-list frame
  // (base64): the IPC frame is at most 64 KiB.
  const ICON_MAX_BYTES = 16384;
  const ICON_LIST_BUDGET = 24576;

  const UPDATE_FIRST_CHECK_MS = 60 * 1000;
  const UPDATE_CHECK_INTERVAL_MS = 24 * 60 * 60 * 1000;

  let initializing = true;
  // Settled when the start-up set-up (sweep, bundled extensions) is over.
  let markInitialized = null;
  const initialized = new Promise(resolve => { markInitialized = resolve; });
  let changingAddon = false;
  let stateRevision = 0;
  // Manual update notices are used when Gecko is not applying updates in
  // the background. The last notice per extension is re-sent when the
  // embedder connects.
  const pendingUpdates = new Map();  // id -> AddonInstall of the offered version
  const updateNotices = new Map();   // id -> last notice
  const iconCache = new Map();       // id -> { key, data }

  function note(text) {
    dump("DNG-EXTENSIONS " + text + "\n");
  }
  // A Tor profile runs no extension, whatever else is set.
  function isTorProfileMode() {
    return DaliNiraExtensionPolicy.mode() === "tor";
  }
  function isExtension(addon) {
    return addon?.type === "extension" && !addon.isBuiltin && !addon.isSystem;
  }
  // A Firefox theme the user installed (Gecko's built-in themes are its own).
  function isTheme(addon) {
    return addon?.type === "theme" && !addon.isBuiltin && !addon.isSystem;
  }
  // A theme DaliNira may install or switch on: signed by Mozilla, never in a
  // Tor profile. Themes run no code, so the extension allow list does not
  // apply to them.
  function themeAllowed(addon) {
    return !!(addon?.type === "theme" && SIGNED.has(addon.signedState) && !isTorProfileMode());
  }
  // An extension the policy allows and Gecko verified as signed.
  function isManaged(addon) {
    return !!(isExtension(addon) && DaliNiraExtensionPolicy.allowed(addon.id) && SIGNED.has(addon.signedState));
  }
  const shortVersion = v => (typeof v === "string" ? v.slice(0, 64) : "");
  const boundedUrl = (url, prefix) =>
    (typeof url === "string" && url.length <= MAX_URL && url.startsWith(prefix) ? url : "");

  function connected() {
    return DngIpc.connected && DngIpc.protocol === 3;
  }

  // PNG icon URLs of an extension, best first: the manifest's icon nearest
  // 32 px, then its toolbar action's PNG icons (nearest 32 px first). Only
  // PNG is sent to DaliNira (never SVG, which Qt would have to interpret):
  // extensions whose manifest icon is an SVG (uBlock Origin) still ship PNG
  // toolbar icons.
  function pngIconUrls(addon) {
    const urls = [];
    const add = url => {
      if (typeof url !== "string" || !url) return;
      const path = url.split(/[?#]/)[0];
      if (/^(jar:file|file|moz-extension):/.test(url) && /\.png$/i.test(path) && !urls.includes(url)) urls.push(url);
    };
    try { add(AddonManager.getPreferredIconURL(addon, 32) || ""); } catch (e) {}
    try {
      const extension = addon.isActive
        ? WebExtensionPolicy.getByID(addon.id)?.extension || DngExtensionParent.GlobalManager.getExtension(addon.id)
        : null;
      const manifest = extension?.rawManifest || extension?.manifest;
      const action = manifest?.browser_action || manifest?.action || manifest?.page_action;
      const icon = action?.default_icon;
      const paths = typeof icon === "string" ? [[32, icon]]
        : icon && typeof icon === "object" ? Object.entries(icon).map(([size, path]) => [Number(size), path]) : [];
      paths.sort((a, b) => Math.abs(a[0] - 32) - Math.abs(b[0] - 32));
      for (const [, path] of paths) {
        if (typeof path === "string" && extension?.baseURI) add(extension.baseURI.resolve(path));
      }
    } catch (e) {}
    try {
      for (const url of Object.values(addon.icons || {})) add(url);
    } catch (e) {}
    return urls.slice(0, 6);
  }

  // The extension's own icon (nearest 32 px) as base64 PNG, read from its
  // package. Cached per id and version.
  async function iconData(addon) {
    const urls = pngIconUrls(addon);
    const key = String(addon.version) + "|" + urls.join(" ");
    const cached = iconCache.get(addon.id);
    if (cached?.key === key) return cached.data;
    let data = "";
    for (const url of urls) {
      data = await fetchPng(url);
      if (data) break;
    }
    iconCache.set(addon.id, { key, data });
    return data;
  }

  // A resource of an add-on package (at most maxBytes), as a string: bytes,
  // or text with a charset. "" when it is missing or larger.
  function fetchResource(url, maxBytes, contentPolicyType, charset) {
    return new Promise(resolve => {
      try {
        DngExtensionsNetUtil.asyncFetch({
          uri: url,
          loadUsingSystemPrincipal: true,
          contentPolicyType,
        }, (stream, status) => {
          try {
            const length = Components.isSuccessCode(status) ? stream.available() : 0;
            resolve(length && length <= maxBytes
              ? DngExtensionsNetUtil.readInputStreamToString(stream, length, charset ? { charset } : {}) : "");
          } catch (e) {
            resolve("");
          } finally {
            try { stream.close(); } catch (e) {}
          }
        });
      } catch (e) {
        resolve("");
      }
    });
  }
  async function fetchPng(url) {
    const bytes = await fetchResource(url, ICON_MAX_BYTES, Ci.nsIContentPolicy.TYPE_IMAGE, "");
    return bytes ? btoa(bytes) : "";
  }

  // --- Firefox themes: their colors, for DaliNira's own chrome. ---
  const MAX_THEMES = 16;
  const THEME_MANIFEST_MAX_BYTES = 256 * 1024;
  // The theme colors DaliNira reads (Firefox's theme.colors keys); legacy
  // names map to their current key.
  const THEME_COLOR_KEYS = [
    "frame", "frame_inactive", "tab_background_text", "tab_selected", "tab_text", "tab_line",
    "toolbar", "toolbar_text", "toolbar_field", "toolbar_field_text", "toolbar_field_border",
    "toolbar_field_focus", "toolbar_field_text_focus", "toolbar_field_border_focus",
    "toolbar_top_separator", "toolbar_bottom_separator", "popup", "popup_text", "popup_border",
    "sidebar", "sidebar_text", "icons", "ntp_background", "ntp_text",
  ];
  const LEGACY_THEME_COLORS = [["accentcolor", "frame"], ["textcolor", "tab_background_text"]];
  const themeCache = new Map();  // id -> { key, manifest }

  const hexByte = n => Math.max(0, Math.min(255, Math.round(Number(n)))).toString(16).padStart(2, "0");
  // One manifest color ("#abc", "rgb(...)", a CSS name or [r, g, b(, a)])
  // as "#rrggbb", or "#rrggbbaa" when it is translucent (a theme's image
  // shows through it); "" when it is not a color.
  function themeColor(value) {
    let rgba = null;
    if (Array.isArray(value)) {
      if ((value.length === 3 || value.length === 4) && value.every(n => typeof n === "number" && Number.isFinite(n)))
        rgba = { r: value[0], g: value[1], b: value[2], a: value.length === 4 ? value[3] : 1 };
    } else if (typeof value === "string" && value.length <= 64) {
      try { rgba = InspectorUtils.colorToRGBA(value); } catch (e) { rgba = null; }
      if (!rgba) {
        const hex = /^#([0-9a-f]{3}|[0-9a-f]{6})$/i.exec(value.trim());
        if (hex) {
          const digits = hex[1].length === 3 ? [...hex[1]].map(d => d + d).join("") : hex[1];
          rgba = { r: parseInt(digits.slice(0, 2), 16), g: parseInt(digits.slice(2, 4), 16),
            b: parseInt(digits.slice(4, 6), 16) };
        }
      }
    }
    if (!rgba) return "";
    const alpha = Number.isFinite(Number(rgba.a)) ? Math.max(0, Math.min(1, Number(rgba.a))) : 1;
    return "#" + hexByte(rgba.r) + hexByte(rgba.g) + hexByte(rgba.b) + (alpha < 1 ? hexByte(alpha * 255) : "");
  }
  function themeColors(theme) {
    const source = theme?.colors && typeof theme.colors === "object" ? theme.colors : {};
    const colors = {};
    for (const key of THEME_COLOR_KEYS) {
      const color = themeColor(source[key]);
      if (color) colors[key] = color;
    }
    for (const [legacy, key] of LEGACY_THEME_COLORS) {
      const color = colors[key] ? "" : themeColor(source[legacy]);
      if (color) colors[key] = color;
    }
    return colors;
  }
  // The theme's manifest.json from its package (active or not), cached per
  // id and version.
  async function themeManifest(addon) {
    let url = "";
    try { url = addon.getResourceURI("manifest.json").spec; } catch (e) {}
    const key = String(addon.version) + "|" + url;
    const cached = themeCache.get(addon.id);
    if (cached?.key === key) return cached.manifest;
    let manifest = null;
    if (url) {
      const text = await fetchResource(url, THEME_MANIFEST_MAX_BYTES, Ci.nsIContentPolicy.TYPE_OTHER, "UTF-8");
      manifest = parseManifestText(text);
    }
    themeCache.set(addon.id, { key, manifest });
    return manifest;
  }
  async function serializeTheme(addon) {
    const manifest = await themeManifest(addon);
    const theme = manifest?.theme && typeof manifest.theme === "object" ? manifest.theme : {};
    const images = theme.images && typeof theme.images === "object" ? theme.images : {};
    const scheme = theme.properties?.color_scheme;
    return {
      id: String(addon.id || "").slice(0, 128),
      name: String(addon.name || addon.id || "").slice(0, 128),
      version: String(addon.version || "").slice(0, 64),
      description: String(addon.description || "").slice(0, 256),
      active: !!addon.isActive,
      userDisabled: addon.userDisabled === true,
      signedVerified: SIGNED.has(addon.signedState),
      removable: !!(addon.permissions & AddonManager.PERM_CAN_UNINSTALL),
      colors: themeColors(theme),
      colorScheme: scheme === "light" || scheme === "dark" ? scheme : "",
      // DaliNira paints colors only; a theme's images are not shown.
      hasImage: !!(images.theme_frame || images.headerURL ||
        (Array.isArray(images.additional_backgrounds) && images.additional_backgrounds.length)),
    };
  }
  // --- The worn theme's images, for DaliNira to paint (exportThemeImages). ---
  const THEME_IMAGE_DIR = "dng-theme";
  const THEME_IMAGE_FILE = /^[0-9a-f]{32}$/;
  const THEME_IMAGE_MAX_BYTES = 8 * 1024 * 1024;
  const THEME_IMAGES_MAX_BYTES = 16 * 1024 * 1024;
  const THEME_IMAGES_MAX = 4;
  const THEME_ALIGNMENT = /^(left|center|right|top|bottom)( (left|center|right|top|bottom))?$/;
  const THEME_TILING = ["no-repeat", "repeat", "repeat-x", "repeat-y"];
  // A path inside the theme's package ("images/x.png"), or "".
  function themeImagePath(path) {
    if (typeof path !== "string" || !path || path.length > 256) return "";
    const clean = path.replace(/^\.\//, "");
    if (!/^[A-Za-z0-9._\-\/ ]+$/.test(clean) || clean.startsWith("/") ||
        clean.split("/").some(part => part === "" || part === "." || part === "..")) return "";
    return clean;
  }
  // The image formats DaliNira decodes, by their signature.
  function themeImageKind(bytes) {
    if (bytes.startsWith("\x89PNG\r\n\x1a\n")) return "png";
    if (bytes.startsWith("\xff\xd8\xff")) return "jpeg";
    if (bytes.startsWith("GIF87a") || bytes.startsWith("GIF89a")) return "gif";
    if (bytes.startsWith("RIFF") && bytes.slice(8, 12) === "WEBP") return "webp";
    return "";
  }
  // The theme Gecko wears: its header image (theme_frame, legacy headerURL)
  // and additional backgrounds with their alignment and tiling, written to
  // <profile>/dng-theme/<32 hex> (earlier files there removed first).
  async function exportThemeImages(id) {
    if (typeof id !== "string" || !id || id.length > 128) throw new Error("invalid-argument");
    const addon = await AddonManager.getAddonByID(id);
    if (!isTheme(addon) || !addon.isActive || !themeAllowed(addon)) throw new Error("extension-unavailable");
    const manifest = await themeManifest(addon);
    const theme = manifest?.theme && typeof manifest.theme === "object" ? manifest.theme : {};
    const images = theme.images && typeof theme.images === "object" ? theme.images : {};
    const properties = theme.properties && typeof theme.properties === "object" ? theme.properties : {};
    const wanted = [];
    const frame = themeImagePath(images.theme_frame || images.headerURL);
    if (frame) wanted.push({ path: frame, role: "frame", alignment: "right top", tiling: "no-repeat" });
    const extra = Array.isArray(images.additional_backgrounds) ? images.additional_backgrounds : [];
    const alignments = Array.isArray(properties.additional_backgrounds_alignment)
      ? properties.additional_backgrounds_alignment : [];
    const tilings = Array.isArray(properties.additional_backgrounds_tiling) ? properties.additional_backgrounds_tiling : [];
    extra.slice(0, THEME_IMAGES_MAX - wanted.length).forEach((value, index) => {
      const path = themeImagePath(value);
      if (!path) return;
      const alignment = typeof alignments[index] === "string" && THEME_ALIGNMENT.test(alignments[index])
        ? alignments[index] : "right top";
      const tiling = THEME_TILING.includes(tilings[index]) ? tilings[index] : "no-repeat";
      wanted.push({ path, role: "additional", alignment, tiling });
    });
    const dir = PathUtils.join(PathUtils.profileDir, THEME_IMAGE_DIR);
    await IOUtils.makeDirectory(dir, { ignoreExisting: true, permissions: 0o700 });
    for (const child of await IOUtils.getChildren(dir)) {
      if (THEME_IMAGE_FILE.test(PathUtils.filename(child))) await IOUtils.remove(child);
    }
    const written = [];
    let total = 0;
    for (const image of wanted) {
      let url = "";
      try { url = addon.getResourceURI(image.path).spec; } catch (e) {}
      if (!url) continue;
      const bytes = await fetchResource(url, THEME_IMAGE_MAX_BYTES, Ci.nsIContentPolicy.TYPE_IMAGE, "");
      const kind = bytes ? themeImageKind(bytes) : "";
      if (!kind || total + bytes.length > THEME_IMAGES_MAX_BYTES) {
        note("theme image skipped: " + image.path.slice(0, 80));
        continue;
      }
      total += bytes.length;
      const data = new Uint8Array(bytes.length);
      for (let i = 0; i < bytes.length; ++i) data[i] = bytes.charCodeAt(i) & 0xff;
      const file = newRequestId();
      await IOUtils.write(PathUtils.join(dir, file), data, { mode: "create" });
      written.push({ file, role: image.role, alignment: image.alignment, tiling: image.tiling, kind });
    }
    return { id: String(addon.id).slice(0, 128), version: shortVersion(String(addon.version || "")), images: written };
  }

  async function listThemes() {
    const themes = [];
    for (const addon of (await AddonManager.getAddonsByTypes(["theme"])).filter(isTheme).slice(0, MAX_THEMES)) {
      try { themes.push(await serializeTheme(addon)); } catch (e) {}
    }
    return themes;
  }

  function popupUrlFor(policy) {
    const manifest = policy?.extension?.manifest;
    const action = manifest?.browser_action || manifest?.action;
    const popup = typeof action?.default_popup === "string" ? action.default_popup : "";
    if (!popup) return "";
    try {
      return boundedUrl(policy.extension.baseURI.resolve(popup), policy.getURL(""));
    } catch (e) {
      return "";
    }
  }

  // An extension's API permissions and its site access (host permissions),
  // bounded for the IPC frame. Internal permissions are Gecko's own.
  function permissionLists(userPermissions) {
    const bounded = list => (Array.isArray(list) ? list : [])
      .filter(p => typeof p === "string" && p && !p.startsWith("internal:"))
      .slice(0, 32).map(p => p.slice(0, 160));
    return { permissions: bounded(userPermissions?.permissions), origins: bounded(userPermissions?.origins) };
  }
  const AUTO_UPDATE_NAMES = new Map([
    [AddonManager.AUTOUPDATE_DEFAULT, "default"],
    [AddonManager.AUTOUPDATE_ENABLE, "on"],
    [AddonManager.AUTOUPDATE_DISABLE, "off"],
  ]);
  async function privateBrowsingAllowed(addon) {
    try {
      const policy = addon.isActive ? WebExtensionPolicy.getByID(addon.id) : null;
      if (policy) return !!policy.privateBrowsingAllowed;
      const stored = await ExtensionPermissions.get(addon.id);
      return !!stored?.permissions?.includes("internal:privateBrowsingAllowed");
    } catch (e) {
      return false;
    }
  }

  async function serializeAddon(addon) {
    const allowed = DaliNiraExtensionPolicy.allowed(addon.id);
    const signed = SIGNED.has(addon.signedState);
    let lists = { permissions: [], origins: [] };
    try { lists = permissionLists(addon.userPermissions); } catch (e) {}
    const pending = pendingUpdates.get(addon.id);
    const optionsUrl = boundedUrl(addon.optionsURL, "moz-extension://");
    const policy = addon.isActive ? WebExtensionPolicy.getByID(addon.id) : null;
    const removable = !!(addon.permissions & AddonManager.PERM_CAN_UNINSTALL);
    let icon = "";
    try { icon = await iconData(addon); } catch (e) {}
    // The package's own manifest.json: Gecko's normalized manifest drops the
    // permissions and keys this host has no schema for (contextualIdentities,
    // bookmarks, ...), which are exactly the missing APIs to report.
    let manifest = null;
    if (addon.isActive) {
      try {
        const extension = policy?.extension || DngExtensionParent.GlobalManager.getExtension(addon.id);
        manifest = extension?.rawManifest || extension?.manifest || null;
      } catch (e) {}
    }
    const support = DaliNiraExtensionPolicy.support(addon.id, manifest || { permissions: lists.permissions });
    return {
      id: String(addon.id || "").slice(0, 128),
      name: String(addon.name || addon.id || "").slice(0, 128),
      version: String(addon.version || "").slice(0, 64),
      description: String(addon.description || "").slice(0, 256),
      installed: true,
      active: !!addon.isActive,
      enabled: !!addon.isActive,
      userDisabled: addon.userDisabled === true,
      signedState: Number.isFinite(Number(addon.signedState)) ? Number(addon.signedState) : -1,
      signedVerified: signed,
      signed,
      policyAllowed: allowed,
      hasOptions: !!optionsUrl,
      optionsUrl,
      popupUrl: popupUrlFor(policy),
      baseUrl: policy ? boundedUrl(policy.getURL(""), "moz-extension://") : "",
      icon,
      canToggle: allowed && signed && !isTorProfileMode(),
      canUninstall: removable,
      removable,
      updateAvailable: pending ? shortVersion(pending.version) : "",
      permissions: lists.permissions,
      origins: lists.origins,
      privateBrowsingAllowed: await privateBrowsingAllowed(addon),
      canChangePrivateBrowsing: allowed && signed && !isTorProfileMode() &&
        !!(addon.permissions & AddonManager.PERM_CAN_CHANGE_PRIVATEBROWSING_ACCESS),
      autoUpdate: AUTO_UPDATE_NAMES.get(addon.applyBackgroundUpdates) || "default",
      tested: DaliNiraExtensionPolicy.tested(addon.id),
      support: support.support,
      unsupported: support.missing,
      hasSidebar: !!(manifest?.sidebar_action && addon.isActive),
    };
  }

  async function listExtensions() {
    const addons = (await AddonManager.getAddonsByTypes(["extension"])).filter(isExtension).slice(0, MAX_EXTENSIONS);
    const extensions = [];
    let budget = ICON_LIST_BUDGET;
    for (const addon of addons) {
      const entry = await serializeAddon(addon);
      if (entry.icon.length > budget) entry.icon = "";
      else budget -= entry.icon.length;
      extensions.push(entry);
    }
    const themes = await listThemes();
    if (connected()) DngIpc.send("extensions-list", { extensions, themes });
    return extensions;
  }
  function sendExtensionsList() {
    if (connected()) {
      listExtensions().catch(e => note("list failed: " + String(e).slice(0, 120)));
    }
  }

  // An extension was installed, removed, enabled or disabled: an offered
  // update no longer applies, and the embedder gets the new inventory.
  function stateChanged(addon) {
    ++stateRevision;
    if (addon?.id) {
      pendingUpdates.delete(addon.id);
      if (updateNotices.get(addon.id)?.state === "available") updateNotices.delete(addon.id);
    }
    sendExtensionsList();
  }

  // The removal is recorded before the uninstall, so start-up never
  // preinstalls the extension again (also for installations older than the
  // preinstall marker).
  function recordRemoval(addon) {
    Services.prefs.setBoolPref(REMOVED_PREFIX + addon.id, true);
    if (!Services.prefs.prefHasUserValue(PREINSTALLED_PREFIX + addon.id))
      Services.prefs.setStringPref(PREINSTALLED_PREFIX + addon.id, String(addon.version || "removed"));
  }
  function wasRemoved(id) {
    return Services.prefs.getBoolPref(REMOVED_PREFIX + id, false);
  }

  async function checkUpdate(addon) {
    if (!isManaged(addon)) throw new Error("extension-not-allowed");
    let availableVersion = "";
    let updateError = "";
    await new Promise(resolve => {
      try {
        addon.findUpdates({
          onUpdateAvailable(found, install) {
            if (install && Services.vc.compare(install.version, found.version) > 0) {
              availableVersion = shortVersion(install.version);
              offerUpdate(found, install);
            }
          },
          onNoUpdateAvailable() {},
          onCompatibilityUpdateAvailable() {},
          onNoCompatibilityUpdateAvailable() {},
          onUpdateFinished(_found, error) {
            if (error && error !== AddonManager.UPDATE_STATUS_NO_ERROR) {
              updateError = "update-status-" + String(error);
            }
            resolve();
          },
        }, AddonManager.UPDATE_WHEN_USER_REQUESTED);
      } catch (e) {
        updateError = String(e?.message || e).slice(0, 120);
        resolve();
      }
    });
    return { checked: true, availableVersion, error: updateError };
  }

  const AUTO_UPDATE_OPERATIONS = new Map([
    ["auto_update_default", AddonManager.AUTOUPDATE_DEFAULT],
    ["auto_update_on", AddonManager.AUTOUPDATE_ENABLE],
    ["auto_update_off", AddonManager.AUTOUPDATE_DISABLE],
  ]);

  // Run in private windows or not (as about:addons does): the extension's
  // internal permission, then a reload of a running extension so it applies.
  async function setPrivateBrowsing(addon, allow) {
    if (!isManaged(addon) || isTorProfileMode() ||
        !(addon.permissions & AddonManager.PERM_CAN_CHANGE_PRIVATEBROWSING_ACCESS)) {
      throw new Error("extension-not-allowed");
    }
    const extension = WebExtensionPolicy.getByID(addon.id)?.extension;
    if (allow) await ExtensionPermissions.add(addon.id, PRIVATE_BROWSING_PERMS, extension);
    else await ExtensionPermissions.remove(addon.id, PRIVATE_BROWSING_PERMS, extension);
    if (addon.isActive) await addon.reload();
  }

  async function manageExtension(id, operation) {
    if (typeof id !== "string" || !id || id.length > 128 ||
        !["enable", "disable", "uninstall", "open_options", "check_update", "allow_private", "deny_private",
          ...AUTO_UPDATE_OPERATIONS.keys()].includes(operation)) {
      throw new Error("invalid-argument");
    }
    if (initializing || changingAddon) throw new Error("extension-unavailable");
    const addon = await AddonManager.getAddonByID(id);
    const theme = isTheme(addon);
    if (!isExtension(addon) && !theme) throw new Error("extension-unavailable");
    // A theme is switched on (Gecko switches the previous one off), off, or
    // removed; nothing else applies to it.
    if (theme && !["enable", "disable", "uninstall"].includes(operation)) throw new Error("extension-unavailable");
    if (operation === "open_options") {
      if (!addon.isActive || !boundedUrl(addon.optionsURL, "moz-extension://")) {
        throw new Error("extension-options-unavailable");
      }
      const tabId = DngTabs.openExtensionTab(addon.optionsURL);
      return { tabId };
    }
    if (operation === "check_update") {
      const result = await checkUpdate(addon);
      return { ...result, extensions: await listExtensions() };
    }
    changingAddon = true;
    try {
      if (operation === "enable") {
        if (theme ? !themeAllowed(addon) : !isManaged(addon)) throw new Error("extension-not-allowed");
        // A Tor profile runs without extensions (sweep()).
        if (isTorProfileMode()) throw new Error("extension-not-allowed");
        await addon.enable();
      } else if (operation === "disable") {
        // The user's choice from now on, not the policy's.
        Services.prefs.clearUserPref(POLICY_DISABLED_PREFIX + id);
        await addon.disable();
      } else if (operation === "uninstall") {
        if (!(addon.permissions & AddonManager.PERM_CAN_UNINSTALL)) throw new Error("extension-unavailable");
        if (!theme) recordRemoval(addon);
        await addon.uninstall();
        iconCache.delete(id);
        themeCache.delete(id);
      } else if (operation === "allow_private" || operation === "deny_private") {
        await setPrivateBrowsing(addon, operation === "allow_private");
      } else if (AUTO_UPDATE_OPERATIONS.has(operation)) {
        if (!isManaged(addon)) throw new Error("extension-not-allowed");
        addon.applyBackgroundUpdates = AUTO_UPDATE_OPERATIONS.get(operation);
      }
      DaliNiraHostRegistry.updateBrowserActions();
      return { extensions: await listExtensions() };
    } finally {
      changingAddon = false;
    }
  }

  // Protocol compatibility: the embedder's former uBlock Origin-only command
  // (extension_manage_ubo) is the generic operation on that add-on id.
  function manageLegacyCommand(operation) {
    if (!["enable", "disable", "uninstall"].includes(operation)) throw new Error("invalid-argument");
    return manageExtension(UBLOCK_ORIGIN_ID, operation);
  }

  // Install from a file the user chose (.xpi, the extensions page). The
  // embedder copies it to <profile>/dng-install/<32 hex>.xpi: the host never
  // takes a path. prepare: Gecko reads the package through AddonManager's
  // signed install path (xpinstall.signatures.required stays on), then the
  // policy decides; the embedder shows the permissions. commit: the user's
  // answer installs or cancels that very install. One at a time.
  const INSTALL_DIR = "dng-install";
  const INSTALL_FILE = /^[0-9a-f]{32}\.xpi$/;
  const INSTALL_ID = /^[0-9a-f]{32}$/;
  let fileInstall = null;  // { installId, install, file }

  function installDirectory() {
    const dir = Services.dirsvc.get("ProfD", Ci.nsIFile);
    dir.append(INSTALL_DIR);
    return dir;
  }
  function stagedFile(name) {
    if (typeof name !== "string" || !INSTALL_FILE.test(name)) throw new Error("invalid-argument");
    const file = installDirectory();
    file.append(name);
    return file;
  }
  function removeStaged(file) {
    try { if (file?.exists()) file.remove(false); } catch (e) {}
  }
  // Start-up: files left by an install that never finished.
  function clearInstallDirectory() {
    try {
      const dir = installDirectory();
      if (!dir.exists() || !dir.isDirectory()) return;
      for (const file of dir.directoryEntries) {
        if (INSTALL_FILE.test(file.leafName)) removeStaged(file);
      }
    } catch (e) {}
  }
  function dropFileInstall() {
    const pending = fileInstall;
    fileInstall = null;
    if (!pending) return;
    try { pending.install.cancel(); } catch (e) {}
    removeStaged(pending.file);
  }
  function failedInstallStatus(install) {
    switch (install?.error) {
      case AddonManager.ERROR_SIGNEDSTATE_REQUIRED: return "unsigned";
      case AddonManager.ERROR_CORRUPT_FILE:
      case AddonManager.ERROR_FILE_ACCESS:
      case AddonManager.ERROR_INCORRECT_HASH: return "corrupt";
      case AddonManager.ERROR_INCOMPATIBLE:
      case AddonManager.ERROR_BLOCKLISTED: return "incompatible";
      case AddonManager.ERROR_UNEXPECTED_ADDON_TYPE:
      case AddonManager.ERROR_UNSUPPORTED_ADDON_TYPE: return "unsupported";
    }
    return "failed";
  }
  // The allow list, for an install the user started.
  function allowedForInstall(id) {
    // <dng-test-hooks>
    if (Services.env.get("DNG_TEST_INPUT") === "1" && testProfileMarker("dng-test-deny-file-install")) return false;
    // </dng-test-hooks>
    return DaliNiraExtensionPolicy.allowed(id);
  }

  async function prepareFileInstall(name) {
    const file = stagedFile(name);
    if (initializing || changingAddon || isTorProfileMode()) {
      removeStaged(file);
      throw new Error(isTorProfileMode() ? "extension-not-allowed" : "extension-unavailable");
    }
    dropFileInstall();
    if (!file.exists() || !file.isFile()) throw new Error("extension-unavailable");
    let install = null;
    try {
      install = await AddonManager.getInstallForFile(file, "application/x-xpinstall", { source: "file-url" });
    } catch (e) {
      note("file install: " + String(e).slice(0, 160));
    }
    const candidate = install?.addon;
    const described = {
      id: String(candidate?.id || "").slice(0, 128),
      name: String(candidate?.name || candidate?.id || "").slice(0, 128),
      version: shortVersion(String(candidate?.version || "")),
    };
    let status = "ready";
    if (!install || install.state !== AddonManager.STATE_DOWNLOADED || !candidate) {
      status = install ? failedInstallStatus(install) : "corrupt";
    } else if (candidate.type !== "extension" && candidate.type !== "theme") {
      status = "unsupported";
    } else if (!SIGNED.has(candidate.signedState)) {
      status = "unsigned";
    } else if (candidate.type === "extension" && !allowedForInstall(candidate.id)) {
      status = "not-allowed";
    }
    if (status !== "ready") {
      note("file install refused (" + status + "): " + (described.id || "unknown"));
      try { install?.cancel(); } catch (e) {}
      removeStaged(file);
      return { status, ...(status === "not-allowed" || status === "unsigned" ? described : {}) };
    }
    const installId = Services.uuid.generateUUID().toString().replace(/[{}-]/g, "");
    fileInstall = { installId, install, file };
    let lists = { permissions: [], origins: [] };
    try { lists = permissionLists(candidate.userPermissions); } catch (e) {}
    const existing = await AddonManager.getAddonByID(candidate.id);
    if (candidate.type === "theme") {
      return {
        status, installId, ...described, addonType: "theme",
        description: String(candidate.description || "").slice(0, 256),
        permissions: [], origins: [],
        installedVersion: existing ? shortVersion(String(existing.version || "")) : "",
        privateBrowsingAllowed: false, tested: false, support: "full", unsupported: [],
      };
    }
    return {
      status, installId, ...described, addonType: "extension",
      description: String(candidate.description || "").slice(0, 256),
      ...lists,
      installedVersion: existing ? shortVersion(String(existing.version || "")) : "",
      privateBrowsingAllowed: existing ? await privateBrowsingAllowed(existing) : false,
      ...supportOf(candidate.id, packageManifest(file), lists),
    };
  }

  // The manifest.json of a package on disk (a staged or downloaded .xpi), or
  // null. Read only to describe the extension before it is installed.
  function packageManifest(file) {
    let reader = null;
    try {
      reader = Cc["@mozilla.org/libjar/zip-reader;1"].createInstance(Ci.nsIZipReader);
      reader.open(file);
      if (!reader.hasEntry("manifest.json") || reader.getEntry("manifest.json").realSize > 1024 * 1024) return null;
      const stream = reader.getInputStream("manifest.json");
      let text = "";
      try {
        text = DngExtensionsNetUtil.readInputStreamToString(stream, stream.available(), { charset: "UTF-8" });
      } finally {
        stream.close();
      }
      return parseManifestText(text);
    } catch (e) {
      return null;
    } finally {
      try { reader?.close(); } catch (e) {}
    }
  }
  // A manifest.json's text as an object, or null.
  function parseManifestText(text) {
    if (typeof text !== "string" || !text) return null;
    text = text.replace(/^﻿/, "");
    try {
      const parsed = JSON.parse(text);
      return parsed && typeof parsed === "object" ? parsed : null;
    } catch (e) {
      // Gecko accepts // comment lines in manifests.
      try {
        const parsed = JSON.parse(text.replace(/^\s*\/\/.*$/gm, ""));
        return parsed && typeof parsed === "object" ? parsed : null;
      } catch (error) {
        return null;
      }
    }
  }
  // How well the host runs an extension (DaliNiraExtensionPolicy.support),
  // for the install confirmation.
  function supportOf(id, manifest, lists) {
    const support = DaliNiraExtensionPolicy.support(id, manifest || { permissions: lists.permissions });
    return { tested: DaliNiraExtensionPolicy.tested(id), support: support.support, unsupported: support.missing };
  }

  // Installs from addons.mozilla.org. AMO's "Add to Firefox" uses Gecko's
  // mozAddonManager (AddonManagerWebAPI: https://addons.mozilla.org top
  // documents only) or, without it, a link to the .xpi (amContentHandler).
  // Either way Gecko downloads the package, verifies its signature and asks
  // the application for the user's consent: "webextension-permission-prompt"
  // (Firefox answers in ExtensionsUI.sys.mjs, this host here). DaliNira's
  // rules on top of Gecko's:
  // - only from a DaliNira tab whose page is https://addons.mozilla.org, for
  //   a package from AMO itself, in a window that is not private;
  // - only signed extensions, and only what DaliNiraExtensionPolicy allows
  //   (decided again when the user answers, and by onInstallStarted); signed
  //   themes too (no code: the allow list does not apply), which Gecko asks
  //   for through "addon-install-confirmation" (no permissions to show);
  //   never dictionaries or language packs;
  // - the user answers in DaliNira's own dialog (extension-install event,
  //   extension_install_answer command); no answer within 10 minutes, or the
  //   embedder gone, is a refusal.
  // Every other web page's install request is refused, with a notice.
  const AMO_HOST = "addons.mozilla.org";
  const AMO_PACKAGE_HOSTS = new Set([AMO_HOST, "addons.cdn.mozilla.net"]);
  const MAX_PROMPTS = 4;
  const PROMPT_TIMEOUT_MS = 10 * 60 * 1000;
  const REQUEST_ID = /^[0-9a-f]{32}$/;
  const prompts = new Map();  // requestId -> { kind, id, settle(accept, allowPrivate), timer }

  function hostTabs() {
    return DaliNiraHostRegistry.service("DngTabs");
  }
  // The DaliNira tab of a content browser (or of the frame's top browser).
  function tabOfBrowser(browser) {
    const tabs = hostTabs();
    if (!tabs || !browser) return null;
    try {
      return tabs.tabForBrowser(browser) || tabs.tabForBrowser(browser.browsingContext?.top?.embedderElement) || null;
    } catch (e) {
      return null;
    }
  }
  function isHttpsHost(uri, hosts) {
    try {
      return !!uri && uri.schemeIs("https") && hosts.has(uri.host) && !uri.userPass &&
        (uri.port === -1 || uri.port === 443);
    } catch (e) {
      return false;
    }
  }
  function amoPage(browser) {
    const amo = new Set([AMO_HOST]);
    return isHttpsHost(browser?.currentURI, amo) && isHttpsHost(browser?.contentPrincipal?.URI, amo);
  }
  function amoPackage(install) {
    return isHttpsHost(install?.sourceURI, AMO_PACKAGE_HOSTS) ||
      isHttpsHost(install?.originalSourceURI, AMO_PACKAGE_HOSTS);
  }
  function isPrivateBrowser(browser) {
    try {
      return !!browser?.browsingContext?.usePrivateBrowsing;
    } catch (e) {
      return true;
    }
  }
  function describeAddon(addon) {
    return {
      id: String(addon?.id || "").slice(0, 128),
      name: String(addon?.name || addon?.id || "").slice(0, 128),
      version: shortVersion(String(addon?.version || "")),
    };
  }
  // extension-install: "confirm" (asks the user), "installed" or "failed".
  function sendInstallNotice(phase, fields) {
    if (!connected()) return;
    DngIpc.send("extension-install", { phase, ...fields });
  }
  function refuseInstall(code, addon, tab, settle) {
    note("web install refused (" + code + "): " + (String(addon?.id || "unknown").slice(0, 128)));
    try { settle(); } catch (e) {}
    sendInstallNotice("failed", { code, ...describeAddon(addon), ...(tab ? { tabId: tab.id } : {}) });
  }
  function newRequestId() {
    return Services.uuid.generateUUID().toString().replace(/[{}-]/g, "");
  }
  function addPrompt(kind, id, settle) {
    const requestId = newRequestId();
    const timer = setTimeout(() => {
      const pending = prompts.get(requestId);
      if (!pending) return;
      prompts.delete(requestId);
      note("install prompt timed out: " + id);
      pending.settle(false, false);
    }, PROMPT_TIMEOUT_MS);
    prompts.set(requestId, { kind, id, settle, timer });
    return requestId;
  }
  // The embedder went away: no pending prompt can be answered.
  function cancelPrompts() {
    for (const [requestId, pending] of prompts) {
      prompts.delete(requestId);
      clearTimeout(pending.timer);
      try { pending.settle(false, false); } catch (e) {}
    }
  }

  async function onPermissionPrompt(subject) {
    const { target: browser, info } = subject?.wrappedJSObject ?? {};
    if (!info || typeof info.resolve !== "function" || typeof info.reject !== "function") return;
    const reject = () => info.reject();
    const addon = info.addon;
    const tab = tabOfBrowser(browser);
    if (!connected() || initializing || !tab) return refuseInstall("unavailable", addon, tab, reject);
    if (isPrivateBrowser(browser)) return refuseInstall("private-window", addon, tab, reject);
    if (info.source !== "AMO" || !amoPage(browser) || !amoPackage(info.install)) {
      return refuseInstall("origin-not-allowed", addon, tab, reject);
    }
    if (isTorProfileMode()) return refuseInstall("not-allowed", addon, tab, reject);
    if (addon?.type === "theme") return askThemeInstall(addon, tab, () => info.resolve(), reject);
    if (addon?.type !== "extension") return refuseInstall("unsupported", addon, tab, reject);
    if (!SIGNED.has(addon.signedState)) return refuseInstall("unsigned", addon, tab, reject);
    if (!DaliNiraExtensionPolicy.allowed(addon.id)) return refuseInstall("not-allowed", addon, tab, reject);
    if (prompts.size >= MAX_PROMPTS) return refuseInstall("busy", addon, tab, reject);
    let lists = { permissions: [], origins: [] };
    try { lists = permissionLists(addon.userPermissions); } catch (e) {}
    let manifest = null;
    try { if (info.install?.file) manifest = packageManifest(info.install.file); } catch (e) {}
    const existing = await AddonManager.getAddonByID(addon.id);
    const id = addon.id;
    const requestId = addPrompt("amo", id, async (accept, allowPrivate) => {
      // Decided again: the policy and the signature now, not at the prompt.
      if (!accept || isTorProfileMode() || !DaliNiraExtensionPolicy.allowed(id) || !SIGNED.has(addon.signedState)) {
        reject();
        return false;
      }
      try {
        if (allowPrivate) await ExtensionPermissions.add(id, PRIVATE_BROWSING_PERMS);
        else await ExtensionPermissions.remove(id, PRIVATE_BROWSING_PERMS);
      } catch (e) {
        note("web install private browsing: " + String(e).slice(0, 120));
      }
      info.resolve();
      return true;
    });
    note("web install asks: " + id + " " + shortVersion(String(addon.version || "")));
    sendInstallNotice("confirm", {
      requestId, kind: "amo", addonType: "extension", tabId: tab.id, ...describeAddon(addon),
      description: String(addon.description || "").slice(0, 256),
      ...lists,
      installedVersion: existing ? shortVersion(String(existing.version || "")) : "",
      privateBrowsingAllowed: existing ? await privateBrowsingAllowed(existing) : false,
      ...supportOf(id, manifest, lists),
    });
  }

  // A signed theme from addons.mozilla.org (its page, its package, a tab
  // that is not private, checked by the caller): asked in DaliNira's dialog.
  // accept() and decline() settle Gecko's install.
  async function askThemeInstall(addon, tab, accept, decline) {
    if (!SIGNED.has(addon.signedState)) return refuseInstall("unsigned", addon, tab, decline);
    if (prompts.size >= MAX_PROMPTS) return refuseInstall("busy", addon, tab, decline);
    const existing = await AddonManager.getAddonByID(addon.id);
    const requestId = addPrompt("amo", addon.id, answer => {
      // Decided again: the signature and the profile now, not at the prompt.
      if (!answer || !themeAllowed(addon)) {
        decline();
        return false;
      }
      accept();
      return true;
    });
    note("web install asks (theme): " + String(addon.id).slice(0, 128) + " " + shortVersion(String(addon.version || "")));
    sendInstallNotice("confirm", {
      requestId, kind: "amo", addonType: "theme", tabId: tab.id, ...describeAddon(addon),
      description: String(addon.description || "").slice(0, 256), permissions: [], origins: [],
      installedVersion: existing ? shortVersion(String(existing.version || "")) : "",
      privateBrowsingAllowed: false, tested: false, support: "full", unsupported: [],
    });
  }
  // Gecko's confirmation of an install without permissions to show (a
  // theme): only a theme from addons.mozilla.org's page reaches the dialog.
  async function onInstallConfirmation(info, install, tab) {
    const addon = install?.addon;
    const decline = () => { try { install.cancel(); } catch (e) {} };
    const accept = () => { try { install.install(); } catch (e) {} };
    const browser = info.browser;
    if (addon?.type !== "theme") return refuseInstall("unsupported", addon, tab, decline);
    if (!connected() || initializing || !tab) return refuseInstall("unavailable", addon, tab, decline);
    if (isPrivateBrowser(browser)) return refuseInstall("private-window", addon, tab, decline);
    if (!amoPage(browser) || !amoPackage(install)) return refuseInstall("origin-not-allowed", addon, tab, decline);
    if (isTorProfileMode()) return refuseInstall("not-allowed", addon, tab, decline);
    return askThemeInstall(addon, tab, accept, decline);
  }

  // permissions.request() of a running extension: its optional permissions,
  // asked in DaliNira's dialog (no answer is a refusal).
  function onOptionalPermissionPrompt(subject) {
    const info = subject?.wrappedJSObject;
    if (!info || typeof info.resolve !== "function") return;
    const id = String(info.id || "").slice(0, 128);
    const deny = () => info.resolve(false);
    const permissions = (Array.isArray(info.permissions?.permissions) ? info.permissions.permissions : [])
      .filter(p => typeof p === "string" && !p.startsWith("internal:")).slice(0, 32).map(p => p.slice(0, 160));
    const origins = (Array.isArray(info.permissions?.origins) ? info.permissions.origins : [])
      .filter(o => typeof o === "string").slice(0, 32).map(o => o.slice(0, 160));
    const tabs = hostTabs();
    const tab = tabOfBrowser(info.browser) || (tabs ? [...tabs.tabs.values()].find(t => tabs.isActive(t)) : null);
    if (!connected() || !DaliNiraExtensionPolicy.allowed(id) || prompts.size >= MAX_PROMPTS || !tab) {
      note("optional permissions refused: " + id);
      deny();
      return;
    }
    const requestId = addPrompt("optional", id, accept => {
      info.resolve(!!accept && DaliNiraExtensionPolicy.allowed(id));
      return !!accept;
    });
    sendInstallNotice("confirm", {
      requestId, kind: "optional", addonType: "extension", tabId: tab.id, id, name: String(info.name || id).slice(0, 128), version: "",
      description: "", permissions, origins, installedVersion: "", privateBrowsingAllowed: false,
      tested: DaliNiraExtensionPolicy.tested(id), support: "full", unsupported: [],
    });
  }

  // The user's answer to one extension-install confirmation.
  async function answerInstall(requestId, accept, allowPrivate) {
    if (typeof requestId !== "string" || !REQUEST_ID.test(requestId) || typeof accept !== "boolean" ||
        typeof allowPrivate !== "boolean") {
      throw new Error("invalid-argument");
    }
    const pending = prompts.get(requestId);
    if (!pending) throw new Error("extension-unavailable");
    prompts.delete(requestId);
    clearTimeout(pending.timer);
    const accepted = await pending.settle(accept, allowPrivate);
    if (accept && !accepted) throw new Error("extension-not-allowed");
    return { accepted: !!accepted };
  }

  // Gecko's install notices for web installs (AddonManager's
  // installNotifyObservers): a refusal before the prompt, a failure, or the
  // end of an install.
  const WEB_INSTALL_REFUSALS = new Map([
    ["addon-install-blocked", "origin-not-allowed"],
    ["addon-install-blocked-silent", "origin-not-allowed"],
    ["addon-install-origin-blocked", "origin-not-allowed"],
    ["addon-install-webapi-blocked", "origin-not-allowed"],
    ["addon-install-policy-blocked", "not-allowed"],
    ["addon-install-disabled", "not-allowed"],
    ["addon-install-fullscreen-blocked", "fullscreen"],
    ["addon-install-confirmation", "unsupported"],
  ]);
  const webInstallObserver = {
    observe(subject, topic) {
      const info = subject?.wrappedJSObject;
      if (!info) return;
      const install = Array.isArray(info.installs) ? info.installs[0] : null;
      const tab = tabOfBrowser(info.browser || info.target);
      if (topic === "webextension-permission-prompt") {
        onPermissionPrompt(subject).catch(e => {
          note("web install prompt failed: " + String(e).slice(0, 160));
          try { info.info?.reject?.(); } catch (error) {}
        });
        return;
      }
      if (topic === "webextension-optional-permission-prompt") {
        onOptionalPermissionPrompt(subject);
        return;
      }
      if (topic === "addon-install-confirmation" && install?.addon?.type === "theme") {
        onInstallConfirmation(info, install, tab).catch(e => {
          note("theme install prompt failed: " + String(e).slice(0, 160));
          try { install.cancel(); } catch (error) {}
        });
        return;
      }
      if (topic === "webextension-install-notify") {
        // mozAddonManager's install finished; AMO's page waits for this.
        try { info.callback?.(); } catch (e) {}
        if (isExtension(info.addon)) {
          Services.prefs.clearUserPref(REMOVED_PREFIX + info.addon.id);
          DaliNiraHostRegistry.updateBrowserActions();
        }
        if (isExtension(info.addon) || isTheme(info.addon))
          sendInstallNotice("installed", { ...describeAddon(info.addon), ...(tab ? { tabId: tab.id } : {}) });
        return;
      }
      if (topic === "addon-install-complete") {
        const addon = install?.addon;
        if (isExtension(addon)) {
          Services.prefs.clearUserPref(REMOVED_PREFIX + addon.id);
          DaliNiraHostRegistry.updateBrowserActions();
        }
        if (isExtension(addon) || isTheme(addon))
          sendInstallNotice("installed", { ...describeAddon(addon), ...(tab ? { tabId: tab.id } : {}) });
        return;
      }
      if (topic === "addon-install-failed") {
        sendInstallNotice("failed", { code: failedInstallStatus(install), ...describeAddon(install?.addon),
          ...(tab ? { tabId: tab.id } : {}) });
        return;
      }
      const code = WEB_INSTALL_REFUSALS.get(topic);
      if (!code) return;
      // A refusal with a way to go on (a third-party site's prompt, an
      // application confirmation): never taken.
      for (const pending of Array.isArray(info.installs) ? info.installs : []) {
        try { pending.cancel(); } catch (e) {}
      }
      try { info.cancel?.(); } catch (e) {}
      note("web install refused by Gecko (" + topic + ")");
      sendInstallNotice("failed", { code, ...describeAddon(install?.addon), ...(tab ? { tabId: tab.id } : {}) });
    },
  };
  const WEB_INSTALL_TOPICS = ["webextension-permission-prompt", "webextension-optional-permission-prompt",
    "webextension-install-notify", "addon-install-complete", "addon-install-failed", ...WEB_INSTALL_REFUSALS.keys()];
  for (const topic of WEB_INSTALL_TOPICS) Services.obs.addObserver(webInstallObserver, topic);
  Services.obs.addObserver(function removeWebInstallObserver() {
    Services.obs.removeObserver(removeWebInstallObserver, "quit-application");
    for (const topic of WEB_INSTALL_TOPICS) {
      try { Services.obs.removeObserver(webInstallObserver, topic); } catch (e) {}
    }
    cancelPrompts();
  }, "quit-application");

  // AMO's own pages may start installs (as Firefox's default permissions
  // file grants): its .xpi links then reach the same consent prompt instead
  // of a third-party refusal. For this session only, never another site.
  function allowAmoInstalls() {
    try {
      const principal = Services.scriptSecurityManager.createContentPrincipal(
        Services.io.newURI("https://" + AMO_HOST), {});
      Services.perms.addFromPrincipal(principal, "install", Services.perms.ALLOW_ACTION,
        Services.perms.EXPIRE_SESSION);
    } catch (e) {
      note("AMO install permission: " + String(e).slice(0, 120));
    }
  }
  if (!isTorProfileMode()) allowAmoInstalls();

  async function commitFileInstall(installId, accept, allowPrivate) {
    if (typeof installId !== "string" || !INSTALL_ID.test(installId) || typeof accept !== "boolean" ||
        typeof allowPrivate !== "boolean") {
      throw new Error("invalid-argument");
    }
    const pending = fileInstall;
    if (!pending || pending.installId !== installId) throw new Error("extension-unavailable");
    fileInstall = null;
    if (!accept || initializing || changingAddon || isTorProfileMode()) {
      try { pending.install.cancel(); } catch (e) {}
      removeStaged(pending.file);
      if (!accept) return { installed: false };
      throw new Error("extension-unavailable");
    }
    changingAddon = true;
    try {
      // Decided again here: the policy and Gecko's signature check, not the
      // earlier answer.
      const candidate = pending.install.addon;
      const theme = candidate?.type === "theme";
      if (!candidate || (theme ? !themeAllowed(candidate)
          : candidate.type !== "extension" || !allowedForInstall(candidate.id) || !SIGNED.has(candidate.signedState))) {
        try { pending.install.cancel(); } catch (e) {}
        throw new Error("extension-not-allowed");
      }
      const id = candidate.id;
      if (!theme) {
        try {
          if (allowPrivate) await ExtensionPermissions.add(id, PRIVATE_BROWSING_PERMS);
          else await ExtensionPermissions.remove(id, PRIVATE_BROWSING_PERMS);
        } catch (e) {
          note("file install private browsing: " + String(e).slice(0, 120));
        }
      }
      let addon = null;
      try {
        addon = await pending.install.install();
      } catch (e) {
        note("file install failed: " + String(e).slice(0, 160));
      }
      if (!addon || addon.id !== id || !SIGNED.has(addon.signedState)) throw new Error("extension-install-failed");
      // Installed by the user: no longer a removed extension.
      Services.prefs.clearUserPref(REMOVED_PREFIX + id);
      // A theme installed by the user is worn at once, as from AMO.
      if (theme && addon.userDisabled) {
        try { await addon.enable(); } catch (e) { note("theme enable: " + String(e).slice(0, 120)); }
      }
      if (allowPrivate && !theme) {
        const policy = WebExtensionPolicy.getByID(id);
        if (policy && !policy.privateBrowsingAllowed) {
          try { await ExtensionPermissions.add(id, PRIVATE_BROWSING_PERMS, policy.extension); } catch (e) {}
        }
      }
      note("installed from file: " + id + " " + addon.version + " signedState " + addon.signedState);
      DaliNiraHostRegistry.updateBrowserActions();
      return { installed: true, id, extensions: await listExtensions() };
    } finally {
      changingAddon = false;
      removeStaged(pending.file);
    }
  }

  AddonManager.addInstallListener({
    onInstallStarted(install) {
      const addon = install.addon;
      if (addon?.type === "theme" && !addon.isBuiltin && !addon.isSystem) {
        if (themeAllowed(addon)) return true;
        note("theme install refused: " + String(addon.id).slice(0, 128));
        return false;
      }
      if (addon?.type !== "extension") return true;
      if (DaliNiraExtensionPolicy.allowed(addon.id) && SIGNED.has(addon.signedState)) return true;
      note("install refused: " + String(addon.id).slice(0, 128));
      return false;
    },
  });

  const onAddonChange = addon => {
    if (!initializing && (isExtension(addon) || isTheme(addon))) stateChanged(addon);
  };
  AddonManager.addAddonListener({
    onEnabled: onAddonChange,
    onDisabled: onAddonChange,
    onInstalled: onAddonChange,
    onUninstalled(addon) {
      if (addon?.id) {
        iconCache.delete(addon.id);
        themeCache.delete(addon.id);
        Services.prefs.clearUserPref(POLICY_DISABLED_PREFIX + addon.id);
      }
      onAddonChange(addon);
    },
    onOperationCancelled: onAddonChange,
  });

  // An update (automatic or not) that requests new permissions waits for the
  // user (AddonManagerInternal.updatePromptHandler), as in Firefox: DaliNira
  // shows the new permissions only. Without an embedder to ask, or for an
  // extension the policy no longer allows, it is refused: never left hanging
  // and never a silent escalation.
  const updatePromptObserver = {
    observe(subject) {
      const info = subject?.wrappedJSObject;
      if (!info || typeof info.resolve !== "function" || typeof info.reject !== "function") return;
      const addon = info.addon;
      const id = String(addon?.id || "").slice(0, 128);
      const tabs = hostTabs();
      const tab = tabs ? [...tabs.tabs.values()].find(t => tabs.isActive(t)) : null;
      if (!connected() || !tab || !isManaged(info.existingAddon) || !DaliNiraExtensionPolicy.allowed(id) ||
          !SIGNED.has(addon?.signedState) || prompts.size >= MAX_PROMPTS) {
        note("update permission prompt refused: " + (id || "unknown"));
        try { info.reject(); } catch (e) {}
        return;
      }
      let lists = { permissions: [], origins: [] };
      try { lists = permissionLists(info.permissions); } catch (e) {}
      const requestId = addPrompt("update", id, accept => {
        if (accept && DaliNiraExtensionPolicy.allowed(id)) {
          info.resolve();
          return true;
        }
        info.reject();
        return false;
      });
      note("update asks for permissions: " + id + " " + shortVersion(String(addon.version || "")));
      sendInstallNotice("confirm", {
        requestId, kind: "update", addonType: "extension", tabId: tab.id, ...describeAddon(addon),
        description: String(addon.description || "").slice(0, 256), ...lists,
        installedVersion: shortVersion(String(info.existingAddon?.version || "")), privateBrowsingAllowed: false,
        ...supportOf(id, null, lists),
      });
    },
  };
  Services.obs.addObserver(updatePromptObserver, "webextension-update-permission-prompt");
  Services.obs.addObserver(function removeObserver() {
    Services.obs.removeObserver(removeObserver, "quit-application");
    try { Services.obs.removeObserver(updatePromptObserver, "webextension-update-permission-prompt"); } catch (e) {}
  }, "quit-application");

  // Applies the policy to the installed extensions: one it does not allow
  // stops (recorded as the policy's doing), one it switched off before and
  // allows again runs again. The user's own choices are left as they are.
  async function sweep() {
    const torMode = isTorProfileMode();
    let changed = false;
    for (const addon of await AddonManager.getAddonsByTypes(["extension"])) {
      if (!isExtension(addon)) continue;
      const allowed = DaliNiraExtensionPolicy.allowed(addon.id);
      const pref = POLICY_DISABLED_PREFIX + addon.id;
      if (addon.isActive && !allowed) {
        note("disabled" + (torMode ? " (tor profile policy): " : ": ") + String(addon.id).slice(0, 128));
        if (!torMode) Services.prefs.setBoolPref(pref, true);
        await addon.disable();
        changed = true;
      } else if (allowed && Services.prefs.getBoolPref(pref, false)) {
        Services.prefs.clearUserPref(pref);
        if (!addon.isActive && addon.userDisabled && SIGNED.has(addon.signedState)) {
          note("enabled again (policy): " + String(addon.id).slice(0, 128));
          await addon.enable();
          changed = true;
        }
      }
    }
    return changed;
  }

  // The user's policy setting (extension_policy): "tested" or "signed". A
  // Tor profile stays "tor" whatever is sent.
  // mode: which extensions may run. autoUpdate (optional): whether
  // extensions left on "default" update by themselves (about:addons'
  // "Update Add-ons Automatically"; extensions.update.autoUpdateDefault).
  async function setPolicyMode(mode, autoUpdate) {
    if (typeof mode !== "string" || !POLICY_MODES.includes(mode)) throw new Error("invalid-argument");
    if (autoUpdate !== undefined && typeof autoUpdate !== "boolean") throw new Error("invalid-argument");
    // DaliNira sends the user's mode as soon as the host is ready, which is
    // while the start-up set-up still runs: wait for it instead of refusing
    // (refused, the "all signed" setting never applied after a start).
    await initialized;
    if (changingAddon) throw new Error("extension-unavailable");
    if (autoUpdate !== undefined) Services.prefs.setBoolPref("extensions.update.autoUpdateDefault", autoUpdate);
    const before = DaliNiraExtensionPolicy.mode();
    if (before !== "tor" && mode !== before) {
      Services.prefs.setStringPref(POLICY_PREF, mode);
      changingAddon = true;
      try {
        await sweep();
      } finally {
        changingAddon = false;
      }
      note("policy mode: " + DaliNiraExtensionPolicy.mode());
      DaliNiraHostRegistry.updateBrowserActions();
      ++stateRevision;
    }
    return { mode: DaliNiraExtensionPolicy.mode(),
      autoUpdate: Services.prefs.getBoolPref("extensions.update.autoUpdateDefault", true),
      extensions: await listExtensions() };
  }

  // The bundled extensions: <app>/distribution/extensions/<id>.xpi files
  // whose id the policy allows.
  function bundledExtensions() {
    const bundled = [];
    try {
      const dir = Services.dirsvc.get("XCurProcD", Ci.nsIFile);
      dir.append("distribution");
      dir.append("extensions");
      if (!dir.exists() || !dir.isDirectory()) return bundled;
      for (const file of dir.directoryEntries) {
        const match = /^(.+)\.xpi$/.exec(file.leafName);
        if (!match || !file.isFile() || !DaliNiraExtensionPolicy.allowed(match[1])) continue;
        bundled.push({ id: match[1], file });
      }
    } catch (e) {
      note("bundled path error: " + String(e).slice(0, 160));
    }
    bundled.sort((a, b) => (a.id < b.id ? -1 : a.id > b.id ? 1 : 0));
    return bundled;
  }

  // While automatic updates are off, the profile runs the bundled version: the
  // one verified with this host. A different installed version (e.g. an AMO
  // update that left every page load hanging, uBO 1.76.6 on 2026-11-20) is
  // replaced through AddonManager as a version change, never an uninstall, so
  // the extension's settings and enabled state are kept.
  async function pinBundledVersion(existing, file) {
    if (Services.prefs.getBoolPref("extensions.update.enabled", true)) return null;
    if (existing.version && existing.version === Services.prefs.getStringPref(APPROVED_PREFIX + existing.id, "")) return null;
    let install = null;
    try {
      install = await AddonManager.getInstallForFile(file, null, { source: "internal" });
      if (!install || install.state !== AddonManager.STATE_DOWNLOADED || !install.addon ||
          install.addon.id !== existing.id || !SIGNED.has(install.addon.signedState)) {
        note("pin skipped: bundled xpi not installable (state " + install?.state + ")");
        install?.cancel();
        return null;
      }
      if (Services.vc.compare(install.addon.version, existing.version) === 0) {
        install.cancel();
        return null;
      }
      note("pinning bundled " + existing.id + " " + install.addon.version + " over installed " + existing.version);
      const addon = await install.install();
      if (addon) note("pinned: " + addon.id + " " + addon.version + " active " + addon.isActive);
      return addon || null;
    } catch (e) {
      note("pin failed: " + String(e).slice(0, 160));
      try { install?.cancel(); } catch (e2) {}
      return null;
    }
  }

  // Install one bundled extension into the profile once (new profiles and
  // existing profiles that do not have it yet). Existing installations, newer
  // AMO updates, user settings and the user's removal or disabling are kept.
  async function preinstallOne({ id, file }) {
    const preinstalledPref = PREINSTALLED_PREFIX + id;
    const existing = await AddonManager.getAddonByID(id);
    if (existing) {
      if (!Services.prefs.prefHasUserValue(preinstalledPref)) {
        Services.prefs.setStringPref(preinstalledPref, String(existing.version || "existing"));
      }
      await pinBundledVersion(existing, file);
      return;
    }
    if (wasRemoved(id) || Services.prefs.prefHasUserValue(preinstalledPref)) {
      note("preinstall skipped: " + id + " was removed by the user");
      return;
    }
    const install = await AddonManager.getInstallForFile(file, null, { source: "internal" });
    if (!install || install.state !== AddonManager.STATE_DOWNLOADED || !install.addon) {
      note("preinstall failed: " + id + " state " + install?.state + " error " + install?.error);
      return;
    }
    const { version, signedState } = install.addon;
    if (install.addon.id !== id || !SIGNED.has(signedState)) {
      install.cancel();
      note("preinstall refused: " + String(install.addon.id).slice(0, 128) + " signedState " + signedState);
      return;
    }
    try {
      await ExtensionPermissions.add(id, PRIVATE_BROWSING_PERMS);
    } catch (e) {
      note("private browsing permission pre-grant skipped: " + String(e).slice(0, 120));
    }
    const addon = await install.install();
    if (!addon) return;
    Services.prefs.setStringPref(preinstalledPref, String(addon.version || version));
    try {
      const policy = WebExtensionPolicy.getByID(addon.id);
      if (!policy?.privateBrowsingAllowed) {
        await ExtensionPermissions.add(addon.id, PRIVATE_BROWSING_PERMS, policy?.extension);
      }
    } catch (e) {
      note("private browsing permission skipped: " + String(e).slice(0, 120));
    }
    note("preinstalled: " + addon.id + " " + addon.version + " signedState " + addon.signedState + " active " + addon.isActive);
  }

  async function preinstallBundled() {
    if (isTorProfileMode()) {
      note("preinstall skipped: a Tor profile runs without extensions");
      return;
    }
    const bundled = bundledExtensions();
    if (!bundled.length) note("no bundled extensions");
    for (const entry of bundled) {
      try {
        await preinstallOne(entry);
      } catch (e) {
        note("preinstall " + entry.id + ": " + String(e).slice(0, 160));
      }
    }
  }

  // <dng-test-hooks>
  function hasTestExtensionOverride() {
    return Services.env.get("DNG_TEST_INPUT") === "1" && !!Services.env.get("DNG_TEST_EXTENSION_XPI");
  }
  function testProfileMarker(name) {
    const marker = Services.dirsvc.get("ProfD", Ci.nsIFile);
    marker.append(name);
    return marker.exists() && marker.isFile();
  }
  const backgroundUpdateFixture = Services.env.get("DNG_TEST_INPUT") === "1" &&
    testProfileMarker("dng-test-background-update");
  async function testXpiInstall() {
    const path = Services.env.get("DNG_TEST_EXTENSION_XPI");
    const file = Cc["@mozilla.org/file/local;1"].createInstance(Ci.nsIFile);
    file.initWithPath(path);
    return AddonManager.getInstallForFile(file, null, { source: "internal" });
  }
  // Test hosts only: install the supplied XPI through the normal signed path.
  async function testInstall() {
    const install = await testXpiInstall();
    if (!install || install.state !== AddonManager.STATE_DOWNLOADED || !install.addon) {
      note("test install failed: state " + install?.state + " error " + install?.error);
      return;
    }
    const { id, version, signedState } = install.addon;
    note("test install candidate: " + id + " " + version + " signedState " + signedState);
    const existing = await AddonManager.getAddonByID(id);
    if (existing?.version === version) {
      install.cancel();
      if (!existing.isActive) await existing.enable();
      note("test install: already installed " + id + " " + version);
      DaliNiraHostRegistry.updateBrowserActions();
      return;
    }
    const addon = await install.install();
    if (addon && !Services.prefs.prefHasUserValue(PREINSTALLED_PREFIX + id)) {
      Services.prefs.setStringPref(PREINSTALLED_PREFIX + id, String(addon.version || version));
    }
    note("test install done: " + addon?.id + " " + addon?.version + " active " + addon?.isActive);
    DaliNiraHostRegistry.updateBrowserActions();
  }
  // Seed fixed synthetic responses so Gecko and the signed extension exercise
  // normal document and image requests without needing a server.
  async function seedBlockingFixture(control, cookies = false) {
    const host = cookies ? "lang-password-cookie.invalid" :
      control ? "lang-password-ubo-control.invalid" : "lang-password-ubo.invalid";
    const site = "http://" + host;
    const query = "?run=" + Services.uuid.generateUUID().toString().slice(1, -1);
    const paths = ["/content/probe.svg" + query, "/ads/image/probe.svg" + query];
    const context = { partitionKey: "(http," + host + ")" };
    const cache = Services.cache2.diskCacheStorage(Services.loadContextInfo.custom(false, context));
    const { OPEN_TRUNCATE } = Ci.nsICacheStorage;
    const page = cookies ? `<!doctype html><script>
      document.cookie = "dng_fixture=1; path=/";
      document.title = "cookie-fixture:" + Number(document.cookie.includes("dng_fixture=1"));
      </script>` : `<!doctype html><title>ubo-fixture</title><script>
      const image = path => new Promise(resolve => {
        const element = new Image();
        element.onload = () => resolve(true);
        element.onerror = () => resolve(false);
        element.src = path;
      });
      Promise.all(${JSON.stringify(paths)}.map(image))
        .then(([content, ad]) => { document.title = "ubo-fixture:" + Number(content) + ":" + Number(ad); });
      </script>`;
    const image = '<svg xmlns="http://www.w3.org/2000/svg" width="1" height="1"/>';
    const seed = (path, type, body, storage = cache) => new Promise((resolve, reject) => {
      storage.asyncOpenURI(Services.io.newURI(site + path), "", OPEN_TRUNCATE, {
        onCacheEntryAvailable(entry, isNew, status) {
          if (!Components.isSuccessCode(status)) {
            reject(Components.Exception("fixture cache entry", status));
            return;
          }
          try {
            entry.setMetaDataElement("request-method", "GET");
            entry.setMetaDataElement("response-head", [
              "HTTP/1.1 200 OK", "Content-Type: " + type, "Content-Length: " + body.length,
              "Cache-Control: max-age=600", "Date: " + new Date().toUTCString(), "", "",
            ].join("\r\n"));
            entry.setExpirationTime(Math.floor(Date.now() / 1000) + 600);
            const stream = entry.openOutputStream(0, body.length);
            stream.write(body, body.length);
            stream.close();
            resolve();
          } catch (e) {
            reject(e);
          }
        },
      });
    });
    const resources = [seed("/" + query, "text/html", page)];
    if (cookies) {
      const anonymous = Services.cache2.diskCacheStorage(Services.loadContextInfo.custom(true, context));
      resources.push(seed("/" + query, "text/html", page, anonymous));
    } else {
      resources.push(...paths.map(path => seed(path, "image/svg+xml", image)));
    }
    await Promise.all(resources);
    return { url: site + "/" + query };
  }

  let fixtureListVersion = 0;
  let fixtureListRequests = 0;
  function serveFixtureList(subject) {
    const channel = subject.QueryInterface(Ci.nsIHttpChannel);
    const uri = channel.URI;
    if (!uri.schemeIs("https") || uri.host !== "lang-password-ubo.invalid" ||
        uri.filePath !== "/dng-fixture-list.txt" ||
        !DaliNiraExtensionPolicy.isOwnRequest(channel, channel.loadInfo.loadingPrincipal)) return;
    const rule = fixtureListVersion === 1 ? "/unused-fixture.svg" : "/content/probe.svg";
    const body = "! Title: DaliNira fixture list\n||lang-password-ubo.invalid" + rule + "$image\n";
    channel.redirectTo(Services.io.newURI("data:text/plain;charset=utf-8," + encodeURIComponent(body)));
    ++fixtureListRequests;
  }

  // The fixtures exercise the bundled uBlock Origin; the operations
  // themselves are the generic ones above.
  async function testInspect(operation) {
    const id = UBLOCK_ORIGIN_ID;
    if (operation === "stage-signed-update") {
      if (!hasTestExtensionOverride() || initializing || changingAddon) throw new Error("invalid-argument");
      const existing = await AddonManager.getAddonByID(id);
      const install = await testXpiInstall();
      if (install?.error === AddonManager.ERROR_SIGNEDSTATE_REQUIRED) return { signatureRequired: true };
      if (!isManaged(existing) || !existing.isActive || install?.state !== AddonManager.STATE_DOWNLOADED ||
          install.addon?.id !== id || !isManaged(install.addon) ||
          Services.vc.compare(install.addon.version, existing.version) <= 0) {
        install?.cancel();
        throw new Error("invalid-argument");
      }
      pendingUpdates.set(id, install);
      return { version: install.addon.version };
    }
    if (operation === "enable-bundled-rollback") {
      Services.prefs.setBoolPref("extensions.update.enabled", false);
      Services.prefs.clearUserPref(APPROVED_PREFIX + id);
      return {};
    }
    if (["seed-blocking-fixture", "seed-blocking-control", "seed-cookie-fixture"].includes(operation))
      return seedBlockingFixture(operation === "seed-blocking-control", operation === "seed-cookie-fixture");
    if (operation === "fixture-list-v1" || operation === "fixture-list-v2") {
      if (!fixtureListVersion) Services.obs.addObserver(serveFixtureList, "http-on-modify-request");
      fixtureListVersion = operation === "fixture-list-v1" ? 1 : 2;
      fixtureListRequests = 0;
      return {};
    }
    if (operation === "fixture-list-requests") return { count: fixtureListRequests };
    if (operation === "addon") {
      const addon = await AddonManager.getAddonByID(id);
      const policy = WebExtensionPolicy.getByID(id);
      return {
        installed: !!addon,
        id: addon?.id ?? "",
        version: addon?.version ?? "",
        signedState: addon?.signedState ?? -1,
        active: !!addon?.isActive,
        canUpgrade: !!(addon && (addon.permissions & AddonManager.PERM_CAN_UPGRADE)),
        shouldAutoUpdate: !!(addon && AddonManager.shouldAutoUpdate(addon)),
        privateBrowsingAllowed: !!policy?.privateBrowsingAllowed,
        preinstalledPref: Services.prefs.getStringPref(PREINSTALLED_PREFIX + id, ""),
        removedPref: Services.prefs.getBoolPref(REMOVED_PREFIX + id, false),
        approvedVersion: Services.prefs.getStringPref(APPROVED_PREFIX + id, ""),
        updateEnabled: Services.prefs.getBoolPref("extensions.update.enabled", false),
        autoUpdateDefault: Services.prefs.getBoolPref("extensions.update.autoUpdateDefault", false),
        installDistroAddons: Services.prefs.getBoolPref("extensions.installDistroAddons", true),
        appVersion: Services.appinfo.version,
      };
    }
    if (operation === "disable") {
      await manageExtension(id, operation);
      const addon = await AddonManager.getAddonByID(id);
      return { active: !!addon?.isActive, version: addon?.isActive ? addon.version : "" };
    }
    if (operation === "uninstall") {
      await manageExtension(id, operation);
      return {
        installed: !!(await AddonManager.getAddonByID(id)),
        preinstalledPref: Services.prefs.getStringPref(PREINSTALLED_PREFIX + id, ""),
        removedPref: Services.prefs.getBoolPref(REMOVED_PREFIX + id, false),
      };
    }
    if (operation === "check-update") {
      const { AddonManagerPrivate } = ChromeUtils.importESModule("resource://gre/modules/AddonManager.sys.mjs");
      const before = await AddonManager.getAddonByID(id);
      if (!backgroundUpdateFixture || !AddonManager.updateEnabled || !isManaged(before) || !before.isActive ||
          !AddonManager.shouldAutoUpdate(before)) throw new Error("invalid-argument");
      const beforeVersion = before?.version ?? "";
      let installDone = null;
      let updateObserved = false;
      let installError = 0;
      let postponed = null;
      const listener = {
        onNewInstall(install) {
          if (install?.existingAddon?.id === id) updateObserved = true;
        },
        onDownloadEnded(install) {
          if (install?.addon?.id === id) updateObserved = true;
        },
        onInstallEnded(install) {
          if (install?.addon?.id === id && installDone) installDone();
        },
        onInstallPostponed(install) {
          if (install?.addon?.id !== id) return;
          postponed = {
            version: install.addon.version,
            signedState: install.addon.signedState,
          };
          if (installDone) installDone();
        },
        onInstallFailed(install) {
          if (install?.addon?.id === id || install?.existingAddon?.id === id) {
            installError = install?.error ?? -1;
            if (installDone) installDone();
          }
        },
        onDownloadFailed(install) {
          if (install?.existingAddon?.id === id) {
            installError = install?.error ?? -2;
            if (installDone) installDone();
          }
        },
        onInstallCancelled(install) {
          if (install?.addon?.id === id || install?.existingAddon?.id === id) {
            installError = install?.error ?? -3;
            if (installDone) installDone();
          }
        },
      };
      const waitInstall = new Promise(resolve => { installDone = resolve; });
      AddonManager.addInstallListener(listener);
      try {
        await AddonManagerPrivate.backgroundUpdateCheck();
        if (updateObserved) {
          await Promise.race([waitInstall, new Promise(resolve => setTimeout(resolve, 45000))]);
        }
      } finally {
        AddonManager.removeInstallListener(listener);
      }
      const after = await AddonManager.getAddonByID(id);
      stateChanged(after);
      return {
        beforeVersion,
        afterVersion: after?.version ?? "",
        upgraded: !!after && Services.vc.compare(after.version, beforeVersion) > 0,
        signedState: after?.signedState ?? -1,
        active: !!after?.isActive,
        updateObserved,
        installError,
        postponed,
      };
    }
    throw new Error("invalid-argument");
  }
  // </dng-test-hooks>

  // Gecko starts the background page of an already installed extension only
  // after the browser announces its start-up (ExtensionParent's
  // browserPaintedPromise / browserStartupPromise). Firefox's browser window
  // and session store send these; this host has neither, so an extension's
  // background never started after a restart while its primed blocking
  // webRequest listeners held every page load forever (a fresh install
  // starts at once, which is why only restarts hung). As GeckoView does, the
  // host announces it once, after its own extension set-up.
  let startupAnnounced = false;
  function announceBrowserStartup() {
    if (startupAnnounced) return;
    startupAnnounced = true;
    let window = null;
    try { window = typeof DngDisplays !== "undefined" ? DngDisplays.primary?.window || null : null; } catch (e) {}
    for (const topic of ["browser-delayed-startup-finished", "extensions-late-startup"]) {
      try { Services.obs.notifyObservers(window, topic); } catch (e) { note("startup notice " + topic + ": " + String(e).slice(0, 120)); }
    }
    note("browser start-up announced");
  }

  AddonManager.readyPromise.then(async () => {
    try {
      clearInstallDirectory();
      await sweep();
      let handledByTest = false;
      // <dng-test-hooks>
      if (hasTestExtensionOverride() && !testProfileMarker("dng-test-stage-signed-update")) {
        handledByTest = true;
        await testInstall();
      }
      // </dng-test-hooks>
      if (!handledByTest) {
        await preinstallBundled();
      }
      // Pages do not wait for a blocker that is not running.
      if (!WebExtensionPolicy.getByID(UBLOCK_ORIGIN_ID)?.active) DngBlockerWait.gate.absent();
    } finally {
      initializing = false;
      markInitialized();
      ++stateRevision;
      sendExtensionsList();
      DaliNiraHostRegistry.updateBrowserActions();
      announceBrowserStartup();
    }
  }).catch(e => {
    initializing = false;
    markInitialized();
    note("startup " + String(e).slice(0, 200));
    DngBlockerWait.gate.absent();
    announceBrowserStartup();
  });

  function sendUpdateNotice(id, notice) {
    updateNotices.set(id, notice);
    if (connected()) DngIpc.send("extension-update", { id, ...notice });
  }
  function offerUpdate(found, install) {
    pendingUpdates.set(found.id, install);
    sendUpdateNotice(found.id, { state: "available", currentVersion: shortVersion(found.version),
      availableVersion: shortVersion(install.version) });
  }

  // Asks AMO (Gecko's VersionCheck, signed updates only) whether a newer
  // version of an extension exists. Nothing is downloaded or installed here.
  async function checkForUpdate(addon) {
    const revision = stateRevision;
    if (changingAddon || !isManaged(addon) || !addon.isActive) return;
    if (AddonManager.updateEnabled && AddonManager.shouldAutoUpdate(addon)) return;
    await new Promise(resolve => {
      addon.findUpdates({
        onUpdateAvailable(found, install) {
          if (changingAddon || revision !== stateRevision || !install ||
              Services.vc.compare(install.version, found.version) <= 0) return;
          note("update available: " + found.id + " " + found.version + " -> " + install.version);
          offerUpdate(found, install);
        },
        onUpdateFinished() { resolve(); },
      }, AddonManager.UPDATE_WHEN_USER_REQUESTED);
    });
  }
  async function checkForUpdates() {
    if (isTorProfileMode() || initializing) return;
    try {
      for (const addon of await AddonManager.getAddonsByTypes(["extension"])) {
        try {
          await checkForUpdate(addon);
        } catch (e) {
          note("update check failed: " + String(addon?.id).slice(0, 128) + " " + String(e).slice(0, 160));
        }
      }
    } catch (e) {
      note("update check failed: " + String(e).slice(0, 160));
    }
  }

  // The user accepted a notice: install that version (AddonManager verifies
  // its Mozilla signature and ID; DaliNiraExtensionPolicy still applies).
  async function installUpdate(id) {
    const install = typeof id === "string" ? pendingUpdates.get(id) : null;
    if (!install || changingAddon) throw new Error("no-update");
    const current = await AddonManager.getAddonByID(id);
    if (!isManaged(current) || !current.isActive) throw new Error("no-update");
    changingAddon = true;
    pendingUpdates.delete(id);
    const available = shortVersion(install.version);
    sendUpdateNotice(id, { state: "installing", availableVersion: available });
    try {
      const addon = await install.install();
      if (!addon || addon.id !== id || !SIGNED.has(addon.signedState)) throw new Error("not-installed");
      Services.prefs.setStringPref(APPROVED_PREFIX + id, String(addon.version));
      note("updated by user: " + id + " " + addon.version);
      DaliNiraHostRegistry.updateBrowserActions();
      sendUpdateNotice(id, { state: "installed", currentVersion: shortVersion(addon.version) });
      sendExtensionsList();
    } catch (e) {
      note("update install failed: " + String(e).slice(0, 160));
      sendUpdateNotice(id, { state: "failed", availableVersion: available, error: String(e?.message || e).slice(0, 120) });
    } finally {
      changingAddon = false;
    }
  }

  if (!isTorProfileMode()) {
    setTimeout(() => {
      checkForUpdates();
      setInterval(checkForUpdates, UPDATE_CHECK_INTERVAL_MS);
    }, UPDATE_FIRST_CHECK_MS);
  }

  function welcomed() {
    // A new embedder never saw the earlier confirmations.
    cancelPrompts();
    sendExtensionsList();
    for (const [id, notice] of updateNotices) {
      if (notice.state === "available" && pendingUpdates.has(id)) sendUpdateNotice(id, notice);
    }
    DaliNiraHostRegistry.updateBrowserActions();
  }

  return {
    welcomed,
    installUpdate,
    listExtensions,
    manageExtension,
    exportThemeImages,
    manageLegacyCommand,
    prepareFileInstall,
    commitFileInstall,
    answerInstall,
    setPolicyMode,
    // <dng-test-hooks>
    testInspect,
    // </dng-test-hooks>
  };
})();
