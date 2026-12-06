/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at http://mozilla.org/MPL/2.0/. */

/* menus / contextMenus for DaliNira (parent side).
 *
 * The items an extension creates are kept as in Firefox's
 * browser/components/extensions/parent/ext-menus.js (ids, parents, types,
 * contexts, documentUrlPatterns / targetUrlPatterns, checkbox and radio
 * state, persistence for event pages through toolkit's ExtensionMenus), but
 * DaliNira draws the page's context menu natively (contextmenu.js,
 * context-menu-v1). So:
 * - build(tab, contextData) returns the items that apply to one right-click,
 *   as bounded plain data the host adds to its "context-menu" report (one
 *   group per extension; each item has an opaque token);
 * - click(tab, menu, token) is the user's choice from that menu
 *   (extension_menu_click): checkbox and radio items change state, and
 *   menus.onClicked fires with Firefox's OnClickData and the tab.
 * Contexts DaliNira reports: page, frame, selection, link, editable (and
 * "all"). Items for other contexts (image, audio, video, tab, bookmark,
 * tools_menu, browser_action, page_action, action) are kept but not shown.
 * onShown fires when a menu with the extension's items is reported; onHidden
 * is not known here (the native menu does not report its closing).
 */
"use strict";

var { ExtensionMenus: DngExtensionMenus } = ChromeUtils.importESModule(
  "resource://gre/modules/ExtensionMenus.sys.mjs"
);
var { DaliNiraExtensionPolicy: DngMenusPolicy } = ChromeUtils.importESModule(
  "chrome://dng/content/DaliNiraExtensionPolicy.sys.mjs"
);
var { parseMatchPatterns: dngParseMatchPatterns } = ExtensionUtils;

const DNG_MENU_MAX_LABEL = 64;
const DNG_MENU_MAX_ITEMS_PER_EXTENSION = 1000;
const DNG_MENU_MAX_REPORTED = 64;
const DNG_MENU_MAX_DEPTH = 3;
const DNG_MENU_MAX_GROUPS = 16;

var dngNextMenuItemId = 0;
var dngMenuMaps = new Map();   // extension -> Map(id -> DngMenuItem)
var dngMenuRoots = new Map();  // extension -> root DngMenuItem
var dngMenuApis = new Map();   // extension -> this.menusInternal instance

class DngMenuItem {
  constructor(extension, createProperties, isRoot = false) {
    this.extension = extension;
    this.children = [];
    this.parent = null;
    this.setDefaults();
    this.setProps(createProperties);
    if (!Object.prototype.hasOwnProperty.call(this, "_id")) {
      this.id = dngNextMenuItemId++;
    }
    if (!isRoot && !this.parent) {
      this.root.addChild(this);
    }
  }

  setDefaults() {
    this.type = "normal";
    this.checked = false;
    this.contexts = ["all"];
    this.enabled = true;
    this.visible = true;
  }

  setProps(createProperties) {
    DngExtensionMenus.mergeMenuProperties(this, createProperties);
    if (createProperties.documentUrlPatterns != null) {
      this.documentUrlMatchPattern = dngParseMatchPatterns(this.documentUrlPatterns, {
        restrictSchemes: this.extension.restrictSchemes,
      });
    }
    if (createProperties.targetUrlPatterns != null) {
      this.targetUrlMatchPattern = dngParseMatchPatterns(this.targetUrlPatterns, { restrictSchemes: false });
    }
    // A child without contexts of its own takes its parent's.
    if (createProperties.parentId && !createProperties.contexts) {
      this.contexts = this.parent.contexts;
    }
  }

  set id(id) {
    if (Object.prototype.hasOwnProperty.call(this, "_id")) {
      throw new ExtensionError("ID of a MenuItem cannot be changed");
    }
    if (dngMenuMaps.get(this.extension)?.has(id)) {
      throw new ExtensionError(`ID already exists: ${id}`);
    }
    this._id = id;
  }

  get id() {
    return this._id;
  }

  set parentId(parentId) {
    const menuMap = dngMenuMaps.get(this.extension);
    if (parentId !== undefined) {
      if (!menuMap.has(parentId)) {
        throw new ExtensionError(`Cannot find menu item with id ${parentId}`);
      }
      for (let item = menuMap.get(parentId); item; item = item.parent) {
        if (item === this) {
          throw new ExtensionError("MenuItem cannot be an ancestor (or self) of its new parent.");
        }
      }
    }
    if (this.parent) {
      this.parent.detachChild(this);
    }
    if (parentId === undefined) {
      this.root.addChild(this);
    } else {
      menuMap.get(parentId).addChild(this);
    }
  }

  get parentId() {
    return this.parent && this.parent !== dngMenuRoots.get(this.extension) ? this.parent.id : undefined;
  }

