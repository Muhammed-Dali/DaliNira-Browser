#include "audio_dsp_engine.h"

#include <algorithm>
#include <cmath>

#if defined(__x86_64__) || defined(__SSE__)
#include <xmmintrin.h>
#endif

namespace dalinira::audio {
namespace {

// Long silences let IIR/feedback state decay into denormal numbers, which are
// 10-100x slower on x86 and can cause audio-thread overruns. Flush-to-zero and
// denormals-are-zero for the duration of one block, restoring the caller's
// floating-point mode afterwards.
#if defined(__x86_64__) || defined(__SSE__)
class ScopedDenormalFlush {
 public:
  ScopedDenormalFlush() : saved_(_mm_getcsr()) { _mm_setcsr(saved_ | 0x8040u); }  // FTZ | DAZ
  ~ScopedDenormalFlush() { _mm_setcsr(saved_); }
  ScopedDenormalFlush(const ScopedDenormalFlush &) = delete;
  ScopedDenormalFlush &operator=(const ScopedDenormalFlush &) = delete;

 private:
  unsigned int saved_;
};
#else
struct ScopedDenormalFlush {};
#endif

constexpr double kPi = 3.14159265358979323846;

constexpr std::array<double, AudioDspParams::kEqBandCount> kEqFrequencies{
    20.0,   25.0,   31.0,   40.0,   50.0,    63.0,    80.0,    100.0,
    125.0,  160.0,  200.0,  250.0,  315.0,   400.0,   500.0,   630.0,
    800.0,  1000.0, 1300.0, 1600.0, 2000.0,  2500.0,  3200.0,  4000.0,
    5000.0, 6300.0, 8000.0, 10000.0, 12500.0, 16000.0, 20000.0, 22000.0,
};

// Sony WF-1000XM4 (Relaxed) AutoEq curve normalized to 0 dB at 1 kHz (matching
// audio_effects_runtime.js.in::loudnessCurve).
constexpr std::array<double, AudioDspParams::kEqBandCount> kLoudnessCurve{
    4.6,  6.6,  8.8,  10.7, 11.4, 9.9,  5.4,  0.3,  -6.2, -7.4, -7.4, -7.4, -7.4, -7.4, -6.4, -3.6,
    -1.4, 0.0,  0.6,  1.0,  2.2,  3.2,  3.8,  4.9,  6.2,  7.3,  7.9,  7.9,  7.3,  6.3,  5.0,  3.9,
};

// Constants from browser/dali/web-bass-enhancer.dl template.
constexpr double kBassTplPreampDb = -4.5;
constexpr double kBassTplShelfGain = 9.0;
constexpr double kBassTplShelfQ = 0.72;
constexpr double kBassTplSubFreq = 86.0;
constexpr double kBassTplSubGain = 5.0;
constexpr double kBassTplSubQ = 0.95;
constexpr double kBassTplUpperFreq = 145.0;
constexpr double kBassTplUpperGain = 2.2;
constexpr double kBassTplUpperQ = 1.05;
constexpr double kBassTplLimiterCeilingDb = -1.2;

inline double dbToLinear(double db) {
  return std::pow(10.0, db / 20.0);
}

inline double linearToDb(double lin) {
  return 20.0 * std::log10(std::max(lin, 1e-6));
}

inline double flushDenormal(double v) {
  return std::abs(v) < 1e-20 ? 0.0 : v;
}

template <typename BiquadT>
void setIdentity(BiquadT &f) {
  f.b0 = 1.0;
  f.b1 = 0.0;
  f.b2 = 0.0;
  f.a1 = 0.0;
  f.a2 = 0.0;
  f.active = false;
}

template <typename BiquadT>
void designBiquad(BiquadT &f, int type, double freqHz, double gainDb, double q, double sr) {
  if (sr < 8000.0) {
    setIdentity(f);
    return;
  }
  const double nyquist = sr * 0.49;
  if (freqHz <= 5.0 || freqHz >= nyquist) {
    setIdentity(f);
    return;
  }
  if ((type == 0 || type == 1 || type == 2) && std::abs(gainDb) < 0.01) {
    setIdentity(f);
    return;
  }

  const double w0 = 2.0 * kPi * freqHz / sr;
  const double cosW0 = std::cos(w0);
  const double sinW0 = std::sin(w0);
  const double safeQ = std::clamp(q, 0.1, 20.0);
  const double alpha = sinW0 / (2.0 * safeQ);
  const double A = std::pow(10.0, gainDb / 40.0);

  double b0 = 1.0, b1 = 0.0, b2 = 0.0, a0 = 1.0, a1 = 0.0, a2 = 0.0;
  switch (type) {
    case 0: {  // Peaking EQ (Bell)
      b0 = 1.0 + alpha * A;
      b1 = -2.0 * cosW0;
      b2 = 1.0 - alpha * A;
      a0 = 1.0 + alpha / A;
      a1 = -2.0 * cosW0;
      a2 = 1.0 - alpha / A;
      break;
    }
    case 1: {  // Low Shelf
      const double sq = 2.0 * std::sqrt(A) * alpha;
      b0 = A * ((A + 1.0) - (A - 1.0) * cosW0 + sq);
      b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cosW0);
      b2 = A * ((A + 1.0) - (A - 1.0) * cosW0 - sq);
      a0 = (A + 1.0) + (A - 1.0) * cosW0 + sq;
      a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cosW0);
      a2 = (A + 1.0) + (A - 1.0) * cosW0 - sq;
      break;
    }
    case 2: {  // High Shelf
      const double sq = 2.0 * std::sqrt(A) * alpha;
      b0 = A * ((A + 1.0) + (A - 1.0) * cosW0 + sq);
      b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosW0);
      b2 = A * ((A + 1.0) + (A - 1.0) * cosW0 - sq);
      a0 = (A + 1.0) - (A - 1.0) * cosW0 + sq;
      a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosW0);
      a2 = (A + 1.0) - (A - 1.0) * cosW0 - sq;
      break;
    }
    case 3: {  // Low Pass
      b0 = (1.0 - cosW0) * 0.5;
      b1 = 1.0 - cosW0;
      b2 = (1.0 - cosW0) * 0.5;
      a0 = 1.0 + alpha;
      a1 = -2.0 * cosW0;
      a2 = 1.0 - alpha;
      break;
    }
    case 4: {  // High Pass
      b0 = (1.0 + cosW0) * 0.5;
      b1 = -(1.0 + cosW0);
      b2 = (1.0 + cosW0) * 0.5;
      a0 = 1.0 + alpha;
      a1 = -2.0 * cosW0;
      a2 = 1.0 - alpha;
      break;
    }
    case 5: {  // Notch
      b0 = 1.0;
      b1 = -2.0 * cosW0;
      b2 = 1.0;
      a0 = 1.0 + alpha;
      a1 = -2.0 * cosW0;
      a2 = 1.0 - alpha;
      break;
    }
    case 6: {  // Band Pass
      b0 = alpha;
      b1 = 0.0;
      b2 = -alpha;
      a0 = 1.0 + alpha;
      a1 = -2.0 * cosW0;
      a2 = 1.0 - alpha;
      break;
    }
    default:
      setIdentity(f);
      return;
  }

  if (std::abs(a0) < 1e-12) {
    setIdentity(f);
    return;
  }
  f.b0 = b0 / a0;
  f.b1 = b1 / a0;
  f.b2 = b2 / a0;
  f.a1 = a1 / a0;
  f.a2 = a2 / a0;
  f.active = true;
}

