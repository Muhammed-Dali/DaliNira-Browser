#include "eq_preset_store.h"

#include "i18n/language_manager.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
constexpr int kVersion = 2;  // 1: own presets only, no favourites
constexpr double kMaxDb = 12.0;

QString cleanName(const QString &name) { return name.simplified().left(EqPresetStore::kMaxNameLength).trimmed(); }

QVector<double> cleanBands(const QVector<double> &bands) {
  if (bands.size() != EqPresetRepository::kBandCount) return {};
  QVector<double> clean;
  for (const double value : bands) {
    if (!std::isfinite(value)) return {};
    clean.append(std::clamp(value, -kMaxDb, kMaxDb));
  }
  return clean;
}

EqPreset presetFrom(const QJsonValue &entry) {
  const QJsonObject object = entry.toObject();
  QVector<double> bands;
  for (const QJsonValue &value : object.value(QStringLiteral("bands")).toArray())
    bands.append(value.toDouble(std::numeric_limits<double>::quiet_NaN()));
  return {object.value(QStringLiteral("id")).toString(), cleanName(object.value(QStringLiteral("name")).toString()), {},
          cleanBands(bands)};
}

template <typename Presets>
auto findPreset(Presets &presets, const QString &id) {
  return std::find_if(presets.begin(), presets.end(), [&](const EqPreset &preset) { return preset.id == id; });
}
}  // namespace

EqPresetStore::EqPresetStore(const QString &filePath, QObject *parent)
    : QObject(parent), filePath_(filePath), music_(EqPresetRepository::music()) {
  read();
  connect(&dalinira::i18n::LanguageManager::instance(), &dalinira::i18n::LanguageManager::languageChanged, this, [this] {
    music_ = EqPresetRepository::music();
    emit changed();
  });
}

std::shared_ptr<EqPresetStore> EqPresetStore::shared() {
  static std::weak_ptr<EqPresetStore> open;
  auto store = open.lock();
  if (!store) open = store = std::make_shared<EqPresetStore>();
  return store;
}

QString EqPresetStore::defaultPath() {
  return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(QStringLiteral("eq-presets.json"));
}

std::optional<EqPreset> EqPresetStore::find(const QString &id) const {
  for (const QVector<EqPreset> *presets : {&music_, &own_})
    if (const auto found = findPreset(*presets, id); found != presets->end()) return *found;
  if (const auto known = headphones_.constFind(id); known != headphones_.cend()) return *known;
  auto preset = EqPresetRepository::headphone(id);
  if (preset) headphones_.insert(id, *preset);
  return preset;
}

QVector<EqPreset> EqPresetStore::favoritePresets() const {
  QVector<EqPreset> presets;
  for (const QString &id : favorites_)
    if (auto preset = find(id)) presets.append(std::move(*preset));
  return presets;
}

bool EqPresetStore::setFavorite(const QString &id, bool favorite) {
  read();
  if (favorites_.contains(id) == favorite) return true;
  if (!favorite) favorites_.removeAll(id);
  else if (find(id)) favorites_.append(id);
  else return false;
  return save();
}

bool EqPresetStore::replaceFavorite(const QString &oldId, const QString &newId) {
  read();
  const auto place = favorites_.indexOf(oldId);
  if (place < 0 || favorites_.contains(newId) || !find(newId)) return false;
  favorites_[place] = newId;
  return save();
}

QString EqPresetStore::add(const QString &name, const QVector<double> &bands) {
  const EqPreset preset{QStringLiteral("user:") + QUuid::createUuid().toString(QUuid::WithoutBraces), cleanName(name), {},
                        cleanBands(bands)};
  if (preset.name.isEmpty() || preset.bands.isEmpty()) return {};
  read();
  own_.append(preset);
  favorites_.append(preset.id);
  return save() ? preset.id : QString();
}

bool EqPresetStore::rename(const QString &id, const QString &name) {
  const QString clean = cleanName(name);
  read();
  const auto found = findPreset(own_, id);
  if (clean.isEmpty() || found == own_.end()) return false;
  found->name = clean;
  return save();
}

bool EqPresetStore::remove(const QString &id) {
  read();
  const auto found = findPreset(own_, id);
  if (found == own_.end()) return false;
  own_.erase(found);
  favorites_.removeAll(id);
  return save();
}

void EqPresetStore::read() {
  own_.clear();
  favorites_.clear();
  damaged_ = false;
  readable_ = true;
  QFile file(filePath_);
  if (!file.exists()) return;
  if (!file.open(QIODevice::ReadOnly)) {
    readable_ = false;
    return;
  }
  const QJsonObject content = QJsonDocument::fromJson(file.readAll()).object();
  const QJsonValue entries = content.value(QStringLiteral("presets"));
  damaged_ = !entries.isArray();
  for (const QJsonValue &entry : entries.toArray()) {
    EqPreset preset = presetFrom(entry);
    if (findPreset(own_, preset.id) != own_.end() || !preset.id.startsWith(QLatin1String("user:")) ||
        preset.name.isEmpty() || preset.bands.isEmpty()) {
      damaged_ = true;
      continue;
    }
    own_.append(std::move(preset));
  }
  const QJsonValue favorites = content.value(QStringLiteral("favorites"));
  if (favorites.isUndefined()) {
    // From before there were favourites: the user's own presets are.
    for (const EqPreset &preset : std::as_const(own_)) favorites_.append(preset.id);
    return;
  }
  damaged_ |= !favorites.isArray();
  for (const QJsonValue &entry : favorites.toArray()) {
    const QString id = entry.toString();
    if (id.isEmpty() || favorites_.contains(id)) damaged_ = true;
    else favorites_.append(id);
  }
}

bool EqPresetStore::write() const {
  if (!readable_ || !QDir().mkpath(QFileInfo(filePath_).absolutePath())) return false;
  if (damaged_) {
    const QString aside = filePath_ + QStringLiteral(".damaged-") +
                          QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
    if (!QFile::copy(filePath_, aside)) return false;
  }
  QJsonArray entries;
  for (const EqPreset &preset : own_) {
    QJsonArray bands;
    for (const double value : preset.bands) bands.append(value);
    entries.append(QJsonObject{{QStringLiteral("id"), preset.id}, {QStringLiteral("name"), preset.name},
                               {QStringLiteral("bands"), bands}});
  }
  QSaveFile file(filePath_);
  if (!file.open(QIODevice::WriteOnly)) return false;
  file.write(QJsonDocument(QJsonObject{{QStringLiteral("version"), kVersion}, {QStringLiteral("presets"), entries},
                                       {QStringLiteral("favorites"), QJsonArray::fromStringList(favorites_)}}).toJson());
  return file.commit();
}

bool EqPresetStore::save() {
  const bool saved = write();
  read();  // what is on the disk now, whatever happened
  emit changed();
  return saved;
}
