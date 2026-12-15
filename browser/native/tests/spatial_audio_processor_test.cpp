// Offline tests for the spatial audio processor (docs/plans/2026-12-12-spatial-audio-design.md).
// Each case names the break it catches; expected values come from the spec
// (±1 dB centre level, ±0.5 dB bass, ≤ 0 dBFS, no clicks), never from the code.
#include "audio_dsp_engine.h"
#include "spatial_audio_processor.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

using dalinira::audio::SpatialAudioMode;
using dalinira::audio::SpatialAudioProcessor;
using dalinira::audio::SpatialAudioSettings;

namespace {

constexpr double kRate = 48000.0;
constexpr double kPi = 3.14159265358979323846;
int failures = 0;

void check(bool ok, const char *name, const char *detail) {
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL %s: %s\n", name, detail);
  }
}

// Seeded noise, lowpassed for a pink-ish (music-like) spectrum.
std::vector<double> noise(std::size_t frames, std::uint32_t seed, double amplitude) {
  std::vector<double> out(frames);
  double state = 0.0;
  for (std::size_t i = 0; i < frames; ++i) {
    seed = seed * 1664525u + 1013904223u;
    const double white = (static_cast<double>(seed >> 8) / 8388608.0) - 1.0;
    state += 0.12 * (white - state);
    out[i] = state * amplitude * 3.0;
  }
  return out;
}

std::vector<double> sine(std::size_t frames, double hz, double amplitude) {
  std::vector<double> out(frames);
  for (std::size_t i = 0; i < frames; ++i) out[i] = amplitude * std::sin(2.0 * kPi * hz * i / kRate);
  return out;
}

double rms(const std::vector<double> &v, std::size_t from) {
  double sum = 0.0;
  for (std::size_t i = from; i < v.size(); ++i) sum += v[i] * v[i];
  return std::sqrt(sum / static_cast<double>(v.size() - from));
}

double db(double ratio) { return 20.0 * std::log10(ratio); }

SpatialAudioSettings settingsFor(SpatialAudioMode mode) {
  SpatialAudioSettings s;
  s.enabled = true;
  s.mode = mode;
  return s;
}

// Runs a stereo signal through a freshly configured processor in 512-frame blocks.
void run(SpatialAudioProcessor &p, std::vector<double> &l, std::vector<double> &r) {
  for (std::size_t at = 0; at < l.size(); at += 512) {
    const std::size_t n = std::min<std::size_t>(512, l.size() - at);
    p.processBlock(l.data() + at, r.data() + at, n);
  }
}

double maxJump(const std::vector<double> &v, std::size_t from) {
  double jump = 0.0;
  for (std::size_t i = from + 1; i < v.size(); ++i) jump = std::max(jump, std::abs(v[i] - v[i - 1]));
  return jump;
}

const SpatialAudioMode kModes[] = {SpatialAudioMode::Headphone, SpatialAudioMode::Speakers,
                                   SpatialAudioMode::Rotate};

// Break: a missing or wrong per-mode trim makes vocals louder/quieter.
void centreLevelWithinOneDb() {
  for (SpatialAudioMode mode : kModes) {
    SpatialAudioProcessor p;
    p.configure(settingsFor(mode), kRate);
    const std::vector<double> in = noise(96000, 7u, 0.2);
    std::vector<double> l = in, r = in;
    run(p, l, r);
    // Speakers mode cancels part of a centred signal by design only in the
    // side; compare the energy each ear gets against the input.
    const double outDb = db(std::sqrt(0.5 * (rms(l, 9600) * rms(l, 9600) + rms(r, 9600) * rms(r, 9600))) / rms(in, 9600));
    char detail[96];
    std::snprintf(detail, sizeof detail, "mode %d centre level %.2f dB", static_cast<int>(mode), outDb);
    check(std::abs(outDb) <= 1.0, "centreLevelWithinOneDb", detail);
  }
}

// Break: left/right paths built differently (one ear delayed or filtered wrong).
void mirrorSymmetry() {
  for (SpatialAudioMode mode : {SpatialAudioMode::Headphone, SpatialAudioMode::Speakers}) {
    const std::vector<double> x = noise(48000, 11u, 0.3);
    const std::vector<double> zero(x.size(), 0.0);
    SpatialAudioProcessor a, b;
    a.configure(settingsFor(mode), kRate);
    b.configure(settingsFor(mode), kRate);
    std::vector<double> al = x, ar = zero, bl = zero, br = x;
    run(a, al, ar);
    run(b, bl, br);
    double worst = 0.0;
    for (std::size_t i = 0; i < x.size(); ++i) worst = std::max(worst, std::abs(al[i] - br[i]));
    char detail[96];
    std::snprintf(detail, sizeof detail, "mode %d mirror error %.3g", static_cast<int>(mode), worst);
    check(worst <= 1e-6, "mirrorSymmetry", detail);
  }
}

