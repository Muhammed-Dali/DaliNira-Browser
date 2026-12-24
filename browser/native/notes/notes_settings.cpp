#include "notes/notes_settings.h"

namespace dalinira::notes {
namespace {
const QString kEnabledKey = QStringLiteral("notes/enabled");
const QString kFeature = QStringLiteral("notes");
}  // namespace

NotesSettings::NotesSettings() {
  core::SimpleMode::watch(this, [this] { return enabled(); }, [this] { emit enabledChanged(enabled()); });
}

NotesSettings &NotesSettings::instance() {
  static NotesSettings settings;
  return settings;
}

bool NotesSettings::enabled() const {
  return core::SimpleMode::effective(kFeature, QSettings().value(kEnabledKey, false).toBool());
}

void NotesSettings::setEnabled(bool enabled) {
  if (this->enabled() == enabled) return;
  if (!core::SimpleMode::capture(kFeature, enabled)) QSettings().setValue(kEnabledKey, enabled);
  emit enabledChanged(enabled);
}

}  // namespace dalinira::notes
