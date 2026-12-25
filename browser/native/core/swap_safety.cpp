#include "core/swap_safety.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <limits>
#include <utility>

namespace dalinira {

SwapSafety evaluateSwap(const QByteArray &procSwaps,
                        const std::function<QByteArray(const QString &device)> &backingDev) {
  // Names with blanks are octal-escaped ("\040"), so splitting on whitespace is
  // safe; a zram device name never carries an escape.
  static const QRegularExpression zramPath(QStringLiteral("\\A/dev/zram[0-9]+\\z"));

  QStringList zramDevices;
  qint64 zramSize = 0;
  qint64 zramUsed = 0;
  int lowestZram = std::numeric_limits<int>::max();
  int highestDisk = std::numeric_limits<int>::min();
  bool hasSwap = false;
  bool hasDisk = false;
  bool unknownDisk = false;

  const QList<QByteArray> lines = procSwaps.split('\n');
  for (qsizetype i = 0; i < lines.size(); ++i) {
    const QByteArray line = lines.at(i).simplified();
    if (line.isEmpty() || (i == 0 && line.startsWith("Filename "))) continue;
    hasSwap = true;

    const QList<QByteArray> fields = line.split(' ');
    bool sizeOk = false;
    bool usedOk = false;
    bool priorityOk = false;
    const qint64 size = fields.value(2).toLongLong(&sizeOk);
    const qint64 used = fields.value(3).toLongLong(&usedOk);
    const int priority = fields.value(4).toInt(&priorityOk);
    if (fields.size() != 5 || !sizeOk || !usedOk || !priorityOk || size <= 0 || used < 0) {
      hasDisk = unknownDisk = true;
      continue;
    }

    const QString device = QString::fromLocal8Bit(fields.at(0));
    if (fields.at(1) == "partition" && zramPath.match(device).hasMatch()) {
      zramDevices.append(device);
      zramSize += size;
      zramUsed += used;
      lowestZram = std::min(lowestZram, priority);
    } else {
      hasDisk = true;
      highestDisk = std::max(highestDisk, priority);
    }
  }

  if (!hasSwap) return SwapSafety::NoSwap;
  if (zramDevices.isEmpty()) return SwapSafety::NoZram;
  if (hasDisk && (unknownDisk || lowestZram <= highestDisk)) return SwapSafety::DiskPreferred;
  for (const QString &device : std::as_const(zramDevices)) {
    const QByteArray backing = backingDev(device).trimmed();
    if (!backing.isEmpty() && backing != "none") return SwapSafety::ZramWriteback;
  }
  if (zramUsed >= zramSize - zramUsed) return SwapSafety::ZramTooFull;
  return SwapSafety::Safe;
}

SwapSafety currentSwapSafety() {
  QFile swaps(QStringLiteral("/proc/swaps"));
  if (!swaps.open(QIODevice::ReadOnly)) return SwapSafety::NoSwap;
  const QByteArray table = swaps.readAll();
  if (swaps.error() != QFileDevice::NoError) return SwapSafety::NoSwap;
  return evaluateSwap(table, [](const QString &device) -> QByteArray {
    QFile file(QStringLiteral("/sys/block/%1/backing_dev").arg(QFileInfo(device).fileName()));
    // No such file: the kernel has no zram writeback. A file that is there but
    // cannot be read, or reads as empty, must not pass for "none".
    if (!file.exists()) return {};
    if (!file.open(QIODevice::ReadOnly)) return QByteArrayLiteral("unreadable");
    const QByteArray backing = file.readAll();
    if (file.error() != QFileDevice::NoError || backing.trimmed().isEmpty())
      return QByteArrayLiteral("unreadable");
    return backing;
  });
}

}  // namespace dalinira
