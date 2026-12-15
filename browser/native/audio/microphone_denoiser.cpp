#include "microphone_denoiser.h"

#include <rnnoise.h>

#include <algorithm>
#include <cmath>

namespace dalinira::audio {

namespace {
// RNNoise works on 16-bit-scale samples.
constexpr float kRnnoiseScale = 32768.0f;
// Two frames of ready output: the one-frame delay plus one frame produced
// while the previous one drains.
constexpr int kOutputCapacity = 2 * MicrophoneDenoiser::kFrame;

float finiteSample(float value) {
  if (!std::isfinite(value)) return 0.0f;
  return std::clamp(value, -1.0f, 1.0f);
}
}  // namespace

MicrophoneDenoiser::MicrophoneDenoiser()
    : state_(rnnoise_create(nullptr)),
      input_(kFrame, 0.0f),
      output_(kOutputCapacity, 0.0f),
      frame_(kFrame, 0.0f) {
  // One frame of silence up front: whatever the quantum, a full frame is
  // always ready before the caller needs it, so the output never runs dry.
  outputCount_ = kFrame;
}

MicrophoneDenoiser::~MicrophoneDenoiser() {
  if (state_) rnnoise_destroy(state_);
}

void MicrophoneDenoiser::runFrame() {
  if (enabled_ && state_) {
    for (int i = 0; i < kFrame; ++i) frame_[i] = input_[i] * kRnnoiseScale;
    rnnoise_process_frame(state_, frame_.data(), frame_.data());
    for (int i = 0; i < kFrame; ++i) frame_[i] = finiteSample(frame_[i] / kRnnoiseScale);
  } else {
    std::copy(input_.begin(), input_.end(), frame_.begin());
  }
  int write = (outputRead_ + outputCount_) % kOutputCapacity;
  for (int i = 0; i < kFrame; ++i) {
    output_[write] = frame_[i];
    write = (write + 1) % kOutputCapacity;
  }
  outputCount_ += kFrame;
}

void MicrophoneDenoiser::process(const float *in, int inChannels, float *outMono, int frames) {
  const int channels = std::max(1, inChannels);
  for (int i = 0; i < frames; ++i) {
    float sum = 0.0f;
    if (in) {
      for (int c = 0; c < channels; ++c) sum += finiteSample(in[i * channels + c]);
    }
    input_[inputCount_++] = finiteSample(sum / static_cast<float>(channels));
    if (inputCount_ == kFrame) {
      runFrame();
      inputCount_ = 0;
    }
    // One sample in, one sample out: the ring holds at most two frames.
    outMono[i] = output_[outputRead_];
    outputRead_ = (outputRead_ + 1) % kOutputCapacity;
    --outputCount_;
  }
}

}  // namespace dalinira::audio
