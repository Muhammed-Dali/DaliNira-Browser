#include "desktop_tabs/tab_swap_controller.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QSet>
#include <QThread>
#include <QTimer>
#include <QUuid>

#include <sys/prctl.h>
#include <sys/resource.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <functional>
#include <memory>
#include <utility>

using dalinira::PageProcessGroups;
using dalinira::SwapSafety;
using dalinira::TabSwapController;
using Chunk = PageProcessGroups::Chunk;
using Answer = std::function<void(QList<qint64>)>;

namespace {

constexpr qint64 kMb = 1024 * 1024;
constexpr qint64 kA = 1001, kB = 1002, kFrame = 1500;

int failures = 0;

void check(const char *name, bool ok) {
  if (ok) return;
  ++failures;
  std::fprintf(stderr, "FAIL: %s\n", name);
}

void run(int ms) {
  QEventLoop loop;
  QTimer::singleShot(ms, Qt::PreciseTimer, &loop, &QEventLoop::quit);
  loop.exec();
}

bool waitFor(const std::function<bool()> &condition, int ms = 5000) {
  QElapsedTimer timer;
  timer.start();
  while (!condition()) {
    if (timer.elapsed() > ms) return false;
    run(1);
  }
  return true;
}

TabSwapController::Timing shortTiming() {
  return {.firstPassMs = 60, .secondPassMs = 200, .resumeMs = 80, .retryMs = 15, .answerMs = 60, .removalRetryMs = 4};
}

// The Gecko host, the kernel and zram. Each process holds some memory, and a
// chunk takes 32 MB of it.
class Fake {
 public:
  // Main thread.
  QObject context;  // ends the answers still on their way
  QList<qint64> listed;
  std::function<void(Answer)> answer;  // instead of `listed`
  bool adopts = true;
  int asked = 0;
  QList<qint64> adopted;

  // Any thread.
  std::atomic<SwapSafety> safety = SwapSafety::Safe;
  std::atomic<int> safetyAsked = 0;
  std::atomic<bool> slow = false;   // chunks wait for `slow` to end
  std::atomic<bool> slowRemoval = false;
  std::atomic<bool> inRemoval = false;
  std::atomic<bool> inChunk = false;
  std::atomic<bool> removedDuringChunk = false;
  std::atomic<bool> offWorker = false;
  std::atomic<int> niceness = 0;

  void hold(qint64 pid, qint64 bytes) {
    const QMutexLocker lock(&mutex_);
    memory_[pid] = bytes;
  }
  void result(qint64 pid, Chunk chunk) {
    const QMutexLocker lock(&mutex_);
    results_[pid] = chunk;
  }
  void unreadable(bool yes) {
    const QMutexLocker lock(&mutex_);
    unreadable_ = yes;
  }
  // The process has not ended yet for so many attempts to remove its group.
  void occupied(qint64 pid, int attempts) {
    const QMutexLocker lock(&mutex_);
    occupied_[pid] = attempts;
  }
  QList<qint64> chunks() const {
    const QMutexLocker lock(&mutex_);
    return chunks_;
  }
  int chunks(qint64 pid) const { return static_cast<int>(chunks().count(pid)); }
  QList<qint64> forgotten() const {
    const QMutexLocker lock(&mutex_);
    return forgotten_;
  }
  int forgetCalls() const {
    const QMutexLocker lock(&mutex_);
    return forgetCalls_;
  }

