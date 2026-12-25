// page-swap-v1, the host side: which page processes may be swapped out, what
// protects a tab's processes, and the births and deaths reported to DaliNira.
// Runs the production chrome scripts with plain objects; no browser process,
// profile or network. Every failed case is counted; the exit code tells.
import { readFileSync } from 'node:fs';
import vm from 'node:vm';

const content = new URL('../../resources/gecko-host/chrome/content/', import.meta.url);
const source = name => readFileSync(new URL(name, content), 'utf8');

let failures = 0;
function check(name, actual, expected) {
  const got = JSON.stringify(actual), want = JSON.stringify(expected);
  if (got === want) return;
  failures++;
  console.error(`FAIL ${name}: got ${got}, expected ${want}`);
}
async function group(name, run) {
  const before = failures;
  try { await run(); } catch (e) {
    failures++;
    console.error(`FAIL ${name}: ${e.stack || e}`);
  }
  if (failures === before) console.log(`PASS ${name}`);
}

// ---- A host made of plain objects ----------------------------------------------

const load = text => import('data:text/javascript,' + encodeURIComponent(text));
globalThis.JSWindowActorChild = class { sendAsyncMessage(name, data) { this.parent.receiveMessage({ name, data }); } };
globalThis.JSWindowActorParent = class {};
const { DaliNiraTabUse } = await load(source('DaliNiraTabUse.sys.mjs'));
globalThis.testTabUse = DaliNiraTabUse;
const { DaliNiraTabPlayingParent } = await load(source('DaliNiraTabUseParent.sys.mjs')
  .replace(/^import .*DaliNiraTabUse\.sys\.mjs";$/m, 'const DaliNiraTabUse = globalThis.testTabUse;'));
const { DaliNiraTabPlayingChild } = await load(source('DaliNiraTabUseChild.sys.mjs'));

// A player as Gecko's: every change of `paused` queues an event, and one that
// ends is paused first.
class Player {
  paused = true;
  listeners = new Map();
  addEventListener(type, listener, options) {
    if (!options.mozSystemGroup || this.listeners.has(type)) throw Error('listener ' + type);
    this.listeners.set(type, listener);
  }
  fire(type) { this.listeners.get(type)?.handleEvent({ type, target: this }); }
  play() { this.paused = false; this.fire('play'); }        // "playing" only once there is data
  pause() { this.paused = true; this.fire('pause'); }
  load() { this.paused = true; this.fire('emptied'); }
}
// The production actor pair in one document.
function actorsIn(frame) {
  const child = new DaliNiraTabPlayingChild();
  child.contentWindow = { HTMLMediaElement: { isInstance: value => value instanceof Player } };
  child.parent = new DaliNiraTabPlayingParent();
  child.parent.manager = frame.currentWindowGlobal;
  child.add = (player = new Player()) => {
    child.handleEvent({ type: 'UAWidgetSetupOrChange', target: player });
    return player;
  };
  return child;
}

function makeHost({ tor = false } = {}) {
  const host = { sent: [], observers: [], actors: [], processes: [{ childID: 0, osPid: 4000 }], live: new Set() };
  const tabs = new Map();
  host.context = vm.createContext({
    ChromeUtils: {
      importESModule: path => path.endsWith('/DaliNiraTabUse.sys.mjs') ? { DaliNiraTabUse } : {},
      getAllDOMProcesses: () => host.processes,
      registerWindowActor: (name, options) => host.actors.push([name, options]),
    },
    Ci: { nsIDOMProcessParent: 'nsIDOMProcessParent' },
    Services: {
      prefs: { getBoolPref: (name, fallback) => name === 'dalinira.tor.mode' ? tor : fallback },
      obs: { addObserver: (observer, topic) => host.observers.push([topic, observer]) },
    },
    DngIpc: { send: (type, data) => { host.sent.push([type, { ...data }]); return true; } },
    DngTabs: { tabs, isActive: t => t.display.activeTabId === t.id, isTiled: t => !!t.display.tiling?.has(t.id),
      documentId: t => String(t.browser.browsingContext?.currentWindowGlobal?.innerWindowId ?? '') },
    DngKeys: { testInput: false },
    dump() {}, setTimeout, clearTimeout,
  });
  vm.runInContext(source('lifecycle.js') + '\n' + source('page-swap.js') +
    '\nglobalThis.api = DngPageSwap; globalThis.lifecycle = DngLifecycle;', host.context);
  host.api = host.context.api;
  host.notify = (topic, subject, data) => {
    for (const [name, observer] of host.observers) if (name === topic) observer.observe(subject, topic, data);
  };
  host.display = (extra = {}) => {
    return { activeTabId: null, ...extra };
  };
  // A document's life, as WindowGlobalParent announces it.
  host.open = browser => {
    for (const frame of browser.frames) host.notify('window-global-created', frame.currentWindowGlobal, null);
    return browser;
  };
  host.close = browser => {
    for (const frame of browser.frames) host.notify('window-global-destroyed', frame.currentWindowGlobal, null);
  };
  // The tab goes to another page; Gecko keeps the old one for "back": a new
  // context takes over the browserId, the old documents live on in theirs.
  host.navigate = (t, frames) => {
    const kept = t.browser;
    const next = browserWith(frames, { browserId: kept.browsingContext.browserId });
    for (const frame of kept.frames) frame.currentWindowGlobal.isCurrentGlobal = false;
    t.browser = host.open(next);
    settle(t);
    return kept;
  };
  return Object.assign(host, { tabs });
}

let serial = 100;
function browserWith(frames, options = {}) {
  const top = { mediaController: { isPlaying: false, isAudible: false }, usePrivateBrowsing: false,
    browserId: options.browserId ?? ++serial };
  const browser = { browsingContext: top };
  top.top = top;
  top.embedderElement = browser;
  const contexts = frames.map(([pid, remoteType = 'webIsolated=https://a.example'], i) => {
    const context = i ? { top, parent: top } : top;
    const wg = { innerWindowId: ++serial, osPid: pid, remoteType, browsingContext: context, isCurrentGlobal: true,
      domProcess: { childID: pid === -1 ? 0 : pid }, actors: {}, hasActivePeerConnections: () => false,
      getExistingActor(name) { return this.actors[name] ?? null; },
      documentPrincipal: { isContentPrincipal: true, isSystemPrincipal: false,
        schemeIs: s => s === (options.scheme ?? 'https') } };
    context.currentWindowGlobal = wg;
    return context;
  });
  top.getAllBrowsingContextsInSubtree = () => contexts;
  browser.frames = contexts;
  return browser;
}
function addTab(host, display, frames, state = {}, options = {}) {
  const id = 'tab-' + String(++serial).padStart(32, '0');
  const t = { id, display, browser: browserWith(frames, options), presented: false, lifecycleFrozen: !!state.frozen };
  if (!options.unseen) host.open(t.browser);
  settle(t);
  host.tabs.set(id, t);
  return t;
}
// The documents a frozen tab was frozen with.
function settle(t) {
  if (!t.lifecycleFrozen) return;
  t.lifecycleSignature = t.browser.frames.map(bc => String(bc.currentWindowGlobal.innerWindowId)).join(':');
  t.lifecycleDocument = String(t.browser.frames[0].currentWindowGlobal.innerWindowId);
}
function removeTab(host, t) {
  host.tabs.delete(t.id);
  host.close(t.browser);
}
const ON = ['lifecycle-freeze-v1', 'lifecycle-discard-v1', 'page-swap-v1'];
const started = options => {
  const host = makeHost(options);
  host.context.lifecycle.negotiate(ON);
  host.api.negotiate(ON);
  return host;
};

// ---- The rule itself --------------------------------------------------------------

await group('swappablePids table', () => {
  const { swappablePids } = makeHost().api;
  const A = (pids, extra) => ({ state: 'frozen', private: false, pids, ...extra });
  const B = (pids, extra) => ({ state: 'active', private: false, pids, ...extra });
  for (const [name, tabs, expected] of [
    ['A asleep, B awake elsewhere', [A([10, 11]), B([12])], [10, 11]],
    ['an embedded frame of awake B', [A([10, 11]), B([11])], [10]],
    ['one shared process', [A([10]), B([10])], []],
    ['a sleeping private window', [A([10], { private: true })], []],
    ['an awake private tab shares it', [A([10]), B([10], { private: true })], []],
    ['a sleeping private tab shares it', [A([10, 11]), A([10], { private: true })], [11]],
    ['A in full sleep, B asleep', [{ state: 'discarded', private: false, pids: [] }, A([13])], [13]],
    ['New Tab, asleep or awake', [A([10], { internal: true }), B([11], { internal: true })], []],
    ['New Tab shares a process', [A([10, 12]), B([10], { internal: true })], [12]],
    ['extension processes', [A([10, 20], { protectedPids: [20] }), B([21], { protectedPids: [21] })], [10]],
    ['a process one tab calls protected', [A([10, 11]), B([], { protectedPids: [11] })], [10]],
    ['waking up', [{ state: 'waking', private: false, pids: [10] }], []],
    ['a waking tab shares it', [A([10, 11]), { state: 'waking', private: false, pids: [10] }], [11]],
    ['any other state is awake', [{ state: 'odd', private: false, pids: [10] }], []],
    ['a playing tab', [A([10], { mediaBusy: true }), A([11])], [11]],
    ['a sleeping tab shares a playing tab\'s process', [A([10, 11]), A([11, 12], { mediaBusy: true })], [10]],
    ['two sleeping tabs share a process', [A([10, 11]), A([11, 12])], [10, 11, 12]],
    ['unknown frames of a sleeping tab', [A(null), A([10])], []],
    ['unknown frames of an awake tab', [A([10]), B(null)], []],
    ['unknown frames of a private tab', [A([10]), B(null, { private: true })], []],
    ['a pid that is none', [A([10, 0])], []],
    ['a pid that is no number', [A([10]), B(['11'])], []],
    ['init', [A([1, 10])], []],
    ['no tabs', [], []],
  ]) check(name, swappablePids(tabs), expected);
  const many = Array.from({ length: 700 }, (_, i) => i + 10);
  check('at most 512', swappablePids([A(many)]), many.slice(0, 512));
});

await group('ordinary web processes', () => {
  const { isWebProcess } = makeHost().api;
  for (const type of ['web', 'webIsolated=https://a.example', 'webIsolated=https://a.example^userContextId=2',
    'webCOOP+COEP=https://a.example']) check(type, isWebProcess(type), true);
  for (const type of ['extension', 'privilegedabout', 'privilegedmozilla', 'file', 'prealloc', 'inference',
    'webServiceWorker=https://a.example', 'website', 'webIsolated', '', null, undefined])
    check(String(type), isWebProcess(type), false);
});

// ---- What the host reads from its tabs ------------------------------------------------

await group('tabs, frames, windows', () => {
  const host = started();
  const first = host.display(), second = host.display(), webApp = host.display();
  const asleep = addTab(host, first, [[10], [11]], { frozen: true });
  check('frames of a sleeping tab', host.api.swappable(), { pids: [10, 11] });
  const awake = addTab(host, second, [[12], [11]]);
  check('an awake tab of another window', host.api.swappable(), { pids: [10] });
  removeTab(host, awake);
  const app = addTab(host, webApp, [[10]]);
  webApp.activeTabId = app.id;
  check('an awake web app window', host.api.swappable(), { pids: [11] });
  removeTab(host, app);
  const popup = host.open(browserWith([[11]]));
  check('a browser that is no tab (popup, sidebar, print)', host.api.swappable(), { pids: [10] });
  host.close(popup);
  check('that browser is closed', host.api.swappable(), { pids: [10, 11] });

  for (const [name, change] of [
    ['waking', { lifecycleResume: {} }], ['a lifecycle step under way', { lifecycleBusy: true }],
    ['being restored', { lifecycleWake: {} }], ['presented', { presented: true }],
    ['crashed', { crashed: true }], ['recovering', { recovering: true }], ['moving', { moving: true }],
    ['closing', { closing: true }], ['other documents than the frozen ones', { lifecycleSignature: '1:2' }]]) {
    const before = { ...asleep };
    Object.assign(asleep, change);
    check(name, host.api.swappable(), { pids: [] });
    for (const key of Object.keys(change)) if (!(key in before)) delete asleep[key];
    Object.assign(asleep, before);
  }
  first.activeTabId = asleep.id;
  asleep.presented = undefined;
  check('the active tab', host.api.swappable(), { pids: [] });
  first.activeTabId = null;
  first.tiling = new Map([[asleep.id, {}]]);
  check('a tab on screen in split view', host.api.swappable(), { pids: [] });
  first.tiling = null;
  check('unchanged again', host.api.swappable(), { pids: [10, 11] });

  const slept = addTab(host, second, [[13]]);
  slept.lifecycleDiscarded = true;
  slept.browser.browsingContext = null;
  check('a tab in full sleep has no process', host.api.swappable(), { pids: [10, 11] });
  slept.lifecycleWake = {};
  check('waking from full sleep, no page yet: unknown', host.api.swappable(), { pids: [] });
  removeTab(host, slept);

  const loading = addTab(host, second, [[13], [14]]);
  loading.browser.frames[1].currentWindowGlobal = null;
  check('a frame without a document: unknown', host.api.swappable(), { pids: [] });
  loading.crashed = true;
  check('a crashed tab hides nothing', host.api.swappable(), { pids: [10, 11] });
  removeTab(host, loading);
  const parentProcess = addTab(host, second, [[-1, null]]);
  check('a page of the host process itself', host.api.swappable(), { pids: [10, 11] });
  parentProcess.browser.frames[0].currentWindowGlobal.domProcess = null;
  check('a page of a dead process: unknown', host.api.swappable(), { pids: [] });
  removeTab(host, parentProcess);
  asleep.browser.browsingContext.getAllBrowsingContextsInSubtree = () => { throw Error('gone'); };
  check('a Gecko error: unknown', host.api.swappable(), { pids: [] });
});

await group('private, New Tab and extension pages', () => {
  const host = started();
  const normal = host.display(), secret = host.display({ private: true });
  addTab(host, normal, [[10], [20, 'extension'], [21, 'privilegedabout']], { frozen: true });
  check('only ordinary web processes', host.api.swappable(), { pids: [10] });
  const hidden = addTab(host, secret, [[10], [15]], { frozen: true });
  check('a private window protects and gives nothing', host.api.swappable(), { pids: [] });
  removeTab(host, hidden);
  const mode = addTab(host, normal, [[16]], { frozen: true });
  mode.browser.browsingContext.usePrivateBrowsing = true;
  check('private by its context', host.api.swappable(), { pids: [10] });
  removeTab(host, mode);
  addTab(host, normal, [[10, 'web']], {}, { scheme: 'about' });
  check('New Tab protects its process', host.api.swappable(), { pids: [] });
});

await group('playing and call tabs', () => {
  const host = started();
  const display = host.display();
  const other = addTab(host, display, [[10], [11]], { frozen: true });
  const busy = addTab(host, display, [[11], [12]], { frozen: true });
  const top = busy.browser.browsingContext;
  const quiet = { pids: [10, 11, 12] }, kept = { pids: [10] };
  check('nothing plays', host.api.swappable(), quiet);
  top.mediaController.isPlaying = true;
  check('playing', host.api.swappable(), kept);
  top.mediaController.isPlaying = false;
  top.mediaController.isAudible = true;
  check('audible', host.api.swappable(), kept);
  top.mediaController.isAudible = false;
  check('silent again', host.api.swappable(), quiet);

  // Players that Gecko's media controller says nothing about (muted).
  const page = actorsIn(top), embedded = actorsIn(busy.browser.frames[1]);
  const video = page.add(), inFrame = embedded.add();
  check('players that never ran', host.api.swappable(), quiet);
  video.play();
  check('a video that still waits for data', host.api.swappable(), kept);
  video.fire('playing');
  check('a muted playing video', host.api.swappable(), kept);
  video.pause();
  check('the same video paused half-way', host.api.swappable(), quiet);
  video.play();
  check('the same video playing again', host.api.swappable(), kept);
  video.load();
  check('the video was replaced', host.api.swappable(), quiet);
  inFrame.play();
  check('a muted playing video in a cross-site frame', host.api.swappable(), kept);
  page.add(video);
  video.play();
  inFrame.pause();
  check('one of two players paused', host.api.swappable(), kept);
  video.pause();
  check('both paused', host.api.swappable(), quiet);
  const running = new Player();
  running.paused = false;
  page.add(running);
  check('a player that runs when it is found', host.api.swappable(), kept);
  page.parent.didDestroy();
  check('its document is gone', host.api.swappable(), quiet);

  // A paused video whose process also runs a playing tab's page.
  const paused = actorsIn(other.browser.browsingContext).add(), shared = actorsIn(busy.browser.frames[0]).add();
  paused.play();
  paused.pause();
  shared.play();
  check('a paused video shares a process with a playing tab', host.api.swappable(), kept);
  shared.pause();
  check('that tab paused too', host.api.swappable(), quiet);
  paused.play();
  check('the first one plays', host.api.swappable(), { pids: [12] });
  paused.pause();
  embedded.parent.receiveMessage({ name: 'TabPlaying:State', data: {} });
  check('an unclear report counts as playing', host.api.swappable(), kept);
  embedded.parent.receiveMessage({ name: 'TabPlaying:State', data: { playing: false } });

  // The tab archive's answer (paused part-way counts) decides nothing here.
  DaliNiraTabUse.update({ manager: top.currentWindowGlobal }, true, false);
  check('mediaInUse alone', [DaliNiraTabUse.of(busy).mediaInUse, host.api.swappable()], [true, quiet]);
  check('the state report has no new field', Object.keys(DaliNiraTabUse.of(busy)).sort(), ['dialogOpen', 'mediaInUse']);

  // Web Audio, or a player that is not in the page.
  const frame = busy.browser.frames[1].currentWindowGlobal;
  frame.actors.AudioPlayback = { _hasAudioPlayback: true };
  check('sound without a player, in a frame', host.api.swappable(), kept);
  frame.actors.AudioPlayback._hasAudioPlayback = false;
  check('that sound stopped', host.api.swappable(), quiet);
  frame.actors.AudioPlayback = {};
  check('Gecko renamed the field: unknown', host.api.swappable(), { pids: [] });
  delete frame.actors.AudioPlayback;
  check('a tab that never made a sound', host.api.swappable(), quiet);

  top.currentWindowGlobal.hasActivePeerConnections = () => true;
  check('a call: an open peer connection', host.api.swappable(), kept);
  top.currentWindowGlobal.hasActivePeerConnections = () => { throw Error('gone'); };
  check('an unreadable answer: unknown', host.api.swappable(), { pids: [] });
  top.currentWindowGlobal.hasActivePeerConnections = () => false;

  host.api.noteCapture({ tabId: busy.id, microphone: true, camera: false });
  check('a live microphone', host.api.swappable(), kept);
  host.api.noteCapture({ tabId: busy.id, microphone: false, camera: true });
  check('a live camera', host.api.swappable(), kept);
  host.api.noteCapture({ tabId: busy.id, microphone: false, camera: false });
  check('the capture ended', host.api.swappable(), quiet);
  host.api.noteCapture({ tabId: other.id, microphone: true, camera: false });
  check('the other tab captures', host.api.swappable(), { pids: [12] });
});

// ---- Documents that no tab shows ------------------------------------------------------

await group('pages kept for "back", hidden pages', () => {
  const host = started();
  const display = host.display();
  // T1 went a.example -> b.example; a.example is kept in process 10, where the
  // sleeping T2 shows a.example.
  const t1 = addTab(host, display, [[10]]), t2 = addTab(host, display, [[10], [11]], { frozen: true });
  const kept = host.navigate(t1, [[20]]);
  check('an awake tab\'s kept page', host.api.swappable(), { pids: [11] });
  host.close(kept);
  check('Gecko dropped the kept page', host.api.swappable(), { pids: [10, 11] });

  // The sleeping tab's own kept pages, in its process and in another one.
  const own = host.navigate(t2, [[10], [11]]);
  check('a sleeping tab\'s own kept page, same process', host.api.swappable(), { pids: [10, 11] });
  const own2 = host.navigate(t2, [[12]]);
  check('its kept pages in other processes', host.api.swappable(), { pids: [12, 10, 11] });
  t2.lifecycleFrozen = false;
  check('it woke: they protect', host.api.swappable(), { pids: [] });
  t2.lifecycleFrozen = true;
  t2.browser.browsingContext.mediaController.isPlaying = true;
  check('it plays: they protect', host.api.swappable(), { pids: [] });
  t2.browser.browsingContext.mediaController.isPlaying = false;

  // Navigations between two answers: seen at once, nothing is remembered.
  const t3 = addTab(host, display, [[12]]);
  check('another awake tab', host.api.swappable(), { pids: [10, 11] });
  host.navigate(t3, [[21]]);
  check('it left, its page is kept', host.api.swappable(), { pids: [10, 11] });
  const secret = addTab(host, host.display({ private: true }), [[11]], { frozen: true });
  host.navigate(secret, [[22]]);
  check('a sleeping private tab\'s kept page', host.api.swappable(), { pids: [10] });
  host.close(own);
  host.close(own2);
  check('kept pages of the sleeping tab dropped', host.api.swappable(), { pids: [] });

  // A tab that was closed or fell into full sleep while its page lingers.
  const t4 = addTab(host, display, [[30]], { frozen: true }), t5 = addTab(host, display, [[30]]);
  host.tabs.delete(t5.id);
  check('documents of a tab that is gone', host.api.swappable(), { pids: [] });
  host.close(t5.browser);
  check('and once they are gone', host.api.swappable(), { pids: [30] });
  // about:blank kept in the plain "web" process, which the next New Tab uses.
  const t6 = addTab(host, display, [[31, 'web']], { frozen: true });
  const blank = host.navigate(t6, [[32]]);
  check('a sleeping tab\'s kept page in the plain web process', host.api.swappable(), { pids: [30, 32] });
  host.close(blank);
  removeTab(host, t6);
  // An extension's hidden background page (own process) with a web frame.
  const background = host.open(browserWith([[40, 'extension'], [30]]));
  check('a web frame in a hidden extension page', host.api.swappable(), { pids: [] });
  host.close(background);
  const lost = host.open(browserWith([[30]]));
  lost.frames[0].currentWindowGlobal.browsingContext = null;
  check('a document that cannot be attributed', host.api.swappable(), { pids: [] });
  host.close(lost);
  host.open(browserWith([[-1, null], [0]]));
  check('documents without a page process', host.api.swappable(), { pids: [30] });
  host.notify('window-global-created', t4.browser.frames[0].currentWindowGlobal, null);
  host.close(t4.browser);
  check('a sleeping tab whose document is not on the list', host.api.swappable(), { pids: [] });
});

await group('processes from before the welcome', () => {
  const host = makeHost();
  const process = (childID, osPid, remoteType) => ({ childID, osPid, remoteType });
  // The fake documents' child id is their pid. Process 12 has no pid yet.
  host.processes.push(process(10, 10, 'webIsolated=https://a.example'), process(11, 11, 'prealloc'),
    process(12, 0, 'webIsolated=https://b.example'));
  host.context.lifecycle.negotiate(ON);
  host.api.negotiate(ON);
  addTab(host, host.display(), [[10], [11], [12]], { frozen: true });
  check('only the preallocated one is known to be empty', host.api.swappable(), { pids: [11] });
  host.notify('ipc:content-initializing', { childID: 12, osPid: 12, QueryInterface() { return this; } }, '12');
  check('one that got its pid after the welcome', host.api.swappable(), { pids: [11] });
  host.notify('ipc:content-shutdown', {}, '10');
  check('that process ended, its pid is used again', host.api.swappable(), { pids: [10, 11] });
  host.notify('ipc:content-shutdown', {}, '12');
  check('the late one ended too', host.api.swappable(), { pids: [10, 11, 12] });
});

// ---- Births and deaths ---------------------------------------------------------------

await group('process events', () => {
  const process = (childID, osPid) => ({ childID, osPid, QueryInterface(iface) {
    if (iface !== 'nsIDOMProcessParent') throw Error('unexpected interface');
    return this;
  } });
  const off = makeHost();
  off.processes.push(process(1, 5001));
  off.api.negotiate(['lifecycle-freeze-v1']);
  off.api.negotiate(undefined);
  off.api.noteCapture({ tabId: 'x', microphone: true, camera: false });
  check('feature off: no observer, no actor', [off.observers.length, off.actors.length], [0, 0]);
  check('feature off: nothing sent', off.sent, []);
  let refused = '';
  try { off.api.swappable(); } catch (e) { refused = e.message; }
  check('feature off: no answer', refused, 'unknown-command');

  const host = makeHost();
  host.processes.push(process(1, 5001), process(2, 5002));
  check('nothing before the welcome', [host.observers.length, host.sent.length], [0, 0]);
  host.api.negotiate(ON);
  host.api.negotiate(ON);
  check('one observer per topic', host.observers.map(([topic]) => topic).sort(),
    ['ipc:content-initializing', 'ipc:content-shutdown', 'window-global-created', 'window-global-destroyed']);
  check('the playing actor, once, for every frame and address',
    host.actors.map(([name, o]) => [name, o.allFrames, o.matches ?? null, Object.keys(o.child.events)]),
    [['DaliNiraTabPlaying', true, null, ['UAWidgetSetupOrChange']]]);
  check('processes born before the welcome, never the host itself', host.sent,
    [['content-process', { pid: 5001 }], ['content-process', { pid: 5002 }]]);
  host.sent.length = 0;
  host.notify('ipc:content-initializing', process(3, 5003), '3');
  host.notify('ipc:content-initializing', process(3, 5003), '3');
  check('a birth, once', host.sent, [['content-process', { pid: 5003 }]]);
  host.sent.length = 0;
  // The shutdown notice carries the child id only, never the pid.
  host.notify('ipc:content-shutdown', { QueryInterface() { throw Error('no process'); } }, '2');
  host.notify('ipc:content-shutdown', {}, '2');
  host.notify('ipc:content-shutdown', {}, '99');
  check('a death, by its child id, once', host.sent, [['content-process-gone', { pid: 5002 }]]);
  host.sent.length = 0;
  host.notify('ipc:content-initializing', process(4, 5002), '4');
  check('a pid used again', host.sent, [['content-process', { pid: 5002 }]]);
  host.sent.length = 0;
  for (const pid of [0, -1, 1]) host.notify('ipc:content-initializing', process(50 + pid, pid), String(50 + pid));
  check('no process id', host.sent, []);
});

// ---- Wiring ----------------------------------------------------------------------

await group('Tor never offers it', () => {
  const tor = makeHost({ tor: true });
  check('not offered', [...tor.api.offered], []);
  tor.api.negotiate(ON);
  check('nor accepted', [tor.api.enabled, tor.observers.length, tor.actors.length, tor.sent.length], [false, 0, 0, 0]);
  check('a normal host offers it', [...makeHost().api.offered], ['page-swap-v1']);
});

// The production ipc.js, tabs.js, lifecycle.js and page-swap.js, from the
// bytes on the socket to the bytes of the answer. Other modules are off.
async function connect(features) {
  const written = [], incoming = [], off = () => new Proxy({}, { get: (_, key) => key === 'negotiate' ? () => {} : undefined });
  let ready = null, commandSequence = 0, received = 0;
  const service = {
    getService: () => ({ createUnixDomainTransport: () => ({
      openOutputStream: () => ({ QueryInterface() { return this; }, write(bytes, n) { written.push(bytes); return n; } }),
      openInputStream: () => ({ QueryInterface() { return this; }, available: () => incoming.length,
        asyncWait: callback => { ready = callback; } }),
    }) }),
    createInstance: () => ({ initWithPath() {}, setInputStream() {}, readByteArray: n => incoming.splice(0, n) }),
  };
  const context = vm.createContext({
    TextEncoder, TextDecoder, setTimeout, clearTimeout, dump() {},
    Cc: new Proxy({}, { get: () => service }), Ci: {}, Cr: {},
    IOUtils: { readUTF8: async () => 'a'.repeat(64), remove: async () => {} },
    ChromeUtils: { importESModule: path => path.endsWith('/DaliNiraTabUse.sys.mjs') ? { DaliNiraTabUse } : {},
      registerWindowActor() {}, getAllDOMProcesses: () => [{ childID: 0, osPid: 4000 }, { childID: 7, osPid: 10, remoteType: 'prealloc' }] },
    Services: { uuid: { generateUUID: () => '{0123456789abcdef0123456789abcdef}' }, env: { get: () => '' }, appinfo: { processID: 1 },
      tm: {}, prefs: { getBoolPref: (_, fallback) => fallback }, obs: { addObserver() {} } },
    ...Object.fromEntries(['NewTab', 'Core', 'Network', 'Privacy', 'ContextMenu', 'WebApp', 'Fullscreen', 'PageOperations', 'PageTools',
      'Login', 'LoginCapture', 'Drm', 'MediaControl', 'Displays', 'Keys', 'Extensions'].map(name => ['Dng' + name, off()])),
  });
  vm.runInContext(['tabs.js', 'ipc.js', 'lifecycle.js', 'page-swap.js'].map(source).join('\n') +
    '\nglobalThis.ipc = DngIpc; globalThis.onCommand = msg => DngTabs.command(msg);', context);
  const answers = () => {
    const bytes = Buffer.from(written.join(''), 'latin1'), found = [];
    for (let at = 0; at < bytes.length; at += 4 + bytes.readUInt32BE(at))
      found.push(JSON.parse(bytes.subarray(at + 4, at + 4 + bytes.readUInt32BE(at)).toString()));
    const fresh = found.slice(received);
    received = found.length;
    return fresh;
  };
  const say = async message => {
    const body = Buffer.from(JSON.stringify(message)), size = Buffer.alloc(4);
    size.writeUInt32BE(body.length);
    incoming.push(...size, ...body);
    ready.onInputStreamReady();
    await new Promise(resolve => setTimeout(resolve, 5));  // tabs.js queues a command for the next turn
    return answers();
  };
  await context.ipc.start('/socket', '/token', { onWelcome() {}, onCommand: context.onCommand, onClose: reason => { throw Error(reason); } });
  const [hello] = answers();
  const sessionId = hello.sessionId;
  const welcomed = await say({ type: 'welcome', protocol: 3, sessionId, windowTag: 'b'.repeat(32), features });
  return { hello, welcomed, command: (type, fields = {}) =>
    say({ type, protocol: 3, sessionId, commandSequence: ++commandSequence, requestId: 'r' + commandSequence, ...fields }) };
}
await group('the real command path', async () => {
  const brief = messages => messages.map(({ type, command, requestId, data, code, pid }) => ({ type, command, requestId, data, code, pid }));
  const on = await connect(ON);
  check('offered in the hello', on.hello.features.includes('page-swap-v1'), true);
  check('reported after the welcome', brief(on.welcomed), [{ type: 'content-process', pid: 10 }]);
  check('answered', brief(await on.command('swappable_processes')),
    [{ type: 'ack', command: 'swappable_processes', requestId: 'r1', data: { pids: [] } }]);
  check('no fields allowed', brief(await on.command('swappable_processes', { tabId: 'x' })),
    [{ type: 'error', command: 'swappable_processes', requestId: 'r2', code: 'invalid-argument' }]);
  const without = await connect(['lifecycle-freeze-v1']);
  check('not asked for: nothing reported', without.welcomed, []);
  check('not asked for: no such command', brief(await without.command('swappable_processes')),
    [{ type: 'error', command: 'swappable_processes', requestId: 'r1', code: 'unknown-command' }]);
});

await group('host wiring', () => {
  const has = (name, file, pattern) => check(name, pattern.test(source(file)), true);
  has('host.xhtml loads the script', 'host.xhtml', /chrome:\/\/dng\/content\/page-swap\.js/);
  has('hello offers it', 'ipc.js', /\.\.\.DngPageSwap\.offered/);
  has('the welcome negotiates it', 'ipc.js', /DngPageSwap\.negotiate\(msg\.features\)/);
  has('the command is known', 'ipc.js', /const COMMANDS = new Set\([^;]*"swappable_processes"/);
  has('the capture state is followed', 'ipc.js', /type === "media-capture"\) DngPageSwap\.noteCapture\(data\)/);
  has('the command exists only with the feature, without fields', 'tabs.js',
    /DngPageSwap\.enabled \? \{ swappable_processes: \[\] \} : \{\}/);
  has('the command answers', 'tabs.js', /msg\.type === "swappable_processes"\) \{ response\.data = DngPageSwap\.swappable\(\);/);
  // core.js reports every change of a tab's microphone and camera state so.
  has('core.js sends the capture state', 'core.js',
    /report\("media-capture", \{ tabId: t\.id, microphone: after\.microphone, camera: after\.camera \}\)/);
});

if (failures) {
  console.error(`${failures} page swap check(s) failed`);
  process.exitCode = 1;
} else {
  console.log('=== PAGE SWAP TESTS PASSED ===');
}
