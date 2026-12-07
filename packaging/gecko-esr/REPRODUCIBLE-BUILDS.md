# Gecko ESR 153.7.0esr — Reproducible Build Verification and Attestations

Date: 2026-12-07.
Source: Mozilla Firefox ESR 153.7.0esr (upstream source archive) plus the
hash-pinned DaliNira patch series `packaging/gecko-esr/patches/series`.
Archive SHA-256: `7f8715ee7de2cf36a156216a9b1c7f26d1653010e65793bb2fce66e12edb6ea0`
Mercurial SourceStamp: `a9effd9e521653405f0ffd311e8edf90bde92237`

## Status: full bit-for-bit reproducibility PROVEN (43 / 43 files + archive)

Two independent Linux x86_64 workers (**Build A** on a local CachyOS workstation and **Build B** on a GitHub Actions `ubuntu-24.04` runner) built the patched Gecko ESR 153.7.0esr runtime offline inside the exact same SHA-256-verified Debian 12 (`glibc 2.36`) rootfs using `bubblewrap --unshare-net` at the identical canonical work path `/var/tmp/dalinira-gecko-release`.

Comparison with `tools/attest_gecko_build.py compare` confirmed:
- **Runtime files**: `43 / 43` bit-for-bit identical (`onlyInA: []`, `onlyInB: []`, `differing: []`).
- **Runtime tree hash (`runtimeTreeSha256`)**: `46ab3f20b9d95597b1dc15f62b4a452dc287411ba7b1f672f405cfb712a36035` (identical across Build A, Build B, and `packaging/gecko-release.json`).
- **Deterministic runtime archive (`dalinira-gecko-runtime-153.7.0esr-x86_64.tar.zst`)**: `84,018,089` bytes, SHA-256 `87c66779c694200a76a833558a155c5b129d5f540f980a569edaca8ffcae1468` (byte-for-byte identical between Build A and Build B).
- **Shared toolchain record (`toolchain-record.json`)**: SHA-256 `46929fd5682693325e6da602042c6ec5e90bb758c099dd3c023ab917dbf87793` (byte-for-byte identical between Build A and Build B, and unchanged from the 2026-12-03 build).
- **GLIBC ABI ceiling**: Maximum symbol version across all 27 ELF binaries is `GLIBC_2.35`, compatible with Debian 12 (`glibc 2.36`) and newer Linux distributions.

## DaliNira patches

`tools/build_gecko_esr.sh` applies `packaging/gecko-esr/patches/series` after extracting the source archive; a patch whose SHA-256 differs from its series line is refused and every hunk must apply exactly (`patch --fuzz=0`). Both builds logged `applied 0001-dalinira-wayland-frame-seal-v2.patch`.

- `packaging/gecko-esr/patches/series` (SHA-256 `579e6b5821a09d089515af4d231f94de02930ace9d66fbc30e6d22d58d85e464`)
- `packaging/gecko-esr/patches/0001-dalinira-wayland-frame-seal-v2.patch` (SHA-256 `b609174b51d20c99dfe0ca1398c72ab8dc5e3f13f1402ad893bfd3f0d5df0d78`): the Wayland frame seal (`dng_frame_seal_manager_v1`) that DaliNira's native Wayland compositor needs. Compared with the 2026-12-03 runtime only `libxul.so` differs.

## Build Architecture and Pinned Inputs

Both independent builds executed `tools/run_gecko_esr_in_rootfs.sh` wrapping `tools/build_gecko_esr.sh --release <a|b> /var/tmp/dalinira-gecko-release` from DaliNira commit `b0691993dda2591c2e084596257441bbe1135ea9` (Build A from the identical uncommitted tree before that commit was made):

- **Builder rootfs**: Pinned Debian 12 (`bookworm`) exported deterministically as `gecko-esr-builder-debian12-x86_64.tar.zst` (SHA-256 `99765392b7a2f13de05bd2f37483745db5c9727ced269cd789f3375a243476f7`); Build B used the rootfs artifact of workflow run `46973557416`.
- **Isolation**: `bubblewrap` (`bwrap-unshare-net`) with `--unshare-net --unshare-ipc --unshare-uts --unshare-user --clearenv`, fixed hostname `dalinira-gecko-builder`, canonical workdir `/var/tmp/dalinira-gecko-release`, and canonical repo mount `/src/DaliNira`.
- **Clean environment**: `PATH=/usr/bin:/bin`, `LANG=C`, `LC_ALL=C`, `TZ=UTC`, `MOZ_BUILD_DATE=20261103000000`, `SOURCE_DATE_EPOCH=1793731867`.
- **Recipe**: `packaging/gecko-esr/mozconfig` (SHA-256 `1736b95a3e229bbcd27a2041d69922bdc6c27e3bf0f292c1b7381b717e135967`, unchanged) plus the patch series above.
- **Archive determinism**: `tar --sort=name --mtime=@1793731867 --owner=0 --group=0 --numeric-owner | zstd -T1 -19`.

## Independent Worker Provenance

