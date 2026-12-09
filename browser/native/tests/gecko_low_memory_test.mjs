// DaliNiraLowMemory: the host registers a tab unloader with Gecko's memory
// watcher that unloads nothing and reports NS_ERROR_NOT_AVAILABLE, so Gecko
// sends "memory-pressure" itself. Mock Gecko services; does not validate Gecko.
import assert from 'node:assert/strict';

const here = new URL('.', import.meta.url);
const content = new URL('../../resources/gecko-host/chrome/content/', here);

const registered = [];
const completed = [];
let getServiceCalls = 0;
let failGetService = false;
const watcher = {
  registerTabUnloader: unloader => registered.push(unloader),
  onUnloadAttemptCompleted: result => completed.push(result),
};
globalThis.Cr = { NS_OK: 0, NS_ERROR_NOT_AVAILABLE: 0x80040111, NS_ERROR_ABORT: 0x80004004 };
globalThis.Ci = { nsIAvailableMemoryWatcherBase: 'nsIAvailableMemoryWatcherBase' };
globalThis.Cc = {
  '@mozilla.org/xpcom/memory-watcher;1': {
    getService(iface) {
      getServiceCalls++;
      if (failGetService) throw new Error('NS_ERROR_FACTORY_NOT_REGISTERED');
      assert.equal(iface, 'nsIAvailableMemoryWatcherBase');
      return watcher;
    },
  },
};
globalThis.ChromeUtils = { generateQI: names => ({ names }) };
const warnings = [];
const originalWarn = console.warn;
console.warn = message => warnings.push(String(message));

const { DaliNiraLowMemory } = await import(new URL('DaliNiraLowMemory.sys.mjs', content));

// A missing watcher (non-Linux build, or component absent) is not fatal.
failGetService = true;
assert.equal(DaliNiraLowMemory.install(), false);
assert.equal(registered.length, 0);
assert.equal(warnings.length, 1);
assert.match(warnings[0], /low-memory bridge unavailable/);

// Installing registers exactly one unloader that implements nsITabUnloader.
failGetService = false;
assert.equal(DaliNiraLowMemory.install(), true);
assert.equal(registered.length, 1);
assert.deepEqual(registered[0].QueryInterface.names, ['nsITabUnloader']);

// A second install is a no-op (no duplicate registration).
assert.equal(DaliNiraLowMemory.install(), true);
assert.equal(registered.length, 1);
assert.equal(getServiceCalls, 2);

// Each low-memory poll reports "no tab to unload", every time, so Gecko keeps
// sending memory-pressure (it turns repeats into "low-memory-ongoing" itself).
registered[0].unloadTabAsync();
registered[0].unloadTabAsync();
assert.deepEqual(completed, [Cr.NS_ERROR_NOT_AVAILABLE, Cr.NS_ERROR_NOT_AVAILABLE]);

console.warn = originalWarn;
console.log('gecko_low_memory_test: PASS');
