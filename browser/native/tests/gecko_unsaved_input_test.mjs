// What keeps a tab from automatic full sleep: text, files and choices the user
// left in the page, and nothing the page's own script did. Runs the production
// modules, with their registered events, on a small model of a document; no
// browser process, profile or network. Every failed case is counted.
import { readFileSync } from 'node:fs';
import vm from 'node:vm';

const read = path => readFileSync(new URL('../' + path, import.meta.url), 'utf8');
const content = '../resources/gecko-host/chrome/content/';
const shared = 'const checkUnsavedInput = ' + read('desktop_tabs/unsaved_input.js').trim() + ';\n';

globalThis.JSWindowActorChild = class {};
globalThis.Services = { env: { get: () => '' } };
const load = name => import('data:text/javascript,' + encodeURIComponent(shared +
  read(content + name).replace(/^import .*$/gm, '')));
const { DaliNiraPageChild } = await load('DaliNiraPageChild.sys.mjs');
const { DaliNiraTypedTextChild } = await load('DaliNiraTypedTextChild.sys.mjs');

// The host's side: the real registration and the real question.
const registered = {};
const host = vm.createContext({
  ChromeUtils: { registerWindowActor: (name, options) => { registered[name] = options; } },
  DngKeys: { testInput: false }, DngPageTools: { enabled: false },
  DngTabs: { tabForBrowser: browser => browser.tab, documentId: () => 'top' },
});
vm.runInContext(read(content + 'page-operations.js') + '\nglobalThis.operations = DngPageOperations;', host);
host.operations.install();
host.operations.negotiate(['page-operations-v1']);
const EVENTS = registered.DaliNiraTypedText.child.events;

// --- the document model: only what the modules read ---------------------
const matches = (el, selector) => selector.split(',').some(part => {
  const [, name, type] = /^\s*([a-z*]+)(?:\[type="?(\w+)"?\])?\s*$/.exec(part);
  return (name === '*' || el.localName === name) && (!type || el.type === type);
});
class Root {
  children = []; queries = 0;
  parentElement = null;
  append(...nodes) {
    for (const node of nodes) { node.parentNode = this; node.parentElement = this.nodeType === 1 ? this : null; this.children.push(node); }
    return nodes[0];
  }
  remove() { this.parentNode.children.splice(this.parentNode.children.indexOf(this), 1); this.parentNode = null; }
  *all() { for (const node of this.children) { yield node; yield* node.all(); } }
  querySelectorAll(selector) { ++this.queries; return [...this.all()].filter(el => matches(el, selector)); }
  getRootNode() { return this.parentNode ? this.parentNode.getRootNode() : this; }
  get isConnected() {
    const root = this.getRootNode();
    return root.nodeType === 9 || !!root.host?.isConnected;
  }
  get ownerDocument() {
    const root = this.getRootNode();
    return root.nodeType === 9 ? root : root.host?.ownerDocument || this.document;
  }
}
class El extends Root {
  nodeType = 1; type = ''; name = ''; id = ''; disabled = false; openOrClosedShadowRoot = null;
  constructor(localName, properties = {}) { super(); this.localName = localName; Object.assign(this, properties); }
  get tagName() { return this.localName.toUpperCase(); }
  get isContentEditable() { return !!this.editable || !!this.parentElement?.isContentEditable; }
  get textContent() { return (this.text || '') + this.children.map(c => c.textContent).join(''); }
  closest() { return null; }  // no code editor here
  getClientRects() { return [1]; }
  attachShadow() {
    this.openOrClosedShadowRoot = Object.assign(new Root(), { nodeType: 11, host: this });
    return this.openOrClosedShadowRoot;
  }
}
// "checked": the attribute, as in the page's HTML; script sets the property.
const check = (type, { checked = false, ...rest } = {}) =>
  new El('input', { type, value: 'on', checked, defaultChecked: checked, ...rest });
