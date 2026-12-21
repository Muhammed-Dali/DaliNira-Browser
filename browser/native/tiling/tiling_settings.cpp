#include "tiling/tiling_settings.h"

#include <QSettings>

namespace dalinira::tiling {
namespace {
const QString kEnabledKey = QStringLiteral("tiling/enabled");
}

TilingSettings &TilingSettings::instance() {
  static TilingSettings settings;
  return settings;
}

bool TilingSettings::enabled() const {
  return QSettings().value(kEnabledKey, true).toBool();
}

void TilingSettings::setEnabled(bool enabled) {
  if (this->enabled() == enabled) return;
  QSettings().setValue(kEnabledKey, enabled);
  emit enabledChanged(enabled);
}

}  // namespace dalinira::tiling
