/* Parent-process receiver for Gecko EME status notifications (drm-v1).
 *
 * Receives sanitized `{ status, keySystem }` events from
 * DaliNiraEncryptedMediaChild and forwards them to the session controller's
 * DngDrm service. Never touches web content or enables DRM silently.
 */
import { DaliNiraHostRegistry } from "chrome://dng/content/DaliNiraHostRegistry.sys.mjs";

export class DaliNiraEncryptedMediaParent extends JSWindowActorParent {
  receiveMessage(message) {
    if (message.name !== "DaliNiraEME:Request") {
      return;
    }
    const top = this.browsingContext?.top;
    const browser = top?.embedderElement;
    if (!browser) {
      return;
    }
    const data = message.data;
    if (!data || typeof data !== "object") {
      return;
    }
    const status = typeof data.status === "string" ? data.status.slice(0, 64) : "";
    const keySystem = typeof data.keySystem === "string" ? data.keySystem.slice(0, 128) : "";
    if (!status) {
      return;
    }
    const drm = DaliNiraHostRegistry.service("DngDrm");
    drm?.onMediaKeysRequest(browser, top.currentWindowGlobal, keySystem, status);
  }
}
