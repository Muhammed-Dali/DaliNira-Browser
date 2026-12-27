#include "eq_preset_repository.h"

#include "core/application_identity.h"
#include "i18n/i18n.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
constexpr int kBandCount = EqPresetRepository::kBandCount;
constexpr double kMinDb = -12.0;
constexpr double kMaxDb = 12.0;

QString presetRoot() {
  const QDir executable(dalinira::application_identity::applicationDirectory());
  const QString local = executable.filePath(QStringLiteral("eq-presets"));
  if (QFile::exists(local)) return local;
  const QString share1 = executable.filePath(QStringLiteral("../share/dalinira-browser/eq-presets"));
  if (QFile::exists(share1)) return share1;
  const QString share2 = executable.filePath(QStringLiteral("../../share/dalinira-browser/eq-presets"));
  if (QFile::exists(share2)) return share2;
  const QString sysShare = QStringLiteral("/usr/share/dalinira-browser/eq-presets");
  if (QFile::exists(sysShare)) return sysShare;
  const QString localShare = QStringLiteral("/usr/local/share/dalinira-browser/eq-presets");
  if (QFile::exists(localShare)) return localShare;
  return share1;
}

QVector<double> normalizedBands(const QJsonArray &values, bool *valid) {
  QVector<double> result(kBandCount, 0.0);
  *valid = values.size() == kBandCount;
  if (!*valid) return {};
  for (int i = 0; i < kBandCount; ++i) {
    const double value = values.at(i).toDouble(std::numeric_limits<double>::quiet_NaN());
    if (!std::isfinite(value)) { *valid = false; return {}; }
    result[i] = std::clamp(value, kMinDb, kMaxDb);
  }
  return result;
}

QVector<double> bandsFromPoints(const QJsonArray &points, bool *valid) {
  struct Point { int index; double value; };
  QVector<Point> source;
  for (const QJsonValue &entry : points) {
    const QJsonObject point = entry.toObject();
    const double value = point.value(QStringLiteral("v")).toDouble(std::numeric_limits<double>::quiet_NaN());
    if (!point.contains(QStringLiteral("i")) || !std::isfinite(value)) continue;
    source.append({std::clamp(point.value(QStringLiteral("i")).toInt(), 0, kBandCount - 1), std::clamp(value, kMinDb, kMaxDb)});
  }
  std::sort(source.begin(), source.end(), [](const Point &a, const Point &b) { return a.index < b.index; });
  *valid = !source.isEmpty();
  if (!*valid) return {};
  QVector<double> result(kBandCount, source.front().value);
  for (int segment = 0; segment + 1 < source.size(); ++segment) {
    const Point a = source.at(segment), b = source.at(segment + 1);
    const int span = std::max(1, b.index - a.index);
    for (int i = a.index; i <= b.index; ++i) result[i] = a.value + (b.value - a.value) * (i - a.index) / span;
  }
  for (int i = source.back().index; i < kBandCount; ++i) result[i] = source.back().value;
  return result;
}

std::optional<EqPreset> readHeadphone(const QDir &folder, const QString &fileName) {
  QFile file(folder.filePath(fileName));
  if (!file.open(QIODevice::ReadOnly)) return std::nullopt;
  const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
  bool valid = false;
  EqPreset preset{fileName, object.value(QStringLiteral("name")).toString().trimmed(),
                  object.value(QStringLiteral("description")).toString(),
                  normalizedBands(object.value(QStringLiteral("bands")).toArray(), &valid)};
  if (!valid) return std::nullopt;
  if (preset.name.isEmpty()) preset.name = fileName.left(fileName.size() - 5).replace(QLatin1Char('_'), QLatin1Char(' '));
  return preset;
}

QDir headphoneFolder(const QString &bundledPath) {
  return QDir(QDir(bundledPath).filePath(QStringLiteral("autoeq")));
}

