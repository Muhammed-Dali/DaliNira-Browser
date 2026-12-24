/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at http://mozilla.org/MPL/2.0/. */

/* DaliNira's WebExtension application layer (parent process, extension API
 * global). Firefox supplies this layer in browser/components/extensions
 * (tabbrowser) and GeckoView in mobile/shared/components/extensions; this
 * file is modeled on GeckoView's ext-android.js.
 *
 * It maps DaliNira's host tabs (DngTabs records, chrome://dng/content/tabs.js)
 * and display windows (windowtype "dalinira:geckohost") to the toolkit
 * trackers that webRequest, webNavigation, scripting, runtime and the tabs and
 * windows APIs rely on (apiManager.global.tabTracker / windowTracker, and
 * extension.tabManager / windowManager).
 *
 * Only extensions reach this code; web content never does. It observes the
 * host (the display windows' browser stacks) and never changes how the host
 * creates, moves or closes tabs. Tab ids are integers issued here, once per
 * DaliNira tab record, and never reused within a session.
 */
"use strict";

ChromeUtils.defineESModuleGetters(this, {
  PrivateBrowsingUtils: "resource://gre/modules/PrivateBrowsingUtils.sys.mjs",
});
var { DaliNiraHostRegistry } = ChromeUtils.importESModule(
  "chrome://dng/content/DaliNiraHostRegistry.sys.mjs"
);
var { ExtensionUtils } = ChromeUtils.importESModule(
  "resource://gre/modules/ExtensionUtils.sys.mjs"
);
var { effectiveTabUrl } = ChromeUtils.importESModule(
  "chrome://dng/content/DaliNiraTabUrl.sys.mjs"
);
var { DefaultWeakMap } = ExtensionUtils;
var { defineLazyGetter } = ExtensionCommon;

const DNG_DISPLAY_TYPE = "dalinira:geckohost";
const DngBrowserStatusFilter = Components.Constructor(
  "@mozilla.org/appshell/component/browser-status-filter;1",
  "nsIWebProgress",
  "addProgressListener"
);
const DNG_PROGRESS_FLAGS =
  Ci.nsIWebProgress.NOTIFY_STATE_ALL | Ci.nsIWebProgress.NOTIFY_LOCATION;

// The host's services, once its controller registered them.
function dngService(name) {
  const service = DaliNiraHostRegistry.service(name);
  if (!service) {
    throw new ExtensionError("The DaliNira host is not ready");
  }
  return service;
}
function dngTabsOrNull() {
  return DaliNiraHostRegistry.service("DngTabs");
}
// A DaliNira tab record is live while the host registry still holds it.
function dngIsLive(record) {
  return !!record && dngTabsOrNull()?.tabs.get(record.id) === record;
}
function dngStack(window) {
  return window?.document?.getElementById("browser-stack") ?? null;
}
// The tab browsers of a display window (placeholders of a tab move and the
// print browser are not tabs: the host registry does not hold them).
function dngTabBrowsers(window) {
  const tabs = dngTabsOrNull();
  const stack = dngStack(window);
  if (!tabs || !stack) {
    return [];
  }
  return [...stack.children].filter(
    node => node.localName === "browser" && tabs.tabForBrowser(node)
  );
}
function dngDisplayOf(window) {
  const tabs = dngService("DngTabs");
  for (const record of tabs.tabs.values()) {
    if (record.display.window === window) {
      return record.display;
    }
  }
  return dngService("DngDisplays").primary;
}

