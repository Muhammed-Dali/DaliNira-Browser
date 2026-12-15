/* Gecko network requests use DaliNira's site protection policy.
 * Only parent-owned HTTP channels belonging to registered host tabs are
 * suspended. Web content has no decision API. Decisions are single-use,
 * document/channel bound, bounded in number and time. No cookie/header/body
 * bytes cross IPC. Missing negotiated support retains legacy behaviour.
 */
"use strict";
const DngNetwork = (() => {
  const { DaliNiraExtensionPolicy } = ChromeUtils.importESModule("chrome://dng/content/DaliNiraExtensionPolicy.sys.mjs");
  const feature = "network-filter-v1";
  const webAppNavigationFeature = "web-app-navigation-v1";
  // "worker": a request no tab owns. Gecko records its owner as the loading
  // principal: a service or shared worker's is its own origin (the site that
  // registered it), DaliNira's first party for it. The host's own requests
  // (system principal) are not web content and keep their own controls;
  // any other web request without a tab is cancelled (never let through
  // because it has no tab).
  const workerFeature = "network-worker-v1";
  const pending = new Map();
  // Bound suspended channels separately from IPC decisions. A modern page
  // can enqueue hundreds of preloads in one turn, before any native answer.
  // Preserve the 128-decision IPC bound; apply backpressure instead of
  // cancelling otherwise valid CSS/scripts/fonts at that bound.
  const MAX_IN_FLIGHT = 128, MAX_PENDING = 512;
  const waiting = new Map();
  let inFlight = 0, draining = false;
  function isLive(p) {
    return p.worker ? Components.isSuccessCode(p.channel.status) :
      DngTabs.tabs.get(p.tab.id) === p.tab && !p.tab.crashed &&
      p.tab.browser.browsingContext === p.context &&
      p.context.currentWindowGlobal === p.global &&
      p.frameContext.currentWindowGlobal === p.frameGlobal && Components.isSuccessCode(p.channel.status);
  }
  function drain() {
    if (draining) return;
    draining = true;
    try {
      for (const [id, message] of waiting) {
        if (inFlight >= MAX_IN_FLIGHT) break;
        waiting.delete(id);
        const p = pending.get(id);
        if (!p) continue;
        if (!isLive(p)) { finish(id); continue; }
        diagnostics.note(p.channel, "policy-request");
        p.sent = true;
        inFlight++;
        try {
          if (!DngIpc.send(p.worker ? "worker-network-request" : "network-request", message)) finish(id);
        } catch (e) { finish(id); }
      }
    } finally { draining = false; }
  }
  function enqueue(id, p, message) {
    diagnostics.note(p.channel, "queued");
    pending.set(id, p);
    waiting.set(id, message);
    // <dng-test-hooks>
    DngNetProbe?.started(p, p.channel, p.destination);
    // </dng-test-hooks>
    // Deadline includes queue time; a lost decision never leaves a channel
    // suspended indefinitely. Policy answers are never cached or reused.
    p.timer = setTimeout(() => finish(id, "block", null, true), 5000);
    drain();
  }
  let enabled = false, workerEnabled = false, webAppNavigationEnabled = false;
  // Service-worker fallback channels are evaluated again. An earlier allow
  // is not authoritative after a policy change, and the host has no native
  // policy revision bound to that decision. Do not cache/reuse allows here.
  const types = new Map([
    [Ci.nsIContentPolicy.TYPE_DOCUMENT, "document"],
    [Ci.nsIContentPolicy.TYPE_SUBDOCUMENT, "iframe"],
    [Ci.nsIContentPolicy.TYPE_SCRIPT, "script"],
    [Ci.nsIContentPolicy.TYPE_STYLESHEET, "style"],
    [Ci.nsIContentPolicy.TYPE_IMAGE, "image"],
    [Ci.nsIContentPolicy.TYPE_FONT, "font"],
    [Ci.nsIContentPolicy.TYPE_MEDIA, "video"],
    [Ci.nsIContentPolicy.TYPE_XMLHTTPREQUEST, "empty"],
    [Ci.nsIContentPolicy.TYPE_PING, "ping"],
    [Ci.nsIContentPolicy.TYPE_BEACON, "ping"],
    [Ci.nsIContentPolicy.TYPE_FETCH, "empty"],
    [Ci.nsIContentPolicy.TYPE_CSP_REPORT, "report"],
    [Ci.nsIContentPolicy.TYPE_OBJECT, "object"],
    [Ci.nsIContentPolicy.TYPE_WEBSOCKET, "websocket"],
  ]);
  // Opt-in, bounded diagnostics. Only session-local ordinals, fixed resource
  // categories and numeric outcomes: no URL/host/path, headers, principal,
  // cookies, body, console text or persistent identifiers are logged.
  const diagnostics = (() => {
    const enabled = Services.env.get("DNG_RESOURCE_DIAGNOSTICS") === "1";
    const channels = new WeakMap();
    let sequence = 0, timer = null, dropped = 0;
    let events = [];
    function note(channel, stage, details = {}) {
      if (!enabled) return;
      let record = channels.get(channel);
      if (!record) {
        record = { request: ++sequence,
          destination: types.get(channel.loadInfo.externalContentPolicyType) || "other" };
        channels.set(channel, record);
      }
      // t: milliseconds since the host started (monotonic), so a reader can
      // measure queue, policy and network time per request.
      if (events.length < 1024) events.push({ ...record, stage, t: Math.round(performance.now()), ...details });
      else dropped++;
      if (timer === null) timer = setTimeout(() => {
        dump("DNG-RESOURCE " + JSON.stringify({ events, dropped }) + "\n");
        events = []; dropped = 0; timer = null;
      }, 1000);
    }
    function observe(subject, topic) {
      try {
        const channel = subject.QueryInterface(Ci.nsIHttpChannel);
        if (!channels.has(channel)) return;
        if (topic === "http-on-stop-request") {
          note(channel, "stop", { result: channel.status >>> 0 });
        } else {
          // Classify MIME without outputting a server-controlled string.
          const raw = channel.contentType;
          const mime = ["text/css", "text/javascript", "application/javascript", "text/html",
            "application/json", "font/otf", "font/ttf", "font/woff", "font/woff2", "application/font-woff",
            "video/mp4", "video/webm", "audio/mp4", "audio/webm", "application/vnd.yt-ump",
            "application/dash+xml", "application/vnd.apple.mpegurl", "video/mp2t"].includes(raw) ? raw : "other";
          note(channel, topic === "http-on-examine-response" ? "response" : "cached-response",
            { httpStatus: channel.responseStatus, mime });
        }
      } catch (e) {} // Diagnostics must never affect a request.
    }
    // One snapshot of the engine settings that decide page-load speed and of
    // the renderer in use; fixed names and numeric/boolean values only.
    function snapshot() {
      const prefs = {};
      for (const name of ["dom.ipc.processCount", "dom.ipc.processCount.webIsolated", "fission.autostart",
          "dom.ipc.processPrelaunch.enabled", "network.predictor.enabled", "network.prefetch-next",
          "network.dns.disablePrefetch", "network.http.speculative-parallel-limit", "network.http.http3.enable",
          "network.http.max-connections", "network.http.max-persistent-connections-per-server",
          "network.early-hints.enabled", "network.trr.mode", "browser.cache.disk.enable",
          "browser.cache.memory.enable", "browser.cache.disk.capacity", "media.hardware-video-decoding.enabled",
          "media.ffmpeg.vaapi.enabled", "gfx.webrender.software", "privacy.fingerprintingProtection",
          "privacy.resistFingerprinting", "privacy.trackingprotection.enabled", "javascript.options.baselinejit",
          "javascript.options.ion"]) {
        try {
          const type = Services.prefs.getPrefType(name);
          prefs[name] = type === Services.prefs.PREF_BOOL ? Services.prefs.getBoolPref(name)
            : type === Services.prefs.PREF_INT ? Services.prefs.getIntPref(name)
            : type === Services.prefs.PREF_STRING ? "set" : null;
        } catch (e) { prefs[name] = "error"; }
      }
      let renderer = "unknown";
      try {
        const win = Services.wm.getMostRecentWindow(null);
        if (win?.windowUtils?.layerManagerType) renderer = String(win.windowUtils.layerManagerType).slice(0, 40);
      } catch (e) {}
      let processes = null;
      try { processes = Services.ppmm.childCount; } catch (e) {}
      dump("DNG-PERF " + JSON.stringify({ t: Math.round(performance.now()), prefs, renderer, processes }) + "\n");
    }
    return { note, install() {
      if (!enabled) return;
      for (const topic of ["http-on-examine-response", "http-on-examine-cached-response", "http-on-stop-request"])
        Services.obs.addObserver({ observe }, topic);
      // After the first window exists, and again later when pages run.
      setTimeout(snapshot, 3000);
      setTimeout(snapshot, 30000);
    } };
  })();
  function web(uri) {
    return uri && (uri.schemeIs("https") || uri.schemeIs("http")) &&
      !uri.userPass && uri.spec.length <= 8192;
  }
  function finish(id, action = "block", redirect = null, timedOut = false) {
    // redirect: a URI ("redirect") or an nsIReplacedHttpResponse ("resource").
    const p = pending.get(id);
    if (!p) return;
    pending.delete(id);
    waiting.delete(id);
    if (p.sent) inFlight--;
    clearTimeout(p.timer);
    // <dng-test-hooks>
    DngNetProbe?.finished(p, timedOut);
    // </dng-test-hooks>
    let live = false;
    try {
      live = isLive(p);
      diagnostics.note(p.channel, timedOut ? "policy-timeout" : !live ? "stale-document" : action);
      if (!live || action === "block") p.channel.cancel(Cr.NS_BINDING_ABORTED);
      else if (action === "redirect") p.channel.redirectTo(redirect);
    } catch (e) {
      live = false;
      try { p.channel.cancel(Cr.NS_BINDING_ABORTED); } catch (e2) {}
    } finally {
      try { p.channel.resume(); } catch (e) {}
      drain();
    }
    return live;
  }
  function worker(channel, info) {
    if (!(channel.URI.schemeIs("https") || channel.URI.schemeIs("http"))) return;
    const principal = info.loadingPrincipal || info.triggeringPrincipal;
    if (principal?.isSystemPrincipal) return;  // the host's own (not web content)
    // The curated extension's own requests (uBlock Origin's filter list
    // updates from its background page): not a tab's web content, so not the
    // site protection decision. Proxy policy still applies. Every other
    // tabless request keeps the checks below.
    if (DaliNiraExtensionPolicy.isOwnRequest(channel, principal)) return;
    const owner = principal?.isContentPrincipal ? principal.originNoSuffix : "";
    const method = channel.requestMethod;
    let ownerUri = null;
    try { ownerUri = owner ? Services.io.newURI(owner + "/") : null; } catch (e) {}
    if (!workerEnabled || !web(channel.URI) || !web(ownerUri) || ownerUri.filePath !== "/" ||
        !/^[A-Za-z0-9!#$%&'*+.^_`|~-]{1,32}$/.test(method) || pending.size >= MAX_PENDING) {
      diagnostics.note(channel, pending.size >= MAX_PENDING ? "capacity" : "invalid-worker");
      channel.cancel(Cr.NS_BINDING_ABORTED); return;
    }
    const destination = types.get(info.externalContentPolicyType) || "other";
    // A worker never loads a frame. A top-level document only as the service
    // worker's own same-origin GET: Gecko's navigation preload (and
    // fetch(event.request)) for a navigation the worker intercepted. Those
    // navigations never reach the tab path, so the native site policy judges
    // this one as the navigation. Cancelling it pushed every service-worker
    // site onto its slow fallback (YouTube: app shell + extra API rounds).
    if (destination === "iframe" || (destination === "document" &&
        (method !== "GET" || channel.URI.spec.indexOf(owner + "/") !== 0))) {
      channel.cancel(Cr.NS_BINDING_ABORTED); return;
    }
    const id = Services.uuid.generateUUID().toString().replace(/[{}-]/g, "");
    channel.suspend();
    const p = { channel, worker: true, owner, timer: null, destination, method };
    enqueue(id, p, { networkId: id, url: channel.URI.spec, firstPartyUrl: ownerUri.spec,
      destination, method });
  }
  function observe(subject, topic) {
    if (!enabled || topic !== "http-on-modify-request") return;
    let channel;
    try {
      channel = subject.QueryInterface(Ci.nsIHttpChannel);
      const info = channel.loadInfo;
      const bc = info.browsingContext || info.associatedBrowsingContext || BrowsingContext.get(info.browsingContextID);
      const top = bc?.top;
      const tab = top && DngTabs.tabForBrowser(top.embedderElement);
      // <dng-test-hooks>
      if (!tab) DngNetProbe?.unowned(channel, info, bc);
      // </dng-test-hooks>
      if (!tab) { worker(channel, info); return; }
      if (tab.crashed) { channel.cancel(Cr.NS_BINDING_ABORTED); return; }
      const method = channel.requestMethod;
      // Reject just this request, never emit malformed metadata capable of
      // tearing down the authenticated session or bypassing filtering.
      if (!web(channel.URI) || !/^[A-Za-z0-9!#$%&'*+.^_`|~-]{1,32}$/.test(method)) {
        diagnostics.note(channel, "invalid-request");
        channel.cancel(Cr.NS_BINDING_ABORTED); return;
      }
      const global = top.currentWindowGlobal;
      const destination = types.get(info.externalContentPolicyType) || "other";
      // Dedicated-worker requests can retain their owner's native inner ID.
      // Never attribute an old worker/frame to the replacement document.
      if (!["document", "iframe"].includes(destination) && info.innerWindowID &&
          String(info.innerWindowID) !== String(bc.currentWindowGlobal?.innerWindowId)) {
        diagnostics.note(channel, "stale-owner");
        channel.cancel(Cr.NS_BINDING_ABORTED); return;
      }
      // Per-site script blocking (privacy.js): JavaScript of the site's
      // top-level documents (inline and handlers too), set before the
      // document exists; frames inherit it.
      if (destination === "document" && bc === top && DngPrivacy.enabled) {
        try { top.allowJavascript = !DngPrivacy.scriptsBlocked(channel.URI.host); } catch (e) {}
      }
      // Allowed extension's own HTTPS subresource fetches from an extension tab
      // (e.g. uBO dashboard filter list checks/imports): not web content, so
      // not cancelled as invalid-first-party; proxy policy still applies.
      if (destination !== "document" &&
          DaliNiraExtensionPolicy.isOwnRequest(channel, info.loadingPrincipal || info.triggeringPrincipal)) {
        return;
      }
      const firstParty = destination === "document" ? channel.URI : global?.documentURI;
      // Internal documents have no web first-party and no authority here.
      if (!global || !web(firstParty)) { diagnostics.note(channel, "invalid-first-party"); channel.cancel(Cr.NS_BINDING_ABORTED); return; }
      if (pending.size >= MAX_PENDING) {
        diagnostics.note(channel, "capacity");
        // <dng-test-hooks>
        DngNetProbe?.overflow(channel, destination);
        // </dng-test-hooks>
        channel.cancel(Cr.NS_BINDING_ABORTED); return;
      }
      const id = Services.uuid.generateUUID().toString().replace(/[{}-]/g, "");
      channel.suspend();
      const p = { channel, tab, context: top, global, frameContext:bc, frameGlobal:bc.currentWindowGlobal, timer: null, destination, method };
      // Only Gecko's top-level web navigation can authorize a new browser tab.
      // Content does not supply this flag. Omit it on ordinary requests.
      const userNavigation = webAppNavigationEnabled && destination === "document" && bc === top &&
        info.triggeringPrincipal?.isContentPrincipal && info.hasValidUserGestureActivation;
      enqueue(id, p, { tabId: tab.id, networkId: id,
        url: channel.URI.spec, firstPartyUrl: firstParty.spec, destination,
        method, ...(userNavigation ? { userNavigation: true } : {}) });
    } catch (e) {
      // An unclassifiable channel must never be stranded suspended.
      for (const [id, p] of pending) if (p.channel === channel) finish(id);
    }
  }
  // A packaged substitute, sent as a data: URL: bounded, a plain MIME type,
  // base64 or percent-encoded. The bytes, the type and, for fetch/XHR, the
  // CORS answer the requesting document needs to read it.
  function answer(tab, msg) {
    if (typeof msg.networkId !== "string" || !/^[0-9a-f]{32}$/.test(msg.networkId) ||
        !["allow", "block", "redirect"].includes(msg.action) ||
        typeof msg.redirectUrl !== "string")
      throw new Error("invalid-argument");
    const p = pending.get(msg.networkId);
    if (!p || !p.sent || (tab === null ? !p.worker : p.worker || p.tab !== tab)) throw new Error("unknown-network-request");
    let target = null;
    if (msg.action === "redirect") {
      try { target = Services.io.newURI(msg.redirectUrl); } catch (e) {}
      if (!web(target) || (p.channel.URI.schemeIs("https") && !target.schemeIs("https")))
        throw new Error("url-rejected");
    } else if (msg.redirectUrl !== "") throw new Error("invalid-argument");
    if (!finish(msg.networkId, msg.action, target)) throw new Error("stale-document");
  }
  function retire(tab) {
    const wasDraining = draining;
    draining = true;
    try { for (const [id, p] of pending) if (p.tab === tab) finish(id); }
    finally { draining = wasDraining; }
    drain();
  }
  function install() {
    Services.obs.addObserver({ observe }, "http-on-modify-request");
    diagnostics.install();
    // <dng-test-hooks>
    DngNetProbe?.install(() => pending.size);
    // </dng-test-hooks>
  }
  // <dng-test-hooks>
  // Tests only (test_network, DNG_TEST_INPUT): one host-originated request as
  // the host's own services make them (system principal, no tab), optionally
  // asking to bypass the proxy and/or to "be conservative". Reports how it
  // ended, whether the bypass was accepted and the effective network prefs.
  function testRequest(msg) {
    let uri = null;
    try { uri = Services.io.newURI(msg.url); } catch (e) {}
    if (!web(uri) || typeof msg.bypassProxy !== "boolean" || typeof msg.beConservative !== "boolean")
      throw new Error("invalid-argument");
    const bool = name => Services.prefs.getPrefType(name) === Services.prefs.PREF_BOOL ? Services.prefs.getBoolPref(name) : null;
    const prefs = { allowBypass: bool("network.proxy.allow_bypass"), failoverDirect: bool("network.proxy.failover_direct"),
      proxyType: Services.prefs.getIntPref("network.proxy.type"),
      httpProxy: Services.prefs.getStringPref("network.proxy.http", "") + ":" + Services.prefs.getIntPref("network.proxy.http_port", 0),
      forceResolve: Services.prefs.getStringPref("network.dns.forceResolve", ""),
      trrMode: Services.prefs.getIntPref("network.trr.mode", 0) };
    const channel = Services.io.newChannelFromURI(uri, null, Services.scriptSecurityManager.getSystemPrincipal(), null,
      Ci.nsILoadInfo.SEC_ALLOW_CROSS_ORIGIN_SEC_CONTEXT_IS_NULL, Ci.nsIContentPolicy.TYPE_OTHER);
    channel.loadFlags |= Ci.nsIRequest.LOAD_BYPASS_CACHE | Ci.nsIRequest.INHIBIT_CACHING | Ci.nsIRequest.LOAD_ANONYMOUS;
    const internal = channel.QueryInterface(Ci.nsIHttpChannelInternal);
    internal.beConservative = msg.beConservative;
    let bypassRefused = false;
    if (msg.bypassProxy) {
      // Gecko refuses the flag (NS_ERROR_FAILURE) while allow_bypass is off.
      try { internal.bypassProxy = true; } catch (e) { bypassRefused = true; }
    }
    const bypassAccepted = internal.bypassProxy;
    return new Promise(resolve => {
      const timer = setTimeout(() => channel.cancel(Cr.NS_ERROR_NET_TIMEOUT), 15000);
      channel.asyncOpen({
        QueryInterface: ChromeUtils.generateQI(["nsIStreamListener", "nsIRequestObserver"]),
        onStartRequest() {},
        onDataAvailable(request, stream, offset, count) {
          const input = Cc["@mozilla.org/scriptableinputstream;1"].createInstance(Ci.nsIScriptableInputStream);
          input.init(stream);
          input.readBytes(count);
        },
        onStopRequest(request, status) {
          clearTimeout(timer);
          let httpStatus = 0, proxy = "";
          try { httpStatus = request.QueryInterface(Ci.nsIHttpChannel).responseStatus; } catch (e) {}
          try { proxy = request.QueryInterface(Ci.nsIProxiedChannel).proxyInfo?.type || ""; } catch (e) {}
          resolve({ status: "0x" + (status >>> 0).toString(16), succeeded: Components.isSuccessCode(status),
            httpStatus, proxy, bypassAccepted, bypassRefused, prefs });
        },
      });
    });
  }
  // </dng-test-hooks>
  return { feature, workerFeature, webAppNavigationFeature, install, answer, retire,
    get workerEnabled() { return workerEnabled; },
    // <dng-test-hooks>
    testRequest,
    // </dng-test-hooks>
    get enabled() { return enabled; },
    negotiate(features) {
      enabled = Array.isArray(features) && features.includes(feature);
      workerEnabled = enabled && features.includes(workerFeature);
      webAppNavigationEnabled = enabled && features.includes(webAppNavigationFeature);
    },
  };
})();
