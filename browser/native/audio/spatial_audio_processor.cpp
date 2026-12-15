#include "spatial_audio_processor.h"

#include <algorithm>
#include <cmath>

namespace dalinira::audio {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 2.0 * kPi;

// Spherical head (spec 6.2).
constexpr double kHeadRadius = 0.0875;  // m
constexpr double kSoundSpeed = 343.0;   // m/s
constexpr double kAlphaMin = 0.1;       // Brown–Duda
constexpr double kThetaMin = 150.0 * kPi / 180.0;

constexpr double kCrossoverHz = 120.0;  // bass below stays untouched (LR4)
constexpr double kButterworthQ = 0.7071067811865476;
constexpr double kFrontCueHz = 3000.0;
constexpr double kFrontCueDb = 1.5;
constexpr double kReflectionLpHz = 5000.0;
constexpr double kRotateSpreadRad = 20.0 * kPi / 180.0;
constexpr double kMaxRoomGain = 0.45;
// A rotating source passes each ear's near side, where the frontal-normalised
// shadow lifts the highs; −1.2 dB keeps the broadband level within ±1 dB.
constexpr double kRotateLevelTrim = 0.871;
constexpr double kFadeSeconds = 0.05;           // mode switch and on/off
constexpr double kSmoothSeconds = 0.02;         // mix and width
constexpr double kControlSmoothSeconds = 0.05;  // angle and room

// Early reflections: 4 from the same side and 4 from the opposite side per ear
// (8 per ear, 3–25 ms), mirrored between the ears.
constexpr std::array<double, 4> kOwnTapMs = {3.1, 7.9, 13.3, 19.6};
constexpr std::array<double, 4> kOwnTapGain = {0.80, 0.62, 0.48, 0.36};
constexpr std::array<double, 4> kCrossTapMs = {5.2, 10.7, 16.1, 23.8};
constexpr std::array<double, 4> kCrossTapGain = {0.70, 0.55, 0.42, 0.30};

constexpr double tapEnergy() {
  double sum = 0.0;
  for (double g : kOwnTapGain) sum += g * g;
  for (double g : kCrossTapGain) sum += g * g;
  return sum;
}

double finiteClamp(float value, double lo, double hi, double fallback) {
  const double v = static_cast<double>(value);
  return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
}

SpatialAudioSettings sanitized(const SpatialAudioSettings &in) {
  SpatialAudioSettings out = in;
  out.angleDeg = static_cast<float>(finiteClamp(in.angleDeg, 20.0, 60.0, 30.0));
  out.headphoneRoomPercent = static_cast<float>(finiteClamp(in.headphoneRoomPercent, 0.0, 100.0, 35.0));
  out.rotateRoomPercent = static_cast<float>(finiteClamp(in.rotateRoomPercent, 0.0, 100.0, 45.0));
  out.mixPercent = static_cast<float>(finiteClamp(in.mixPercent, 0.0, 100.0, 100.0));
  out.widthPercent = static_cast<float>(finiteClamp(in.widthPercent, 0.0, 100.0, 50.0));
  out.rotationHz = static_cast<float>(finiteClamp(in.rotationHz, 0.02, 0.5, 0.08));
  if (static_cast<std::uint8_t>(in.mode) > static_cast<std::uint8_t>(SpatialAudioMode::Rotate)) {
    out.mode = SpatialAudioMode::Headphone;
  }
  return out;
}

enum class Shape { Lowpass, Peaking };

void designRbj(SpatialAudioProcessor::Biquad &f, Shape shape, double hz, double gainDb, double q, double sr) {
  const double w0 = kTwoPi * std::clamp(hz, 10.0, sr * 0.45) / sr;
  const double cw = std::cos(w0), alpha = std::sin(w0) / (2.0 * q);
  double b0, b1, b2, a0, a1, a2;
  if (shape == Shape::Lowpass) {
    b0 = (1.0 - cw) / 2.0; b1 = 1.0 - cw; b2 = b0;
    a0 = 1.0 + alpha; a1 = -2.0 * cw; a2 = 1.0 - alpha;
  } else {
    const double a = std::pow(10.0, gainDb / 40.0);
    b0 = 1.0 + alpha * a; b1 = -2.0 * cw; b2 = 1.0 - alpha * a;
    a0 = 1.0 + alpha / a; a1 = -2.0 * cw; a2 = 1.0 - alpha / a;
  }
  f.b0 = b0 / a0; f.b1 = b1 / a0; f.b2 = b2 / a0; f.a1 = a1 / a0; f.a2 = a2 / a0;
}

double wrapPi(double a) {
  while (a > kPi) a -= kTwoPi;
  while (a < -kPi) a += kTwoPi;
  return a;
}

// Woodworth path term for the angle ψ between the source and the ear axis:
// direct (−cos ψ) on the near side, wrapped around the head beyond 90°.
// The far/near difference is (a/c)(θ + sin θ).
double woodworthSeconds(double psi) {
  const double f = psi <= kPi / 2.0 ? -std::cos(psi) : psi - kPi / 2.0;
  return (kHeadRadius / kSoundSpeed) * (1.0 + f);
}

// Brown–Duda: α(ψ) = (1 + αmin/2) + (1 − αmin/2)·cos(ψ/θmin·π).
double shadowAlpha(double psi) {
  return (1.0 + kAlphaMin / 2.0) + (1.0 - kAlphaMin / 2.0) * std::cos(psi / kThetaMin * kPi);
}

}  // namespace

