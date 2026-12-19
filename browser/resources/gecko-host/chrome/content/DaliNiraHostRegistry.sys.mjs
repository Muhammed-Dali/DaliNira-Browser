/* The one Gecko session of this host process, shared by every chrome global.
 *
 * The session controller (chrome://dng/content/host.xhtml) is a windowless
 * chrome document: it has no widget and is never displayed, on any display
 * backend. It owns the embedder IPC, the tab registry and all policy. Display
 * windows (chrome://dng/content/display.xhtml) are uniform and only hold the
 * remote browsers; the first one starts the controller. Parent actors reach
 * the controller's services here, whichever display window their browser is
 * in. Chrome-only: web content can neither load nor reach this module.
 */
const CONTROLLER_URI = "chrome://dng/content/host.xhtml";

// In Tor mode, install per-first-party SOCKS5 proxy isolation at the earliest
// host module evaluation, before the controller or any remote tab loads.
// Normal DaliNira profiles leave `dalinira.tor.mode` false and skip this path.
if (Services.prefs.getBoolPref("dalinira.tor.mode", false)) {
  const { DaliNiraTorProxyIsolation } = ChromeUtils.importESModule(
    "chrome://dng/content/DaliNiraTorProxyIsolation.sys.mjs"
  );
  DaliNiraTorProxyIsolation.install();
}

let controllerBrowser = null;  // nsIWindowlessBrowser, kept alive here
let services = null;           // frozen, registered once by the controller
const displays = new Set();

function startController() {
  if (controllerBrowser) return;
  // As toolkit/modules/HiddenFrame.sys.mjs: a chrome docshell without a
  // widget. Chrome windows are never timer-throttled (TimeoutManager::IsActive).
  let flags = Ci.nsIWebBrowserChrome.CHROME_REMOTE_WINDOW;
  if (Services.appinfo.fissionAutostart) flags |= Ci.nsIWebBrowserChrome.CHROME_FISSION_WINDOW;
  controllerBrowser = Services.appShell.createWindowlessBrowser(true, flags);
  const systemPrincipal = Services.scriptSecurityManager.getSystemPrincipal();
  controllerBrowser.browsingContext.useGlobalHistory = false;
  controllerBrowser.loadURI(Services.io.newURI(CONTROLLER_URI), { triggeringPrincipal: systemPrincipal });
  Services.obs.addObserver(function closeController() {
    Services.obs.removeObserver(closeController, "quit-application");
    try { controllerBrowser?.close(); } catch (e) {}
    controllerBrowser = null;
  }, "quit-application");
}

export const DaliNiraHostRegistry = {
  // Every running extension's toolbar action (ext-browserAction.js), by
  // add-on id. Nothing here is specific to one extension.
  browserActions: new Map(),
  // The same for page actions (ext-pageAction.js) and sidebars
  // (ext-sidebarAction.js), by add-on id.
  pageActions: new Map(),
  sidebarActions: new Map(),
  // The menus API (ext-menus.js): every extension's context menu items and
  // the click of one, once that module is loaded.
  menus: null,
  // Synchronous listeners called when DngTabs creates a tab, before its first
  // loadURI runs (so WebExtension tab/progress trackers attach before the
  // earliest document navigation of a new tab or web app window).
  tabCreatedListeners: new Set(),
  notifyTabCreated(record) {
    for (const listener of this.tabCreatedListeners) {
      try { listener(record); } catch (e) { Cu.reportError(e); }
    }
  },
  // Re-publishes every action's state (icon, badge, title) for `target`
  // (a tab or a display window; every active tab when omitted).
  updateBrowserActions(target) {
    for (const actions of [this.browserActions, this.pageActions]) {
      for (const action of actions.values()) {
        try { action.updateOnChange(target); } catch (e) { Cu.reportError(e); }
      }
    }
  },
  // display.js: a display window finished loading. The first one starts the
  // controller; later ones are handed to it.
  addDisplay(win) {
    if (displays.has(win)) return;
    displays.add(win);
    if (services) services.DngDisplays.attach(win);
    else startController();
  },
  removeDisplay(win) {
    if (!displays.delete(win)) return;
    services?.DngDisplays.detach(win);
  },
  displays() { return [...displays]; },
  // The controller, once, when its scripts are ready.
  registerController(provided) {
    if (services) throw new Error("the session controller is already registered");
    services = Object.freeze({ ...provided });
  },
  service(name) { return services?.[name] ?? null; },
};
