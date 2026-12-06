/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at http://mozilla.org/MPL/2.0/. */

/* commands for DaliNira: an extension's keyboard shortcuts (manifest
 * "commands"). toolkit's ExtensionShortcuts does the work, as in Firefox's
 * browser/components/extensions/parent/ext-commands.js: it puts a XUL
 * <keyset> into every display window (windowTracker.browserWindows()), so a
 * shortcut works while a page has the keyboard focus. DaliNira's own
 * shortcuts come first: keys.js keeps them from the page before Gecko's key
 * handling sees them. _execute_browser_action / _execute_action,
 * _execute_page_action and _execute_sidebar_action run the extension's
 * actions (global.browserActionFor etc., ext-dalinira.js).
 */
"use strict";

var { ExtensionShortcuts: DngExtensionShortcuts } = ChromeUtils.importESModule(
  "resource://gre/modules/ExtensionShortcuts.sys.mjs"
);
var { DaliNiraExtensionPolicy: DngCommandsPolicy } = ChromeUtils.importESModule(
  "chrome://dng/content/DaliNiraExtensionPolicy.sys.mjs"
);

this.commands = class extends ExtensionAPIPersistent {
  PERSISTENT_EVENTS = {
    onCommand({ fire }) {
      const { extension } = this;
      const listener = (_eventName, commandName) => {
        const nativeTab = tabTracker.activeTab;
        if (nativeTab) extension.tabManager.addActiveTabPermission(nativeTab);
        fire.async(commandName, nativeTab ? extension.tabManager.convert(nativeTab) : undefined);
      };
      this.on("command", listener);
      return {
        unregister: () => this.off("command", listener),
        convert: nextFire => { fire = nextFire; },
      };
    },
    onChanged({ fire }) {
      const listener = (_eventName, changeInfo) => fire.async(changeInfo);
      this.on("shortcutChanged", listener);
      return {
        unregister: () => this.off("shortcutChanged", listener),
        convert: nextFire => { fire = nextFire; },
      };
    },
  };

  static onUninstall(extensionId) {
    return DngExtensionShortcuts.removeCommandsFromStorage(extensionId);
  }

  async onManifestEntry() {
    if (!DngCommandsPolicy.allowed(this.extension.id)) {
      return;
    }
    const shortcuts = new DngExtensionShortcuts({
      extension: this.extension,
      onCommand: name => this.emit("command", name),
      onShortcutChanged: changeInfo => this.emit("shortcutChanged", changeInfo),
    });
    this.extension.shortcuts = shortcuts;
    await shortcuts.loadCommands();
    await shortcuts.register();
  }

  onShutdown() {
    this.extension.shortcuts?.unregister();
  }

  getAPI(context) {
    const shortcuts = () => {
      if (!this.extension.shortcuts) throw new ExtensionError("Commands are not available");
      return this.extension.shortcuts;
    };
    return {
      commands: {
        getAll: () => shortcuts().allCommands(),
        update: args => shortcuts().updateCommand(args),
        reset: name => shortcuts().resetCommand(name),
        // Firefox opens about:addons' shortcut page; DaliNira has none yet.
        openShortcutSettings: () => {
          throw new ExtensionError("Shortcut settings are not available in DaliNira");
        },
        onCommand: new EventManager({
          context,
          module: "commands",
          event: "onCommand",
          inputHandling: true,
          extensionApi: this,
        }).api(),
        onChanged: new EventManager({
          context,
          module: "commands",
          event: "onChanged",
          extensionApi: this,
        }).api(),
      },
    };
  }
};