void SpatialAudioProcessor::Binaural::clear() {
  paths = {};
  for (Biquad &f : frontCue) f.clear();
  reflectionLp = {};
  primed = false;
}

SpatialAudioProcessor::SpatialAudioProcessor()
    : historyM_(kHistory, 0.0), historyS_(kHistory, 0.0) {}

void SpatialAudioProcessor::designFilters() {
  const double sr = sampleRate_;
  for (int ch = 0; ch < 2; ++ch) {
    designRbj(lowA_[ch], Shape::Lowpass, kCrossoverHz, 0.0, kButterworthQ, sr);
    lowB_[ch].b0 = lowA_[ch].b0; lowB_[ch].b1 = lowA_[ch].b1; lowB_[ch].b2 = lowA_[ch].b2;
    lowB_[ch].a1 = lowA_[ch].a1; lowB_[ch].a2 = lowA_[ch].a2;
    // LR4 sum = allpass with the Butterworth denominator, numerator reversed.
    allpass_[ch].b0 = lowA_[ch].a2; allpass_[ch].b1 = lowA_[ch].a1; allpass_[ch].b2 = 1.0;
    allpass_[ch].a1 = lowA_[ch].a1; allpass_[ch].a2 = lowA_[ch].a2;
    designRbj(headphone_.frontCue[ch], Shape::Peaking, kFrontCueHz, kFrontCueDb, 1.0, sr);
    designRbj(rotate_.frontCue[ch], Shape::Peaking, kFrontCueHz, kFrontCueDb, 1.0, sr);
  }
  // Brown–Duda one-pole/one-zero, bilinear, normalised to a frontal source
  // (ψ = 90° at both ears) so straight ahead is exactly flat.
  headphone_.levelTrim = 1.0;
  rotate_.levelTrim = kRotateLevelTrim;
  shadowK_ = 2.0 * sr;
  shadowBeta_ = 2.0 * kSoundSpeed / kHeadRadius;
  const double frontal = shadowAlpha(kPi / 2.0);
  shadowInvDen_ = 1.0 / (frontal * shadowK_ + shadowBeta_);
  shadowA1_ = (shadowBeta_ - frontal * shadowK_) * shadowInvDen_;
  reflectionLpCoef_ = 1.0 - std::exp(-kTwoPi * kReflectionLpHz / sr);
  for (std::size_t i = 0; i < 4; ++i) {
    ownTaps_[i] = std::min<std::size_t>(kHistory - 2, static_cast<std::size_t>(std::llround(kOwnTapMs[i] * sr / 1000.0)));
    crossTaps_[i] = std::min<std::size_t>(kHistory - 2, static_cast<std::size_t>(std::llround(kCrossTapMs[i] * sr / 1000.0)));
  }
  // Speakers: 0.1 ms cross delay (the most coherent end of 0.1–0.25 ms) and a
  // cross lowpass opening from 2 to 6 kHz as width grows.
  const double width = settings_.widthPercent / 100.0;
  designRbj(speakers_.sideLp, Shape::Lowpass, 2000.0 + 4000.0 * width, 0.0, kButterworthQ, sr);
  speakers_.delaySamples = 0.1 * sr / 1000.0;
  smoothing_ = 1.0 - std::exp(-1.0 / (kSmoothSeconds * sr));
  controlSmoothing_ = 1.0 - std::exp(-static_cast<double>(kControlInterval) / (kControlSmoothSeconds * sr));
  modeFadeStep_ = 1.0 / (kFadeSeconds * sr);
  enabledStep_ = modeFadeStep_;
}