const text = (value = '', rest = {}) => new El('input', { type: 'text', value, defaultValue: value, ...rest });
class Select extends El {
  constructor(values, rest = {}) {
    super('select', { type: 'select-one', multiple: false, ...rest });
    this.options = values.map(value => ({ value, selected: false, defaultSelected: false }));
    if (!this.multiple && values.length) this.options[0].selected = true;
  }
  get selectedIndex() { return this.options.findIndex(o => o.selected); }
  set selectedIndex(index) { this.options.forEach((o, i) => { o.selected = i === index; }); }
  get selectedOptions() { return this.options.filter(o => o.selected); }
}

// A browsing context as one process sees it: one object for its whole life.
const views = new Map();
function seenFrom(process, context) {
  const known = views.get(context) || views.set(context, new Map()).get(context);
  if (!known.has(process)) known.set(process, new Proxy(context, { get(target, key) {
    if (key === 'top') return seenFrom(process, target.top);
    if (key === 'parent') return target.parent && seenFrom(process, target.parent);
    if (key === 'getAllBrowsingContextsInSubtree')
      return () => target.getAllBrowsingContextsInSubtree().map(c => seenFrom(process, c));
    const here = target.page.process === process;
    if (key === 'docShell') return here ? {} : null;
    if (key === 'window') return here ? target.page.window : { get document() { throw new Error('another process'); } };
    return target[key];
  } }));
  return known.get(process);
}
let documents = 0;
class Page {
  actors = new Map();
  constructor({ parent = null, origin = 'https://site.test', url = origin + '/page', context = null, process = parent?.process ?? 1, load = parent?.load ?? 'navigate' } = {}) {
    this.parent = parent;
    this.process = process;
    this.load = load;  // how Gecko says the document was loaded
    this.document = Object.assign(new Root(), { nodeType: 9, documentURI: url, designMode: 'off' });
    this.document.nodePrincipal = { origin, subsumesConsideringDomain: other => other.origin === origin };
    this.window = { document: this.document, navigator: { userActivation: { hasBeenActive: false } },
      performance: { getEntriesByType: type => type === 'navigation' ? [{ type: load }] : [] } };
    this.document.defaultView = this.window;
    this.id = parent ? 'frame' + ++documents : 'top';
    const page = this;
    // A reload keeps the browsing context and replaces the document in it.
    this.context = context || { frames: [], parent: parent?.context || null,
      get top() { return this.parent ? this.parent.top : this; },
      getAllBrowsingContextsInSubtree() { return [this, ...this.frames.flatMap(f => f.getAllBrowsingContextsInSubtree())]; } };
    this.context.page = this;
    this.window.browsingContext = seenFrom(process, this.context);
    if (context) context.frames = [];
    if (parent) {
      parent.context.frames.push(this.context);
      this.element = parent.document.append(new El('iframe'));
      Object.defineProperty(this.element, 'contentDocument', { get: () => page.process === parent.process ? page.document : null });
    }
    this.context.currentWindowGlobal = { innerWindowId: this.id, isCurrentGlobal: true, browsingContext: this.context,
      documentPrincipal: { isContentPrincipal: true, schemeIs: scheme => scheme === 'https' },
      getActor: name => ({ sendQuery: async (message, data) => this.actor(name).receiveMessage({ name: message, data }) }) };
  }
  actor(name) {
    if (!this.actors.has(name)) {
      const actor = new (name === 'DaliNiraPage' ? DaliNiraPageChild : DaliNiraTypedTextChild)();
      Object.assign(actor, { document: this.document, contentWindow: this.window, manager: this.context.currentWindowGlobal,
        browsingContext: seenFrom(this.process, this.context) });
      this.actors.set(name, actor);
    }
    return this.actors.get(name);
  }
  // Delivers an event as the registration asks for it.
  fire(type, target, { trusted = true, ...fields } = {}) {
    const options = EVENTS[type];
    if (!options || (!trusted && !options.wantUntrusted)) return;
    if (options.createActor === false && !this.actors.has('DaliNiraTypedText')) return;
    this.actor('DaliNiraTypedText').handleEvent({ type, isTrusted: trusted, composedTarget: target, target, ...fields });
  }
  // The user's activation reaches the documents that hold this one.
  activate() { for (let page = this; page; page = page.parent) page.window.navigator.userActivation.hasBeenActive = true; }
  // Gecko flips a checkbox before any listener hears the click.
  flip(el) {
    if (el.type === 'radio') {
      for (const peer of el.ownerDocument.querySelectorAll('input[type=radio]')) if (peer.name === el.name) peer.checked = false;
      el.checked = true;
    } else el.checked = !el.checked;
  }
  click(target, listener = () => {}, { trusted = true, pointer = trusted } = {}) {
    if (trusted) this.activate();
    if (pointer) { this.fire('pointerdown', target); this.fire('pointerup', target); }
    const choice = ['checkbox', 'radio'].includes(target.type);
    if (choice) this.flip(target);
    this.fire('click', target, { trusted });
    listener();
    if (choice) { this.fire('input', target); this.fire('change', target); }  // trusted for el.click() too
  }
  key(target, listener = () => {}) { this.activate(); this.fire('keydown', target); listener(); }
  type(field, value) {
    this.key(field, () => {
      this.fire('beforeinput', field);
      if ('value' in field) field.value += value; else field.text = (field.text || '') + value;
      this.fire('input', field);
    });
  }
  // Another document in the same tab: after a reload, unless told otherwise.
  reload(build, { url = this.document.documentURI, load = 'reload', cached = false, process } = {}) {
    this.fire('pagehide', this.document, { persisted: cached });
    const next = new Page({ context: this.context, url, load, process });
    build(next);
    return next;
  }
  // What the host asks before full sleep and before archiving.
  async unsaved() {
    const tab = { browser: { browsingContext: this.context }, wokenCleanDocument: this.wokenClean ? 'top' : null };
    tab.browser.tab = tab;
    return (await host.operations.command(tab, { documentId: 'top', operation: 'unsaved-input' })).value;
  }
}

