# DaliNira Browser 9.0.2

Released on 7 December 2026.

DaliNira Browser 9.0.2 is a maintenance release. It makes native Wayland work
in the installed packages, moves Find in Page from the toolbar into the menu,
and fixes repeated page translation.

## Native Wayland

- In 9.0.1 the installed packages showed blank or unresponsive pages on
  Wayland desktops (the New Tab page low resolution and not clickable, pages
  blank again after switching windows), while development builds worked. The
  published Gecko runtime lacked the Wayland frame seal
  (`dng_frame_seal_manager_v1`) that DaliNira's native Wayland compositor
  needs; only development runtimes had it.
- The Gecko runtime is now built with the frame seal: the patch is part of
  the reproducible build recipe (`packaging/gecko-esr/patches`, hash-pinned
  and applied without fuzz), and the runtime is rebuilt and published again.
- DaliNira checks the Gecko runtime at start-up. With the frame seal it uses
  native Wayland; without it, it uses the X11 transport (XWayland) instead of
  showing blank pages. `DALINIRA_NATIVE_WAYLAND=0` still forces X11 and
  `DALINIRA_NATIVE_WAYLAND=force` still forces native Wayland. Tor tabs need
  native Wayland, as before.

## Find in Page

- The Find in Page button is removed from the toolbar; Find in Page stays in
  the menu and on Ctrl+F. The find bar opens below the toolbar.

## Translation

- Translating a page again after in-page navigation no longer shows the same
  language on both sides and does nothing: the page's original text is used
  to detect the language, a new translation restores the original text first,
  and changes of only the URL fragment keep an existing translation.

## Development

- Development builds (`npm start`) use the same reviewed Gecko runtime as the
  packages when none is configured or the configured one is missing (a fresh
  clone or a reinstalled system): `scripts/fetch-gecko-runtime.sh` downloads
  the archive pinned in `packaging/gecko-runtime.pin`, checks its SHA-256 and
  the release manifest, and keeps it in `~/.cache/dalinira/gecko-runtime`.