  TabSwapController::Backend backend() {
    return {
        [this](Answer done) {
          ++asked;
          if (answer) return answer(std::move(done));
          QTimer::singleShot(0, &context, [this, done = std::move(done)] { done(listed); });
        },
        [this](qint64 pid) {
          adopted.append(pid);
          return adopts;
        },
        [this] {
          noteThread();
          ++safetyAsked;
          return safety.load();
        },
        [this](qint64 pid) {
          noteThread();
          const QMutexLocker lock(&mutex_);
          return unreadable_ ? qint64(-1) : memory_.value(pid, 20 * kMb);
        },
        [this](qint64 pid, qint64 bytes) {
          noteThread();
          inChunk = true;
          {
            const QMutexLocker lock(&mutex_);
            chunks_.append(pid);
          }
          while (slow) QThread::msleep(1);
          inChunk = false;
          const QMutexLocker lock(&mutex_);
          if (bytes != 33554432) return Chunk::Unsupported;
          if (results_.contains(pid)) return results_.value(pid);
          auto it = memory_.find(pid);
          if (it == memory_.end()) it = memory_.insert(pid, 20 * kMb);
          qint64 &left = it.value();
          const bool enough = left >= bytes;
          left = std::max<qint64>(0, left - bytes);
          return enough ? Chunk::Reclaimed : Chunk::Exhausted;
        },
        [this](qint64 pid) {
          noteThread();
          if (inChunk) removedDuringChunk = true;
          inRemoval = true;
          while (slowRemoval) QThread::msleep(1);
          inRemoval = false;
          const QMutexLocker lock(&mutex_);
          ++forgetCalls_;
          if (occupied_.value(pid) > 0) {
            --occupied_[pid];
            return false;
          }
          forgotten_.append(pid);
          return true;
        },
    };
  }

 private:
  void noteThread() {
    if (QThread::currentThread() == qApp->thread()) offWorker = true;
    niceness = ::getpriority(PRIO_PROCESS, 0);
  }

