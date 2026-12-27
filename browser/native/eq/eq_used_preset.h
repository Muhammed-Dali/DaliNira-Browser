#pragma once

#include "eq_preset_repository.h"

class EqPresetStore;
class WebAudioEffectsController;

// The preset the equalizer is set to now. The controller knows only the 32
// bands; which preset they came from is remembered next to them.

// With an empty id, and "Custom" as the name, when the bands were set by hand.
EqPreset usedEqPreset(const EqPresetStore &store, const WebAudioEffectsController &controller);

// Sets the equalizer and saves it. An empty id: bands without a preset.
void useEqPreset(EqPresetStore &store, WebAudioEffectsController &controller, const QString &id, const QVector<double> &bands);
