#include "core/swap_safety.h"

#include <QByteArray>
#include <QString>

#include <cstdio>

using dalinira::evaluateSwap;
using dalinira::SwapSafety;

namespace {

int failures = 0;

QByteArray table(const QByteArray &rows) {
  return "Filename\t\t\t\tType\t\tSize\t\tUsed\t\tPriority\n" + rows;
}

QByteArray row(const QByteArray &name, qint64 size, qint64 used, int priority,
               const QByteArray &type = "partition") {
  return name + "                              " + type + "\t" + QByteArray::number(size) + "\t" +
         QByteArray::number(used) + "\t" + QByteArray::number(priority) + "\n";
}

const char *text(SwapSafety value) {
  switch (value) {
    case SwapSafety::Safe: return "Safe";
    case SwapSafety::NoSwap: return "NoSwap";
    case SwapSafety::NoZram: return "NoZram";
    case SwapSafety::DiskPreferred: return "DiskPreferred";
    case SwapSafety::ZramWriteback: return "ZramWriteback";
    case SwapSafety::ZramTooFull: return "ZramTooFull";
  }
  return "?";
}

// backing is what backedDevice reports; every other device reports "none". An
// empty backing stands for a missing backing_dev file.
void check(const char *name, const QByteArray &swaps, SwapSafety expected,
           const QByteArray &backing = "none\n",
           const QString &backedDevice = QStringLiteral("/dev/zram0")) {
  const SwapSafety actual = evaluateSwap(swaps, [&](const QString &device) {
    return device == backedDevice ? backing : QByteArray("none\n");
  });
  if (actual == expected) return;
  ++failures;
  std::fprintf(stderr, "FAIL %s: expected %s, got %s\n", name, text(expected), text(actual));
}

}  // namespace

int main() {
  const QByteArray zram = row("/dev/zram0", 1000, 100, 100);
  const QByteArray disk = row("/dev/nvme0n1p2", 1000, 0, -1);

  check("empty text", {}, SwapSafety::NoSwap);
  check("header only", table({}), SwapSafety::NoSwap);
  check("disk only", table(disk), SwapSafety::NoZram);
  check("zram above disk", table(zram + disk), SwapSafety::Safe);
  check("zram alone", table(zram), SwapSafety::Safe);
  check("disk above zram",
        table(row("/dev/zram0", 1000, 100, 5) + row("/dev/nvme0n1p2", 1000, 0, 10)),
        SwapSafety::DiskPreferred);
  check("equal priority",
        table(row("/dev/zram0", 1000, 100, 5) + row("/dev/nvme0n1p2", 1000, 0, 5)),
        SwapSafety::DiskPreferred);
  check("half full", table(row("/dev/zram0", 1000, 500, 100)), SwapSafety::ZramTooFull);
  check("just under half", table(row("/dev/zram0", 1000, 499, 100)), SwapSafety::Safe);
  check("backing device", table(zram), SwapSafety::ZramWriteback, "/dev/sda3\n");
  check("backing none", table(zram), SwapSafety::Safe, "none\n");
  check("backing file missing", table(zram), SwapSafety::Safe, QByteArray());

  check("second zram has backing device", table(zram + row("/dev/zram1", 1000, 0, 100)),
        SwapSafety::ZramWriteback, "/dev/sda3\n", QStringLiteral("/dev/zram1"));

  check("usage summed, under half",
        table(row("/dev/zram0", 1000, 900, 100) + row("/dev/zram1", 3000, 0, 100)),
        SwapSafety::Safe);
  check("usage summed, half",
        table(row("/dev/zram0", 1000, 900, 100) + row("/dev/zram1", 1000, 100, 100)),
        SwapSafety::ZramTooFull);
  check("lowest zram counts",
        table(zram + row("/dev/zram1", 1000, 0, 5) + row("/dev/sda2", 1000, 0, 10)),
        SwapSafety::DiskPreferred);
  check("highest disk counts",
        table(zram + disk + row("/dev/sda2", 1000, 0, 200)), SwapSafety::DiskPreferred);

  check("swap file is disk", table(row("/swapfile", 1000, 0, -2, "file")), SwapSafety::NoZram);
  check("swap file above zram", table(zram + row("/swapfile", 1000, 0, 200, "file")),
        SwapSafety::DiskPreferred);
  check("escaped swap file name", table(zram + row("/var/my\\040swap", 1000, 0, -2, "file")),
        SwapSafety::Safe);
  check("zram look-alike is disk", table(row("/dev/zram0p1", 1000, 0, 100)), SwapSafety::NoZram);

  check("truncated line", table(zram + "/dev/sda2 partition 1000\n"), SwapSafety::DiskPreferred);
  check("unreadable priority", table(zram + "/dev/sda2 partition 1000 0 high\n"),
        SwapSafety::DiskPreferred);
  check("malformed line only", table("garbage\n"), SwapSafety::NoZram);
  check("no header", disk + zram, SwapSafety::Safe);

  check("disk before writeback",
        table(row("/dev/zram0", 1000, 900, 5) + row("/dev/sda2", 1000, 0, 10)),
        SwapSafety::DiskPreferred, "/dev/sda3\n");
  check("writeback before too full", table(row("/dev/zram0", 1000, 900, 100)),
        SwapSafety::ZramWriteback, "/dev/sda3\n");

  if (failures) std::fprintf(stderr, "%d case(s) failed\n", failures);
  return failures ? 1 : 0;
}
