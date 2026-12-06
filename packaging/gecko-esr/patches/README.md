# DaliNira Gecko patches

`tools/build_gecko_esr.sh` applies the patches listed in `series`, in order,
after extracting the hash-pinned Firefox ESR source archive. Each `series`
line is `SHA256  FILE`: a patch whose hash differs is refused, and every hunk
must apply exactly (`patch --fuzz=0`), so Build A and Build B patch the same
source.

| Patch | Purpose |
| --- | --- |
| `0001-dalinira-wayland-frame-seal-v2.patch` | `dng_frame_seal_manager_v1`: the Wayland frame seal that DaliNira's private native-Wayland compositor needs to show pages. Without it DaliNira falls back to the X11 transport (XWayland). |

The attestation in `../REPRODUCIBLE-BUILDS.md` records the earlier unpatched
runtime (2026-12-03). A patched runtime needs new Build A / Build B
attestations, a new `packaging/gecko-release.json`, and a new
`packaging/gecko-runtime.pin`.
