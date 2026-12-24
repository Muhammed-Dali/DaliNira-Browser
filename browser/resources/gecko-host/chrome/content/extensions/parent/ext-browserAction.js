"use strict";

const { BrowserActionBase } = ChromeUtils.importESModule(
  "resource://gre/modules/ExtensionActions.sys.mjs"
);
const { DaliNiraExtensionPolicy, UBLOCK_ORIGIN_ID } = ChromeUtils.importESModule(
  "chrome://dng/content/DaliNiraExtensionPolicy.sys.mjs"
);
const { DaliNiraBlockerGate } = ChromeUtils.importESModule(
  "chrome://dng/content/DaliNiraBlockerGate.sys.mjs"
);
class DngBrowserAction extends BrowserActionBase {
  constructor(extension, api) {
    super(new DngActionContext(() => this.globals), extension);
    this.extensionAPI = api;
    this.pending = new WeakMap();
    this.installed = true;
    this.popups = new Map();
    this.onActivate = (_event, { nativeTab }) => {
      const popup = this.popups.get(nativeTab.display);
      if (popup && popup.tab !== nativeTab) popup.panel.hidePopup();
      this.updateOnChange(nativeTab);
    };
    this.onRemove = (_event, { nativeTab }) => {
      const popup = this.popups.get(nativeTab.display);
      if (popup?.tab === nativeTab) popup.panel.hidePopup();
    };
    tabTracker.on("tab-activated", this.onActivate);
    tabTracker.on("tab-removed", this.onRemove);
  }

  updateOnChange(target) {
    // Start-up only: pages wait until the ad blocker's icon says it filters.
    if (!target && this.extension.id === UBLOCK_ORIGIN_ID) DaliNiraBlockerGate.gate?.iconChanged(this.globals.icon);
    const tabs = DaliNiraHostRegistry.service("DngTabs");
    for (const tab of tabs?.tabs.values() ?? []) {
      if (target && target !== tab && target !== tab.display.window) {
        continue;
      }
      if (tabs.isActive(tab) && this.extension.tabManager?.canAccessTab(tab)) {
        this.publish(tab);
      }
    }
  }

  async publish(tab) {
    const generation = {};
    this.pending.set(tab, generation);
    // Badge colors may finish updating after setProperty invokes the callback.
    await Promise.resolve();
    if (this.pending.get(tab) !== generation) {
      return;
    }
    const values = this.getContextData(tab);
    const state = {
      visible: true,
      enabled: !!values.enabled,
      title: values.title.slice(0, 256),
      badge: values.badgeText.slice(0, 16),
      foreground: this.getTextColor(values),
      background: values.badgeBackgroundColor,
      icon: "",
    };
    state.icon = await dngActionIcon(this.extension, values, tab);
    const tabs = DaliNiraHostRegistry.service("DngTabs");
    const ipc = DaliNiraHostRegistry.service("DngIpc");
    if (this.installed && this.pending.get(tab) === generation && tabs?.tabs.get(tab.id) === tab &&
        ipc?.connected && ipc.protocol === 3) {
      ipc.send("extension-action", { tabId: tab.id, extensionId: this.extension.id, ...state });
    }
  }

  onShutdown() {
    this.installed = false;
    if (this.extension.id === UBLOCK_ORIGIN_ID) DaliNiraBlockerGate.stopped?.();
    tabTracker.off("tab-activated", this.onActivate);
    tabTracker.off("tab-removed", this.onRemove);
    for (const { panel } of this.popups.values()) panel.hidePopup();
    const ipc = DaliNiraHostRegistry.service("DngIpc");
    if (ipc?.connected && ipc.protocol === 3) {
      const tabs = DaliNiraHostRegistry.service("DngTabs");
      for (const tab of tabs?.tabs.values() ?? []) {
        ipc.send("extension-action", { tabId: tab.id, extensionId: this.extension.id, visible: false });
      }
    }
    super.onShutdown();
  }

  dismiss(tab) {
    const popup = this.popups.get(tab?.display);
    if (popup) popup.panel.hidePopup();
  }

