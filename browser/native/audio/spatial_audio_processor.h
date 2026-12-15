#pragma once

// Spatial audio (Uzamsal Ses), approach B of docs/plans/2026-12-12-spatial-audio-design.md:
// a mathematical spherical-head model (Woodworth ITD, Brown–Duda head shadow,
// a small front cue and early reflections), with bass below 120 Hz bypassed.
// Real-time safe: every buffer is allocated in the constructor; configure(),
// reset() and process() never allocate or lock.

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace dalinira::audio {

enum class SpatialAudioMode : std::uint8_t { Headphone = 0, Speakers = 1, Rotate = 2 };

struct SpatialAudioSettings {
  bool enabled = false;
  SpatialAudioMode mode = SpatialAudioMode::Headphone;
  float angleDeg = 30.0f;              // headphone: virtual speaker angle, 20–60
  float headphoneRoomPercent = 35.0f;  // headphone: early reflections, 0–100
  float rotateRoomPercent = 45.0f;     // rotate: early reflections, 0–100
  float mixPercent = 100.0f;           // all modes: wet/dry, 0–100
  float widthPercent = 50.0f;          // speakers: widening, 0–100
  float rotationHz = 0.08f;            // rotate: turns per second, 0.02–0.5
};

class SpatialAudioProcessor {
 public:
  SpatialAudioProcessor();

  // Audio thread. A sample-rate change, or switching on from off, clears the state.
  void configure(const SpatialAudioSettings &settings, double sampleRate);
  void reset();
  void process(double &left, double &right);
  void processBlock(double *left, double *right, std::size_t frames);

  double rotationPhaseForTest() const { return phase_; }

  struct Biquad {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0, z1 = 0.0, z2 = 0.0;
    double process(double x) {
      const double y = b0 * x + z1;
      z1 = b1 * x - a1 * y + z2;
      z2 = b2 * x - a2 * y;
      return y;
    }
    void clear() { z1 = z2 = 0.0; }
  };

 private:
  // One virtual-source-to-ear path: a fractional delay plus a Brown–Duda
  // one-pole/one-zero head-shadow filter. Delay and α ramp linearly between
  // control points so moving sources never step.
  struct EarPath {
    double delay = 0.0, delayStep = 0.0;
    double alpha = 1.0, alphaStep = 0.0;
    double x1 = 0.0, y1 = 0.0;
  };
  // Headphone and rotate share this renderer; each mode owns one instance so a
  // mode switch can crossfade two independent states.
  struct Binaural {
    // [centre→L, centre→R, side A (−θ, fed +S)→L, A→R, side B (+θ, fed −S)→L, B→R].
    // The mid is one virtual centre source, so a centred signal never meets
    // the comb filter two coherent speakers would cause.
    std::array<EarPath, 6> paths{};
    std::array<Biquad, 2> frontCue{};
    std::array<double, 2> reflectionLp{};
    double angleRad = 0.0;           // smoothed virtual speaker half-angle
    double roomGain = 0.0;           // smoothed reflection gain
    double roomTarget = 0.0;
    double trim = 1.0;               // keeps the level with reflections added
    double levelTrim = 1.0;          // per-mode broadband match (rotate: near-ear HF lift)
    bool primed = false;
    void clear();
  };
  struct Speakers {
    Biquad sideLp{};
    double width = 0.0, widthTarget = 0.0;
    double delaySamples = 0.0;
  };

  static constexpr std::size_t kHistory = 8192;  // power of two: 25 ms at 192 kHz plus ITD
  static constexpr int kControlInterval = 32;

  void designFilters();
  void updateControl(Binaural &b, bool rotate);
  void renderBinaural(Binaural &b, double &outL, double &outR);
  void renderSpeakers(double &outL, double &outR);
  void renderMode(SpatialAudioMode mode, double &outL, double &outR);
  double readHistory(const std::vector<double> &history, double delay) const;

  SpatialAudioSettings settings_{};
  double sampleRate_ = 0.0;
  bool configured_ = false;

  // LR4 at 120 Hz per channel: low = LP2·LP2, high = AP2 − low (the LR4 sum is
  // the matching 2nd-order allpass, so high is exactly HP2·HP2).
  std::array<Biquad, 2> lowA_{}, lowB_{}, allpass_{};
  std::vector<double> historyM_, historyS_;  // high band as mid/side
  std::size_t writeIndex_ = 0;

  Binaural headphone_{}, rotate_{};
  Speakers speakers_{};

  SpatialAudioMode mode_ = SpatialAudioMode::Headphone;
  SpatialAudioMode previousMode_ = SpatialAudioMode::Headphone;
  double modeFade_ = 1.0;      // 0→1 progress of the 50 ms mode crossfade
  double modeFadeStep_ = 0.0;
  double enabledGain_ = 0.0;   // ramps 0↔1 over 50 ms on switch on/off
  double enabledStep_ = 0.0;
  double mix_ = 1.0, mixTarget_ = 1.0;
  double smoothing_ = 0.0;     // per-sample one-pole coefficient (20 ms)
  double controlSmoothing_ = 0.0;
  int controlCountdown_ = 0;

  // Head model constants (spec 6.2).
  double shadowK_ = 0.0, shadowBeta_ = 0.0, shadowInvDen_ = 0.0, shadowA1_ = 0.0;
  double reflectionLpCoef_ = 0.0;
  std::array<std::size_t, 4> ownTaps_{}, crossTaps_{};

  double phase_ = 0.0;
};

}  // namespace dalinira::audio
