// Stage 3 (addons.mozilla.org): DaliNiraExtensionPolicy's three modes and the
// host's web install consent flow (extensions.js), with mock Gecko services.
// Behavioural tests of DaliNira's own code only; they do not validate Gecko.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import vm from 'node:vm';

const here = new URL('.', import.meta.url);
const content = new URL('../../resources/gecko-host/chrome/content/', here);

// --- Mock preferences shared by the policy module and extensions.js. ---
const prefs = new Map();
const Services = {
  prefs: {
    getStringPref: (name, fallback) => (prefs.has(name) ? String(prefs.get(name)) : fallback),
    getBoolPref: (name, fallback) => (prefs.has(name) ? !!prefs.get(name) : fallback),
    getIntPref: (name, fallback) => (prefs.has(name) ? Number(prefs.get(name)) : fallback),
    setStringPref: (name, value) => prefs.set(name, String(value)),
    setBoolPref: (name, value) => prefs.set(name, !!value),
    setIntPref: (name, value) => prefs.set(name, Number(value)),
    clearUserPref: name => prefs.delete(name),
    prefHasUserValue: name => prefs.has(name),
    getChildList: prefix => [...prefs.keys()].filter(k => k.startsWith(prefix)),
  },
};
globalThis.Services = Services;
const policyModule = await import(new URL('DaliNiraExtensionPolicy.sys.mjs', content));
const { DaliNiraExtensionPolicy: policy, UBLOCK_ORIGIN_ID, POLICY_PREF, POLICY_MODES } = policyModule;

// --- The policy's modes. ---
// An extension not on the tested list (Dark Reader is, since the live check).
const other = 'not-tested@example.org';
assert.deepEqual([...POLICY_MODES], ['tested', 'signed']);
// The live-checked extensions are on the default mode's list; the ones that
// lack host APIs are not.
for (const id of ['addon@darkreader.org', 'sponsorBlocker@ajay.app', '{aecec67f-0d10-4fa7-b7c7-609a2db280cf}'])
  assert.ok(policy.tested(id) && policy.allowed(id), id);
for (const id of ['@testpilot-containers', 'firefox@tampermonkey.net', '{762f9885-5a13-4abd-9c77-433dcd38b8fd}'])
  assert.ok(!policy.tested(id) && !policy.allowed(id), id);
assert.equal(policy.mode(), 'tested');
assert.ok(policy.allowed(UBLOCK_ORIGIN_ID) && !policy.allowed(other), 'default: the tested list only');
assert.ok(policy.tested(UBLOCK_ORIGIN_ID) && !policy.tested(other));
prefs.set(POLICY_PREF, 'signed');
assert.equal(policy.mode(), 'signed');
assert.ok(policy.allowed(other) && policy.allowed(UBLOCK_ORIGIN_ID), 'signed: every signed extension');
assert.ok(!policy.tested(other), 'allowed is not tested');
prefs.set(POLICY_PREF, 'everything');
assert.equal(policy.mode(), 'tested', 'an unknown mode is the default');
prefs.set(POLICY_PREF, 'signed');
prefs.set('dalinira.tor.mode', true);
assert.equal(policy.mode(), 'tor');
assert.ok(!policy.allowed(UBLOCK_ORIGIN_ID) && !policy.allowed(other), 'Tor: no extension, whatever the setting');
prefs.delete('dalinira.tor.mode');
for (const bad of ['', null, undefined, 42, 'x'.repeat(129)]) assert.equal(policy.allowed(bad), false);
// Support: from the tested list and the manifest's browser APIs the host lacks.
assert.deepEqual(policy.support(UBLOCK_ORIGIN_ID, null), { support: 'full', missing: [] });
assert.deepEqual(policy.support(other, { permissions: ['storage', 'tabs'] }), { support: 'unknown', missing: [] });
assert.deepEqual(policy.support(other, { permissions: ['contextualIdentities', 'bookmarks', 'storage'], omnibox: {} }),
  { support: 'partial', missing: ['bookmarks', 'contextualIdentities', 'omnibox'] });
