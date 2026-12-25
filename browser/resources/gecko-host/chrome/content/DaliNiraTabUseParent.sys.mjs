/* A document's report for DaliNiraTabUse. */
import { DaliNiraTabUse } from "chrome://dng/content/DaliNiraTabUse.sys.mjs";

export class DaliNiraTabUseParent extends JSWindowActorParent {
  receiveMessage(message) {
    if (message.name === "TabUse:State") {
      DaliNiraTabUse.update(this, message.data?.media === true, message.data?.dialog === true);
    }
  }
  didDestroy() {
    DaliNiraTabUse.update(this, false, false);
  }
}

/* A document's report for DaliNiraTabUse.playing(). */
export class DaliNiraTabPlayingParent extends JSWindowActorParent {
  receiveMessage(message) {
    // Anything but a clear "no" counts as playing.
    if (message.name === "TabPlaying:State") DaliNiraTabUse.updatePlaying(this, message.data?.playing !== false);
  }
  didDestroy() {
    DaliNiraTabUse.updatePlaying(this, false);
  }
}
