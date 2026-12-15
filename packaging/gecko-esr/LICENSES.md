# Licenses and Legal Attributions — DaliNira Dedicated Gecko ESR Runtime

Runtime Version: Firefox ESR 153.9.0esr
Distribution ID: `org.dalinira`
Mercurial SourceStamp: `f358a201fbf6d2eac0fbb60c7b3cc5a44a864fc2`

## 1. Primary License: Mozilla Public License Version 2.0 (MPL-2.0)

The majority of the Gecko engine source code, the Mozilla toolkit, and associated modules are licensed under the Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed with this file, You can obtain one at https://mozilla.org/MPL/2.0/.

Under Section 3 of MPL-2.0:
- Any Modifications to MPL-covered files made by DaliNira Browser must be made available under the terms of MPL-2.0.
- This dedicated Gecko runtime build applies one DaliNira modification to the upstream Mozilla Firefox ESR 153.9.0esr source code. It is `packaging/gecko-esr/patches/0001-dalinira-wayland-frame-seal-v2.patch`, the Wayland frame seal protocol, published under MPL-2.0 in this repository and pinned by `packaging/gecko-esr/patches/series`. Apart from that patch, `mozconfig` enables official compile-time options only.
- The unmodified upstream source archive has SHA-256 `ddfc6ee6a3c1ee1af70630a09e1273325dfaec3de3ee42dd56e0c5397b04fd56`.

## 2. DaliNira Browser License

The DaliNira Browser native application (wrapper, UI, password vault, blocker, and embedder adapter) is distributed under the GNU General Public License Version 3 (GPL-3.0-only). In accordance with MPL-2.0 Section 3.3 (Larger Works), the DaliNira native application and the Gecko runtime communicate via authenticated out-of-process IPC sockets (`host.sock`), preserving license boundaries between GPL-3.0 and MPL-2.0.

## 3. Bundled Third-Party Components and Libraries

The Gecko ESR runtime bundles and statically or dynamically links specific third-party libraries, each governed by its respective open-source license:

1. **NSS (Network Security Services) & NSPR**:
   - License: MPL-2.0
   - Components: `libnss3.so`, `libnssutil3.so`, `libsmime3.so`, `libssl3.so`, `libnspr4.so`, `libplc4.so`, `libplds4.so`, `libsoftokn3.so`, `libfreeblpriv3.so`.

2. **SQLite**:
   - License: Public Domain (`libmozsqlite3.so`).

3. **FFmpeg / Codec Wrappers**:
   - Components: `libmozavcodec.so`, `libmozavutil.so`, `libgkcodecs.so`.
   - License: LGPL 2.1 or later.
   - Compliance: Statically linked or bundled LGPL code provides object code and build recipe allowing relinking against modified libraries.

4. **RLBox WASI Sandboxed Libraries**:
   - Graphite2 (SIL OFL 1.1 / LGPL 2.1+)
   - Ogg (BSD-3-Clause)
   - Hunspell (MPL-1.1 / GPL-2.0 / LGPL-2.1)
   - Expat (MIT)
   - WOFF2 (Brotli / Apache-2.0)
   - SoundTouch (LGPL-2.1)
   - Compiled to WebAssembly via `wasi-sysroot` and executed via sandboxed WASM bounds checking.

5. **Twemoji Mozilla Font**:
   - Path: `fonts/TwemojiMozilla.ttf`
   - License: Creative Commons Attribution 4.0 International (CC-BY-4.0) and SIL Open Font License 1.1.
   - Copyright Twitter, Inc. and other contributors.

6. **ClearKey Content Decryption Module**:
   - Path: `gmp-clearkey/0.1/`
   - License: BSD-2-Clause / Mozilla Public License.

## 4. Trademark and Distribution Notice

- Mozilla, Firefox, and the Firefox logo are trademarks of the Mozilla Foundation.
- This runtime build is an unofficial, dedicated build created specifically for DaliNira Browser (`--with-distribution-id=org.dalinira`).
- `MOZILLA_OFFICIAL` is unset; no trademark affiliation, endorsement, or sponsorship by the Mozilla Foundation is asserted.

