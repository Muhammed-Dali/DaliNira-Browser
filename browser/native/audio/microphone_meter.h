#pragma once

#include <QString>

#include <cstdint>
#include <unordered_map>

// Microphone page meters and device line
// (docs/plans/2026-12-14-microphone-meter-design.md). Pure helpers: no
// allocation in peakDb/decay, so the capture callback can call peakDb.
namespace dalinira::audio::meter {

constexpr float kFloorDb = -60.0f;

// 20*log10(max |x|) clamped to [-60, 0]; non-finite samples are ignored.
float peakDb(const float *samples, int count);

// What the meter shows after `elapsedMs`: rises at once, falls 30 dB/s.
float decay(float shownDb, float newDb, float elapsedMs);

enum class MicrophoneKind { Usb, Bluetooth, Internal, Other };

// From PipeWire's device.bus and device.form_factor.
MicrophoneKind classify(const QString &bus, const QString &formFactor);

// A real input device: an Audio/Source that is neither DaliNira's own
// virtual microphone nor a monitor of an output.
bool isCandidateSource(const QString &nodeName, const QString &mediaClass);

// "usb", "pci", "bluetooth" or empty, from a PipeWire node name: the
// registry's node globals carry no device.bus.
QString busFromNodeName(const QString &nodeName);

}  // namespace dalinira::audio::meter

namespace dalinira::audio {

// Whether anything reads DaliNira's virtual microphone: the PipeWire links
// that leave its node. The source's own stream state cannot tell, because
// the real-microphone capture shares its node.group and keeps it streaming.
// Loop thread only. Each change method returns true when any() changed.
class MicrophoneConsumers {
 public:
  bool setSource(uint32_t nodeId);
  bool addLink(uint32_t linkId, uint32_t outputNodeId);
  bool removeLink(uint32_t linkId);
  bool any() const { return count_ > 0; }
  void clear();

 private:
  bool recount();
  std::unordered_map<uint32_t, uint32_t> links_;  // link id -> output node id
  uint32_t source_ = UINT32_MAX;
  int count_ = 0;
};

}  // namespace dalinira::audio
