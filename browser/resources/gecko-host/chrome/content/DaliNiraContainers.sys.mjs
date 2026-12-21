/* Containers (Gecko user contexts): a tab's cookie jar for life.
 * 0 = no container; 1..65535 = a container. The list itself is Gecko's
 * ContextualIdentityService (containers.json in the profile), so tabs,
 * extensions' cookieStoreId and per-container data deletion agree. Pure
 * rules: the identity service and prefs are passed in. */
export const CONTAINERS_FEATURE = "containers-v1";
export const MAX_USER_CONTEXT_ID = 65535;
export const MAX_NAME = 64;
export const COLORS = Object.freeze(["blue", "turquoise", "green", "yellow", "orange", "red", "pink", "purple", "toolbar"]);
export const ICONS = Object.freeze(["fingerprint", "briefcase", "dollar", "cart", "vacation", "gift", "food", "fruit",
  "pet", "tree", "chill", "circle", "fence"]);
export const DEFAULTS_PREF = "dalinira.containers.defaultsApplied";
// Newer Firefox color names, and the old one Firefox still accepts.
const COLOR_ALIASES = Object.freeze({ cyan: "turquoise", gray: "toolbar", violet: "purple" });
// Firefox's default identities carry an l10n id and no name.
const L10N_NAMES = Object.freeze({ "user-context-personal": "Personal", "user-context-work": "Work",
  "user-context-banking": "Banking", "user-context-shopping": "Shopping" });

export function isValidUserContextId(value) {
  return typeof value === "number" && Number.isInteger(value) && value >= 0 && value <= MAX_USER_CONTEXT_ID;
}

export function validName(name) {
  return typeof name === "string" && name.trim().length > 0 && name.trim().length <= MAX_NAME;
}

export function validContainerFields(fields) {
  if (!fields || typeof fields !== "object" || Array.isArray(fields)) return false;
  const keys = Object.keys(fields).sort().join(",");
  return keys === "color,icon,name" && validName(fields.name) &&
    COLORS.includes(fields.color) && ICONS.includes(fields.icon);
}

function normalized(identity) {
  const color = COLOR_ALIASES[identity.color] || identity.color;
  const name = typeof identity.name === "string" && identity.name.trim()
    ? identity.name.trim().slice(0, MAX_NAME)
    : L10N_NAMES[identity.l10nId] || `Container ${identity.userContextId}`;
  return { userContextId: identity.userContextId, name,
    color: COLORS.includes(color) ? color : "toolbar",
    icon: ICONS.includes(identity.icon) ? identity.icon : "circle" };
}

export function publicContainers(cis) {
  return cis.getPublicIdentities()
    .filter(i => isValidUserContextId(i.userContextId) && i.userContextId > 0)
    .map(normalized)
    .sort((a, b) => a.userContextId - b.userContextId);
}

export function isPublicContainer(cis, id) {
  return isValidUserContextId(id) && id > 0 && !!cis.getPublicIdentityFromId(id);
}

// Once per profile: Firefox's four defaults become DaliNira's two
// (localized names from the browser), Banking and Shopping go.
export function ensureDefaults(cis, prefs, defaults) {
  if (prefs.getBoolPref(DEFAULTS_PREF, false)) return false;
  if (!Array.isArray(defaults) || defaults.length !== 2 || !defaults.every(validContainerFields)) return false;
  let changed = false;
  defaults.forEach((d, i) => {
    if (cis.getPublicIdentityFromId(i + 1)) changed = cis.update(i + 1, d.name.trim(), d.icon, d.color) || changed;
  });
  for (const id of [3, 4]) {
    const identity = cis.getPublicIdentityFromId(id);
    // Only Firefox's untouched defaults; never a container the user made.
    if (identity && identity.l10nId) changed = cis.remove(id) || changed;
  }
  prefs.setBoolPref(DEFAULTS_PREF, true);
  return changed;
}
