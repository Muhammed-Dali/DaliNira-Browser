#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>

struct EqPreset {
  QString id;  // "__name__", an AutoEQ file name, or "user:..."; stored in the settings
  QString name;
  QString description;
  QVector<double> bands;  // 32 values in dB
};

// One headphone and all its measurements, the preferred source first.
struct EqHeadphoneModel {
  QString name;
  QVector<int> measurements;  // indexes into EqHeadphones::presets
};

struct EqHeadphones {
  QVector<EqPreset> presets;
  QVector<EqHeadphoneModel> models;  // sorted by name
  int invalidCount = 0;
};

// The presets that ship with DaliNira. Music presets are a handful and read at
// once; the AutoEQ files are read only when somebody asks for headphones.
class EqPresetRepository final {
 public:
  static constexpr int kBandCount = 32;

  static QString bundledPath();
  // Flat first, then DaliNira's own presets.
  static QVector<EqPreset> music();
  // Every AutoEQ preset. Uses no shared state, so it may run on any thread.
  static EqHeadphones headphones(const QString &bundledPath);
  // The one AutoEQ preset with this id, without reading the others.
  static std::optional<EqPreset> headphone(const QString &id);
  // Who measured it: "oratory1990", "crinacle", "Rtings", ...
  static QString measurementSource(const EqPreset &preset);
  // One label per measurement; several of one source are numbered.
  static QStringList measurementLabels(const EqHeadphones &all, const EqHeadphoneModel &model);
};
