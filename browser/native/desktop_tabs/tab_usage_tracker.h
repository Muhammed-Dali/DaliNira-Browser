#pragma once

#include <QDateTime>
#include <QHash>
#include <QUuid>

#include <functional>

namespace dalinira {

// How long a tab had been unused when the session file was written.
struct SavedTabUsage {
  qint64 unusedMs = 0;
  QDateTime lastUsedAt;  // UTC, for display only; invalid = unknown
  QDateTime savedAt;     // UTC
  bool operator==(const SavedTabUsage &) const = default;
};

// How long each tab has not been used, for the tab archive.
//
// The time runs with the computer awake and does not follow the calendar, so
// a changed clock ages no tab. While DaliNira is closed or the computer sleeps
// at most one day is counted per interruption: coming back from a holiday
// does not make every tab old. After a start, a wake-up or a clock change
// settled() is false for a while, so nothing is archived right then.
class TabUsageTracker final {
 public:
  struct Clock {
    std::function<qint64()> awakeMs;  // monotonic, stops while the computer sleeps
    std::function<qint64()> bootMs;   // monotonic, runs on while it sleeps
    std::function<QDateTime()> now;   // the calendar
    static Clock system();
  };

  static constexpr qint64 kMaxInterruptionMs = 24LL * 60 * 60 * 1000;
  static constexpr qint64 kSettleMs = 10LL * 60 * 1000;

  explicit TabUsageTracker(Clock clock = Clock::system());

  // The user used the tab just now (a tab seen for the first time included).
  void markUsed(const QUuid &tab);
  void remove(const QUuid &tab);
  // A tab of the previous session: its saved time plus the time since then.
  void restore(const QUuid &tab, const SavedTabUsage &saved);

  // 0 for an unknown tab.
  qint64 unusedMs(const QUuid &tab);
  SavedTabUsage toSave(const QUuid &tab);
  bool settled(qint64 holdMs = kSettleMs);

 private:
  struct Use {
    qint64 at = 0;  // on counted_'s scale
    QDateTime date;
  };
  void advance();

  Clock clock_;
  qint64 counted_ = 0;  // time that ages tabs
  qint64 awakeMs_ = 0;
  qint64 bootMs_ = 0;
  QDateTime now_;
  qint64 heldSinceMs_ = 0;
  QHash<QUuid, Use> uses_;
};

}  // namespace dalinira