  addChild(child) {
    if (child.parent) {
      throw new Error("Child MenuItem already has a parent.");
    }
    this.children.push(child);
    child.parent = this;
  }

  detachChild(child) {
    const index = this.children.indexOf(child);
    if (index >= 0) {
      this.children.splice(index, 1);
    }
    child.parent = null;
  }

  get root() {
    let root = dngMenuRoots.get(this.extension);
    if (!root) {
      root = new DngMenuItem(this.extension, { title: this.extension.name }, true);
      dngMenuRoots.set(this.extension, root);
    }
    return root;
  }

  get descendantIds() {
    return this.children.flatMap(item => [item.id, ...item.descendantIds]);
  }

  remove() {
    this.parent?.detachChild(this);
    for (const child of this.children.slice()) {
      child.remove();
    }
    dngMenuMaps.get(this.extension)?.delete(this.id);
    if (dngMenuRoots.get(this.extension) === this) {
      dngMenuRoots.delete(this.extension);
    }
  }

  enabledForContext(contextData) {
    if (!this.visible) {
      return false;
    }
    const contexts = dngMenuContexts(contextData);
    if (!this.contexts.some(name => contexts.has(name))) {
      return false;
    }
    // Firefox's viewTypes (tab, popup, sidebar): DaliNira reports page menus
    // of tabs only.
    if (Array.isArray(this.viewTypes) && !this.viewTypes.includes("tab")) {
      return false;
    }
    try {
      const pageURI = Services.io.newURI(contextData.inFrame ? contextData.frameUrl : contextData.pageUrl);
      if (this.documentUrlMatchPattern && !this.documentUrlMatchPattern.matches(pageURI)) {
        return false;
      }
    } catch (error) {
      return false;
    }
    if (this.targetUrlMatchPattern) {
      let target = null;
      try {
        target = contextData.onLink && contextData.linkUrl ? Services.io.newURI(contextData.linkUrl) : null;
      } catch (error) {
        target = null;
      }
      if (!target || !this.targetUrlMatchPattern.matches(target)) {
        return false;
      }
    }
    return true;
  }

  // The title shown, "%s" replaced by the selected text (as Firefox: the
  // selection is shortened so the label stays within 64 characters).
  label(contextData) {
    let label = String(this.title ?? "");
    if (contextData.isTextSelected && label.includes("%s")) {
      let selection = String(contextData.selectionText || "").trim();
      const characters = Array.from(selection);
      const length = label.length - 2 + characters.length;
      if (length > DNG_MENU_MAX_LABEL) {
        selection = characters.slice(0, -(length - DNG_MENU_MAX_LABEL + 1)).join("") + "…";
      }
      label = label.replace(/%s/g, selection);
    }
    return label.slice(0, 128);
  }

  clickInfo(contextData, wasChecked) {
    const info = { menuItemId: this.id };
    if (this.parentId !== undefined) {
      info.parentMenuItemId = this.parentId;
    }
    info.editable = !!contextData.onEditable;
    info.pageUrl = contextData.pageUrl;
    if (contextData.inFrame) {
      info.frameUrl = contextData.frameUrl;
    }
    if (contextData.onLink) {
      info.linkUrl = contextData.linkUrl;
      info.linkText = contextData.linkText;
    }
    if (contextData.isTextSelected) {
      info.selectionText = contextData.selectionText;
    }
    if (this.type === "checkbox" || this.type === "radio") {
      info.checked = this.checked;
      info.wasChecked = wasChecked;
    }
    info.modifiers = [];
    info.button = 0;
    info.frameId = contextData.frameId ?? 0;
    return info;
  }
}

// The menu contexts of one right-click (Firefox's getMenuContexts).
function dngMenuContexts(contextData) {
  const contexts = new Set();
  if (contextData.onLink) contexts.add("link");
  if (contextData.onEditable) contexts.add("editable");
  if (contextData.isTextSelected) contexts.add("selection");
  if (contextData.inFrame) contexts.add("frame");
  if (!contexts.size) contexts.add("page");
  contexts.add("all");
  return contexts;
}

// The click of a checkbox or radio item, as in Firefox: a checkbox toggles,
// a radio item is checked and the other items of its group (adjacent radio
// items under the same parent) are not.
function dngToggleMenuItem(item) {
  const wasChecked = item.checked;
  if (item.type === "checkbox") {
    item.checked = !item.checked;
  } else if (item.type === "radio") {
    const siblings = item.parent ? item.parent.children : [];
    const index = siblings.indexOf(item);
    let start = index, end = index;
    while (start > 0 && siblings[start - 1].type === "radio") start--;
    while (end < siblings.length - 1 && siblings[end + 1].type === "radio") end++;
    for (let i = start; i <= end; i++) siblings[i].checked = siblings[i] === item;
  }
  return wasChecked;
}