inline double bassSaturation(double x, double amountPercent) {
  const double amount = std::clamp(amountPercent, 0.0, 100.0);
  const double norm = amount / 100.0;
  const double k = 1.0 + amount * 0.45;
  const double clamped = std::clamp(x, -1.0, 1.0);
  const double soft = std::tanh(k * clamped) / std::tanh(k);
  const double blend = 0.02 + norm * 0.12;
  return clamped * (1.0 - blend) + soft * blend;
}

}  // namespace

AudioDspEngine::AudioDspEngine() {
  for (auto &comb : reverbCombs_) comb.buffer.assign(kMaxReverbCombSamples, 0.0f);
  for (auto &allpass : reverbAllpasses_) allpass.buffer.assign(kMaxReverbAllpassSamples, 0.0f);
  reverbPreDelay_.assign(kMaxReverbPreDelaySamples, 0.0f);
  resetState();
}

void AudioDspEngine::clearReverb() {
  for (auto &comb : reverbCombs_) {
    std::fill(comb.buffer.begin(), comb.buffer.end(), 0.0f);
    comb.index = 0;
    comb.store = 0.0;
  }
  for (auto &allpass : reverbAllpasses_) {
    std::fill(allpass.buffer.begin(), allpass.buffer.end(), 0.0f);
    allpass.index = 0;
  }
  std::fill(reverbPreDelay_.begin(), reverbPreDelay_.end(), 0.0f);
  reverbPreDelayIdx_ = 0;
  reverbLp_.reset();
}

void AudioDspEngine::setSampleRate(int sampleRate) {
  if (sampleRate >= 8000 && sampleRate <= 192000) {
    targetSampleRate_.store(sampleRate, std::memory_order_release);
  }
}

void AudioDspEngine::updateParams(const AudioDspParams &params) {
  // Single writer (Qt UI thread). Publish the filled slot together with the
  // fresh bit in one atomic step and keep the slot it replaces for next time.
  paramSlots_[static_cast<std::size_t>(writeSlot_)] = params;
  const int prevReady = readySlot_.exchange(writeSlot_ | kFreshBit, std::memory_order_acq_rel);
  writeSlot_ = prevReady & kSlotMask;
}

void AudioDspEngine::resetState() {
  for (auto &f : eqFilters_) f.reset();
  for (auto &f : peqFilters_) f.reset();
  safetyGuardComp_.reset();
  userComp_.reset();
  bassTone_.reset();
  midTone_.reset();
  trebleTone_.reset();

  bassLowShelf_.reset();
  bassSubPeak_.reset();
  bassPresencePeak_.reset();
  bassHarmonicLp_.reset();
  bassBodyDip_.reset();

  exciterHpIn_.reset();
  exciterHpOut_.reset();

  clearReverb();

  dialogueMidShelf_.reset();
  dialogueMidPeak_.reset();

  crossfeedDelayL_.fill(0.0f);
  crossfeedDelayR_.fill(0.0f);
  crossfeedIdx_ = 0;
  crossfeedLp_.reset();
  spatial_.reset();

  levRumbleHp_.reset();
  levHighShelf_.reset();
  levAvgMeanSq_ = -1.0;
  levGainDb_ = 0.0;
  levRecentPeakDb_ = -120.0;
  agEnvDb_ = -120.0;
  agGainDb_ = 0.0;

  nightShelf_.reset();
  nightComp_.reset();

  for (auto &f : loudnessFilters_) f.reset();
  loudnessGuard_.reset();

  limBufL_.fill(0.0f);
  limBufR_.fill(0.0f);
  limIdx_ = 0;
  limGain_ = 1.0;
  smoothedPreamp_ = 1.0;

  compressorReductionDb_.store(0.0f, std::memory_order_relaxed);
  limiterReductionDb_.store(0.0f, std::memory_order_relaxed);
}

