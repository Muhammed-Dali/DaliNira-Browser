/* What one document is being used for, for DaliNira's tab archive: audio or
 * video that plays or is paused part-way, and open page dialogs. Two booleans
 * go to the host, nothing about the page's content.
 *
 * Gecko's MediaController leaves out silent, very short and stream media, so
 * the players are watched here. Every player in a document, also inside a
 * shadow tree, announces itself with UAWidgetSetupOrChange (as Firefox's
 * picture-in-picture finds them).
 */
const MEDIA_EVENTS = ["playing", "pause", "ended", "emptied", "seeked", "error"];

export class DaliNiraTabUseChild extends JSWindowActorChild {
  known = new WeakSet();
  inUse = new Set();
  dialogs = 0;
  reported = { media: false, dialog: false };

  handleEvent(event) {
    switch (event.type) {
      case "DOMWillOpenModalDialog":
        this.dialogs++;
        break;
      case "DOMModalDialogClosed":
        this.dialogs = Math.max(0, this.dialogs - 1);
        break;
      default:
        if (!this.contentWindow?.HTMLMediaElement.isInstance(event.target)) return;
        this.updateMedia(event.target);
    }
    this.report();
  }
  updateMedia(media) {
    if (!this.known.has(media)) {
      this.known.add(media);
      // On the player itself: it may leave the document while it plays.
      for (const type of MEDIA_EVENTS) media.addEventListener(type, this, { mozSystemGroup: true });
    }
    const paused = media.paused && media.isConnected && media.currentTime > 0;
    if (!media.ended && !media.error && (!media.paused || paused)) this.inUse.add(media);
    else this.inUse.delete(media);
  }
  report() {
    const state = { media: this.inUse.size > 0, dialog: this.dialogs > 0 };
    if (state.media === this.reported.media && state.dialog === this.reported.dialog) return;
    this.reported = state;
    this.sendAsyncMessage("TabUse:State", state);
  }
}
