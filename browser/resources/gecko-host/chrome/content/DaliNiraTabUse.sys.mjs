/* What each tab is being used for, from its documents' DaliNiraTabUse actors:
 * { mediaInUse, dialogOpen } of the tab's state report. DaliNira's tab archive
 * leaves such a tab open; mediaInUse never influences tab sleeping. */
const active = new Map();  // actor -> { media, dialog }, only documents with either

function frames(tab) {
  const found = { media: false, dialog: false };
  for (const [actor, state] of active) {
    let windowGlobal = null;
    try { windowGlobal = actor.manager; } catch (e) {}  // being destroyed
    const context = windowGlobal?.browsingContext;
    // Not a document that was left and waits for "back".
    if (!context || context.currentWindowGlobal !== windowGlobal || context.top?.embedderElement !== tab.browser) continue;
    found.media ||= state.media;
    found.dialog ||= state.dialog;
  }
  return found;
}

export const DaliNiraTabUse = {
  update(actor, media, dialog) {
    if (media || dialog) active.set(actor, { media, dialog });
    else active.delete(actor);
  },
  of(tab) {
    // Asleep, or waking up: the answer its page had. A paused video put to
    // sleep is still a paused video.
    if (tab.lifecycleDiscarded || tab.lifecycleSaved) {
      return { mediaInUse: !!tab.tabUse?.mediaInUse, dialogOpen: false };
    }
    const context = tab.browser?.browsingContext;
    const documentId = context?.currentWindowGlobal?.innerWindowId;
    if (tab.tabUse?.documentId !== documentId) tab.tabUse = { documentId, player: false, sound: false };
    const use = tab.tabUse;
    const { media, dialog } = frames(tab);
    // Sound without a player in the page (new Audio()): only the controller
    // knows of it, and not whether it was paused or ended.
    if (media) use.player = true;
    if (context?.mediaController?.isPlaying) use.sound = true;
    use.mediaInUse = media || (use.sound && !use.player);
    return { mediaInUse: use.mediaInUse, dialogOpen: dialog };
  },
};
