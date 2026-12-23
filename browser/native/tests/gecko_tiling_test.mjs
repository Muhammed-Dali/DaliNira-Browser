// Tab tiling, Task 2: the host's set_tiling rules (DaliNiraTiling.sys.mjs)
// plus a source scan of the chrome scripts that apply them. Does not run Gecko.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';

const content = new URL('../../resources/gecko-host/chrome/content/', import.meta.url);
const {TILING_FEATURE, MAX_TILES, validateTiling, sleepLabelOf} = await import(new URL('DaliNiraTiling.sys.mjs', content));

assert.equal(TILING_FEATURE, 'tiling-v1');
assert.equal(MAX_TILES, 4);

const ids = ['tab-a', 'tab-b', 'tab-c', 'tab-d', 'tab-e'];
const size = {width: 1006, height: 606};
const tile = (tabId, x, y, width, height) => ({tabId, x, y, width, height});
const two = [tile('tab-a', 0, 0, 500, 606), tile('tab-b', 506, 0, 500, 606)];
const four = [tile('tab-a', 0, 0, 500, 300), tile('tab-b', 506, 0, 500, 300),
  tile('tab-c', 0, 306, 500, 300), tile('tab-d', 506, 306, 500, 300)];

// Accepted.
for (const [tiles, active] of [[two, 'tab-b'], [four, 'tab-c'], [four.slice(0, 3), 'tab-a']]) {
  const r = validateTiling({tiles, activeTabId: active}, ids, size);
  assert.equal(r.ok, true, JSON.stringify(r));
  assert.deepEqual(r.tiles, tiles);
}
// Off: no tiles, the active tab must be one of the display's.
assert.equal(validateTiling({tiles: [], activeTabId: 'tab-e'}, ids, size).ok, true);
// A rect up to 2 px past the edge (fractional scaling rounding) is accepted.
assert.equal(validateTiling({tiles: [tile('tab-a', 0, 0, 500, 608), tile('tab-b', 506, 0, 502, 608)],
  activeTabId: 'tab-a'}, ids, size).ok, true);
console.log('PASS: valid tilings accepted');

const rejected = {
  'one tile': [[two[0]], 'tab-a'],
  'five tiles': [[...four, tile('tab-e', 0, 0, 1, 1)], 'tab-a'],
  'duplicate tab': [[two[0], {...two[1], tabId: 'tab-a'}], 'tab-a'],
  'foreign tab': [[two[0], {...two[1], tabId: 'tab-z'}], 'tab-a'],
  'outside the display': [[two[0], tile('tab-b', 506, 0, 600, 606)], 'tab-a'],
  'negative origin': [[tile('tab-a', -1, 0, 500, 606), two[1]], 'tab-a'],
  'overlap': [[two[0], tile('tab-b', 499, 0, 500, 606)], 'tab-a'],
  'empty rect': [[two[0], tile('tab-b', 506, 0, 0, 606)], 'tab-a'],
  'fractional': [[two[0], tile('tab-b', 506.5, 0, 500, 606)], 'tab-a'],
  'extra key': [[two[0], {...two[1], z: 1}], 'tab-a'],
  'missing key': [[two[0], {tabId: 'tab-b', x: 506, y: 0, width: 500}], 'tab-a'],
  'active not tiled': [two, 'tab-c'],
  'active unknown when off': [[], 'tab-z'],
  'tiles not a list': [{}, 'tab-a'],
  'active not a string': [two, 7],
};
for (const [name, [tiles, activeTabId]] of Object.entries(rejected)) {
  const r = validateTiling({tiles, activeTabId}, ids, size);
  assert.equal(r.ok, false, name);
  assert.equal(r.error, 'invalid-argument', name);
}
console.log(`PASS: ${Object.keys(rejected).length} invalid tilings rejected`);

// Source scan: the command exists only behind the feature, and activation
// keeps the tiled browsers shown.
const tabs = readFileSync(new URL('tabs.js', content), 'utf8');
const ipc = readFileSync(new URL('ipc.js', content), 'utf8');
const displays = readFileSync(new URL('displays.js', content), 'utf8');
assert.match(tabs, /DngDisplays\.tiling \? \{ set_tiling: \["windowId", "tiles", "activeTabId", "sleepLabel"\] \} : \{\}/,
  'set_tiling schema behind the tiling feature');
