/* PDF viewer (pdf.js). PDFs open in their tab instead of the download
 * dialog while DaliNira's "Open PDFs in DaliNira" setting is on: it arrives
 * as the live pref pdfjs.disabled (page-tools.js), which this module follows.
 * The host default keeps the viewer off until then. Never installed in Tor
 * mode (host.js).
 */
"use strict";
const DngPdfViewer = (() => {
  const { PDF_ACTOR, PDF_ACTOR_DEFINITION, HARDENED_PREFS, findEventFor } =
    ChromeUtils.importESModule("chrome://dng/content/DaliNiraPdfViewer.sys.mjs");
  let installed = false;
  let PdfJs = null;

  // pdf.js only takes a PDF when application/pdf is "handled internally"
  // without asking (PdfJs._isDefault); the host's always-ask default would
  // otherwise send it to the download dialog.
  function applyEnabled(enabled) {
    if (!installed) return;
    try {
      if (enabled) {
        const mime = Cc["@mozilla.org/mime;1"].getService(Ci.nsIMIMEService)
          .getFromTypeAndExtension("application/pdf", "pdf");
        mime.preferredAction = Ci.nsIHandlerInfo.handleInternally;
        mime.alwaysAskBeforeHandling = false;
        Cc["@mozilla.org/uriloader/handler-service;1"].getService(Ci.nsIHandlerService).store(mime);
      } else PdfJs._unbecomeHandler();  // back to the download dialog, as Firefox does
      PdfJs.checkIsDefault();
    } catch (e) {
      console.error("DaliNira: the PDF viewer could not be switched", e);
    }
  }

  function install() {
    if (installed) return;
    try {
      const defaults = Services.prefs.getDefaultBranch("");
      for (const [name, value] of Object.entries(HARDENED_PREFS)) defaults.setBoolPref(name, value);
      ChromeUtils.registerWindowActor(PDF_ACTOR, PDF_ACTOR_DEFINITION);
      ({ PdfJs } = ChromeUtils.importESModule("resource://pdf.js/PdfJs.sys.mjs"));
      PdfJs.init(false);
      installed = true;
    } catch (e) {
      console.error("DaliNira: the PDF viewer is unavailable", e);
      return;
    }
    applyEnabled(!Services.prefs.getBoolPref("pdfjs.disabled", true));
  }

  // ---- The viewer's find and save (DaliNiraPdfjsParent.sys.mjs) -----------

  // The open viewer of each tab browser, while its document shows a PDF.
  const viewers = new WeakMap();
  function register(browser, actor) {
    if (browser) viewers.set(browser, actor);
  }
  function unregister(browser, actor) {
    if (browser && viewers.get(browser) === actor) viewers.delete(browser);
  }
  function viewerFor(browser) {
    return (browser && viewers.get(browser)) || null;
  }
  // DaliNira's find bar, as the find bar events pdf.js handles itself.
  function find(actor, msg) {
    try { actor.sendAsyncMessage("PDFJS:Child:handleEvent", findEventFor(msg)); } catch (e) {}
  }
  function clearFind(browser) {
    const actor = viewerFor(browser);
    if (!actor) return;
    try { actor.sendAsyncMessage("PDFJS:Child:handleEvent", { type: "findbarclose", detail: null }); } catch (e) {}
  }
  function reportFind(browser, result) {
    const t = DngTabs.tabForBrowser(browser);
    if (t) DngCore.reportFindResult(t, result);
  }
  function save(browser, bytes, name) {
    const t = DngTabs.tabForBrowser(browser);
    if (t) DngPageTools.exportPdfBlob(t, bytes, name);
  }
  function saveLink(browser, url) {
    const t = DngTabs.tabForBrowser(browser);
    if (!t) return;
    try { DngCore.saveLink(t, url); } catch (e) {}
  }

  return { install, applyEnabled, get installed() { return installed; },
    register, unregister, viewerFor, find, clearFind, reportFind, save, saveLink };
})();
window.DngPdfViewer = DngPdfViewer;
