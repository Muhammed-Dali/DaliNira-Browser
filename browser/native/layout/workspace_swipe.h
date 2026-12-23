#pragma once

#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QPointer>

#include <functional>

class QWheelEvent;
class QWidget;
class QWindow;

namespace dalinira::layout {

// Tells a sideways two-finger swipe from ordinary scrolling, one wheel event
// at a time. A gesture is what lies between two ScrollBegin events; devices
// that report no phase have one gesture per unbroken run of events. The
// gesture's dominant axis is settled once, and it gives at most one step.
class SwipeDetector {
 public:
  struct Outcome {
    bool consume = false;  // part of a sideways swipe: nothing else scrolls
    int step = 0;          // +1 next, -1 previous, 0 nothing (yet)
  };
  // `timeMs`: the event's own time, so a busy window does not split a gesture.
  Outcome feed(Qt::ScrollPhase phase, const QPoint &pixelDelta, const QPoint &angleDelta, qint64 timeMs);
  // Scrolling that is going on elsewhere: its remaining events, should they
  // arrive here, are not a swipe.
  void ignoreGesture(qint64 timeMs);
  void reset() { *this = SwipeDetector(); }

 private:
  enum class Axis { Undecided, Sideways, Other };
  void start();

  Axis axis_ = Axis::Other;  // no gesture seen yet
  QPointF travelled_;
  bool stepped_ = false;
  bool timed_ = false;  // lastMs_ holds an event without a phase
  qint64 lastMs_ = 0;
};

// Sideways swipes over the side panel ask for the next or previous
// workspace. While inactive it watches nothing at all.
class WorkspaceSwipe final : public QObject {
  Q_OBJECT
 public:
  WorkspaceSwipe(QWidget *panel, std::function<void(int step)> onSwipe, QObject *parent);
  void setActive(bool active);
  bool isActive() const { return active_; }

 protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

 private:
  bool overPanel(const QWindow *window, const QWheelEvent *event) const;

  QPointer<QWidget> panel_;
  std::function<void(int)> onSwipe_;
  SwipeDetector detector_;
  bool active_ = false;
};

}  // namespace dalinira::layout