// The host's side (DaliNiraHostRegistry.menus), used by contextmenu.js.
var dngMenuService = {
  // The extension items for one right-click on `tab` (a DaliNira tab record):
  // [{ extensionId, name, items: [{ token, title, type, checked, enabled,
  // children }] }] and the tokens' targets, or null when none applies.
  build(tab, contextData) {
    const groups = [];
    const targets = new Map();
    const shown = [];
    let count = 0;
    const serialize = (extension, item, contextData, depth) => {
      if (count >= DNG_MENU_MAX_REPORTED) return null;
      count++;
      const token = String(targets.size + 1);
      targets.set(token, { extension, id: item.id });
      const entry = {
        token,
        title: item.type === "separator" ? "" : item.label(contextData),
        type: ["normal", "checkbox", "radio", "separator"].includes(item.type) ? item.type : "normal",
        checked: !!item.checked,
        enabled: item.enabled !== false,
        children: [],
      };
      if (depth < DNG_MENU_MAX_DEPTH && item.type === "normal") {
        for (const child of item.children) {
          if (!child.enabledForContext(contextData)) continue;
          const serialized = serialize(extension, child, contextData, depth + 1);
          if (serialized) entry.children.push(serialized);
        }
      }
      return entry;
    };
    for (const [extension, root] of dngMenuRoots) {
      if (groups.length >= DNG_MENU_MAX_GROUPS || count >= DNG_MENU_MAX_REPORTED) break;
      if (!DngMenusPolicy.allowed(extension.id) || extension.hasShutdown ||
          !extension.tabManager.canAccessTab(tab)) {
        continue;
      }
      const items = [];
      for (const item of root.children) {
        if (!item.enabledForContext(contextData)) continue;
        const serialized = serialize(extension, item, contextData, 1);
        if (serialized) items.push(serialized);
      }
      // Separators alone, or at the ends, are not shown.
      while (items.length && items[0].type === "separator") items.shift();
      while (items.length && items[items.length - 1].type === "separator") items.pop();
      if (!items.length) continue;
      groups.push({ extensionId: String(extension.id).slice(0, 128), name: String(extension.name || extension.id).slice(0, 128), items });
      shown.push(extension);
    }
    if (!groups.length) return null;
    for (const extension of shown) {
      dngMenuApis.get(extension)?.emit("shown", tab, contextData);
    }
    return { groups, targets, contextData };
  },

  // The user chose the item `token` of the menu `menu` (what build()
  // returned for this tab's last right-click).
  click(tab, menu, token) {
    const target = menu?.targets.get(token);
    if (!target) {
      throw new Error("extension-menu-unavailable");
    }
    const { extension, id } = target;
    const item = dngMenuMaps.get(extension)?.get(id);
    const api = dngMenuApis.get(extension);
    if (!item || !api || extension.hasShutdown || item.enabled === false || item.type === "separator" ||
        !DngMenusPolicy.allowed(extension.id) || !extension.tabManager.canAccessTab(tab)) {
      throw new Error("extension-menu-unavailable");
    }
    const wasChecked = dngToggleMenuItem(item);
    extension.tabManager.addActiveTabPermission(tab);
    api.emit("click", item.clickInfo(menu.contextData, wasChecked), tab);
  },
};