void SpatialAudioProcessor::reset() {
  for (int ch = 0; ch < 2; ++ch) {
    lowA_[ch].clear(); lowB_[ch].clear(); allpass_[ch].clear();
  }
  std::fill(historyM_.begin(), historyM_.end(), 0.0);
  std::fill(historyS_.begin(), historyS_.end(), 0.0);
  writeIndex_ = 0;
  headphone_.clear();
  rotate_.clear();
  speakers_.sideLp.clear();
  controlCountdown_ = 0;
  modeFade_ = 1.0;
}

void SpatialAudioProcessor::configure(const SpatialAudioSettings &requested, double sampleRate) {
  const double sr = std::isfinite(sampleRate) ? std::clamp(sampleRate, 8000.0, 192000.0) : 48000.0;
  const SpatialAudioSettings next = sanitized(requested);
  const bool first = !configured_;
  const bool rateChanged = first || sr != sampleRate_;
  const SpatialAudioMode oldMode = mode_;
  settings_ = next;
  sampleRate_ = sr;
  designFilters();

  mixTarget_ = next.mixPercent / 100.0;
  headphone_.roomTarget = kMaxRoomGain * next.headphoneRoomPercent / 100.0;
  rotate_.roomTarget = kMaxRoomGain * next.rotateRoomPercent / 100.0;
  // Square-root taper: audible from the middle of the dial, at most +3.5 dB
  // of side gain at 100 % so anti-phase content stays within +6 dB (the
  // crossover allpass already lifts clipped peaks a little).
  speakers_.widthTarget = 0.5 * std::sqrt(next.widthPercent / 100.0);

  if (first) {
    reset();
    mode_ = previousMode_ = next.mode;
    enabledGain_ = next.enabled ? 1.0 : 0.0;
    mix_ = mixTarget_;
    speakers_.width = speakers_.widthTarget;
    configured_ = true;
    return;
  }
  if (rateChanged) reset();
  if (next.enabled && enabledGain_ <= 0.0) {
    // Switching on from fully off: start from clean history, fade in.
    reset();
    mode_ = previousMode_ = next.mode;
    mix_ = mixTarget_;
    speakers_.width = speakers_.widthTarget;
    return;
  }
  if (next.mode != oldMode) {
    if (next.mode == previousMode_ && modeFade_ < 1.0) {
      // Switching back mid-fade: reverse the running fade instead of jumping.
      previousMode_ = oldMode;
      mode_ = next.mode;
      modeFade_ = 1.0 - modeFade_;
    } else {
      previousMode_ = oldMode;
      mode_ = next.mode;
      modeFade_ = 0.0;
      if (mode_ == SpatialAudioMode::Headphone) headphone_.clear();
      if (mode_ == SpatialAudioMode::Rotate) rotate_.clear();
      if (mode_ == SpatialAudioMode::Speakers) {
        speakers_.sideLp.clear();
        speakers_.width = speakers_.widthTarget;
      }
    }
    controlCountdown_ = 0;
  }
}

