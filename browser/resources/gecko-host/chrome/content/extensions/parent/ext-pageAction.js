/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at http://mozilla.org/MPL/2.0/. */

/* pageAction for DaliNira: an extension's per-page action (Firefox shows it
 * in the address bar). The values and the show/hide rules are toolkit's
 * PageActionBase (show_matches, hide_matches, show()/hide() per tab), as in
 * Firefox's browser/components/extensions/parent/ext-pageAction.js; DaliNira
 * draws it: the state of the selected tab goes to the embedder as an
 * extension-action event with kind "page", and the embedder's click opens
 * the popup here (dngShowActionPopup, shared with the toolbar action) or
 * fires onClicked.
 */
"use strict";

var { PageActionBase: DngPageActionBase } = ChromeUtils.importESModule(
  "resource://gre/modules/ExtensionActions.sys.mjs"
);
var { DaliNiraExtensionPolicy: DngPagePolicy } = ChromeUtils.importESModule(
  "chrome://dng/content/DaliNiraExtensionPolicy.sys.mjs"
);

class DngPageAction extends DngPageActionBase {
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

  // PageActionBase re-checks show_matches only for a "selected" tab; a
  // DaliNira tab record is the selected one when the host says it is active.
  handleLocationChange(eventType, tab, fromBrowse) {
    super.handleLocationChange(eventType, tab, fromBrowse);
    if (DaliNiraHostRegistry.service("DngTabs")?.isActive(tab)) {
      this.isShownForTab(tab);
      this.updateOnChange(tab);
    }
  }

  updateOnChange(target) {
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
    await Promise.resolve();
    if (this.pending.get(tab) !== generation) {
      return;
    }
    let shown = false;
    try {
      shown = !!this.isShownForTab(tab);
    } catch (error) {
      shown = false;
    }
    const values = this.getContextData(tab);
    const state = shown ? {
      visible: true,
      enabled: true,
      title: String(values.title || this.extension.name || "").slice(0, 256),
      badge: "",
      foreground: [255, 255, 255, 255],
      background: [0, 0, 0, 0],
      icon: await dngActionIcon(this.extension, values, tab),
    } : { visible: false };
    const tabs = DaliNiraHostRegistry.service("DngTabs");
    const ipc = DaliNiraHostRegistry.service("DngIpc");
    if (this.installed && this.pending.get(tab) === generation && tabs?.tabs.get(tab.id) === tab &&
        ipc?.connected && ipc.protocol === 3) {
      ipc.send("extension-action", { tabId: tab.id, extensionId: this.extension.id, kind: "page", ...state });
    }
  }

  onShutdown() {
    this.installed = false;
    tabTracker.off("tab-activated", this.onActivate);
    tabTracker.off("tab-removed", this.onRemove);
    for (const { panel } of this.popups.values()) panel.hidePopup();
    const ipc = DaliNiraHostRegistry.service("DngIpc");
    if (ipc?.connected && ipc.protocol === 3) {
      const tabs = DaliNiraHostRegistry.service("DngTabs");
      for (const tab of tabs?.tabs.values() ?? []) {
        ipc.send("extension-action", { tabId: tab.id, extensionId: this.extension.id, kind: "page", visible: false });
      }
    }
    super.onShutdown();
  }

  dismiss(tab) {
    const popup = this.popups.get(tab?.display);
    if (popup) popup.panel.hidePopup();
  }

  click(tab, topInset = 0) {
    const tabs = DaliNiraHostRegistry.service("DngTabs");
    if (!tabs?.isActive(tab) || tab.closing || tab.crashed ||
        !this.extension.tabManager.canAccessTab(tab)) {
      return false;
    }
    const previous = this.popups.get(tab.display);
    if (previous) {
      previous.panel.hidePopup();
      return true;
    }
    const url = this.triggerClickOrPopup(tab);
    if (url?.startsWith(this.extension.baseURI.spec)) {
      dngShowActionPopup(this, tab, url, topInset);
    }
    return true;
  }

  // commands (_execute_page_action): the page action of the window's
  // selected tab, when it is shown there.
  triggerOn(window) {
    const tab = dngActiveTabOf(window);
    return !!tab && this.isShownForTab(tab) && this.click(tab);
  }

  getTab(tabId) {
    if (tabId === null) return null;
    const tab = tabTracker.getTab(tabId);
    if (!this.extension.tabManager.canAccessTab(tab)) {
      throw new ExtensionError("Extension cannot access this tab");
    }
    return tab;
  }

  dispatchClick(tab, clickInfo) {
    this.extensionAPI.emit("click", tab, clickInfo);
  }
}

this.pageAction = class extends ExtensionAPIPersistent {
  async onManifestEntry() {
    if (!DngPagePolicy.allowed(this.extension.id)) {
      return;
    }
    this.action = new DngPageAction(this.extension, this);
    await this.action.loadIconData();
    DaliNiraHostRegistry.pageActions.set(this.extension.id, this.action);
    this.action.updateOnChange();
  }

  onShutdown() {
    if (DaliNiraHostRegistry.pageActions.get(this.extension.id) === this.action) {
      DaliNiraHostRegistry.pageActions.delete(this.extension.id);
    }
    this.action?.onShutdown();
  }

  PERSISTENT_EVENTS = {
    onClicked({ fire }) {
      const listener = async (_event, tab, clickInfo) => {
        if (fire.wakeup) {
          await fire.wakeup();
        }
        if (tabTracker.getTabForBrowser(tab.browser) === tab &&
            this.extension.tabManager.canAccessTab(tab)) {
          fire.sync(this.extension.tabManager.convert(tab), clickInfo);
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
    return {
      pageAction: {
        ...this.action.api(context),
        onClicked: new EventManager({
          context,
          module: "pageAction",
          event: "onClicked",
          inputHandling: true,
          extensionApi: this,
        }).api(),
        openPopup: async () => {
          if (!context.callContextData?.isHandlingUserInput) {
            throw new ExtensionError("openPopup requires a user gesture");
          }
          const tab = dngActiveTabOf(windowTracker.topWindow);
          if (!tab || !this.action.isShownForTab(tab) || !this.action.getPopupUrl(tab)) {
            throw new ExtensionError("openPopup failed");
          }
          this.action.click(tab);
        },
      },
    };
  }
};
