#pragma once

#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "spatial_audio_processor.h"
#include "spectrum_tap.h"

namespace dalinira::audio {

// Platform-independent real-time stereo DSP engine (pure C++20, no Qt/PipeWire
// dependencies). Faithfully reproduces DaliNira's exact DALI / Web Audio signal
// chain and module sound signatures (EQ32, PEQ, Safety Guard, Compressor, Tone,
// Bass Enhancer, Exciter, BASS_FX Reverb, Stereo Expander & Balance, Dialogue
// Clarity Mid/Side, Crossfeed, K-Weighted Levelling, Auto Gain, Night Mode,
// AutoEq Loudness, User Limiter, Master Preamp).
struct AudioDspParams {
  static constexpr std::size_t kEqBandCount = 32;
  static constexpr std::size_t kParametricBandCount = 6;

  struct ParametricBand {
    int type = 0;  // 0 bell, 1 low-shelf, 2 high-shelf, 3 LP, 4 HP, 5 notch, 6 BP
    float freqHz = 1000.0f;
    float gainDb = 0.0f;
    float q = 1.0f;
  };

  bool enabled = false;
  float preampDb = 0.0f;
  std::array<float, kEqBandCount> eqBandsDb{};

  float bassDb = 0.0f;
  float midDb = 0.0f;
  float trebleDb = 0.0f;

  float stereoExpanderPercent = 100.0f;
  float balance = 0.0f;  // -100..+100

  bool parametricEnabled = false;
  std::array<ParametricBand, kParametricBandCount> parametricBands{};

  bool bassEnhancerEnabled = false;
  float bassEnhancerFreqHz = 68.0f;
  float bassEnhancerGainDb = 6.0f;
  float bassEnhancerHarmonicsPercent = 50.0f;
  float bassEnhancerWidth = 1.4f;
  float bassEnhancerMixPercent = 50.0f;
  bool bassEnhancerDeep = false;

  bool exciterEnabled = false;
  float exciterFreqHz = 3000.0f;
  float exciterAmountPercent = 40.0f;
  float exciterMixPercent = 30.0f;

  // Spatial audio (stage 7b). While enabled it replaces Crossfeed, whose own
  // settings are kept.
  SpatialAudioSettings spatialAudio{};

  bool crossfeedEnabled = false;
  float crossfeedLevelPercent = 30.0f;
  float crossfeedDelayMs = 0.3f;
  float crossfeedCutoffHz = 700.0f;

  bool reverbEnabled = false;
  float reverbRoomSizeMs = 1000.0f;
  float reverbDamping = 0.5f;
  float reverbWetDryDb = -10.0f;
  float reverbHfRatio = 0.7f;
  float reverbInputGainDb = 0.0f;

  bool compressorEnabled = false;
  float compressorThresholdDb = -20.0f;
  float compressorRatio = 3.0f;
  float compressorAttackMs = 10.0f;
  float compressorReleaseMs = 100.0f;
  float compressorMakeupDb = 0.0f;
  float compressorKneeDb = 3.0f;

  bool autoGainEnabled = false;
  float autoGainTargetDbfs = -14.0f;
  float autoGainMaxGainDb = 12.0f;
  int autoGainSpeed = 1;  // 0 slow, 1 medium, 2 fast

  bool levellingEnabled = false;
  float levellingTargetDb = -16.0f;
  float levellingMaxGainDb = 12.0f;

  bool nightEnabled = false;
  float nightStrengthPercent = 50.0f;

  bool loudnessEnabled = false;
  float loudnessStrengthPercent = 50.0f;

  bool dialogueEnabled = false;
  float dialogueStrengthPercent = 50.0f;

  bool limiterEnabled = false;
  float limiterCeilingDb = -0.3f;
  float limiterReleaseMs = 60.0f;
  float limiterLookaheadMs = 5.0f;
  float limiterGainDb = 0.0f;
};

class AudioDspEngine {
 public:
  AudioDspEngine();

  // Control-thread API (safe to call from Qt UI thread at any time).
  void setSampleRate(int sampleRate);
  void updateParams(const AudioDspParams &params);
  float compressorReductionDb() const { return compressorReductionDb_.load(std::memory_order_relaxed); }
  float limiterReductionDb() const { return limiterReductionDb_.load(std::memory_order_relaxed); }
  // The newest processed samples, for the live spectrum. Shared, so a reader
  // may outlive the engine; the engine's own reference keeps the buffer alive
  // for the audio thread.
  std::shared_ptr<SpectrumTap> spectrumTap() const { return spectrumTap_; }
  // Asks the audio thread to clear all filter/delay state before its next
  // block. Safe from any thread; never touches RT-owned state itself.
  void requestReset() { resetRequested_.store(true, std::memory_order_release); }
  // The page's own volume (0..1, 0 when muted), as applied before the signal
  // reaches this engine. Quiet-volume compensation follows it and levelling
  // judges the content without it, like element.volume in the Web Audio
  // runtime. 1 when unknown. Safe from any thread.
  void setInputVolume(float volume) { inputVolume_.store(volume, std::memory_order_relaxed); }

