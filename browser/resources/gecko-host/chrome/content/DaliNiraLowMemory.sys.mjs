/* DaliNira low-memory bridge for the Gecko host.
 *
 * Gecko's Linux nsAvailableMemoryWatcher polls /proc/meminfo and, when free
 * memory falls to browser.low_commit_space_threshold_percent (5%), asks the
 * registered nsITabUnloader to unload a tab. Without a registered unloader the
 * request goes to NullTabUnloader and nothing happens: no tab is unloaded and
 * no "memory-pressure" is sent, so caches are never flushed.
 *
 * DaliNira's own tab sleep policy (TabPerformanceManager) already decides
 * which tabs sleep, and does so earlier (at 10%). This unloader therefore
 * unloads nothing and reports NS_ERROR_NOT_AVAILABLE, which is how Firefox
 * answers when no tab can be unloaded: Gecko then sends "memory-pressure"
 * ("low-memory", then "low-memory-ongoing") to the parent and every content
 * process, and "memory-pressure-stop" once memory recovers.
 */

export const DaliNiraLowMemory = {
  installed: false,

  // The nsITabUnloader the watcher calls on the main thread.
  createUnloader(watcher, results) {
    return {
      QueryInterface: ChromeUtils.generateQI(["nsITabUnloader"]),
      unloadTabAsync() {
        watcher.onUnloadAttemptCompleted(results.NS_ERROR_NOT_AVAILABLE);
      },
    };
  },

  install() {
    if (this.installed) return true;
    try {
      const watcher = Cc["@mozilla.org/xpcom/memory-watcher;1"].getService(Ci.nsIAvailableMemoryWatcherBase);
      watcher.registerTabUnloader(this.createUnloader(watcher, Cr));
      this.installed = true;
    } catch (e) {
      console.warn(`DaliNira host: low-memory bridge unavailable: ${e}`);
    }
    return this.installed;
  },
};
