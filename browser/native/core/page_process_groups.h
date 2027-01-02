#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QtGlobal>

#include <functional>
#include <memory>

namespace dalinira {

// Gives every Gecko page process its own cgroup inside a systemd scope that
// belongs to DaliNira, so that the memory of one page can be moved to swap
// (cgroup v2 memory.reclaim). DaliNira, the Gecko host and everything else they
// start live in <root>/app-dalinira-main.scope; a page process lives in
// <root>/app-dalinira-page<pid>.scope. Only the scope itself is a systemd unit.
// The groups are named like one because KDE's System Monitor looks only at
// groups named so, reads the application from the name and adds up the groups
// of one application. No dash before the number: in app-dalinira-page-1.scope
// it would read an application called "page".
//
// Threads: create, adopt and the destructor belong to the main thread; contains
// to any. reclaimChunk, movableBytes and forget belong to one worker thread.
// Removing a group waits for a reclaim still running in it, and the kernel holds
// a lock meanwhile that adopt needs too: so only the thread that reclaims
// removes page groups, between two chunks. adopt may run at the same time as
// any of them: the object holds no state that changes, the kernel settles the
// rest (a group removed meanwhile is Gone, or made again by adopt). The worker
// must have ended before destruction, which removes what is left.
class PageProcessGroups {
 public:
  // Opens an existing file and writes the text with one write(); 0 or an errno.
  using WriteFile = std::function<int(const QString &path, const QByteArray &text)>;

  // What create() needs from the system. Tests replace all of it.
  struct System {
    System();  // the real one
    QString cgroupMount;                  // /sys/fs/cgroup
    std::function<QByteArray()> cgroups;  // text of /proc/self/cgroup
    std::function<bool(const QString &unit, QString *error)> startScope;
    WriteFile write;
    int moveTimeoutMs = 500;
  };

  // Moves this process into a scope of its own. Call it after QApplication and
  // before the Gecko host starts. nullptr with a reason when any step fails;
  // DaliNira then runs as if it had never been called.
  static std::unique_ptr<PageProcessGroups> create(QString *reason);
  static std::unique_ptr<PageProcessGroups> create(const System &system, QString *reason);

  explicit PageProcessGroups(QString delegatedRoot, WriteFile write = {});
  // Removes the groups. What is still occupied goes with the scope, which
  // systemd removes once its last process is gone (also after a crash).
  ~PageProcessGroups();
  PageProcessGroups(const PageProcessGroups &) = delete;
  PageProcessGroups &operator=(const PageProcessGroups &) = delete;

  // Only a process that is in the main group can be adopted, and never DaliNira
  // itself, whose memory holds the password vault. Looks at this process's group
  // only and never removes one: after false an empty group may be left for
  // forget().
  bool adopt(qint64 pid);
  bool contains(qint64 pid) const;  // reads the group's cgroup.procs now
  // Removes the group if its process is gone. False when it is still there: the
  // process may be ending, try again later.
  bool forget(qint64 pid);

  // Anonymous memory of the group that is in RAM; -1 when it cannot be told.
  qint64 movableBytes(qint64 pid) const;

  enum class Chunk {
    Reclaimed,
    Exhausted,    // less than asked could be moved: enough for now
    Unsupported,  // the kernel refuses this kind of request
    Gone,         // the process is no longer in its group
  };
  // Blocks until the kernel is done. Touches anonymous memory only.
  Chunk reclaimChunk(qint64 pid, qint64 bytes);

 private:
  bool prepare(QString *reason);
  int moveAll(const QString &from, const QString &to) const;
  void removeEmptyPageGroups();
  QString mainGroup() const;
  QString pageGroup(qint64 pid) const;

  const QString root_;
  const WriteFile write_;
};

}  // namespace dalinira
