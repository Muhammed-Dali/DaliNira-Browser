/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at http://mozilla.org/MPL/2.0/. */

/* menus / contextMenus in extension pages (background, popup, options): the
 * calls that need the calling page, as Firefox's
 * browser/components/extensions/child/ext-menus.js. create() returns the
 * item's id at once (a generated number for a persistent background page)
 * and keeps an onclick callback here, in the page that gave it; everything
 * else is the parent's (parent/ext-menus.js).
 */
"use strict";

var { withHandlingUserInput: dngWithHandlingUserInput } = ExtensionCommon;
var { ExtensionError } = ExtensionUtils;

var dngNextChildMenuId = 0;
// Per extension: the context whose onclick owns each menu id.
var dngMenuClickOwners = new Map();

class DngMenuClickHandlers {
  constructor(context) {
    this.context = context;
    this.callbacks = new Map();
    this.dispatch = (info, tab) => {
      const callback = this.callbacks.get(info.menuItemId);
      if (callback) {
        dngWithHandlingUserInput(this.context.contentWindow, () => callback(info, tab));
      }
    };
  }

  owners() {
    let owners = dngMenuClickOwners.get(this.context.extension);
    if (!owners) {
      owners = new Map();
      dngMenuClickOwners.set(this.context.extension, owners);
    }
    return owners;
  }

  set(id, callback) {
    if (!this.callbacks.size) {
      this.context.childManager.getParentEvent("menusInternal.onClicked").addListener(this.dispatch);
      this.context.callOnClose(this);
    }
    this.callbacks.set(id, callback);
    const owners = this.owners();
    const previous = owners.get(id);
    if (previous && previous !== this) previous.unset(id);
    owners.set(id, this);
  }

  unset(id) {
    if (!this.callbacks.delete(id)) return;
    if (!this.callbacks.size) {
      this.context.childManager.getParentEvent("menusInternal.onClicked").removeListener(this.dispatch);
      this.context.forgetOnClose(this);
    }
    const owners = this.owners();
    owners.delete(id);
    if (!owners.size) dngMenuClickOwners.delete(this.context.extension);
  }

  unsetAnywhere(id) {
    dngMenuClickOwners.get(this.context.extension)?.get(id)?.unset(id);
  }

  unsetAll() {
    for (const [id, owner] of [...(dngMenuClickOwners.get(this.context.extension) ?? [])]) {
      owner.unset(id);
    }
  }

  close() {
    for (const id of [...this.callbacks.keys()]) this.unset(id);
  }
}

this.menusInternal = class extends ExtensionAPI {
  getAPI(context) {
    const { extension } = context;
    const handlers = new DngMenuClickHandlers(context);
    const menus = {
      create(createProperties, callback) {
        const caller = context.getCaller();
        if (extension.persistentBackground && createProperties.id === null) {
          createProperties.id = ++dngNextChildMenuId;
        }
        const { onclick } = createProperties;
        if (onclick && !extension.persistentBackground) {
          throw new ExtensionError(
            `Property "onclick" cannot be used in menus.create, replace with an "onClicked" event listener.`
          );
        }
        delete createProperties.onclick;
        context.childManager.callParentAsyncFunction("menusInternal.create", [createProperties])
          .then(() => {
            if (onclick) handlers.set(createProperties.id, onclick);
            if (callback) context.runSafeWithoutClone(callback);
          })
          .catch(error => {
            context.withLastError(error, caller, () => {
              if (callback) context.runSafeWithoutClone(callback);
            });
          });
        return createProperties.id;
      },

      update(id, updateProperties) {
        const { onclick } = updateProperties;
        if (onclick && !extension.persistentBackground) {
          throw new ExtensionError(
            `Property "onclick" cannot be used in menus.update, replace with an "onClicked" event listener.`
          );
        }
        delete updateProperties.onclick;
        return context.childManager.callParentAsyncFunction("menusInternal.update", [id, updateProperties])
          .then(() => {
            if (onclick) handlers.set(id, onclick);
            else if (onclick === null) handlers.unsetAnywhere(id);
          });
      },

      remove(id) {
        handlers.unsetAnywhere(id);
        return context.childManager.callParentAsyncFunction("menusInternal.remove", [id]);
      },

      removeAll() {
        handlers.unsetAll();
        return context.childManager.callParentAsyncFunction("menusInternal.removeAll", []);
      },

      // DaliNira draws its own context menus; an extension cannot replace
      // them with its own.
      overrideContext() {
        throw new ExtensionError("menus.overrideContext is not supported in DaliNira");
      },

      onClicked: new EventManager({
        context,
        name: "menus.onClicked",
        resetIdleOnEvent: false,
        register: fire => {
          const listener = (info, tab) => {
            dngWithHandlingUserInput(context.contentWindow, () => fire.sync(info, tab));
          };
          const event = context.childManager.getParentEvent("menusInternal.onClicked");
          event.addListener(listener);
          return () => event.removeListener(listener);
        },
      }).api(),
    };
    const result = {};
    if (extension.hasPermission("menus")) result.menus = menus;
    if (extension.hasPermission("contextMenus")) result.contextMenus = menus;
    return result;
  }
};
