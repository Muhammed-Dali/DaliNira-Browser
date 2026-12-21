// Containers step 1: a host tab keeps its container (userContextId) for
// life. Pure rule (DaliNiraContainers.sys.mjs) plus a source scan of the
// chrome scripts: every place that (re)creates a tab's <browser> passes the
// tab's container, so a woken, recovered or created tab never lands in
// another container. Does not run Gecko.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';

const content = new URL('../../resources/gecko-host/chrome/content/', import.meta.url);
const {CONTAINERS_FEATURE, isValidUserContextId} =
  await import(new URL('DaliNiraContainers.sys.mjs', content));

assert.equal(CONTAINERS_FEATURE, 'containers-v1');
for (const ok of [0, 1, 2, 65535]) assert.equal(isValidUserContextId(ok), true, String(ok));
for (const bad of [-1, 1.5, 65536, '2', true, null, undefined, NaN, Infinity, {}, []])
  assert.equal(isValidUserContextId(bad), false, String(bad));
console.log('PASS: container id rule');

// The argument text of a call that starts at `open` (index of '(').
function argumentsAt(source, open) {
  let depth = 0;
  for (let i = open; i < source.length; i++) {
    if (source[i] === '(') depth++;
    else if (source[i] === ')' && --depth === 0) return source.slice(open + 1, i);
  }
  throw new Error('unbalanced call');
}
let calls = 0;
for (const file of ['host.js', 'lifecycle.js', 'tabs.js']) {
  const source = readFileSync(new URL(file, content), 'utf8');
  for (const match of source.matchAll(/createBrowser\(/g)) {
    if (source.slice(Math.max(0, match.index - 9), match.index) === 'function ') continue;
    calls++;
    const line = source.slice(0, match.index).split('\n').length;
    assert.match(argumentsAt(source, match.index + 'createBrowser'.length), /userContextId/,
      `${file}:${line} creates a tab browser without its container`);
  }
}
assert.ok(calls >= 3, 'expected the create, wake and recover call sites');
console.log(`PASS: all ${calls} tab browser creations carry the tab's container`);

const tabs = readFileSync(new URL('tabs.js', content), 'utf8');
const schema = tabs.match(/create_tab:\s*\[[^\]]*\]/);
assert.ok(schema && /userContextId/.test(schema[0]), 'create_tab schema has no userContextId');
const summary = tabs.slice(tabs.indexOf('function summary('), tabs.indexOf('function list('));
assert.match(summary, /userContextId/, 'tab summaries do not report the container');
const ipc = readFileSync(new URL('ipc.js', content), 'utf8');
assert.match(ipc, /DngTabs\.containersFeature/, 'host hello does not offer containers-v1');
assert.match(ipc, /DngTabs\.negotiate\(msg\.features\)/, 'containers-v1 is never negotiated');
console.log('PASS: create_tab, summaries and negotiation carry the container');

// Containers step 2: the host's container list is Gecko's own
// ContextualIdentityService. A fake with Firefox's defaults (public 1..4
// named by l10nId, private 5) stands in for it.
const C = await import(new URL('DaliNiraContainers.sys.mjs', content));
function fakeIdentityService() {
  const ids = [
    {userContextId: 1, public: true, icon: 'fingerprint', color: 'blue', l10nId: 'user-context-personal'},
    {userContextId: 2, public: true, icon: 'briefcase', color: 'orange', l10nId: 'user-context-work'},
    {userContextId: 3, public: true, icon: 'dollar', color: 'green', l10nId: 'user-context-banking'},
    {userContextId: 4, public: true, icon: 'cart', color: 'pink', l10nId: 'user-context-shopping'},
    {userContextId: 5, public: false, icon: '', color: '', name: 'userContextIdInternal.thumbnail'}];
  let last = 5;
  return {
    removed: [],
    getPublicIdentities() { return ids.filter(i => i.public).map(i => ({...i})); },
    getPublicIdentityFromId(id) { return ids.find(i => i.public && i.userContextId === id) || null; },
    create(name, icon, color) { const i = {userContextId: ++last, public: true, name, icon, color}; ids.push(i); return {...i}; },
    update(id, name, icon, color) {
      const i = ids.find(x => x.public && x.userContextId === id);
      if (!i) return false;
      Object.assign(i, {name, icon, color}); delete i.l10nId; return true;
    },
    remove(id) {
      const n = ids.findIndex(x => x.public && x.userContextId === id);
      if (n < 0) return false;
      ids.splice(n, 1); this.removed.push(id); return true;
    },
  };
}
const prefStore = new Map();
const prefs = {
  getBoolPref: (name, fallback) => prefStore.has(name) ? prefStore.get(name) : fallback,
  setBoolPref: (name, value) => prefStore.set(name, value),
};
assert.deepEqual(C.COLORS, ['blue', 'turquoise', 'green', 'yellow', 'orange', 'red', 'pink', 'purple', 'toolbar']);
assert.deepEqual(C.ICONS, ['fingerprint', 'briefcase', 'dollar', 'cart', 'vacation', 'gift', 'food', 'fruit',
                           'pet', 'tree', 'chill', 'circle', 'fence']);
