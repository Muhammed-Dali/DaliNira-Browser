/* Tab tiling (tiling-v1): DaliNira shows 2-4 tabs of one display window at
 * once, each at a rectangle of the display (CSS px, display origin). Pure
 * rules for set_tiling: the host applies only what passes here. */
export const TILING_FEATURE = "tiling-v1";
export const MAX_TILES = 4;
// Logical (Qt) and CSS pixels can differ by rounding under fractional
// scaling: a rect may end this far past the display's edge.
export const EDGE_SLACK = 2;

const KEYS = ["tabId", "x", "y", "width", "height"];
// The text on a fully slept pane's click-to-wake surface: DaliNira's own
// (localized), else this.
export const SLEEP_LABEL_FALLBACK = "Sleeping — click to wake";
export const SLEEP_LABEL_MAX = 120;
export function sleepLabelOf(msg) {
  const label = typeof msg?.sleepLabel === "string" ? msg.sleepLabel.trim() : "";
  return label ? label.slice(0, SLEEP_LABEL_MAX) : SLEEP_LABEL_FALLBACK;
}
const fail = () => ({ ok: false, error: "invalid-argument" });

// msg: {tiles, activeTabId}; displayTabIds: the display's tab ids (any
// iterable); displaySize: {width, height} of the display's page area.
// Empty tiles = tiling off (activeTabId must still be a display tab).
export function validateTiling(msg, displayTabIds, displaySize) {
  const known = new Set(displayTabIds);
  const tiles = msg?.tiles;
  if (!Array.isArray(tiles) || typeof msg.activeTabId !== "string") return fail();
  if (tiles.length === 0) return known.has(msg.activeTabId) ? { ok: true, tiles: [] } : fail();
  if (tiles.length < 2 || tiles.length > MAX_TILES) return fail();
  const seen = new Set();
  const out = [];
  for (const t of tiles) {
    if (!t || typeof t !== "object" || Array.isArray(t)) return fail();
    const keys = Object.keys(t);
    if (keys.length !== KEYS.length || !KEYS.every(k => keys.includes(k))) return fail();
    if (typeof t.tabId !== "string" || !known.has(t.tabId) || seen.has(t.tabId)) return fail();
    if (![t.x, t.y, t.width, t.height].every(Number.isInteger)) return fail();
    if (t.x < 0 || t.y < 0 || t.width < 1 || t.height < 1) return fail();
    if (t.x + t.width > displaySize.width + EDGE_SLACK || t.y + t.height > displaySize.height + EDGE_SLACK) return fail();
    seen.add(t.tabId);
    out.push({ tabId: t.tabId, x: t.x, y: t.y, width: t.width, height: t.height });
  }
  for (let i = 0; i < out.length; i++)
    for (let j = i + 1; j < out.length; j++) {
      const a = out[i], b = out[j];
      if (a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height) return fail();
    }
  if (!seen.has(msg.activeTabId)) return fail();
  return { ok: true, tiles: out };
}
