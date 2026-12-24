#include "tor/tor_directory_cache.h"

#include <QByteArray>
#include <QFile>
#include <QMap>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace dalinira::tor {

namespace {

constexpr qint64 kMaxFileBytes = 48 * 1024 * 1024;
constexpr const char *kListFiles[] = {"cached-certs", "cached-microdesc-consensus", "cached-microdescs",
                                      "cached-microdescs.new"};

QMap<QString, QByteArray> &lists() {
  static QMap<QString, QByteArray> kept;
  return kept;
}

QByteArray readOwnedFile(const QString &path) {
  const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) return {};
  QByteArray data;
  struct stat st {};
  QFile file;
  if (::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == ::getuid() && st.st_nlink == 1 &&
      st.st_size > 0 && st.st_size <= kMaxFileBytes && file.open(fd, QIODevice::ReadOnly)) {
    data = file.read(kMaxFileBytes);
    file.close();
  }
  ::close(fd);
  return data;
}

}  // namespace

void TorDirectoryCache::remember(const QString &dataDirectory) {
  QMap<QString, QByteArray> found;
  for (const char *name : kListFiles) {
    const QByteArray data = readOwnedFile(dataDirectory + QLatin1Char('/') + QLatin1String(name));
    if (!data.isEmpty()) found.insert(QLatin1String(name), qCompress(data, 1));
  }
  // A start that ended before any list arrived keeps the earlier ones.
  if (found.contains(QStringLiteral("cached-microdesc-consensus"))) lists() = found;
}

void TorDirectoryCache::restore(const QString &dataDirectory) {
  if (lists().isEmpty()) return;
  const QByteArray directory = QFile::encodeName(dataDirectory);
  struct stat st {};
  if (::mkdir(directory.constData(), 0700) != 0 &&
      (::lstat(directory.constData(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != ::getuid()))
    return;
  for (auto it = lists().cbegin(); it != lists().cend(); ++it) {
    const QByteArray path = directory + '/' + QFile::encodeName(it.key());
    const int fd = ::open(path.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) continue;
    const QByteArray data = qUncompress(it.value());
    QFile file;
    const bool written = file.open(fd, QIODevice::WriteOnly) && file.write(data) == data.size() && file.flush();
    file.close();
    ::close(fd);
    if (!written) ::unlink(path.constData());
  }
}

qint64 TorDirectoryCache::size() {
  qint64 total = 0;
  for (const QByteArray &data : std::as_const(lists())) total += data.size();
  return total;
}

void TorDirectoryCache::clear() { lists().clear(); }

}  // namespace dalinira::tor
