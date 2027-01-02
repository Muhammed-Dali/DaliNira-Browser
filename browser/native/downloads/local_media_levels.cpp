#include "local_media_levels.h"

#include "audio/audio_spectrum_widget.h"

#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <cstring>

using dalinira::audio::SpectrumAnalyzer;

namespace {
constexpr double kLeadSeconds = 0.1;    // longer than the analyzer's window
constexpr double kAheadSeconds = 0.03;  // the window lies around the moment that is heard
constexpr double kSpareSeconds = 0.5;   // some formats give a little less than asked for
}

LocalMediaLevels::LocalMediaLevels(double from)
    : from_(from), lead_(std::min(from, kLeadSeconds)), analyzer_(AudioSpectrumWidget::barFrequencies()),
      // Silence in front of the file's start.
      samples_(2 * SpectrumAnalyzer::kFrames, 0.0f), first_(-static_cast<std::ptrdiff_t>(SpectrumAnalyzer::kFrames)) {}

double LocalMediaLevels::decodeSeconds() const { return lead_ + kSeconds + kAheadSeconds + kSpareSeconds; }

std::ptrdiff_t LocalMediaLevels::windowEnd(int picture) const {
  return std::lround((lead_ + kAheadSeconds + static_cast<double>(picture) / kPerSecond) * kSampleRate);
}

void LocalMediaLevels::add(const QByteArray &bytes) {
  constexpr qsizetype kFrameBytes = 2 * sizeof(float);
  rest_ += bytes;
  const qsizetype whole = rest_.size() / kFrameBytes * kFrameBytes;
  const std::size_t held = samples_.size();
  samples_.resize(held + static_cast<std::size_t>(whole) / sizeof(float));
  std::memcpy(samples_.data() + held, rest_.constData(), static_cast<std::size_t>(whole));
  rest_.remove(0, whole);

  const auto window = static_cast<std::ptrdiff_t>(SpectrumAnalyzer::kFrames);
  const std::ptrdiff_t end = first_ + static_cast<std::ptrdiff_t>(samples_.size() / 2);
  for (; pictures_ < kSeconds * kPerSecond && windowEnd(pictures_) <= end; ++pictures_) {
    const std::ptrdiff_t start = windowEnd(pictures_) - window;
    for (const float level : analyzer_.analyze(samples_.data() + 2 * (start - first_), kSampleRate)) {
      const qint16 value = qToLittleEndian(static_cast<qint16>(std::lround(std::clamp(level, -300.0f, 300.0f) * 100.0f)));
      levels_.append(reinterpret_cast<const char *>(&value), sizeof value);
    }
  }
  // Only what the next picture needs is kept.
  const std::ptrdiff_t done = std::min(windowEnd(pictures_) - window, end) - first_;
  if (done > 0) {
    samples_.erase(samples_.begin(), samples_.begin() + 2 * done);
    first_ += done;
  }
}