// A web progress listener over every tab browser of one display window, the
// equivalent of tabbrowser's addTabsProgressListener: the listener receives
// the browser first, as WindowTrackerBase listeners expect.
class DngWindowProgress {
  constructor(window, listener) {
    this.window = window;
    this.listener = listener;
    this.browsers = new Map(); // browser -> { filter, target }
    const stack = dngStack(window);
    this.observer = stack ? new window.MutationObserver(() => this.sync()) : null;
    this.observer?.observe(stack, { childList: true });
    this.onTabCreated = record => {
      if (record?.display?.window === this.window) this.sync();
    };
    DaliNiraHostRegistry.tabCreatedListeners.add(this.onTabCreated);
    this.sync();
  }
  sync() {
    const live = new Set(dngTabBrowsers(this.window));
    for (const browser of [...this.browsers.keys()]) {
      if (!live.has(browser)) {
        this.detach(browser);
      }
    }
    for (const browser of live) {
      if (!this.browsers.has(browser)) {
        this.attach(browser);
      }
    }
  }
  attach(browser) {
    const listener = this.listener;
    const target = {
      QueryInterface: ChromeUtils.generateQI([
        "nsIWebProgressListener",
        "nsISupportsWeakReference",
      ]),
      onStateChange(webProgress, request, stateFlags, status) {
        listener.onStateChange?.(browser, webProgress, request, stateFlags, status);
      },
      onLocationChange(webProgress, request, locationURI, flags) {
        listener.onLocationChange?.(browser, webProgress, request, locationURI, flags);
      },
      onProgressChange() {},
      onStatusChange() {},
      onSecurityChange() {},
      onContentBlockingEvent() {},
    };
    try {
      const filter = new DngBrowserStatusFilter(target, DNG_PROGRESS_FLAGS);
      browser.addProgressListener(filter, DNG_PROGRESS_FLAGS);
      this.browsers.set(browser, { filter, target });
    } catch (e) {
      Cu.reportError(e);
    }
  }
  detach(browser) {
    const entry = this.browsers.get(browser);
    this.browsers.delete(browser);
    if (!entry) {
      return;
    }
    try {
      entry.filter.removeProgressListener(entry.target, DNG_PROGRESS_FLAGS);
    } catch (e) {}
    try {
      browser.removeProgressListener(entry.filter);
    } catch (e) {}
  }
  destroy() {
    DaliNiraHostRegistry.tabCreatedListeners.delete(this.onTabCreated);
    this.observer?.disconnect();
    for (const browser of [...this.browsers.keys()]) {
      this.detach(browser);
    }
  }
}

class DngWindowTracker extends WindowTrackerBase {
  constructor(...args) {
    super(...args);
    this.dngProgress = new DefaultWeakMap(() => new Map());
  }

  isBrowserWindow(window) {
    const { documentElement } = window.document;
    return documentElement?.getAttribute("windowtype") === DNG_DISPLAY_TYPE;
  }

  // The display window of the tab the embedder last selected: DaliNira's Qt
  // window owns focus, so Gecko's window z-order is not the user's.
  get topWindow() {
    const tabs = dngTabsOrNull();
    const active = tabs?.tabs.get(tabs.activeId);
    const window = active?.display?.window;
    if (window && !window.closed) {
      return window;
    }
    return Services.wm.getMostRecentWindow(DNG_DISPLAY_TYPE);
  }

  get topNonPBWindow() {
    const window = this.topWindow;
    if (window && !PrivateBrowsingUtils.isWindowPrivate(window)) {
      return window;
    }
    return Services.wm.getMostRecentNonPBWindow(DNG_DISPLAY_TYPE);
  }

  addProgressListener(window, listener) {
    const listeners = this.dngProgress.get(window);
    if (!listeners.has(listener)) {
      listeners.set(listener, new DngWindowProgress(window, listener));
    }
  }

  removeProgressListener(window, listener) {
    const listeners = this.dngProgress.get(window);
    listeners.get(listener)?.destroy();
    listeners.delete(listener);
  }
}

class DngTabTracker extends TabTrackerBase {
  constructor(...args) {
    super(...args);
    this.dngIds = new WeakMap(); // record -> integer id
    this.dngRecords = new Map(); // integer id -> record
    this.dngNextId = 1;
    this.dngKnown = new WeakMap(); // browser element -> record
    this.dngSeen = new WeakSet(); // records already reported as created
    this.dngObservers = new WeakMap(); // display window -> MutationObserver
    this.dngActive = new WeakMap(); // display window -> active integer id
  }

  init() {
    if (this.initialized) {
      return;
    }
    this.initialized = true;
    DaliNiraHostRegistry.tabCreatedListeners.add(record => this.dngNotifyCreated(record));
    windowTracker.addOpenListener(window => this.dngWatch(window, false));
    windowTracker.addCloseListener(window => this.dngUnwatch(window));
    for (const window of windowTracker.browserWindows()) {
      this.dngWatch(window, true);
    }
  }

  dngNotifyCreated(record) {
    if (!record?.browser || !record.display?.window) return;
    if (!this.dngObservers.has(record.display.window)) this.dngWatch(record.display.window, false);
    this.dngKnown.set(record.browser, record);
    if (!this.dngSeen.has(record)) {
      this.dngSeen.add(record);
      this.emit("tab-created", { nativeTab: record });
    }
  }

