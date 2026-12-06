/* DaliNira's WebExtension policy: which extensions the host installs and runs.
 *
 * Three modes (mode()):
 * - "tested" (default): only the extensions on the tested list below, the
 *   ones checked against this host's WebExtension API layer.
 * - "signed": every extension Mozilla signed for addons.mozilla.org (the
 *   user's advanced setting "Allow all signed AMO extensions",
 *   delivered as the dalinira.extensions.policy pref by extension_policy).
 * - "tor": a Tor profile (dalinira.tor.mode) runs no extension at all; no
 *   setting changes that.
 * Signatures stay required in every mode (dng-host.js:
 * xpinstall.signatures.required, built-in certificates): this policy only
 * narrows what a valid signature may install.
 *
 * uBlock Origin is bundled as distribution/extensions/<id>.xpi and
 * preinstalled (docs/research/gecko/WEBEXTENSIONS-UBO-FEASIBILITY.md); the
 * host treats it like every other allowed extension (extensions.js).
 *
 * Chrome-only: web content can neither load nor reach this module.
 */
// The allow list's entry, also used by the host's test hooks and fixtures.
// Production code paths take add-on ids from AddonManager and the bundled
// distribution directory, never from this constant.
export const UBLOCK_ORIGIN_ID = "uBlock0@raymondhill.net";

export const POLICY_PREF = "dalinira.extensions.policy";
const TOR_PREF = "dalinira.tor.mode";
export const POLICY_MODES = Object.freeze(["tested", "signed"]);

// Extensions checked on this host and found working: the default mode's
// allow list. An entry is added only after a live check on the real host
// (gecko_host_test --extension-live): its signed AMO package installed, its
// background running with no errors, its toolbar action clicked, its
// context-menu items (if any) shown and chosen on a real page, and no API
// this host lacks in its manifest.
// 2026-12-06 (AMO versions): ClearURLs 1.28.0, Dark Reader 4.9.136 (through
// AMO's own install path), Decentraleyes 3.0.2, Privacy Badger 2026.9.15,
// SponsorBlock 6.1.7, Simple Translate 3.1.0, Violentmonkey 2.50.0.
// Not listed: Bitwarden (runs, sidebar and popup work; its main feature,
// sign-in and autofill, needs an account and is unchecked), Return YouTube
// Dislike (identity), Tampermonkey (contextualIdentities), Multi-Account
// Containers (contextualIdentities, history: its background fails).
const TESTED = Object.freeze(new Set([
  UBLOCK_ORIGIN_ID,
  "{74145f27-f039-47ce-a470-a662b129930a}",  // ClearURLs
  "addon@darkreader.org",                    // Dark Reader
  "jid1-BoFifL9Vbdl2zQ@jetpack",             // Decentraleyes
  "jid1-MnnxcxisBPnSXQ@jetpack",             // Privacy Badger
  "sponsorBlocker@ajay.app",                 // SponsorBlock
  "simple-translate@sienori",                // Simple Translate
  "{aecec67f-0d10-4fa7-b7c7-609a2db280cf}",  // Violentmonkey
]));

// Browser-level APIs this host does not provide, by manifest permission or
// key (Firefox's browser/ front end supplies them; the host has none of it).
const UNSUPPORTED_PERMISSIONS = Object.freeze(new Set([
  "bookmarks", "browsingData", "contextualIdentities", "history", "sessions", "topSites", "search", "find",
  "identity", "pkcs11", "tabGroups", "captivePortal", "geckoProfiler", "devtools",
]));
const UNSUPPORTED_MANIFEST_KEYS = Object.freeze(new Map([
  ["omnibox", "omnibox"],
  ["devtools_page", "devtools"],
  ["chrome_url_overrides", "chrome_url_overrides"],
  ["chrome_settings_overrides", "chrome_settings_overrides"],
]));

function prefString(name, fallback) {
  try { return Services.prefs.getStringPref(name, fallback); } catch (e) { return fallback; }
}
function prefBool(name, fallback) {
  try { return Services.prefs.getBoolPref(name, fallback); } catch (e) { return fallback; }
}
function validId(id) {
  return typeof id === "string" && id.length > 0 && id.length <= 128;
}

export const DaliNiraExtensionPolicy = Object.freeze({
  // "tor", "signed" or "tested" (anything unknown is "tested").
  mode() {
    if (prefBool(TOR_PREF, false)) return "tor";
    return prefString(POLICY_PREF, "tested") === "signed" ? "signed" : "tested";
  },
  // Whether an add-on id may be installed and run. Gecko verifies the
  // signature; in "signed" mode that is the only requirement.
  allowed(id) {
    if (!validId(id)) return false;
    switch (this.mode()) {
      case "tor": return false;
      case "signed": return true;
      default: return TESTED.has(id);
    }
  },
  // On the tested list (the default mode's allow list).
  tested(id) {
    return validId(id) && TESTED.has(id);
  },
  // What the host offers an extension: "full", "partial" (missing names the
  // features that do not work) or "unknown" (never checked here). The
  // manifest, when given, adds the browser APIs it declares that the host
  // lacks.
  support(id, manifest) {
    const missing = new Set();
    if (manifest && typeof manifest === "object") {
      const permissions = [
        ...(Array.isArray(manifest.permissions) ? manifest.permissions : []),
      ];
      for (const permission of permissions) {
        if (typeof permission === "string" && UNSUPPORTED_PERMISSIONS.has(permission)) missing.add(permission);
      }
      for (const [key, name] of UNSUPPORTED_MANIFEST_KEYS) {
        if (key in manifest) missing.add(name);
      }
    }
    const list = [...missing].sort().slice(0, 16);
    if (list.length) return { support: "partial", missing: list };
    return { support: this.tested(id) ? "full" : "unknown", missing: list };
  },
  // Whether a request is an allowed extension's own (its background page or
  // its extension pages): an https request whose loading principal is the
  // extension's moz-extension principal. It is not a tab's web content, so the
  // native blocker does not decide it; Gecko's proxy policy still applies.
  isOwnRequest(channel, principal) {
    return !!principal?.addonId && this.allowed(principal.addonId) &&
      principal.schemeIs?.("moz-extension") === true && channel.URI.schemeIs("https");
  },
});
