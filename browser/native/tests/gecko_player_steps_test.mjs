// The media card's next and previous on YouTube: which sites, which buttons,
// and that nothing but the user's press clicks. Runs the production module
// with plain objects; no browser process, profile or network.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const content = new URL('../../resources/gecko-host/chrome/content/', import.meta.url);
const source = name => readFileSync(new URL(name, content), 'utf8');
globalThis.JSWindowActorChild = class {};
const registered = [];
globalThis.ChromeUtils = { registerWindowActor: (name, options) => registered.push([name, options]) };
URL.parse ??= text => { try { return new URL(text); } catch { return null; } };
const { DaliNiraPlayerStepsChild, PlayerSteps } =
  await import('data:text/javascript,' + encodeURIComponent(source('DaliNiraPlayerSteps.sys.mjs')));

const YOUTUBE = ['#movie_player .ytp-prev-button', '#movie_player .ytp-next-button'];
const MUSIC = ['ytmusic-player-bar .previous-button', 'ytmusic-player-bar .next-button'];
const button = ({ visible = true, off = false, innerOff = false } = {}) => ({
  clicks: 0,
  checkVisibility(options) { assert.equal(options.visibilityProperty, true); return visible; },
  matches: () => off,
  querySelector: () => (innerOff ? {} : null),
  click() { ++this.clicks; },
});
// A page with these buttons; every other question to it fails the test.
function page(address, buttons, selectors = YOUTUBE) {
  const child = new DaliNiraPlayerStepsChild();
  child.document = { documentURI: address, querySelector(selector) {
    assert(selectors.includes(selector), 'only the two buttons: ' + selector);
    return buttons[selectors.indexOf(selector)];
  } };
  return {
    usePrivateBrowsing: false,
    currentWindowGlobal: { documentURI: { spec: address }, getActor: name => {
      assert.equal(name, 'DaliNiraPlayerSteps');
      return { sendQuery: async (name, data) => child.receiveMessage({ name, data }) };
    } },
  };
}
const WATCH = 'https://www.youtube.com/watch?v=x&list=y', SONG = 'https://music.youtube.com/watch?v=x';
const look = (...args) => PlayerSteps.look(page(...args));

// In a list: both, and looking clicks nothing.
{
  const buttons = [button(), button()];
  for (const address of [WATCH, 'https://youtube.com/watch?v=x'])
    assert.deepEqual(await look(address, buttons), ['previoustrack', 'nexttrack']);
  assert.deepEqual(await look(SONG, [button(), button()], MUSIC), ['previoustrack', 'nexttrack']);
  assert.deepEqual(buttons.map(one => one.clicks), [0, 0]);
}

// Other sites, however alike; a page there is not even asked.
for (const address of ['https://youtube.com.ornek.net/watch?v=x', 'https://www.youtube.com.ornek.net/', 'https://notyoutube.com/', 'https://my-youtube.com/',
  'https://music.youtube.com.evil.test/', 'https://evil.test/?u=https://www.youtube.com/', 'https://www.youtube.com@evil.test/', 'https://evil.test/www.youtube.com',
  'https://accounts.youtube.com/', 'https://m.youtube.com/', 'https://constructor/', 'http://www.youtube.com/', 'https://www.youtube.com:8443/', 'https://youtu.be/x',
  'https://vimeo.com/1', 'about:blank', 'file:///www.youtube.com', '', undefined]) {
  const refused = page(address, [button(), button()]);
  refused.currentWindowGlobal.getActor = () => assert.fail('asked ' + address);
  assert.deepEqual(await PlayerSteps.look(refused), [], String(address));
  await PlayerSteps.press(refused, 'next');
  // The page's side refuses by itself as well.
  const buttons = [button(), button()], child = new DaliNiraPlayerStepsChild();
  child.document = { documentURI: address, querySelector: () => buttons[1] };
  assert.deepEqual(child.receiveMessage({ name: 'Steps:Look' }), []);
  child.receiveMessage({ name: 'Steps:Press', data: 'next' });
  assert.equal(buttons[1].clicks, 0);
}

// No button, a hidden one, one that is off: dimmed, and not pressed.
for (const [what, one] of [['none', null], ['hidden', button({ visible: false })], ['off', button({ off: true })], ['off inside', button({ innerOff: true })]]) {
  const context = page(WATCH, [one, one]);
  assert.deepEqual(await PlayerSteps.look(context), [], what);
  await PlayerSteps.press(context, 'previous');
  await PlayerSteps.press(context, 'next');
  assert.equal(one?.clicks ?? 0, 0, what);
}
assert.deepEqual(await look(WATCH, [button({ visible: false }), button()]), ['nexttrack']);

// A press clicks that one button, once.
{
  const buttons = [button(), button()], context = page(WATCH, buttons);
  await PlayerSteps.press(context, 'next');
  assert.deepEqual(buttons.map(one => one.clicks), [0, 1]);
  await PlayerSteps.press(context, 'previous');
  assert.deepEqual(buttons.map(one => one.clicks), [1, 1]);
  for (const other of ['skip', 'constructor', undefined]) await PlayerSteps.press(context, other);
  assert.deepEqual(buttons.map(one => one.clicks), [1, 1]);
}

// Private pages are not asked; a page that is gone or changed is no error.
{
  const hidden = { ...page(WATCH, [button(), button()]), usePrivateBrowsing: true };
  assert.deepEqual(await PlayerSteps.look(hidden), []);
  const gone = page(WATCH, []);
  gone.currentWindowGlobal.getActor = () => { throw new Error('gone'); };
  for (const context of [gone, { currentWindowGlobal: null }, null]) {
    assert.deepEqual(await PlayerSteps.look(context), []);
    await PlayerSteps.press(context, 'next');
  }
  assert.deepEqual(await look(WATCH, [{}, {}]), [], 'an element of another kind');
}

// Registered for these sites' own pages only, without any event: it sleeps
// until it is asked.
PlayerSteps.register();
assert.equal(registered.length, 1);
assert.deepEqual([...registered[0][1].matches].sort(), ['https://music.youtube.com/*', 'https://www.youtube.com/*', 'https://youtube.com/*']);
assert(!registered[0][1].allFrames && !registered[0][1].includeChrome && !registered[0][1].child.events);
assert.doesNotMatch(source('DaliNiraPlayerSteps.sys.mjs'), /setInterval|setTimeout|MutationObserver|addEventListener/);

// The host: only while enabled (not in Tor), only for the card.
const control = source('mediacontrol.js');
assert.match(control, /if \(enabled && !stepsRegistered\)/);
assert.match(control, /enabled = !isTorProfileMode\(\)/);
const main = control.slice(control.indexOf('function publishMain()'), control.indexOf('function detachEntry('));
assert(main.length > 500 && !/[sS]teps/.test(main), "the desktop's controls do not use it");
console.log('PASS the card\'s next and previous on YouTube');
