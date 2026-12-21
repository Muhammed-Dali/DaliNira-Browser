// PDF viewer (pdf.js) in the Gecko host: the actor definition, hardening
// prefs and live switch (DaliNiraPdfViewer.sys.mjs) plus a source scan of
// the chrome scripts that install and drive it. Does not run Gecko.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';

const content = new URL('../../resources/gecko-host/chrome/content/', import.meta.url);
const source = name => readFileSync(new URL(name, content), 'utf8');
const viewer = await import(new URL('DaliNiraPdfViewer.sys.mjs', content));

// ---- Task 1: actor, prefs, install ----------------------------------------
assert.equal(viewer.PDF_ACTOR, 'Pdfjs');
const def = viewer.PDF_ACTOR_DEFINITION;
assert.equal(def.child.esModuleURI, 'resource://pdf.js/PdfjsChild.sys.mjs');
assert.equal(def.parent.esModuleURI, 'chrome://dng/content/DaliNiraPdfjsParent.sys.mjs');
assert.equal(def.allFrames, true);
assert.equal(def.includeChrome, false);
assert.deepEqual(Object.keys(viewer.HARDENED_PREFS).sort(), ['pdfjs.enableScripting', 'pdfjs.enableXfa']);
assert(Object.values(viewer.HARDENED_PREFS).every(v => v === false));

const prefsText = readFileSync(new URL('../../resources/gecko-host/defaults/preferences/dng-host.js', import.meta.url), 'utf8');
const prefs = new Map();
for (const m of prefsText.matchAll(/^pref\("([^"]+)",\s*([^)]+)\);/gm)) prefs.set(m[1], m[2].trim());
assert.equal(prefs.get('pdfjs.disabled'), 'true');
assert.equal(prefs.get('pdfjs.enableScripting'), 'false');
assert.equal(prefs.get('pdfjs.enableXfa'), 'false');
assert.equal(prefs.get('pdfjs.viewerCssTheme'), '0');
assert.equal(prefs.get('browser.download.open_pdf_attachments_inline'), 'false');

assert.match(source('host.xhtml'), /chrome:\/\/dng\/content\/pdfviewer\.js/);
const host = source('host.js');
const torBranch = host.indexOf('if (!Services.prefs.getBoolPref("dalinira.tor.mode", false)) {');
assert(torBranch > 0);
const install = host.indexOf('DngPdfViewer.install()', torBranch);
assert(install > torBranch && install < host.indexOf('}', torBranch), 'install only outside Tor mode');

const tools = source('page-tools.js');
assert.match(tools, /"pdfjs\.disabled": v => typeof v === "boolean"/);
assert.match(tools, /dalinira\.tor\.mode/);
assert.match(tools, /DngPdfViewer\.applyEnabled\(/);

const module = source('pdfviewer.js');
assert.match(module, /registerWindowActor\(PDF_ACTOR/);
assert.match(module, /PdfJs\.init\(/);
const apply = module.slice(module.indexOf('function applyEnabled'));
assert.match(apply, /handleInternally/);
assert.match(apply, /alwaysAskBeforeHandling = false/);
// Switched off: application/pdf goes back to the download dialog, as
// Firefox does when pdf.js is disabled (PdfJs._unbecomeHandler).
assert.match(apply.slice(0, apply.indexOf('\n  }\n')), /else PdfJs\._unbecomeHandler\(\);/);
console.log('PASS: pdf.js actor, hardening prefs and live switch (Tor mode excluded)');

// ---- Task 2: save and find bridge -----------------------------------------
const ev = viewer.findEventFor({text: 'abc', backwards: false, caseSensitive: true, again: false});
assert.equal(ev.type, 'find');
assert.equal(ev.detail.query, 'abc');
assert.equal(ev.detail.caseSensitive, true);
assert.equal(ev.detail.findPrevious, false);
assert.equal(ev.detail.highlightAll, true);
const again = viewer.findEventFor({text: 'abc', backwards: true, caseSensitive: false, again: true});
assert.equal(again.type, 'findagain');
assert.equal(again.detail.findPrevious, true);
assert.deepEqual(viewer.findResultFor({result: 0, matchesCount: {current: 2, total: 5}}), {current: 2, total: 5, found: true});
assert.equal(viewer.findResultFor({result: 1, matchesCount: {current: 0, total: 0}}).found, false);
assert.equal(viewer.findResultFor({result: 0, matchesCount: {current: 1, total: -1}}).total, 1000000);
assert.equal(viewer.findResultFor({result: 0}).total, 0);
assert.equal(viewer.findResultFor({result: 3, matchesCount: {current: 0, total: 0}}), null);  // FIND_PENDING
assert(!viewer.safePdfName('../../etc/x').includes('/'));
assert(viewer.safePdfName('../../etc/x').endsWith('.pdf'));
assert.equal(viewer.safePdfName(''), 'document.pdf');
assert.equal(viewer.safePdfName('Fatura.PDF'), 'Fatura.PDF');
assert(viewer.safePdfName('a'.repeat(300)).length <= 255);
assert(viewer.safePdfName('a'.repeat(300)).endsWith('.pdf'));
assert(!/[\x00-\x1f]/.test(viewer.safePdfName('a\x01b\nc.pdf')));
assert.equal(viewer.MAX_PDF_SAVE_BYTES, 512 * 1024 * 1024);

const parent = source('DaliNiraPdfjsParent.sys.mjs');
assert.match(parent, /from "resource:\/\/pdf\.js\/PdfjsParent\.sys\.mjs"/);
assert.match(parent, /export class PdfjsParent extends/);
for (const name of ['_saveURL', '_hookupEventListeners', '_removeEventListener', '_updateControlState', '_updateMatchesCount'])
  assert(parent.includes('\n  ' + name + '('), name);
assert.doesNotMatch(parent, /getTabBrowser|documentGlobal\.saveURL/);
assert.match(parent, /MAX_PDF_SAVE_BYTES/);
const core = source('core.js');
const find = core.slice(core.indexOf('function find(t, msg)'), core.indexOf('function clearFind'));
assert.match(find, /DngPdfViewer\.viewerFor\(/);
assert.match(core.slice(core.indexOf('function clearFind')), /DngPdfViewer\.clearFind\(/);
assert.match(tools, /function exportPdfBlob\(/);
assert.match(tools, /"pdf-save"/);
console.log('PASS: viewer save goes to an export file, find goes to pdf.js');

// ---- Task 3: a page's window.print() asks DaliNira ------------------------
const tabsJs = source('tabs.js');
const printBrowser = tabsJs.slice(tabsJs.indexOf('function printBrowser('), tabsJs.indexOf('const browser = display.document.createXULElement("browser")', tabsJs.indexOf('function printBrowser(')));
assert.match(printBrowser, /isForWindowDotPrint/);
assert.match(printBrowser, /ipcTabSend\([^)]*"print-requested"/);
assert.match(printBrowser, /DngPageTools\.enabled/);
assert.match(printBrowser, /NS_ERROR_ABORT/);
console.log('PASS: window.print() becomes print-requested; Gecko never opens its own preview');

// ---- Task 5: a Tor host never enables the viewer, whatever user.js says ----
const torElse = host.slice(host.indexOf('DngPdfViewer.install()'), host.indexOf('DaliNiraHostRegistry.registerController'));
assert.match(torElse, /\} else \{[\s\S]{0,160}?Services\.prefs\.setBoolPref\("pdfjs\.disabled", true\);/);
console.log('PASS: Tor mode forces pdfjs.disabled');
