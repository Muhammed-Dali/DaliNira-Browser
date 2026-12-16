# RNNoise (vendored)

RNNoise 0.2 by Jean-Marc Valin / Xiph.Org, BSD-3-Clause (see COPYING).

- Source: https://github.com/xiph/rnnoise/releases/download/v0.2/rnnoise-0.2.tar.gz
- SHA-256: 90fce4b00b9ff24c08dbfe31b82ffd43bae383d85c5535676d28b0a2b11c0d37 (computed on download, 2026-12-13)
- Kept: the library sources, include/rnnoise.h, the built-in model (src/rnnoise_data.c), COPYING, AUTHORS, README; src/x86/x86_arch_macros.h only (portable C path, no x86 RTCD).
- Dropped: build system, examples, dump_features.c, write_weights.c, x86 SIMD sources.
- One local change: `src/parse_lpcnet_weights.c` computes and compares the
  expected weight-array sizes in `size_t`, so an `int` product cannot
  overflow before the comparison (CodeQL `cpp/integer-multiplication-cast-to-long`).
  The built-in model loads exactly as before. Unmodified otherwise. Used by browser/native/audio/microphone_denoiser.cpp (meeting microphone A2).
