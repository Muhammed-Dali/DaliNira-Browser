#include "session/tab_archive_store.h"

#include "core/security_utils.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#include <fcntl.h>
#include <unistd.h>

namespace dalinira::session {
namespace {

constexpr int kVersion = 1;

void setError(QString *error, const QString &text) {
  if (error) *error = text;
}

QString systemError(int code) { return QString::fromLocal8Bit(std::strerror(code)); }

// Writes `data` to the open descriptor, flushes it to the disk and closes it.
bool writeAndClose(int fd, const QByteArray &data, QString *error) {
  qsizetype written = 0;
  int failure = 0;
  while (written < data.size() && failure == 0) {
    const ssize_t count = ::write(fd, data.constData() + written, static_cast<size_t>(data.size() - written));
    if (count >= 0) written += count;
    else if (errno != EINTR) failure = errno;
  }
  if (failure == 0 && ::fsync(fd) != 0) failure = errno;
  if (::close(fd) != 0 && failure == 0) failure = errno;
  if (failure != 0) setError(error, QStringLiteral("Cannot write the tab archive: %1").arg(systemError(failure)));
  return failure == 0;
}

// A renamed or removed name is durable only once its folder is flushed too.
bool syncFolder(const QString &folder) {
  const int fd = ::open(QFile::encodeName(folder).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0) return false;
  const bool synced = ::fsync(fd) == 0;
  ::close(fd);
  return synced;
}

// Deletes the archive folder's files matching `pattern`.
bool removeFiles(const QString &folderPath, const QString &pattern) {
  const QDir folder(folderPath);
  if (!folder.exists()) return true;
  const QStringList names = folder.entryList({pattern}, QDir::Files | QDir::Hidden | QDir::System);
  bool removed = true;
  for (const QString &name : names) removed = QFile::remove(folder.filePath(name)) && removed;
  return names.isEmpty() || (removed && syncFolder(folderPath));
}

QByteArray toJson(const QList<ArchiveBatch> &batches) {
  QJsonArray batchArray;
  for (const ArchiveBatch &batch : batches) {
    QJsonArray tabArray;
    for (const ArchivedTab &tab : batch.tabs) {
      QJsonObject entry{{QStringLiteral("id"), tab.id.toString()},
                        {QStringLiteral("url"), tab.url.toString(QUrl::FullyEncoded)},
                        {QStringLiteral("title"), tab.title}};
      if (tab.lastUsedAt.isValid())
        entry.insert(QStringLiteral("lastUsedAt"), tab.lastUsedAt.toUTC().toString(Qt::ISODateWithMs));
      if (tab.containerId > 0) entry.insert(QStringLiteral("containerId"), tab.containerId);
      if (!tab.workspaceId.isNull()) entry.insert(QStringLiteral("workspaceId"), tab.workspaceId.toString());
      tabArray.append(entry);
    }
    batchArray.append(QJsonObject{{QStringLiteral("id"), batch.id.toString()},
                                  {QStringLiteral("archivedAt"), batch.archivedAt.toUTC().toString(Qt::ISODateWithMs)},
                                  {QStringLiteral("tabs"), tabArray}});
  }
  return QJsonDocument(QJsonObject{{QStringLiteral("version"), kVersion}, {QStringLiteral("batches"), batchArray}})
      .toJson(QJsonDocument::Compact);
}

QDateTime readDate(const QJsonValue &value) {
  return QDateTime::fromString(value.toString(), Qt::ISODateWithMs).toUTC();
}

std::optional<ArchivedTab> readTab(const QJsonObject &entry) {
  ArchivedTab tab;
  tab.id = QUuid::fromString(entry.value(QStringLiteral("id")).toString());
  tab.url = QUrl(entry.value(QStringLiteral("url")).toString());
  if (tab.id.isNull() || !TabArchiveStore::canStore(tab.url)) return std::nullopt;
  tab.title = entry.value(QStringLiteral("title")).toString();
  tab.lastUsedAt = readDate(entry.value(QStringLiteral("lastUsedAt")));
  // The session file's rule: an integer 1..65535, anything else is none.
  const double container = entry.value(QStringLiteral("containerId")).toDouble(0);
  if (container >= 1 && container <= 65535 && container == static_cast<double>(static_cast<int>(container)))
    tab.containerId = static_cast<int>(container);
  tab.workspaceId = QUuid::fromString(entry.value(QStringLiteral("workspaceId")).toString());
  return tab;
}

// The sound batches of the array; `damaged` is set when anything was left out.
QList<ArchiveBatch> readBatches(const QJsonArray &array, bool *damaged) {
  QList<ArchiveBatch> batches;
  for (const QJsonValue &value : array) {
    const QJsonObject entry = value.toObject();
    ArchiveBatch batch;
    batch.id = QUuid::fromString(entry.value(QStringLiteral("id")).toString());
    batch.archivedAt = readDate(entry.value(QStringLiteral("archivedAt")));
    for (const QJsonValue &tabValue : entry.value(QStringLiteral("tabs")).toArray()) {
      if (auto tab = readTab(tabValue.toObject())) batch.tabs.append(*tab);
      else *damaged = true;
    }
    if (batch.id.isNull() || !batch.archivedAt.isValid() || batch.tabs.isEmpty()) {
      *damaged = true;
      continue;
    }
    batches.append(batch);
  }
  return batches;
}

void sortNewestFirst(QList<ArchiveBatch> &batches) {
  std::stable_sort(batches.begin(), batches.end(), [](const ArchiveBatch &left, const ArchiveBatch &right) {
    return left.archivedAt > right.archivedAt;
  });
}

// The batches without the tabs `drop` matches; emptied batches go as well.
template <typename Predicate>
QList<ArchiveBatch> withoutTabs(QList<ArchiveBatch> batches, Predicate drop) {
  for (ArchiveBatch &batch : batches) batch.tabs.removeIf(drop);
  batches.removeIf([](const ArchiveBatch &batch) { return batch.tabs.isEmpty(); });
  return batches;
}

// Case-insensitive in every interface language: Turkish dotted and dotless i
// match each other, whichever keyboard typed the query.
QString foldForSearch(QString text) {
  text.replace(QChar(0x0130), QLatin1Char('i'));
  text.replace(QChar(0x0131), QLatin1Char('i'));
  return text.toCaseFolded();
}

}  // namespace

TabArchiveStore::TabArchiveStore(const QString &profileDirectory)
    : path_(profileDirectory + QStringLiteral("/archive/tabs.archive.json")) {
  load();
}

void TabArchiveStore::load() {
  const QFileInfo info(path_);
  if (!info.exists() && !info.isSymLink()) return;
  QFile file(path_);
  if (info.isSymLink() || !info.isFile() || !file.open(QIODevice::ReadOnly)) {
    state_ = State::Unavailable;
    return;
  }
  const QByteArray data = file.readAll();
  if (file.error() != QFileDevice::NoError) {
    state_ = State::Unavailable;
    return;
  }
  file.close();

  const QJsonObject root = QJsonDocument::fromJson(data).object();
  const double version = root.value(QStringLiteral("version")).toDouble(0);
  if (version > kVersion) {
    state_ = State::NewerVersion;
    return;
  }
  const QJsonValue stored = root.value(QStringLiteral("batches"));
  bool damaged = version != kVersion || !stored.isArray();
  if (!damaged) batches_ = readBatches(stored.toArray(), &damaged);
  sortNewestFirst(batches_);
  if (damaged && !keepDamagedFile(data)) state_ = State::Unavailable;
}

// Copies the damaged file beside the archive, then writes the sound entries
// in its place. When either fails, the damaged file stays where it is.
bool TabArchiveStore::keepDamagedFile(const QByteArray &data) {
  const QString base = QFileInfo(path_).absolutePath() + QStringLiteral("/tabs.archive.damaged-") +
                       QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss"));
  QString copy = base + QStringLiteral(".json");
  int fd = -1;
  for (int attempt = 2; attempt < 1000; ++attempt) {
    fd = ::open(QFile::encodeName(copy).constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd >= 0 || errno != EEXIST) break;
    copy = base + QStringLiteral("-%1.json").arg(attempt);
  }
  if (fd < 0) return false;
  if (!writeAndClose(fd, data, nullptr) || !commit(batches_, nullptr)) {
    QFile::remove(copy);
    return false;
  }
  damagedPath_ = copy;
  return true;
}

bool TabArchiveStore::commit(const QList<ArchiveBatch> &batches, QString *error) {
  if (state_ != State::Ready) {
    setError(error, QStringLiteral("The tab archive is not available"));
    return false;
  }
  const QString folder = QFileInfo(path_).absolutePath();
  if (!QFileInfo::exists(folder)) {
    if (!QDir().mkpath(folder)) {
      setError(error, QStringLiteral("Cannot create the tab archive folder"));
      return false;
    }
    QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
  }
  const QByteArray data = toJson(batches);
  const QByteArray target = QFile::encodeName(path_);
  QByteArray temporary = target + ".XXXXXX";  // created readable by the user only
  const int fd = ::mkostemp(temporary.data(), O_CLOEXEC);
  if (fd < 0) {
    setError(error, QStringLiteral("Cannot create the tab archive file: %1").arg(systemError(errno)));
    return false;
  }
  if (!writeAndClose(fd, data, error)) {
    ::unlink(temporary.constData());
    return false;
  }
  if (::rename(temporary.constData(), target.constData()) != 0) {
    setError(error, QStringLiteral("Cannot replace the tab archive file: %1").arg(systemError(errno)));
    ::unlink(temporary.constData());
    return false;
  }
  // Tabs are closed on this answer: read back what is there now.
  QFile written(path_);
  if (!syncFolder(folder) || !written.open(QIODevice::ReadOnly) || written.readAll() != data) {
    setError(error, QStringLiteral("Cannot confirm the tab archive file"));
    return false;
  }
  batches_ = batches;
  if (changed) changed();
  return true;
}

bool TabArchiveStore::commitRemoval(const QList<ArchiveBatch> &batches, QString *error) {
  return (state_ == State::Ready && batches == batches_) || commit(batches, error);
}

bool TabArchiveStore::hasDamagedCopies() const {
  return !QDir(QFileInfo(path_).absolutePath())
              .entryList({QStringLiteral("tabs.archive.damaged-*")}, QDir::Files | QDir::Hidden)
              .isEmpty();
}

bool TabArchiveStore::removeDamagedCopies(QString *error) {
  if (!removeFiles(QFileInfo(path_).absolutePath(), QStringLiteral("tabs.archive.damaged-*"))) {
    setError(error, QStringLiteral("Cannot delete the damaged tab archive copies"));
    return false;
  }
  damagedPath_.clear();
  return true;
}

bool TabArchiveStore::canStore(const QUrl &url) {
  const QString scheme = url.scheme().toLower();
  const bool web = scheme == QLatin1String("http") || scheme == QLatin1String("https");
  return url.isValid() && web && !url.host().isEmpty() &&
         BrowserSecurity::sanitizeUrlForPersistence(url).toString(QUrl::FullyEncoded) == url.toString(QUrl::FullyEncoded);
}

int TabArchiveStore::tabCount() const {
  int count = 0;
  for (const ArchiveBatch &batch : batches_) count += static_cast<int>(batch.tabs.size());
  return count;
}

int TabArchiveStore::tabCountInContainer(int containerId) const {
  int count = 0;
  for (const ArchiveBatch &batch : batches_)
    count += static_cast<int>(std::count_if(batch.tabs.cbegin(), batch.tabs.cend(), [containerId](const ArchivedTab &tab) {
      return tab.containerId == containerId;
    }));
  return count;
}

std::optional<ArchiveBatch> TabArchiveStore::addBatch(const QVector<ArchivedTab> &tabs, const QDateTime &archivedAt,
                                                      QString *error) {
  ArchiveBatch batch{QUuid::createUuid(), archivedAt.toUTC(), {}};
  for (const ArchivedTab &tab : tabs)
    if (!tab.id.isNull() && canStore(tab.url)) batch.tabs.append(tab);
  if (batch.tabs.isEmpty() || !batch.archivedAt.isValid()) {
    setError(error, QStringLiteral("There is no tab to archive"));
    return std::nullopt;
  }
  QList<ArchiveBatch> next = batches_;
  next.prepend(batch);
  sortNewestFirst(next);
  if (!commit(next, error)) return std::nullopt;
  return batch;
}

bool TabArchiveStore::removeTabs(const QSet<QUuid> &ids, QString *error) {
  return commitRemoval(withoutTabs(batches_, [&ids](const ArchivedTab &tab) { return ids.contains(tab.id); }), error);
}

bool TabArchiveStore::removeBatch(const QUuid &id, QString *error) {
  QList<ArchiveBatch> next = batches_;
  next.removeIf([&id](const ArchiveBatch &batch) { return batch.id == id; });
  return commitRemoval(next, error);
}

bool TabArchiveStore::removeContainer(int containerId, QString *error) {
  if (containerId <= 0) return true;
  const auto inContainer = [containerId](const ArchivedTab &tab) { return tab.containerId == containerId; };
  return commitRemoval(withoutTabs(batches_, inContainer), error) && removeDamagedCopies(error);
}

bool TabArchiveStore::removeSince(const QDateTime &since, QString *error) {
  if (!since.isValid()) {
    setError(error, QStringLiteral("The start date is not valid"));
    return false;
  }
  QList<ArchiveBatch> next = batches_;
  next.removeIf([&since](const ArchiveBatch &batch) { return batch.archivedAt >= since; });
  return commitRemoval(next, error) && removeDamagedCopies(error);
}

bool TabArchiveStore::clear(QString *error) {
  // The archive, its kept damaged copies and any interrupted write.
  const bool removed = removeFiles(QFileInfo(path_).absolutePath(), QStringLiteral("tabs.archive.*"));
  const QFileInfo left(path_);
  if (!removed || left.exists() || left.isSymLink()) {
    setError(error, QStringLiteral("Cannot delete the tab archive"));
    return false;
  }
  batches_.clear();
  damagedPath_.clear();
  state_ = State::Ready;
  if (changed) changed();
  return true;
}

QList<ArchiveBatch> TabArchiveStore::search(const QString &query, const QDateTime &from, const QDateTime &to) const {
  const QStringList words = foldForSearch(query).simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
  QList<ArchiveBatch> found = batches_;
  found.removeIf([&](const ArchiveBatch &batch) {
    return (from.isValid() && batch.archivedAt < from) || (to.isValid() && batch.archivedAt >= to);
  });
  return withoutTabs(std::move(found), [&words](const ArchivedTab &tab) {
    // The address as shown and as copied, and the host as the user would type it
    // (an international name is only searched here, never displayed).
    const QString host = QUrl::fromAce(tab.url.host(QUrl::FullyEncoded).toUtf8(), QUrl::IgnoreIDNWhitelist);
    const QString text = foldForSearch(QStringList{tab.title, tab.url.toDisplayString(),
                                                   tab.url.toString(QUrl::FullyEncoded), host}
                                           .join(QLatin1Char('\n')));
    return !std::all_of(words.cbegin(), words.cend(), [&text](const QString &word) { return text.contains(word); });
  });
}

}  // namespace dalinira::session
