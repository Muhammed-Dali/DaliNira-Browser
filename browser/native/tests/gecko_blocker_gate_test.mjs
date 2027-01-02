// Web pages wait for the ad blocker at start-up: the decision
// (DaliNiraBlockerGate.sys.mjs) and how the host applies it. Does not run Gecko.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';

const content = new URL('../../resources/gecko-host/chrome/content/', import.meta.url);
const {BlockerGate, isPreparingIcon, FIRST_LIMIT_MS, LIMIT_MS, MESSAGE_AFTER_MS} =
  await import(new URL('DaliNiraBlockerGate.sys.mjs', content));
const read = name => readFileSync(new URL(name, content), 'utf8');

const LOADING = {16: 'moz-extension://x/img/icon_16-loading.png'};
const READY = {16: 'moz-extension://x/img/icon_16.png'};
function make({required = true, firstUse = false} = {}) {
  const w = {time: 0, timers: new Map(), reasons: [], released: []};
  let next = 0;
  w.gate = new BlockerGate({now: () => w.time, schedule: (fn, ms) => (w.timers.set(++next, {fn, at: w.time + ms}), next),
    cancel: id => w.timers.delete(id), changed: reason => w.reasons.push(reason)}, {required, firstUse});
  w.pass = ms => {
    w.time += ms;
    for (const [id, t] of [...w.timers]) if (t.at <= w.time) { w.timers.delete(id); t.fn(); }
  };
  w.hold = (tab, name) => w.gate.hold(tab, () => w.released.push(name));
  return w;
}

assert.equal(isPreparingIcon(LOADING), true);
assert.equal(isPreparingIcon(READY), false);
assert.equal(isPreparingIcon(null), false);

{ // Held until the icon turned from "loading" to normal; each page goes once.
  const w = make(), a = {}, b = {};
  assert.equal(w.hold(a, 'a'), true);
  assert.equal(w.hold(b, 'b'), true);
  w.gate.iconChanged(READY);  // the manifest's icon, before the blocker runs
  assert.deepEqual(w.released, []);
  w.gate.iconChanged(LOADING);
  assert.deepEqual(w.released, []);
  w.gate.iconChanged(READY);
  assert.deepEqual(w.released, ['a', 'b']);
  assert.equal(w.gate.state, 'open');
  assert.equal(w.timers.size, 0);
  w.gate.absent(); w.pass(LIMIT_MS); w.gate.iconChanged(LOADING);
  assert.deepEqual([w.released, w.reasons], [['a', 'b'], ['ready']]);
  assert.equal(w.hold(a, 'later'), false);
}
{ // The message comes only for a long wait, for that tab.
  const w = make(), a = {}, b = {};
  w.hold(a, 'a');
  w.pass(MESSAGE_AFTER_MS - 1);
  assert.equal(w.gate.showsMessage(a), false);
  w.hold(b, 'b');
  w.pass(1);
  assert.deepEqual([w.gate.showsMessage(a), w.gate.showsMessage(b)], [true, false]);
}
{ // "Open without waiting" opens that tab only, now and on its next address.
  const w = make(), a = {}, b = {};
  w.hold(a, 'a'); w.hold(b, 'b');
  assert.equal(w.gate.passes(a), false);
  w.gate.openWithoutWaiting(a);
  assert.deepEqual(w.released, ['a']);
  assert.deepEqual([w.gate.passes(a), w.gate.passes(b)], [true, false]);
  assert.equal(w.hold(a, 'a2'), false);
  assert.equal(w.gate.state, 'waiting');
}
{ // A blocker that never gets ready keeps pages only until the limit.
  for (const [firstUse, limit] of [[true, FIRST_LIMIT_MS], [false, LIMIT_MS]]) {
    const w = make({firstUse}), a = {};
    w.hold(a, 'a');
    w.pass(limit - 1);
    assert.deepEqual(w.released, []);
    w.pass(1);
    assert.deepEqual([w.released, w.reasons, w.gate.state], [['a'], ['late'], 'late']);
    assert.equal(w.gate.passes({}), true);
    assert.equal(w.hold({}, 'b'), false);
    w.gate.iconChanged(LOADING); w.gate.iconChanged(READY);  // ready after all
    assert.deepEqual([w.gate.state, w.gate.passes({}), w.reasons], ['open', false, ['late', 'ready']]);
  }
}
{ // No blocker (turned off, removed, Tor): no wait.
  const w = make(), a = {};
  w.hold(a, 'a');
  w.gate.absent();
  assert.deepEqual([w.released, w.gate.state], [['a'], 'open']);
  const none = make({required: false});
  assert.equal(none.hold(a, 'a'), false);
  assert.equal(none.timers.size, 0);
  assert.equal(make().hold(null, 'no tab'), false);
}
{ // A cancelled request is let go (it ends), the others keep waiting.
  const w = make(), a = {}, b = {};
  w.hold(a, 'a'); w.hold(b, 'b');
  w.gate.sweep(page => page.tab === a);
  assert.deepEqual([w.released, w.gate.pages.length], [['a'], 1]);
  const bad = make();
  bad.gate.hold(a, () => { throw new Error('gone'); });
  bad.hold(b, 'b');
  bad.gate.absent();
  assert.deepEqual(bad.released, ['b']);
}
console.log('PASS: pages wait for the blocker, with a limit and a way past');

// The host: only a tab's own page is held, before any extension sees it.
const wait = read('blocker-wait.js');
assert.match(wait, /externalContentPolicyType !== Ci\.nsIContentPolicy\.TYPE_DOCUMENT/);
assert.match(wait, /mode\(\) !== "tor"/);
assert.match(wait, /channel\.suspend\(\)/);
assert.doesNotMatch(wait.replace('animation.cancel()', ''), /\.cancel\(|loadURI|reload\(/);  // never a second load
// The ring's endless animation ends with its cover: left running, it kept the
// whole window drawing at every refresh.
assert.match(wait, /getAnimations\(\{ subtree: true \}\)\) animation\.cancel\(\);\s+cover\.surface\.remove\(\)/);
const scripts = read('host.xhtml');
assert.ok(scripts.indexOf('blocker-wait.js') > 0 && scripts.indexOf('blocker-wait.js') < scripts.indexOf('extensions.js'));
assert.match(read('extensions.js'), /getByID\(UBLOCK_ORIGIN_ID\)\?\.active\) DngBlockerWait\.gate\.absent\(\)/);
assert.match(read('extensions/parent/ext-browserAction.js'), /gate\?\.iconChanged\(this\.globals\.icon\)/);
for (const lang of ['tr', 'en', 'fr', 'ar']) {
  const texts = JSON.parse(readFileSync(new URL(`../../../i18n/translations/${lang}.json`, import.meta.url), 'utf8'));
  for (const [key, max] of [['title', 160], ['detail', 320], ['open', 80]]) {
    const value = texts['blocker_wait.' + key];
    assert.ok(value && value.length <= max, lang + ' ' + key);
  }
}
console.log('PASS: the host holds only page requests and never loads twice');