  mutable QMutex mutex_;
  QHash<qint64, qint64> memory_;
  QHash<qint64, Chunk> results_;
  QHash<qint64, int> occupied_;
  QList<qint64> chunks_, forgotten_;
  int forgetCalls_ = 0;
  bool unreadable_ = false;
};

struct Rig {
  Fake fake;
  std::unique_ptr<TabSwapController> swap;
  QElapsedTimer clock;
  explicit Rig(const TabSwapController::Timing &timing = shortTiming()) {
    swap = std::make_unique<TabSwapController>(fake.backend(), timing);
    clock.start();
  }
  ~Rig() {
    fake.slow = false;
    fake.slowRemoval = false;
    swap.reset();
    check("backend calls stay on the worker", !fake.offWorker);
    check("no group is removed during a chunk", !fake.removedDuringChunk);
  }
};

void constants() {
  check("first pass 10 s", TabSwapController::kFirstPassMs == 10'000);
  check("second pass 5 min", TabSwapController::kSecondPassMs == 300'000);
  check("chunk 32 MB", TabSwapController::kChunkBytes == 33554432);
  const TabSwapController::Timing timing;
  check("defaults", timing.firstPassMs == 10'000 && timing.secondPassMs == 300'000 && timing.resumeMs == 1000);
}

void twoPasses() {
  Rig rig;
  rig.fake.listed = {kA};
  const QUuid tab = QUuid::createUuid();
  rig.swap->onTabFrozen(tab, kA);
  check("first pass", waitFor([&] { return rig.fake.chunks(kA) == 1; }));
  const qint64 first = rig.clock.elapsed();
  check("first pass: not early", first >= 60);
  rig.fake.hold(kA, 20 * kMb);
  check("second pass", waitFor([&] { return rig.fake.chunks(kA) == 2; }));
  check("second pass: not early", rig.clock.elapsed() - first >= 195);
  check("worker priority lowered", rig.fake.niceness == std::min(19, ::getpriority(PRIO_PROCESS, 0) + 5));
  rig.fake.hold(kA, 20 * kMb);
  run(500);
  check("no third pass", rig.fake.chunks(kA) == 2);
  const int asked = rig.fake.asked;
  run(200);
  check("nothing due: the host is not asked", rig.fake.asked == asked);

  // Another tab's round lists it again: still no third pass.
  rig.fake.listed = {kA, kB};
  rig.swap->onTabFrozen(QUuid::createUuid(), kB);
  check("another tab: its pass", waitFor([&] { return rig.fake.chunks(kB) == 1; }));
  run(50);
  check("another tab: no third pass for the first", rig.fake.chunks(kA) == 2);

  // Awake and frozen again: both passes from the start.
  rig.swap->onTabAwake(tab);
  rig.swap->onTabFrozen(tab, kA);
  check("frozen again: first pass", waitFor([&] { return rig.fake.chunks(kA) == 3; }));
  rig.fake.hold(kA, 20 * kMb);
  check("frozen again: second pass", waitFor([&] { return rig.fake.chunks(kA) == 4; }));
  rig.fake.hold(kA, 20 * kMb);
  run(400);
  check("frozen again: no third pass", rig.fake.chunks(kA) == 4);

  // Another tab in the same process was awake and froze.
  rig.swap->onTabFrozen(QUuid::createUuid(), kA);
  check("shared process: passes again", waitFor([&] { return rig.fake.chunks(kA) == 5; }));
}

void processesOnlyTheHostKnows() {
  Rig rig;
  rig.fake.listed = {kA, kFrame};
  const QUuid tab = QUuid::createUuid();
  rig.swap->onTabFrozen(tab, kA);
  check("frame process: first pass", waitFor([&] { return rig.fake.chunks(kFrame) == 1; }));
  check("frame process: not early", rig.clock.elapsed() >= 60);
  rig.fake.hold(kFrame, 20 * kMb);
  check("frame process: second pass", waitFor([&] { return rig.fake.chunks(kFrame) == 2; }));
  rig.fake.hold(kFrame, 20 * kMb);
  run(400);
  check("frame process: no third pass", rig.fake.chunks(kFrame) == 2);

  // The page's own process is unknown to Qt.
  Rig unknown;
  unknown.fake.listed = {kFrame};
  unknown.swap->onTabFrozen(tab, 0);
  check("unknown page process: still found", waitFor([&] { return unknown.fake.chunks(kFrame) == 1; }));

  // It may belong to the tab that froze last: that one's delay counts.
  Rig late;
  late.fake.listed = {kA, kFrame};
  late.swap->onTabFrozen(tab, kA);
  run(40);
  const qint64 second = late.clock.elapsed();
  late.swap->onTabFrozen(QUuid::createUuid(), kB);
  check("new process after a later freeze", waitFor([&] { return late.fake.chunks(kFrame) == 1; }));
  check("new process waits for the later tab", late.clock.elapsed() - second >= 60);
}

void framesAfterAWake() {
  Rig rig;
  rig.fake.listed = {kA, kB, kFrame};
  const QUuid tab = QUuid::createUuid();
  rig.swap->onTabFrozen(tab, kA);
  rig.swap->onTabFrozen(QUuid::createUuid(), kB);
  const auto refill = [&] {
    for (const qint64 pid : {kA, kB, kFrame}) rig.fake.hold(pid, 20 * kMb);
  };
  const auto passes = [&](int a, int b, int frame) {
    return rig.fake.chunks(kA) == a && rig.fake.chunks(kB) == b && rig.fake.chunks(kFrame) == frame;
  };
  check("frames: first passes", waitFor([&] { return passes(1, 1, 1); }));
  refill();
  check("frames: second passes", waitFor([&] { return passes(2, 2, 2); }));
  refill();

  // Told again without a wake.
  for (int i = 0; i < 3; ++i) {
    rig.swap->onTabFrozen(tab, kA);
    run(100);
  }
  run(200);
  check("frozen again without a wake: nothing new", passes(2, 2, 2));

  // A tab that never slept before is no tab that was awake since it froze.
  rig.swap->onTabFrozen(QUuid::createUuid(), 0);
  run(400);
  check("another tab's first freeze: nothing new", passes(2, 2, 2));

  // Awake alone gives nothing either.
  rig.swap->onTabAwake(tab);
  rig.fake.listed = {kB};
  run(200);
  check("awake: nothing new", passes(2, 2, 2));

  rig.fake.listed = {kA, kB, kFrame};
  rig.swap->onTabFrozen(tab, kA);
  check("frames: first pass after the wake", waitFor([&] { return passes(3, 2, 3); }));
  refill();
  check("frames: second pass after the wake", waitFor([&] { return passes(4, 2, 4); }));
  refill();
  run(400);
  check("frames: no third; the other tab's own page has none", passes(4, 2, 4));

  // Full sleep and back is a wake too.
  rig.swap->onTabGone(tab);
  rig.swap->onTabAwake(tab);
  rig.swap->onTabFrozen(tab, kA);
  check("frames: after full sleep", waitFor([&] { return passes(5, 2, 5); }));

  // Its second pass is still to come: that one, not two new ones.
  Rig half;
  half.fake.listed = {kA, kFrame};
  half.swap->onTabFrozen(tab, kA);
  check("frames, pass to come: first", waitFor([&] { return half.fake.chunks(kFrame) == 1; }));
  half.swap->onTabAwake(tab);
  half.swap->onTabFrozen(tab, kA);
  for (int i = 0; i < 30; ++i) {
    for (const qint64 pid : {kA, kFrame}) half.fake.hold(pid, 20 * kMb);
    run(20);
  }
  check("frames, pass to come: the second only", half.fake.chunks(kFrame) == 2 && half.fake.chunks(kA) == 3);
}

// Full sleep that is refused before the page was woken.
void pausing() {
  Rig rig;
  rig.fake.listed = {kA};
  rig.fake.hold(kA, 96 * kMb);
  rig.fake.slow = true;
  rig.swap->onTabFrozen(QUuid::createUuid(), kA);
  check("pause: a chunk is running", waitFor([&] { return rig.fake.inChunk.load(); }));
  QElapsedTimer paused;
  paused.start();
  rig.swap->pause();
  rig.fake.slow = false;
  run(40);
  check("pause: no further chunk", rig.fake.chunks(kA) == 1);
  check("pause: the pass goes on", waitFor([&] { return rig.fake.chunks(kA) == 3; }) && paused.elapsed() >= 80);
  rig.fake.hold(kA, 20 * kMb);
  rig.swap->pause();
  check("pause: the second pass is kept", waitFor([&] { return rig.fake.chunks(kA) == 4; }));
  rig.fake.hold(kA, 20 * kMb);
  run(400);
  check("pause: no third pass", rig.fake.chunks(kA) == 4);
}

void wakingInTime() {
  Rig rig;
  rig.fake.listed = {kA};
  const QUuid tab = QUuid::createUuid();
  rig.swap->onTabFrozen(tab, kA);
  run(20);
  rig.swap->onTabAwake(tab);
  rig.fake.listed = {};
  run(300);
  check("awake before the pass: nothing moved", rig.fake.chunks().isEmpty());
  check("no sleeping tab: the host is not asked", rig.fake.asked == 0);
}

void wakingDuringAPass() {
  Rig rig;
  rig.fake.listed = {kA, kB};
  rig.fake.hold(kA, 320 * kMb);
  rig.fake.hold(kB, 320 * kMb);
  rig.fake.slow = true;
  const QUuid tab = QUuid::createUuid();
  rig.swap->onTabFrozen(tab, kA);
  rig.swap->onTabFrozen(QUuid::createUuid(), kB);
  check("waking: a chunk is running", waitFor([&] { return rig.fake.inChunk.load(); }));
  const qint64 running = rig.fake.chunks().value(0);
  QElapsedTimer woke;
  woke.start();
  rig.swap->onTabAwake(tab);  // whichever process is being worked on
  check("waking: the interface does not wait", woke.elapsed() < 1000 && rig.fake.inChunk);
  rig.fake.listed = {kB};
  rig.fake.slow = false;
  run(40);
  check("waking: no further chunk", rig.fake.chunks().size() == 1);
  check("waking: goes on with the others", waitFor([&] { return rig.fake.chunks().size() > 1; }));
  check("waking: after the pause", woke.elapsed() >= 80);
  // The interrupted pass goes on where it stopped: 10 chunks in all.
  check("waking: the other pass is finished", waitFor([&] { return rig.fake.chunks(kB) == 10; }));
  check("waking: the woken tab is left alone", rig.fake.chunks(kA) == (running == kA ? 1 : 0));

  // Woken between the answer and the chunk, behind other work of the worker.
  bool wakeOnAnswer = true;
  Rig queued;
  queued.fake.listed = {kA};
  queued.swap->onTabFrozen(tab, kA);
  queued.fake.answer = [&](Answer done) {
    QTimer::singleShot(0, &queued.fake.context, [&, done] {
      done({kA});
      if (std::exchange(wakeOnAnswer, false)) queued.swap->onTabAwake(tab);
    });
  };
  check("waking with an answer on its way", waitFor([&] { return !wakeOnAnswer; }));
  run(200);
  check("waking with an answer on its way: nothing moved", queued.fake.chunks().isEmpty());

  // Woken while the chunk waits behind the removal of a group.
  Rig behind;
  behind.fake.listed = {kA};
  behind.fake.slowRemoval = true;
  behind.swap->onProcessStarted(kB);
  behind.swap->onProcessGone(kB);
  check("waking before the chunk begins: worker busy", waitFor([&] { return behind.fake.inRemoval.load(); }));
  behind.swap->onTabFrozen(tab, kA);
  check("waking before the chunk begins: asked", waitFor([&] { return behind.fake.asked == 1; }));
  run(30);
  behind.swap->onTabAwake(tab);
  behind.fake.slowRemoval = false;
  run(200);
  check("waking before the chunk begins: nothing moved",
        behind.fake.chunks().isEmpty() && behind.fake.safetyAsked == 0);
}

// Began to play, joined a call or woke without a signal: the host says so.
void askedBeforeEachChunk() {
  int answers = 0;
  Rig rig;
  rig.fake.hold(kA, 320 * kMb);
  rig.fake.answer = [&](Answer done) {
    ++answers;
    const QList<qint64> pids = answers <= 3 ? QList<qint64>{kA, kB} : QList<qint64>{kB};
    QTimer::singleShot(10, &rig.fake.context, [done, pids] { done(pids); });  // not within one turn of the event loop
  };
  rig.swap->onTabFrozen(QUuid::createUuid(), kA);
  check("no longer listed: other process still served", waitFor([&] { return rig.fake.chunks(kB) == 1; }));
  check("no longer listed: stopped", rig.fake.chunks(kA) <= 3);
  run(200);
  check("no longer listed: stays stopped", rig.fake.chunks(kA) <= 3);
  check("asked for each chunk", answers >= rig.fake.chunks().size());
  check("swap state read before each chunk", rig.fake.safetyAsked >= rig.fake.chunks().size());
}

void missingAnswers() {
  // Empty for a while, as with a tab between two documents.
  Rig rig;
  rig.swap->onTabFrozen(QUuid::createUuid(), kA);
  check("empty answer: asked again", waitFor([&] { return rig.fake.asked == 3; }));
  rig.fake.listed = {kA};
  check("empty answer: not a pass", waitFor([&] { return rig.fake.chunks(kA) == 1; }));
  rig.fake.hold(kA, 20 * kMb);
  // Missing when the second pass is due, then back.
  rig.fake.listed = {kB};
  const int before = rig.fake.asked;
  check("missing: asked again", waitFor([&] { return rig.fake.asked >= before + 3; }));
  rig.fake.listed = {kA, kB};
  check("missing: second pass", waitFor([&] { return rig.fake.chunks(kA) == 2; }));
  rig.fake.hold(kA, 20 * kMb);
  run(400);
  check("missing is no sign of having been awake", rig.fake.chunks(kA) == 2);

  // For ever: bounded, and found by a later look.
  Rig never;
  never.swap->onTabFrozen(QUuid::createUuid(), kA);
  run(500);
  const int asked = never.fake.asked;
  check("always empty: bounded", asked >= 2 && asked <= 2 * TabSwapController::kMaxMisses);
  run(200);
  check("always empty: given up", never.fake.asked == asked && never.fake.chunks().isEmpty());
  never.fake.listed = {kA};
  never.swap->onTabGone(QUuid::createUuid());  // the awake tab it was shared with
  check("a tab closed: found", waitFor([&] { return never.fake.chunks(kA) == 1; }));
}

void unsafeSwap() {
  Rig rig;
  rig.fake.safety = SwapSafety::ZramTooFull;
  rig.fake.listed = {kA, kB};
  rig.swap->onTabFrozen(QUuid::createUuid(), kA);
  run(600);
  check("never safe: nothing moved", rig.fake.chunks().isEmpty());
  check("never safe: asked once per pass", rig.fake.safetyAsked == 4);

  Rig turns;
  turns.fake.hold(kA, 320 * kMb);
  turns.fake.listed = {kA};
  turns.fake.slow = true;
  turns.swap->onTabFrozen(QUuid::createUuid(), kA);
  check("turns unsafe: a chunk is running", waitFor([&] { return turns.fake.inChunk.load(); }));
  turns.fake.safety = SwapSafety::DiskPreferred;
  turns.fake.slow = false;
  run(100);
  check("turns unsafe: stopped", turns.fake.chunks(kA) == 1);
}

void unsupported() {
  Rig rig;
  rig.fake.result(kA, Chunk::Unsupported);
  rig.fake.listed = {kA, kB};
  const QUuid tab = QUuid::createUuid();
  rig.swap->onProcessStarted(kA);
  rig.swap->onTabFrozen(tab, kA);
  check("unsupported: tried", waitFor([&] { return rig.swap->isOff(); }));
  const int asked = rig.fake.asked;
  rig.swap->onTabAwake(tab);
  rig.swap->onTabFrozen(tab, kB);
  rig.swap->onTabGone(QUuid::createUuid());
  rig.swap->onProcessStarted(kB);
  run(300);
  check("unsupported: never again", rig.fake.chunks().size() == 1 && rig.fake.asked == asked);
  check("unsupported: no more groups", !rig.fake.adopted.contains(kB));
  rig.swap->onProcessGone(kA);
  check("unsupported: groups still removed", waitFor([&] { return rig.fake.forgotten().contains(kA); }));
  rig.swap->onSessionLost();
  rig.swap->onTabFrozen(tab, kB);
  run(200);
  check("unsupported: also after a host restart", rig.swap->isOff() && rig.fake.chunks().size() == 1);
}

void eightTabs() {
  Rig rig;
  QList<qint64> pids;
  for (qint64 pid = 2000; pid < 2008; ++pid) pids.append(pid);
  rig.fake.listed = pids;
  for (const qint64 pid : std::as_const(pids)) {
    rig.fake.hold(pid, 90 * kMb);
    rig.swap->onTabFrozen(QUuid::createUuid(), pid);
  }
  check("eight tabs: all moved", waitFor([&] { return rig.fake.chunks().size() == 24; }));
  const QList<qint64> chunks = rig.fake.chunks();
  bool inOrder = true;
  QSet<qint64> seen;
  for (qsizetype i = 0; i < chunks.size(); i += 3) {
    inOrder = inOrder && chunks.value(i) == chunks.value(i + 1) && chunks.value(i) == chunks.value(i + 2);
    seen.insert(chunks.at(i));
  }
  check("eight tabs: one process after the other", inOrder && seen.size() == 8);
  check("eight tabs: one round, one question per chunk", rig.fake.asked == 24);
}

void boundedPass() {
  // The process allocates as fast as memory is moved.
  Rig rig;
  rig.fake.listed = {kA};
  rig.fake.hold(kA, 100 * kMb);
  rig.fake.result(kA, Chunk::Reclaimed);
  rig.swap->onTabFrozen(QUuid::createUuid(), kA);
  check("endless memory: moved", waitFor([&] { return rig.fake.chunks(kA) == 4; }));
  run(60);
  check("endless memory: what it held at the start, in 32 MB", rig.fake.chunks(kA) == 4);

  Rig unknown;
  unknown.fake.listed = {kA};
  unknown.fake.unreadable(true);
  unknown.fake.result(kA, Chunk::Reclaimed);
  unknown.swap->onTabFrozen(QUuid::createUuid(), kA);
  check("unknown size: moved", waitFor([&] { return unknown.fake.chunks(kA) == TabSwapController::kMaxChunks; }));
  run(60);
  check("unknown size: bounded", unknown.fake.chunks(kA) == TabSwapController::kMaxChunks);

  Rig small;
  small.fake.listed = {kA};
  small.fake.hold(kA, 3 * kMb);
  small.swap->onTabFrozen(QUuid::createUuid(), kA);
  run(500);
  check("nothing worth moving: no chunk", small.fake.safetyAsked == 2 && small.fake.chunks().isEmpty());

  Rig gone;
  gone.fake.listed = {kA};
  gone.fake.result(kA, Chunk::Gone);
  gone.swap->onTabFrozen(QUuid::createUuid(), kA);
  run(500);
  check("not in its group: tried once", gone.fake.chunks(kA) == 1 && !gone.swap->isOff());
}

void hostThatDoesNotAnswer() {
  QList<Answer> kept;
  Rig rig;
  rig.fake.answer = [&](Answer done) { kept.append(std::move(done)); };
  const QUuid tab = QUuid::createUuid();
  rig.swap->onTabFrozen(tab, kA);
  run(1500);
  const qsizetype asked = kept.size();
  check("no answer: asked again, bounded", asked >= 2 && asked <= 2 * TabSwapController::kMaxMisses);
  for (const Answer &late : std::as_const(kept)) late({kA});
  run(50);
  check("late answers do not count", rig.fake.chunks().isEmpty());
  kept.clear();
  rig.swap->onTabAwake(tab);
  rig.swap->onTabFrozen(tab, kA);
  check("asked after the next freeze", waitFor([&] { return kept.size() == 1; }));
  const Answer once = kept.first();
  rig.fake.hold(kA, 320 * kMb);
  once({kA});
  once({kA});
  run(50);
  check("an answer given twice counts once", rig.fake.chunks(kA) == 1);

  // The answer to a round that a waking tab ended comes during the next one.
  rig.swap->onTabAwake(tab);
  run(5);
  rig.swap->onTabFrozen(tab, kA);
  kept.clear();
  check("old answer: first question", waitFor([&] { return kept.size() == 1; }));
  rig.swap->onTabAwake(tab);
  rig.swap->onTabFrozen(tab, kA);
  check("old answer: second question", waitFor([&] { return kept.size() == 2; }));
  kept.first()({kA});
  run(20);
  check("old answer does not count", rig.fake.chunks(kA) == 1);

  // GeckoSession answers from its destructor, when the controller is gone.
  rig.swap->onTabAwake(tab);
  rig.swap->onTabFrozen(tab, kA);
  kept.clear();
  check("asked again", waitFor([&] { return !kept.isEmpty(); }));
  rig.swap.reset();
  for (const Answer &late : std::as_const(kept)) late({});
  for (const Answer &late : std::as_const(kept)) late({kA});
  run(20);
  check("answers after the controller's end", rig.fake.chunks(kA) == 1);
  bool first = true;
  Rig queued;
  queued.fake.answer = [&](Answer done) {
    if (std::exchange(first, false)) done({kA});  // from inside the call
  };
  queued.swap->onTabFrozen(tab, kA);
  check("answer from inside the call", waitFor([&] { return queued.fake.chunks(kA) == 1; }));
}

void processGroups() {
  Rig rig;
  // Adoption does not wait for the worker.
  rig.fake.listed = {kA};
  rig.fake.slow = true;
  rig.swap->onProcessStarted(kA);
  check("adopted at once", rig.fake.adopted == QList<qint64>{kA});
  rig.swap->onTabFrozen(QUuid::createUuid(), kA);
  check("groups: a chunk is running", waitFor([&] { return rig.fake.inChunk.load(); }));
  QElapsedTimer timer;
  timer.start();
  rig.swap->onProcessStarted(kB);
  check("adopted during a chunk", rig.fake.adopted == QList<qint64>{kA, kB} && timer.elapsed() < 1000);
  // Removal waits for the chunk, on the worker.
  rig.fake.occupied(kA, 3);
  rig.swap->onProcessGone(kA);
  run(30);
  check("not removed during a chunk", rig.fake.forgetCalls() == 0 && rig.fake.inChunk);
  rig.fake.slow = false;
  check("removed once the process has ended", waitFor([&] { return rig.fake.forgotten() == QList<qint64>{kA}; }));
  check("removal was tried again", rig.fake.forgetCalls() == 4);

  // The number comes back before the old group is gone.
  rig.fake.occupied(kB, 2);
  rig.swap->onProcessGone(kB);
  check("reuse: first attempt", waitFor([&] { return rig.fake.forgetCalls() == 5; }));
  rig.swap->onProcessStarted(kB);
  run(100);
  check("reuse: the new process keeps its group", rig.fake.forgetCalls() <= 6 && !rig.fake.forgotten().contains(kB));

  // A new process takes a number that is being worked on, or is next.
  auto onePass = shortTiming();
  onePass.secondPassMs = 60'000;
  Rig reused(onePass);
  reused.fake.listed = {kA, kB, kFrame};
  for (const qint64 pid : {kA, kB}) reused.fake.result(pid, Chunk::Reclaimed);  // never exhausted
  reused.fake.slow = true;
  reused.swap->onTabFrozen(QUuid::createUuid(), kA);  // one tab: all three in one round
  check("reuse in a round: a chunk is running", waitFor([&] { return reused.fake.inChunk.load(); }));
  reused.swap->onProcessStarted(kA);
  reused.swap->onProcessStarted(kB);
  reused.fake.slow = false;
  check("reuse in a round: the others are served", waitFor([&] { return reused.fake.chunks(kFrame) == 1; }));
  check("reuse in a round: the old work is dropped", reused.fake.chunks(kA) == 1 && reused.fake.chunks(kB) == 0);
  const int asked = reused.fake.asked;
  run(60);
  check("reuse in a round: it ends", reused.fake.asked == asked && reused.fake.chunks().size() == 2);

  Rig stuck;
  stuck.fake.occupied(kA, 1000);
  stuck.swap->onProcessStarted(kA);
  stuck.swap->onProcessGone(kA);
  run(1300);  // the last attempt after 0.5 s, one more would come after 1 s
  check("never ends: bounded", stuck.fake.forgetCalls() == TabSwapController::kMaxRemovals);

  Rig refused;
  refused.fake.adopts = false;
  refused.fake.listed = {kA};
  refused.fake.result(kA, Chunk::Gone);
  refused.swap->onProcessStarted(kA);
  check("not adopted: an empty group is cleared", waitFor([&] { return refused.fake.forgotten().contains(kA); }));
  refused.swap->onTabFrozen(QUuid::createUuid(), kA);
  run(200);
  check("not adopted: harmless", !refused.swap->isOff() && refused.fake.chunks(kA) == 1);
}

void lostHost() {
  Rig rig;
  rig.fake.listed = {kA, kB};
  rig.fake.hold(kA, 320 * kMb);
  rig.fake.slow = true;
  const QUuid tab = QUuid::createUuid();
  for (const qint64 pid : {kA, kB, kFrame}) rig.swap->onProcessStarted(pid);
  rig.swap->onTabFrozen(tab, kA);
  check("host lost: a chunk is running", waitFor([&] { return rig.fake.inChunk.load(); }));
  rig.swap->onSessionLost();
  rig.swap->onSessionLost();  // disconnected, then hostExited
  rig.fake.slow = false;
  check("host lost: every group removed", waitFor([&] { return rig.fake.forgotten().size() == 3; }));
  const int asked = rig.fake.asked;
  run(300);
  check("host lost: nothing more", rig.fake.chunks().size() == 1 && rig.fake.asked == asked);
  // The next host, with the same numbers.
  rig.swap->onProcessStarted(kA);
  rig.fake.listed = {kA};
  rig.fake.hold(kA, 20 * kMb);
  rig.swap->onTabFrozen(tab, kA);
  check("next host: first pass", waitFor([&] { return rig.fake.chunks(kA) == 2; }));
  rig.fake.hold(kA, 20 * kMb);
  check("next host: second pass", waitFor([&] { return rig.fake.chunks(kA) == 3; }));
}

void shutdown() {
  Fake fake;
  auto swap = std::make_unique<TabSwapController>(fake.backend(), shortTiming());
  fake.listed = {kA, kB};
  fake.hold(kA, 320 * kMb);
  fake.hold(kB, 320 * kMb);
  fake.slow = true;
  swap->onProcessStarted(kFrame);
  swap->onTabFrozen(QUuid::createUuid(), kA);
  check("exit: a chunk is running", waitFor([&] { return fake.inChunk.load(); }));
  swap->onProcessGone(kFrame);
  std::unique_ptr<QThread> release(QThread::create([&] {
    QThread::msleep(50);
    fake.slow = false;
  }));
  release->start();
  swap.reset();
  check("exit: waited for the running chunk", !fake.inChunk);
  release->wait();
  const qsizetype chunks = fake.chunks().size();
  run(150);
  check("exit: one chunk at most", chunks == 1 && fake.chunks().size() == 1);

  // Never used.
  Fake idle;
  std::make_unique<TabSwapController>(idle.backend()).reset();
  check("exit: idle", idle.asked == 0 && idle.safetyAsked == 0);
}

}  // namespace

int main(int argc, char *argv[]) {
  ::prctl(PR_SET_DUMPABLE, 0);  // no core file, whatever goes wrong
  QCoreApplication app(argc, argv);
  constants();
  twoPasses();
  processesOnlyTheHostKnows();
  framesAfterAWake();
  pausing();
  wakingInTime();
  wakingDuringAPass();
  askedBeforeEachChunk();
  missingAnswers();
  unsafeSwap();
  unsupported();
  eightTabs();
  boundedPass();
  hostThatDoesNotAnswer();
  processGroups();
  lostHost();
  shutdown();
  if (failures) std::fprintf(stderr, "%d check(s) failed\n", failures);
  return failures ? 1 : 0;
}
