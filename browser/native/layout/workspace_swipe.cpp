#include "workspace_swipe.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QWheelEvent>
#include <QWidget>
#include <QWindow>

#include <utility>

namespace dalinira::layout {

namespace {
constexpr qreal kDecideAxis = 8;    // pixels travelled before the axis is settled
constexpr qreal kStep = 60;         // pixels sideways that make a swipe
constexpr qint64 kRunBreakMs = 250; // without phases: a pause this long ends the gesture
}  // namespace

void SwipeDetector::start() {
  axis_ = Axis::Undecided;
  travelled_ = {};
  stepped_ = false;
}

void SwipeDetector::ignoreGesture(qint64 timeMs) {
  axis_ = Axis::Other;
  timed_ = true;
  lastMs_ = timeMs;
}

SwipeDetector::Outcome SwipeDetector::feed(Qt::ScrollPhase phase, const QPoint &pixelDelta, const QPoint &angleDelta,
                                           qint64 timeMs) {
  if (phase == Qt::ScrollBegin) {
    start();
  } else if (phase == Qt::NoScrollPhase) {
    if (!timed_ || timeMs - lastMs_ > kRunBreakMs) start();
  }
  timed_ = phase == Qt::NoScrollPhase;
  lastMs_ = timeMs;

  // Momentum goes where its gesture went, and never adds to it.
  if (phase != Qt::ScrollMomentum && axis_ != Axis::Other) {
    // Without pixels: a wheel's notch (120) is one swipe; a touchpad's
    // angles are twelve to the pixel.
    travelled_ += !pixelDelta.isNull() ? QPointF(pixelDelta)
                                       : QPointF(angleDelta) / (phase == Qt::NoScrollPhase ? 2.0 : 12.0);
    const qreal sideways = qAbs(travelled_.x());
    const qreal upDown = qAbs(travelled_.y());
    if (axis_ == Axis::Undecided && qMax(sideways, upDown) >= kDecideAxis)
      axis_ = sideways > upDown ? Axis::Sideways : Axis::Other;
  }
  Outcome outcome;
  outcome.consume = axis_ == Axis::Sideways;
  if (outcome.consume && !stepped_ && qAbs(travelled_.x()) >= kStep) {
    stepped_ = true;
    // Qt's deltas already follow the system's natural-scrolling setting:
    // negative moves the content left, towards the next workspace.
    outcome.step = travelled_.x() < 0 ? 1 : -1;
  }
  return outcome;
}

WorkspaceSwipe::WorkspaceSwipe(QWidget *panel, std::function<void(int)> onSwipe, QObject *parent)
    : QObject(parent), panel_(panel), onSwipe_(std::move(onSwipe)) {}

void WorkspaceSwipe::setActive(bool active) {
  if (active_ == active) return;
  active_ = active;
  detector_.reset();
  if (active) qApp->installEventFilter(this);
  else qApp->removeEventFilter(this);
}

bool WorkspaceSwipe::overPanel(const QWindow *window, const QWheelEvent *event) const {
  if (!panel_ || !panel_->isVisible() || QApplication::activePopupWidget()) return false;
  // The topmost widget there, which may have a native window of its own.
  const QWidget *top = panel_->window();
  const QWidget *hit = top->childAt(top->mapFromGlobal(event->globalPosition().toPoint()));
  if (!hit || (hit != panel_ && !panel_->isAncestorOf(hit))) return false;
  for (const QWidget *widget = hit; widget; widget = widget->parentWidget())
    if (widget->windowHandle() == window) return true;
  return false;
}

bool WorkspaceSwipe::eventFilter(QObject *watched, QEvent *event) {
  // At the window, before Qt hands the event to widgets: once per event.
  if (event->type() != QEvent::Wheel || !watched->isWindowType()) return false;
  const auto *wheel = static_cast<QWheelEvent *>(event);
  static const QElapsedTimer clock = [] { QElapsedTimer timer; timer.start(); return timer; }();
  const qint64 now = wheel->timestamp() ? qint64(wheel->timestamp()) : clock.elapsed();
  if (wheel->modifiers() != Qt::NoModifier || !overPanel(static_cast<QWindow *>(watched), wheel)) {
    detector_.ignoreGesture(now);
    return false;
  }
  const auto outcome = detector_.feed(wheel->phase(), wheel->pixelDelta(), wheel->angleDelta(), now);
  if (outcome.consume) event->accept();
  if (outcome.step != 0 && onSwipe_) onSwipe_(outcome.step);
  return outcome.consume;
}

}  // namespace dalinira::layout
