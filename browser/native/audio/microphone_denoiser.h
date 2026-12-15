#pragma once

#include <vector>

struct DenoiseState;

namespace dalinira::audio {

// Meeting microphone A2 (docs/plans/2026-12-14-meeting-microphone-a2-design.md).
//
// Realtime framing around RNNoise: the capture side hands over quanta of any
// size; RNNoise works on frames of 480 samples (10 ms at 48 kHz). The output
// is the mono input delayed by exactly one frame, denoised when enabled and
// copied unchanged when not. No allocation happens after construction, and
// the output is always finite and within [-1, 1].
class MicrophoneDenoiser {
 public:
  static constexpr int kFrame = 480;

  MicrophoneDenoiser();
  ~MicrophoneDenoiser();
  MicrophoneDenoiser(const MicrophoneDenoiser &) = delete;
  MicrophoneDenoiser &operator=(const MicrophoneDenoiser &) = delete;

  void setEnabled(bool enabled) { enabled_ = enabled; }
  bool enabled() const { return enabled_; }
  int latencyFrames() const { return kFrame; }

  // `in` holds `frames` frames of `inChannels` interleaved channels;
  // `outMono` receives `frames` mono samples.
  void process(const float *in, int inChannels, float *outMono, int frames);

 private:
  void runFrame();

  DenoiseState *state_ = nullptr;
  bool enabled_ = true;
  std::vector<float> input_;   // pending mono input, < kFrame samples
  int inputCount_ = 0;
  std::vector<float> output_;  // ring of ready output samples
  int outputRead_ = 0;
  int outputCount_ = 0;
  std::vector<float> frame_;
};

}  // namespace dalinira::audio