assert.deepEqual(policy.support(other, { devtools_page: 'd.html', permissions: 'not-a-list' }),
  { support: 'partial', missing: ['devtools'] });
prefs.delete(POLICY_PREF);

// --- extensions.js in a mock host. ---
function uri(spec) {
  const u = new URL(spec);
  return {
    spec, host: u.hostname, port: u.port ? Number(u.port) : -1, userPass: u.username || u.password ? 'x' : '',
    schemeIs: scheme => u.protocol === scheme + ':',
  };
}
const observers = new Map();
const messages = [];
const notes = [];
const permissionsAdded = [];
const permissionCalls = [];
const tab = { id: 'tab-' + 'e'.repeat(32) };
const browsers = new Map();
function amoBrowser(page = 'https://addons.mozilla.org/en-US/firefox/addon/darkreader/', { privateBrowsing = false } = {}) {
  const browser = { currentURI: uri(page), contentPrincipal: { URI: uri(page) },
    browsingContext: { usePrivateBrowsing: privateBrowsing, top: null } };
  browsers.set(browser, tab);
  return browser;
}
let serial = 0;
const installed = new Map();  // id -> add-on
const AddonManager = {
  SIGNEDSTATE_SIGNED: 2, SIGNEDSTATE_PRELIMINARY: 1,
  ERROR_SIGNEDSTATE_REQUIRED: -5, ERROR_CORRUPT_FILE: -3, ERROR_FILE_ACCESS: -4, ERROR_INCORRECT_HASH: -2,
  ERROR_INCOMPATIBLE: -11, ERROR_BLOCKLISTED: -10, ERROR_UNEXPECTED_ADDON_TYPE: -6, ERROR_UNSUPPORTED_ADDON_TYPE: -12,
  PERM_CAN_UNINSTALL: 8,
  readyPromise: Promise.resolve(),
  addInstallListener() {}, removeInstallListener() {}, addAddonListener() {},
  getAddonByID: async id => installed.get(id) ?? null,
  getAddonsByTypes: async () => [...installed.values()],
};
const ExtensionPermissions = {
  add: async (id, perms) => { permissionCalls.push(['add', id, perms.permissions[0]]); },
  remove: async (id, perms) => { permissionCalls.push(['remove', id, perms.permissions[0]]); },
  get: async () => ({ permissions: [], origins: [] }),
};
const timers = [];
// Package resources (a theme's manifest.json) by URL.
const resources = new Map();
const netUtil = {
  asyncFetch: (options, callback) => {
    const text = resources.get(options.uri);
    const stream = { available: () => (text === undefined ? 0 : text.length), close() {}, text };
    callback(stream, text === undefined ? 1 : 0);
  },
  readInputStreamToString: stream => stream.text,
};
const hostServices = {
  ...Services,
  obs: {
    addObserver: (observer, topic) => observers.set(topic, observer),
    removeObserver: () => {}, notifyObservers: () => {},
  },
  perms: { ALLOW_ACTION: 1, EXPIRE_SESSION: 2,
    addFromPrincipal: (principal, type, action, expire) => permissionsAdded.push([principal.origin, type, action, expire]) },
  scriptSecurityManager: { createContentPrincipal: u => ({ origin: u.spec }) },
  io: { newURI: uri },
  uuid: { generateUUID: () => ({ toString: () => '{' + (++serial).toString(16).padStart(32, '0') + '}' }) },
  env: { get: () => '' },
  vc: { compare: (a, b) => (a === b ? 0 : a < b ? -1 : 1) },
};
const registryMock = {
  updateBrowserActions() {}, browserActions: new Map(), pageActions: new Map(), sidebarActions: new Map(),
  service: name => (name === 'DngTabs' ? {
    tabs: new Map([[tab.id, tab]]), isActive: t => t === tab,
    tabForBrowser: browser => browsers.get(browser) ?? null,
  } : null),
};
const modules = {
  'chrome://dng/content/DaliNiraExtensionPolicy.sys.mjs': policyModule,
  'chrome://dng/content/DaliNiraHostRegistry.sys.mjs': { DaliNiraHostRegistry: registryMock },
  'resource://gre/modules/AddonManager.sys.mjs': { AddonManager },
  'resource://gre/modules/ExtensionPermissions.sys.mjs': { ExtensionPermissions },
  'resource://gre/modules/NetUtil.sys.mjs': { NetUtil: netUtil },
  'resource://gre/modules/ExtensionParent.sys.mjs': { ExtensionParent: { GlobalManager: { getExtension: () => null } } },
};
// The package's own manifest names APIs this host lacks (Gecko's normalized
// manifest drops them): reported as partial support with those names.
{
  const { DaliNiraExtensionPolicy } = policyModule;
  const raw = { permissions: ['storage', 'contextualIdentities', 'history', '<all_urls>'], omnibox: { keyword: 'x' } };
  assert.deepEqual({ ...DaliNiraExtensionPolicy.support('@testpilot-containers', raw) },
    { support: 'partial', missing: ['contextualIdentities', 'history', 'omnibox'] });
}
let pagesLetGo = 0;  // no running blocker here: held pages must not wait for one
const context = vm.createContext({
  DngBlockerWait: { gate: { absent: () => { pagesLetGo++; } } },
  ChromeUtils: { importESModule: url => { assert.ok(url in modules, url); return modules[url]; } },
  Services: hostServices,
  DngIpc: { connected: true, protocol: 3, send: (type, data) => { messages.push({ type, ...data }); return true; } },
  dump: text => notes.push(text),
  setTimeout: (fn, ms) => { timers.push({ fn, ms }); return timers.length; },
  clearTimeout: () => {}, setInterval: () => 0,
  Ci: { nsIContentPolicy: { TYPE_IMAGE: 3, TYPE_OTHER: 1 } }, Cu: { reportError() {} },
  Components: { isSuccessCode: status => status === 0 },
  // Gecko's CSS color parser, for the colors these tests use.
  InspectorUtils: { colorToRGBA: text => {
    if (text === 'red') return { r: 255, g: 0, b: 0, a: 1 };
    const rgb = /^rgba?\((\d+), ?(\d+), ?(\d+)/.exec(text);
    return rgb ? { r: +rgb[1], g: +rgb[2], b: +rgb[3], a: 1 } : null;
  } },
});
const source = readFileSync(new URL('extensions.js', content), 'utf8');
vm.runInContext(source + '\nglobalThis.api = DngExtensions;', context);
const api = context.api;
// Start-up (sweep, bundled extensions) settles with the mock services.
for (let i = 0; i < 20; ++i) await new Promise(resolve => setImmediate(resolve));

// AMO may start installs for this session only (never another site).
assert.deepEqual(permissionsAdded, [['https://addons.mozilla.org', 'install', 1, 2]]);
const prompt = observers.get('webextension-permission-prompt');
assert.ok(prompt, 'the host answers Gecko\'s install prompt');

function addon(id = other, overrides = {}) {
  return { id, name: 'Dark Reader', version: '4.9.99', type: 'extension', signedState: 2, description: 'Dark mode',
    userPermissions: { permissions: ['storage', 'tabs'], origins: ['<all_urls>'] }, ...overrides };
}
// One Gecko permission prompt; returns what the host did with it.
async function ask({ browser = amoBrowser(), source = 'AMO', addOn = addon(),
                     packageUrl = 'https://addons.mozilla.org/firefox/downloads/file/1/dark_reader.xpi' } = {}) {
  const outcome = { resolved: 0, rejected: 0 };
  const info = {
    source, addon: addOn, install: { sourceURI: uri(packageUrl), originalSourceURI: null },
    resolve: () => { outcome.resolved++; }, reject: () => { outcome.rejected++; },
  };
  messages.length = 0;
  prompt.observe({ wrappedJSObject: { target: browser, info } }, 'webextension-permission-prompt');
  for (let i = 0; i < 10; ++i) await new Promise(resolve => setImmediate(resolve));
  outcome.message = messages.find(m => m.type === 'extension-install');
  return outcome;
}
function refusedWith(outcome, code) {
  assert.equal(outcome.rejected, 1, code);
  assert.equal(outcome.resolved, 0, code);
  assert.equal(outcome.message?.phase, 'failed', code);
  assert.equal(outcome.message?.code, code);
}

// Default mode: an extension DaliNira has not tested is refused at once.
refusedWith(await ask(), 'not-allowed');

// "Allow all signed AMO extensions": the user is asked, with the support facts.
prefs.set(POLICY_PREF, 'signed');
let outcome = await ask();
assert.equal(outcome.rejected + outcome.resolved, 0, 'waits for the user');
const confirm = outcome.message;
assert.equal(confirm.phase, 'confirm');
assert.equal(confirm.kind, 'amo');
assert.equal(confirm.tabId, tab.id);
assert.equal(confirm.id, other);
assert.match(confirm.requestId, /^[0-9a-f]{32}$/);
// Every permission (the dialog describes the ones that need confirming).
assert.deepEqual([...confirm.permissions], ['storage', 'tabs']);
assert.deepEqual([...confirm.origins], ['<all_urls>']);
assert.equal(confirm.tested, false);
assert.equal(confirm.addonType, 'extension');
assert.ok(['full', 'partial', 'unknown'].includes(confirm.support));
// The user's answer installs it (private windows off, as chosen).
assert.deepEqual({ ...(await api.answerInstall(confirm.requestId, true, false)) }, { accepted: true });
await new Promise(resolve => setImmediate(resolve));
assert.equal(outcome.resolved, 1);
assert.deepEqual(permissionCalls.at(-1), ['remove', other, 'internal:privateBrowsingAllowed']);
// One answer per request.
await assert.rejects(api.answerInstall(confirm.requestId, true, false), /extension-unavailable/);
await assert.rejects(api.answerInstall('not-a-request', true, false), /invalid-argument/);
await assert.rejects(api.answerInstall(confirm.requestId, 'yes', false), /invalid-argument/);

// Cancel: Gecko's install is rejected.
outcome = await ask();
assert.deepEqual({ ...(await api.answerInstall(outcome.message.requestId, false, false)) }, { accepted: false });
assert.equal(outcome.rejected, 1);
// Allowed private windows when the user chose so.
outcome = await ask();
await api.answerInstall(outcome.message.requestId, true, true);
assert.deepEqual(permissionCalls.at(-1), ['add', other, 'internal:privateBrowsingAllowed']);
// The policy is decided again at the answer: turned back to "tested" while
// the dialog was open, the install is refused.
outcome = await ask();
prefs.set(POLICY_PREF, 'tested');
await assert.rejects(api.answerInstall(outcome.message.requestId, true, false), /extension-not-allowed/);
assert.equal(outcome.rejected, 1);
prefs.set(POLICY_PREF, 'signed');

// Only from addons.mozilla.org: the page, Gecko's source and the package.
refusedWith(await ask({ browser: amoBrowser('https://evil.example/addon') }), 'origin-not-allowed');
refusedWith(await ask({ browser: amoBrowser('http://addons.mozilla.org/en-US/firefox/addon/x/') }), 'origin-not-allowed');
refusedWith(await ask({ browser: amoBrowser('https://addons.mozilla.org.evil.example/x') }), 'origin-not-allowed');
refusedWith(await ask({ browser: amoBrowser('https://addons.mozilla.org:8443/x') }), 'origin-not-allowed');
refusedWith(await ask({ source: 'other' }), 'origin-not-allowed');
refusedWith(await ask({ packageUrl: 'https://evil.example/dark_reader.xpi' }), 'origin-not-allowed');
// AMO's CDN serves packages too.
outcome = await ask({ packageUrl: 'https://addons.cdn.mozilla.net/user-media/addons/1/x.xpi' });
assert.equal(outcome.message.phase, 'confirm');
await api.answerInstall(outcome.message.requestId, false, false);
// Not from a private window, not an unsigned or non-extension add-on, not
// from a page DaliNira does not show.
refusedWith(await ask({ browser: amoBrowser(undefined, { privateBrowsing: true }) }), 'private-window');
refusedWith(await ask({ addOn: addon(other, { signedState: 0 }) }), 'unsigned');
refusedWith(await ask({ addOn: addon(other, { type: 'dictionary' }) }), 'unsupported');
// A signed theme asks like an extension, without permissions.
outcome = await ask({ addOn: addon('theme@example.org', { type: 'theme', userPermissions: null }) });
assert.equal(outcome.message.phase, 'confirm');
assert.equal(outcome.message.addonType, 'theme');
assert.deepEqual([...outcome.message.permissions], []);
await api.answerInstall(outcome.message.requestId, true, false);
assert.equal(outcome.resolved, 1);
const stranger = { currentURI: uri('https://addons.mozilla.org/x'), contentPrincipal: { URI: uri('https://addons.mozilla.org/x') },
  browsingContext: { usePrivateBrowsing: false, top: null } };
refusedWith(await ask({ browser: stranger }), 'unavailable');
// At most four questions at a time.
const open = [];
for (let i = 0; i < 4; ++i) open.push(await ask());
refusedWith(await ask(), 'busy');
for (const pending of open) await api.answerInstall(pending.message.requestId, false, false);

// Tor mode: refused whatever the setting.
prefs.set('dalinira.tor.mode', true);
refusedWith(await ask(), 'not-allowed');
prefs.delete('dalinira.tor.mode');

// Gecko's own refusals end the install with a notice; AMO's page is told
// when mozAddonManager's install finished.
const blocked = observers.get('addon-install-blocked');
let cancelled = 0;
messages.length = 0;
blocked.observe({ wrappedJSObject: { browser: amoBrowser('https://evil.example/'),
  installs: [{ addon: addon(), cancel: () => { cancelled++; } }] } }, 'addon-install-blocked');
assert.equal(cancelled, 1);
assert.equal(messages.at(-1).phase, 'failed');
assert.equal(messages.at(-1).code, 'origin-not-allowed');
let notified = 0;
messages.length = 0;
observers.get('webextension-install-notify').observe(
  { wrappedJSObject: { target: amoBrowser(), addon: { ...addon(), isBuiltin: false, isSystem: false },
    callback: () => { notified++; } } }, 'webextension-install-notify');
assert.equal(notified, 1);
assert.equal(messages.find(m => m.type === 'extension-install').phase, 'installed');

// --- Firefox themes. ---
// AMO's theme install reaches Gecko's confirmation (no permissions): only a
// signed theme from AMO's page, in a tab that is not private, outside Tor.
const confirmation = observers.get('addon-install-confirmation');
function theme(id = 'purple@example.org', overrides = {}) {
  return { id, name: 'Purple starfield', version: '1.0', type: 'theme', signedState: 2, description: 'Stars',
    isBuiltin: false, isSystem: false, ...overrides };
}
async function askTheme({ browser = amoBrowser('https://addons.mozilla.org/en-US/firefox/addon/purple/'), addOn = theme(),
                          packageUrl = 'https://addons.mozilla.org/firefox/downloads/file/2/purple.xpi' } = {}) {
  const result = { installed: 0, cancelled: 0 };
  const install = { addon: addOn, sourceURI: uri(packageUrl), originalSourceURI: null,
    install: () => { result.installed++; }, cancel: () => { result.cancelled++; } };
  messages.length = 0;
  confirmation.observe({ wrappedJSObject: { browser, installs: [install] } }, 'addon-install-confirmation');
  for (let i = 0; i < 10; ++i) await new Promise(resolve => setImmediate(resolve));
  result.message = messages.find(m => m.type === 'extension-install');
  return result;
}
prefs.set(POLICY_PREF, 'tested');  // the extension allow list does not apply to themes
let themed = await askTheme();
assert.equal(themed.installed + themed.cancelled, 0, 'waits for the user');
assert.equal(themed.message.phase, 'confirm');
assert.equal(themed.message.kind, 'amo');
assert.equal(themed.message.addonType, 'theme');
assert.equal(themed.message.tabId, tab.id);
assert.deepEqual([...themed.message.permissions], []);
assert.deepEqual([...themed.message.origins], []);
assert.equal(themed.message.privateBrowsingAllowed, false);
await api.answerInstall(themed.message.requestId, true, false);
assert.equal(themed.installed, 1);
themed = await askTheme();
await api.answerInstall(themed.message.requestId, false, false);
assert.deepEqual([themed.installed, themed.cancelled], [0, 1]);
for (const [options, code] of [
  [{ addOn: theme(undefined, { signedState: 0 }) }, 'unsigned'],
  [{ browser: amoBrowser('https://evil.example/purple') }, 'origin-not-allowed'],
  [{ packageUrl: 'https://evil.example/purple.xpi' }, 'origin-not-allowed'],
  [{ browser: amoBrowser(undefined, { privateBrowsing: true }) }, 'private-window'],
]) {
  themed = await askTheme(options);
  assert.deepEqual([themed.installed, themed.cancelled, themed.message?.phase, themed.message?.code],
    [0, 1, 'failed', code], code);
}
// Not a theme (a dictionary): refused as before.
themed = await askTheme({ addOn: theme('dict@example.org', { type: 'dictionary' }) });
assert.deepEqual([themed.installed, themed.cancelled, themed.message?.code], [0, 1, 'unsupported']);
prefs.set('dalinira.tor.mode', true);
themed = await askTheme();
assert.deepEqual([themed.installed, themed.cancelled, themed.message?.code], [0, 1, 'not-allowed']);
// The answer is decided again: a Tor profile by then refuses it.
prefs.delete('dalinira.tor.mode');
themed = await askTheme();
prefs.set('dalinira.tor.mode', true);
await assert.rejects(api.answerInstall(themed.message.requestId, true, false), /extension-not-allowed/);
assert.equal(themed.cancelled, 1);
prefs.delete('dalinira.tor.mode');

// The inventory: each installed theme's colors as #rrggbb (legacy keys and
// [r, g, b] arrays too), never its images; extensions stay in their list.
const themeAddon = (id, manifest, overrides = {}) => {
  const spec = 'jar:file:///profile/extensions/' + id + '.xpi!/manifest.json';
  resources.set(spec, JSON.stringify(manifest));
  const entry = { ...theme(id), permissions: 8, isActive: false, userDisabled: true,
    getResourceURI: () => ({ spec }), ...overrides };
  entry.enable = async () => { entry.enabled = (entry.enabled || 0) + 1; };
  entry.disable = async () => { entry.disabled = (entry.disabled || 0) + 1; };
  entry.uninstall = async () => { installed.delete(id); };
  installed.set(id, entry);
  return entry;
};
installed.clear();
themeAddon('purple@example.org', { theme: {
  colors: { frame: '#1E0B3A', tab_background_text: 'rgb(240, 230, 255)', toolbar: [40, 20, 80],
            toolbar_field: 'red', tab_line: 'not a color', unknown_key: '#ffffff', toolbar_text: 42 },
  images: { theme_frame: 'stars.png' }, properties: { color_scheme: 'dark' } } }, { isActive: true, userDisabled: false });
themeAddon('legacy@example.org', { theme: { colors: { accentcolor: '#abc', textcolor: '#000000' } } });
themeAddon('builtin@mozilla.org', { theme: { colors: { frame: '#000000' } } }, { isBuiltin: true });
messages.length = 0;
const listedExtensions = await api.listExtensions();
assert.equal(listedExtensions.length, 0, 'themes are not extensions');
const list = messages.find(m => m.type === 'extensions-list');
assert.ok(list && Array.isArray(list.themes));
assert.deepEqual([...list.themes.map(t => t.id)], ['purple@example.org', 'legacy@example.org']);
const purple = list.themes[0];
assert.deepEqual({ ...purple.colors },
  { frame: '#1e0b3a', tab_background_text: '#f0e6ff', toolbar: '#281450', toolbar_field: '#ff0000' });
assert.equal(purple.active, true);
assert.equal(purple.colorScheme, 'dark');
assert.equal(purple.hasImage, true);
assert.equal(purple.signedVerified, true);
assert.equal(purple.removable, true);
assert.deepEqual({ ...list.themes[1].colors }, { frame: '#aabbcc', tab_background_text: '#000000' });
assert.equal(list.themes[1].hasImage, false);
assert.equal(list.themes[1].colorScheme, '');
assert.equal(list.themes[1].active, false);
// Switched on, off and removed like an extension; nothing else.
await api.manageExtension('legacy@example.org', 'enable');
assert.equal(installed.get('legacy@example.org').enabled, 1);
await api.manageExtension('purple@example.org', 'disable');
assert.equal(installed.get('purple@example.org').disabled, 1);
await assert.rejects(api.manageExtension('purple@example.org', 'open_options'), /extension-unavailable/);
await assert.rejects(api.manageExtension('purple@example.org', 'check_update'), /extension-unavailable/);
await assert.rejects(api.manageExtension('builtin@mozilla.org', 'disable'), /extension-unavailable/);
installed.get('legacy@example.org').signedState = 0;
await assert.rejects(api.manageExtension('legacy@example.org', 'enable'), /extension-not-allowed/);
await api.manageExtension('legacy@example.org', 'uninstall');
assert.ok(!installed.has('legacy@example.org'));
assert.ok(!prefs.has('dalinira.extensions.removed.legacy@example.org'), 'a theme leaves no removal record');

// Translucent colors keep their alpha (#rrggbbaa). The worn theme's images
// are written to <profile>/dng-theme/<32 hex> on request: PNG/JPEG/GIF/WebP
// by signature (never SVG), unsafe paths refused, earlier files removed.
const files = new Map();
const madeDirs = [];
context.PathUtils = { profileDir: '/profile', join: (...parts) => parts.join('/'), filename: p => p.split('/').pop() };
context.IOUtils = {
  makeDirectory: async (dir, options) => { madeDirs.push([dir, options.permissions]); },
  getChildren: async dir => [...files.keys()].filter(p => p.startsWith(dir + '/')),
  remove: async p => { files.delete(p); },
  write: async (p, data, options) => {
    assert.equal(options.mode, 'create');
    assert.ok(!files.has(p));
    files.set(p, data);
    return data.length;
  },
};
const starsBase = 'jar:file:///profile/extensions/stars@example.org.xpi!/';
const starsManifest = { theme: {
  colors: { frame: '#000000', toolbar: [10, 20, 30, 0.5], toolbar_field: [1, 2, 3, 1] },
  images: { theme_frame: 'images/stars.png',
            additional_backgrounds: ['images/b.gif', '../escape.png', 'images/logo.svg', 'images/c.webp'] },
  properties: { additional_backgrounds_alignment: ['left top', 'bottom', 'nowhere'],
                additional_backgrounds_tiling: ['repeat-x', 'sideways', 'repeat'] } } };
resources.set(starsBase + 'images/stars.png', '\x89PNG\r\n\x1a\nstars');
resources.set(starsBase + 'images/b.gif', 'GIF89a-frames');
resources.set(starsBase + 'images/logo.svg', '<svg xmlns="http://www.w3.org/2000/svg"/>');
resources.set(starsBase + 'images/c.webp', 'RIFF\0\0\0\0WEBPVP8 ');
const stars = themeAddon('stars@example.org', starsManifest, { isActive: true, userDisabled: false,
  getResourceURI: p => ({ spec: starsBase + p }) });
files.set('/profile/dng-theme/' + 'f'.repeat(32), new Uint8Array([1]));
files.set('/profile/dng-theme/keep.txt', new Uint8Array([1]));
messages.length = 0;
await api.listExtensions();
const starsListed = messages.find(m => m.type === 'extensions-list').themes.find(t => t.id === 'stars@example.org');
assert.equal(starsListed.colors.toolbar, '#0a141e80');
assert.equal(starsListed.colors.toolbar_field, '#010203');
assert.equal(starsListed.hasImage, true);
const exported = await api.exportThemeImages('stars@example.org');
assert.equal(exported.id, 'stars@example.org');
assert.deepEqual(madeDirs, [['/profile/dng-theme', 0o700]]);
assert.deepEqual([...exported.images.map(i => [i.role, i.alignment, i.tiling, i.kind])], [
  ['frame', 'right top', 'no-repeat', 'png'],
  ['additional', 'left top', 'repeat-x', 'gif'],
]);
for (const image of exported.images) assert.match(image.file, /^[0-9a-f]{32}$/);
assert.ok(!files.has('/profile/dng-theme/' + 'f'.repeat(32)), 'earlier export removed');
assert.ok(files.has('/profile/dng-theme/keep.txt'), 'only exports are removed');
const written = files.get('/profile/dng-theme/' + exported.images[0].file);
assert.deepEqual([...written.slice(0, 4)], [0x89, 0x50, 0x4e, 0x47]);
// At most four entries are looked at (theme_frame and the first three
// backgrounds): the escaping path and the SVG are refused, the WebP is past
// the limit.
assert.equal(exported.images.length, 2);
// Not worn, or not signed: nothing is exported.
stars.isActive = false;
await assert.rejects(api.exportThemeImages('stars@example.org'), /extension-unavailable/);
stars.isActive = true;
stars.signedState = 0;
await assert.rejects(api.exportThemeImages('stars@example.org'), /extension-unavailable/);
await assert.rejects(api.exportThemeImages(''), /invalid-argument/);
installed.clear();
prefs.set(POLICY_PREF, 'signed');

// The policy setting: only the known modes, and a change is applied.
await assert.rejects(api.setPolicyMode('everything'), /invalid-argument/);
const changed = await api.setPolicyMode('tested');
assert.equal(changed.mode, 'tested');
assert.equal(prefs.get(POLICY_PREF), 'tested');
assert.equal((await api.setPolicyMode('signed')).mode, 'signed');
// "Update add-ons automatically" rides on the policy command.
await assert.rejects(api.setPolicyMode('signed', 'yes'), /invalid-argument/);
assert.equal((await api.setPolicyMode('signed', false)).autoUpdate, false);
assert.equal(prefs.get('extensions.update.autoUpdateDefault'), false);
assert.equal((await api.setPolicyMode('signed', true)).autoUpdate, true);
prefs.set('dalinira.tor.mode', true);
assert.equal((await api.setPolicyMode('signed')).mode, 'tor', 'Tor stays Tor');
prefs.delete('dalinira.tor.mode');
assert.ok(pagesLetGo > 0, 'pages do not wait when no blocker runs');
console.log('PASS extension store: policy modes, AMO-only install consent, refusals, answers, Gecko notices, themes');
