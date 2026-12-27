#pragma once

#include "eq_preset_repository.h"

#include <QHash>
#include <QObject>

#include <memory>
#include <optional>

// The user's favourites and own equalizer presets, in one small file that all
// open pages share. Every change reads the file again first, so nobody undoes
// another's work. A damaged file is never overwritten: it is copied aside
// before the next change is saved, and without that copy nothing is saved.
class EqPresetStore final : public QObject {
  Q_OBJECT
 public:
  static constexpr int kMaxNameLength = 60;

  explicit EqPresetStore(const QString &filePath = defaultPath(), QObject *parent = nullptr);
  // The one store of all open pages; gone when the last of them is.
  static std::shared_ptr<EqPresetStore> shared();
  static QString defaultPath();

  // The bundled music presets, with their texts in the current language.
  const QVector<EqPreset> &music() const { return music_; }
  const QVector<EqPreset> &own() const { return own_; }
  // Preset ids, the newest last. A headphone's id is one measurement of it.
  const QStringList &favorites() const { return favorites_; }
  // The favourites that still exist, ready to use.
  QVector<EqPreset> favoritePresets() const;
  // Any preset, own or bundled.
  std::optional<EqPreset> find(const QString &id) const;

  // All of these return false (or an empty id) when nothing could be saved.
  bool setFavorite(const QString &id, bool favorite);
  // Another measurement of a favourite headphone, in the same place.
  bool replaceFavorite(const QString &oldId, const QString &newId);
  // A new own preset; it is a favourite from the start.
  QString add(const QString &name, const QVector<double> &bands);
  bool rename(const QString &id, const QString &name);
  bool remove(const QString &id);

 signals:
  void changed();
  // Sent by useEqPreset(): another preset may be in use, with the same bands.
  void usedChanged();

 private:
  void read();
  bool write() const;
  bool save();

  QString filePath_;
  QVector<EqPreset> music_;
  QVector<EqPreset> own_;
  QStringList favorites_;
  mutable QHash<QString, EqPreset> headphones_;  // those asked for so far
  bool damaged_ = false;   // some of the file could not be understood
  bool readable_ = true;   // false: it exists but could not be opened
};
