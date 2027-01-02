#include "live_spectrum.h"

#include <algorithm>
#include <cmath>
#include <utility>

using dalinira::audio::SpectrumAnalyzer;

namespace {
constexpr int kSoundGapMs = 250;    // longer than any PipeWire block
constexpr int kSilenceStopMs = 3000;
constexpr float kAudiblePeak = 3e-5f;  // about -90 dBFS
constexpr float kStartLoudestDb = -18.0f;
constexpr float kLeastLoudestDb = -50.0f;  // quieter than this stays low
constexpr float kLoudestLevel = 0.94f;     // where the loudest bar stands
constexpr float kContrast = 0.45f;         // 1: height follows the amplitude
constexpr float kTiltDbPerOctave = 1.5f;   // treble carries less energy
constexpr float kRiseSeconds = 0.012f;
constexpr float kFallSeconds = 0.10f;
constexpr float kPeakHoldSeconds = 0.2f;
constexpr float kPeakAcceleration = 4.0f;  // heights per second, per second
}  // namespace

LiveSpectrum::LiveSpectrum(std::vector<float> frequencies) : frequencies_(std::move(frequencies)) {
  const auto bars = static_cast<qsizetype>(frequencies_.size());
  levels_.fill(0.0f, bars);
  peaks_.fill(0.0f, bars);
  peakHold_.fill(0.0f, bars);
}

LiveSpectrum::~LiveSpectrum() { stop(); }

void LiveSpectrum::start(std::shared_ptr<dalinira::audio::SpectrumTap> tap) {
  stop();
  tap_ = std::move(tap);
  if (!tap_) return;
  tap_->addReader();
  lastPosition_ = startPosition_ = tap_->position();
  samples_.resize(SpectrumAnalyzer::kFrames * 2);
}

void LiveSpectrum::stop() {
  if (tap_) tap_->removeReader();
  tap_.reset();
  analyzer_.reset();
  std::vector<float>().swap(samples_);
  levels_.fill(0.0f);
  peaks_.fill(0.0f);
  peakHold_.fill(0.0f);
}

bool LiveSpectrum::step() {
  if (!tap_) return false;
  const std::uint64_t end = tap_->position();
  const auto fresh = static_cast<std::size_t>(std::min<std::uint64_t>(end - lastPosition_, SpectrumAnalyzer::kFrames));
  lastPosition_ = end;
  bool audible = false;
  if (fresh > 0 && tap_->read(end, samples_.data(), fresh))
    audible = std::any_of(samples_.cbegin(), samples_.cbegin() + static_cast<std::ptrdiff_t>(2 * fresh),
                          [](float sample) { return std::abs(sample) > kAudiblePeak; });
  if (audible) sinceSound_.start();

  if (!analyzer_) {
    if (!audible) return false;
    analyzer_ = std::make_unique<SpectrumAnalyzer>(frequencies_);
    loudestDb_ = kStartLoudestDb;
    sinceStep_.start();
  }

  seconds_ = std::min(0.1f, static_cast<float>(sinceStep_.restart()) / 1000.0f);
  const std::vector<float> *decibels = nullptr;
  if (sinceSound_.elapsed() < kSoundGapMs) {
    // Only sound heard since listening started; silence before it.
    const auto available = static_cast<std::size_t>(
        std::min<std::uint64_t>(end - startPosition_, SpectrumAnalyzer::kFrames));
    const auto missing = static_cast<std::ptrdiff_t>(2 * (SpectrumAnalyzer::kFrames - available));
    std::fill(samples_.begin(), samples_.begin() + missing, 0.0f);
    if (!tap_->read(end, samples_.data() + missing, available)) return false;  // overtaken; the next picture is close
    decibels = &analyzer_->analyze(samples_.data(), tap_->sampleRate());
  }

  const auto bars = static_cast<std::size_t>(levels_.size());
  const auto shownDb = [&](std::size_t bar) {
    return (*decibels)[bar] + kTiltDbPerOctave * 10.0f * static_cast<float>(bar) / static_cast<float>(bars);
  };
  if (decibels) {
    float loudest = kLeastLoudestDb;
    for (std::size_t bar = 0; bar < bars; ++bar) loudest = std::max(loudest, shownDb(bar));
    // Up at once with a loud passage, down slowly after it.
    loudestDb_ += (loudest - loudestDb_) * (1.0f - std::exp(-seconds_ / (loudest > loudestDb_ ? 0.08f : 0.8f)));
  }
  const float rise = 1.0f - std::exp(-seconds_ / kRiseSeconds);
  const float fall = 1.0f - std::exp(-seconds_ / kFallSeconds);
  bool changed = false;
  bool resting = true;
  for (qsizetype band = 0; band < levels_.size(); ++band) {
    const float target = decibels
        ? std::min(1.0f, kLoudestLevel * std::pow(10.0f, (shownDb(static_cast<std::size_t>(band)) - loudestDb_) *
                                                             kContrast / 20.0f))
        : 0.0f;
    float level = levels_[band] + (target - levels_[band]) * (target > levels_[band] ? rise : fall);
    if (level < 0.004f) level = 0.0f;
    float peak = peaks_[band];
    if (level >= peak) {
      peak = level;
      peakHold_[band] = kPeakHoldSeconds;
    } else {
      peakHold_[band] -= seconds_;
      if (peakHold_[band] < 0.0f) peak = std::max(level, peak + kPeakAcceleration * peakHold_[band] * seconds_);
    }
    changed |= level != levels_[band] || peak != peaks_[band];
    resting &= level == 0.0f && peak == 0.0f;
    levels_[band] = level;
    peaks_[band] = peak;
  }
  if (resting && sinceSound_.elapsed() >= kSilenceStopMs) analyzer_.reset();
  return changed;
}
