#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QSet>
#include <QString>
#include <QUrl>
#include <QUuid>
#include <QVector>

#include <functional>
#include <optional>

namespace dalinira::session {

// One archived tab: what is needed to open it again where it was. Folder
// (tab group), pinned and tiled tabs are never archived, so none of that is
// kept; neither are page history, scroll position and form input.
struct ArchivedTab {
  QUuid id;  // the live tab's id while it is being archived
  QUrl url;
  QString title;
  QDateTime lastUsedAt;  // UTC; invalid = unknown
  int containerId = 0;   // 0 = none
  QUuid workspaceId;     // null = the first workspace
  bool operator==(const ArchivedTab &) const = default;
};

// The tabs archived together.
struct ArchiveBatch {
  QUuid id;
  QDateTime archivedAt;  // UTC
  QVector<ArchivedTab> tabs;
  bool operator==(const ArchiveBatch &) const = default;
};

// The tab archive of one normal profile: <dir>/archive/tabs.archive.json,
// readable by the user only and separate from the session file.
//
// Every change is on disk before it is reported as done; a failed change
// leaves both the file and the batches in memory as they were. The caller
// closes a tab only when addBatch() returned it.
//
// A damaged file never stops the browser and is never deleted silently: it is
// kept beside the archive (damagedFilePath()). A file this version cannot
// read or must not replace makes the archive unavailable and stays untouched.
class TabArchiveStore final {
 public:
  enum class State {
    Ready,
    Unavailable,   // cannot be read, or its damaged file could not be kept
    NewerVersion,  // written by a newer DaliNira
  };

  explicit TabArchiveStore(const QString &profileDirectory);

  State state() const { return state_; }
  QString filePath() const { return path_; }
  // The kept copy when loading found damage; empty otherwise.
  QString damagedFilePath() const { return damagedPath_; }
  // Any kept copy, also from earlier runs.
  bool hasDamagedCopies() const;
  // Called after every change that is on disk.
  std::function<void()> changed;

  // Newest first.
  const QList<ArchiveBatch> &batches() const { return batches_; }
  int tabCount() const;
  int tabCountInContainer(int containerId) const;

  // Whether the archive can open this very address again: an http or https
  // page whose address holds nothing that must not be written to disk (a
  // password, a token). Any other tab stays open.
  static bool canStore(const QUrl &url);

  // The stored batch, without the tabs whose address canStore() refuses.
  // std::nullopt: nothing was stored, no tab may be closed.
  std::optional<ArchiveBatch> addBatch(const QVector<ArchivedTab> &tabs, const QDateTime &archivedAt,
                                       QString *error = nullptr);

  // Each returns false when the change could not be written. Unknown ids are
  // ignored; a batch without tabs disappears.
  bool removeTabs(const QSet<QUuid> &ids, QString *error = nullptr);
  bool removeBatch(const QUuid &id, QString *error = nullptr);
  // The next two also delete the damaged copies: what a copy holds cannot be
  // told apart, so it could keep what the user just deleted.
  bool removeContainer(int containerId, QString *error = nullptr);
  // Batches archived at or after `since`.
  bool removeSince(const QDateTime &since, QString *error = nullptr);
  // Deletes the whole archive, kept damaged copies included, in any state.
  bool clear(QString *error = nullptr);

  // Batches with only their matching tabs: every word of `query` is in the
  // title or the address, and the batch was archived in [from, to). An empty
  // query and invalid dates do not filter.
  QList<ArchiveBatch> search(const QString &query, const QDateTime &from = {}, const QDateTime &to = {}) const;

 private:
  void load();
  bool commit(const QList<ArchiveBatch> &batches, QString *error);
  // commit() for a removal: nothing is written when nothing was removed.
  bool commitRemoval(const QList<ArchiveBatch> &batches, QString *error);
  bool keepDamagedFile(const QByteArray &data);
  bool removeDamagedCopies(QString *error);

  QString path_;
  QString damagedPath_;
  State state_ = State::Ready;
  QList<ArchiveBatch> batches_;
};

}  // namespace dalinira::session