  // Real-time audio-thread API (zero heap allocations, lock-free). resetState()
  // must only run on the audio thread, or while no audio thread is running.
  void resetState();
  void processStereo(float *interleaved, std::size_t frames);

 private:
  struct Biquad {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    double z1L = 0.0, z2L = 0.0;
    double z1R = 0.0, z2R = 0.0;
    bool active = false;

    void reset() { z1L = z2L = z1R = z2R = 0.0; }
    inline void process(double &l, double &r) {
      if (!active) return;
      const double outL = b0 * l + z1L;
      z1L = b1 * l - a1 * outL + z2L;
      z2L = b2 * l - a2 * outL;
      const double outR = b0 * r + z1R;
      z1R = b1 * r - a1 * outR + z2R;
      z2R = b2 * r - a2 * outR;
      l = outL;
      r = outR;
    }
    inline double processMono(double x) {
      if (!active) return x;
      const double out = b0 * x + z1L;
      z1L = b1 * x - a1 * out + z2L;
      z2L = b2 * x - a2 * out;
      return out;
    }
  };

  struct CompressorState {
    double envDb = -96.0;
    void reset() { envDb = -96.0; }
    inline double process(double peak, double thresholdDb, double ratio, double kneeDb,
                          double attAlpha, double relAlpha) {
      const double inDb = 20.0 * std::log10(peak > 1e-6 ? peak : 1e-6);
      const double alpha = (inDb > envDb) ? attAlpha : relAlpha;
      envDb += alpha * (inDb - envDb);
      const double overDb = envDb - thresholdDb;
      if (kneeDb > 0.0 && overDb > -kneeDb * 0.5 && overDb < kneeDb * 0.5) {
        const double x = overDb + kneeDb * 0.5;
        return ((1.0 / ratio) - 1.0) * (x * x) / (2.0 * kneeDb);
      }
      if (overDb >= kneeDb * 0.5) {
        return ((1.0 / ratio) - 1.0) * overDb;
      }
      return 0.0;
    }
  };

  // Fixed-size delay lines (zero heap allocation in RT callback).
  static constexpr std::size_t kMaxLookaheadSamples = 2048;   // >20 ms @ 96 kHz
  static constexpr std::size_t kMaxCrossfeedSamples = 256;    // >2.5 ms @ 96 kHz
  // Reverb (Freeverb, Jezar at Dreampoint, public domain): 8 parallel damped
  // comb filters into 4 series allpasses per side, right side spread by 23
  // samples. Tunings are in samples at 44.1 kHz and scale with the rate.
  static constexpr std::size_t kReverbCombCount = 8;
  static constexpr std::size_t kReverbAllpassCount = 4;
  static constexpr std::size_t kReverbStereoSpread = 23;
  // Longest line at 192 kHz: (1617 + 23) * 192000 / 44100 = 7140 samples.
  static constexpr std::size_t kMaxReverbCombSamples = 7168;
  static constexpr std::size_t kMaxReverbAllpassSamples = 2560;
  // Pre-delay up to 25 ms at 192 kHz.
  static constexpr std::size_t kMaxReverbPreDelaySamples = 8192;

  void reconfigureFilters(const AudioDspParams &p, double sr);
  void designLoudnessFilters(double amount, double sr);
  // The finished block, for the live spectrum: one flag read while nobody
  // looks at it. Only reads the block.
  void tapOutput(const float *interleaved, std::size_t frames) {
    if (spectrumTap_->readerCount() > 0) spectrumTap_->write(interleaved, frames, static_cast<int>(sampleRate_));
  }

  // Wait-free triple buffer for AudioDspParams transfer (UI thread -> RT thread).
  // The "fresh" flag lives in the same atomic as the ready slot index, so the
  // reader can never pick up a stale slot (a separate flag can be set after the
  // reader already consumed the matching slot, which re-applied old params).
  static constexpr int kSlotMask = 3;
  static constexpr int kFreshBit = 4;
  std::array<AudioDspParams, 3> paramSlots_{};
  int writeSlot_ = 0;                  // UI thread only
  std::atomic<int> readySlot_{1};      // shared: slot index | kFreshBit
  int readSlot_ = 2;                   // audio thread only
  std::atomic<int> targetSampleRate_{48000};
  std::atomic<bool> resetRequested_{false};
  std::atomic<float> inputVolume_{1.0f};

  const std::shared_ptr<SpectrumTap> spectrumTap_ = std::make_shared<SpectrumTap>();