  dngWatch(window, initial = true) {
    const stack = dngStack(window);
    if (!stack || this.dngObservers.has(window)) {
      return;
    }
    // Tabs already open before the tracker initializes are not reported as
    // created; tabs belonging to newly opened windows (such as Web App windows)
    // must be emitted so extensions like uBlock Origin track them immediately.
    for (const browser of dngTabBrowsers(window)) {
      const record = dngTabsOrNull()?.tabForBrowser(browser);
      if (record) {
        this.dngKnown.set(browser, record);
        if (!this.dngSeen.has(record)) {
          this.dngSeen.add(record);
          if (!initial) this.emit("tab-created", { nativeTab: record });
        }
      }
    }
    const active = this.dngActiveRecord(window);
    if (active) {
      this.dngActive.set(window, this.getId(active));
    }
    const observer = new window.MutationObserver(mutations =>
      this.dngMutations(window, mutations)
    );
    observer.observe(stack, {
      childList: true,
      subtree: true,
      attributes: true,
      attributeFilter: ["primary"],
    });
    this.dngObservers.set(window, observer);
  }

  dngUnwatch(window) {
    this.dngObservers.get(window)?.disconnect();
    this.dngObservers.delete(window);
    for (const [id, record] of [...this.dngRecords]) {
      if (record.display?.window === window && !dngIsLive(record)) {
        this.dngRemoved(record, id, window, true);
      }
    }
  }

  dngActiveRecord(window) {
    const tabs = dngTabsOrNull();
    for (const record of tabs?.tabs.values() ?? []) {
      if (record.display.window === window && tabs.isActive(record)) {
        return record;
      }
    }
    return null;
  }

  dngRemoved(record, id, window, isWindowClosing) {
    this.dngRecords.delete(id);
    this.emit("tab-removed", {
      nativeTab: record,
      tabId: id,
      windowId: windowTracker.getId(window),
      isWindowClosing,
    });
  }

  dngMutations(window, mutations) {
    const tabs = dngTabsOrNull();
    if (!tabs) {
      return;
    }
    for (const mutation of mutations) {
      if (mutation.type !== "childList") {
        continue;
      }
      for (const node of mutation.removedNodes) {
        const record = this.dngKnown.get(node);
        if (!record || node.isConnected) {
          continue;
        }
        this.dngKnown.delete(node);
        // A tab move or a browser swap keeps the record: only a closed tab
        // leaves the registry.
        if (!dngIsLive(record) && this.dngIds.has(record)) {
          this.dngRemoved(record, this.dngIds.get(record), window,
            !!record.display?.closing);
        }
      }
      for (const node of mutation.addedNodes) {
        if (node.localName !== "browser") {
          continue;
        }
        const record = tabs.tabForBrowser(node);
        if (!record) {
          continue;
        }
        this.dngKnown.set(node, record);
        if (!this.dngSeen.has(record)) {
          this.dngSeen.add(record);
          this.emit("tab-created", { nativeTab: record });
        }
      }
    }
    // The host marks the selected browser of a display "primary".
    const active = this.dngActiveRecord(window);
    if (active) {
      const tabId = this.getId(active);
      const previousTabId = this.dngActive.get(window);
      if (previousTabId !== tabId) {
        this.dngActive.set(window, tabId);
        this.emit("tab-activated", {
          nativeTab: active,
          tabId,
          previousTabId,
          windowId: windowTracker.getId(window),
          isPrivate: PrivateBrowsingUtils.isBrowserPrivate(active.browser),
        });
      }
    }
  }

  getId(nativeTab) {
    let id = this.dngIds.get(nativeTab);
    if (!id) {
      id = this.dngNextId++;
      this.dngIds.set(nativeTab, id);
      this.dngRecords.set(id, nativeTab);
    }
    return id;
  }

  getTab(id, default_ = undefined) {
    const record = this.dngRecords.get(id);
    if (dngIsLive(record)) {
      return record;
    }
    if (default_ !== undefined) {
      return default_;
    }
    throw new ExtensionError(`Invalid tab ID: ${id}`);
  }

  getTabForBrowser(browser) {
    return dngTabsOrNull()?.tabForBrowser(browser) ?? null;
  }

