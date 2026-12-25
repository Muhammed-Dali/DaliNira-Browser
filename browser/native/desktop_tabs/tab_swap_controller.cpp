#include "desktop_tabs/tab_swap_controller.h"

#include <QLoggingCategory>
#include <QMetaObject>
#include <QPointer>

#include <sys/resource.h>

#include <algorithm>
#include <chrono>
#include <utility>

namespace dalinira {

namespace {

Q_LOGGING_CATEGORY(lcTabSwap, "dalinira.tabs.swap", QtWarningMsg)

using Chunk = PageProcessGroups::Chunk;

// The worker gives way to the interface and to pages in use, but only a little.
// In the kernel it holds locks that others wait for (the cgroup mutex while a
// group is removed, zram's per-CPU compression stream). A holder that hardly
// gets the processor, as under SCHED_IDLE or nice 19, would hold those up on a
// busy computer; and at exit DaliNira waits for the running chunk. Nice 5 still
// gets about a quarter of a processor it shares with one ordinary thread.
constexpr int kWorkerNice = 5;

void lowerThreadPriority() {
  // On Linux, 0 means the calling thread, not the process.
  ::setpriority(PRIO_PROCESS, 0, ::getpriority(PRIO_PROCESS, 0) + kWorkerNice);
}

}  // namespace

TabSwapController::Backend TabSwapController::backendFor(
    PageProcessGroups *groups, std::function<void(std::function<void(QList<qint64>)>)> swappable) {
  return {
      std::move(swappable),
      [groups](qint64 pid) { return groups->adopt(pid); },
      [] { return currentSwapSafety(); },
      [groups](qint64 pid) { return groups->movableBytes(pid); },
      [groups](qint64 pid, qint64 bytes) { return groups->reclaimChunk(pid, bytes); },
      [groups](qint64 pid) { return groups->forget(pid); },
  };
}

TabSwapController::TabSwapController(Backend backend, QObject *parent)
    : TabSwapController(std::move(backend), Timing{}, parent) {}

TabSwapController::TabSwapController(Backend backend, const Timing &timing, QObject *parent)
    : QObject(parent), backend_(std::move(backend)), timing_(timing), worker_(std::make_unique<QObject>()) {
  timer_.setSingleShot(true);
  timer_.setTimerType(Qt::PreciseTimer);  // a coarse one may fire early
  connect(&timer_, &QTimer::timeout, this, &TabSwapController::startRound);
  answerTimer_.setSingleShot(true);
  connect(&answerTimer_, &QTimer::timeout, this, [this] { answered(question_, {}); });

  thread_.setObjectName(QStringLiteral("tab-swap"));
  worker_->moveToThread(&thread_);
  thread_.start();
  onWorker(lowerThreadPriority);
}

TabSwapController::~TabSwapController() {
  hold_ = true;
  thread_.quit();
  thread_.wait();
}

void TabSwapController::onWorker(std::function<void()> work) {
  QMetaObject::invokeMethod(worker_.get(), std::move(work), Qt::QueuedConnection);
}

qint64 TabSwapController::now() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// ---- What happens to tabs and processes -------------------------------------

void TabSwapController::onTabFrozen(QUuid tab, qint64 pid) {
  if (off_ || frozen_.contains(tab)) return;  // told again: it was not awake
  if (slept_.contains(tab)) {
    // Awake since it last froze, and perhaps with it a process of its frames.
    const QList<qint64> ownPages = frozen_.values();
    pages_.removeIf([&ownPages](const auto &page) {
      return page.value().passes >= kPasses && !ownPages.contains(page.key());
    });
  }
  slept_.insert(tab);
  frozen_.insert(tab, pid);
  lastFreezeAt_ = now();
  if (pid > 1) {
    // Until now a tab that lives in it was awake: both passes again.
    queue_.removeAll(pid);
    if (current_ == pid) current_ = 0;
    pages_.insert(pid, Page{.dueAt = lastFreezeAt_ + timing_.firstPassMs});
  }
  // Its frames of other sites have processes only the host knows.
  lookAt_ = lastFreezeAt_ + timing_.firstPassMs;
  lookMisses_ = 0;
  schedule();
}

void TabSwapController::onTabAwake(QUuid tab) {
  if (off_) return;
  // Its process is in use: what is left of its passes is void.
  if (const qint64 pid = frozen_.take(tab)) pages_.remove(pid);
  pause();
}

void TabSwapController::pause() {
  if (off_) return;
  stopRound();
  resumeAt_ = now() + timing_.resumeMs;
  schedule();
}

void TabSwapController::onTabGone(QUuid tab) {
  if (off_) return;
  frozen_.remove(tab);
  if (lookAt_ < 0) lookAt_ = now() + timing_.firstPassMs;
  lookMisses_ = 0;
  schedule();
}

void TabSwapController::onProcessStarted(qint64 pid) {
  if (off_) return;
  // An earlier process with this number.
  pages_.remove(pid);
  queue_.removeAll(pid);
  if (current_ == pid) current_ = 0;
  if (backend_.adopt(pid)) {
    adopted_.insert(pid);
    return;
  }
  // It stays in the main group and works as ever. An empty group may be left.
  qCInfo(lcTabSwap) << "page process" << pid << "has no group of its own";
  adopted_.remove(pid);
  removeGroup(pid);
}

void TabSwapController::onProcessGone(qint64 pid) {
  pages_.remove(pid);
  queue_.removeAll(pid);
  if (current_ == pid) current_ = 0;
  if (adopted_.remove(pid)) removeGroup(pid);
}

void TabSwapController::onSessionLost() {
  stopRound();
  pages_.clear();
  frozen_.clear();
  slept_.clear();
  lookAt_ = -1;
  schedule();
  const QSet<qint64> groups = std::exchange(adopted_, {});
  for (const qint64 pid : groups) removeGroup(pid);
}

// Only ever on the worker, between two chunks: removing a group waits for a
// reclaim running in it, with a lock held that every other group needs too.
void TabSwapController::removeGroup(qint64 pid, int attempt) {
  onWorker([this, pid, attempt] {
    if (backend_.forget(pid)) return;
    // The process has not ended yet.
    QMetaObject::invokeMethod(this, [this, pid, attempt] {
      if (attempt + 1 >= kMaxRemovals) return;  // left to ~PageProcessGroups
      QTimer::singleShot(timing_.removalRetryMs << attempt, this, [this, pid, attempt] {
        if (!adopted_.contains(pid)) removeGroup(pid, attempt + 1);  // else the number is in use again
      });
    }, Qt::QueuedConnection);
  });
}

// ---- Rounds -----------------------------------------------------------------

void TabSwapController::schedule() {
  if (inRound_ || chunkRunning_) return;  // called again when that is over
  timer_.stop();
  if (off_ || frozen_.isEmpty()) return;  // no process can hold only sleeping tabs
  qint64 due = lookAt_;
  for (const Page &page : std::as_const(pages_)) {
    if (page.passes >= kPasses || page.misses >= kMaxMisses) continue;
    if (due < 0 || page.dueAt < due) due = page.dueAt;
  }
  if (due < 0) return;
  timer_.start(static_cast<int>(std::max<qint64>(0, std::max(due, resumeAt_) - now())));
}

void TabSwapController::startRound() {
  inRound_ = true;
  building_ = true;
  ask();
}

void TabSwapController::stopRound() {
  hold_ = true;
  ++question_;
  answerTimer_.stop();
  inRound_ = false;
  building_ = false;
  queue_.clear();
}

void TabSwapController::ask() {
  const quint64 question = ++question_;
  answerTimer_.start(timing_.answerMs);
  // The answer may come from inside a destructor of the session, when this
  // object is gone already.
  backend_.swappable([self = QPointer<TabSwapController>(this), question](const QList<qint64> &pids) {
    if (!self) return;
    QMetaObject::invokeMethod(self.data(), [self, question, pids] { self->answered(question, pids); },
                              Qt::QueuedConnection);
  });
}

void TabSwapController::answered(quint64 question, const QList<qint64> &pids) {
  if (question != question_ || !inRound_) return;
  ++question_;  // a second answer does not count
  answerTimer_.stop();
  const QSet<qint64> listed(pids.cbegin(), pids.cend());
  if (std::exchange(building_, false)) buildQueue(listed);
  while (!queue_.isEmpty()) {
    const qint64 pid = queue_.first();
    if (listed.contains(pid)) return startChunk(pid);
    // In use, playing or in a call since the queue was made, or the host cannot
    // tell at the moment.
    queue_.removeFirst();
    if (const auto page = pages_.find(pid); page != pages_.end()) miss(*page);
  }
  inRound_ = false;
  schedule();
}

void TabSwapController::buildQueue(const QSet<qint64> &listed) {
  const qint64 time = now();
  if (lookAt_ >= 0 && lookAt_ <= time) {
    if (!listed.isEmpty() || ++lookMisses_ >= kMaxMisses) lookAt_ = -1;
    else lookAt_ = time + timing_.retryMs;
  }
  // Which tab a process seen for the first time belongs to is not known: it
  // waits as if that were the one frozen last.
  for (const qint64 pid : listed) {
    if (!pages_.contains(pid)) pages_.insert(pid, Page{.dueAt = std::max(time, lastFreezeAt_ + timing_.firstPassMs)});
  }
  for (auto page = pages_.begin(); page != pages_.end(); ++page) {
    if (page->passes >= kPasses || page->dueAt > time) continue;
    if (listed.contains(page.key())) queue_.append(page.key());
    else if (page->misses < kMaxMisses) miss(*page);
  }
  std::sort(queue_.begin(), queue_.end(), [this](qint64 a, qint64 b) {
    const qint64 dueA = pages_.value(a).dueAt, dueB = pages_.value(b).dueAt;
    return dueA != dueB ? dueA < dueB : a < b;  // the longest asleep first
  });
}

void TabSwapController::miss(Page &page) {
  ++page.misses;
  page.dueAt = now() + timing_.retryMs;
}

void TabSwapController::startChunk(qint64 pid) {
  chunkRunning_ = true;
  current_ = pid;
  hold_ = false;
  onWorker([this, pid] {
    Step step;
    step.skipped = hold_;
    if (!step.skipped) step.safety = backend_.safety();
    if (!step.skipped && step.safety == SwapSafety::Safe) {
      step.movable = backend_.movable(pid);
      if (step.movable < 0 || step.movable >= kWorthwhileBytes) step.chunk = backend_.reclaim(pid, kChunkBytes);
    }
    QMetaObject::invokeMethod(this, [this, step] { chunkDone(step); }, Qt::QueuedConnection);
  });
}

void TabSwapController::chunkDone(const Step &step) {
  chunkRunning_ = false;
  const qint64 pid = std::exchange(current_, 0);
  if (step.chunk == Chunk::Unsupported) return switchOff();

  const auto page = pages_.find(pid);
  if (page == pages_.end()) {
    queue_.removeAll(pid);  // it ended, or its tab woke meanwhile
  } else if (!step.skipped) {
    bool more = step.safety == SwapSafety::Safe && step.chunk == Chunk::Reclaimed;
    if (more) {
      // After so many chunks everything it held when the pass began has been
      // moved; what it allocates meanwhile does not prolong the pass.
      if (page->budget == 0) {
        const qint64 needed = step.movable < 0 ? kMaxChunks : (step.movable + kChunkBytes - 1) / kChunkBytes;
        page->budget = static_cast<int>(std::clamp<qint64>(needed, 1, kMaxChunks));
      }
      more = ++page->chunks < page->budget;
    }
    if (!more) {
      qCInfo(lcTabSwap) << "page process" << pid << "pass" << page->passes + 1 << "over: full chunks" << page->chunks
                        << "swap state" << static_cast<int>(step.safety) << "result" << static_cast<int>(step.chunk);
      // Gone: it is not in a group of its own, there is nothing to move later.
      const bool gone = step.safety == SwapSafety::Safe && step.chunk == Chunk::Gone;
      *page = Page{.passes = gone ? kPasses : page->passes + 1, .dueAt = now() + timing_.secondPassMs};
      queue_.removeAll(pid);
    }
  }
  if (inRound_ && !queue_.isEmpty()) return ask();
  inRound_ = false;
  schedule();
}

void TabSwapController::switchOff() {
  qWarning("The memory of sleeping tabs is no longer compressed: the kernel refuses to move it.");
  off_ = true;
  stopRound();
  timer_.stop();
  pages_.clear();
  frozen_.clear();
  slept_.clear();
}

}  // namespace dalinira
