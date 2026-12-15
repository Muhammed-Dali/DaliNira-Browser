# Gecko ESR 153.9.0esr: Reproducible Build Verification and Attestations

- **Date:** 2026-12-15.
- **Source:** the Mozilla Firefox ESR 153.9.0esr upstream source archive, plus the hash-pinned DaliNira patch series `packaging/gecko-esr/patches/series`. The release is pinned in `packaging/gecko-esr/version.env`.
- **Archive SHA-256:** `ddfc6ee6a3c1ee1af70630a09e1273325dfaec3de3ee42dd56e0c5397b04fd56`
- **Mercurial SourceStamp:** `f358a201fbf6d2eac0fbb60c7b3cc5a44a864fc2`

ESR 153.9 carries the fixes from MFSA 2026-133 (ESR 153.8) and MFSA 2026-138 (ESR 153.9).

## Status: Build A done, Build B PENDING

Bit-for-bit reproducibility is **not yet proven** for 153.9.0esr. `packaging/gecko-release.json` therefore keeps `productionEligible: false` until both of these hold:

- Build B reproduces the Build A values below;
- the maintainer commits the reviewed record.

**Build A** ran on the local CachyOS workstation. It built the patched Gecko ESR 153.9.0esr runtime offline at the canonical work path `/var/tmp/dalinira-gecko-release`, using:

- the SHA-256-verified Debian 12 (`glibc 2.36`) rootfs;
- `bubblewrap --unshare-net`.

The Build A values, which Build B must reproduce:

- **Runtime files:** `43`, the same file set as 153.7.0esr.
- **Runtime tree hash (`runtimeTreeSha256`):** `b9df775d9320ac552dc3610f990c135e5e6ce238a963e1ab28ab6cc804635f56`.
- **Deterministic runtime archive (`dalinira-gecko-runtime-153.9.0esr-x86_64.tar.zst`):**
  - size: `83,962,731` bytes;
  - SHA-256: `c8bf9cca414db222b002d4c0543e284b0e2fcbf7836945f97825c06e6516e445`.
- **Shared toolchain record (`toolchain-record.json`):** SHA-256 `46929fd5682693325e6da602042c6ec5e90bb758c099dd3c023ab917dbf87793`. The toolchain did not change: this is byte-for-byte the 153.7.0esr record.
- **GLIBC ABI ceiling:** the maximum symbol version is `GLIBC_2.35`.

## DaliNira patches

`tools/build_gecko_esr.sh` applies `packaging/gecko-esr/patches/series` after it extracts the source archive.

- A patch whose SHA-256 differs from its line in the series is refused.
- Every hunk must apply exactly (`patch --fuzz=0`).

The series is unchanged from 153.7.0esr. On 153.9.0esr, patch 0001 applies with line offsets only. Build A logged `applied 0001-dalinira-wayland-frame-seal-v2.patch`.

- `packaging/gecko-esr/patches/series` (SHA-256 `579e6b5821a09d089515af4d231f94de02930ace9d66fbc30e6d22d58d85e464`)
- `packaging/gecko-esr/patches/0001-dalinira-wayland-frame-seal-v2.patch` (SHA-256 `b609174b51d20c99dfe0ca1398c72ab8dc5e3f13f1402ad893bfd3f0d5df0d78`). This is the Wayland frame seal (`dng_frame_seal_manager_v1`) that DaliNira's native Wayland compositor needs.

## Build Architecture and Pinned Inputs

Both builds run `tools/run_gecko_esr_in_rootfs.sh`, which wraps `tools/build_gecko_esr.sh --release <a|b> /var/tmp/dalinira-gecko-release`. The ESR version, Mozilla revision, `MOZ_BUILD_DATE` and `SOURCE_DATE_EPOCH` come from `packaging/gecko-esr/version.env`. The scripts read that file and never source it.

- **Builder rootfs:**
  - the same pinned Debian 12 (`bookworm`) rootfs as 153.7.0esr;
  - file: `gecko-esr-builder-debian12-x86_64.tar.zst`, SHA-256 `99765392b7a2f13de05bd2f37483745db5c9727ced269cd789f3375a243476f7`;
  - downloaded again from the `gecko-runtime-153.7.0esr-dng1` release assets.
- **Isolation:**
  - `bubblewrap` (`bwrap-unshare-net`) with `--unshare-net --unshare-ipc --unshare-uts --unshare-user --clearenv`;
  - fixed hostname `dalinira-gecko-builder`;
  - canonical workdir `/var/tmp/dalinira-gecko-release`;
  - canonical repository mount `/src/DaliNira`.
- **Clean environment:** `PATH=/usr/bin:/bin`, `LANG=C`, `LC_ALL=C`, `TZ=UTC`, `MOZ_BUILD_DATE=20261202000000`, `SOURCE_DATE_EPOCH=1796217197`. The epoch is when Mozilla signed the 153.9.0esr `SHA256SUMS`.
- **Recipe:** `packaging/gecko-esr/mozconfig` (SHA-256 `1736b95a3e229bbcd27a2041d69922bdc6c27e3bf0f292c1b7381b717e135967`, unchanged) plus the patch series above.
- **Archive determinism:** `tar --sort=name --mtime=@1796217197 --owner=0 --group=0 --numeric-owner | zstd -T1 -19`.