  // topInset: rows of the page area the window covers.
  click(tab, topInset = 0) {
    const tabs = DaliNiraHostRegistry.service("DngTabs");
    if (!tabs?.isActive(tab) || tab.closing || tab.crashed ||
        !this.extension.tabManager.canAccessTab(tab)) {
      return;
    }
    const previous = this.popups.get(tab.display);
    if (previous) {
      previous.panel.hidePopup();
      return;
    }
    const url = this.triggerClickOrPopup(tab);
    if (!url?.startsWith(this.extension.baseURI.spec)) {
      return;
    }
    dngShowActionPopup(this, tab, url, topInset);
  }

  // commands (_execute_browser_action / _execute_action) and
  // action.openPopup(): the action on the window's selected tab. With
  // popupOnly, only an action that has a popup there.
  triggerOn(window, { popupOnly = false } = {}) {
    const tab = dngActiveTabOf(window);
    if (!tab || (popupOnly && !this.getPopupUrl(tab))) return false;
    this.click(tab);
    return true;
  }

  getTab(tabId) {
    const tab = tabTracker.getTab(tabId);
    if (!this.extension.tabManager.canAccessTab(tab)) {
      throw new ExtensionError("Extension cannot access this tab");
    }
    return tab;
  }

  // <dng-test-hooks>
  testOpenDashboard() {
    return openOptionsPage(this.extension);
  }
  // </dng-test-hooks>

  getWindow(windowId) {
    const window = windowTracker.getWindow(windowId);
    if (!this.extension.privateBrowsingAllowed && PrivateBrowsingUtils.isWindowPrivate(window)) {
      throw new ExtensionError("Extension cannot access this window");
    }
    return window;
  }

  dispatchClick(tab) {
    this.extensionAPI.emit("click", tab);
  }
}

this.browserAction = class extends ExtensionAPIPersistent {
  async onManifestEntry() {
    if (!DaliNiraExtensionPolicy.allowed(this.extension.id)) {
      return;
    }
    this.action = new DngBrowserAction(this.extension, this);
    await this.action.loadIconData();
    DaliNiraHostRegistry.browserActions.set(this.extension.id, this.action);
    this.action.updateOnChange();
  }

  onShutdown() {
    if (DaliNiraHostRegistry.browserActions.get(this.extension.id) === this.action) {
      DaliNiraHostRegistry.browserActions.delete(this.extension.id);
    }
    this.action?.onShutdown();
  }

  PERSISTENT_EVENTS = {
    onClicked({ fire }) {
      const listener = async (_event, tab) => {
        if (fire.wakeup) {
          await fire.wakeup();
        }
        if (tabTracker.getTabForBrowser(tab.browser) === tab &&
            this.extension.tabManager.canAccessTab(tab)) {
          fire.sync(this.extension.tabManager.convert(tab));
        }
      };
      this.on("click", listener);
      return {
        unregister: () => this.off("click", listener),
        convert: nextFire => { fire = nextFire; },
      };
    },
  };

  getAPI(context) {
    if (!this.action) {
      return {};
    }
    const { extension } = context;
    const action = this.action;
    // Manifest V2 has browserAction, V3 action (as in Firefox); one module,
    // the same object.
    const namespace = extension.manifestVersion < 3 ? "browserAction" : "action";
    return {
      [namespace]: {
        ...action.api(context),
        onClicked: new EventManager({
          context,
          module: "browserAction",
          event: "onClicked",
          inputHandling: true,
          extensionApi: this,
        }).api(),
        // DaliNira keeps the toolbar pins in the embedder; an extension's
        // action is always reachable from the toolbar or its puzzle panel.
        onUserSettingsChanged: new EventManager({
          context,
          name: namespace + ".onUserSettingsChanged",
          register: () => () => {},
        }).api(),
        getUserSettings: () => ({ isOnToolbar: true }),
        openPopup: async options => {
          if (!context.callContextData?.isHandlingUserInput &&
              !Services.prefs.getBoolPref("extensions.openPopupWithoutUserGesture.enabled", false)) {
            throw new ExtensionError("openPopup requires a user gesture");
          }
          const window = typeof options?.windowId === "number"
            ? windowTracker.getWindow(options.windowId, context)
            : windowTracker.topWindow;
          if (!window || !action.triggerOn(window, { popupOnly: true })) {
            throw new ExtensionError("openPopup failed");
          }
        },
      },
    };
  }
};