this.menusInternal = class extends ExtensionAPIPersistent {
  #promiseInitialized = null;

  constructor(extension) {
    super(extension);
    dngMenuMaps.set(extension, new Map());
    dngMenuApis.set(extension, this);
    DaliNiraHostRegistry.menus = dngMenuService;
  }

  async initExtensionMenus() {
    const { extension } = this;
    await DngExtensionMenus.asyncInitForExtension(extension);
    if (extension.hasShutdown || !DngExtensionMenus.shouldPersistMenus(extension)) {
      return;
    }
    // Event pages: the items they created in an earlier session.
    const failed = [];
    for (const createProperties of DngExtensionMenus.getMenus(extension).values()) {
      try {
        const item = new DngMenuItem(extension, createProperties);
        dngMenuMaps.get(extension).set(item.id, item);
      } catch (error) {
        Cu.reportError(`Could not recreate menu ${createProperties?.id} of ${extension.id}: ${error}`);
        failed.push(createProperties.id);
      }
    }
    if (failed.length) {
      DngExtensionMenus.deleteMenus(extension, failed);
    }
  }

  onStartup() {
    this.#promiseInitialized = this.initExtensionMenus();
  }

  onShutdown() {
    const { extension } = this;
    dngMenuMaps.delete(extension);
    dngMenuRoots.delete(extension);
    if (dngMenuApis.get(extension) === this) dngMenuApis.delete(extension);
  }

  static onUninstall(extensionId) {
    DngExtensionMenus.clearPersistedMenusOnUninstall(extensionId);
  }

  PERSISTENT_EVENTS = {
    onClicked({ fire }) {
      const { extension } = this;
      const listener = async (_event, info, nativeTab) => {
        if (fire.wakeup) {
          await fire.wakeup();
        }
        const tab = nativeTab && extension.tabManager.convert(nativeTab);
        fire.sync(info, tab);
      };
      this.on("click", listener);
      return {
        unregister: () => this.off("click", listener),
        convert: nextFire => { fire = nextFire; },
      };
    },
    onShown({ fire }) {
      const { extension } = this;
      const listener = (_event, nativeTab, contextData) => {
        const contexts = [...dngMenuContexts(contextData)];
        const menuIds = [];
        for (const item of dngMenuMaps.get(extension)?.values() ?? []) {
          if (item.enabledForContext(contextData)) menuIds.push(item.id);
        }
        const info = { menuIds, contexts, editable: !!contextData.onEditable, frameId: contextData.frameId ?? 0 };
        if (extension.tabManager.hasActiveTabPermission(nativeTab) ||
            extension.allowedOrigins.matches(Services.io.newURI(contextData.pageUrl))) {
          info.pageUrl = contextData.pageUrl;
          if (contextData.onLink) {
            info.linkUrl = contextData.linkUrl;
            info.linkText = contextData.linkText;
          }
          if (contextData.isTextSelected) info.selectionText = contextData.selectionText;
        }
        fire.async(info, extension.tabManager.convert(nativeTab));
      };
      this.on("shown", listener);
      return {
        unregister: () => this.off("shown", listener),
        convert: nextFire => { fire = nextFire; },
      };
    },
    onHidden({ fire }) {
      // Never fired: DaliNira's native menu does not report its closing.
      return {
        unregister: () => {},
        convert: nextFire => { fire = nextFire; },
      };
    },
  };

  getAPI(context) {
    const { extension } = context;
    const menus = {
      refresh: async () => {},
      onShown: new EventManager({
        context,
        module: "menusInternal",
        event: "onShown",
        name: "menus.onShown",
        extensionApi: this,
      }).api(),
      onHidden: new EventManager({
        context,
        module: "menusInternal",
        event: "onHidden",
        name: "menus.onHidden",
        extensionApi: this,
      }).api(),
    };
    return {
      contextMenus: menus,
      menus,
      menusInternal: {
        create: async createProperties => {
          await this.#promiseInitialized;
          if (extension.hasShutdown) {
            return;
          }
          const menuMap = dngMenuMaps.get(extension);
          if (DngExtensionMenus.shouldPersistMenus(extension)) {
            if (!createProperties.id) {
              throw new ExtensionError("menus.create requires an id for non-persistent background scripts.");
            }
            if (menuMap.has(createProperties.id)) {
              throw new ExtensionError(`The menu id ${createProperties.id} already exists in menus.create.`);
            }
          }
          if (menuMap.size >= DNG_MENU_MAX_ITEMS_PER_EXTENSION) {
            throw new ExtensionError("Too many menu items");
          }
          const item = new DngMenuItem(extension, createProperties);
          DngExtensionMenus.addMenu(extension, createProperties);
          menuMap.set(item.id, item);
        },
        update: async (id, updateProperties) => {
          await this.#promiseInitialized;
          if (extension.hasShutdown) {
            return;
          }
          const item = dngMenuMaps.get(extension).get(id);
          if (!item) {
            throw new ExtensionError(`Cannot find menu item with id ${id}`);
          }
          item.setProps(updateProperties);
          DngExtensionMenus.updateMenu(extension, id, updateProperties);
        },
        remove: async id => {
          await this.#promiseInitialized;
          if (extension.hasShutdown) {
            return;
          }
          const item = dngMenuMaps.get(extension).get(id);
          if (!item) {
            throw new ExtensionError(`Cannot find menu item with id ${id}`);
          }
          const ids = [item.id, ...item.descendantIds];
          item.remove();
          DngExtensionMenus.deleteMenus(extension, ids);
        },
        removeAll: async () => {
          await this.#promiseInitialized;
          if (extension.hasShutdown) {
            return;
          }
          dngMenuRoots.get(extension)?.remove();
          dngMenuMaps.get(extension)?.clear();
          DngExtensionMenus.deleteAllMenus(extension);
        },
        onClicked: new EventManager({
          context,
          module: "menusInternal",
          event: "onClicked",
          name: "menus.onClicked",
          extensionApi: this,
        }).api(),
      },
    };
  }
};