| Field | Build A (Local Worker) | Build B (GitHub Actions Worker) |
| --- | --- | --- |
| `buildId` | `build-a-0d5d96cf3d21273c` | `build-b-887c722fd13ddd83` |
| `builderId` | `local-cachyos-i5-9300h` | `github-actions-ubuntu-24.04-run-47713440614-attempt-1` |
| `environmentId` | `local-9b556367-20261206T2133Z` | `gha-47713440614-1-b0691993dda2591c2e084596257441bbe1135ea9` |
| Host OS / Kernel | CachyOS / `7.3.7-2-cachyos` | Ubuntu 24.04.5 LTS / `7.0.0-1018-aws` |
| Workflow Run | Local isolated rootfs execution (not under the system health guard) | `Muhammed-Dali/DaliNira-Browser` Run `47713440614` (attempt 1) |
| Started (UTC) | `2026-12-06T21:34:56Z` | `2026-12-06T23:03:27Z` |
| Finished (UTC) | `2026-12-06T22:48:05Z` | `2026-12-07T00:18:36Z` |
| Exit status / release flag | `0` / `release: true` | `0` / `release: true` |
| `workerEnvironmentSha256` | `778aa46dec01bf102cf6ea3fe3f1e7f601fa13b38b910ba32ecd276f031d89e8` | `c8fe4be26d38b1f4ca25c080eeb2f0672f0dd936afe926d6f84ec4bc9145fccd` |
| `runtimeTreeSha256` | `46ab3f20b9d95597b1dc15f62b4a452dc287411ba7b1f672f405cfb712a36035` | `46ab3f20b9d95597b1dc15f62b4a452dc287411ba7b1f672f405cfb712a36035` |

## Verification Summary and Operator Review

1. **Bit-for-bit comparison**: `tools/attest_gecko_build.py compare` returned `identical: true` (`43 / 43` files) between Build A's runtime directory and Build B's archive-extracted runtime; `runtime-files` output of both is byte-identical.
2. **Archive integrity**: `SHA256SUMS`, `cmp` and `zstd -t` confirmed identical, uncorrupted archives (`87c66779c694200a76a833558a155c5b129d5f540f980a569edaca8ffcae1468`).
3. **Update policy and security invariants**: `modules/AppConstants.sys.mjs` contains `MOZ_UPDATER: false,`; `distribution/policies.json` is absent; no symlinks or special files exist.
4. **Functional check**: the installed DaliNira 9.0.1 with this runtime (`DALINIRA_GECKO_RUNTIME`) ran on a KDE Plasma Wayland session with Gecko on native Wayland (`GDK_BACKEND=wayland`) and rendered the New Tab page and a web page.
5. **Release gate**: `tools/check_gecko_release.py` passed against both Build A and Build B runtimes with `packaging/gecko-release.json`.
6. **Operator approval**: `productionEligible: true` takes effect when the project maintainer (Muhammed Dali) commits this record after reviewing the Build A and Build B outputs.

## Tracked Evidence Files

- `packaging/gecko-esr/source.sha256` (SHA-256 `b84dbea06f985f33dcd0ebc527af78a50e898d9c56d00c96cde1ef33ac3bc4af`)
- `packaging/gecko-esr/mozconfig` (SHA-256 `1736b95a3e229bbcd27a2041d69922bdc6c27e3bf0f292c1b7381b717e135967`)
- `packaging/gecko-esr/patches/series` (SHA-256 `579e6b5821a09d089515af4d231f94de02930ace9d66fbc30e6d22d58d85e464`)
- `packaging/gecko-esr/toolchain-record.json` (SHA-256 `46929fd5682693325e6da602042c6ec5e90bb758c099dd3c023ab917dbf87793`)
- `packaging/gecko-esr/build-a-attestation.json` (SHA-256 `2dc906ce9eb7bdeeb974f4da43d8ad95941e6667b07cea41a459cd7242dd9a38`)
- `packaging/gecko-esr/build-b-attestation.json` (SHA-256 `d527233fb1abc17bae76ab4c3970b673b819ac77de74c98956181ca1e4d993ab`)
- `packaging/gecko-esr/worker-a-environment.json` (SHA-256 `778aa46dec01bf102cf6ea3fe3f1e7f601fa13b38b910ba32ecd276f031d89e8`)
- `packaging/gecko-esr/worker-b-environment.json` (SHA-256 `c8fe4be26d38b1f4ca25c080eeb2f0672f0dd936afe926d6f84ec4bc9145fccd`)

## Previous runtime (2026-12-03, unpatched)

The 9.0.0 / 9.0.1 runtime was built the same way without DaliNira patches: tree hash `73a076a89e08a70ec4986a31ca8fdbc7bbe88dd76ca27568c47c922ca62bee78`, archive SHA-256 `9d369344825f670eec8762e410c0746a228f06c25cc2794c8b0d0b4ba39f95c2` (Build A local, Build B run `47004266931`, DaliNira commit `3499365e03c6c36a986c647e496a9a2ec7c46f75`). It lacks the Wayland frame seal; DaliNira 9.0.2 detects that and uses the X11 transport with it.

## Resolution of Previous Non-Reproducibility (2026-11-11 Investigation)

An earlier same-host prototype investigation (2026-11-11) matched 38 of 43 files and differed on `omni.ja`, `libxul.so`, `libgkcodecs.so`, `libmozavcodec.so`, and `libmozavutil.so` because Build A and Build B used distinct working directory names (`build-a` vs `build-b`), causing `buildconfig.html`, `RFPTargetConstants.sys.mjs`, and `ld.lld` ELF Build IDs (hashed over unstripped assembly debug paths) to diverge.

Using an identical canonical work path (`/var/tmp/dalinira-gecko-release`) inside an identical SHA-256-verified Debian 12 rootfs eliminated all 5 differences completely, achieving 43/43 bit-for-bit equality and identical compressed `.tar.zst` archives across independent machines and kernels.
