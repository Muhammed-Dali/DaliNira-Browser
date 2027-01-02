#include "local_media_playlist.h"

#include "local_media_source.h"

#include <QCollator>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QThreadPool>

#include <algorithm>

LocalMediaPlaylist::LocalMediaPlaylist(QObject *parent)
    : QObject(parent), stop_(std::make_shared<std::atomic_bool>(false)) {
  lengthTimer_.setSingleShot(true);
  lengthTimer_.setInterval(0);
  connect(&lengthTimer_, &QTimer::timeout, this, &LocalMediaPlaylist::readNextFacts);
}

LocalMediaPlaylist::~LocalMediaPlaylist() { *stop_ = true; }

LocalMediaItem *LocalMediaPlaylist::item(quint32 id) {
  const auto found = std::find_if(items_.begin(), items_.end(), [id](const LocalMediaItem &item) { return item.id == id; });
  return found == items_.end() ? nullptr : &*found;
}

const LocalMediaItem *LocalMediaPlaylist::find(quint32 id) const { return const_cast<LocalMediaPlaylist *>(this)->item(id); }

quint32 LocalMediaPlaylist::append(const LocalMediaOpenRequest &request) {
  if (items_.size() >= kMaxItems) return 0;
  LocalMediaItem added;
  added.id = ++lastId_;
  added.request = request;
  items_.append(added);
  lengthTimer_.start();
  notify();
  return added.id;
}

LocalMediaPlaylist::Found LocalMediaPlaylist::examine(const QStringList &paths, int room, const std::atomic_bool &stop) {
  Found found;
  const auto take = [&](const QString &path, const QString &folder) {
    if (found.media.size() >= room) { ++found.left; return; }
    const auto request = LocalMediaRouting::chosenFileRequest(path);
    // (A link in a chosen folder must not lead out of it.)
    if (request && (folder.isEmpty() || LocalMediaRouting::isSafeDownloadedFile(path, folder))) found.media.append(*request);
    else ++found.skipped;
  };
  for (const QString &path : paths) {
    if (stop) return {};
    const QFileInfo info(path);
    if (!info.isAbsolute() || !info.isDir()) { take(path, {}); continue; }
    QStringList names = QDir(path).entryList(QDir::Files | QDir::Readable);
    QCollator byName;
    byName.setNumericMode(true);  // "2" before "10"
    byName.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(names.begin(), names.end(), byName);
    for (const QString &name : std::as_const(names)) {
      if (stop) return {};
      take(path + QLatin1Char('/') + name, path);
    }
  }
  return found;
}

void LocalMediaPlaylist::addPaths(const QStringList &paths) {
  if (paths.isEmpty()) return;
  waiting_.append(paths);
  if (!adding_) examineNext();
}

void LocalMediaPlaylist::examineNext() {
  adding_ = !waiting_.isEmpty();
  notify();
  if (!adding_) return;
  const int room = int(kMaxItems - items_.size());
  QThreadPool::globalInstance()->start(
      [paths = waiting_.takeFirst(), room, stop = stop_, self = QPointer<LocalMediaPlaylist>(this), app = qApp] {
    const Found found = examine(paths, room, *stop);
    if (*stop) return;
    QMetaObject::invokeMethod(app, [self, found, stop] {
      if (!self || *stop) return;
      // (A download may have been opened meanwhile.)
      Found result = found;
      quint32 first = 0;
      for (const LocalMediaOpenRequest &request : found.media) {
        const quint32 id = self->append(request);
        if (!first) first = id;
        if (!id) ++result.left;
      }
      if (self->added) self->added(first, result);
      self->examineNext();
    }, Qt::QueuedConnection);
  });
}

bool LocalMediaPlaylist::remove(quint32 id) {
  const bool removed = items_.removeIf([id](const LocalMediaItem &item) { return item.id == id; }) > 0;
  if (removed) notify();
  return removed;
}

void LocalMediaPlaylist::clear() {
  items_.clear();
  waiting_.clear();
  // What is still being examined is not wanted any more either.
  *stop_ = true;
  stop_ = std::make_shared<std::atomic_bool>(false);
  adding_ = false;
  notify();
}

void LocalMediaPlaylist::setFailed(quint32 id, bool failed) {
  LocalMediaItem *changedItem = item(id);
  if (!changedItem || changedItem->failed == failed) return;
  changedItem->failed = failed;
  notify();
}

void LocalMediaPlaylist::learn(quint32 id, double seconds, bool song) {
  LocalMediaItem *known = item(id);
  if (!known) return;
  known->seconds = seconds;
  if (song) known->request.playerKind = LocalMediaPlayerKind::Audio;
  notify();
}

// One file after the other, and nothing once every length is known.
void LocalMediaPlaylist::readNextFacts() {
  if (measured_) return;
  const auto next = std::find_if(items_.cbegin(), items_.cend(), [](const LocalMediaItem &item) { return item.seconds < 0; });
  if (next == items_.cend()) return;
  measured_ = new LocalMediaSource(this);
  const auto done = [this, id = next->id](double seconds, bool song) {
    measured_->deleteLater();
    measured_ = nullptr;
    learn(id, seconds, song);
    lengthTimer_.start();
  };
  if (measured_->open(next->request)) measured_->readFacts(done);
  else done(0, false);
}
