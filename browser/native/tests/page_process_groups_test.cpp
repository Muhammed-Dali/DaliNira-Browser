#include "core/page_process_groups.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTemporaryDir>

#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <thread>

using dalinira::PageProcessGroups;
using Chunk = PageProcessGroups::Chunk;

namespace {

constexpr qint64 kChunk = 32 * 1024 * 1024;
constexpr qint64 kHost = 4000;
constexpr qint64 kPage = 4242;

int failures = 0;

void check(const char *name, bool ok) {
  if (ok) return;
  ++failures;
  std::fprintf(stderr, "FAIL: %s\n", name);
}

QByteArray read(const QString &path) {
  QFile file(path);
  return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void put(const QString &path, const QByteArray &text) {
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(text) != text.size())
    check("test set-up: writing a file", false);
}

// A cgroup tree of plain files that follows the kernel's rules: a process is in
// one group, a group that controls children takes no process, only an empty
// group can be removed (its cgroup.procs exists only while it has processes).
class FakeTree {
 public:
  FakeTree() {
    QDir().mkpath(root());
    put(mount() + "/cgroup.controllers", "memory\n");
    putProcs(root(), {});
  }

  QString mount() const { return dir_.path(); }
  QString unit() const { return QStringLiteral("app-dalinira-%1.scope").arg(::getpid()); }
  QString root() const { return mount() + "/app.slice/" + unit(); }
  QString main() const { return root() + "/app-dalinira-main.scope"; }
  QString page(qint64 pid) const { return root() + QStringLiteral("/app-dalinira-page%1.scope").arg(pid); }

  QList<qint64> procs(const QString &group) const {
    QList<qint64> pids;
    const auto lines = read(group + "/cgroup.procs").split('\n');
    for (const QByteArray &line : lines)
      if (!line.isEmpty()) pids.append(line.toLongLong());
    return pids;
  }
  void putProcs(const QString &group, const QList<qint64> &pids) const {
    QByteArray text;
    for (const qint64 pid : pids) text += QByteArray::number(pid) + '\n';
    if (text.isEmpty()) QFile::remove(group + "/cgroup.procs");
    else put(group + "/cgroup.procs", text);
  }
  // The process ends.
  void end(const QString &group, qint64 pid) const {
    auto pids = procs(group);
    pids.removeAll(pid);
    putProcs(group, pids);
  }

  // An errno for a path forces that failure.
  std::function<int(const QString &path, const QByteArray &text)> fail;
  QList<QByteArray> reclaims;
  bool hasReclaim = true;
  bool controlling = false;

  int write(const QString &path, const QByteArray &text) {
    const std::lock_guard lock(mutex_);
    if (fail)
      if (const int error = fail(path, text)) return error;
    const QFileInfo file(path);
    const QString group = file.path();
    if (!QFileInfo(group).isDir()) return ENOENT;
    if (file.fileName() == "cgroup.subtree_control") {
      if (text == "+memory" && !procs(root()).isEmpty()) return EBUSY;
      controlling = text == "+memory";
      if (controlling && hasReclaim) put(main() + "/memory.reclaim", {});
      else QFile::remove(main() + "/memory.reclaim");
      return 0;
    }
    if (file.fileName() == "memory.reclaim") {
      reclaims.append(file.dir().dirName().toUtf8() + ": " + text);
      return 0;
    }
    if (file.fileName() != "cgroup.procs") return ENOENT;
    if (group == root() && controlling) return EBUSY;
    const qint64 pid = text.toLongLong();
    QStringList groups{root()};
    const auto names = QDir(root()).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &name : names) groups.append(root() + '/' + name);
    for (const QString &from : groups) {
      if (!procs(from).contains(pid)) continue;
      end(from, pid);
      putProcs(group, procs(group) << pid);
      return 0;
    }
    return ESRCH;
  }

  PageProcessGroups::WriteFile writer() {
    return [this](const QString &path, const QByteArray &text) { return write(path, text); };
  }

  // systemd that puts this process into the scope at once.
  PageProcessGroups::System system() {
    PageProcessGroups::System fake;
    fake.cgroupMount = mount();
    fake.write = writer();
    fake.moveTimeoutMs = 50;
    fake.startScope = [this](const QString &name, QString *) {
      startedUnit = name;
      putProcs(root(), {::getpid()});
      return true;
    };
    fake.cgroups = [this] { return "0::/app.slice/" + unit().toUtf8() + "\n"; };
    return fake;
  }
  QString startedUnit;

 private:
  QTemporaryDir dir_;
  std::mutex mutex_;
};

