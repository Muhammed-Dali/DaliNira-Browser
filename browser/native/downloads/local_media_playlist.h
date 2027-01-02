#pragma once

#include <QList>
#include <QObject>
#include <QStringList>
#include <QTimer>

#include <atomic>
#include <functional>
#include <memory>

#include "local_media_routing.h"

class LocalMediaSource;

struct LocalMediaItem {
  quint32 id = 0;  // never used twice
  LocalMediaOpenRequest request;
  double seconds = -1;  // -1: not read yet, 0: unknown
  bool failed = false;
};

// The Media Player's list. It lives as long as its tab and is never saved.
// Files come from the user's own choice only, and each one is examined
// (LocalMediaRouting) before it gets a number.
class LocalMediaPlaylist final : public QObject {
 public:
  static constexpr int kMaxItems = 500;

  struct Found {
    QList<LocalMediaOpenRequest> media;
    int skipped = 0;  // not audio or video
    int left = 0;     // there was no room for them
  };

  explicit LocalMediaPlaylist(QObject *parent = nullptr);
  ~LocalMediaPlaylist() override;

  const QList<LocalMediaItem> &items() const { return items_; }
  const LocalMediaItem *find(quint32 id) const;
  // The item's number; 0 when the list is full.
  quint32 append(const LocalMediaOpenRequest &request);
  // Files as given, folders with their own files by name (not the folders in
  // them). Examined beside the interface; `added` tells the result.
  void addPaths(const QStringList &paths);
  bool isAdding() const { return adding_; }
  bool remove(quint32 id);
  void clear();
  void setFailed(quint32 id, bool failed);
  // What LocalMediaSource::readFacts() found out.
  void learn(quint32 id, double seconds, bool song);

  std::function<void()> changed;
  std::function<void(quint32 first, const Found &found)> added;

  static Found examine(const QStringList &paths, int room, const std::atomic_bool &stop);

 private:
  LocalMediaItem *item(quint32 id);
  void examineNext();
  void readNextFacts();
  void notify() { if (changed) changed(); }

  QList<LocalMediaItem> items_;
  quint32 lastId_ = 0;
  QList<QStringList> waiting_;
  bool adding_ = false;
  std::shared_ptr<std::atomic_bool> stop_;
  QTimer lengthTimer_;
  LocalMediaSource *measured_ = nullptr;
};
