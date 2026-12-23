import { checkUnsavedInput } from "chrome://dng/content/UnsavedInput.sys.mjs";

/* Text the user typed into this document and that is still there. The shared
 * check (unsaved_input.js) compares a form field with its default value. That
 * misses rich text editors, fields inside components (shadow DOM), pages that
 * keep the default value equal to the text, and frames of other sites. So
 * each field the user types into is remembered here, with what it held before.
 * Only the answer leaves this process, never any text. */

// These take the text out of a hidden field and draw it themselves.
const CODE_EDITORS = ".CodeMirror, .ace_editor, .monaco-editor";
const isFormField = el => ["input", "textarea", "select"].includes(el.localName);
const holdsText = el => el.localName === "textarea" ||
  (el.localName === "input" && !["checkbox", "radio", "file", "submit", "button", "reset", "image", "hidden"].includes(el.type));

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
    const field = fieldOf(event.composedTarget);
    if (!field || this.typed.has(field)) return;
    // Text that came without any earlier event is already in the field.
    const late = event.type === "input";
    this.typed.set(field, !late ? contentOf(field) : isFormField(field) && holdsText(field) ? field.defaultValue : "");
  }

  receiveMessage(message) {
    if (message.name !== "TypedText:Left" || !this.manager.isCurrentGlobal || !this.document)
      throw new Error("stale-document");
    return this.typedTextLeft();
  }

  typedTextLeft() {
    const removed = new Set();
    for (const [field, before] of this.typed) {
      if (isFormField(field) && !holdsText(field)) {
        // A choice, not text: the shared rule, for this one field.
        const only = { querySelectorAll: selector => selector === "iframe" ? [] : [field] };
        if (field.isConnected && checkUnsavedInput(only) !== false) return true;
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
