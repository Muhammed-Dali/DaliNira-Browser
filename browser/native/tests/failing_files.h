#pragma once
// File errors for tests. Permissions do not stop root, and CI containers run
// the tests as root; what is here does.
#include <sys/resource.h>

#include <QDir>
#include <QFile>
#include <QString>

#include <csignal>

namespace dalinira::test {

template <auto Resource>
class ScopedLimit final {
 public:
  ScopedLimit() {
    // Without this the first refused write ends the process.
    if constexpr (Resource == RLIMIT_FSIZE) std::signal(SIGXFSZ, SIG_IGN);
    rlimit none{};
    applied_ = ::getrlimit(Resource, &before_) == 0;
    none.rlim_max = before_.rlim_max;
    applied_ = applied_ && ::setrlimit(Resource, &none) == 0;
  }
  ~ScopedLimit() {
    if (applied_) ::setrlimit(Resource, &before_);
  }
  ScopedLimit(const ScopedLimit &) = delete;
  ScopedLimit &operator=(const ScopedLimit &) = delete;
  bool applied() const { return applied_; }

 private:
  rlimit before_{};
  bool applied_ = false;
};

// While it lives, nothing can be written to a file (as on a full disk).
using ScopedFailingWrites = ScopedLimit<RLIMIT_FSIZE>;
// While it lives, no file can be opened.
using ScopedFailingOpens = ScopedLimit<RLIMIT_NOFILE>;

// While it lives, this one file cannot be replaced: a folder is in its place.
// The file is back afterwards; other files can be written all the time.
class ScopedBlockedFile final {
 public:
  explicit ScopedBlockedFile(const QString &path) : path_(path), aside_(path + QStringLiteral(".aside")) {
    applied_ = QFile::rename(path_, aside_) && QDir().mkdir(path_);
  }
  ~ScopedBlockedFile() {
    QDir().rmdir(path_);
    QFile::rename(aside_, path_);
  }
  ScopedBlockedFile(const ScopedBlockedFile &) = delete;
  ScopedBlockedFile &operator=(const ScopedBlockedFile &) = delete;
  bool applied() const { return applied_; }

 private:
  QString path_;
  QString aside_;
  bool applied_ = false;
};

}  // namespace dalinira::test
