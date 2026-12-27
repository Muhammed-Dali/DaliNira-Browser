#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace dalinira::audio {

// The processed output's newest samples, for the live spectrum bars: one
// audio thread writes, any number of UI readers copy. Lock-free and of fixed
// size, never freed while the engine exists. Readers do not consume anything,
// so two windows cannot take each other's samples. With no reader registered
// the audio thread reads one flag and copies nothing.
class SpectrumTap {
 public:
  static constexpr std::size_t kCapacityFrames = 16384;  // power of two

  // UI side: one call per visible reader.
  void addReader() { readers_.fetch_add(1, std::memory_order_relaxed); }
  void removeReader() { readers_.fetch_sub(1, std::memory_order_relaxed); }
  int readerCount() const { return readers_.load(std::memory_order_relaxed); }

  // Audio thread: interleaved stereo, never modified.
  void write(const float *interleaved, std::size_t frames, int sampleRate) {
    const std::uint64_t begin = position_.load(std::memory_order_relaxed);
    const std::uint64_t end = begin + frames;
    // Announce the block before touching the ring, publish it afterwards: a
    // reader sees from the announcement what may have been overwritten.
    reserved_.store(end, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    for (std::size_t i = frames > kCapacityFrames ? frames - kCapacityFrames : 0; i < frames; ++i) {
      const std::size_t slot = 2 * static_cast<std::size_t>((begin + i) & (kCapacityFrames - 1));
      samples_[slot].store(interleaved[2 * i], std::memory_order_relaxed);
      samples_[slot + 1].store(interleaved[2 * i + 1], std::memory_order_relaxed);
    }
    sampleRate_.store(sampleRate, std::memory_order_relaxed);
    position_.store(end, std::memory_order_release);
  }

  // Frames written so far; stands still while nobody listens.
  std::uint64_t position() const { return position_.load(std::memory_order_acquire); }
  int sampleRate() const { return sampleRate_.load(std::memory_order_relaxed); }

  // Copies the `frames` frames before `end`. False when the audio thread
  // overwrote part of them meanwhile.
  bool read(std::uint64_t end, float *interleaved, std::size_t frames) const {
    if (frames > kCapacityFrames || frames > end) return false;
    const std::uint64_t begin = end - frames;
    for (std::size_t i = 0; i < frames; ++i) {
      const std::size_t slot = 2 * static_cast<std::size_t>((begin + i) & (kCapacityFrames - 1));
      interleaved[2 * i] = samples_[slot].load(std::memory_order_relaxed);
      interleaved[2 * i + 1] = samples_[slot + 1].load(std::memory_order_relaxed);
    }
    std::atomic_thread_fence(std::memory_order_acquire);
    return reserved_.load(std::memory_order_relaxed) <= begin + kCapacityFrames;
  }

 private:
  std::atomic<int> readers_{0};
  std::atomic<int> sampleRate_{48000};
  std::atomic<std::uint64_t> reserved_{0};  // end of the block being written
  std::atomic<std::uint64_t> position_{0};
  std::array<std::atomic<float>, kCapacityFrames * 2> samples_{};
};

}  // namespace dalinira::audio
