#include "eq_used_preset.h"

#include "audio/web_audio_effects_controller.h"
#include "eq_preset_store.h"
#include "i18n/i18n.h"

#include <QSettings>

#include <algorithm>
#include <cmath>

namespace {
QString settingsKey() { return QStringLiteral("audioEffects/web/equalizer/presetId"); }
constexpr char kUnsavedId[] = "eqPresetId";  // on a controller that saves nothing

// The settings file may round a value on its way through.
bool sameBands(const QVector<double> &a, const QVector<double> &b) {
  return a.size() == b.size() &&
         std::equal(a.cbegin(), a.cend(), b.cbegin(), [](double x, double y) { return std::abs(x - y) < 0.01; });
}
}  // namespace

EqPreset usedEqPreset(const EqPresetStore &store, const WebAudioEffectsController &controller) {
  const QVector<double> bands = controller.equalizerBands();
  const QVariant unsaved = controller.property(kUnsavedId);
  const QString id = unsaved.isValid() ? unsaved.toString() : QSettings().value(settingsKey()).toString();
  if (const auto preset = store.find(id); preset && sameBands(preset->bands, bands)) return *preset;
  // Flat needs no remembered id.
  if (!store.music().isEmpty() && sameBands(store.music().first().bands, bands)) return store.music().first();
  return {{}, I18n::text(QStringLiteral("eq.custom")), {}, bands};
}

void useEqPreset(EqPresetStore &store, WebAudioEffectsController &controller, const QString &id, const QVector<double> &bands) {
  // First the id: the controller announces the bands at once.
  if (!controller.persistenceEnabled()) controller.setProperty(kUnsavedId, id);
  else if (id.isEmpty()) QSettings().remove(settingsKey());
  else QSettings().setValue(settingsKey(), id);
  controller.commitEqualizerBands(bands);
  emit store.usedChanged();
}