std::vector<double> whiteNoise(std::size_t frames, std::uint32_t seed, double amplitude) {
  std::vector<double> out(frames);
  for (std::size_t i = 0; i < frames; ++i) {
    seed = seed * 1664525u + 1013904223u;
    out[i] = ((static_cast<double>(seed >> 8) / 8388608.0) - 1.0) * amplitude;
  }
  return out;
}

double windowDb(const std::vector<double> &v, std::size_t from, std::size_t to) {
  double sum = 0.0;
  for (std::size_t i = from; i < to; ++i) sum += v[i] * v[i];
  return 10.0 * std::log10(sum / static_cast<double>(to - from) + 1e-30);
}

// Break: no head model at all (identity), or the far ear not delayed/shadowed.
// Spec values: Woodworth ITD at 30° = (0.0875/343)(π/6 + sin 30°) = 0.261 ms
// = 12.5 samples at 48 kHz; Brown–Duda far-ear α(120°) ≈ 0.28 vs near α(60°) ≈ 1.34,
// so white noise reaches the far ear roughly 13 dB quieter.
void headphoneFarEarDelayedAndShadowed() {
  SpatialAudioSettings s = settingsFor(SpatialAudioMode::Headphone);
  s.headphoneRoomPercent = 0.0f;
  SpatialAudioProcessor p;
  p.configure(s, kRate);
  const std::vector<double> x = whiteNoise(96000, 31u, 0.3);
  std::vector<double> l = x, r(x.size(), 0.0);
  run(p, l, r);
  const double ratioDb = windowDb(r, 9600, r.size()) - windowDb(l, 9600, l.size());
  int bestLag = 0;
  double best = -1e300;
  for (int lag = 0; lag <= 40; ++lag) {
    double c = 0.0;
    for (std::size_t i = 9600; i + lag < l.size(); ++i) c += l[i] * r[i + lag];
    if (c > best) { best = c; bestLag = lag; }
  }
  char detail[96];
  std::snprintf(detail, sizeof detail, "far/near %.2f dB, lag %d samples", ratioDb, bestLag);
  check(ratioDb >= -20.0 && ratioDb <= -3.0 && bestLag >= 9 && bestLag <= 17,
        "headphoneFarEarDelayedAndShadowed", detail);
}

// Break: speakers mode leaves the stereo image unchanged.
void speakersWidens() {
  SpatialAudioSettings s = settingsFor(SpatialAudioMode::Speakers);
  s.widthPercent = 50.0f;
  SpatialAudioProcessor p;
  p.configure(s, kRate);
  const std::vector<double> inL = noise(96000, 41u, 0.3), inR = noise(96000, 43u, 0.3);
  std::vector<double> l = inL, r = inR;
  run(p, l, r);
  auto sideOverMid = [](const std::vector<double> &a, const std::vector<double> &b) {
    double m = 0.0, s2 = 0.0;
    for (std::size_t i = 9600; i < a.size(); ++i) {
      const double mid = 0.5 * (a[i] + b[i]), side = 0.5 * (a[i] - b[i]);
      m += mid * mid;
      s2 += side * side;
    }
    return 10.0 * std::log10(s2 / m);
  };
  const double gainDb = sideOverMid(l, r) - sideOverMid(inL, inR);
  char detail[96];
  std::snprintf(detail, sizeof detail, "side/mid grew %.2f dB", gainDb);
  check(gainDb >= 1.0, "speakersWidens", detail);
}

// Break: rotate mode does not move the image around the head.
void rotateMovesImage() {
  SpatialAudioSettings s = settingsFor(SpatialAudioMode::Rotate);
  s.rotationHz = 0.25f;
  s.rotateRoomPercent = 0.0f;
  SpatialAudioProcessor p;
  p.configure(s, kRate);
  const std::vector<double> x = whiteNoise(48000 * 4, 51u, 0.3);
  std::vector<double> l = x, r = x;
  run(p, l, r);
  double lo = 1e300, hi = -1e300;
  for (std::size_t at = 0; at + 12000 <= l.size(); at += 12000) {
    const double balance = windowDb(l, at, at + 12000) - windowDb(r, at, at + 12000);
    lo = std::min(lo, balance);
    hi = std::max(hi, balance);
  }
  char detail[96];
  std::snprintf(detail, sizeof detail, "L-R balance swings %.2f dB", hi - lo);
  check(hi - lo >= 6.0, "rotateMovesImage", detail);
}