// A tree as create() leaves it, with a Gecko host and one page process.
struct Ready {
  FakeTree tree;
  std::unique_ptr<PageProcessGroups> groups;
  Ready() {
    QString reason;
    groups = PageProcessGroups::create(tree.system(), &reason);
    check("set-up: create", groups != nullptr);
    if (!groups) groups = std::make_unique<PageProcessGroups>(tree.root(), tree.writer());
    tree.putProcs(tree.main(), {::getpid(), kHost, kPage});
  }
};

void createCases() {
  FakeTree tree;
  QString reason;
  auto system = tree.system();
  // Late move, and a second process that was in the scope's own group.
  int asked = 0;
  system.cgroups = [&]() -> QByteArray {
    if (++asked < 3) return "0::/app.slice/app-konsole-1.scope\n";
    tree.putProcs(tree.root(), {::getpid(), kHost});
    return "0::/app.slice/" + tree.unit().toUtf8() + "\n";
  };
  // A process forked meanwhile makes the first attempt fail.
  int busy = 1;
  tree.fail = [&](const QString &, const QByteArray &text) { return text == "+memory" && busy-- > 0 ? EBUSY : 0; };
  auto groups = PageProcessGroups::create(system, &reason);
  check("create: succeeds", groups && reason.isEmpty());
  check("create: unit name", tree.startedUnit == QStringLiteral("app-dalinira-%1.scope").arg(::getpid()));
  check("create: every process in main", tree.procs(tree.main()) == QList<qint64>{::getpid(), kHost});
  check("create: root is empty and controls memory", tree.procs(tree.root()).isEmpty() && tree.controlling);
  groups.reset();
  check("create: undone at exit", !QFile::exists(tree.main()) && !tree.controlling &&
                                      tree.procs(tree.root()).contains(::getpid()));
}

// Each step that can fail: nullptr, a reason, quickly, and DaliNira left in a
// group that takes new processes (no controllers on the group it is in).
void failingStep(const char *name, const std::function<void(FakeTree &, PageProcessGroups::System &)> &breakIt) {
  FakeTree tree;
  auto system = tree.system();
  breakIt(tree, system);
  QString reason;
  QElapsedTimer timer;
  timer.start();
  const auto groups = PageProcessGroups::create(system, &reason);
  const QByteArray label = QByteArray("create fails: ") + name;
  check((label + ": nullptr").constData(), !groups);
  check((label + ": reason").constData(), !reason.isEmpty());
  check((label + ": in time").constData(), timer.elapsed() < 2000);
  check((label + ": nothing left controlling").constData(), !tree.controlling);
  const bool mainOccupied = tree.procs(tree.main()).contains(::getpid());
  check((label + ": no empty group").constData(), !QDir(tree.main()).exists() || mainOccupied);
  check((label + ": in at most one group").constData(),
        !(mainOccupied && tree.procs(tree.root()).contains(::getpid())));
}

void failOn(FakeTree &tree, const char *fileOrText, int error) {
  tree.fail = [=](const QString &path, const QByteArray &text) {
    return path.endsWith(QLatin1String(fileOrText)) || text == fileOrText ? error : 0;
  };
}

void createFailures() {
  using System = PageProcessGroups::System;
  failingStep("no cgroup v2", [](FakeTree &tree, System &system) {
    QFile::remove(tree.mount() + "/cgroup.controllers");
    system.startScope = [](const QString &, QString *) {
      check("no cgroup v2: systemd is not asked", false);
      return false;
    };
  });
  failingStep("systemd refuses, no D-Bus or time-out", [](FakeTree &, System &system) {
    system.startScope = [](const QString &, QString *error) {
      *error = QStringLiteral("refused");
      return false;
    };
  });
  failingStep("never moved", [](FakeTree &, System &system) {
    system.cgroups = [] { return QByteArray("0::/app.slice/app-konsole-1.scope\n"); };
  });
  failingStep("cgroup unreadable", [](FakeTree &, System &system) { system.cgroups = [] { return QByteArray(); }; });
  failingStep("main cannot be made: scope directory not visible", [](FakeTree &tree, System &system) {
    QDir(tree.root()).removeRecursively();
    system.startScope = [](const QString &, QString *) { return true; };
  });
  failingStep("main is not a group", [](FakeTree &tree, System &) { put(tree.main(), {}); });
  failingStep("move to main refused", [](FakeTree &tree, System &) { failOn(tree, "/app-dalinira-main.scope/cgroup.procs", EACCES); });
  failingStep("processes keep appearing in the root", [](FakeTree &tree, System &) {
    tree.fail = [&tree](const QString &path, const QByteArray &) {
      if (path.endsWith("/app-dalinira-main.scope/cgroup.procs")) tree.putProcs(tree.root(), {::getpid(), kHost});
      return path.endsWith("/app-dalinira-main.scope/cgroup.procs") ? ESRCH : 0;
    };
  });
  failingStep("subtree_control not writable", [](FakeTree &tree, System &) { failOn(tree, "+memory", EACCES); });
  failingStep("subtree_control stays busy", [](FakeTree &tree, System &) { failOn(tree, "+memory", EBUSY); });
  failingStep("no memory controller", [](FakeTree &tree, System &) { failOn(tree, "+memory", ENOENT); });
  failingStep("no memory.reclaim", [](FakeTree &tree, System &) { tree.hasReclaim = false; });

  // The clean-up may fail as well.
  FakeTree tree;
  failOn(tree, "/cgroup.subtree_control", EACCES);
  check("create fails: no reason wanted", !PageProcessGroups::create(tree.system(), nullptr));
}

