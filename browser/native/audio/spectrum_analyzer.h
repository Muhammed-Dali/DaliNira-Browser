#pragma once

#include <cstddef>
#include <vector>

namespace dalinira::audio {

// Band levels of a stereo signal (pure C++, UI thread only). The band edges
// lie halfway (geometrically) between neighbouring centre frequencies. Bass
// needs a longer piece of sound to be told apart; everything above it is read
// from the newest half only, so that a beat shows at once.
class SpectrumAnalyzer {
 public:
  static constexpr std::size_t kFrames = 4096;
  static constexpr float kSilenceDb = -120.0f;

  explicit SpectrumAnalyzer(std::vector<float> centreFrequencies);

  // kFrames interleaved stereo frames -> one level per band, in dB relative
  // to a full-scale sine on both channels.
  const std::vector<float> &analyze(const float *interleaved, int sampleRate);

 private:
  static constexpr std::size_t kShortFrames = kFrames / 2;
  static constexpr double kShortFromHz = 400.0;

  // Levels of the bands [first, last) from the newest `frames` frames.
  void analyzePart(const float *interleaved, int sampleRate, std::size_t frames, std::size_t first, std::size_t last);
  void transform(std::size_t frames);

  std::vector<float> centres_;
  std::vector<float> levels_;
  std::vector<float> window_;
  // Real and imaginary parts apart, and every stage's factors in a row, so the
  // compiler can work on several values at once (std::complex prevented that).
  std::vector<float> factorsRe_;
  std::vector<float> factorsIm_;
  std::vector<float> re_;
  std::vector<float> im_;
};

}  // namespace dalinira::audio