// --- cases -----------------------------------------------------------------
let failed = 0, count = 0;
async function expect(wanted, name, build) {
  ++count;
  let got;
  try { got = await (await build()).unsaved(); } catch (e) { got = e; }
  const ok = got === wanted;
  if (!ok) ++failed;
  console.log((ok ? 'PASS ' : 'FAIL ') + name + (ok ? '' : ': ' + (got?.message || got)));
}
const note = (ok, name, got) => {
  ++count;
  if (!ok) ++failed;
  console.log((ok ? 'PASS ' : 'FAIL ') + name + (ok ? '' : ': ' + got));
};
const free = (name, build) => expect(false, name, build);
const kept = (name, build) => expect(true, name, build);

// The Appearance menu of Wikipedia: script makes the radio buttons and checks
// one of each group; no "checked" attribute.
const GROUPS = { 'skin-client-pref-vector-feature-custom-font-size-group': ['0', '1', '2'],
  'skin-client-pref-vector-feature-limited-width-group': ['1', '0'], 'skin-client-pref-skin-theme-group': ['os', 'day', 'night'] };
const CHECKED = { ...GROUPS, 'skin-client-pref-vector-feature-custom-font-size-group': '1',
  'skin-client-pref-vector-feature-limited-width-group': '1', 'skin-client-pref-skin-theme-group': 'day' };
function appearance(page) {
  const radios = {};
  for (const [name, values] of Object.entries(GROUPS))
    for (const value of values) {
      const radio = check('radio', { name, value, id: name + '-' + value });
      radio.checked = CHECKED[name] === value;
      radios[value + '@' + name] = page.document.append(radio);
    }
  return radios;
}
const THEME = '@skin-client-pref-skin-theme-group';
function wikipedia(options) {
  const page = new Page({ url: 'https://en.wikipedia.test/wiki/World_War_II', ...options });
  page.link = page.document.append(new El('a'));
  page.search = page.document.append(new El('input', { type: 'search', name: 'search', value: '', defaultValue: '' }));
  page.menu = page.document.append(check('checkbox', { id: 'vector-main-menu-dropdown-checkbox' }));
  page.radios = appearance(page);
  return page;
}

