/* Web pages wait at start-up until the ad blocker filters.
 *
 * uBlock Origin prepares its lists for seconds after a start (longest on a new
 * profile). It lets requests through unfiltered before its background page
 * runs on a new profile, so the host holds each tab's top-level request itself,
 * before it is sent and before any extension sees it. A held request is only
 * suspended: nothing is lost, and nothing is loaded twice.
 *
 * This module is the decision only, without Gecko services (it is also tested
 * outside Gecko); blocker-wait.js connects it to channels, tabs and the page
 * area. */

// uBlock Origin shows its "-loading" toolbar icon from the moment its network
// listener exists until it filters (vapi-background.js, setSuspendableListener).
export function isPreparingIcon(icon) {
  if (typeof icon === "string") return /-loading\.(png|svg)$/.test(icon);
  return !!icon && typeof icon === "object" && Object.values(icon).some(isPreparingIcon);
}

// A blocker that never gets ready must not keep pages away.
export const FIRST_LIMIT_MS = 30000;   // a new profile compiles every list
export const LIMIT_MS = 20000;
// Shorter waits show no message at all.
export const MESSAGE_AFTER_MS = 1000;

export class BlockerGate {
  #waiting = new Set();   // held pages: {tab, since, release}
  #bypassed = new WeakSet();  // tabs opened with "Open without waiting"
  #preparing = false;
  #state;

  // deps: now(), schedule(fn, ms) -> id, cancel(id), changed(reason)
  constructor(deps, { required, firstUse }) {
    this.deps = deps;
    this.started = deps.now();
    this.#state = required ? "waiting" : "open";
    this.limit = firstUse ? FIRST_LIMIT_MS : LIMIT_MS;
    this.timer = required ? deps.schedule(() => this.#open("late"), this.limit) : null;
  }

  // "waiting"; "late": the limit passed, the blocker may still get ready;
  // "open": the blocker filters, or there is none.
  get state() { return this.#state; }
  get pages() { return [...this.#waiting]; }

  // A tab's page request; release() lets it go on. False: it need not wait.
  hold(tab, release) {
    if (this.#state !== "waiting" || !tab || this.#bypassed.has(tab)) return false;
    this.#waiting.add({ tab, since: this.deps.now(), release });
    return true;
  }
  // True while a blocker that is still preparing must not hold this tab's
  // requests either: the user, or the limit, let its page open.
  passes(tab) {
    return this.#state === "late" || (this.#state === "waiting" && !!tab && this.#bypassed.has(tab));
  }
  // The tab whose page waits long enough for the message.
  showsMessage(tab) {
    const now = this.deps.now();
    return this.pages.some(page => page.tab === tab && now - page.since >= MESSAGE_AFTER_MS);
  }
  // Requests cancelled while they waited (stop, another address, closed tab).
  sweep(isCancelled) {
    for (const page of this.pages) if (isCancelled(page)) this.#release(page);
  }
  openWithoutWaiting(tab) {
    if (this.#state !== "waiting" || !tab) return;
    this.#bypassed.add(tab);
    for (const page of this.pages) if (page.tab === tab) this.#release(page);
  }

  // The blocker's toolbar icon changed.
  iconChanged(icon) {
    if (this.#state === "open") return;
    if (isPreparingIcon(icon)) this.#preparing = true;
    else if (this.#preparing) this.#open("ready");
  }
  // There is no running blocker: removed, turned off, or not installable.
  absent() { this.#open("absent"); }

  #open(reason) {
    if (this.#state === "open" || (reason === "late" && this.#state !== "waiting")) return;
    this.#state = reason === "late" ? "late" : "open";
    if (this.timer !== null && reason !== "late") this.deps.cancel(this.timer);
    this.timer = null;
    for (const page of this.pages) this.#release(page);
    this.deps.changed(reason);
  }
  #release(page) {
    if (!this.#waiting.delete(page)) return;
    try { page.release(); } catch (e) { /* the request ended meanwhile */ }
  }
}

// Shared with the extension layer, which reports the icon and the blocker's end.
export const DaliNiraBlockerGate = { gate: null, stopped: null };
