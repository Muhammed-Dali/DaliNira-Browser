#pragma once

#include <QByteArray>
#include <QString>

#include <functional>

namespace dalinira {

// Whether memory pushed out to swap is certain to stay in RAM (zram). Listed in
// the order the reasons are reported when several apply.
enum class SwapSafety { Safe, NoSwap, NoZram, DiskPreferred, ZramWriteback, ZramTooFull };

// Pure: procSwaps is the text of /proc/swaps; backingDev returns the content of
// a zram device's backing_dev ("/dev/zramN" is passed), empty when it has none.
// A line that cannot be parsed counts as a disk of unknown priority.
SwapSafety evaluateSwap(const QByteArray &procSwaps,
                        const std::function<QByteArray(const QString &device)> &backingDev);
SwapSafety currentSwapSafety();  // /proc/swaps, /sys/block/<zramN>/backing_dev

}  // namespace dalinira
