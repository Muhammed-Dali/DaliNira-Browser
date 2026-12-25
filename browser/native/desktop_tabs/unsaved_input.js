(function (document, canReadFrame = () => true, countChoices = true) {
  // countChoices: whether a checkbox, radio button or list that differs from
  // its default counts. The Gecko host leaves them out here and judges them
  // itself, as it knows which of them the page's own script made.
  // reCAPTCHA and hCaptcha put their answer in a hidden text area on every page
  // that loads them; nobody typed it.
  const captchaAnswer = (el) =>
    ['g-recaptcha-response', 'h-captcha-response'].includes(el.name) && !el.getClientRects().length;
  const changed = (doc) => {
    for (const el of doc.querySelectorAll('input, textarea, select')) {
      if (el.disabled) continue;
      const tag = el.tagName;
      if (!countChoices && (tag === 'SELECT' || ['checkbox', 'radio'].includes(el.type))) continue;
      if (tag === 'TEXTAREA') {
        if (el.value !== el.defaultValue && !captchaAnswer(el)) return true;
      } else if (tag === 'SELECT') {
        const options = el.options;
        if (el.multiple) {
          for (let i = 0; i < options.length; ++i)
            if (options[i].selected !== options[i].defaultSelected) return true;
        } else {
          // Without a "selected" attribute the first option is the default.
          let initial = -1;
          for (let i = 0; i < options.length; ++i) if (options[i].defaultSelected) initial = i;
          if (initial < 0 && options.length) initial = 0;
          if (el.selectedIndex !== initial) return true;
        }
      } else {
        const type = (el.type || '').toLowerCase();
        if (type === 'checkbox' || type === 'radio') {
          if (el.checked !== el.defaultChecked) return true;
        } else if (type === 'file') {
          if (el.files && el.files.length) return true;
        } else if (!['hidden', 'submit', 'button', 'reset', 'image'].includes(type)) {
          if (el.value !== el.defaultValue) return true;
        }
      }
    }
    for (const frame of doc.querySelectorAll('iframe')) {
      try { if (frame.contentDocument && canReadFrame(frame.contentDocument) && changed(frame.contentDocument)) return true; } catch (e) {}
    }
    return false;
  };
  try { return changed(document); } catch (e) { return null; }
})