  // Called for every network request (webRequest, proxy) and extension view:
  // background pages and popups are not tabs (-1).
  // The host's tab record knows its display window; the element's ownerGlobal
  // is not reliable from this scope.
  getBrowserData(browser) {
    const record = browser ? this.getTabForBrowser(browser) : null;
    if (!record) {
      return { tabId: -1, windowId: -1 };
    }
    const window = record.display?.window ?? browser.ownerGlobal;
    return {
      tabId: this.getId(record),
      windowId: window ? windowTracker.getId(window) : -1,
    };
  }

  get activeTab() {
    const tabs = dngTabsOrNull();
    const record = tabs?.tabs.get(tabs.activeId);
    return record ?? null;
  }
}

const windowTracker = new DngWindowTracker();
const tabTracker = new DngTabTracker();

Object.assign(global, { tabTracker, windowTracker });

class Tab extends TabBase {
  // A tab's first load still in flight (start-up): the pending web address,
  // so extensions such as uBO register that site's early rules before it
  // commits. See DaliNiraTabUrl.sys.mjs.
  get _url() {
    const current = this.browser.currentURI;
    const loading = !!(this.browser.browsingContext?.webProgress?.isLoadingDocument ||
      this.browser.webProgress?.isLoadingDocument || this.nativeTab.pendingWebLoad);
    const url = effectiveTabUrl(current?.spec ?? "about:blank", this.nativeTab.lastUrl, loading);
    return url;
  }
  get _uri() {
    const current = this.browser.currentURI;
    const url = this._url;
    if (current && url === current.spec) return current;
    try { return Services.io.newURI(url); } catch (e) { return current; }
  }
  get _favIconUrl() {
    return undefined;
  }
  get attention() {
    return false;
  }
  get audible() {
    return undefined;
  }
  get autoDiscardable() {
    return true;
  }
  get browser() {
    return this.nativeTab.browser;
  }
  get cookieStoreId() {
    const userContextId =
      Number(this.browser.getAttribute("usercontextid")) || 0;
    return getCookieStoreIdForTab(this, { userContextId });
  }
  get discarded() {
    return !!this.nativeTab.lifecycleDiscarded;
  }
  get height() {
    return this.browser.clientHeight;
  }
  get width() {
    return this.browser.clientWidth;
  }
  get hidden() {
    return false;
  }
  get incognito() {
    return PrivateBrowsingUtils.isBrowserPrivate(this.browser);
  }
  // The host registry's order within the display window.
  get index() {
    const tabs = dngService("DngTabs");
    const display = this.nativeTab.display;
    return [...tabs.tabs.values()]
      .filter(record => record.display === display)
      .indexOf(this.nativeTab);
  }
  get lastAccessed() {
    return undefined;
  }
  get mutedInfo() {
    return { muted: false };
  }
  get openerTabId() {
    return undefined;
  }
  get pinned() {
    return false;
  }
  get active() {
    return dngService("DngTabs").isActive(this.nativeTab);
  }
  get highlighted() {
    return this.active;
  }
  get status() {
    return (this.browser.browsingContext?.webProgress?.isLoadingDocument ||
      this.browser.webProgress?.isLoadingDocument || this.nativeTab.pendingWebLoad) ? "loading" : "complete";
  }
  get successorTabId() {
    return -1;
  }
  get groupId() {
    return -1;
  }
  get splitViewId() {
    return -1;
  }
  get window() {
    return this.nativeTab.display.window;
  }
  get windowId() {
    return windowTracker.getId(this.window);
  }
  get isArticle() {
    return false;
  }
  get isInReaderMode() {
    return false;
  }
  get sharingState() {
    return { screen: undefined, microphone: false, camera: false };
  }
}

class Window extends WindowBase {
  get type() {
    return "normal";
  }
  get focused() {
    return this.window === windowTracker.topWindow;
  }
  get top() {
    return this.window.screenY;
  }
  get left() {
    return this.window.screenX;
  }
  get width() {
    return this.window.outerWidth;
  }
  get height() {
    return this.window.outerHeight;
  }
  get incognito() {
    return PrivateBrowsingUtils.isWindowPrivate(this.window);
  }
  get alwaysOnTop() {
    return false;
  }
  get isLastFocused() {
    return this.window === windowTracker.topWindow;
  }
  get state() {
    return "normal";
  }
  *dngRecords() {
    for (const record of dngService("DngTabs").tabs.values()) {
      if (record.display.window === this.window) {
        yield record;
      }
    }
  }
  *getTabs() {
    const { tabManager } = this.extension;
    for (const record of this.dngRecords()) {
      yield tabManager.getWrapper(record);
    }
  }
  *getHighlightedTabs() {
    const active = this.activeTab;
    if (active) {
      yield active;
    }
  }
  get activeTab() {
    const { tabManager } = this.extension;
    const tabs = dngService("DngTabs");
    for (const record of this.dngRecords()) {
      if (tabs.isActive(record)) {
        return tabManager.getWrapper(record);
      }
    }
    return null;
  }
  getTabAtIndex(index) {
    const record = [...this.dngRecords()][index];
    return record ? this.extension.tabManager.getWrapper(record) : undefined;
  }
}