// The order in which measurements of one headphone are offered.
int sourceRank(const QString &source) {
  static const QStringList preferred{QStringLiteral("oratory1990"), QStringLiteral("crinacle"), QStringLiteral("Rtings")};
  const auto rank = preferred.indexOf(source);
  return rank < 0 ? int(preferred.size()) : int(rank);
}
}  // namespace

QString EqPresetRepository::bundledPath() { return presetRoot(); }

QVector<EqPreset> EqPresetRepository::music() {
  QVector<EqPreset> presets{{QStringLiteral("__flat__"), I18n::text(QStringLiteral("eq.flat_preset_name")),
                             I18n::text(QStringLiteral("eq.flat_preset_desc")), QVector<double>(kBandCount, 0.0)}};
  QFile file(QDir(bundledPath()).filePath(QStringLiteral("dalinira_presets.json")));
  if (!file.open(QIODevice::ReadOnly)) return presets;
  const QJsonArray entries = QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("presets")).toArray();
  for (const QJsonValue &entry : entries) {
    const QJsonObject object = entry.toObject();
    bool valid = false;
    const QString id = object.value(QStringLiteral("id")).toString();
    // "__dalinira_bass__" is described by "eq.music_dalinira_bass".
    const QString key = id.mid(2, id.size() - 4);
    EqPreset preset{id, object.value(QStringLiteral("name")).toString(), I18n::text(QStringLiteral("eq.music_") + key),
                    bandsFromPoints(object.value(QStringLiteral("points")).toArray(), &valid)};
    if (valid) presets.append(std::move(preset));
  }
  return presets;
}

EqHeadphones EqPresetRepository::headphones(const QString &bundledPath) {
  EqHeadphones all;
  const QDir folder = headphoneFolder(bundledPath);
  // Sorted, so several measurements of one source always get the same number.
  const QStringList files = folder.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
  all.presets.reserve(files.size());
  QHash<QString, int> modelOf;
  for (const QString &fileName : files) {
    auto preset = readHeadphone(folder, fileName);
    if (!preset) {
      ++all.invalidCount;
      continue;
    }
    const QString key = preset->name.toCaseFolded();
    auto found = modelOf.constFind(key);
    if (found == modelOf.constEnd()) {
      found = modelOf.insert(key, int(all.models.size()));
      all.models.append({preset->name, {}});
    }
    all.models[*found].measurements.append(int(all.presets.size()));
    all.presets.append(std::move(*preset));
  }
  for (EqHeadphoneModel &model : all.models) {
    std::stable_sort(model.measurements.begin(), model.measurements.end(), [&all](int a, int b) {
      const QString left = measurementSource(all.presets[a]), right = measurementSource(all.presets[b]);
      const int leftRank = sourceRank(left), rightRank = sourceRank(right);
      return leftRank != rightRank ? leftRank < rightRank : left.compare(right, Qt::CaseInsensitive) < 0;
    });
  }
  std::sort(all.models.begin(), all.models.end(), [](const EqHeadphoneModel &a, const EqHeadphoneModel &b) {
    return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
  });
  return all;
}

std::optional<EqPreset> EqPresetRepository::headphone(const QString &id) {
  // The id comes from the settings file: a plain file name and nothing else.
  if (!id.endsWith(QLatin1String(".json")) || id.contains(QLatin1Char('/'))) return std::nullopt;
  return readHeadphone(headphoneFolder(bundledPath()), id);
}

QString EqPresetRepository::measurementSource(const EqPreset &preset) {
  return preset.description.section(QStringLiteral(" - "), 0, 0).trimmed();
}

QStringList EqPresetRepository::measurementLabels(const EqHeadphones &all, const EqHeadphoneModel &model) {
  QStringList sources;
  for (const int index : model.measurements) sources.append(measurementSource(all.presets.at(index)));
  QStringList labels;
  QHash<QString, int> seen;
  for (const QString &source : std::as_const(sources)) {
    labels.append(sources.count(source) < 2 ? source : QStringLiteral("%1 (%2)").arg(source).arg(++seen[source]));
  }
  return labels;
}
