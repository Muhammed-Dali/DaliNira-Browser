// SwipeDetector: which scrolling is a sideways swipe, and that one gesture
// gives at most one step, with and without scroll phases. Display-free.
#include "layout/workspace_swipe.h"

#include <iostream>

using dalinira::layout::SwipeDetector;

namespace {

int failures = 0;

#define CHECK(condition)                                                              \
  do {                                                                                \
    if (!(condition)) {                                                               \
      std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #condition "\n"; \
      ++failures;                                                                     \
    }                                                                                 \
  } while (false)

struct Run {
  SwipeDetector detector;
  qint64 now = 1000;
  int steps = 0;     // the sum of all steps
  int count = 0;     // how many steps
  int consumed = 0;  // events kept from the lists
  void send(Qt::ScrollPhase phase, QPoint pixels, QPoint angle = {}, int gapMs = 8) {
    now += gapMs;
    const auto outcome = detector.feed(phase, pixels, angle, now);
    steps += outcome.step;
    count += outcome.step != 0;
    consumed += outcome.consume;
  }
  void swipe(QPoint each, int events) {
    send(Qt::ScrollBegin, {});
    for (int i = 0; i < events; ++i) send(Qt::ScrollUpdate, each);
    send(Qt::ScrollEnd, {});
  }
};

}  // namespace

int main() {
  {
    Run run;  // content pulled to the left: the next one
    run.swipe({-15, 1}, 40);
    CHECK(run.steps == 1 && run.count == 1);
    run.swipe({15, -1}, 40);  // and back
    CHECK(run.steps == 0 && run.count == 2);
    // The momentum after the fingers left belongs to the same swipe.
    const int before = run.consumed;
    for (int i = 0; i < 60; ++i) run.send(Qt::ScrollMomentum, {30, 0});
    CHECK(run.count == 2 && run.consumed == before + 60);
    run.swipe({15, 0}, 10);  // a new swipe counts again, however soon
    CHECK(run.count == 3);
  }
  {
    Run run;  // there and back in one gesture: still one step
    run.send(Qt::ScrollBegin, {});
    for (int i = 0; i < 10; ++i) run.send(Qt::ScrollUpdate, {-20, 0});
    for (int i = 0; i < 40; ++i) run.send(Qt::ScrollUpdate, {20, 0});
    CHECK(run.count == 1 && run.steps == 1);
  }
  {
    Run run;  // up and down is left alone, also with some drift
    run.swipe({4, 15}, 60);
    CHECK(run.count == 0 && run.consumed == 0);
    // Mostly down at first, sideways later: stays a vertical scroll.
    run.send(Qt::ScrollBegin, {});
    for (int i = 0; i < 5; ++i) run.send(Qt::ScrollUpdate, {2, 12});
    for (int i = 0; i < 40; ++i) run.send(Qt::ScrollUpdate, {20, 0});
    run.send(Qt::ScrollEnd, {});
    CHECK(run.count == 0 && run.consumed == 0);
    run.swipe({-15, 12}, 30);  // diagonal, mostly sideways
    CHECK(run.count == 1 && run.steps == 1);
  }
  {
    Run run;  // a touch is not a swipe
    run.swipe({-3, 0}, 5);
    CHECK(run.count == 0);
  }
  {
    Run run;  // no phases: one step per unbroken run of events
    for (int i = 0; i < 100; ++i) run.send(Qt::NoScrollPhase, {-15, 0});
    CHECK(run.count == 1 && run.steps == 1);
    run.send(Qt::NoScrollPhase, {-80, 0}, {}, 1000);
    CHECK(run.count == 2);
    // A wheel that only reports angles: up and down is left alone, a push
    // to the side is one step however long it is held.
    Run wheel;
    for (int i = 0; i < 20; ++i) wheel.send(Qt::NoScrollPhase, {}, {0, 120}, 30);
    CHECK(wheel.count == 0 && wheel.consumed == 0);
    wheel.now += 1000;
    for (int i = 0; i < 20; ++i) wheel.send(Qt::NoScrollPhase, {}, {120, 0}, 30);
    CHECK(wheel.count == 1 && wheel.steps == -1);
  }
  {
    Run run;  // scrolling that began elsewhere does not become a swipe here
    run.detector.ignoreGesture(run.now);
    for (int i = 0; i < 40; ++i) run.send(Qt::ScrollUpdate, {-20, 0});
    for (int i = 0; i < 40; ++i) run.send(Qt::ScrollMomentum, {-20, 0});
    run.detector.ignoreGesture(run.now);
    for (int i = 0; i < 40; ++i) run.send(Qt::NoScrollPhase, {-20, 0});
    CHECK(run.count == 0 && run.consumed == 0);
  }
  if (!failures) std::cout << "PASS sideways swipes give one step per gesture\n";
  return failures ? 1 : 0;
}
