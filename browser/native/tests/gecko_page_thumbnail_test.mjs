// page-tools.js "snapshot": the optional tab preview thumbnail mode (small
// JPEG, drawn straight at the thumbnail size) next to the unchanged full PNG.
// Mock Gecko services; behavioural tests of DaliNira's own code only.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import vm from 'node:vm';

const here = new URL('.', import.meta.url);
const source = readFileSync(new URL('../../resources/gecko-host/chrome/content/page-tools.js', here), 'utf8');

const written = [];
const drawn = [];
const encoded = [];
class DOMRect { constructor(x, y, width, height) { Object.assign(this, { x, y, width, height }); } }
const viewport = { x: 0, y: 0, width: 1600, height: 900 };
const windowGlobal = {
  documentPrincipal: { isContentPrincipal: true, schemeIs: s => s === 'https' },
  getActor: () => ({ sendQuery: async () => ({ documentId: 'doc-1', ...viewport }) }),
  drawSnapshot: async (rect, scale) => {
    drawn.push({ rect, scale });
    return { width: Math.round(rect.width * scale), height: Math.round(rect.height * scale), close() {} };
  },
};
const tab = { browser: { browsingContext: { currentWindowGlobal: windowGlobal } } };
const context = {
  Services: { env: { get: name => (name === 'DNG_EXPORT_ROOT' ? '/run/exports' : '') } },
  PathUtils: { join: (...parts) => parts.join('/') },
  IOUtils: { write: async (path, bytes, options) => { written.push({ path, size: bytes.length, options }); } },
  DngTabs: { documentId: () => 'doc-1' },
  DOMRect,
  Uint8Array,
  document: {
    createElementNS: () => ({
      width: 0, height: 0,
      getContext: () => ({ drawImage() {} }),
      toBlob(resolve, type, quality) {
        encoded.push({ type, quality, width: this.width, height: this.height });
        resolve({ arrayBuffer: async () => new ArrayBuffer(16) });
      },
    }),
  },
  Error, Promise, Number, Math,
};
vm.createContext(context);
vm.runInContext(`${source}\nglobalThis.DngPageTools = DngPageTools;`, context);
const tools = context.DngPageTools;
const token = '0123456789abcdef0123456789abcdef';

// Unchanged: the full picture is a PNG at the requested scale.
let result = await tools.snapshot(tab, { documentId: 'doc-1', token, scale: 2 });
assert.deepEqual({ ...result }, { width: 3200, height: 1800 });
assert.equal(drawn.at(-1).scale, 2);
assert.equal(encoded.at(-1).type, 'image/png');
assert.equal(written.at(-1).path, `/run/exports/${token}.png`);

// Thumbnail: drawn at the thumbnail width, JPEG, its own file name.
result = await tools.snapshot(tab, { documentId: 'doc-1', token, scale: 2, thumbnailWidth: 592 });
assert.equal(drawn.at(-1).scale, 592 / 1600);
assert.deepEqual({ ...result }, { width: 592, height: 333 });
assert.deepEqual([encoded.at(-1).type, encoded.at(-1).quality], ['image/jpeg', 0.8]);
assert.equal(written.at(-1).path, `/run/exports/${token}.jpg`);

// Never larger than the requested scale (a page narrower than the thumbnail).
viewport.width = 400;
viewport.height = 300;
await tools.snapshot(tab, { documentId: 'doc-1', token, scale: 1, thumbnailWidth: 592 });
assert.equal(drawn.at(-1).scale, 1);

// Invalid thumbnail widths are refused before anything is drawn.
const before = drawn.length;
for (const thumbnailWidth of [0, 63, 1025, 300.5, '300', null])
  await assert.rejects(tools.snapshot(tab, { documentId: 'doc-1', token, scale: 1, thumbnailWidth }), /invalid-argument/);
assert.equal(drawn.length, before);

// DaliNira's New Tab page: a thumbnail of the browser's view (no page actor),
// never the full picture; any other non-web document is still refused.
viewport.width = 1600;
viewport.height = 900;
windowGlobal.documentPrincipal = { isContentPrincipal: true, isSystemPrincipal: false, schemeIs: s => s === 'about' };
windowGlobal.documentURI = { spec: 'about:dalinira-newtab' };
windowGlobal.getActor = () => { throw new Error('the New Tab page has no page actor'); };
tab.browser.getBoundingClientRect = () => ({ width: 1280, height: 720 });
result = await tools.snapshot(tab, { documentId: 'doc-1', token, scale: 2, thumbnailWidth: 592 });
assert.deepEqual({ ...drawn.at(-1).rect }, { x: 0, y: 0, width: 1280, height: 720 });
assert.equal(drawn.at(-1).scale, 592 / 1280);
assert.equal(encoded.at(-1).type, 'image/jpeg');
const beforeNewTab = drawn.length;
await assert.rejects(tools.snapshot(tab, { documentId: 'doc-1', token, scale: 2 }), /stale-document/);
await assert.rejects(tools.snapshot(tab, { documentId: 'doc-2', token, scale: 2, thumbnailWidth: 592 }), /stale-document/);
windowGlobal.documentURI = { spec: 'about:preferences' };
await assert.rejects(tools.snapshot(tab, { documentId: 'doc-1', token, scale: 2, thumbnailWidth: 592 }), /stale-document/);
windowGlobal.documentURI = { spec: 'about:dalinira-newtab' };
windowGlobal.documentPrincipal = { isContentPrincipal: false, isSystemPrincipal: true, schemeIs: () => false };
await assert.rejects(tools.snapshot(tab, { documentId: 'doc-1', token, scale: 2, thumbnailWidth: 592 }), /stale-document/);
assert.equal(drawn.length, beforeNewTab);

// The host's allow-list accepts the new field for "snapshot" only.
const tabsSource = readFileSync(new URL('../../resources/gecko-host/chrome/content/tabs.js', here), 'utf8');
assert.match(tabsSource, /snapshot: \["tabId", "documentId", "token", "scale", "thumbnailWidth"\]/);

console.log('gecko_page_thumbnail_test: PASS');
