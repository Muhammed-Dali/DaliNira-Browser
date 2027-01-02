#pragma once

#include "audio/spectrum_analyzer.h"

#include <QByteArray>

#include <cstddef>
#include <vector>

// Levels for the audio player's live bars, worked out from the file's decoded
// sound ahead of time. What is being played is never touched or listened to.
class LocalMediaLevels final {
 public:
  static constexpr int kSampleRate = 48000;
  static constexpr int kPerSecond = 30;
  static constexpr int kSeconds = 20;  // one answer

  explicit LocalMediaLevels(double from);

  // The part of the file to decode, in seconds.
  double decodeFrom() const { return from_ - lead_; }
  double decodeSeconds() const;
  // Decoded sound in file order: interleaved stereo floats, cut anywhere.
  void add(const QByteArray &bytes);
  // One picture after another from `from` on, each with one level per bar as a
  // little-endian 16-bit number in hundredths of a decibel. Fewer than
  // kSeconds of them: the file ends there.
  const QByteArray &levels() const { return levels_; }

 private:
  std::ptrdiff_t windowEnd(int picture) const;

  double from_;
  double lead_;  // sound before `from` that the first picture needs
  dalinira::audio::SpectrumAnalyzer analyzer_;
  QByteArray rest_;             // an incomplete stereo frame
  std::vector<float> samples_;  // from frame first_ on
  std::ptrdiff_t first_;
  int pictures_ = 0;
  QByteArray levels_;
};
