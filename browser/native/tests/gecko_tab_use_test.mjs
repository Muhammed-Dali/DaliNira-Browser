// What a page is being used for (tab archive): its media, silent and paused
// video included, and its open dialogs. Runs the production modules with
// plain objects; no browser process, profile or network.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const content = new URL('../../resources/gecko-host/chrome/content/', import.meta.url);
const source = name => readFileSync(new URL(name, content), 'utf8');

class ActorBase {
  sent = [];
  sendAsyncMessage(name, data) { this.sent.push([name, { ...data }]); }
}
globalThis.JSWindowActorChild = ActorBase;
globalThis.JSWindowActorParent = ActorBase;
const load = async (name, replace = text => text) =>
  import('data:text/javascript,' + encodeURIComponent(replace(source(name))));

const { DaliNiraTabUseChild } = await load('DaliNiraTabUseChild.sys.mjs');

class Media {
  listeners = new Map();
  paused = true; ended = false; error = null; currentTime = 0; isConnected = true;
  addEventListener(type, listener, options) {
    assert.equal(options.mozSystemGroup, true, 'a page cannot stop these events');
    assert(!this.listeners.has(type), 'one listener per event');
    this.listeners.set(type, listener);
  }
  fire(type, change = {}) {
    Object.assign(this, change);
    this.listeners.get(type).handleEvent({ type, target: this });
  }
}
function page() {
  const actor = new DaliNiraTabUseChild();
  actor.contentWindow = { HTMLMediaElement: { isInstance: value => value instanceof Media } };
  return actor;
}
const last = actor => actor.sent.at(-1)?.[1];
const setup = (actor, media) => actor.handleEvent({ type: 'UAWidgetSetupOrChange', target: media });

{ // Playing and paused count; finished, emptied and never started do not.
  const actor = page(), video = new Media();
  setup(actor, video);
  assert.equal(actor.sent.length, 0, 'an unused player reports nothing');
  video.fire('playing', { paused: false });
  assert.deepEqual(actor.sent, [['TabUse:State', { media: true, dialog: false }]]);
  setup(actor, video);  // "OrChange": the same element again
  video.fire('pause', { paused: true, currentTime: 12 });
  assert.equal(actor.sent.length, 1, 'still in use: nothing new to report');
  video.fire('ended', { ended: true });
  assert.deepEqual(last(actor), { media: false, dialog: false });
  video.fire('playing', { paused: false, ended: false });
  video.fire('emptied', { paused: true, currentTime: 0 });
  assert.equal(last(actor).media, false);
}
{ // Two players; a paused one taken out of the page no longer counts.
  const actor = page(), first = new Media(), second = new Media();
  setup(actor, first);
  setup(actor, second);
  first.fire('playing', { paused: false });
  second.fire('playing', { paused: false });
  second.fire('pause', { paused: true, currentTime: 3 });
  first.fire('ended', { ended: true });
  assert.equal(last(actor).media, true);
  second.isConnected = false;
  actor.handleEvent({ type: 'UAWidgetTeardown', target: second });
  assert.equal(last(actor).media, false);
}
{ // A player that broke while it played.
  const actor = page(), video = new Media();
  setup(actor, video);
  video.fire('playing', { paused: false, currentTime: 2 });
  video.fire('error', { error: { code: 3 } });
  assert.equal(last(actor).media, false);
}
{ // A player that already runs when it is found; other elements are ignored.
  const actor = page(), video = new Media();
  Object.assign(video, { paused: false, currentTime: 5 });
  setup(actor, { tagName: 'marquee' });
  assert.equal(actor.sent.length, 0);
  setup(actor, video);
  assert.equal(last(actor).media, true);
}
{ // Dialogs may be nested; an unmatched end is ignored.
  const actor = page(), dialog = type => actor.handleEvent({ type, target: {} });
  dialog('DOMModalDialogClosed');
  dialog('DOMWillOpenModalDialog');
  dialog('DOMWillOpenModalDialog');
  dialog('DOMModalDialogClosed');
  assert.deepEqual(last(actor), { media: false, dialog: true });
  dialog('DOMModalDialogClosed');
  assert.deepEqual(last(actor), { media: false, dialog: false });
}

