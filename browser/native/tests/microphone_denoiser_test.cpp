// Meeting microphone A2 (docs/plans/2026-12-14-meeting-microphone-a2-design.md):
// the realtime framing around RNNoise. Each case names the break it catches.
#include "microphone_denoiser.h"
#include "microphone_meter.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <random>
#include <vector>

using dalinira::audio::MicrophoneDenoiser;

namespace {
int failures = 0;

void check(bool ok, const char *name) {
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL %s\n", name);
  }
}

// Runs `input` (mono) through the denoiser in quanta of `quantum` frames.
std::vector<float> run(MicrophoneDenoiser &denoiser, const std::vector<float> &input, int quantum) {
  std::vector<float> output(input.size(), 0.0f);
  for (size_t at = 0; at < input.size(); at += static_cast<size_t>(quantum)) {
    const int frames = static_cast<int>(std::min<size_t>(static_cast<size_t>(quantum), input.size() - at));
    denoiser.process(input.data() + at, 1, output.data() + at, frames);
  }
  return output;
}

double energy(const std::vector<float> &signal, size_t from, size_t to) {
  double sum = 0.0;
  for (size_t i = from; i < to; ++i) sum += static_cast<double>(signal[i]) * signal[i];
  return sum / static_cast<double>(to - from);
}
}  // namespace

