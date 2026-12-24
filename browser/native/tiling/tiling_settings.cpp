#include "tiling/tiling_settings.h"

#include "core/simple_mode.h"

#include <QSettings>

namespace dalinira::tiling {
namespace {
const QString kEnabledKey = QStringLiteral("tiling/enabled");
}

TilingSettings::TilingSettings() {
  core::SimpleMode::watch(this, [this] { return enabled(); }, [this] { emit enabledChanged(enabled()); });
}

TilingSettings &TilingSettings::instance() {
  static TilingSettings settings;
  return settings;
}

bool TilingSettings::enabled() const {
  return core::SimpleMode::effective(QStringLiteral("tiling"), QSettings().value(kEnabledKey, true).toBool());
}

void TilingSettings::setEnabled(bool enabled) {
  if (this->enabled() == enabled) return;
  if (!core::SimpleMode::capture(QStringLiteral("tiling"), enabled)) QSettings().setValue(kEnabledKey, enabled);
  emit enabledChanged(enabled);
}

}  // namespace dalinira::tiling