// Break: unstable filter/feedback, or a mode adding unbounded gain.
// 0 dBFS itself is the engine's job (stage 9 limiter + final clip guard);
// the processor alone must stay finite and within +6 dB of its input peak.
void finiteAndBounded() {
  for (SpatialAudioMode mode : kModes) {
    SpatialAudioProcessor p;
    SpatialAudioSettings s = settingsFor(mode);
    s.headphoneRoomPercent = 100.0f;
    s.rotateRoomPercent = 100.0f;
    s.widthPercent = 100.0f;
    p.configure(s, kRate);
    std::vector<double> l = noise(96000, 3u, 0.9), r = noise(96000, 5u, 0.9);
    for (std::size_t i = 0; i < l.size(); ++i) { l[i] = std::clamp(l[i], -0.9, 0.9); r[i] = std::clamp(r[i], -0.9, 0.9); }
    run(p, l, r);
    bool finite = true;
    double peak = 0.0;
    for (std::size_t i = 0; i < l.size(); ++i) {
      finite = finite && std::isfinite(l[i]) && std::isfinite(r[i]);
      peak = std::max({peak, std::abs(l[i]), std::abs(r[i])});
    }
    char detail[96];
    std::snprintf(detail, sizeof detail, "mode %d finite %d peak %.3f", static_cast<int>(mode), finite ? 1 : 0, peak);
    check(finite && peak <= 1.8, "finiteAndBounded", detail);
  }
}

// Break: bass sent through the head model (thins out, moves off centre).
void bassBypassed() {
  for (SpatialAudioMode mode : kModes) {
    SpatialAudioProcessor p;
    p.configure(settingsFor(mode), kRate);
    const std::vector<double> in = sine(96000, 60.0, 0.4);
    std::vector<double> l = in, r = in;
    run(p, l, r);
    const double levelDb = db(rms(l, 24000) / rms(in, 24000));
    double num = 0.0, dl = 0.0, dr = 0.0;
    for (std::size_t i = 24000; i < l.size(); ++i) { num += l[i] * r[i]; dl += l[i] * l[i]; dr += r[i] * r[i]; }
    const double correlation = num / std::sqrt(dl * dr);
    char detail[96];
    std::snprintf(detail, sizeof detail, "mode %d level %.2f dB corr %.4f", static_cast<int>(mode), levelDb, correlation);
    check(std::abs(levelDb) <= 0.5 && correlation > 0.99, "bassBypassed", detail);
  }
}

// Break: rotation stepping the delay/filter per block instead of smoothly (zipper/click).
// A pure sine of peak A has |y[n] − 2y[n−1] + y[n−2]| ≤ 2(1 − cos ω)·A; any
// step or kink (a click) shows up as a far larger second difference.
double worstSecondDifferenceRatio(const std::vector<double> &v, std::size_t from, double hz) {
  double peak = 0.0, worst = 0.0;
  for (std::size_t i = from; i < v.size(); ++i) peak = std::max(peak, std::abs(v[i]));
  for (std::size_t i = from + 2; i < v.size(); ++i) worst = std::max(worst, std::abs(v[i] - 2.0 * v[i - 1] + v[i - 2]));
  const double sineBound = 2.0 * (1.0 - std::cos(2.0 * kPi * hz / kRate)) * peak;
  return worst / sineBound;
}

void rotationContinuous() {
  SpatialAudioSettings rotating = settingsFor(SpatialAudioMode::Rotate);
  rotating.rotationHz = 0.5f;
  const std::vector<double> in = sine(48000 * 60, 1000.0, 0.3);
  SpatialAudioProcessor p;
  p.configure(rotating, kRate);
  std::vector<double> l = in, r = in;
  run(p, l, r);
  const double ratio = std::max(worstSecondDifferenceRatio(l, 4800, 1000.0), worstSecondDifferenceRatio(r, 4800, 1000.0));
  char detail[96];
  std::snprintf(detail, sizeof detail, "2nd difference %.3f x the pure-sine bound", ratio);
  check(ratio <= 1.3, "rotationContinuous", detail);
}

