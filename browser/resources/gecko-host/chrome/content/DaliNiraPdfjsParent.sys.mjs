/* The parent side of the PDF viewer (pdf.js) in the DaliNira host: Firefox's
 * PdfjsParent, except for the methods that reach into a Firefox window,
 * which has no tab browser, find bar or saveURL here.
 *
 * - Save (the viewer's download button): the PDF's bytes (a blob: URL of the
 *   viewer, so edits and blob PDFs such as WhatsApp Web's are kept) go to an
 *   export file; DaliNira moves it to the downloads folder (pdf-save).
 * - Find: DaliNira's find bar drives pdf.js's own search (pdfviewer.js and
 *   core.js find); pdf.js's results go back as DaliNira's find-result.
 * Everything else (preferences, the context menu, telemetry no-ops) is
 * Firefox's own.
 */
import { PdfjsParent as FirefoxPdfjsParent } from "resource://pdf.js/PdfjsParent.sys.mjs";
import { NetUtil } from "resource://gre/modules/NetUtil.sys.mjs";
import { DaliNiraHostRegistry } from "chrome://dng/content/DaliNiraHostRegistry.sys.mjs";
import { MAX_PDF_SAVE_BYTES, findResultFor, safePdfName } from "chrome://dng/content/DaliNiraPdfViewer.sys.mjs";

function viewerService() {
  return DaliNiraHostRegistry.service("DngPdfViewer");
}

export class PdfjsParent extends FirefoxPdfjsParent {
  _saveURL(aMsg) {
    const { blobUrl, originalUrl, filename } = aMsg.data ?? {};
    const browser = this.browser;
    const done = () => {
      if (typeof blobUrl === "string" && blobUrl.startsWith("blob:")) {
        try { URL.revokeObjectURL(blobUrl); } catch (e) {}
      }
      Services.obs.notifyObservers(null, "pdfjs:saveComplete");
    };
    if (typeof blobUrl !== "string" || !blobUrl.startsWith("blob:")) {
      viewerService()?.saveLink(browser, originalUrl);
      done();
      return;
    }
    let channel = null;
    try {
      channel = NetUtil.newChannel({ uri: blobUrl, loadUsingSystemPrincipal: true });
    } catch (e) {
      done();
      return;
    }
    NetUtil.asyncFetch(channel, (stream, status) => {
      try {
        if (!Components.isSuccessCode(status)) return;
        const size = stream.available();
        if (size <= 0 || size > MAX_PDF_SAVE_BYTES) return;
        const bytes = new Uint8Array(NetUtil.readInputStream(stream, size));
        viewerService()?.save(browser, bytes, safePdfName(filename));
      } catch (e) {
        console.error("DaliNira: the PDF could not be saved", e);
      } finally {
        try { stream?.close(); } catch (e) {}
        done();
      }
    });
  }

  // Firefox binds the find bar of the tab; here DaliNira's find bar reaches
  // this viewer through pdfviewer.js.
  _hookupEventListeners(aBrowser) {
    this._boundToFindbar = true;
    viewerService()?.register(aBrowser, this);
    return true;
  }

  _removeEventListener() {
    if (this._boundToFindbar) viewerService()?.unregister(this.browser, this);
    this._boundToFindbar = null;
  }

  _updateControlState(aMsg) {
    const data = aMsg.data ?? {};
    const result = findResultFor({ result: data.result, matchesCount: data.matchesCount });
    if (result) viewerService()?.reportFind(this.browser, result);
  }

  _updateMatchesCount(aMsg) {
    const result = findResultFor({ result: 0, matchesCount: aMsg.data });
    if (result) viewerService()?.reportFind(this.browser, result);
  }
}
