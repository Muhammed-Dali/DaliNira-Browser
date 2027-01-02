/* Connects DaliNiraBlockerGate.sys.mjs (the decision) to the tabs: holds each
 * tab's top-level http(s) request until the ad blocker filters, and shows
 * "Ad blocking is being prepared" over the page when that takes longer.
 *
 * Internal pages (New Tab, extension pages) make no such request and never
 * wait. A Tor profile runs without extensions and has nothing to wait for.
 */
"use strict";
const DngBlockerWait = (() => {
  const { BlockerGate, DaliNiraBlockerGate } = ChromeUtils.importESModule(
    "chrome://dng/content/DaliNiraBlockerGate.sys.mjs"
  );
  const { DaliNiraExtensionPolicy, UBLOCK_ORIGIN_ID } = ChromeUtils.importESModule(
    "chrome://dng/content/DaliNiraExtensionPolicy.sys.mjs"
  );
  const { AddonManager } = ChromeUtils.importESModule("resource://gre/modules/AddonManager.sys.mjs");
  const HTML = "http://www.w3.org/1999/xhtml";
  const TICK_MS = 100;
  const MESSAGE_MIN_MS = 500;  // a message that just appeared does not flash
  const COVER_AFTER_MS = 3000;  // a released page that does not arrive
  // DaliNira's own localized texts (set_preferences), kept for the next start.
  const TEXTS = {
    title: ["dalinira.blockerwait.title", "Preparing ad blocking"],
    detail: ["dalinira.blockerwait.detail", "The page opens by itself when it is ready."],
    open: ["dalinira.blockerwait.open", "Open without waiting"],
  };
  const text = key => Services.prefs.getStringPref(TEXTS[key][0], "") || TEXTS[key][1];
  const flag = name => Services.prefs.getBoolPref(name + UBLOCK_ORIGIN_ID, false);
  const installedBefore = Services.prefs.prefHasUserValue("dalinira.extensions.preinstalled." + UBLOCK_ORIGIN_ID);

  const started = Date.now();
  const gate = new BlockerGate({
    now: () => Date.now(),
    schedule: (fn, ms) => setTimeout(fn, ms),
    cancel: id => clearTimeout(id),
    changed(reason) {
      dump("DNG-GATE " + reason + " after " + (Date.now() - started) + " ms\n");
      update();
      if (gate.state === "open") {
        Services.obs.removeObserver(observer, "http-on-modify-request");
      }
    },
  }, {
    required: DaliNiraExtensionPolicy.mode() !== "tor" && !flag("dalinira.extensions.removed."),
    firstUse: !installedBefore,
  });
  DaliNiraBlockerGate.gate = gate;
  // Turned off or removed while pages wait for it; an update starts it again.
  DaliNiraBlockerGate.stopped = () => {
    if (gate.state === "open") return;
    setTimeout(() => {
      if (!WebExtensionPolicy.getByID(UBLOCK_ORIGIN_ID)?.active) gate.absent();
    }, 2000);
  };

  function tabOf(channel) {
    const browser = ChannelWrapper.get(channel).browserElement;
    return browser ? DngTabs.tabForBrowser(browser) ?? null : null;
  }
  // The blocker holds every request itself while it prepares, once it runs.
  // Its answer still applies to a request let go here.
  function letGo(wrapper) {
    if (wrapper.suspended) wrapper.resume();
  }
  const observer = {
    observe(subject) {
      if (gate.state === "open") return;
      const channel = subject.QueryInterface(Ci.nsIHttpChannel);
      const tab = tabOf(channel);
      if (!tab) return;
      const wrapper = ChannelWrapper.get(channel);
      if (gate.passes(tab)) {
        Promise.resolve().then(() => letGo(wrapper));  // after the blocker's own observer
        return;
      }
      if (channel.loadInfo?.externalContentPolicyType !== Ci.nsIContentPolicy.TYPE_DOCUMENT) return;
      // Nothing was sent yet: a held request goes to the network once, later.
      channel.suspend();
      const seen = !!WebExtensionPolicy.getByID(UBLOCK_ORIGIN_ID)?.active;
      const release = () => {
        try {
          if (gate.passes(tab)) letGo(wrapper);
          // The blocker started after this step: take it again, so that it
          // judges this page's address too.
          else if (!seen && gate.state === "open" && channel.requestMethod === "GET" && !channel.canceled)
            channel.redirectTo(channel.URI);
        } finally {
          channel.resume();
        }
      };
      gate.hold(tab, release);
      gate.pages.at(-1).channel = channel;
      watch();
    },
  };
  if (gate.state !== "open") {
    Services.obs.addObserver(observer, "http-on-modify-request");
    // Turned off, or removed by a build that kept no record of it: no wait.
    AddonManager.readyPromise.then(() => AddonManager.getAddonByID(UBLOCK_ORIGIN_ID)).then(addon => {
      if (addon ? !addon.isActive : installedBefore) gate.absent();
    }).catch(() => {});
  }

  // --- The cover over the page area ------------------------------------------
  // A tab without a page yet gets a plain cover at once instead of an empty
  // white page; the message on it (or over the page that is left) comes only
  // when the wait gets long.
  const covers = new Map();  // tab -> { surface, display, blank, shown, released }
  let timer = null;
  function watch() {
    if (timer === null) timer = setInterval(update, TICK_MS);
    update();
  }
  function build(tab) {
    const doc = tab.display.window.document;
    const element = (name, css, content = "") => {
      const node = doc.createElementNS(HTML, name);
      node.style.cssText = css;
      node.textContent = content;
      if (content) node.dir = "auto";
      return node;
    };
    const color = Services.prefs.getBoolPref("dalinira.blockerwait.light", false)
      ? { back: "#f8f9fa", text: "#202124", line: "#c4c7cc", ring: "rgba(32,33,36,0.15)", accent: "#0b57d0" }
      : { back: "#202124", text: "#e8eaed", line: "#5f6368", ring: "rgba(232,234,237,0.2)", accent: "#8ab4f8" };
    const surface = element("div", "position:absolute;box-sizing:border-box;display:flex;align-items:center;" +
      "justify-content:center;overflow:hidden;z-index:1;background:" + color.back + ";color:" + color.text + ";");
    surface.className = "dng-blocker-wait";
    const message = element("div", "display:flex;flex-direction:column;align-items:center;gap:10px;padding:24px;" +
      "text-align:center;font:14px sans-serif;visibility:hidden;");
    message.setAttribute("role", "status");
    const ring = element("div", "width:28px;height:28px;box-sizing:border-box;border-radius:50%;margin-bottom:6px;" +
      "border:3px solid " + color.ring + ";border-top-color:" + color.accent + ";");
    ring.animate([{ transform: "rotate(0deg)" }, { transform: "rotate(360deg)" }], { duration: 900, iterations: Infinity });
    const button = element("button", "margin-top:10px;padding:8px 18px;border:1px solid " + color.line + ";border-radius:8px;" +
      "background:transparent;color:" + color.accent + ";font:600 14px sans-serif;cursor:pointer;", text("open"));
    button.addEventListener("click", () => {
      gate.openWithoutWaiting(tab);
      update();
    });
    message.append(ring, element("div", "font-size:18px;font-weight:600;", text("title")),
      element("div", "opacity:0.75;max-width:420px;", text("detail")), button);
    surface.append(message);
    tab.display.stack.style.position = "relative";
    tab.display.stack.appendChild(surface);
    return surface;
  }
  // DaliNira hides the window until the new document paints, except while the
  // tab's report names this document as covered.
  function report(tab, documentId) {
    tab.blockerWait = documentId;
    if (DngTabs.tabs.get(tab.id) === tab) ipcReportState(pageState(tab.browser), tab);
  }
  function update() {
    const now = Date.now();
    gate.sweep(page => !!page.channel?.canceled || DngTabs.tabs.get(page.tab.id) !== page.tab);
    const waiting = new Set(gate.pages.map(page => page.tab));
    for (const tab of waiting) {
      if (covers.has(tab) || tab.presented === false) continue;
      const blank = (pageState(tab.browser).uri || "about:blank") === "about:blank";
      if (!blank && !gate.showsMessage(tab)) continue;
      covers.set(tab, { surface: build(tab), display: tab.display, blank, shown: 0, released: 0 });
      report(tab, DngTabs.documentId(tab));
    }
    for (const [tab, cover] of covers) {
      const message = cover.surface.firstChild;
      if (!cover.shown && gate.showsMessage(tab)) {
        cover.shown = now;
        message.style.visibility = "visible";
      }
      if (!waiting.has(tab)) cover.released ||= now;
      const over = !!cover.released && now - cover.shown >= MESSAGE_MIN_MS;
      if (over) message.style.visibility = "hidden";
      const live = DngTabs.tabs.get(tab.id) === tab && tab.display === cover.display && tab.presented !== false &&
        DngTabs.documentId(tab) === tab.blockerWait;
      // An empty tab stays covered until its page arrives.
      if (!live || (over && (!cover.blank || now - cover.released >= COVER_AFTER_MS))) {
        // An endless animation outlives its element: the window would be
        // composited at every refresh from then on.
        for (const animation of cover.surface.getAnimations({ subtree: true })) animation.cancel();
        cover.surface.remove();
        covers.delete(tab);
        report(tab, null);
        continue;
      }
      // Over the tab's own page, also in a tiled window and after a resize.
      const area = tab.display.stack.getBoundingClientRect(), page = tab.browser.getBoundingClientRect();
      Object.assign(cover.surface.style, { left: page.x - area.x + "px", top: page.y - area.y + "px",
        width: page.width + "px", height: page.height + "px" });
    }
    if (!waiting.size && !covers.size) {
      clearInterval(timer);
      timer = null;
    }
  }

  return { gate };
})();