void adoptCases() {
  Ready ready;
  FakeTree &tree = ready.tree;
  PageProcessGroups &groups = *ready.groups;

  check("not in its group before adopt", !groups.contains(kPage));
  check("adopt", groups.adopt(kPage));
  check("adopt: in the page's group", tree.procs(tree.page(kPage)) == QList<qint64>{kPage});
  check("adopt: no longer in main", tree.procs(tree.main()) == QList<qint64>{::getpid(), kHost});
  check("contains", groups.contains(kPage));
  check("contains: whole number", !groups.contains(424) && !groups.contains(42));
  check("adopt twice", groups.adopt(kPage) && tree.procs(tree.page(kPage)) == QList<qint64>{kPage});

  for (const qint64 pid : {qint64(0), qint64(1), qint64(-1), qint64(-kPage)}) {
    check("adopt: invalid PID", !groups.adopt(pid) && !QFile::exists(tree.page(pid)));
    check("contains: invalid PID", !groups.contains(pid));
    check("reclaim: invalid PID", groups.reclaimChunk(pid, kChunk) == Chunk::Gone);
    check("forget, movable: invalid PID", groups.forget(pid) && groups.movableBytes(pid) == -1);
  }
  check("adopt: never DaliNira itself",
        !groups.adopt(::getpid()) && !QFile::exists(tree.page(::getpid())) &&
            tree.procs(tree.main()).contains(::getpid()));
  const QString foreign = tree.root() + "/foreign";
  QDir().mkpath(foreign);
  tree.putProcs(foreign, {5000});
  check("adopt: a process outside main",
        !groups.adopt(5000) && !QFile::exists(tree.page(5000)) && tree.procs(foreign).contains(5000));

  check("forget: occupied group stays, and says so", !groups.forget(kPage) && groups.contains(kPage));
  tree.end(tree.page(kPage), kPage);
  check("dead process is not contained", !groups.contains(kPage));
  check("forget: empty group removed", groups.forget(kPage) && !QFile::exists(tree.page(kPage)));
  check("forget: nothing left to remove", groups.forget(kPage));

  // The number comes back for a new page process.
  QDir().mkpath(tree.page(kPage));
  tree.putProcs(tree.main(), {::getpid(), kHost, kPage});
  check("adopt: leftover empty group, same number",
        groups.adopt(kPage) && tree.procs(tree.page(kPage)) == QList<qint64>{kPage});
  tree.putProcs(tree.page(kPage), {6000});
  tree.putProcs(tree.main(), {::getpid(), kHost, kPage});
  check("adopt: leftover group occupied by another process",
        !groups.adopt(kPage) && tree.procs(tree.main()).contains(kPage) &&
            tree.procs(tree.page(kPage)) == QList<qint64>{6000});

  // Another page's empty group is the worker's business: the kernel may still
  // be reclaiming in it.
  tree.putProcs(tree.page(kPage), {});
  tree.putProcs(tree.main(), {::getpid(), kHost, 4300});
  check("adopt: other empty groups are left alone", groups.adopt(4300) && QFile::exists(tree.page(kPage)));
  check("forget: that group", groups.forget(kPage) && !QFile::exists(tree.page(kPage)));

  // Exit with one page process still running.
  QDir().mkpath(tree.page(4301));
  ready.groups.reset();
  check("exit: empty groups removed", !QFile::exists(tree.page(4301)) && !QFile::exists(tree.main()));
  check("exit: running process undisturbed", tree.procs(tree.page(4300)) == QList<qint64>{4300});
}