Object.assign(global, { Tab, Window });

class TabManager extends TabManagerBase {
  get(tabId, default_ = undefined) {
    const nativeTab = tabTracker.getTab(tabId, default_);
    if (nativeTab) {
      return this.getWrapper(nativeTab);
    }
    return default_;
  }
  addActiveTabPermission(nativeTab = tabTracker.activeTab) {
    return super.addActiveTabPermission(nativeTab);
  }
  revokeActiveTabPermission(nativeTab = tabTracker.activeTab) {
    return super.revokeActiveTabPermission(nativeTab);
  }
  canAccessTab(nativeTab) {
    return (
      this.extension.privateBrowsingAllowed ||
      !PrivateBrowsingUtils.isBrowserPrivate(nativeTab.browser)
    );
  }
  wrapTab(nativeTab) {
    return new Tab(this.extension, nativeTab, tabTracker.getId(nativeTab));
  }
}

class WindowManager extends WindowManagerBase {
  get(windowId, context) {
    const window = windowTracker.getWindow(windowId, context);
    return this.getWrapper(window);
  }
  *getAll(context) {
    for (const window of windowTracker.browserWindows()) {
      if (!this.canAccessWindow(window, context)) {
        continue;
      }
      const wrapped = this.getWrapper(window);
      if (wrapped) {
        yield wrapped;
      }
    }
  }
  wrapWindow(window) {
    return new Window(this.extension, window, windowTracker.getId(window));
  }
}

// The host loads extension tabs with the caller's principal. The embedder
// adopts the existing browser into the requested window's tab strip.
global.dngOpenTab = function dngOpenTab(url, principal, { active = true, window = null } = {}) {
  const tabs = dngService("DngTabs");
  const ipc = dngService("DngIpc");
  if (!ipc.connected || ipc.protocol < 2) {
    throw new ExtensionError("The DaliNira embedder is not connected");
  }
  const display = dngDisplayOf(window ?? windowTracker.topWindow);
  const record = tabs.create("about:blank", {
    skipLoad: true,
    source: "extension",
    display,
    openerTabId: display.activeTabId,
    activate: active,
  });
  if (url && url !== "about:blank") {
    record.browser.fixupAndLoadURIString(url, {
      loadFlags: Ci.nsIWebNavigation.LOAD_FLAGS_NONE,
      triggeringPrincipal: principal,
    });
  }
  return record;
};

// Closes a tab the way the host closes one on a page's window.close(): with
// the protocol-3 embedder the embedder decides (it may keep unsaved input).
global.dngCloseTab = function dngCloseTab(record) {
  const tabs = dngService("DngTabs");
  const ipc = dngService("DngIpc");
  if (ipc.connected && ipc.protocol === 3) {
    ipc.send("view-close-requested", { tabId: record.id });
  } else if (ipc.connected && ipc.protocol >= 2) {
    tabs.close(record.id);
  } else {
    throw new ExtensionError("The DaliNira embedder is not connected");
  }
};

const { ExtensionParent: DngPopupExtensionParent } = ChromeUtils.importESModule(
  "resource://gre/modules/ExtensionParent.sys.mjs"
);

const { EventEmitter: DngActionEventEmitter } = ChromeUtils.importESModule(
  "resource://gre/modules/EventEmitter.sys.mjs"
);

// The per-tab and per-window values of an action (toolbar, page or sidebar):
// a tab's values inherit its window's, a window's the action's defaults.
class DngActionContext extends DngActionEventEmitter {
  constructor(defaults) {
    super();
    this.defaults = defaults;
    this.data = new WeakMap();
    windowTracker.addListener("progress", this);
  }

  get(target) {
    let data = this.data.get(target);
    if (!data) {
      const window = target.display?.window;
      data = Object.create(window ? this.get(window) : this.defaults());
      this.data.set(target, data);
    }
    return data;
  }

  clear(target) {
    this.data.delete(target);
  }

