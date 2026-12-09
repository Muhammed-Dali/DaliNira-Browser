#pragma once

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QList>
#include <QString>
#include <QtGlobal>

namespace dalinira {

/**
 * @brief Memory used by DaliNira: this process and all of its descendants
 * (the Gecko engine, its content, extension, media and network processes).
 *
 * Linux only. Each process counts its proportional set size (smaps_rollup
 * "Pss"), so pages shared between processes are not counted twice; the total
 * matches what system monitors report for the application. A process whose
 * smaps_rollup cannot be read falls back to its resident size (status
 * "VmRSS"). Processes that vanish while being read are skipped.
 */
struct ProcessTreeMemory {
  qint64 totalKb = 0;      ///< Everything below (and including) the root
  qint64 interfaceKb = 0;  ///< The root process alone (DaliNira's window and settings)
  int processCount = 0;
  bool valid = false;      ///< false when the root could not be read at all

  qint64 enginesKb() const { return totalKb - interfaceKb; }

  /// Reads the tree rooted at @p rootPid from @p procRoot ("/proc" in production).
  static ProcessTreeMemory sample(qint64 rootPid, const QString &procRoot = QStringLiteral("/proc")) {
    ProcessTreeMemory result;
    QHash<qint64, QList<qint64>> children;
    const QStringList entries = QDir(procRoot).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &entry : entries) {
      bool ok = false;
      const qint64 pid = entry.toLongLong(&ok);
      if (!ok) continue;
      const qint64 parent = parentPid(procRoot, pid);
      if (parent > 0) children[parent].append(pid);
    }

    QList<qint64> pending{rootPid};
    QList<qint64> visited;
    while (!pending.isEmpty()) {
      const qint64 pid = pending.takeLast();
      if (visited.contains(pid)) continue;  // defensive: /proc never loops, a fake tree might
      visited.append(pid);
      const qint64 kb = processKb(procRoot, pid);
      if (kb < 0) {
        if (pid == rootPid) return {};
        continue;
      }
      if (pid == rootPid) result.interfaceKb = kb;
      result.totalKb += kb;
      ++result.processCount;
      pending.append(children.value(pid));
    }
    result.valid = true;
    return result;
  }

 private:
  static QByteArray readSmall(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return file.read(64 * 1024);
  }

  // Field 4 of /proc/<pid>/stat; the command name (field 2) may hold spaces
  // and parentheses, so parse from the last ')'.
  static qint64 parentPid(const QString &procRoot, qint64 pid) {
    const QByteArray stat = readSmall(QStringLiteral("%1/%2/stat").arg(procRoot).arg(pid));
    const int close = stat.lastIndexOf(')');
    if (close < 0) return -1;
    const QList<QByteArray> fields = stat.mid(close + 2).split(' ');
    if (fields.size() < 2) return -1;
    bool ok = false;
    const qint64 parent = fields.at(1).toLongLong(&ok);
    return ok ? parent : -1;
  }

  // "<key>:   <n> kB" from a /proc key-value file, or -1.
  static qint64 fieldKb(const QByteArray &text, const QByteArray &key) {
    for (const QByteArray &line : text.split('\n')) {
      if (!line.startsWith(key + ':')) continue;
      const QList<QByteArray> parts = line.mid(key.size() + 1).simplified().split(' ');
      bool ok = false;
      const qint64 value = parts.value(0).toLongLong(&ok);
      return ok ? value : -1;
    }
    return -1;
  }

  static qint64 processKb(const QString &procRoot, qint64 pid) {
    const QString base = QStringLiteral("%1/%2/").arg(procRoot).arg(pid);
    const qint64 pss = fieldKb(readSmall(base + QStringLiteral("smaps_rollup")), "Pss");
    if (pss >= 0) return pss;
    return fieldKb(readSmall(base + QStringLiteral("status")), "VmRSS");
  }
};

}  // namespace dalinira
