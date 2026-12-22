#include "desktop_tabs/tab_usage_tracker.h"

#include <algorithm>
#include <chrono>
#include <utility>

#ifdef Q_OS_LINUX
#include <ctime>
#endif

namespace dalinira {
namespace {

// Smaller differences between the clocks are reading noise and ordinary
// network time corrections.
constexpr qint64 kSuspendNoiseMs = 5 * 1000;
constexpr qint64 kClockChangeMs = 2 * 60 * 1000;

qint64 steadyMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

qint64 bootTimeMs() {
#ifdef Q_OS_LINUX
  timespec time{};
  if (::clock_gettime(CLOCK_BOOTTIME, &time) == 0) return qint64(time.tv_sec) * 1000 + time.tv_nsec / 1000000;
#endif
  return steadyMs();
}

}  // namespace

TabUsageTracker::Clock TabUsageTracker::Clock::system() {
  return {steadyMs, bootTimeMs, [] { return QDateTime::currentDateTimeUtc(); }};
}

TabUsageTracker::TabUsageTracker(Clock clock)
    : clock_(std::move(clock)),
      awakeMs_(clock_.awakeMs()),
      bootMs_(clock_.bootMs()),
      now_(clock_.now()),
      heldSinceMs_(awakeMs_) {}

void TabUsageTracker::advance() {
  const qint64 awake = clock_.awakeMs(), boot = clock_.bootMs();
  const QDateTime now = clock_.now();
  const qint64 worked = std::max<qint64>(0, awake - awakeMs_);
  const qint64 passed = std::max<qint64>(0, boot - bootMs_);
  // Several sleeps between two calls count as one interruption.
  const qint64 slept = std::max<qint64>(0, passed - worked);
  counted_ += worked + std::min(slept, kMaxInterruptionMs);
  if (slept > kSuspendNoiseMs || std::abs(now_.msecsTo(now) - passed) > kClockChangeMs) heldSinceMs_ = awake;
  awakeMs_ = awake;
  bootMs_ = boot;
  now_ = now;
}

void TabUsageTracker::markUsed(const QUuid &tab) {
  advance();
  uses_.insert(tab, {counted_, now_});
}

void TabUsageTracker::remove(const QUuid &tab) { uses_.remove(tab); }

void TabUsageTracker::restore(const QUuid &tab, const SavedTabUsage &saved) {
  advance();
  const qint64 closed = saved.savedAt.isValid() ? saved.savedAt.msecsTo(now_) : 0;
  const qint64 unused = std::max<qint64>(0, saved.unusedMs) + std::clamp<qint64>(closed, 0, kMaxInterruptionMs);
  uses_.insert(tab, {counted_ - unused, saved.lastUsedAt});
}

qint64 TabUsageTracker::unusedMs(const QUuid &tab) {
  advance();
  const auto use = uses_.constFind(tab);
  return use == uses_.cend() ? 0 : counted_ - use->at;
}

SavedTabUsage TabUsageTracker::toSave(const QUuid &tab) {
  const qint64 unused = unusedMs(tab);
  return {unused, uses_.value(tab).date, now_};
}

bool TabUsageTracker::settled(qint64 holdMs) {
  advance();
  return awakeMs_ - heldSinceMs_ >= holdMs;
}

}  // namespace dalinira