void adoptFailures() {
  Ready ready;
  FakeTree &tree = ready.tree;
  failOn(tree, "/cgroup.procs", EACCES);
  check("adopt fails: move refused", !ready.groups->adopt(kPage));
  check("adopt fails: still in main", tree.procs(tree.main()).contains(kPage));
  check("adopt fails: forget removes the empty group",
        ready.groups->forget(kPage) && !QFile::exists(tree.page(kPage)));
  failOn(tree, "/cgroup.procs", ESRCH);
  check("adopt fails: process just ended", !ready.groups->adopt(kPage));
  ready.groups->forget(kPage);
  // The worker removes the still empty group just before the process enters it.
  int removals = 0;
  int stopAfter = 1;
  tree.fail = [&](const QString &path, const QByteArray &) {
    if (path.startsWith(tree.page(kPage) + '/') && removals < stopAfter) {
      ++removals;
      QDir().rmdir(tree.page(kPage));
    }
    return 0;
  };
  check("adopt: group removed meanwhile, made again", ready.groups->adopt(kPage) && removals == 1);
  tree.end(tree.page(kPage), kPage);
  ready.groups->forget(kPage);
  tree.putProcs(tree.main(), {::getpid(), kHost, kPage});
  removals = 0;
  stopAfter = 1000;
  check("adopt: group removed again and again, given up",
        !ready.groups->adopt(kPage) && removals < 10 && tree.procs(tree.main()).contains(kPage));
  tree.fail = {};
  put(tree.page(kPage), {});
  check("adopt fails: group cannot be made",
        !ready.groups->adopt(kPage) && tree.procs(tree.main()).contains(kPage));
  QFile::remove(tree.page(kPage));
  check("adopt works again", ready.groups->adopt(kPage));

  PageProcessGroups missing(tree.mount() + "/missing");
  check("adopt fails: no such root", !missing.adopt(kPage));
}

void reclaimCases() {
  Ready ready;
  FakeTree &tree = ready.tree;
  PageProcessGroups &groups = *ready.groups;

  check("reclaim: not adopted", groups.reclaimChunk(kPage, kChunk) == Chunk::Gone && tree.reclaims.isEmpty());
  groups.adopt(kPage);
  check("reclaim", groups.reclaimChunk(kPage, kChunk) == Chunk::Reclaimed);
  check("reclaim: exact request", tree.reclaims == QList<QByteArray>{"app-dalinira-page4242.scope: 33554432 swappiness=max"});
  check("reclaim: nothing asked", groups.reclaimChunk(kPage, 0) == Chunk::Exhausted &&
                                      groups.reclaimChunk(kPage, -1) == Chunk::Exhausted && tree.reclaims.size() == 1);

  const struct {
    const char *name;
    int error;
    Chunk expected;
  } errors[] = {
      {"reclaim: EAGAIN", EAGAIN, Chunk::Exhausted},   {"reclaim: EINTR", EINTR, Chunk::Exhausted},
      {"reclaim: ENOMEM", ENOMEM, Chunk::Exhausted},   {"reclaim: EINVAL", EINVAL, Chunk::Unsupported},
      {"reclaim: EACCES", EACCES, Chunk::Unsupported}, {"reclaim: ENOENT", ENOENT, Chunk::Gone},
      {"reclaim: ENODEV", ENODEV, Chunk::Gone},        {"reclaim: ESRCH", ESRCH, Chunk::Gone},
  };
  for (const auto &row : errors) {
    int writes = 0;
    tree.fail = [&](const QString &, const QByteArray &) {
      ++writes;
      return row.error;
    };
    check(row.name, groups.reclaimChunk(kPage, kChunk) == row.expected);
    check("reclaim: never repeated in another form", writes == 1);
  }
  tree.fail = {};

  tree.reclaims.clear();
  tree.putProcs(tree.page(kPage), {6000});
  check("reclaim: other process in the group",
        groups.reclaimChunk(kPage, kChunk) == Chunk::Gone && tree.reclaims.isEmpty());
}

void movableCases() {
  Ready ready;
  const QString stat = ready.tree.page(kPage) + "/memory.stat";
  ready.groups->adopt(kPage);
  check("movable: unreadable", ready.groups->movableBytes(kPage) == -1);
  put(stat, "anon 900\nfile 500\nworkingset_refault_anon 7\ninactive_anon 4096\nactive_anon 8192\nunevictable 70\n");
  check("movable: both anonymous lists", ready.groups->movableBytes(kPage) == 12288);
  put(stat, "inactive_anon 0\nactive_anon 0\n");
  check("movable: nothing", ready.groups->movableBytes(kPage) == 0);
  put(stat, "file 500\n");
  check("movable: not told", ready.groups->movableBytes(kPage) == -1);
}