  onLocationChange(browser, progress, _request, _uri, flags) {
    if (!progress.isTopLevel || flags & Ci.nsIWebProgressListener.LOCATION_CHANGE_SAME_DOCUMENT) {
      return;
    }
    const tab = tabTracker.getTabForBrowser(browser);
    if (tab) {
      this.emit("location-change", tab, true);
    }
  }

  shutdown() {
    windowTracker.removeListener("progress", this);
  }
}

// The popup of an extension's toolbar or page action: a panel in the tab's
// display window holding the extension page `url`. `owner` is the action
// (its extension, and its open popups by display: { tab, panel }).
// Firefox's extension popup limits (ExtensionPopups.sys.mjs) and look: a
// rounded, bordered card sized to its content, with a soft shadow.
const POPUP_MAX_WIDTH = 800;
const POPUP_MAX_HEIGHT = 600;
const POPUP_INITIAL_WIDTH = 250;
const POPUP_INITIAL_HEIGHT = 120;
const POPUP_MARGIN = 6;
const POPUP_STYLE_ID = "dng-action-popup-style";
const POPUP_STYLE = `
panel.dng-action-popup {
  --panel-padding: 0px;
  --panel-border-radius: 8px;
  --panel-border-color: color-mix(in srgb, currentColor 22%, transparent);
  --panel-background-color: Field;
  --panel-box-shadow-margin: 6px;
  --panel-box-shadow: 0 2px 14px rgba(0, 0, 0, 0.35);
}
panel.dng-action-popup::part(content) {
  overflow: clip;
}
panel.dng-action-popup > browser {
  border-radius: 7px;
  background: transparent;
}
`;

function ensurePopupStyle(document) {
  if (document.getElementById(POPUP_STYLE_ID)) return;
  const style = document.createElementNS("http://www.w3.org/1999/xhtml", "style");
  style.id = POPUP_STYLE_ID;
  style.textContent = POPUP_STYLE;
  document.documentElement.appendChild(style);
}

const { NetUtil: DngPopupNetUtil } = ChromeUtils.importESModule("resource://gre/modules/NetUtil.sys.mjs");

// A PNG from the extension's package, as base64 (at most 16 KiB).
function dngFetchActionPng(extension, url, tab) {
  return new Promise(resolve => {
    try {
      DngPopupNetUtil.asyncFetch({
        uri: url,
        loadingPrincipal: extension.principal,
        securityFlags: Ci.nsILoadInfo.SEC_REQUIRE_SAME_ORIGIN_INHERITS_SEC_CONTEXT,
        contentPolicyType: Ci.nsIContentPolicy.TYPE_IMAGE,
      }, (stream, status) => {
        try {
          const length = Components.isSuccessCode(status) ? stream.available() : 0;
          resolve(length && length <= 16384 ? tab.display.window.btoa(
            DngPopupNetUtil.readInputStreamToString(stream, length)
          ) : "");
        } catch (error) {
          Cu.reportError(error);
          resolve("");
        } finally {
          try { stream.close(); } catch (error) {}
        }
      });
    } catch (error) {
      Cu.reportError(error);
      resolve("");
    }
  });
}

// Any image the extension's action shows, drawn into a 32x32 PNG (base64)
// in the tab's chrome display window. Empty when it cannot be drawn.
function dngRasterizeActionIcon(url, tab) {
  const window = tab.display?.window;
  if (!window) return Promise.resolve("");
  return new Promise(resolve => {
    let done = false;
    const finish = value => {
      if (done) return;
      done = true;
      resolve(value);
    };
    try {
      const image = new window.Image();
      image.onload = () => {
        try {
          const canvas = window.document.createElementNS("http://www.w3.org/1999/xhtml", "canvas");
          canvas.width = 32;
          canvas.height = 32;
          canvas.getContext("2d").drawImage(image, 0, 0, 32, 32);
          const data = canvas.toDataURL("image/png");
          const base64 = data.startsWith("data:image/png;base64,") ? data.slice(22) : "";
          finish(base64.length <= 21848 ? base64 : "");
        } catch (error) {
          finish("");
        }
      };
      image.onerror = () => finish("");
      image.src = url;
      window.setTimeout(() => finish(""), 5000);
    } catch (error) {
      finish("");
    }
  });
}