## Independent Worker Provenance

| Field | Build A (Local Worker) | Build B (GitHub Actions Worker) |
| --- | --- | --- |
| `buildId` | `build-a-9267a06b421472e4` | pending |
| `builderId` | `local-cachyos-i5-9300h` | pending |
| `environmentId` | `local-7ebb4da3-20261215T1803Z` | pending |
| Host OS / Kernel | CachyOS / `7.3.8-1-cachyos` | pending |
| Workflow Run | Local isolated rootfs execution (not under the system health guard, `nice 19`) | pending |
| Started (UTC) | `2026-12-15T18:05:23Z` | pending |
| Finished (UTC) | `2026-12-15T19:21:00Z` | pending |
| Exit status / release flag | `0` / `release: true` | pending |
| `workerEnvironmentSha256` | `7538801ae94ea50f466b975f6075eb9d06ca1427fa25bac4fd33dcabaf2654ea` | pending |
| `runtimeTreeSha256` | `b9df775d9320ac552dc3610f990c135e5e6ce238a963e1ab28ab6cc804635f56` | pending |

## Verification Summary and Operator Review

1. **Bit-for-bit comparison:** pending. Run `tools/attest_gecko_build.py compare` on Build A's runtime directory and Build B's runtime, extracted from its archive.
2. **Archive integrity:** Build A's `SHA256SUMS` was verified, and so was its durable copy (`c8bf9cca414db222b002d4c0543e284b0e2fcbf7836945f97825c06e6516e445`). Comparing it with Build B's archive is pending.
3. **Update policy and security invariants** (Build A):
   - `modules/AppConstants.sys.mjs` contains `MOZ_UPDATER: false,`;
   - `distribution/policies.json` is absent;
   - there are no symlinks or special files;
   - `libxul.so` carries the frame-seal protocol.
4. **Functional check:** done on 2026-12-15. The development build (`npm start`, KDE Plasma Wayland) ran with Build A's runtime. The maintainer confirmed it works.
5. **Release gate:** `tools/check_gecko_release.py` refuses the manifest until `productionEligible` is true. That needs Build B.
6. **Operator approval:** `productionEligible: true` takes effect when the project maintainer (Muhammed Dali) commits this record after reviewing the Build A and Build B outputs.

## Tracked Evidence Files

`packaging/gecko-release.json` lists the current SHA-256 of every evidence file. `tools/check_gecko_release.py` verifies them.

- `packaging/gecko-esr/version.env`
- `packaging/gecko-esr/source.sha256`
- `packaging/gecko-esr/mozconfig`
- `packaging/gecko-esr/patches/series`
- `packaging/gecko-esr/toolchain-record.json`
- `packaging/gecko-esr/build-a-attestation.json` (153.9.0esr Build A)
- `packaging/gecko-esr/build-b-attestation.json` (still the 153.7.0esr Build B record; Build B replaces it)
- `packaging/gecko-esr/worker-a-environment.json` (153.9.0esr Build A)
- `packaging/gecko-esr/worker-b-environment.json` (still the 153.7.0esr record; Build B replaces it)

## Previous runtime: 153.7.0esr (2026-12-07, patched)

The DaliNira 9.0.2 to 9.1.2 runtime was **proven** bit-for-bit reproducible. Build A ran locally; Build B was run `47713440614`, at DaliNira commit `b0691993dda2591c2e084596257441bbe1135ea9`.

- Files: `43 / 43` identical.
- Source archive SHA-256: `7f8715ee7de2cf36a156216a9b1c7f26d1653010e65793bb2fce66e12edb6ea0`.
- SourceStamp: `a9effd9e521653405f0ffd311e8edf90bde92237`.
- Tree hash: `46ab3f20b9d95597b1dc15f62b4a452dc287411ba7b1f672f405cfb712a36035`.
- Archive SHA-256: `87c66779c694200a76a833558a155c5b129d5f540f980a569edaca8ffcae1468`.

## Earlier runtime: 153.7.0esr (2026-12-03, unpatched)

The 9.0.0 / 9.0.1 runtime was built the same way, but without DaliNira patches. Build A ran locally; Build B was run `47004266931`, at DaliNira commit `3499365e03c6c36a986c647e496a9a2ec7c46f75`.

- Tree hash: `73a076a89e08a70ec4986a31ca8fdbc7bbe88dd76ca27568c47c922ca62bee78`.
- Archive SHA-256: `9d369344825f670eec8762e410c0746a228f06c25cc2794c8b0d0b4ba39f95c2`.

## Resolution of Previous Non-Reproducibility (2026-11-11 Investigation)

An earlier prototype investigation (2026-11-11) built twice on the same host. The two builds matched 38 of 43 files. They differed on `omni.ja`, `libxul.so`, `libgkcodecs.so`, `libmozavcodec.so` and `libmozavutil.so`.

The cause was that Build A and Build B used different working directory names (`build-a` and `build-b`). That made these diverge:

- `buildconfig.html`;
- `RFPTargetConstants.sys.mjs`;
- the `ld.lld` ELF Build IDs, which are hashed over unstripped assembly debug paths.

The fix was an identical canonical work path (`/var/tmp/dalinira-gecko-release`) inside an identical SHA-256-verified Debian 12 rootfs. It removed all 5 differences.