int main() {
  const int latency = MicrophoneDenoiser::kFrame;

  // Bypass: every quantum size, including ones that are not a multiple of the
  // 480-sample RNNoise frame, gives the input back delayed by exactly one
  // frame, with no sample lost or duplicated.
  for (const int quantum : {128, 256, 1023, 1024, 4096}) {
    MicrophoneDenoiser denoiser;
    denoiser.setEnabled(false);
    check(denoiser.latencyFrames() == latency, "latency is one RNNoise frame");
    std::vector<float> ramp(48000);
    for (size_t i = 0; i < ramp.size(); ++i) ramp[i] = static_cast<float>(i % 1000) / 1000.0f - 0.5f;
    const std::vector<float> out = run(denoiser, ramp, quantum);
    bool exact = true;
    for (size_t i = 0; i < out.size(); ++i) {
      const float expected = i < static_cast<size_t>(latency) ? 0.0f : ramp[i - latency];
      if (out[i] != expected) exact = false;
    }
    check(exact, "bypass is the input delayed by one frame at every quantum");
  }

  // Stereo input is downmixed to the mono source.
  {
    MicrophoneDenoiser denoiser;
    denoiser.setEnabled(false);
    std::vector<float> stereo(2 * 960), out(960, 1.0f);
    for (int i = 0; i < 960; ++i) {
      stereo[2 * i] = 0.5f;
      stereo[2 * i + 1] = 0.1f;
    }
    denoiser.process(stereo.data(), 2, out.data(), 960);
    check(std::fabs(out[959] - 0.3f) < 1e-6f, "stereo is averaged to mono");
  }

  // Broken input (NaN, infinity) never reaches the site as non-finite audio,
  // in bypass or through RNNoise.
  for (const bool enabled : {false, true}) {
    MicrophoneDenoiser denoiser;
    denoiser.setEnabled(enabled);
    std::vector<float> bad(4800, 0.1f);
    bad[100] = std::numeric_limits<float>::quiet_NaN();
    bad[700] = std::numeric_limits<float>::infinity();
    bad[1500] = -std::numeric_limits<float>::infinity();
    const std::vector<float> out = run(denoiser, bad, 256);
    bool finite = true;
    for (const float v : out) finite = finite && std::isfinite(v) && std::fabs(v) <= 1.0f;
    check(finite, enabled ? "denoised output stays finite" : "bypass output stays finite");
  }

  // Noise suppression: a voice-band tone for the first second, then white
  // noise alone. RNNoise must cut the noise-only part by at least 10 dB, and
  // keep most of the tone part (it is not just muting everything).
  {
    MicrophoneDenoiser denoiser;
    denoiser.setEnabled(true);
    std::mt19937 rng(7);
    std::normal_distribution<float> noise(0.0f, 0.03f);
    std::vector<float> input(48000 * 3);
    for (size_t i = 0; i < input.size(); ++i) {
      float sample = noise(rng);
      if (i < 48000) {
        const double t = static_cast<double>(i) / 48000.0;
        // A vowel-like sound: 150 Hz fundamental with harmonics.
        double voice = 0.0;
        for (int h = 1; h <= 12; ++h) voice += std::sin(2.0 * M_PI * 150.0 * h * t) / h;
        sample += static_cast<float>(0.15 * voice);
      }
      input[i] = sample;
    }
    const auto started = std::chrono::steady_clock::now();
    const std::vector<float> out = run(denoiser, input, 256);
    const double elapsedMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    const double noiseIn = energy(input, 48000 * 2, input.size());
    const double noiseOut = energy(out, 48000 * 2, out.size());
    const double reductionDb = 10.0 * std::log10(noiseIn / std::max(noiseOut, 1e-20));
    std::printf("noise reduction %.1f dB; 3 s of audio processed in %.1f ms\n", reductionDb, elapsedMs);
    check(reductionDb >= 10.0, "white noise alone is reduced by at least 10 dB");
    const double voiceIn = energy(input, 12000, 48000);
    const double voiceOut = energy(out, 12000 + latency, 48000);
    check(voiceOut > voiceIn * 0.1, "the voice part is kept (not muted)");
    // Realtime budget: 3 s of audio must take well under 3 s (here < 10%).
    check(elapsedMs < 300.0, "RNNoise runs far faster than realtime");
  }

  {  // microphone meter (docs/plans/2026-12-14-microphone-meter-design.md)
    namespace meter = dalinira::audio::meter;
    using Kind = meter::MicrophoneKind;
    auto near = [](float a, float b, float tol) { return std::fabs(a - b) <= tol; };
    const float half[] = {0.5f};
    const float full[] = {1.0f, -1.0f};
    const float tiny[] = {1e-9f};
    const float bad[] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 0.25f};
    check(near(meter::peakDb(half, 1), -6.02f, 0.05f), "meter: 0.5 peak is -6 dB");
    check(meter::peakDb(full, 2) == 0.0f, "meter: full scale is 0 dB");
    check(meter::peakDb(nullptr, 0) == -60.0f, "meter: an empty block is -60 dB");
    check(meter::peakDb(tiny, 1) == -60.0f, "meter: near silence clamps to -60 dB");
    check(near(meter::peakDb(bad, 3), -12.04f, 0.05f), "meter: NaN and Inf samples are ignored");
    check(meter::decay(-10.0f, -50.0f, 100.0f) == -13.0f, "meter: falls 30 dB per second");
    check(meter::decay(-10.0f, -5.0f, 100.0f) == -5.0f, "meter: rises at once");
    check(meter::decay(-58.0f, -60.0f, 1000.0f) == -60.0f, "meter: decay stops at -60 dB");
    check(meter::classify(QStringLiteral("usb"), QString()) == Kind::Usb, "meter: usb bus is USB");
    check(meter::classify(QStringLiteral("bluetooth"), QStringLiteral("headset")) == Kind::Bluetooth,
          "meter: bluetooth headset is Bluetooth");
    check(meter::classify(QStringLiteral("pci"), QStringLiteral("internal")) == Kind::Internal,
          "meter: pci is internal");
    check(meter::classify(QString(), QStringLiteral("internal")) == Kind::Internal,
          "meter: internal form factor is internal");
    check(meter::classify(QString(), QString()) == Kind::Other, "meter: unknown is Other");
    check(meter::isCandidateSource(QStringLiteral("alsa_input.usb-x"), QStringLiteral("Audio/Source")),
          "meter: a real input is a candidate");
    check(!meter::isCandidateSource(QStringLiteral("dalinira-microphone-42"), QStringLiteral("Audio/Source")),
          "meter: DaliNira's own source is never the device");
    check(!meter::isCandidateSource(QStringLiteral("alsa_output.x.monitor"), QStringLiteral("Audio/Source")),
          "meter: monitor sources are never the device");
    check(!meter::isCandidateSource(QStringLiteral("alsa_input.x"), QStringLiteral("Audio/Sink")),
          "meter: sinks are never the device");
    // The registry's node globals carry no device.bus: it comes from the name.
    check(meter::busFromNodeName(QStringLiteral("alsa_input.usb-0c76_USB_PnP_Audio_Device-00.mono-fallback"))
              == QStringLiteral("usb"), "meter: usb bus from an ALSA USB node name");
    check(meter::busFromNodeName(QStringLiteral("alsa_input.pci-0000_00_1f.3.analog-stereo")) == QStringLiteral("pci"),
          "meter: pci bus from an ALSA PCI node name");
    check(meter::busFromNodeName(QStringLiteral("bluez_input.AA_BB.0")) == QStringLiteral("bluetooth"),
          "meter: bluetooth from a BlueZ node name");
    check(meter::busFromNodeName(QStringLiteral("v4l2_input.x")).isEmpty(), "meter: unknown names have no bus");
  }

  {
    // A site reads the virtual microphone while a link leaves its node. The
    // source's stream state cannot say this: our own capture shares its
    // node.group and keeps it streaming (live repro 2026-12-13).
    dalinira::audio::MicrophoneConsumers consumers;
    check(!consumers.any(), "consumers: none at start");
    check(!consumers.addLink(10, 102), "consumers: a link before the source id is known changes nothing");
    check(consumers.setSource(102) && consumers.any(), "consumers: learning the source id counts its earlier link");
    check(!consumers.addLink(11, 53), "consumers: a link from another node is not a consumer");
    check(!consumers.addLink(12, 102) && consumers.any(), "consumers: a second reader keeps it on");
    check(!consumers.removeLink(10) && consumers.any(), "consumers: one of two readers leaving keeps it on");
    check(!consumers.removeLink(99), "consumers: unknown link removal changes nothing");
    check(consumers.removeLink(12) && !consumers.any(), "consumers: the last reader leaving turns it off");
    check(consumers.addLink(13, 102) && consumers.any(), "consumers: a new reader turns it on again");
    consumers.clear();
    check(!consumers.any() && !consumers.addLink(14, 102), "consumers: clear forgets the source and links");
  }

  if (failures == 0) std::printf("PASS: microphone denoiser framing, bypass, finiteness and noise reduction\n");
  return failures == 0 ? 0 : 1;
}