void AudioDspEngine::reconfigureFilters(const AudioDspParams &p, double sr) {
  // 1. 32-band Graphic EQ (Q = 4.32, 1/3 octave).
  for (std::size_t i = 0; i < AudioDspParams::kEqBandCount; ++i) {
    designBiquad(eqFilters_[i], 0, kEqFrequencies[i], p.eqBandsDb[i], 4.32, sr);
  }

  // 1b. 6-band Parametric EQ.
  for (std::size_t i = 0; i < AudioDspParams::kParametricBandCount; ++i) {
    if (p.parametricEnabled) {
      const auto &b = p.parametricBands[i];
      designBiquad(peqFilters_[i], b.type, b.freqHz, b.gainDb, b.q, sr);
    } else {
      setIdentity(peqFilters_[i]);
    }
  }

  // 4. Tone controls (exact DaliNira frequencies & Q: 100 Hz / 1200 Hz / 10000 Hz).
  designBiquad(bassTone_, 1, 100.0, p.bassDb, 0.70, sr);
  designBiquad(midTone_, 0, 1200.0, p.midDb, 1.0, sr);
  designBiquad(trebleTone_, 2, 10000.0, p.trebleDb, 0.707, sr);

  // 5. DALI Bass Enhancer (exact computeBassEnhancerParams from audio_effects_runtime.js.in).
  if (p.bassEnhancerEnabled) {
    const double frequencyHz = std::clamp(static_cast<double>(p.bassEnhancerFreqHz), 35.0, 110.0);
    const double gainDb = std::clamp(static_cast<double>(p.bassEnhancerGainDb), 0.0, 18.0);
    const double harmonics = std::clamp(static_cast<double>(p.bassEnhancerHarmonicsPercent), 0.0, 100.0);
    const double width = std::clamp(static_cast<double>(p.bassEnhancerWidth), 0.5, 3.0);
    const double mix = std::clamp(static_cast<double>(p.bassEnhancerMixPercent), 0.0, 100.0) / 100.0;
    const double harmonicNorm = harmonics / 100.0;
    const double mixFactor = 0.65 + mix * 0.55;

    const double shelfGain = std::min(12.5, kBassTplShelfGain * 0.82 + gainDb * mixFactor * (1.0 - harmonicNorm * 0.12));
    const double subFreq = std::clamp(std::min(kBassTplSubFreq, frequencyHz * 0.70), 34.0, 96.0);
    const double subGain = std::min(10.5, kBassTplSubGain * 1.15 + gainDb * 0.46 * mixFactor);
    const double subQ = std::clamp(kBassTplSubQ * (0.86 + (width - 0.5) * 0.24), 0.55, 1.45);
    const double presFreq = std::clamp(std::min(kBassTplUpperFreq, subFreq * 1.85), 95.0, 170.0);
    const double presGain = std::min(3.2, kBassTplUpperGain + gainDb * 0.08 + mix * 0.7);
    const double presQ = std::clamp(kBassTplUpperQ * (0.9 + (width - 1.0) * 0.2), 0.7, 1.45);
    const double harmonicCutoff = std::clamp(frequencyHz * 1.15, 120.0, 220.0);
    const double dipFreq = std::clamp(frequencyHz * 2.6, 180.0, 380.0);
    const double dipGain = -std::min(0.8, gainDb * mix * 0.035);
    const double dipQ = std::clamp(0.8 + (width - 1.0) * 0.16, 0.55, 1.25);

    bassWetGain_ = std::min(0.035, mix * (0.001 + harmonicNorm * 0.015));
    bassDryGain_ = std::max(0.86, 0.98 - mix * 0.08);
    bassHarmonicDrive_ = 1.0 + harmonicNorm * 0.02;
    const double inputCompDb = kBassTplPreampDb - std::min(2.6, mix * 1.2 + gainDb * 0.05);
    const double outputTrimDb = std::max(
        kBassTplLimiterCeilingDb - 0.2,
        -std::min(2.8, shelfGain * 0.07 + subGain * 0.09 + presGain * 0.02 + bassWetGain_ * 4.5));
    bassInputGain_ = dbToLinear(inputCompDb);
    bassOutputGain_ = dbToLinear(outputTrimDb);
    bassCurveAmount_ = harmonics;

    designBiquad(bassLowShelf_, 1, frequencyHz, shelfGain, kBassTplShelfQ, sr);
    designBiquad(bassSubPeak_, 0, subFreq, subGain, subQ, sr);
    designBiquad(bassPresencePeak_, 0, presFreq, presGain, presQ, sr);
    designBiquad(bassHarmonicLp_, 3, harmonicCutoff, 0.0, 0.707, sr);
    designBiquad(bassBodyDip_, 0, dipFreq, dipGain, dipQ, sr);
  } else {
    setIdentity(bassLowShelf_);
    setIdentity(bassSubPeak_);
    setIdentity(bassPresencePeak_);
    setIdentity(bassHarmonicLp_);
    setIdentity(bassBodyDip_);
  }

  // 5b. Exciter (dual Butterworth HP @ freqHz).
  if (p.exciterEnabled) {
    const double cutoff = std::clamp(static_cast<double>(p.exciterFreqHz), 1000.0, 8000.0);
    designBiquad(exciterHpIn_, 4, cutoff, 0.0, 0.7071, sr);
    designBiquad(exciterHpOut_, 4, cutoff, 0.0, 0.7071, sr);
  } else {
    setIdentity(exciterHpIn_);
    setIdentity(exciterHpOut_);
  }

  // 6. Reverb (Freeverb tank; same design as audio_effects_runtime.js.in::
  // makeReverbImpulse). Room size is the decay time (RT60), damping softens
  // the tail inside the combs, HF ratio lowpasses the tail, and a short
  // pre-delay keeps the direct sound clear of the room.
  if (p.reverbEnabled) {
    static constexpr std::array<int, kReverbCombCount> kCombTuning{1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
    static constexpr std::array<int, kReverbAllpassCount> kAllpassTuning{556, 441, 341, 225};
    const double roomMs = std::clamp(static_cast<double>(p.reverbRoomSizeMs), 0.0, 3000.0);
    const double rt60 = std::max(100.0, roomMs) / 1000.0;
    const double damp = std::clamp(static_cast<double>(p.reverbDamping), 0.0, 1.0) * 0.4;
    const double scale = sr / 44100.0;
    for (std::size_t side = 0; side < 2; ++side) {
      const std::size_t spread = side * kReverbStereoSpread;
      for (std::size_t i = 0; i < kReverbCombCount; ++i) {
        ReverbComb &comb = reverbCombs_[side * kReverbCombCount + i];
        comb.length = std::clamp<std::size_t>(
            static_cast<std::size_t>(std::llround((kCombTuning[i] + spread) * scale)), 1, kMaxReverbCombSamples);
        if (comb.index >= comb.length) comb.index = 0;
        comb.feedback = std::min(0.985, std::pow(10.0, -3.0 * static_cast<double>(comb.length) / (sr * rt60)));
        comb.damp = damp;
      }
      for (std::size_t i = 0; i < kReverbAllpassCount; ++i) {
        ReverbAllpass &allpass = reverbAllpasses_[side * kReverbAllpassCount + i];
        allpass.length = std::clamp<std::size_t>(
            static_cast<std::size_t>(std::llround((kAllpassTuning[i] + spread) * scale)), 1, kMaxReverbAllpassSamples);
        if (allpass.index >= allpass.length) allpass.index = 0;
      }
    }
    const double preDelayMs = std::clamp(roomMs * 0.01, 0.0, 25.0);
    reverbPreDelayLen_ = std::min<std::size_t>(
        static_cast<std::size_t>(std::llround(preDelayMs * sr / 1000.0)), kMaxReverbPreDelaySamples - 1);
    if (reverbPreDelayIdx_ >= kMaxReverbPreDelaySamples) reverbPreDelayIdx_ = 0;
    const double hfRatio = std::clamp(static_cast<double>(p.reverbHfRatio), 0.001, 0.999);
    const double lpFreq = std::clamp(900.0 + hfRatio * 12000.0, 900.0, 18000.0);
    designBiquad(reverbLp_, 3, lpFreq, 0.0, 0.707, sr);
    wasReverbEnabled_ = true;
  } else {
    setIdentity(reverbLp_);
    if (wasReverbEnabled_) {
      clearReverb();
      wasReverbEnabled_ = false;
    }
  }

  // 7a. Dialogue Clarity (Mid/Side: lowshelf 150 Hz + peak 2500 Hz Q=0.9 on Mid).
  if (p.dialogueEnabled && p.dialogueStrengthPercent > 0.1f) {
    const double s = std::clamp(static_cast<double>(p.dialogueStrengthPercent) / 100.0, 0.0, 1.0);
    designBiquad(dialogueMidShelf_, 1, 150.0, -6.0 * s, 0.707, sr);
    designBiquad(dialogueMidPeak_, 0, 2500.0, 8.0 * s, 0.9, sr);
  } else {
    setIdentity(dialogueMidShelf_);
    setIdentity(dialogueMidPeak_);
  }

  // 7b. Headphone Crossfeed.
  if (p.crossfeedEnabled) {
    const double cutoff = std::clamp(static_cast<double>(p.crossfeedCutoffHz), 300.0, 2000.0);
    designBiquad(crossfeedLp_, 3, cutoff, 0.0, 0.7071, sr);
    crossfeedDelayLen_ = std::clamp<std::size_t>(
        static_cast<std::size_t>(std::llround(sr * std::clamp(static_cast<double>(p.crossfeedDelayMs), 0.1, 2.0) / 1000.0)),
        1, kMaxCrossfeedSamples - 1);
  } else {
    setIdentity(crossfeedLp_);
  }
  // 7b'. Spatial audio: configure() keeps its state unless the rate changes
  // or it is switched on from off.
  spatial_.configure(p.spatialAudio, sr);

  // 7c. K-Weighting filters for Levelling (BS.1770 shape).
  if (p.levellingEnabled) {
    designBiquad(levRumbleHp_, 4, 38.0, 0.0, 0.5, sr);
    designBiquad(levHighShelf_, 2, 1681.0, 4.0, 0.707, sr);
  } else {
    setIdentity(levRumbleHp_);
    setIdentity(levHighShelf_);
    levAvgMeanSq_ = -1.0;
    levGainDb_ = 0.0;
    levRecentPeakDb_ = -120.0;
  }
  if (!p.autoGainEnabled || p.levellingEnabled) {
    agEnvDb_ = -120.0;
    agGainDb_ = 0.0;
  }

  // 8b. Dedicated Night Mode lowshelf (120 Hz, -6*s dB).
  if (p.nightEnabled && p.nightStrengthPercent > 0.1f) {
    const double s = std::clamp(static_cast<double>(p.nightStrengthPercent) / 100.0, 0.0, 1.0);
    designBiquad(nightShelf_, 1, 120.0, -6.0 * s, 0.707, sr);
  } else {
    setIdentity(nightShelf_);
  }

  // 8c. AutoEq Loudness: the amount follows the page volume (processStereo),
  // so only (re)design the filters for the current amount here.
  if (p.loudnessEnabled && p.loudnessStrengthPercent > 0.1f) {
    designLoudnessFilters(loudnessAmount_, sr);
  } else {
    for (auto &f : loudnessFilters_) setIdentity(f);
    loudnessAmount_ = 0.0;
    loudnessDesignedAmount_ = -1.0;
  }

  // 9. User Limiter lookahead.
  limDelayLen_ = std::clamp<std::size_t>(
      static_cast<std::size_t>(std::llround(sr * std::clamp(static_cast<double>(p.limiterLookaheadMs), 0.0, 20.0) / 1000.0)),
      0, kMaxLookaheadSamples - 1);

  filtersConfigured_ = true;
}

// Quiet-volume compensation curve scaled by amount (0..1), one peaking filter
// per EQ32 band, as audio_effects_runtime.js.in::applyLoudnessParams.
void AudioDspEngine::designLoudnessFilters(double amount, double sr) {
  for (std::size_t i = 0; i < AudioDspParams::kEqBandCount; ++i) {
    designBiquad(loudnessFilters_[i], 0, kEqFrequencies[i], kLoudnessCurve[i] * amount, 4.32, sr);
  }
  loudnessDesignedAmount_ = amount;
}

void AudioDspEngine::processStereo(float *interleaved, std::size_t frames) {
  if (!interleaved || frames == 0) return;
  const ScopedDenormalFlush denormalFlush{};

  const double newSr = static_cast<double>(targetSampleRate_.load(std::memory_order_acquire));
  bool needReconfig = !filtersConfigured_;
  if (resetRequested_.exchange(false, std::memory_order_acq_rel)) {
    resetState();
  }
  if (std::abs(newSr - sampleRate_) > 1.0) {
    sampleRate_ = newSr;
    resetState();
    needReconfig = true;
  }
  if (readySlot_.load(std::memory_order_acquire) & kFreshBit) {
    // Hand back the slot we read last; take the newest published one.
    const int prevReady = readySlot_.exchange(readSlot_, std::memory_order_acq_rel);
    readSlot_ = prevReady & kSlotMask;
    active_ = paramSlots_[static_cast<std::size_t>(readSlot_)];
    needReconfig = true;
  }
  if (needReconfig) {
    reconfigureFilters(active_, sampleRate_);
  }

  if (!active_.enabled) {
    compressorReductionDb_.store(0.0f, std::memory_order_relaxed);
    limiterReductionDb_.store(0.0f, std::memory_order_relaxed);
    tapOutput(interleaved, frames);
    return;
  }

  const double sr = sampleRate_;
  const double dtBlock = static_cast<double>(frames) / sr;
  const double eqBasePreamp = dbToLinear(-1.5);  // web-equalizer-32.dl reference headroom
  const double targetMasterPreamp = dbToLinear(std::clamp(static_cast<double>(active_.preampDb), -24.0, 24.0));
  const double preampAlpha = 1.0 - std::exp(-1.0 / (0.015 * sr));

  // Stage-2 safety guard (-0.8 dB, ratio 20, release 60 ms).
  const double guardAtt = 1.0 - std::exp(-1.0 / (0.001 * sr));
  const double guardRel = 1.0 - std::exp(-1.0 / (0.060 * sr));

  // Stage 3: User Compressor.
  const bool compEn = active_.compressorEnabled;
  const double compThresh = std::clamp(static_cast<double>(active_.compressorThresholdDb), -60.0, 0.0);
  const double compRatio = std::clamp(static_cast<double>(active_.compressorRatio), 1.0, 20.0);
  const double compKnee = std::clamp(static_cast<double>(active_.compressorKneeDb), 0.0, 10.0);
  const double compMakeup = dbToLinear(std::clamp(static_cast<double>(active_.compressorMakeupDb), -12.0, 24.0));
  const double compAtt = 1.0 - std::exp(-1.0 / (std::max(0.0001, static_cast<double>(active_.compressorAttackMs) / 1000.0) * sr));
  const double compRel = 1.0 - std::exp(-1.0 / (std::max(0.01, static_cast<double>(active_.compressorReleaseMs) / 1000.0) * sr));

  // Stage 4: Tone trim.
  const bool toneEn = std::abs(active_.bassDb) > 0.01f || std::abs(active_.midDb) > 0.01f || std::abs(active_.trebleDb) > 0.01f;
  const double toneTrim = toneEn ? dbToLinear(-std::max(0.0, static_cast<double>(active_.bassDb)) * 0.333) : 1.0;

  // Stage 5: Bass Enhancer.
  const bool bassEn = active_.bassEnhancerEnabled;

  // Stage 5b: Exciter (exact audio_effects_runtime.js.in formula).
  const bool excEn = active_.exciterEnabled;
  const double excK = 1.0 + (std::clamp(static_cast<double>(active_.exciterAmountPercent), 0.0, 100.0) / 100.0) * 3.0;
  const double excWetRaw = (std::clamp(static_cast<double>(active_.exciterMixPercent), 0.0, 100.0) / 100.0) * 0.5;
  const double excDrive = excK / 4.0;
  const double excWetGain = excWetRaw / std::tanh(excK);
  const double excDryGain = 1.0 - 0.4 * excWetRaw;

  // Stage 6: Reverb levels (same as audio_effects_runtime.js.in). Freeverb
  // feeds the tank at 0.015 and scales the wet output by 3.
  const bool revEn = active_.reverbEnabled;
  const double revInGain = dbToLinear(std::clamp(static_cast<double>(active_.reverbInputGainDb), -96.0, 12.0));
  const double revWetVal = dbToLinear(std::clamp(static_cast<double>(active_.reverbWetDryDb), -96.0, 0.0));
  const double revDryGain = std::clamp(1.0 - revWetVal * 0.35, 0.55, 1.0);
  const double revWetGain = revWetVal * 3.0;

  // Stage 7: Stereo Expander & Balance.
  const double width = std::clamp(static_cast<double>(active_.stereoExpanderPercent) / 100.0, 0.0, 2.0);
  const double bal = std::clamp(static_cast<double>(active_.balance) / 100.0, -1.0, 1.0);
  const double balL = bal > 0.0 ? (1.0 - bal) : 1.0;
  const double balR = bal < 0.0 ? (1.0 + bal) : 1.0;

  // Stage 7a: Dialogue Clarity (Mid/Side).
  const bool dlgEn = active_.dialogueEnabled && active_.dialogueStrengthPercent > 0.1f;
  const double dlgS = std::clamp(static_cast<double>(active_.dialogueStrengthPercent) / 100.0, 0.0, 1.0);
  const double dlgSideGain = dbToLinear(-6.0 * dlgS);
  const double dlgTrimGain = dbToLinear(-3.0 * dlgS);

  // Stage 7b: Headphone Crossfeed.
  // Spatial audio replaces Crossfeed while it is on (Crossfeed keeps its settings).
  const bool cfEn = active_.crossfeedEnabled && !active_.spatialAudio.enabled &&
                    active_.crossfeedLevelPercent > 0.1f;
  const double cfLevel = (std::clamp(static_cast<double>(active_.crossfeedLevelPercent), 0.0, 100.0) / 100.0) * 0.5;
  const double cfDry = 1.0 / (1.0 + cfLevel);
  const double cfCross = cfLevel / (1.0 + cfLevel);

  // Stage 7c / 8: Levelling takes priority over Auto Gain when both are enabled.
  const bool levEn = active_.levellingEnabled;
  const bool agEn = !levEn && active_.autoGainEnabled;
  const double levGainLin = levEn ? dbToLinear(levGainDb_) : 1.0;
  const double agGainLin = agEn ? dbToLinear(agGainDb_) : 1.0;

  // Stage 8b: Dedicated Night Mode.
  const bool nightEn = active_.nightEnabled && active_.nightStrengthPercent > 0.1f;
  const double nightS = std::clamp(static_cast<double>(active_.nightStrengthPercent) / 100.0, 0.0, 1.0);
  const double nightRatio = 2.0 + 4.0 * nightS;
  const double nightTrim = dbToLinear(-0.6 * 24.0 * (1.0 - 1.0 / nightRatio) - 3.0 * nightS);
  const double nightAtt = 1.0 - std::exp(-1.0 / (0.010 * sr));
  const double nightRel = 1.0 - std::exp(-1.0 / (0.250 * sr));

  // The page volume applied upstream (element.volume in the Web Audio runtime).
  const double inputVolume = std::clamp(static_cast<double>(inputVolume_.load(std::memory_order_relaxed)), 0.0, 1.0);

  // Stage 8c: AutoEq Loudness. Exact computeLoudnessParams: the lower the page
  // volume, the more of the curve (none at full volume or when muted), reached
  // with the runtime's 100 ms smoothing.
  const bool loudEn = active_.loudnessEnabled && active_.loudnessStrengthPercent > 0.1f;
  if (loudEn) {
    const double strength = std::clamp(static_cast<double>(active_.loudnessStrengthPercent) / 100.0, 0.0, 1.0);
    const double attenuationDb = inputVolume > 0.0 ? -20.0 * std::log10(inputVolume) : 0.0;
    const double target = std::min(1.0, 2.0 * strength * attenuationDb / 17.0);
    if (loudnessAmount_ != target) {
      loudnessAmount_ += (target - loudnessAmount_) * (1.0 - std::exp(-dtBlock / 0.1));
      if (std::abs(target - loudnessAmount_) < 0.002) loudnessAmount_ = target;
    }
    if (std::abs(loudnessAmount_ - loudnessDesignedAmount_) > 0.0005) designLoudnessFilters(loudnessAmount_, sr);
  }
  const double loudGuardAtt = 1.0 - std::exp(-1.0 / (0.001 * sr));
  const double loudGuardRel = 1.0 - std::exp(-1.0 / (0.100 * sr));

  // Stage 9: User Limiter.
  const bool limEn = active_.limiterEnabled;
  const double limInGain = limEn ? dbToLinear(std::clamp(static_cast<double>(active_.limiterGainDb), -12.0, 12.0)) : 1.0;
  const double limCeiling = limEn ? dbToLinear(std::clamp(static_cast<double>(active_.limiterCeilingDb), -12.0, -0.05)) : 0.995;
  const double limRelAlpha = 1.0 - std::exp(-1.0 / (std::max(0.005, static_cast<double>(active_.limiterReleaseMs) / 1000.0) * sr));

  double maxCompRedDb = 0.0;
  double maxLimRedDb = 0.0;
  double blockLevMeanSq = 0.0;
  double blockLevPeak = 0.0;
  double blockAgSumSq = 0.0;

  for (std::size_t n = 0; n < frames; ++n) {
    const double rawL = static_cast<double>(interleaved[2 * n]);
    const double rawR = static_cast<double>(interleaved[2 * n + 1]);
    blockAgSumSq += 0.5 * (rawL * rawL + rawR * rawR);

    double l = rawL * eqBasePreamp;
    double r = rawR * eqBasePreamp;

    // 1. 32-band Graphic EQ.
    for (auto &f : eqFilters_) f.process(l, r);

    // 1b. 6-band Parametric EQ.
    if (active_.parametricEnabled) {
      for (auto &f : peqFilters_) f.process(l, r);
    }

    // 2. Stage-2 safety guard (-0.8 dB).
    {
      const double peak = std::max(std::abs(l), std::abs(r));
      const double redDb = safetyGuardComp_.process(peak, -0.8, 20.0, 0.0, guardAtt, guardRel);
      if (redDb < -0.001) {
        const double g = dbToLinear(redDb);
        l *= g;
        r *= g;
      }
    }

    // 3. Dynamic Compressor.
    if (compEn) {
      const double peak = std::max(std::abs(l), std::abs(r));
      const double redDb = userComp_.process(peak, compThresh, compRatio, compKnee, compAtt, compRel);
      const double g = dbToLinear(redDb) * compMakeup;
      l *= g;
      r *= g;
      maxCompRedDb = std::min(maxCompRedDb, redDb);
    }

    // 4. Tone controls (Bass / Mid / Treble + toneTrim).
    if (toneEn) {
      bassTone_.process(l, r);
      midTone_.process(l, r);
      trebleTone_.process(l, r);
      l *= toneTrim;
      r *= toneTrim;
    }

    // 5. DALI Bass Enhancer.
    if (bassEn) {
      l *= bassInputGain_;
      r *= bassInputGain_;
      bassLowShelf_.process(l, r);
      bassSubPeak_.process(l, r);
      bassPresencePeak_.process(l, r);
      double wL = l, wR = r;
      bassHarmonicLp_.process(wL, wR);
      wL = bassSaturation(wL * bassHarmonicDrive_, bassCurveAmount_) * bassWetGain_;
      wR = bassSaturation(wR * bassHarmonicDrive_, bassCurveAmount_) * bassWetGain_;
      l = l * bassDryGain_ + wL;
      r = r * bassDryGain_ + wR;
      bassBodyDip_.process(l, r);
      l *= bassOutputGain_;
      r *= bassOutputGain_;
    }

    // 5b. Exciter.
    if (excEn) {
      double sL = l, sR = r;
      exciterHpIn_.process(sL, sR);
      sL = std::tanh(4.0 * std::clamp(sL * excDrive, -1.0, 1.0));
      sR = std::tanh(4.0 * std::clamp(sR * excDrive, -1.0, 1.0));
      exciterHpOut_.process(sL, sR);
      l = l * excDryGain + sL * excWetGain;
      r = r * excDryGain + sR * excWetGain;
    }

    // 6. Reverb: dry signal plus a diffuse Freeverb tail (mono feed, stereo out).
    if (revEn) {
      const double inL = l * revInGain;
      const double inR = r * revInGain;
      // Pre-delay on the mono feed.
      const std::size_t preRead = (reverbPreDelayIdx_ + kMaxReverbPreDelaySamples - reverbPreDelayLen_)
                                  % kMaxReverbPreDelaySamples;
      reverbPreDelay_[reverbPreDelayIdx_] = static_cast<float>((inL + inR) * 0.015);
      const double feed = static_cast<double>(reverbPreDelay_[preRead]);
      reverbPreDelayIdx_ = (reverbPreDelayIdx_ + 1) % kMaxReverbPreDelaySamples;
      double tank[2] = {0.0, 0.0};
      for (std::size_t side = 0; side < 2; ++side) {
        double sum = 0.0;
        for (std::size_t i = 0; i < kReverbCombCount; ++i) {
          ReverbComb &comb = reverbCombs_[side * kReverbCombCount + i];
          const double out = static_cast<double>(comb.buffer[comb.index]);
          comb.store = flushDenormal(out * (1.0 - comb.damp) + comb.store * comb.damp);
          comb.buffer[comb.index] = static_cast<float>(flushDenormal(feed + comb.store * comb.feedback));
          if (++comb.index >= comb.length) comb.index = 0;
          sum += out;
        }
        for (std::size_t i = 0; i < kReverbAllpassCount; ++i) {
          ReverbAllpass &allpass = reverbAllpasses_[side * kReverbAllpassCount + i];
          const double delayed = static_cast<double>(allpass.buffer[allpass.index]);
          allpass.buffer[allpass.index] = static_cast<float>(flushDenormal(sum + delayed * 0.5));
          if (++allpass.index >= allpass.length) allpass.index = 0;
          sum = delayed - sum;
        }
        tank[side] = sum;
      }
      reverbLp_.process(tank[0], tank[1]);
      l = inL * revDryGain + tank[0] * revWetGain;
      r = inR * revDryGain + tank[1] * revWetGain;
    }

    // 7. Stereo Expander & Balance.
    if (std::abs(width - 1.0) > 0.005) {
      const double mid = 0.5 * (l + r);
      const double side = 0.5 * (l - r) * width;
      l = mid + side;
      r = mid - side;
    }
    l *= balL;
    r *= balR;

    // 7a. Dialogue Clarity (Mid/Side).
    if (dlgEn) {
      double mid = 0.5 * (l + r);
      double side = 0.5 * (l - r) * dlgSideGain;
      mid = dialogueMidShelf_.processMono(mid);
      mid = dialogueMidPeak_.processMono(mid);
      l = (mid + side) * dlgTrimGain;
      r = (mid - side) * dlgTrimGain;
    }

    // 7b. Headphone Crossfeed.
    if (cfEn) {
      const std::size_t readIdx = (crossfeedIdx_ + kMaxCrossfeedSamples - crossfeedDelayLen_) % kMaxCrossfeedSamples;
      double dL = static_cast<double>(crossfeedDelayL_[readIdx]);
      double dR = static_cast<double>(crossfeedDelayR_[readIdx]);
      crossfeedDelayL_[crossfeedIdx_] = static_cast<float>(l);
      crossfeedDelayR_[crossfeedIdx_] = static_cast<float>(r);
      crossfeedIdx_ = (crossfeedIdx_ + 1) % kMaxCrossfeedSamples;
      crossfeedLp_.process(dL, dR);
      l = l * cfDry + dR * cfCross;
      r = r * cfDry + dL * cfCross;
    }
    // 7b'. Spatial audio (returns at once, bit-exact, while off).
    spatial_.process(l, r);

    // 7c. Loudness Levelling (K-weighted detector + smooth gain).
    if (levEn) {
      double kL = l, kR = r;
      levRumbleHp_.process(kL, kR);
      levHighShelf_.process(kL, kR);
      blockLevMeanSq += 0.5 * (kL * kL + kR * kR);
      blockLevPeak = std::max(blockLevPeak, std::max(std::abs(l), std::abs(r)));
      l *= levGainLin;
      r *= levGainLin;
    }

    // 8. Auto Gain (when Levelling is off).
    if (agEn) {
      l *= agGainLin;
      r *= agGainLin;
    }

    // 8b. Dedicated Night Mode (lowshelf 120 Hz + compressor -24 dB + trim).
    if (nightEn) {
      nightShelf_.process(l, r);
      const double peak = std::max(std::abs(l), std::abs(r));
      const double redDb = nightComp_.process(peak, -24.0, nightRatio, 6.0, nightAtt, nightRel);
      const double g = dbToLinear(redDb) * nightTrim;
      l *= g;
      r *= g;
    }

    // 8c. AutoEq Loudness + -1 dBFS guard.
    if (loudEn) {
      for (auto &f : loudnessFilters_) f.process(l, r);
      const double peak = std::max(std::abs(l), std::abs(r));
      const double redDb = loudnessGuard_.process(peak, -1.0, 20.0, 0.0, loudGuardAtt, loudGuardRel);
      if (redDb < -0.001) {
        const double g = dbToLinear(redDb);
        l *= g;
        r *= g;
      }
    }

    // 9. User Limiter (lookahead + input drive + ceiling).
    if (limEn) {
      l *= limInGain;
      r *= limInGain;
      const double peak = std::max(std::abs(l), std::abs(r));
      const double neededGain = peak > limCeiling ? (limCeiling / peak) : 1.0;
      if (neededGain < limGain_) {
        limGain_ = neededGain;
      } else {
        limGain_ += limRelAlpha * (neededGain - limGain_);
      }
      double outL = l, outR = r;
      if (limDelayLen_ > 0) {
        const std::size_t readIdx = (limIdx_ + kMaxLookaheadSamples - limDelayLen_) % kMaxLookaheadSamples;
        outL = static_cast<double>(limBufL_[readIdx]);
        outR = static_cast<double>(limBufR_[readIdx]);
        limBufL_[limIdx_] = static_cast<float>(l);
        limBufR_[limIdx_] = static_cast<float>(r);
        limIdx_ = (limIdx_ + 1) % kMaxLookaheadSamples;
      }
      l = outL * limGain_;
      r = outR * limGain_;
      maxLimRedDb = std::min(maxLimRedDb, linearToDb(limGain_));
    }

    // 10. Master Output Preamp (matches runtimeGain at end of chain).
    smoothedPreamp_ += preampAlpha * (targetMasterPreamp - smoothedPreamp_);
    l *= smoothedPreamp_;
    r *= smoothedPreamp_;

    // Final NaN / hard-clip safety guard.
    if (!std::isfinite(l)) l = 0.0;
    if (!std::isfinite(r)) r = 0.0;
    interleaved[2 * n] = static_cast<float>(std::clamp(l, -1.0, 1.0));
    interleaved[2 * n + 1] = static_cast<float>(std::clamp(r, -1.0, 1.0));
  }

  // Update block-rate Levelling / Auto Gain controllers (matching audio_effects_runtime.js.in).
  if (levEn) {
    // Judge the content, not the page's volume control, which must keep
    // working; the peak guard uses what is really being played (runLevellingStep).
    const double meanSq = inputVolume > 0.001
        ? blockLevMeanSq / static_cast<double>(frames) / (inputVolume * inputVolume)
        : 0.0;
    const double peakDb = linearToDb(blockLevPeak);
    levRecentPeakDb_ = std::max(peakDb, levRecentPeakDb_ - dtBlock);
    const double targetDb = std::clamp(static_cast<double>(active_.levellingTargetDb), -24.0, -12.0);
    const double maxGainDb = std::clamp(static_cast<double>(active_.levellingMaxGainDb), 0.0, 18.0);
    double gain = std::min(levGainDb_, maxGainDb);
    if (10.0 * std::log10(std::max(1e-12, meanSq)) >= -50.0) {
      if (levAvgMeanSq_ < 0.0) {
        levAvgMeanSq_ = meanSq;
      } else {
        levAvgMeanSq_ += (meanSq - levAvgMeanSq_) * (1.0 - std::exp(-dtBlock / 3.0));
      }
      const double wanted = std::clamp(targetDb - 10.0 * std::log10(std::max(1e-12, levAvgMeanSq_)), -12.0, maxGainDb);
      gain = (wanted > gain) ? std::min(wanted, gain + 1.5 * dtBlock)
                             : std::max(wanted, gain - 8.0 * dtBlock);
    }
    levGainDb_ = std::max(-12.0, std::min(gain, -1.0 - levRecentPeakDb_));
  } else if (agEn) {
    const double rms = std::sqrt(std::max(1e-12, blockAgSumSq / static_cast<double>(frames)));
    const double inputDb = linearToDb(rms);
    const double envTau = (inputDb > agEnvDb_) ? 0.035 : 0.240;
    agEnvDb_ += (inputDb - agEnvDb_) * (1.0 - std::exp(-dtBlock / envTau));
    const double targetDb = std::clamp(static_cast<double>(active_.autoGainTargetDbfs), -24.0, 0.0);
    const double maxGainDb = std::clamp(static_cast<double>(active_.autoGainMaxGainDb), 0.0, 24.0);
    const double wanted = std::clamp(targetDb - agEnvDb_, -12.0, maxGainDb);
    const double attS = (active_.autoGainSpeed == 2) ? 0.045 : (active_.autoGainSpeed == 0 ? 0.180 : 0.095);
    const double relS = (active_.autoGainSpeed == 2) ? 0.220 : (active_.autoGainSpeed == 0 ? 0.520 : 0.340);
    const double gainTau = (wanted > agGainDb_) ? attS : relS;
    agGainDb_ += (wanted - agGainDb_) * (1.0 - std::exp(-dtBlock / gainTau));
    agGainDb_ = std::clamp(agGainDb_, -12.0, maxGainDb);
  }

  // Store signed (<= 0.0 dB) gain reduction matching Web Audio DynamicsCompressorNode.reduction.
  compressorReductionDb_.store(static_cast<float>(compEn ? maxCompRedDb : 0.0), std::memory_order_relaxed);
  limiterReductionDb_.store(static_cast<float>(limEn ? maxLimRedDb : 0.0), std::memory_order_relaxed);
  tapOutput(interleaved, frames);
}

}  // namespace dalinira::audio
