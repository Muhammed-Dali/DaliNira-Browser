import { checkUnsavedInput } from "chrome://dng/content/UnsavedInput.sys.mjs";

/* Text the user typed into this document and that is still there. The shared
 * check (unsaved_input.js) compares a form field with its default value. That
 * misses rich text editors, fields inside components (shadow DOM), pages that
 * keep the default value equal to the text, and frames of other sites. So
 * each field the user types into is remembered here, with what it held before.
 * A choice (checkbox, radio button, list) that differs from its default counts,
 * unless the page's own script provably made it so: nobody has used the tab, or
 * the choice was already so at the first action, still is, and nobody answered
 * it since. Not known counts.
 * Only the answer leaves this process, never any text. */

// These take the text out of a hidden field and draw it themselves.
const CODE_EDITORS = ".CodeMirror, .ace_editor, .monaco-editor";
const isFormField = el => ["input", "textarea", "select"].includes(el.localName);
const holdsText = el => el.localName === "textarea" ||
  (el.localName === "input" && !["checkbox", "radio", "file", "submit", "button", "reset", "image", "hidden"].includes(el.type));

const CHOICES = "select, input[type=checkbox], input[type=radio]";
const isChoice = el => el?.localName === "select" || (el?.localName === "input" && ["checkbox", "radio"].includes(el.type));
const chosenIn = el => el.localName === "select"
  ? JSON.stringify(Array.from(el.selectedOptions, option => [option.index, option.value])) : String(el.checked);
// The shared rule, for one field that holds no text.
const differs = el =>
  checkUnsavedInput({ querySelectorAll: selector => selector === "iframe" ? [] : [el] }) !== false;

// Shared by the documents of this process: an action in one frame can change
// a choice in another.
const actions = new WeakMap();  // document -> what differed at the first action: { values, anew }
const answered = new WeakSet();  // choices that got an "input" event, by the user or a script's click()

// Whether nothing can have been filled in again: Gecko does that silently
// after a reload and a step in history, in the frames of the page too.
function loadedAnew(document) {
  let known = false;
  for (let context = document.defaultView?.browsingContext; context?.docShell; context = context.parent) {
    const type = context.window.performance?.getEntriesByType("navigation")[0]?.type;
    if (type && type !== "navigate") return false;
    known ||= !!type;
  }
  return known;
}

function fieldOf(target) {
  if (target?.nodeType !== 1) return null;
  const codeEditor = target.closest(CODE_EDITORS);
  if (codeEditor) return codeEditor;
  if (isFormField(target)) return target;
  if (target.ownerDocument.designMode === "on") return target.ownerDocument.body;
  if (!target.isContentEditable) return null;
  let host = target;
  while (host.parentElement?.isContentEditable) host = host.parentElement;
  return host;
}

// What a field holds: its text, and how many pictures and the like.
function contentOf(el) {
  if (isFormField(el)) return holdsText(el) ? el.value : "";
  const text = el.textContent.replace(/[\u200b\ufeff]/g, "").trim();
  const media = el.querySelectorAll("img, video, audio, canvas").length;
  return text || media ? media + ":" + text : "";
}

function* fieldsIn(root) {
  for (const el of root.querySelectorAll("*")) {
    if (isFormField(el) || el.isContentEditable) yield el;
    if (el.openOrClosedShadowRoot) yield* fieldsIn(el.openOrClosedShadowRoot);
  }
}

export class DaliNiraTypedTextChild extends JSWindowActorChild {
  typed = new Map();  // field -> what it held before the user's first key

  // Before the page sees the event, so before the text changes.
  handleEvent(event) {
    if (!event.isTrusted) return;
    if (!["pointerdown", "click"].includes(event.type)) this.rememberField(event);
    const target = event.composedTarget;
    if (event.type === "input" && isChoice(target)) answered.add(target);
    else if (!actions.has(this.document)) this.firstAction(event.type, target);
  }

  // The tab's documents that the page's own script can reach.
  reachable() {
    const principal = this.document.nodePrincipal;
    return this.browsingContext.top.getAllBrowsingContextsInSubtree()
      .map(context => context.docShell && context.window?.document)
      .filter(document => document && principal.subsumesConsideringDomain(document.nodePrincipal));
  }

  // Once per document. What differs now is the page's own doing, unless
  // someone may have acted before: in a document that has its record already,
  // or in a frame of another site, whose actions are not seen here.
  firstAction(type, target) {
    const documents = this.reachable();
    const first = !documents.some(document => actions.has(document)) &&
      documents.length === this.browsingContext.top.getAllBrowsingContextsInSubtree().length;
    for (const document of documents) {
      if (actions.has(document)) continue;
      const values = new WeakMap();
      // Gecko changes a checkbox before anyone hears of the click on it.
      const flipped = type === "click" ? target : null;
      if (first)
        for (const el of document.querySelectorAll(CHOICES)) if (el !== flipped && differs(el)) values.set(el, chosenIn(el));
      actions.set(document, { values, anew: loadedAnew(document) });
    }
  }

  rememberField(event) {
    const field = fieldOf(event.composedTarget);
    if (!field || this.typed.has(field)) return;
    // Text that came without any earlier event is already in the field.
    const late = event.type === "input";
    this.typed.set(field, !late ? contentOf(field) : isFormField(field) && holdsText(field) ? field.defaultValue : "");
  }

  receiveMessage(message) {
    if (message.name !== "TypedText:Left" || !this.manager.isCurrentGlobal || !this.document)
      throw new Error("stale-document");
    return this.inputLeft(message.data?.wokenClean === true);
  }

  // used: someone did something in this document. ifUsed: a choice counts if
  // someone did in any frame of the tab; only the parent sees them all.
  inputLeft(wokenClean) {
    const answer = { left: false, ifUsed: false,
      used: actions.has(this.document) || this.contentWindow.navigator.userActivation.hasBeenActive };
    const counts = (el, record, anew) => {
      if (el.disabled) return false;
      if (record?.values.has(el) && record.values.get(el) !== chosenIn(el)) return true;
      if (!differs(el)) return false;
      if (answered.has(el) || !anew) return true;
      if (record) return !record.values.has(el);
      answer.ifUsed = true;
      return false;
    };
    const judged = document => {
      const record = actions.get(document);
      const anew = (wokenClean && document === this.document) || (record ? record.anew : loadedAnew(document));
      return el => counts(el, record, anew);
    };
    // As the shared check does: the page and the frames it can read.
    const documents = this.browsingContext === this.browsingContext.top ? this.reachable() : [];
    answer.left = this.typedTextLeft(judged(this.document)) ||
      documents.some(document => Array.from(document.querySelectorAll(CHOICES)).some(judged(document)));
    return answer;
  }

  typedTextLeft(choiceCounts) {
    const removed = new Set();
    for (const [field, before] of this.typed) {
      if (isFormField(field) && !holdsText(field)) {
        if (field.isConnected && (isChoice(field) ? choiceCounts(field) : differs(field))) return true;
        continue;
      }
      const now = contentOf(field);
      // An editor that is empty again was sent or cleared.
      if (now === before || (!now && !isFormField(field))) continue;
      if (field.isConnected) return true;
      if (now) removed.add(now);
    }
    // The page may have rebuilt an editor around the same text.
    if (removed.size)
      for (const field of fieldsIn(this.document)) if (removed.has(contentOf(field))) return true;
    return false;
  }
}