// ---- The host's answer for a whole tab ----
{
  const { DaliNiraTabUse } = await load('DaliNiraTabUse.sys.mjs');
  const { DaliNiraTabUseParent } = await load('DaliNiraTabUseParent.sys.mjs', text => {
    globalThis.testTabUse = DaliNiraTabUse;
    return text.replace(/^import .*DaliNiraTabUse\.sys\.mjs";$/m, 'const DaliNiraTabUse = globalThis.testTabUse;');
  });
  const makeTab = () => {
    const browser = { browsingContext: { mediaController: { isPlaying: false } } };
    browser.browsingContext.top = browser.browsingContext;
    browser.browsingContext.embedderElement = browser;
    const tab = { browser };
    navigate(tab);
    return tab;
  };
  let nextWindow = 1;
  function navigate(tab) {
    const top = tab.browser.browsingContext;
    top.currentWindowGlobal = { innerWindowId: nextWindow++, browsingContext: top };
  }
  const actorIn = (tab, frame = false) => {
    const top = tab.browser.browsingContext;
    const actor = new DaliNiraTabUseParent();
    if (frame) {
      const context = { top };
      context.currentWindowGlobal = { innerWindowId: nextWindow++, browsingContext: context };
      actor.manager = context.currentWindowGlobal;
    } else {
      actor.manager = top.currentWindowGlobal;
    }
    actor.say = (media, dialog = false) => actor.receiveMessage({ name: 'TabUse:State', data: { media, dialog } });
    return actor;
  };
  const use = tab => DaliNiraTabUse.of(tab);
  const none = { mediaInUse: false, dialogOpen: false };

  const tab = makeTab(), other = makeTab();
  assert.deepEqual(use(tab), none);
  const actor = actorIn(tab), frame = actorIn(tab, true);
  frame.say(true);
  assert.deepEqual(use(tab), { mediaInUse: true, dialogOpen: false }, 'a player inside a frame counts');
  assert.deepEqual(use(other), none, 'and only for its own tab');
  frame.say(false);
  actor.say(false, true);
  assert.deepEqual(use(tab), { mediaInUse: false, dialogOpen: true });
  actor.say('yes', 1);
  assert.deepEqual(use(tab), none, 'only real booleans count');
  actor.say(true);
  actor.didDestroy();
  assert.deepEqual(use(tab), none);
  const left = actorIn(tab);
  left.say(true);
  navigate(tab);
  assert.deepEqual(use(tab), none, 'a page that was left (kept for "back") does not count');

  // Sound without a player in the page (new Audio()): whether it was paused or
  // ended cannot be told, so the document stays in use.
  const music = makeTab();
  music.browser.browsingContext.mediaController.isPlaying = true;
  assert.equal(use(music).mediaInUse, true);
  music.browser.browsingContext.mediaController.isPlaying = false;
  assert.equal(use(music).mediaInUse, true);
  navigate(music);
  assert.equal(use(music).mediaInUse, false);

  // With a player in the page its own report decides, also when it arrives
  // after the controller's.
  const video = makeTab();
  video.browser.browsingContext.mediaController.isPlaying = true;
  assert.equal(use(video).mediaInUse, true);
  const player = actorIn(video);
  player.say(true);
  assert.equal(use(video).mediaInUse, true);
  video.browser.browsingContext.mediaController.isPlaying = false;
  player.say(false);
  assert.equal(use(video).mediaInUse, false);

  // A tab put to sleep keeps the answer it had until its page is back.
  const asleep = makeTab();
  const paused = actorIn(asleep);
  paused.say(true);
  assert.equal(use(asleep).mediaInUse, true);
  asleep.lifecycleSaved = {};
  asleep.lifecycleDiscarded = true;
  asleep.browser.browsingContext = null;
  paused.didDestroy();
  assert.deepEqual(use(asleep), { mediaInUse: true, dialogOpen: false });
  asleep.lifecycleSaved = null;
  asleep.lifecycleDiscarded = false;
  asleep.browser = makeTab().browser;
  assert.deepEqual(use(asleep), none);
}

// The host registers the actor for every web document and reports the answer.
assert.match(source('core.js'), /registerWindowActor\("DaliNiraTabUse"/);
assert.match(source('host.js'), /\.\.\.DaliNiraTabUse\.of\(tab\)/);
console.log('PASS tab use: media, dialogs, frames, sleeping tabs');