await free('Wikipedia: radios made and checked by script, page untouched', () => wikipedia());
await free('Wikipedia: scrolled with keys, link clicked, nothing changed', () => {
  const page = wikipedia();
  page.key(page.document); page.click(page.link); page.click(page.link);
  return page;
});
await kept('not known: the menu is made after the user already clicked', () => {
  const page = new Page(), link = page.document.append(new El('a'));
  page.click(link);
  appearance(page);
  return page;
});
await free('a menu the user opened and closed again', () => {
  const page = wikipedia();
  page.click(page.menu); page.click(page.menu);
  return page;
});
await kept('not known: script checks a box with click(), which looks like the user', () => {
  const page = new Page(), box = page.document.append(check('checkbox', { name: 'remember' }));
  page.click(box, undefined, { trusted: false });
  return page;
});
await free('script selects an option', () => {
  const page = new Page(), list = page.document.append(new Select(['a', 'b'], { name: 'country' }));
  list.selectedIndex = 1;
  return page;
});
await free('a list filled by script when the user opens it', () => {
  const page = new Page(), list = page.document.append(new Select(['loading'], { name: 'country' }));
  page.click(list, () => { list.options = new Select(['a', 'b']).options; });
  return page;
});
await free('script-checked radios in a frame of the same site', () => {
  const page = new Page(), frame = new Page({ parent: page });
  appearance(frame);
  return page;
});
const advert = page => new Page({ parent: page, origin: 'https://ads.test', process: 2 });
await free('script-checked radios beside a frame of another site, nobody acted', () => {
  const page = wikipedia();
  advert(page);
  return page;
});
await kept('not known: the same after a click, which may not have been the first', () => {
  const page = wikipedia();
  advert(page);
  page.click(page.link);
  return page;
});
await free('a second key after a menu was used, with everything as it was', () => {
  const page = wikipedia();
  page.key(page.document); page.click(page.menu); page.key(page.document); page.click(page.menu);
  return page;
});

await kept('the user picks another radio', () => {
  const page = wikipedia();
  page.click(page.radios['night' + THEME]);
  return page;
});
await kept('the user picks it and goes back: an answer all the same', () => {
  const page = wikipedia();
  page.click(page.radios['night' + THEME]); page.click(page.radios['day' + THEME]);
  return page;
});
const withBox = (rest = {}) => {
  const page = new Page();
  page.box = page.document.append(check('checkbox', { name: 'agree', ...rest }));
  return page;
};
await kept('the user ticks a checkbox', () => { const page = withBox(); page.click(page.box); return page; });
await kept('the user unticks a box that script had ticked', () => {
  const page = withBox();
  page.box.checked = true;
  page.click(page.box);
  return page;
});
await kept('the user ticks it through its label', () => {
  const page = withBox(), label = page.document.append(new El('label'));
  // The label's click makes a second one on the box, without a pointer.
  page.click(label, () => page.click(page.box, undefined, { pointer: false }));
  return page;
});
await kept('the user ticks it with the keyboard', () => {
  const page = withBox();
  page.key(page.box, () => page.click(page.box, undefined, { pointer: false }));
  return page;
});
await kept('a click with nothing before it (a screen reader)', () => {
  const page = withBox();
  page.click(page.box, undefined, { pointer: false });
  return page;
});
const choose = (page, list, index) => { list.selectedIndex = index; page.fire('input', list); page.fire('change', list); };
await kept('the user picks an option', () => {
  const page = new Page(), list = page.document.append(new Select(['a', 'b'], { name: 'country' }));
  page.click(list); choose(page, list, 1);
  return page;
});
await kept('the user goes back to the first option from one script had picked', () => {
  const page = new Page(), list = page.document.append(new Select(['a', 'b'], { name: 'country' }));
  list.selectedIndex = 1;
  page.key(list); choose(page, list, 0);
  return page;
});
await kept('the user picks more in a list of many', () => {
  const page = new Page(), list = page.document.append(new Select(['a', 'b'], { name: 'tags', multiple: true }));
  page.click(list); list.options[1].selected = true; page.fire('input', list);
  return page;
});

