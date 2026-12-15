/* Meeting microphone (A1) and camera (C1): a document's microphone / camera
 * request and capture state,
 * handed to the session controller (DngCore), which asks DaliNira. */
import { DaliNiraHostRegistry } from "chrome://dng/content/DaliNiraHostRegistry.sys.mjs";
export class DaliNiraMediaWindowParent extends JSWindowActorParent {
  receiveMessage(message) {
    try {
      DaliNiraHostRegistry.service("DngCore").receiveMedia(this, message);
    } catch (e) {
      // No controller: a pending request is denied, never left waiting.
      if (message.name === "Media:Request") {
        try { this.sendAsyncMessage("Media:Deny", { callID: message.data?.callID }); } catch (e2) {}
      }
    }
  }
}
