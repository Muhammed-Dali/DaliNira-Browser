#include "media/mpris_settings.h"

#include <QSettings>

namespace dalinira::media {
namespace {
const QString kEnabledKey = QStringLiteral("media/mprisEnabled");
}

MprisSettings &MprisSettings::instance() {
  static MprisSettings settings;
  return settings;
}

bool MprisSettings::enabled() const {
  return QSettings().value(kEnabledKey, true).toBool();
}

void MprisSettings::setEnabled(bool enabled) {
  if (this->enabled() == enabled) return;
  QSettings().setValue(kEnabledKey, enabled);
  emit enabledChanged(enabled);
}

}  // namespace dalinira::media
