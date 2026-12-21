/* The PDF viewer (Gecko's pdf.js) in the DaliNira host: its actor
 * definition and the rules the host applies around it. Pure data and
 * functions, so node tests read them without Gecko.
 *
 * Firefox registers the "Pdfjs" actor in DesktopActorRegistry and calls
 * PdfJs.init() from BrowserGlue; the host loads neither, so pdfviewer.js does
 * both. The parent side is DaliNira's subclass of Firefox's PdfjsParent: the
 * methods that reach into a Firefox window (save, the find bar) go to
 * DaliNira instead. The viewer itself runs in the page's sandboxed content
 * process; PDF scripting and XFA forms stay off.
 */

export const PDF_ACTOR = "Pdfjs";

export const PDF_ACTOR_DEFINITION = Object.freeze({
  parent: Object.freeze({ esModuleURI: "chrome://dng/content/DaliNiraPdfjsParent.sys.mjs" }),
  child: Object.freeze({ esModuleURI: "resource://pdf.js/PdfjsChild.sys.mjs" }),
  allFrames: true,
  includeChrome: false,
  messageManagerGroups: Object.freeze(["browsers"]),
});

// Never changed at run time: no script inside a PDF, no XFA forms.
export const HARDENED_PREFS = Object.freeze({
  "pdfjs.enableScripting": false,
  "pdfjs.enableXfa": false,
});

// The viewer's own download: a larger PDF is not written.
export const MAX_PDF_SAVE_BYTES = 512 * 1024 * 1024;

// nsITypeAheadFind results as pdf.js reports them.
const FIND_NOTFOUND = 1;
const FIND_PENDING = 3;
const MAX_MATCHES = 1000000;

// DaliNira's find command (core.js find: text, backwards, caseSensitive,
// again) as the find bar event pdf.js handles (PDFJS:Child:handleEvent).
export function findEventFor(msg) {
  return {
    type: msg.again ? "findagain" : "find",
    detail: {
      query: String(msg.text),
      caseSensitive: !!msg.caseSensitive,
      entireWord: false,
      highlightAll: true,
      findPrevious: !!msg.backwards,
      matchDiacritics: false,
    },
  };
}

// A pdf.js find result as DaliNira's find-result fields; null while pdf.js
// is still searching (the final result follows).
export function findResultFor(data) {
  if (data?.result === FIND_PENDING) return null;
  const count = data?.matchesCount ?? {};
  let total = Number(count.total);
  total = total === -1 ? MAX_MATCHES : Math.min(Math.max(Number.isFinite(total) ? total : 0, 0), MAX_MATCHES);
  const current = Math.min(Math.max(Number(count.current) || 0, 0), total);
  return { current, total, found: data?.result !== FIND_NOTFOUND && total > 0 };
}

// The suggested name of a saved PDF: one path component, no control
// characters, at most 255 characters, ending in ".pdf".
export function safePdfName(name) {
  let base = String(name ?? "").replace(/[\x00-\x1f\x7f/\\]/g, "_").trim();
  if (!base) return "document.pdf";
  if (!/\.pdf$/i.test(base)) base += ".pdf";
  if (base.length > 255) base = base.slice(0, 251) + ".pdf";
  return base;
}