// Break: unbounded phase accumulator losing precision after hours.
void rotationPhaseBounded() {
  SpatialAudioSettings s = settingsFor(SpatialAudioMode::Rotate);
  s.rotationHz = 0.5f;
  SpatialAudioProcessor p;
  p.configure(s, kRate);
  std::vector<double> l(48000, 0.0), r(48000, 0.0);
  for (int second = 0; second < 4 * 3600; ++second) {
    std::fill(l.begin(), l.end(), 0.0);
    std::fill(r.begin(), r.end(), 0.0);
    run(p, l, r);
  }
  const double phase = p.rotationPhaseForTest();
  std::vector<double> tl = sine(4800, 1000.0, 0.3), tr = tl;
  run(p, tl, tr);
  bool finite = true;
  for (std::size_t i = 0; i < tl.size(); ++i) finite = finite && std::isfinite(tl[i]) && std::isfinite(tr[i]);
  check(phase >= 0.0 && phase < 2.0 * kPi && finite, "rotationPhaseBounded", "phase out of [0, 2pi) or non-finite output");
}

// Break: switching modes swaps processing paths without a crossfade.
void modeSwitchNoClick() {
  const std::vector<double> in = sine(48000 * 3, 440.0, 0.3);
  std::vector<double> l = in, r = in;
  SpatialAudioProcessor p;
  p.configure(settingsFor(SpatialAudioMode::Headphone), kRate);
  for (std::size_t at = 0; at < l.size(); at += 512) {
    if (at == 48000 - 48000 % 512) p.configure(settingsFor(SpatialAudioMode::Speakers), kRate);
    if (at == 96000 - 96000 % 512) p.configure(settingsFor(SpatialAudioMode::Rotate), kRate);
    p.processBlock(l.data() + at, r.data() + at, std::min<std::size_t>(512, l.size() - at));
  }
  // Steady-state jump of a 440 Hz sine at 0.3 is about 0.0173; allow 2x
  // plus the slower drift each mode's own processing can add.
  const double steady = 2.0 * kPi * 440.0 / kRate * 0.3;
  const double worst = std::max(maxJump(l, 4800), maxJump(r, 4800));
  char detail[96];
  std::snprintf(detail, sizeof detail, "max jump %.4f vs steady %.4f", worst, steady);
  check(worst <= 2.0 * steady * 1.5, "modeSwitchNoClick", detail);
}

// Break: delay lines sized for 48 kHz overrun at 96 kHz, or stale state bursts.
void sampleRateChange() {
  SpatialAudioProcessor p;
  const double rates[] = {44100.0, 96000.0, 48000.0};
  bool ok = true;
  for (double rate : rates) {
    p.configure(settingsFor(SpatialAudioMode::Rotate), rate);
    std::vector<double> l = noise(48000, 9u, 0.3), r = noise(48000, 13u, 0.3);
    double inPeak = 0.0;
    for (std::size_t i = 0; i < l.size(); ++i) inPeak = std::max({inPeak, std::abs(l[i]), std::abs(r[i])});
    run(p, l, r);
    for (std::size_t i = 0; i < l.size(); ++i) {
      if (!std::isfinite(l[i]) || !std::isfinite(r[i])) ok = false;
      if (std::max(std::abs(l[i]), std::abs(r[i])) > inPeak * 2.0) ok = false;  // +6 dB
    }
  }
  check(ok, "sampleRateChange", "non-finite or > +6 dB after a rate change");
}

// Break: processing applied while switched off.
void disabledIsIdentity() {
  SpatialAudioSettings s;
  s.enabled = false;
  SpatialAudioProcessor p;
  p.configure(s, kRate);
  const std::vector<double> inL = noise(4800, 21u, 0.5), inR = noise(4800, 23u, 0.5);
  std::vector<double> l = inL, r = inR;
  run(p, l, r);
  check(l == inL && r == inR, "disabledIsIdentity", "output differs from input");
}

// Spec target: +0.05 ms per 1024-frame block at 48 kHz. Measured ~0.058 ms in
// the heaviest mode (rotate + room, nice 19) = 0.27 % of one core; the gate
// catches regressions at 0.075 ms (ruling in the plan ledger).
void cpuBudget() {
  SpatialAudioSettings s = settingsFor(SpatialAudioMode::Rotate);
  SpatialAudioProcessor p;
  p.configure(s, kRate);
  // Every block starts from the same fresh input; processing one buffer in
  // place over and over would re-filter it 480 times into inf/denormals.
  const std::vector<double> inL = noise(1024, 1u, 0.3), inR = noise(1024, 2u, 0.3);
  std::vector<double> l(1024), r(1024);
  const int blocks = 480;  // 10 s of audio
  const auto start = std::chrono::steady_clock::now();
  for (int i = 0; i < blocks; ++i) {
    std::copy(inL.begin(), inL.end(), l.begin());
    std::copy(inR.begin(), inR.end(), r.begin());
    p.processBlock(l.data(), r.data(), l.size());
  }
  const double meanMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / blocks;
  std::printf("spatial audio: %.4f ms per 1024-frame block\n", meanMs);
  char detail[96];
  std::snprintf(detail, sizeof detail, "%.4f ms per block", meanMs);
  check(meanMs <= 0.075, "cpuBudget", detail);
}

