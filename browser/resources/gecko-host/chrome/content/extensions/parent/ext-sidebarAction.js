/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at http://mozilla.org/MPL/2.0/. */

/* sidebarAction for DaliNira: an extension's sidebar panel.
 *
 * Firefox shows it in the browser window's sidebar box
 * (browser/components/extensions/parent/ext-sidebarAction.js). In DaliNira
 * the page area of a window is the host's display window, so the panel is
 * a box at its right edge (a splitter, then an extension browser), next to
 * the tabs' browser stack: the page keeps its left edge, so positions the
 * host reports relative to the page stay right. One sidebar per window, as
 * in Firefox. It opens from the embedder (extension_sidebar, the user's
 * choice in the extensions menu) or from the extension itself (open() and
 * toggle() need a user action, as in Firefox); every change is reported as
 * an "extension-sidebar" event so the embedder's menu shows the state.
 * Title and panel may be set per tab or per window (setTitle, setPanel).
 */
"use strict";

var { DaliNiraExtensionPolicy: DngSidebarPolicy } = ChromeUtils.importESModule(
  "chrome://dng/content/DaliNiraExtensionPolicy.sys.mjs"
);
var { ExtensionParent: DngSidebarExtensionParent } = ChromeUtils.importESModule(
  "resource://gre/modules/ExtensionParent.sys.mjs"
);

const DNG_SIDEBAR_BOX_ID = "dng-sidebar-box";
const DNG_SIDEBAR_WIDTH = 320;
const DNG_SIDEBAR_MIN_WIDTH = 200;
const DNG_SIDEBAR_STYLE_ID = "dng-sidebar-style";
const DNG_SIDEBAR_STYLE = `
#${DNG_SIDEBAR_BOX_ID} {
  min-width: ${DNG_SIDEBAR_MIN_WIDTH}px;
  max-width: 60vw;
  background: Field;
  border-inline-start: 1px solid color-mix(in srgb, currentColor 22%, transparent);
}
#${DNG_SIDEBAR_BOX_ID} > browser {
  flex: 1;
  background: Field;
}
splitter.dng-sidebar-splitter {
  appearance: none;
  width: 4px;
  min-width: 4px;
  border: none;
  background: transparent;
  cursor: ew-resize;
}
`;

class DngSidebarAction {
  constructor(extension, api) {
    this.extension = extension;
    this.api = api;
    const options = extension.manifest.sidebar_action;
    this.defaults = {
      title: options.default_title || extension.name,
      panel: options.default_panel ? extension.baseURI.resolve(options.default_panel) : "",
    };
    this.windowValues = new WeakMap();  // display window -> { title, panel }
    this.tabValues = new WeakMap();     // tab record -> { title, panel }
    this.installed = true;
    this.onActivate = (_event, { nativeTab }) => {
      // A panel set for this tab replaces the window's while it is selected.
      const window = nativeTab.display?.window;
      if (window && this.isOpen(window)) this.load(window);
    };
    tabTracker.on("tab-activated", this.onActivate);
  }

  value(name, tab, window) {
    const forTab = tab ? this.tabValues.get(tab) : null;
    if (forTab && forTab[name] !== undefined) return forTab[name];
    const forWindow = window ? this.windowValues.get(window) : null;
    if (forWindow && forWindow[name] !== undefined) return forWindow[name];
    return this.defaults[name];
  }

  // The values' target of a details object: a tab, a window or the defaults.
  target({ tabId, windowId }) {
    if (tabId != null && windowId != null) {
      throw new ExtensionError("Only one of tabId and windowId can be specified.");
    }
    if (tabId != null) {
      const tab = tabTracker.getTab(tabId);
      if (!this.extension.tabManager.canAccessTab(tab)) {
        throw new ExtensionError("Extension cannot access this tab");
      }
      return { map: this.tabValues, key: tab };
    }
    if (windowId != null) {
      return { map: this.windowValues, key: windowTracker.getWindow(windowId) };
    }
    return { map: null, key: null };
  }