// A drawn control over a hidden real one: the event is not on the field.
await kept('a custom checkbox whose script sets the hidden one', () => {
  const page = withBox(), drawn = page.document.append(new El('div'));
  page.click(drawn, () => { page.box.checked = true; });
  return page;
});
await kept('the same, set by script some time after the click', () => {
  const page = withBox(), drawn = page.document.append(new El('div'));
  page.click(drawn); page.box.checked = true; page.click(drawn);
  return page;
});
await kept('a custom checkbox whose script uses click()', () => {
  const page = withBox(), drawn = page.document.append(new El('div'));
  page.click(drawn, () => page.click(page.box, undefined, { trusted: false }));
  return page;
});
await kept('a custom list whose script sets the hidden select, by keyboard', () => {
  const page = new Page(), drawn = page.document.append(new El('div'));
  const list = page.document.append(new Select(['a', 'b'], { name: 'country' }));
  page.key(drawn, () => { list.selectedIndex = 1; });
  return page;
});
await kept('a custom control that builds its hidden checkbox anew', () => {
  const page = withBox(), drawn = page.document.append(new El('div'));
  page.click(drawn, () => {
    page.box.remove();
    page.document.append(check('checkbox', { name: 'agree' })).checked = true;
  });
  return page;
});
await kept('not known: a dialog that script fills after the user opened it', () => {
  const page = new Page(), button = page.document.append(new El('button'));
  const open = () => { const box = page.document.append(check('checkbox', { name: 'remember' })); box.checked = true; return box; };
  let box;
  page.click(button, () => { box = open(); });
  page.click(button, () => box.remove());
  page.click(button, open);
  return page;
});
await free('not seen, as before: a drawn control whose component sets its own box', () => {
  const page = new Page(), shadow = page.document.append(new El('my-switch')).attachShadow();
  const drawn = shadow.append(new El('div')), box = shadow.append(check('checkbox'));
  page.click(drawn, () => { box.checked = true; });
  return page;
});
await free('a component whose script ticks its own box', () => {
  const page = new Page(), shadow = page.document.append(new El('my-switch')).attachShadow();
  const box = shadow.append(check('checkbox'));
  box.checked = true;
  page.click(shadow.append(new El('div')));
  return page;
});
await kept('a control in a frame of the same site sets a field of the page', () => {
  const page = withBox(), frame = new Page({ parent: page }), drawn = frame.document.append(new El('div'));
  frame.click(drawn, () => { page.box.checked = true; });
  return page;
});
await kept('a control in the page sets a field of a frame of the same site', () => {
  const page = new Page(), frame = new Page({ parent: page }), box = frame.document.append(check('checkbox'));
  page.click(page.document.append(new El('div')), () => { box.checked = true; });
  return page;
});
await kept('a control in a frame of another site makes the page set its field', () => {
  const page = withBox(), frame = new Page({ parent: page, origin: 'https://picker.test', process: 2 });
  frame.click(frame.document.append(new El('div')));
  page.box.checked = true;
  return page;
});
await kept('a checkbox the user ticks in a frame of another site', () => {
  const page = new Page(), frame = new Page({ parent: page, origin: 'https://picker.test', process: 2 });
  frame.click(frame.document.append(check('checkbox')));
  return page;
});