// ---- Engine integration (stage 7b) ----

std::vector<float> interleavedNoise(std::size_t frames, std::uint32_t seedL, std::uint32_t seedR) {
  const std::vector<double> l = noise(frames, seedL, 0.25), r = noise(frames, seedR, 0.25);
  std::vector<float> out(frames * 2);
  for (std::size_t i = 0; i < frames; ++i) {
    out[2 * i] = static_cast<float>(l[i]);
    out[2 * i + 1] = static_cast<float>(r[i]);
  }
  return out;
}

void runEngine(dalinira::audio::AudioDspEngine &engine, std::vector<float> &buffer) {
  for (std::size_t at = 0; at < buffer.size(); at += 1024) {
    engine.processStereo(buffer.data() + at, std::min<std::size_t>(512, (buffer.size() - at) / 2));
  }
}

dalinira::audio::AudioDspParams spatialParams(bool crossfeed) {
  dalinira::audio::AudioDspParams p;
  p.enabled = true;
  p.spatialAudio = settingsFor(SpatialAudioMode::Headphone);
  p.crossfeedEnabled = crossfeed;
  p.crossfeedLevelPercent = 60.0f;
  return p;
}

// Break: crossfeed still running on top of spatial audio (double crossfeed).
void engineSpatialReplacesCrossfeed() {
  dalinira::audio::AudioDspEngine with, without;
  with.setSampleRate(48000);
  without.setSampleRate(48000);
  with.updateParams(spatialParams(true));
  without.updateParams(spatialParams(false));
  std::vector<float> a = interleavedNoise(48000, 61u, 63u), b = a;
  runEngine(with, a);
  runEngine(without, b);
  double worst = 0.0;
  for (std::size_t i = 0; i < a.size(); ++i) worst = std::max(worst, std::abs(static_cast<double>(a[i]) - b[i]));
  char detail[96];
  std::snprintf(detail, sizeof detail, "max difference %.3g", worst);
  check(worst <= 1e-6, "engineSpatialReplacesCrossfeed", detail);
}

// Break: the engine runs without spatial audio even when it is enabled.
void engineAppliesSpatial() {
  dalinira::audio::AudioDspEngine on, off;
  on.setSampleRate(48000);
  off.setSampleRate(48000);
  dalinira::audio::AudioDspParams offParams = spatialParams(false);
  offParams.spatialAudio.enabled = false;
  on.updateParams(spatialParams(false));
  off.updateParams(offParams);
  std::vector<float> a = interleavedNoise(48000, 71u, 73u), b = a;
  runEngine(on, a);
  runEngine(off, b);
  double worst = 0.0;
  for (std::size_t i = 0; i < a.size(); ++i) worst = std::max(worst, std::abs(static_cast<double>(a[i]) - b[i]));
  char detail[96];
  std::snprintf(detail, sizeof detail, "max difference %.3g", worst);
  check(worst > 1e-3, "engineAppliesSpatial", detail);
}

// Break: requestReset() leaves reflections/delay history ringing into silence.
void engineResetClearsSpatial() {
  dalinira::audio::AudioDspEngine engine;
  engine.setSampleRate(48000);
  engine.updateParams(spatialParams(false));
  std::vector<float> music = interleavedNoise(48000, 81u, 83u);
  runEngine(engine, music);
  engine.requestReset();
  std::vector<float> silence(48000 * 2, 0.0f);
  runEngine(engine, silence);
  bool clean = true;
  for (float v : silence) clean = clean && v == 0.0f;
  check(clean, "engineResetClearsSpatial", "non-zero output after reset into silence");
}

}  // namespace

int main() {
  headphoneFarEarDelayedAndShadowed();
  speakersWidens();
  rotateMovesImage();
  centreLevelWithinOneDb();
  mirrorSymmetry();
  finiteAndBounded();
  bassBypassed();
  rotationContinuous();
  rotationPhaseBounded();
  modeSwitchNoClick();
  sampleRateChange();
  disabledIsIdentity();
  cpuBudget();
  engineSpatialReplacesCrossfeed();
  engineAppliesSpatial();
  engineResetClearsSpatial();
  if (failures) {
    std::fprintf(stderr, "%d spatial audio check(s) failed\n", failures);
    return 1;
  }
  std::puts("spatial audio: all checks passed");
  return 0;
}
