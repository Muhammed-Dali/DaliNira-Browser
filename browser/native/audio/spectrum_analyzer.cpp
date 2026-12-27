#include "spectrum_analyzer.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace dalinira::audio {

namespace {
constexpr double kPi = 3.14159265358979323846;
}

SpectrumAnalyzer::SpectrumAnalyzer(std::vector<float> centreFrequencies)
    : centres_(std::move(centreFrequencies)), levels_(centres_.size(), kSilenceDb), window_(kFrames),
      factorsRe_(kFrames), factorsIm_(kFrames), re_(kFrames), im_(kFrames) {
  for (std::size_t i = 0; i < kFrames; ++i)
    window_[i] = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / kFrames));  // Hann
  // The stage that joins halves of `half` values has its factors at [half, 2 half).
  for (std::size_t half = 1; half < kFrames; half <<= 1) {
    for (std::size_t i = 0; i < half; ++i) {
      const double angle = -kPi * static_cast<double>(i) / static_cast<double>(half);
      factorsRe_[half + i] = static_cast<float>(std::cos(angle));
      factorsIm_[half + i] = static_cast<float>(std::sin(angle));
    }
  }
}

const std::vector<float> &SpectrumAnalyzer::analyze(const float *interleaved, int sampleRate) {
  const auto split = static_cast<std::size_t>(
      std::lower_bound(centres_.begin(), centres_.end(), static_cast<float>(kShortFromHz)) - centres_.begin());
  analyzePart(interleaved, sampleRate, kFrames, 0, split);
  analyzePart(interleaved + 2 * (kFrames - kShortFrames), sampleRate, kShortFrames, split, centres_.size());
  return levels_;
}

void SpectrumAnalyzer::analyzePart(const float *interleaved, int sampleRate, std::size_t frames, std::size_t first,
                                   std::size_t last) {
  if (first >= last) return;
  // Left as the real and right as the imaginary part: one transform gives the
  // power of both channels, and opposite channels do not cancel out.
  const std::size_t windowStep = kFrames / frames;
  for (std::size_t i = 0; i < frames; ++i) {
    re_[i] = interleaved[2 * i] * window_[i * windowStep];
    im_[i] = interleaved[2 * i + 1] * window_[i * windowStep];
  }
  transform(frames);
  const auto binPower = [this](std::size_t bin) {
    return static_cast<double>(re_[bin] * re_[bin] + im_[bin] * im_[bin]);
  };

  // A full-scale sine on both channels is 0 dB (Hann: sum of squares 3/8 N).
  const double length = static_cast<double>(frames);
  const double reference = 0.5 * 0.375 * length * length;
  const double nyquistBin = length / 2.0;
  const double binsPerHz = length / std::max(1, sampleRate);
  // The window spreads one tone over about three bins; a narrower band would
  // read it too low.
  constexpr double kHalfTone = 1.5;
  for (std::size_t band = first; band < last; ++band) {
    const double centre = centres_[band];
    double above = band + 1 < centres_.size() ? std::sqrt(centre * centres_[band + 1]) : 0.0;
    const double below = band > 0 ? std::sqrt(centre * centres_[band - 1]) : centre * centre / above;
    if (above <= 0.0) above = centre * centre / below;
    const double low = std::clamp(std::min(below * binsPerHz, centre * binsPerHz - kHalfTone), 0.5, nyquistBin);
    const double high = std::clamp(std::max(above * binsPerHz, centre * binsPerHz + kHalfTone), 0.5, nyquistBin);
    // Count each bin by the part of it that lies inside the band.
    double power = 0.0;
    for (std::size_t bin = static_cast<std::size_t>(low + 0.5); static_cast<double>(bin) - 0.5 < high; ++bin) {
      const double from = std::max(low, static_cast<double>(bin) - 0.5);
      const double to = std::min(high, static_cast<double>(bin) + 0.5);
      if (to > from) power += (to - from) * 0.5 * (binPower(bin) + binPower(frames - bin));
    }
    levels_[band] = static_cast<float>(
        std::max(static_cast<double>(kSilenceDb), 10.0 * std::log10(std::max(1e-30, power / reference))));
  }
}

// In-place radix-2 transform.
void SpectrumAnalyzer::transform(std::size_t frames) {
  for (std::size_t i = 1, j = 0; i < frames; ++i) {
    std::size_t bit = frames >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      std::swap(re_[i], re_[j]);
      std::swap(im_[i], im_[j]);
    }
  }
  for (std::size_t half = 1; half < frames; half <<= 1) {
    const float *factorRe = factorsRe_.data() + half;
    const float *factorIm = factorsIm_.data() + half;
    for (std::size_t start = 0; start < frames; start += 2 * half) {
      float *evenRe = re_.data() + start;
      float *evenIm = im_.data() + start;
      float *oddRe = evenRe + half;
      float *oddIm = evenIm + half;
      for (std::size_t i = 0; i < half; ++i) {
        const float turnedRe = oddRe[i] * factorRe[i] - oddIm[i] * factorIm[i];
        const float turnedIm = oddRe[i] * factorIm[i] + oddIm[i] * factorRe[i];
        oddRe[i] = evenRe[i] - turnedRe;
        oddIm[i] = evenIm[i] - turnedIm;
        evenRe[i] += turnedRe;
        evenIm[i] += turnedIm;
      }
    }
  }
}

}  // namespace dalinira::audio
