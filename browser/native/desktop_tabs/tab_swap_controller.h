#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QThread>
#include <QTimer>
#include <QUuid>
#include <QtGlobal>

#include <atomic>
#include <functional>
#include <memory>

#include "core/page_process_groups.h"
#include "core/swap_safety.h"

namespace dalinira {

// Decides when the memory of lightly sleeping (frozen) tabs moves to zram, and
// owns the one thread that moves it. It exists only while the feature is on.
//
// The Gecko host alone knows which processes hold nothing but sleeping tabs;
// its answer is a list of processes at that moment, not of tabs. So the limit
// is kept per process: a first pass once its tab has been frozen for a while,
// a second one later, and no third until a tab that may live in it was awake
// and froze again. For the process of a tab's own page that tab is known. The
// frames of other sites have processes of their own, and whose they are is not
// known: when any tab freezes again after it was awake, all of those that have
// used up their passes start over, except the own pages of other sleeping tabs.
// One that did not need it holds little that can still be moved, which ends its
// pass. A process that is missing from an answer is asked about again a few
// times; that is neither a pass nor a sign that it was awake.
//
// A pass moves one chunk after the other. The host is asked again before every
// chunk, and a tab that wakes ends everything at once: at most the chunk the
// kernel is working on is still finished.
//
// Main thread, except for the parts of Backend named below.
class TabSwapController : public QObject {
  Q_OBJECT

 public:
  static constexpr int kFirstPassMs = 10'000, kSecondPassMs = 300'000;
  static constexpr qint64 kChunkBytes = 32 * 1024 * 1024;
  static constexpr int kPasses = 2;
  // Less than this is not worth a chunk.
  static constexpr qint64 kWorthwhileBytes = 4 * 1024 * 1024;
  // Full chunks of one pass over one process: as many as it held memory for
  // when the pass began, and never more than this (2 GB).
  static constexpr int kMaxChunks = 64;
  // Missing, or without an answer, this many times: left alone until another
  // look finds it.
  static constexpr int kMaxMisses = 6;
  static constexpr int kMaxRemovals = 8;

  struct Timing {
    int firstPassMs = kFirstPassMs;
    int secondPassMs = kSecondPassMs;
    int resumeMs = 1000;       // after a tab woke
    int retryMs = 5000;        // a missing process, an empty answer
    int answerMs = 10'000;     // a host that does not answer
    int removalRetryMs = 250;  // doubled each time
  };

  struct Backend {
    // Main thread. swappable answers later, or never.
    std::function<void(std::function<void(QList<qint64>)>)> swappable;
    std::function<bool(qint64 pid)> adopt;
    // Worker thread, one at a time.
    std::function<SwapSafety()> safety;
    std::function<qint64(qint64 pid)> movable;  // bytes; negative: unknown
    std::function<PageProcessGroups::Chunk(qint64 pid, qint64 bytes)> reclaim;
    std::function<bool(qint64 pid)> forget;  // false: still occupied
  };
  // The real one. `groups` must outlive the controller.
  static Backend backendFor(PageProcessGroups *groups,
                            std::function<void(std::function<void(QList<qint64>)>)> swappable);

  explicit TabSwapController(Backend backend, QObject *parent = nullptr);
  TabSwapController(Backend backend, const Timing &timing, QObject *parent = nullptr);
  // Waits for the worker: at most the chunk it is working on.
  ~TabSwapController() override;

  // `pid`: the process of the tab's own page, 0 when unknown. Repeated without
  // onTabAwake or onTabGone in between, it changes nothing.
  void onTabFrozen(QUuid tab, qint64 pid);
  // The tab is waking or comes on screen. For any tab, sleeping or not.
  void onTabAwake(QUuid tab);
  // Ends the round, goes on a little later and forgets nothing. For a tab about
  // to go into full sleep: its page is woken to be saved, unless that is refused
  // before it begins and the tab sleeps on.
  void pause();
  // Closed or in full sleep: a process it shared may now hold only sleeping tabs.
  void onTabGone(QUuid tab);

  // Moves the process to its own group before it returns: only memory it
  // allocates afterwards can be moved to zram.
  void onProcessStarted(qint64 pid);
  void onProcessGone(qint64 pid);
  // The Gecko host is lost. The next one starts from nothing.
  void onSessionLost();

  bool isOff() const { return off_; }  // the kernel refused; for this session

 private:
  struct Page {
    int passes = 0;
    qint64 dueAt = 0;
    int misses = 0;
    // The pass under way, kept when it is interrupted.
    int chunks = 0;
    int budget = 0;
  };
  struct Step {
    SwapSafety safety = SwapSafety::Safe;
    qint64 movable = -1;
    PageProcessGroups::Chunk chunk = PageProcessGroups::Chunk::Exhausted;
    bool skipped = false;  // a tab woke before it began
  };

  void schedule();
  void startRound();
  void stopRound();
  void ask();
  void answered(quint64 question, const QList<qint64> &pids);
  void buildQueue(const QSet<qint64> &listed);
  void miss(Page &page);
  void startChunk(qint64 pid);
  void chunkDone(const Step &step);
  void switchOff();
  void removeGroup(qint64 pid, int attempt = 0);
  void onWorker(std::function<void()> work);
  static qint64 now();

  const Backend backend_;
  const Timing timing_;
  QThread thread_;
  std::unique_ptr<QObject> worker_;  // lives in thread_
  std::atomic<bool> hold_ = false;   // a chunk that has not begun must not begin

  QHash<qint64, Page> pages_;
  QHash<QUuid, qint64> frozen_;  // the sleeping tabs and their own process
  QSet<QUuid> slept_;  // every tab that was frozen before, sleeping or not
  QSet<qint64> adopted_;
  QTimer timer_;        // the next round
  QTimer answerTimer_;  // the host's time to answer
  qint64 lookAt_ = -1;  // look for processes not known yet; -1: no need
  int lookMisses_ = 0;
  qint64 lastFreezeAt_ = 0;
  qint64 resumeAt_ = 0;

  // A round: the processes due now, one after the other.
  bool inRound_ = false;
  bool building_ = false;  // its first answer decides which
  QList<qint64> queue_;
  quint64 question_ = 0;       // the only one whose answer counts
  bool chunkRunning_ = false;  // possibly longer than its round
  qint64 current_ = 0;         // its process; 0 once the result is of no use
  bool off_ = false;
};

}  // namespace dalinira