assert.match(ipc, /"set_tiling"/, 'ipc.js COMMANDS lists set_tiling');
assert.match(ipc, /DngDisplays\.tilingFeature/, 'the host offers tiling-v1');
assert.match(displays, /tiling = embedded && features\.includes\(TILING\)/, 'tiling needs the embedded display');

const activateBody = tabs.slice(tabs.indexOf('function activate(id)'), tabs.indexOf('function create('));
assert.ok(activateBody.length > 0, 'activate() found');
const shownChecks = activateBody.match(/tiledIn\(/g) || [];
assert.ok(shownChecks.length >= 2, 'both activation loops (awake and sleeping tab) consult the tiled set');
console.log('PASS: set_tiling is negotiated and activation keeps tiled browsers shown');

// Sleeping panes: DaliNira's text for the surface of a fully slept pane.
assert.equal(sleepLabelOf({sleepLabel: 'Uyuyor — uyandırmak için tıklayın'}), 'Uyuyor — uyandırmak için tıklayın');
assert.equal(sleepLabelOf({}), 'Sleeping — click to wake');
assert.equal(sleepLabelOf({sleepLabel: 7}), 'Sleeping — click to wake');
assert.equal(sleepLabelOf({sleepLabel: '   '}), 'Sleeping — click to wake');
assert.equal(sleepLabelOf({sleepLabel: 'x'.repeat(500)}).length, 120);
// A pane that is not the focused one may fully sleep; a re-sent layout keeps
// it asleep (only frozen tiles resume); its slot shows the sleeping surface,
// whose click focuses the pane (DaliNira then wakes it).
const lifecycleJs = readFileSync(new URL('lifecycle.js', content), 'utf8');
const sleepBody = lifecycleJs.slice(lifecycleJs.indexOf('function canSleep('), lifecycleJs.indexOf('function canSleep(') + 600);
assert.ok(!sleepBody.includes('isTiled'), 'a tiled, unfocused pane may fully sleep');
assert.match(lifecycleJs, /DngTabs\.syncSleepingTiles\(t\.display\)/, 'discard and wake refresh the sleeping surfaces');
const resentBody = tabs.slice(tabs.indexOf('function setTiling(msg)'), tabs.indexOf('function activate(id)'));
assert.match(resentBody, /if \(!t\.lifecycleFrozen \|\| t\.id === msg\.activeTabId\) continue;/,
  'a re-sent layout resumes frozen tiles only');
assert.match(resentBody, /display\.sleepLabel = Tiling\.sleepLabelOf\(msg\)/, 'the surface text comes from DaliNira');
const surfaceBody = tabs.slice(tabs.indexOf('function syncSleepingTiles('), tabs.indexOf('function setTiling(msg)'));
assert.ok(surfaceBody.length > 0, 'syncSleepingTiles() found');
assert.match(surfaceBody, /t\.lifecycleDiscarded && t\.id !== display\.activeTabId/, 'only a slept, unfocused tile gets a surface');
assert.match(surfaceBody, /ipcTabSend\(t, "tile-focus", windowOf\(display\)\)/, 'a click on the surface focuses the pane');
for (const fn of ['function clearTiling(', 'function untile(', 'function activate(id)'])
  assert.match(tabs.slice(tabs.indexOf(fn), tabs.indexOf(fn) + 2400), /syncSleepingTiles\(/, fn + ' refreshes the surfaces');
console.log('PASS: an unfocused pane fully sleeps behind a click-to-wake surface');

// Review focus 1: a frozen tab put in a tile resumes before it is shown (a
// fully slept one shows its click-to-wake surface instead).
const setTilingBody = tabs.slice(tabs.indexOf('function setTiling('), tabs.indexOf('function setTiling(') + 3000);
assert.ok(tabs.includes('function setTiling('), 'setTiling() found');
assert.match(setTilingBody, /lifecycleFrozen/, 'frozen tab in a tile is resumed too');
// A tab leaving its display (closed or moved) leaves the tiling.
assert.match(tabs.slice(tabs.indexOf('function forget(t)'), tabs.indexOf('function forget(t)') + 600), /untile\(t\)/,
  'a closed tab leaves the tiling');
console.log('PASS: frozen tiled tabs resume; closed tabs leave the tiling');

// Live 5: set_view_active(active: false) must never hide a tab that is
// currently shown in a tile (e.g. a restored/navigating inactive tile), and
// lifecycle sleep/wake/crash recovery keep tiled tabs visible and awake.
const setViewActiveStart = tabs.indexOf('case "set_view_active":');
assert.ok(setViewActiveStart >= 0, 'set_view_active handler found');
const setViewActiveBody = tabs.slice(setViewActiveStart, setViewActiveStart + 600);
assert.match(setViewActiveBody, /tiledIn\(t\.display, t\)/,
  'set_view_active keeps tiled tabs visible even when active is false');
const lifecycle = readFileSync(new URL('lifecycle.js', content), 'utf8');
const host = readFileSync(new URL('host.js', content), 'utf8');
assert.match(tabs, /isTiled\s*:/, 'DngTabs exports isTiled');
assert.match(tabs, /showTiled/, 'DngTabs exports showTiled');
const wakeBody = lifecycle.slice(lifecycle.indexOf('function wake('), lifecycle.indexOf('function wake(') + 900);
assert.match(wakeBody, /DngTabs\.isTiled\(t\)/, 'woken tiled tabs stay presented');
const recoverBody = host.slice(host.indexOf('async function recoverBrowser('), host.indexOf('async function recoverBrowser(') + 900);
assert.match(recoverBody, /DngTabs\.isTiled\(tab\)[\s\S]*DngTabs\.showTiled\(tab\)/,
  'recovered non-active tiled tab stays shown');
console.log('PASS: set_view_active, lifecycle sleep/wake and crash recovery keep tiled tabs visible');

// tile-focus is reported only for a tiled browser that is not the active one.
assert.match(tabs, /ipcTabSend\(t, "tile-focus"/, 'tile-focus is reported');
console.log('PASS: tile-focus reported');

// New Tab responsive layout in 2/3/4 splits: left/right cards stay on their
// side instead of collapsing to the bottom below 1080 px, and both cards and
// the customization drawer adapt to split viewport width and height.
const newTabHtml = readFileSync(new URL('../../native/newtab/new_tab_html.cpp', import.meta.url), 'utf8');
const newTabPres = readFileSync(new URL('newtab-presentation.js', content), 'utf8');
assert.doesNotMatch(newTabHtml, /@media\(max-width:1080px\)\{\.cards\.pos-left,\.cards\.pos-right/,
  'side cards must not collapse to bottom at 1080px (2/3/4 split width)');
assert.match(newTabHtml, /body\.cards-side-left/, 'main page reserves lane for left-docked cards');
assert.match(newTabHtml, /@media\(max-height:640px\)[\s\S]*\.customization-modal/,
  'customization drawer scales down for short split viewports');
assert.match(newTabPres, /cards-side-left/, 'newtab-presentation syncs cards-side-left body class');
assert.match(newTabPres, /--cards-side-reserve/, 'newtab-presentation sets --cards-side-reserve');
console.log('PASS: New Tab cards and customization drawer adapt to split viewports');

// A fully slept tab's <browser> has no frame loader, and the engine's
// preserveLayers() reads frameLoader.remoteTab unguarded: run the real
// activation and tiling functions of tabs.js on such browsers.
{
  const source = tabs.slice(tabs.indexOf('  function tiledIn('), tabs.indexOf('  function create(url'));
  assert.ok(source.length > 0, 'activation and tiling functions found');
  const element = () => ({style: {removeProperty(p) { delete this[p]; }}, append() {}, appendChild() {}, remove() {},
    addEventListener() {}, firstChild: {}, lastChild: {}});
  const browser = () => ({...element(), attributes: new Set(), frameLoader: {remoteTab: {preserved: false,
    preserveLayers(v) { this.preserved = v; }}},
    preserveLayers(v) { const {frameLoader} = this; if (frameLoader.remoteTab) frameLoader.remoteTab.preserveLayers(v); },
    docShellIsActive: false, setAttribute(n) { this.attributes.add(n); }, removeAttribute(n) { this.attributes.delete(n); }, focus() {}});
  const setup = () => {
    const all = new Map(), wakes = new Map();
    const display = {windowId: 'w', activeTabId: null, tiling: null, stack: element(),
      window: {innerWidth: 1006, innerHeight: 606, addEventListener() {}, document: {createElementNS: element}}};
    const add = id => { const t = {id, display, browser: browser(), lastUrl: ''}; all.set(id, t); return t; };
    const DngLifecycle = {enabled: true, resume: t => t.lifecycleDiscarded
      ? new Promise(done => wakes.set(t.id, done)) : Promise.resolve()};
    const api = new Function('tabs', 'DngLifecycle', 'Tiling', 'DngDisplays', `let activeId, gBrowser, gLastUrl, gLastState;
      const DngFullscreen = {activation() {}}, DngNewTab = {activation() {}};
      const windowOf = () => ({}), pageState = () => ({}), notify = () => {}, ipcTabSend = () => {}, ipcReportState = () => {},
        ipcReportGeometry = () => {}, dump = () => {};
      ${source}; return {activate, clearTiling, setTiling, untile};`)(all, DngLifecycle,
      {validateTiling, sleepLabelOf, SLEEP_LABEL_FALLBACK: ''}, {byId: () => display});
    const sleep = t => { t.lifecycleDiscarded = true; t.browser.frameLoader = null; t.browser.docShellIsActive = false; };
    // As lifecycle.js wake(): the new browser exists before the tab counts as awake.
    const startWake = t => { t.browser = browser(); };
    const endWake = async t => { t.lifecycleDiscarded = false; wakes.get(t.id)(); await new Promise(r => setTimeout(r, 0)); };
    const shown = () => [...all.values()].filter(t => t.browser.frameLoader && t.browser.docShellIsActive &&
      t.browser.frameLoader.remoteTab.preserved && t.browser.style.visibility === 'visible').map(t => t.id).join();
    return {display, add, sleep, startWake, endWake, shown, ...api};
  };
  const split = [tile('a', 0, 0, 500, 606), tile('b', 506, 0, 500, 606)];
  {
    const h = setup(), [a, b] = ['a', 'b', 'c'].map(h.add);
    h.activate('b'); h.sleep(a); h.activate('c');
    assert.equal(h.shown(), 'c', 'a tab after a slept one is shown');
    h.activate('a'); h.startWake(a); a.browser.docShellIsActive = true; h.activate('b');
    assert.equal(h.shown(), 'b', 'a waking tab left by the user is hidden');
    await h.endWake(a);
    assert.equal(h.shown(), 'b', 'and does not come back once awake');
  }
  {
    const h = setup(), [a, b] = ['a', 'b', 'c'].map(h.add);
    h.setTiling({tiles: split, activeTabId: 'b'});
    assert.equal(h.shown(), 'a,b');
    h.sleep(a); h.activate('b');
    assert.equal(h.shown(), 'b', 'the other pane stays shown beside a slept one');
    h.activate('a'); h.startWake(a); h.activate('b'); await h.endWake(a);
    assert.equal(h.shown(), 'a,b', 'a pane left while it wakes is still shown');
    h.sleep(a); h.activate('c');
    assert.equal(h.shown(), 'c', 'a tab outside the split ends it, slept pane or not');
    h.setTiling({tiles: split, activeTabId: 'b'}); h.setTiling({tiles: [], activeTabId: 'b'});
    assert.equal(h.shown(), 'b', 'the split closes with a slept pane');
    h.setTiling({tiles: split, activeTabId: 'b'}); h.untile(a);
    assert.equal(h.display.tiling, null, 'closing a slept pane ends the split');
  }
  console.log('PASS: slept tabs do not stop activation, waking or the split view');
}
