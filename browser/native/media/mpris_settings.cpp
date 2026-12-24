#include "media/mpris_settings.h"

#include "core/simple_mode.h"

#include <QSettings>

namespace dalinira::media {
namespace {
const QString kEnabledKey = QStringLiteral("media/mprisEnabled");
}

MprisSettings::MprisSettings() {
  core::SimpleMode::watch(this, [this] { return enabled(); }, [this] { emit enabledChanged(enabled()); });
}

MprisSettings &MprisSettings::instance() {
  static MprisSettings settings;
  return settings;
}

bool MprisSettings::enabled() const {
  return core::SimpleMode::effective(QStringLiteral("media_controls"), QSettings().value(kEnabledKey, true).toBool());
}

void MprisSettings::setEnabled(bool enabled) {
  if (this->enabled() == enabled) return;
  if (!core::SimpleMode::capture(QStringLiteral("media_controls"), enabled)) QSettings().setValue(kEnabledKey, enabled);
  emit enabledChanged(enabled);
}

}  // namespace dalinira::media
