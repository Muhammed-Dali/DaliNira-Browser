#include "microphone_meter.h"

#include <algorithm>
#include <cmath>

namespace dalinira::audio::meter {

namespace {
constexpr float kFallDbPerMs = 0.03f;  // 30 dB per second
}

float peakDb(const float *samples, int count) {
  float peak = 0.0f;
  for (int i = 0; samples && i < count; ++i) {
    const float value = std::fabs(samples[i]);
    if (std::isfinite(value) && value > peak) peak = value;
  }
  if (peak <= 0.0f) return kFloorDb;
  return std::clamp(20.0f * std::log10(peak), kFloorDb, 0.0f);
}

float decay(float shownDb, float newDb, float elapsedMs) {
  const float fallen = shownDb - kFallDbPerMs * std::max(elapsedMs, 0.0f);
  return std::clamp(std::max(newDb, fallen), kFloorDb, 0.0f);
}

MicrophoneKind classify(const QString &bus, const QString &formFactor) {
  if (bus == QLatin1String("bluetooth")) return MicrophoneKind::Bluetooth;
  if (bus == QLatin1String("usb")) return MicrophoneKind::Usb;
  if (bus == QLatin1String("pci") || formFactor == QLatin1String("internal")) return MicrophoneKind::Internal;
  return MicrophoneKind::Other;
}

bool isCandidateSource(const QString &nodeName, const QString &mediaClass) {
  return mediaClass == QLatin1String("Audio/Source") && !nodeName.startsWith(QLatin1String("dalinira-microphone"))
      && !nodeName.endsWith(QLatin1String(".monitor"));
}

QString busFromNodeName(const QString &nodeName) {
  if (nodeName.startsWith(QLatin1String("bluez_"))) return QStringLiteral("bluetooth");
  if (nodeName.contains(QLatin1String(".usb-"))) return QStringLiteral("usb");
  if (nodeName.contains(QLatin1String(".pci-"))) return QStringLiteral("pci");
  return QString();
}

}  // namespace dalinira::audio::meter

namespace dalinira::audio {

bool MicrophoneConsumers::recount() {
  int count = 0;
  if (source_ != UINT32_MAX) {
    for (const auto &link : links_) {
      if (link.second == source_) ++count;
    }
  }
  const bool changed = (count > 0) != (count_ > 0);
  count_ = count;
  return changed;
}

bool MicrophoneConsumers::setSource(uint32_t nodeId) {
  source_ = nodeId;
  return recount();
}

bool MicrophoneConsumers::addLink(uint32_t linkId, uint32_t outputNodeId) {
  links_[linkId] = outputNodeId;
  return recount();
}

bool MicrophoneConsumers::removeLink(uint32_t linkId) {
  if (links_.erase(linkId) == 0) return false;
  return recount();
}

void MicrophoneConsumers::clear() {
  links_.clear();
  source_ = UINT32_MAX;
  count_ = 0;
}

}  // namespace dalinira::audio