// An action's current icon, nearest 32 px, as base64 PNG (empty if none):
// a small PNG is passed on as it is; any other image the extension uses
// (SVG, a larger PNG, a data: URL from setIcon({imageData})) is drawn once
// into a 32 px PNG.
global.dngActionIcon = async function dngActionIcon(extension, values, tab) {
  const { icon } = DngPopupExtensionParent.IconDetails.getPreferredIcon(values.icon ?? {}, extension, 32);
  let data = "";
  if (typeof icon === "string" && icon.startsWith(extension.baseURI.spec) && icon.endsWith(".png")) {
    data = await dngFetchActionPng(extension, icon, tab);
  }
  if (!data && typeof icon === "string" &&
      (icon.startsWith(extension.baseURI.spec) || icon.startsWith("data:image/"))) {
    data = await dngRasterizeActionIcon(icon, tab);
  }
  return data;
};

global.dngShowActionPopup = function dngShowActionPopup(owner, tab, url, topInset = 0) {
  const { display } = tab;
  const document = display.document;
  const popupUrl = new display.window.URL(url);
  // The clicked tab's id, for every extension: a popup that reads it (uBlock
  // Origin's does) targets that tab instead of guessing the last focused
  // window's; a popup that does not read it ignores the parameter. A
  // parameter of the popup's own is never replaced.
  if (!popupUrl.searchParams.has("tabId")) popupUrl.searchParams.set("tabId", tabTracker.getId(tab));
  ensurePopupStyle(document);
  const panel = document.createXULElement("panel");
  panel.setAttribute("type", "arrow");
  panel.classList.add("dng-action-popup");
  const browser = document.createXULElement("browser");
  browser.setAttribute("type", "content");
  browser.setAttribute("nodefaultsrc", "true");
  browser.setAttribute("disableglobalhistory", "true");
  browser.setAttribute("messagemanagergroup", "webext-browsers");
  browser.setAttribute("webextension-view-type", "popup");
  const group = dngBrowsingContextGroupId(owner.extension);
  if (group) browser.setAttribute("initialBrowsingContextGroupId", group);
  if (owner.extension.remote) {
    browser.setAttribute("remote", "true");
    browser.setAttribute("remoteType", owner.extension.remoteType);
    browser.setAttribute("maychangeremoteness", "true");
  }
  // As Firefox: the popup takes its content's preferred size (reported by
  // ext-browser-content.js), within 800x600 and the page area, and stays
  // aligned to the top right of the page area below the toolbar.
  const maxWidth = Math.max(1, Math.min(POPUP_MAX_WIDTH, display.stack.clientWidth - 2 * POPUP_MARGIN));
  const maxHeight = Math.max(1, Math.min(POPUP_MAX_HEIGHT, display.stack.clientHeight - topInset - 2 * POPUP_MARGIN));
  const offsetY = topInset + POPUP_MARGIN;
  let width = Math.min(POPUP_INITIAL_WIDTH, maxWidth);
  let height = Math.min(POPUP_INITIAL_HEIGHT, maxHeight);
  const offsetX = () => Math.max(0, display.stack.clientWidth - width - POPUP_MARGIN);
  const applySize = () => {
    browser.style.width = width + "px";
    browser.style.height = height + "px";
  };
  applySize();
  const close = () => panel.hidePopup();
  const cleanup = () => {
    if (owner.popups.get(display)?.panel === panel) {
      owner.popups.delete(display);
      tab.actionPopup = false;
    }
    display.window.removeEventListener("unload", cleanup);
    panel.remove();
  };
  panel.addEventListener("popuphidden", cleanup, { once: true });
  panel.addEventListener("popupshown", () => {
    // The content size may have arrived while the panel was still opening:
    // place it again so its right edge stays inside the page area.
    panel.moveToAnchor(display.stack, "overlap", offsetX(), offsetY);
    browser.focus();
  }, { once: true });
  display.window.addEventListener("unload", cleanup, { once: true });
  browser.addEventListener("DOMWindowClose", event => {
    if (event.target !== browser) return;
    event.preventDefault();
    close();
  });
  browser.addEventListener("oop-browser-crashed", close);
  panel.appendChild(browser);
  owner.popups.set(display, { tab, panel });
  tab.actionPopup = true;  // in the tab's state report
  let loaded = false;
  const loadPopup = () => {
    if (loaded || owner.popups.get(display)?.panel !== panel || !browser.messageManager) return;
    loaded = true;
    browser.removeEventListener("XULFrameLoaderCreated", loadPopup);
    try {
      DngPopupExtensionParent.apiManager.emit("extension-browser-inserted", browser);
      const mm = browser.messageManager;
      mm.addMessageListener("Extension:BrowserResized", ({ data }) => {
        if (owner.popups.get(display)?.panel !== panel) return;
        const w = Number(data?.width), h = Number(data?.height);
        if (!Number.isFinite(w) || !Number.isFinite(h) || w < 1 || h < 1) return;
        width = Math.min(Math.ceil(w), maxWidth);
        height = Math.min(Math.ceil(h), maxHeight);
        applySize();
        if (panel.state === "open" || panel.state === "showing")
          panel.moveToAnchor(display.stack, "overlap", offsetX(), offsetY);
      });
      mm.addMessageListener("Extension:BrowserBackgroundChanged", ({ data }) => {
        const background = typeof data?.background === "string" ? data.background : "";
        // A computed CSS color from the popup document only.
        if (/^(rgba?|color)\([0-9a-z.,% \-]*\)$|^#[0-9a-f]{3,8}$/i.test(background))
          panel.style.setProperty("--panel-background-color", background);
      });
      mm.loadFrameScript("chrome://extensions/content/ext-browser-content.js", false, true);
      mm.sendAsyncMessage("Extension:InitBrowser", {
        allowScriptsToClose: true, fixedWidth: false, maxWidth, maxHeight, stylesheets: [],
      });
      browser.loadURI(Services.io.newURI(popupUrl.href), { triggeringPrincipal: owner.extension.principal });
    } catch (error) {
      Cu.reportError(error);
      close();
      cleanup();
    }
  };
  browser.addEventListener("XULFrameLoaderCreated", loadPopup);
  try {
    document.documentElement.appendChild(panel);
    if (owner.popups.get(display)?.panel === panel) {
      panel.openPopup(display.stack, "overlap", offsetX(), offsetY);
      if (browser.messageManager) loadPopup();
    }
  } catch (error) {
    cleanup();
    throw error;
  }
};

// The browsing context group of an extension's running instance, for its
// panel browsers (popups, sidebar), or 0. Gecko's registered policy, not
// extension.policy: for an extension installed while the host runs (AMO or a
// file) that object is not the active one, and reading the group from an
// inactive policy throws (the live check found the sidebar failing so).
global.dngBrowsingContextGroupId = function dngBrowsingContextGroupId(extension) {
  for (const policy of [WebExtensionPolicy.getByID(extension.id), extension.policy]) {
    try {
      if (policy?.active) return policy.browsingContextGroupId;
    } catch (e) {}
  }
  return 0;
};

// The selected tab record of a display window, or null.
global.dngActiveTabOf = function dngActiveTabOf(window) {
  const tabs = dngTabsOrNull();
  if (!tabs || !window) return null;
  for (const record of tabs.tabs.values()) {
    if (record.display?.window === window && tabs.isActive(record) && !record.closing) {
      return record;
    }
  }
  return null;
};

// The actions an extension's commands may run (ExtensionShortcuts:
// _execute_browser_action / _execute_action, _execute_page_action,
// _execute_sidebar_action): { triggerAction(window) } or undefined.
function dngActionFor(registry, extension) {
  const action = registry.get(extension.id);
  return action ? { triggerAction: window => action.triggerOn(window) } : undefined;
}
global.browserActionFor = extension => dngActionFor(DaliNiraHostRegistry.browserActions, extension);
global.pageActionFor = extension => dngActionFor(DaliNiraHostRegistry.pageActions, extension);
global.sidebarActionFor = extension => dngActionFor(DaliNiraHostRegistry.sidebarActions, extension);

/* eslint-disable mozilla/balanced-listeners */
extensions.on("startup", (type, extension) => {
  defineLazyGetter(extension, "tabManager", () => new TabManager(extension));
  defineLazyGetter(extension, "windowManager", () => new WindowManager(extension));
});
/* eslint-enable mozilla/balanced-listeners */

global.openOptionsPage = async extension => {
  const { optionsPageProperties } = extension;
  if (!optionsPageProperties?.page) {
    throw new ExtensionError("No options page");
  }
  // Embedded options (about:addons) do not exist in DaliNira: always a tab.
  const window = extension.privateBrowsingAllowed ? windowTracker.topWindow : windowTracker.topNonPBWindow;
  if (!window) {
    throw new ExtensionError("No DaliNira window");
  }
  dngOpenTab(optionsPageProperties.page, extension.principal, { window });
};