// KDE's System Monitor (libksysguard, cgroup.cpp): the application a group
// belongs to. Only groups named .scope, .service or .slice are looked at.
QString kdeApplication(const QString &group) {
  static const QRegularExpression rule(QStringLiteral(
      "(apps|app|flatpak|dbus)-(?:[^-]*-)?([^-]+(?=-.*\\.scope)|[^@]+(?=(?:@.*)?\\.service|.slice))"));
  return rule.match(group.section('/', -1)).captured(2);
}

void systemMonitorNames() {
  check("names: KDE's rule", kdeApplication("app-org.kde.konsole-12.scope") == "org.kde.konsole" &&
                                 kdeApplication("app-dalinira-page-123.scope") == "page" && kdeApplication("main").isEmpty());
  Ready ready;
  FakeTree &tree = ready.tree;
  check("names: adopt", ready.groups->adopt(kPage) && ready.groups->adopt(kHost));
  // What is really there, not what the helpers of this test expect.
  const auto groups = QDir(tree.root()).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
  check("names: main and two pages", groups.size() == 3);
  for (const QString &group : groups)
    check("names: each belongs to DaliNira", group.endsWith(".scope") && kdeApplication(group) == "dalinira");
  check("names: so does the scope itself", kdeApplication(tree.root()) == "dalinira");

  // Empty page groups go; the main group is none of them, even when empty.
  tree.end(tree.page(kPage), kPage);
  tree.end(tree.page(kHost), kHost);
  check("names: forget leaves main", ready.groups->forget(kPage) && ready.groups->forget(kHost) &&
                                         QDir(tree.root()).entryList(QDir::Dirs | QDir::NoDotAndDotDot) ==
                                             QStringList{"app-dalinira-main.scope"});
}

// The real writer, on plain files.
void defaultWriter() {
  QTemporaryDir dir;
  const QString page = dir.path() + "/app-dalinira-page4242.scope";
  QDir().mkpath(page);
  put(page + "/cgroup.procs", "4242\n");
  PageProcessGroups groups(dir.path());
  check("real writer: never creates a file",
        groups.reclaimChunk(kPage, kChunk) == Chunk::Gone && !QFile::exists(page + "/memory.reclaim"));
  put(page + "/memory.reclaim", {});
  check("real writer: reclaim", groups.reclaimChunk(kPage, kChunk) == Chunk::Reclaimed);
  check("real writer: exact text", read(page + "/memory.reclaim") == "33554432 swappiness=max");
  put(page + "/cgroup.procs", "42420\n");
  put(page + "/memory.reclaim", {});
  check("real writer: process gone, nothing written",
        groups.reclaimChunk(kPage, kChunk) == Chunk::Gone && read(page + "/memory.reclaim").isEmpty());
}

// The kernel is busy with a chunk on the worker thread: the main thread goes on.
void workerThread() {
  using namespace std::chrono_literals;
  FakeTree tree;
  std::promise<void> started, release;
  const auto released = release.get_future().share();
  auto system = tree.system();
  system.write = [&](const QString &path, const QByteArray &text) {
    if (path.endsWith("/memory.reclaim")) {
      started.set_value();
      return released.wait_for(10s) == std::future_status::ready ? 0 : ETIMEDOUT;
    }
    return tree.write(path, text);
  };
  const auto groups = PageProcessGroups::create(system, nullptr);
  check("worker: create", groups != nullptr);
  if (!groups) return;
  tree.putProcs(tree.main(), {::getpid(), kPage, 4300});
  check("worker: adopt", groups->adopt(kPage));
  Chunk result = Chunk::Gone;
  std::thread worker([&] { result = groups->reclaimChunk(kPage, kChunk); });
  const bool running = started.get_future().wait_for(10s) == std::future_status::ready;
  QElapsedTimer timer;
  timer.start();
  const bool adopted = groups->adopt(4300);
  const bool quick = timer.elapsed() < 5000;
  release.set_value();
  worker.join();
  check("worker: chunk was running", running);
  check("worker: main thread not held up", adopted && quick && groups->contains(4300));
  check("worker: chunk finished", result == Chunk::Reclaimed);
}

}  // namespace

int main() {
  createCases();
  createFailures();
  adoptCases();
  adoptFailures();
  reclaimCases();
  movableCases();
  systemMonitorNames();
  defaultWriter();
  workerThread();
  if (failures) std::fprintf(stderr, "%d check(s) failed\n", failures);
  return failures ? 1 : 0;
}