void SpatialAudioProcessor::updateControl(Binaural &b, bool rotating) {
  const double targetAngle = rotating ? kRotateSpreadRad : settings_.angleDeg * kPi / 180.0;
  if (rotating) {
    phase_ += kTwoPi * settings_.rotationHz * kControlInterval / sampleRate_;
    phase_ = std::fmod(phase_, kTwoPi);
    if (phase_ < 0.0) phase_ += kTwoPi;
  }
  if (!b.primed) {
    b.angleRad = targetAngle;
    b.roomGain = b.roomTarget;
  } else if (!rotating && std::abs(targetAngle - b.angleRad) < 1e-7 && std::abs(b.roomTarget - b.roomGain) < 1e-9) {
    // Static headphone image has settled: hold every path where it is.
    for (EarPath &p : b.paths) { p.delayStep = 0.0; p.alphaStep = 0.0; }
    return;
  } else {
    b.angleRad += (targetAngle - b.angleRad) * controlSmoothing_;
    b.roomGain += (b.roomTarget - b.roomGain) * controlSmoothing_;
  }
  b.trim = b.levelTrim / std::sqrt(1.0 + b.roomGain * b.roomGain * tapEnergy());

  const double centre = rotating ? phase_ : 0.0;
  const double azimuth[3] = {centre, centre - b.angleRad, centre + b.angleRad};
  for (int s = 0; s < 3; ++s) {
    // Angle between the source and each ear axis (left ear at −90°, right at +90°).
    const double psiL = std::abs(wrapPi(azimuth[s] + kPi / 2.0));
    const double psiR = std::abs(wrapPi(azimuth[s] - kPi / 2.0));
    const double tL = woodworthSeconds(psiL), tR = woodworthSeconds(psiR);
    const double nearest = std::min(tL, tR);
    const double delay[2] = {(tL - nearest) * sampleRate_, (tR - nearest) * sampleRate_};
    const double alpha[2] = {shadowAlpha(psiL), shadowAlpha(psiR)};
    for (int e = 0; e < 2; ++e) {
      EarPath &p = b.paths[static_cast<std::size_t>(s * 2 + e)];
      const double d = std::min(delay[e], static_cast<double>(kHistory - 2));
      if (!b.primed) {
        p.delay = d; p.alpha = alpha[e]; p.delayStep = 0.0; p.alphaStep = 0.0;
      } else {
        p.delayStep = (d - p.delay) / kControlInterval;
        p.alphaStep = (alpha[e] - p.alpha) / kControlInterval;
      }
    }
  }
  b.primed = true;
}

double SpatialAudioProcessor::readHistory(const std::vector<double> &history, double delay) const {
  // Callers keep 0 ≤ delay ≤ kHistory − 2 (updateControl clamps every target
  // and ramps only move between two valid values).
  constexpr std::size_t mask = kHistory - 1;
  // Signed conversion: double→uint64 is a slow branchy sequence on x86-64.
  const auto signedWhole = static_cast<std::int64_t>(delay);
  const auto whole = static_cast<std::size_t>(signedWhole);
  const double frac = delay - static_cast<double>(signedWhole);
  const double a = history[(writeIndex_ - whole) & mask];
  const double b = history[(writeIndex_ - whole - 1) & mask];
  return a + (b - a) * frac;
}

void SpatialAudioProcessor::renderBinaural(Binaural &b, double &outL, double &outR) {
  double y[6];
  for (std::size_t i = 0; i < 6; ++i) {
    EarPath &p = b.paths[i];
    p.delay += p.delayStep;
    p.alpha += p.alphaStep;
    const double x = readHistory(i < 2 ? historyM_ : historyS_, p.delay);
    const double b0 = (p.alpha * shadowK_ + shadowBeta_) * shadowInvDen_;
    const double b1 = (shadowBeta_ - p.alpha * shadowK_) * shadowInvDen_;
    y[i] = b0 * x + b1 * p.x1 - shadowA1_ * p.y1;
    p.x1 = x;
    p.y1 = y[i];
  }
  // Centre source plus the side pair (A fed +S, B fed −S); 0.5 is the
  // two-speaker side gain, so a centred signal keeps exactly unity.
  double earL = y[0] + 0.5 * (y[2] - y[4]);
  double earR = y[1] + 0.5 * (y[3] - y[5]);
  if (b.roomGain > 1e-6) {
    constexpr std::size_t mask = kHistory - 1;
    // Own-side taps see L = M + S, opposite-side taps see R = M − S, so in
    // mid/side: reflL = RM + RS and reflR = RM − RS.
    double rm = 0.0, rs = 0.0;
    for (std::size_t i = 0; i < 4; ++i) {
      const std::size_t own = (writeIndex_ - ownTaps_[i]) & mask;
      const std::size_t cross = (writeIndex_ - crossTaps_[i]) & mask;
      rm += kOwnTapGain[i] * historyM_[own] + kCrossTapGain[i] * historyM_[cross];
      rs += kOwnTapGain[i] * historyS_[own] - kCrossTapGain[i] * historyS_[cross];
    }
    const double reflL = rm + rs, reflR = rm - rs;
    b.reflectionLp[0] += reflectionLpCoef_ * (reflL - b.reflectionLp[0]);
    b.reflectionLp[1] += reflectionLpCoef_ * (reflR - b.reflectionLp[1]);
    earL += b.roomGain * b.reflectionLp[0];
    earR += b.roomGain * b.reflectionLp[1];
  }
  outL = b.frontCue[0].process(earL * b.trim);
  outR = b.frontCue[1].process(earR * b.trim);
}

