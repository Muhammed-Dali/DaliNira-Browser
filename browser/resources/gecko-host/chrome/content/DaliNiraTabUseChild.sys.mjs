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

/* Whether a player of the document runs right now, muted ones included, for
 * page-swap.js (which registers this actor only with page-swap-v1). A paused
 * player is not running, however far it got; one that waits for data is.
 *
 * Gecko (HTMLMediaElement.cpp, 153.9) queues "play", "pause" or "emptied" at
 * every change of `paused`, and pauses a player that ends or leaves the page,
 * so `paused` alone says it. Putting a tab to sleep stops its timers, not its
 * players or these events.
 */
const PLAYING_EVENTS = ["play", "playing", "pause", "emptied"];

export class DaliNiraTabPlayingChild extends JSWindowActorChild {
  known = new WeakSet();
  running = new Set();
  reported = false;

  handleEvent(event) {
    const media = event.target;
    if (!this.contentWindow?.HTMLMediaElement.isInstance(media)) return;
    if (!this.known.has(media)) {
      this.known.add(media);
      for (const type of PLAYING_EVENTS) media.addEventListener(type, this, { mozSystemGroup: true });
    }
    if (media.paused) this.running.delete(media);
    else this.running.add(media);
    const playing = this.running.size > 0;
    if (playing === this.reported) return;
    this.reported = playing;
    this.sendAsyncMessage("TabPlaying:State", { playing });
  }
}
