#pragma once

#include <QElapsedTimer>
#include <QVector>

#include <cstdint>
#include <memory>
#include <vector>

#include "../core/power_saving_flag.h"
#include "spectrum_analyzer.h"
#include "spectrum_tap.h"

// The heights of the live bars, from the sound after the effects as it is
// played. The one source of them: the equalizer's bars and the Media Player's
// both show what this works out.
class LiveSpectrum final {
 public:
  static constexpr int kFrameMs = 34;  // at most 30 pictures per second
  // Half as many while DaliNira saves power.
  static int frameMs() { return dalinira::powerSavingNow ? 2 * kFrameMs : kFrameMs; }

  explicit LiveSpectrum(std::vector<float> frequencies);
  ~LiveSpectrum();
  LiveSpectrum(const LiveSpectrum &) = delete;
  LiveSpectrum &operator=(const LiveSpectrum &) = delete;

  void start(std::shared_ptr<dalinira::audio::SpectrumTap> tap);
  // No reader on the audio side and no buffers afterwards.
  void stop();
  // The next picture; true when a height changed.
  bool step();

  const std::shared_ptr<dalinira::audio::SpectrumTap> &tap() const { return tap_; }
  // From the first sound until some seconds after the last one.
  bool isLive() const { return analyzer_ != nullptr; }
  bool hasBuffers() const { return analyzer_ != nullptr || !samples_.empty(); }
  const QVector<float> &levels() const { return levels_; }  // 0..1, as drawn
  const QVector<float> &peaks() const { return peaks_; }
  float seconds() const { return seconds_; }  // between the last two pictures

 private:
  const std::vector<float> frequencies_;
  std::shared_ptr<dalinira::audio::SpectrumTap> tap_;  // set while listening
  std::unique_ptr<dalinira::audio::SpectrumAnalyzer> analyzer_;
  std::vector<float> samples_;
  std::uint64_t startPosition_ = 0;
  std::uint64_t lastPosition_ = 0;
  QElapsedTimer sinceStep_;
  QElapsedTimer sinceSound_;
  float seconds_ = 0.0f;
  QVector<float> levels_;
  QVector<float> peaks_;
  QVector<float> peakHold_;  // seconds left before a peak line falls; below zero: falling for so long
  float loudestDb_ = 0.0f;   // follows the loudest bar, so quiet music uses the height too
};
