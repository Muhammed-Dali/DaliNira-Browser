# Firefox ESR 153.9.0esr — upstream selection and source verification

Recorded on 2026-12-15 from measurements taken that day. The raw files are in `scratch/gecko-esr-153.9/upstream/` and were not edited.

This replaces the 153.7.0esr record of 2026-11-11. The configure-time findings in that record were all applied during the 153.7 migration:

- updater disabled with `MOZ_UPDATER: false`;
- host `MinVersion=153.0` / `MaxVersion=160.*`;
- flat `modules/AppConstants.sys.mjs`;
- the pinned Debian 12 builder toolchain.

## Version selection

`https://product-details.mozilla.org/1.0/firefox_versions.json`, fetched 2026-12-15, SHA-256 `5cc88773…cb25e`:

- `FIREFOX_ESR` = `153.9.0esr`;
- `FIREFOX_ESR_NEXT` = empty;
- the older line, `FIREFOX_ESR115`, = `115.47.0esr`.

The update from 153.7.0esr picks up two security advisories:

- **MFSA 2026-133 (ESR 153.8):** use-after-free fixes.
- **MFSA 2026-138 (ESR 153.9, published 2026-12-08, impact high):**
  - use-after-free fixes in the JavaScript GC and in DOM Navigation;
  - a New Tab privilege escalation;
  - an HTTP mitigation bypass.

  The sandbox escape listed in that advisory is in DLL Services, which is Windows-only.

## Source integrity (measured)

| Item | Result |
| --- | --- |
| Archive | `firefox-153.9.0esr.source.tar.xz`, 805,155,752 bytes |
| SHA-256 | `ddfc6ee6a3c1ee1af70630a09e1273325dfaec3de3ee42dd56e0c5397b04fd56` |
| SHA-512 | `fbb42164…c5317a23` (full value in `upstream/SHA512SUMS`) |
| Both equal the signed `SHA256SUMS` / `SHA512SUMS` entries | yes |
| Detached signature on the archive | GOODSIG, VALIDSIG |
| Signed sums files (SHA256SUMS, SHA512SUMS) | GOODSIG, VALIDSIG |
| Signing subkey | `827E658608679618CD349F93678E455D76767AA3` (signature date 2026-12-02) |
| Primary key | `14F26682D0916CDD81E37B6D61B7B526D98F0353`, "Mozilla Software Releases <release@mozilla.com>" |
| `sourcestamp.txt` | `20261202012535`, `mozilla-esr153` revision `f358a201fbf6d2eac0fbb60c7b3cc5a44a864fc2` |

The signatures were verified in an isolated, temporary GnuPG home; the user's keyring was not used. The signing subkey and primary key are the same ones that signed 153.7.0esr, and no revocation or expiry was reported. A reviewer should still confirm the primary fingerprint out of band.

## Patch compatibility

`packaging/gecko-esr/patches/0001-dalinira-wayland-frame-seal-v2.patch` applies to the 153.9.0esr source with `patch --fuzz=0`. Only line offsets were reported, all in `gfx/layers/wr/WebRenderBridgeParent.cpp`. The patch and its series pin are unchanged.