// Lost by an earlier version of this rule, which kept track of the user.
await kept('a box inside a component, ticked by script from a label outside it', () => {
  const page = new Page(), box = page.document.append(new El('my-check')).attachShadow().append(check('checkbox'));
  page.click(page.document.append(new El('label')), () => page.click(box, undefined, { trusted: false }));
  return page;
});
await kept('a nameless box in a row made in place of one that script had ticked', () => {
  const page = new Page(), old = page.document.append(check('checkbox'));
  old.checked = true;
  let box;
  page.click(page.document.append(new El('button')), () => { old.remove(); box = page.document.append(check('checkbox')); });
  page.click(box);
  return page;
});
const tickedAgain = next => { next.document.append(check('checkbox', { name: 'agree' })).checked = true; };
await kept('Back to a page that Gecko had dropped from its cache, box filled in silently', () => {
  const page = withBox();
  page.click(page.box);
  return page.reload(() => {}, { url: 'https://site.test/other', load: 'navigate', cached: true })
    .reload(tickedAgain, { url: page.document.documentURI, load: 'back_forward' });
});
await kept('a box ticked in a frame, then a reload', () => {
  const page = new Page(), frame = new Page({ parent: page }), box = frame.document.append(check('checkbox', { name: 'agree' }));
  frame.click(box);
  return page.reload(next => tickedAgain(new Page({ parent: next })));
});
await kept('a reload that lands in another process', () => {
  const page = withBox();
  page.click(page.box);
  return page.reload(tickedAgain, { process: 7 });
});

await kept('a form used again: the user picks what script had set before the first action', () => {
  const page = new Page(), list = page.document.append(new Select(['none', 'active', 'disabled'], { name: 'state' }));
  list.selectedIndex = 1;
  page.click(page.document.append(new El('a')));
  list.selectedIndex = 2;  // script shows another item in the same form
  page.click(list); choose(page, list, 1);
  return page;
});
await kept('a box script had ticked, cleared by form.reset(), ticked again by the user', () => {
  const page = withBox();
  page.box.checked = true;
  page.click(page.document.append(new El('button')), () => { page.box.checked = page.box.defaultChecked; });
  page.click(page.box);
  return page;
});

// Form state that comes back without the user.
await kept('a session restore ticks the box again (input event only)', () => {
  const page = withBox();
  page.box.checked = true; page.fire('input', page.box);
  return page;
});
await kept('a list answered without any action the page saw, and a click after it', () => {
  const page = new Page(), list = page.document.append(new Select(['a', 'b'], { name: 'country' }));
  choose(page, list, 1);
  page.click(page.document.append(new El('a')));
  return page;
});
await kept('a reload brings the user\'s tick back without an event', () => {
  const page = withBox();
  page.click(page.box);
  return page.reload(tickedAgain);
});
await kept('and the same after a second reload and a click elsewhere', () => {
  const page = withBox(), build = next => { tickedAgain(next); next.click(next.document.append(new El('a'))); };
  page.click(page.box);
  return page.reload(build).reload(build);
});
await free('a reload after which the box is as the page made it', () => {
  const page = withBox();
  page.click(page.box);
  return page.reload(next => next.document.append(check('checkbox', { name: 'agree' })));
});
await kept('not known: Wikipedia reloaded', () => wikipedia().reload(appearance));
await free('another page of the site after that', () => {
  const page = wikipedia();
  page.click(page.radios['night' + THEME]);
  return page.reload(() => {}).reload(next => { appearance(next)['night' + THEME].checked = true; },
    { url: 'https://en.wikipedia.test/wiki/Peace', load: 'navigate' });
});
await free('Back to a page that was in the cache all along', () => {
  const page = wikipedia();
  page.click(page.link);  // recorded; Gecko now calls the same document "back_forward"
  page.window.performance.getEntriesByType = () => [{ type: 'back_forward' }];
  return page;
});

