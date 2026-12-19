/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at http://mozilla.org/MPL/2.0/. */

// The Gecko runtime is built as the "browser" app, so the GRE's
// WebNavigation.sys.mjs registers itself with Firefox's ClickHandlerParent when
// the first webNavigation listener is added. The DaliNira host has no Firefox
// front end: without this module that import threw before the listener was
// stored, so no extension ever received webNavigation events (uBO's site
// scriptlets were never registered and fresh YouTube loads showed ads).
//
// The host does not register Firefox's ClickHandler actors, so link clicks
// carry no "link" transition qualifier; the listener set is kept only so the
// GRE caller works unchanged.
const contentClickListeners = new Set();

export class ClickHandlerParent {
  static addContentClickListener(listener) {
    contentClickListeners.add(listener);
  }

  static removeContentClickListener(listener) {
    contentClickListeners.delete(listener);
  }
}