  set(details, name, value) {
    const { map, key } = this.target(details);
    if (!map) {
      if (value === null) {
        if (name === "title") this.defaults.title = this.extension.manifest.sidebar_action.default_title || this.extension.name;
      } else {
        this.defaults[name] = value;
      }
    } else {
      const values = map.get(key) ?? {};
      if (value === null) delete values[name];
      else values[name] = value;
      map.set(key, values);
    }
    for (const window of windowTracker.browserWindows()) {
      if (this.isOpen(window)) {
        if (name === "panel") this.load(window);
        this.report(window);
      }
    }
  }

  get(details, name) {
    const { map, key } = this.target(details);
    if (!map) return this.defaults[name];
    if (map === this.tabValues) return this.value(name, key, key.display?.window);
    return this.value(name, null, key);
  }

  canOpenIn(window) {
    return !!window && !window.closed && windowTracker.isBrowserWindow(window) &&
      (this.extension.privateBrowsingAllowed || !PrivateBrowsingUtils.isWindowPrivate(window));
  }

  box(window) {
    return window?.document?.getElementById(DNG_SIDEBAR_BOX_ID) ?? null;
  }

  isOpen(window) {
    return this.box(window)?.getAttribute("extension") === this.extension.id;
  }

  open(window) {
    if (!this.canOpenIn(window)) return false;
    if (this.isOpen(window)) return true;
    // One sidebar per window: another extension's closes.
    const other = this.box(window)?.getAttribute("extension");
    if (other) DaliNiraHostRegistry.sidebarActions.get(other)?.close(window);
    this.createBox(window);
    this.load(window);
    this.report(window);
    return true;
  }

  close(window) {
    const box = this.box(window);
    if (!box || box.getAttribute("extension") !== this.extension.id) return false;
    if (box.previousElementSibling?.classList.contains("dng-sidebar-splitter")) {
      box.previousElementSibling.remove();
    }
    box.remove();
    window.document.documentElement.style.removeProperty("flex-direction");
    window.document.documentElement.style.removeProperty("direction");
    this.report(window);
    return true;
  }

  toggle(window) {
    return this.isOpen(window) ? this.close(window) : this.open(window);
  }

  // commands (_execute_sidebar_action): open or close in that window.
  triggerOn(window) {
    return this.toggle(window);
  }

  createBox(window) {
    const document = window.document;
    if (!document.getElementById(DNG_SIDEBAR_STYLE_ID)) {
      const style = document.createElementNS("http://www.w3.org/1999/xhtml", "style");
      style.id = DNG_SIDEBAR_STYLE_ID;
      style.textContent = DNG_SIDEBAR_STYLE;
      document.documentElement.appendChild(style);
    }
    const stack = document.getElementById("browser-stack");
    const splitter = document.createXULElement("splitter");
    splitter.classList.add("dng-sidebar-splitter");
    splitter.setAttribute("resizebefore", "none");
    splitter.setAttribute("resizeafter", "sibling");
    const box = document.createXULElement("vbox");
    box.id = DNG_SIDEBAR_BOX_ID;
    box.setAttribute("extension", this.extension.id);
    box.style.width = DNG_SIDEBAR_WIDTH + "px";
    // The display window lays out its children in a column (xul.css); with a
    // sidebar, in a row, left to right whatever the locale, so the page
    // stack keeps the window's left edge. The stack itself never moves (its
    // remote browsers would be recreated).
    document.documentElement.style.setProperty("flex-direction", "row");
    document.documentElement.style.setProperty("direction", "ltr");
    stack.after(splitter, box);
    return box;
  }