  // RT-owned state.
  AudioDspParams active_{};
  double sampleRate_ = 48000.0;
  bool filtersConfigured_ = false;
  double smoothedPreamp_ = 1.0;

  // Stage 1: EQ32 + 6-band Parametric EQ + Stage-2 Safety Guard.
  std::array<Biquad, AudioDspParams::kEqBandCount> eqFilters_{};
  std::array<Biquad, AudioDspParams::kParametricBandCount> peqFilters_{};
  CompressorState safetyGuardComp_{};

  // Stage 3: User Dynamic Compressor.
  CompressorState userComp_{};

  // Stage 4: Tone (Bass 100 Hz, Mid 1200 Hz, Treble 10 kHz).
  Biquad bassTone_{}, midTone_{}, trebleTone_{};

  // Stage 5: DALI Bass Enhancer (exact template + shelf + sub + presence + LP + body dip).
  Biquad bassLowShelf_{};
  Biquad bassSubPeak_{};
  Biquad bassPresencePeak_{};
  Biquad bassHarmonicLp_{};
  Biquad bassBodyDip_{};
  double bassInputGain_ = 1.0;
  double bassDryGain_ = 1.0;
  double bassHarmonicDrive_ = 1.0;
  double bassWetGain_ = 0.0;
  double bassOutputGain_ = 1.0;
  double bassCurveAmount_ = 0.0;

  // Stage 5b: Exciter (dual HP Butterworth + tanh(4x) waveshaper).
  Biquad exciterHpIn_{};
  Biquad exciterHpOut_{};

  // Stage 6: Reverb. A dense, diffuse room tail (no discrete repeats) added
  // to the untouched dry signal; HF ratio shapes the tail with a lowpass.
  // Buffers are allocated once in the constructor, never on the audio thread.
  struct ReverbComb {
    std::vector<float> buffer;
    std::size_t length = 1;
    std::size_t index = 0;
    double feedback = 0.0;
    double damp = 0.0;
    double store = 0.0;
  };
  struct ReverbAllpass {
    std::vector<float> buffer;
    std::size_t length = 1;
    std::size_t index = 0;
  };
  std::array<ReverbComb, kReverbCombCount * 2> reverbCombs_{};          // [0..7] left, [8..15] right
  std::array<ReverbAllpass, kReverbAllpassCount * 2> reverbAllpasses_{};
  std::vector<float> reverbPreDelay_;
  std::size_t reverbPreDelayLen_ = 0;
  std::size_t reverbPreDelayIdx_ = 0;
  Biquad reverbLp_{};
  bool wasReverbEnabled_ = false;
  void clearReverb();

  // Stage 7a: Dialogue Clarity (Mid/Side: mid shelf 150 Hz + peak 2500 Hz, side atten).
  Biquad dialogueMidShelf_{};
  Biquad dialogueMidPeak_{};

  // Stage 7b: Headphone Crossfeed (L<->R delayed lowpass).
  std::array<float, kMaxCrossfeedSamples> crossfeedDelayL_{};
  std::array<float, kMaxCrossfeedSamples> crossfeedDelayR_{};
  std::size_t crossfeedIdx_ = 0;
  std::size_t crossfeedDelayLen_ = 14;
  Biquad crossfeedLp_{};
  SpatialAudioProcessor spatial_{};

  // Stage 7c / 8: K-Weighted Levelling & Auto Gain.
  Biquad levRumbleHp_{};
  Biquad levHighShelf_{};
  double levAvgMeanSq_ = -1.0;
  double levGainDb_ = 0.0;
  double levRecentPeakDb_ = -120.0;
  double agEnvDb_ = -120.0;
  double agGainDb_ = 0.0;

  // Stage 8b: Dedicated Night Mode (lowshelf 120 Hz + compressor -24 dB + trim).
  Biquad nightShelf_{};
  CompressorState nightComp_{};

  // Stage 8c: AutoEq Loudness (32-band Sony WF-1000XM4 curve + -1 dBFS guard).
  std::array<Biquad, AudioDspParams::kEqBandCount> loudnessFilters_{};
  CompressorState loudnessGuard_{};
  double loudnessAmount_ = 0.0;          // glides toward the volume-derived target
  double loudnessDesignedAmount_ = -1.0;  // amount the filters were last designed for

  // Stage 9: User Limiter (lookahead + drive + ceiling).
  std::array<float, kMaxLookaheadSamples> limBufL_{};
  std::array<float, kMaxLookaheadSamples> limBufR_{};
  std::size_t limIdx_ = 0;
  std::size_t limDelayLen_ = 240;
  double limGain_ = 1.0;

  std::atomic<float> compressorReductionDb_{0.0f};
  std::atomic<float> limiterReductionDb_{0.0f};
};

}  // namespace dalinira::audio