assert.equal(C.MAX_NAME, 64);
assert.equal(C.validContainerFields({name: ' İş ', color: 'orange', icon: 'briefcase'}), true);
for (const bad of [{name: '', color: 'blue', icon: 'circle'}, {name: '   ', color: 'blue', icon: 'circle'},
                   {name: 'x'.repeat(65), color: 'blue', icon: 'circle'}, {name: 'a', color: '#fff', icon: 'circle'},
                   {name: 'a', color: 'blue', icon: 'x'}, {name: 'a', color: 'blue', icon: 'circle', extra: 1},
                   {name: 7, color: 'blue', icon: 'circle'}, null, 'a'])
  assert.equal(C.validContainerFields(bad), false, JSON.stringify(bad));
const cis = fakeIdentityService();
const defaults = [{name: 'Kişisel', color: 'blue', icon: 'fingerprint'}, {name: 'İş', color: 'orange', icon: 'briefcase'}];
assert.equal(C.ensureDefaults(cis, prefs, defaults), true);
assert.deepEqual(C.publicContainers(cis), [
  {userContextId: 1, name: 'Kişisel', color: 'blue', icon: 'fingerprint'},
  {userContextId: 2, name: 'İş', color: 'orange', icon: 'briefcase'}]);
assert.deepEqual(cis.removed, [3, 4]);
assert.equal(C.ensureDefaults(cis, prefs, defaults), false, 'defaults are applied once per profile');
cis.update(1, 'Ev', 'fingerprint', 'green');
assert.equal(C.ensureDefaults(cis, prefs, defaults), false);
assert.equal(C.publicContainers(cis)[0].name, 'Ev', 'a rename survives restarts');
const freshPrefs = {getBoolPref: (n, f) => f, setBoolPref() { throw new Error('must not mark'); }};
assert.equal(C.ensureDefaults(fakeIdentityService(), freshPrefs, [{name: '', color: 'blue', icon: 'circle'}, defaults[1]]), false,
  'invalid default names change nothing');
// Identities made elsewhere (extensions, newer Firefox names) are reported in
// this host's nine colors and thirteen icons.
const other = cis.create('Oyun', 'unknown-icon', 'cyan');
cis.create('Gri', 'circle', 'gray');
cis.create('Mor', 'circle', 'violet');
const listed = C.publicContainers(cis);
assert.deepEqual(listed.find(c => c.userContextId === other.userContextId),
  {userContextId: other.userContextId, name: 'Oyun', color: 'turquoise', icon: 'circle'});
assert.deepEqual(listed.slice(-2).map(c => c.color), ['toolbar', 'purple']);
assert.deepEqual(C.publicContainers(fakeIdentityService()).map(c => c.name), ['Personal', 'Work', 'Banking', 'Shopping'],
  'Firefox l10n defaults get readable names before the reshape');
assert.equal(C.isPublicContainer(cis, 2), true);
for (const id of [0, 3, 5, 99, -1, 1.5, '2']) assert.equal(C.isPublicContainer(cis, id), false, String(id));
console.log('PASS: container list, defaults once per profile, fields');

const requests = tabs.match(/containersEnabled \? \{ ?containers_sync:[^}]*\}/);
assert.ok(requests, 'the container requests are not gated on containers-v1');
for (const [type, fields] of [['containers_sync', '"defaults"'], ['container_create', '"name", "color", "icon"'],
                              ['container_update', '"userContextId", "name", "color", "icon"'], ['container_remove', '"userContextId"']])
  assert.ok(requests[0].includes(`${type}: [${fields}]`), `${type} schema`);
const createStart = tabs.indexOf('function create(');
const create = tabs.slice(createStart, tabs.indexOf('\n  }\n', createStart));
assert.match(create, /isPublicContainer/, 'create_tab opens an unknown container id as container 0');
assert.match(tabs, /"containers-changed"/, 'container changes are not forwarded');
assert.match(tabs, /contextual-identity-(created|updated|deleted)/, 'identity observer missing');
assert.match(tabs, /container-in-use/, 'a container with open tabs can be removed');
const hostPrefs = readFileSync(new URL('../../defaults/preferences/dng-host.js', content), 'utf8');
assert.match(hostPrefs, /pref\("privacy\.userContext\.enabled", true\);/);
const privacy = readFileSync(new URL('privacy.js', content), 'utf8');
assert.match(privacy, /deleteDataFromSite\(domain, \{\}, /, 'site data clearing must cover every container');
// The New Tab accepts its page only for the principal it expects: in a
// container tab that principal carries the tab's userContextId (else the
// page never initializes and stays blank).
const newtab = readFileSync(new URL('newtab.js', content), 'utf8');
assert.match(newtab, /createContentPrincipal\(Services\.io\.newURI\(URI\),\{privateBrowsingId:priv\?1:0,userContextId:tab\.userContextId\|\|0\}\)/,
             'the New Tab principal check must include the tab container');
// ipc.js answers any type outside its COMMANDS allowlist with unknown-command
// before tabs.js sees it (the fake host has no such list).
const commands = new Set([...ipc.match(/const COMMANDS = new Set\(\[([\s\S]*?)\]\)/)[1].matchAll(/"([a-z_]+)"/g)].map(m => m[1]));
for (const type of ['containers_sync', 'container_create', 'container_update', 'container_remove'])
  assert.ok(commands.has(type), `ipc.js COMMANDS must allow ${type}`);
console.log('PASS: container requests, create fallback, change events, clear-all-containers');