  // (Re)creates the panel browser with the panel of the window's selected
  // tab.
  load(window) {
    const box = this.box(window);
    if (!box || box.getAttribute("extension") !== this.extension.id) return;
    const url = this.value("panel", dngActiveTabOf(window), window);
    box.replaceChildren();
    if (!url || !url.startsWith(this.extension.baseURI.spec)) return;
    const document = window.document;
    const browser = document.createXULElement("browser");
    browser.setAttribute("type", "content");
    browser.setAttribute("nodefaultsrc", "true");
    browser.setAttribute("disableglobalhistory", "true");
    browser.setAttribute("messagemanagergroup", "webext-browsers");
    browser.setAttribute("webextension-view-type", "sidebar");
    const group = dngBrowsingContextGroupId(this.extension);
    if (group) browser.setAttribute("initialBrowsingContextGroupId", group);
    if (this.extension.remote) {
      browser.setAttribute("remote", "true");
      browser.setAttribute("remoteType", this.extension.remoteType);
      browser.setAttribute("maychangeremoteness", "true");
    }
    browser.addEventListener("DOMWindowClose", event => {
      if (event.target !== browser) return;
      event.preventDefault();
      this.close(window);
    });
    let loaded = false;
    const start = () => {
      if (loaded || !browser.messageManager || browser.parentNode !== box) return;
      loaded = true;
      browser.removeEventListener("XULFrameLoaderCreated", start);
      try {
        DngSidebarExtensionParent.apiManager.emit("extension-browser-inserted", browser);
        browser.messageManager.loadFrameScript("chrome://extensions/content/ext-browser-content.js", false, true);
        browser.messageManager.sendAsyncMessage("Extension:InitBrowser", {
          allowScriptsToClose: true, fixedWidth: true, maxWidth: 0, maxHeight: 0, stylesheets: [],
        });
        browser.loadURI(Services.io.newURI(url), { triggeringPrincipal: this.extension.principal });
      } catch (error) {
        Cu.reportError(error);
      }
    };
    browser.addEventListener("XULFrameLoaderCreated", start);
    box.appendChild(browser);
    if (browser.messageManager) start();
  }

  // The window's state for the embedder's menu.
  report(window) {
    const ipc = DaliNiraHostRegistry.service("DngIpc");
    const tab = dngActiveTabOf(window);
    if (!this.installed || !tab || !ipc?.connected || ipc.protocol !== 3) return;
    ipc.send("extension-sidebar", {
      tabId: tab.id,
      extensionId: this.extension.id,
      open: this.isOpen(window),
      title: String(this.value("title", tab, window) || "").slice(0, 256),
    });
  }

  onShutdown() {
    tabTracker.off("tab-activated", this.onActivate);
    for (const window of windowTracker.browserWindows()) this.close(window);
    this.installed = false;
  }
}

this.sidebarAction = class extends ExtensionAPI {
  onManifestEntry() {
    if (!DngSidebarPolicy.allowed(this.extension.id)) {
      return;
    }
    this.sidebar = new DngSidebarAction(this.extension, this);
    DaliNiraHostRegistry.sidebarActions.set(this.extension.id, this.sidebar);
  }

  onShutdown() {
    if (DaliNiraHostRegistry.sidebarActions.get(this.extension.id) === this.sidebar) {
      DaliNiraHostRegistry.sidebarActions.delete(this.extension.id);
    }
    this.sidebar?.onShutdown();
  }

  getAPI(context) {
    const sidebar = this.sidebar;
    if (!sidebar) {
      return {};
    }
    const userAction = () => {
      if (!context.callContextData?.isHandlingUserInput) {
        throw new ExtensionError("sidebarAction.open may only be called from a user input handler");
      }
      return windowTracker.topWindow;
    };
    return {
      sidebarAction: {
        async setTitle(details) {
          sidebar.set(details, "title", details.title);
        },
        getTitle(details) {
          return sidebar.get(details, "title");
        },
        async setIcon() {
          // The embedder shows the extension's own icon for its sidebar.
        },
        async setPanel(details) {
          let url = null;
          if (details.panel !== null) {
            url = context.uri.resolve(details.panel);
            if (!context.checkLoadURL(url)) {
              throw new ExtensionError(`Access denied for URL ${url}`);
            }
          }
          sidebar.set(details, "panel", url === null ? null : url);
        },
        getPanel(details) {
          return sidebar.get(details, "panel");
        },
        open() {
          sidebar.open(userAction());
        },
        close() {
          sidebar.close(userAction());
        },
        toggle() {
          sidebar.toggle(userAction());
        },
        isOpen(details) {
          const window = details.windowId != null
            ? windowTracker.getWindow(details.windowId, context)
            : windowTracker.topWindow;
          return sidebar.isOpen(window);
        },
      },
    };
  }
};
