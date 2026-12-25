/* Which page processes DaliNira may move to compressed memory (zram)
 * (page-swap-v1): their births and deaths, and, on request, the processes
 * that at this moment hold only sleeping tabs' pages.
 *
 * Only here are all of a tab's processes known (embedded frames of other
 * sites run in their own). In doubt the answer is an empty list: a process
 * left alone costs memory, a wrong one stalls a page in use.
 *
 * DaliNira asks for the feature explicitly; without it there is no observer
 * and no message. Never offered in Tor mode.
 */
"use strict";
const DngPageSwap = (() => {
  const feature = "page-swap-v1";
  const MAX_PROCESSES = 512;  // GeckoIpcServer::kMaxSwappableProcesses
  const { DaliNiraTabUse } = ChromeUtils.importESModule("chrome://dng/content/DaliNiraTabUse.sys.mjs");
  const available = !Services.prefs.getBoolPref("dalinira.tor.mode", false);
  const announced = new Map();  // child id -> pid; a death names only the child id
  const captures = new Set();   // ids of the tabs with a live microphone or camera
  // Every document in a page process, by inner window id: also those kept for
  // "back" and those inside hidden extension pages, which no tab shows.
  const windows = new Map();
  const older = new Set();      // child ids that may hold documents from before the welcome
  let enabled = false;
  let observing = false;

  // ---- The rule -----------------------------------------------------------

  // The processes of frozen tabs that nothing else needs. A tab is
  // { state, private, pids, internal, mediaBusy, protectedPids }: state is
  // "frozen" or anything else (awake, waking, discarded); pids are the
  // processes of its frames, null when they cannot be told; protectedPids
  // (optional) are the ones that hold no ordinary web page.
  function swappablePids(tabs) {
    const wanted = new Set(), kept = new Set();
    for (const tab of tabs) {
      const own = tab.protectedPids ?? [];
      if (!Array.isArray(tab.pids) || ![...tab.pids, ...own].every(pid => Number.isInteger(pid) && pid > 1)) return [];
      for (const pid of own) kept.add(pid);
      const gives = tab.state === "frozen" && !tab.private && !tab.internal && !tab.mediaBusy;
      for (const pid of tab.pids) (gives ? wanted : kept).add(pid);
    }
    return [...wanted].filter(pid => !kept.has(pid)).slice(0, MAX_PROCESSES);
  }
  // Remote types of ordinary web pages (dom/ipc/RemoteType.h); not New Tab's
  // or extensions' own ones, preallocated processes or service workers.
  function isWebProcess(remoteType) {
    return typeof remoteType === "string" &&
      (remoteType === "web" || remoteType.startsWith("webIsolated=") || remoteType.startsWith("webCOOP+COEP="));
  }

  // ---- What the tabs are --------------------------------------------------

  // The processes of a page's frames; pids is null when one cannot be told.
  function processesOf(context, crashed = false) {
    const pids = new Set(), protectedPids = new Set();
    for (const frame of context.getAllBrowsingContextsInSubtree()) {
      const wg = frame.currentWindowGlobal;
      if (wg?.osPid > 1) {
        pids.add(wg.osPid);
        // A document that was never announced: its process may hold more.
        if (!isWebProcess(wg.remoteType) || !windows.has(wg.innerWindowId)) protectedPids.add(wg.osPid);
      } else if (wg?.domProcess?.childID !== 0 && !crashed) {
        return { pids: null };  // between two documents; childID 0 is the host itself
      }
    }
    return { pids: [...pids], protectedPids: [...protectedPids] };
  }
  // Audio or video that plays, muted video included, or a call.
  function mediaBusy(t, context) {
    const media = context.mediaController;
    // A paused player does not count, unlike in DaliNiraTabUse's mediaInUse.
    if (media?.isPlaying || media?.isAudible || DaliNiraTabUse.playing(t) || captures.has(t.id)) return true;
    // Set on the top document for every frame below it.
    if (context.currentWindowGlobal.hasActivePeerConnections()) return true;
    // Gecko's own tab sound indicator: also Web Audio and players that are
    // not in the page. The actor exists only where there was sound.
    return context.getAllBrowsingContextsInSubtree().some(frame => {
      const actor = frame.currentWindowGlobal?.getExistingActor("AudioPlayback");
      if (!actor) return false;
      // A private field of Gecko's: if an update renames it, the answer is
      // unknown (an empty list and a line in the log), never "silent".
      if (typeof actor._hasAudioPlayback !== "boolean") throw new Error("AudioPlayback._hasAudioPlayback is gone");
      return actor._hasAudioPlayback;
    });
  }
  function describe(t) {
    const state = DngLifecycle.settledState(t);
    if (state === "discarded") return { state, pids: [] };
    const context = t.browser?.browsingContext;
    if (!context) return { state, pids: t.crashed ? [] : null };
    const processes = processesOf(context, t.crashed);
    // An awake tab keeps its processes, whatever it shows.
    if (!processes.pids || state !== "frozen") return { state, ...processes };
    const principal = context.currentWindowGlobal.documentPrincipal;
    return { state, ...processes,
      private: !!t.display.private || !!context.usePrivateBrowsing,
      internal: !principal?.isContentPrincipal || !(principal.schemeIs("http") || principal.schemeIs("https")),
      mediaBusy: mediaBusy(t, context) };
  }
  // Every tab of every display window (web app windows too) with all of its
  // documents, and as one more entry the processes of documents that belong to
  // no tab: extension pages and the frames in them, popups, a page being
  // printed. A page kept for "back" has a browsing context of its own but its
  // tab's browserId (CanonicalBrowsingContext::ReplacedBy), so it counts as
  // its tab does: a sleeping tab's own one protects nothing. Except one in the
  // plain "web" process (about:blank): New Tab runs there.
  function inventory() {
    const owners = new Map();
    const entries = [...DngTabs.tabs.values()].map(t => {
      const entry = describe(t);
      const context = t.browser?.browsingContext;
      if (context?.browserId) owners.set(context.browserId, { entry, context });
      return entry;
    });
    const others = { state: "active", pids: [] };
    for (const wg of windows.values()) {
      const pid = wg.osPid;
      if (!(pid > 1)) continue;  // of the host itself, or its process has not started
      const top = wg.browsingContext?.top;
      const owner = owners.get(top?.browserId);
      const counts = owner && isWebProcess(wg.remoteType) && !older.has(String(wg.domProcess?.childID)) &&
        (wg.remoteType !== "web" || top === owner.context);
      (counts ? owner.entry : others).pids?.push(pid);
    }
    return [...entries, others];
  }
  // swappable_processes: { pids }.
  function swappable() {
    if (!enabled) throw new Error("unknown-command");
    let entries;
    try {
      entries = inventory();
    } catch (e) {
      dump("DNG-SWAP " + e + "\n");
      return { pids: [] };
    }
    return { pids: swappablePids(entries) };
  }
  // A tab's microphone and camera state, whenever it changes ("media-capture").
  function noteCapture({ tabId, microphone, camera }) {
    if (!enabled) return;
    if (microphone || camera) captures.add(tabId);
    else captures.delete(tabId);
  }

  // ---- Births and deaths --------------------------------------------------

  function born(process) {
    const child = String(process.childID), pid = process.osPid;
    if (child === "0" || !(pid > 1) || announced.has(child)) return;
    announced.set(child, pid);
    DngIpc.send("content-process", { pid });
  }
  function gone(child) {
    older.delete(child);
    if (!announced.has(child)) return;
    const pid = announced.get(child);
    announced.delete(child);
    DngIpc.send("content-process-gone", { pid });
  }
  const observer = {
    observe(subject, topic, data) {
      try {
        if (topic === "window-global-created") windows.set(subject.innerWindowId, subject);
        else if (topic === "window-global-destroyed") windows.delete(subject.innerWindowId);
        else if (topic === "ipc:content-shutdown") gone(data);
        else born(subject.QueryInterface(Ci.nsIDOMProcessParent));
      } catch (e) {
        dump("DNG-SWAP " + topic + " " + e + "\n");
      }
    },
  };
  function negotiate(features) {
    enabled = available && Array.isArray(features) && features.includes(feature);
    if (!enabled || observing) return;
    observing = true;
    // Before the first page is asked for. All documents, whatever their
    // address: a muted video may sit in a blob: or data: frame.
    ChromeUtils.registerWindowActor("DaliNiraTabPlaying", {
      safeForUntrustedWebProcess: true, allFrames: true, includeChrome: false, messageManagerGroups: ["browsers"],
      parent: { esModuleURI: "chrome://dng/content/DaliNiraTabUseParent.sys.mjs" },
      child: { esModuleURI: "chrome://dng/content/DaliNiraTabUseChild.sys.mjs", events: { UAWidgetSetupOrChange: {} } },
    });
    for (const topic of ["ipc:content-initializing", "ipc:content-shutdown", "window-global-created", "window-global-destroyed"])
      Services.obs.addObserver(observer, topic);
    // The ones born before the welcome (the first tab's, preallocated ones).
    // Only a preallocated one is known to hold no document yet.
    for (const process of ChromeUtils.getAllDOMProcesses()) {
      born(process);
      if (process.remoteType !== "prealloc") older.add(String(process.childID));  // perhaps without a pid yet
    }
  }

  return { feature, offered: available ? [feature] : [], negotiate, noteCapture, swappable, swappablePids, isWebProcess,
    get enabled() { return enabled; } };
})();