void SpatialAudioProcessor::renderSpeakers(double &outL, double &outR) {
  speakers_.width += (speakers_.widthTarget - speakers_.width) * smoothing_;
  const double mid = historyM_[writeIndex_];
  const double side = historyS_[writeIndex_];
  // Mid stays untouched (centre level exact); the side gets a delayed,
  // lowpassed copy of itself, which widens the image on near speakers.
  const double delayedSide = readHistory(historyS_, speakers_.delaySamples);
  const double wide = side + speakers_.width * speakers_.sideLp.process(delayedSide);
  outL = mid + wide;
  outR = mid - wide;
}

void SpatialAudioProcessor::renderMode(SpatialAudioMode mode, double &outL, double &outR) {
  switch (mode) {
    case SpatialAudioMode::Speakers: renderSpeakers(outL, outR); break;
    case SpatialAudioMode::Rotate: renderBinaural(rotate_, outL, outR); break;
    case SpatialAudioMode::Headphone:
    default: renderBinaural(headphone_, outL, outR); break;
  }
}

void SpatialAudioProcessor::process(double &left, double &right) {
  if (!configured_) return;
  if (!settings_.enabled && enabledGain_ <= 0.0) return;  // off: bit-exact passthrough

  const double inL = left, inR = right;
  enabledGain_ = settings_.enabled ? std::min(1.0, enabledGain_ + enabledStep_)
                                   : std::max(0.0, enabledGain_ - enabledStep_);

  const double lowL = lowB_[0].process(lowA_[0].process(inL));
  const double lowR = lowB_[1].process(lowA_[1].process(inR));
  const double highL = allpass_[0].process(inL) - lowL;
  const double highR = allpass_[1].process(inR) - lowR;
  historyM_[writeIndex_] = 0.5 * (highL + highR);
  historyS_[writeIndex_] = 0.5 * (highL - highR);

  const bool fading = modeFade_ < 1.0;
  if (--controlCountdown_ <= 0) {
    controlCountdown_ = kControlInterval;
    auto active = [&](SpatialAudioMode m) { return mode_ == m || (fading && previousMode_ == m); };
    if (active(SpatialAudioMode::Headphone)) updateControl(headphone_, false);
    if (active(SpatialAudioMode::Rotate)) updateControl(rotate_, true);
  }

  double wetL = 0.0, wetR = 0.0;
  renderMode(mode_, wetL, wetR);
  if (fading) {
    double prevL = 0.0, prevR = 0.0;
    renderMode(previousMode_, prevL, prevR);
    modeFade_ = std::min(1.0, modeFade_ + modeFadeStep_);
    wetL = prevL + modeFade_ * (wetL - prevL);
    wetR = prevR + modeFade_ * (wetR - prevR);
  }

  mix_ += (mixTarget_ - mix_) * smoothing_;
  const double outHighL = highL + mix_ * (wetL - highL);
  const double outHighR = highR + mix_ * (wetR - highR);
  const double outL = inL + enabledGain_ * (lowL + outHighL - inL);
  const double outR = inR + enabledGain_ * (lowR + outHighR - inR);

  writeIndex_ = (writeIndex_ + 1) & (kHistory - 1);
  if (!std::isfinite(outL) || !std::isfinite(outR)) {
    reset();  // never let a non-finite state ring on
    return;   // left/right keep the input
  }
  left = outL;
  right = outR;
}

void SpatialAudioProcessor::processBlock(double *left, double *right, std::size_t frames) {
  for (std::size_t i = 0; i < frames; ++i) process(left[i], right[i]);
}

}  // namespace dalinira::audio