// The second sleep: a page DaliNira woke is loaded from history.
const woken = (clean, act = () => {}) => {
  const page = wikipedia({ load: 'back_forward' });
  page.wokenClean = clean;
  act(page);
  return page;
};
await free('Wikipedia woken from a sleep that lost nothing', () => woken(true));
await free('the same, then scrolled and clicked', () => woken(true, page => { page.key(page.document); page.click(page.link); }));
await kept('the same, then the user picks another radio', () => woken(true, page => page.click(page.radios['night' + THEME])));
await kept('woken from a sleep the user asked for with unsaved input', () => woken(false));
{
  // The parent's side of it: only the page the wake loaded, only if it was clean.
  const live = { documentURI: 'https://en.wikipedia.test/' };
  const parent = vm.createContext({ ChromeUtils: { importESModule: () => ({}) }, livePageState: () => live });
  vm.runInContext(read(content + 'lifecycle.js') + '\nglobalThis.lifecycle = DngLifecycle;', parent);
  const mark = (unsaved, restoring) => {
    const tab = { lifecycleSaved: { unsaved, page: {} }, lifecycleRestoring: restoring,
      browser: { browsingContext: { currentWindowGlobal: { innerWindowId: 42 } } } };
    parent.lifecycle.cachedPage(tab);
    return tab.wokenCleanDocument;
  };
  for (const [name, got, wanted] of [['clean', mark(false, true), '42'], ['with unsaved input', mark(true, true), null],
    ['not known', mark(undefined, true), null], ['interrupted by another page', mark(false, false), null]])
    note(got === wanted, 'the mark of a woken page, ' + name, got);
}
{
  // One question per document, at the first action only.
  const page = wikipedia(), frame = new Page({ parent: page });
  page.key(page.document);
  note(page.document.queries === 1 && frame.document.queries === 1, 'the first key asks each document once',
    [page.document.queries, frame.document.queries]);
  page.type(page.search, 'war'); page.click(page.link); page.key(page.document); frame.click(frame.document.append(new El('a')));
  note(page.document.queries === 1 && frame.document.queries === 1, 'later keys and clicks ask nothing',
    [page.document.queries, frame.document.queries]);
}

// As before: text, editors and files, whoever is asked.
await kept('typed text', () => { const page = wikipedia(); page.type(page.search, 'war'); return page; });
await kept('text in a form field that no event told about (restored by a reload)', () => {
  const page = wikipedia();
  page.search.value = 'war';
  return page;
});
await kept('text the page also keeps as the default value', () => {
  const page = new Page(), field = page.document.append(text());
  page.type(field, 'x'); field.defaultValue = field.value;
  return page;
});
await kept('a rich text editor', () => {
  const page = wikipedia(), editor = page.document.append(new El('div', { editable: true }));
  page.type(editor, 'hello');
  return page;
});
await free('a rich text editor that only the site filled, clicked by the user', () => {
  const page = wikipedia(), editor = page.document.append(new El('div', { editable: true, text: 'draft' }));
  page.click(editor); editor.text = 'draft, saved';
  return page;
});
await kept('a chosen file', () => {
  const page = wikipedia(), file = page.document.append(new El('input', { type: 'file', value: '', files: [] }));
  page.click(file); file.files = ['a']; page.fire('input', file);
  return page;
});
await kept('a chosen file inside a component', () => {
  const page = new Page(), shadow = page.document.append(new El('my-upload')).attachShadow();
  const file = shadow.append(new El('input', { type: 'file', value: '', files: [] }));
  page.click(file); file.files = ['a']; page.fire('input', file);
  return page;
});

// The shared script on its own (no record of the user's actions): as before.
{
  const alone = new Function('return ' + read('desktop_tabs/unsaved_input.js').trim())();
  const page = wikipedia();
  for (const [name, got, wanted] of [['still counts any changed choice', alone(page.document), true],
    ['leaves choices out when asked to', alone(page.document, () => true, false), false]])
    note(got === wanted, 'the shared script alone ' + name, got);
}
console.log(`${count - failed} of ${count} passed`);
process.exitCode = failed ? 1 : 0;
