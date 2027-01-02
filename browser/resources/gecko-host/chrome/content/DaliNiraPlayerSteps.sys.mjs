/* The New Tab media card's next and previous on YouTube.
 *
 * The one piece of code for a single site, and why it exists: YouTube tells
 * the browser "no next, no previous" when a video starts before its list is
 * loaded, and often never takes that back. Only then does the card look at
 * the player's own two buttons: whether they can be used, and on the user's
 * press of the card's button it clicks the one meant. Nothing is clicked
 * otherwise, no other button is known here, and nothing watches the page:
 * mediacontrol.js asks when the media's details change while the card is seen.
 *
 * When YouTube changes its page nothing is found, and the card's buttons are
 * dimmed, as without this file. Normal windows only; never in Tor. The
 * desktop's media controls do not use it.
 */
const SITES = {
  "www.youtube.com": { previous: "#movie_player .ytp-prev-button", next: "#movie_player .ytp-next-button" },
  "music.youtube.com": { previous: "ytmusic-player-bar .previous-button", next: "ytmusic-player-bar .next-button" },
};
SITES["youtube.com"] = SITES["www.youtube.com"];
const ACTOR = "DaliNiraPlayerSteps";

// The whole host name decides: youtube.com.example.net is another site.
function siteOf(address) {
  const url = URL.parse(address);
  return url?.protocol === "https:" && !url.port && Object.hasOwn(SITES, url.hostname) ? SITES[url.hostname] : null;
}

// The button the user could press in the player, or null. It is there without
// a list too, but hidden. It does on the card what it does there: a few
// seconds into a video, YouTube's "previous" first goes back to its start.
function usable(document, site, name) {
  const button = document.querySelector(site[name]);
  const off = '[disabled], [hidden], [aria-disabled="true"]';
  if (!button?.checkVisibility({ visibilityProperty: true }) || button.matches(off) || button.querySelector(`button:is(${off})`)) return null;
  return button;
}

export class DaliNiraPlayerStepsChild extends JSWindowActorChild {
  receiveMessage({ name, data }) {
    try {
      const site = siteOf(this.document.documentURI);
      if (!site) return [];
      if (name === "Steps:Look") return ["previous", "next"].filter(step => usable(this.document, site, step));
      if (name === "Steps:Press" && ["previous", "next"].includes(data)) usable(this.document, site, data)?.click();
    } catch (_) {}
    return [];
  }
}

export const PlayerSteps = {
  register() {
    ChromeUtils.registerWindowActor(ACTOR, {
      safeForUntrustedWebProcess: true, allFrames: false, includeChrome: false, messageManagerGroups: ["browsers"],
      matches: Object.keys(SITES).map(host => `https://${host}/*`),
      child: { esModuleURI: "chrome://dng/content/DaliNiraPlayerSteps.sys.mjs" },
    });
  },
  _ask(context, name, data) {
    const page = context?.currentWindowGlobal;
    if (!page || context.usePrivateBrowsing || !siteOf(page.documentURI?.spec)) return null;
    return page.getActor(ACTOR).sendQuery(name, data);
  },
  // The steps the page's player offers now, as Gecko's media keys.
  async look(context) {
    try {
      const steps = await this._ask(context, "Steps:Look");
      return ["previous", "next"].filter(step => steps?.includes(step)).map(step => step + "track");
    } catch (_) {
      return [];
    }
  },
  async press(context, step) {
    try { await this._ask(context, "Steps:Press", step); } catch (_) {}
  },
};
