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
