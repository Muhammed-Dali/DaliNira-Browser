#pragma once

#include <QApplication>
#include <QElapsedTimer>
#include <QList>
#include <QPoint>
#include <QSize>
#include <QWidget>
#include <QWindow>

#include <algorithm>
#include <limits>

namespace dalinira::layout {

// What the side panel's and the top bar's auto-hide share, so both feel the
// same: how long the pointer may be away before they hide, how far away
// counts as clearly gone, and how fast they slide.
inline constexpr int kAutoHideDelayMs = 300;
inline constexpr int kAutoHideLeaveSlackPx = 32;
inline constexpr int kAutoHideSlideMs = 150;
// Brought by a pointer that left the window over the part's own edge: how
// long it waits for the pointer to come back.
inline constexpr int kAutoHideExitMs = 1500;

// On a native overlay that belongs to the page (split view's frame and
// dividers): the window's revealed top bar lies above it.
inline constexpr char kPageOverlayProperty[] = "daliniraPageOverlay";

// Set and cleared at once on a window whose move the window manager took over.
inline constexpr char kWindowMoveProperty[] = "daliniraWindowMove";

// Lets the window manager move `window` (snapping, tiling, restoring). From
// here on the window sees no pointer events until the move ends, so the
// auto-hiding top bar is told: it must not slide away under the hand.
inline bool startWindowMove(QWidget *window) {
  if (!window || !window->windowHandle() || !window->windowHandle()->startSystemMove()) return false;
  window->setProperty(kWindowMoveProperty, true);
  window->setProperty(kWindowMoveProperty, QVariant());
  return true;
}

// A menu (context menu, a popup) or a pressed button means the user is still
// working: an auto-hiding part must not slide away under them.
inline bool userBusyElsewhere() {
  return QApplication::activePopupWidget() != nullptr || QApplication::mouseButtons() != Qt::NoButton;
}

// A native Wayland page is a foreign QWindow embedded in the window of `host`
// (createWindowContainer): its pointer moves never reach a QWidget. Widget
// windows are no such page (their QWidget gets the same event).
inline bool isEmbeddedPageWindowOf(const QWidget *host, const QWindow *window) {
  if (!window || !host || window->inherits("QWidgetWindow")) return false;
  const QWindow *topLevel = host->window() ? host->window()->windowHandle() : nullptr;
  if (!topLevel || window == topLevel) return false;
  for (const QWindow *ancestor = window->parent(); ancestor; ancestor = ancestor->parent())
    if (ancestor == topLevel) return true;
  return false;
}

// Is `window` the window of `host` or a part of it (a page, an overlay)?
inline bool isPartOfWindow(const QWidget *host, const QWindow *window) {
  const QWindow *topLevel = host && host->window() ? host->window()->windowHandle() : nullptr;
  for (; topLevel && window; window = window->parent())
    if (window == topLevel) return true;
  return false;
}

// Over which edge did the pointer leave? A window is not told: Wayland reports
// only that the pointer is gone, and a fast pointer was last seen well before
// the edge. So the latest moves are extended: the edge they reach first is the
// one, if the pointer was fast enough to have got there by now. A pointer that
// rested, or was still far away, did not leave by itself (another window came
// in front of it).
class PointerExitTracker {
 public:
  // `pos` in the watched area; `stampMs`: the event's own time, 0 if unknown.
  void add(const QPoint &pos, qint64 stampMs = 0) {
    if (!samples_.isEmpty() && samples_.last().pos == pos) return;  // one move, seen by several widgets
    if (!clock_.isValid()) clock_.start();
    const qint64 at = stampMs > 0 ? stampMs : clock_.elapsed();
    if (!samples_.isEmpty() && (at < samples_.last().at || at - samples_.last().at > kRestMs)) samples_.clear();
    samples_.append({pos, at});
    if (samples_.size() > kSamples) samples_.removeFirst();
    sinceLast_.start();
  }
  void clear() { samples_.clear(); }
  bool isEmpty() const { return samples_.isEmpty(); }

  bool leftThrough(Qt::Edge edge, const QSize &area) const {
    if (samples_.size() < 2 || sinceLast_.elapsed() > kRestMs) return false;
    const Sample &last = samples_.last();
    // The way it went over the last moment, or in its latest step if faster (a flick speeds up).
    int from = int(samples_.size()) - 2;
    while (from > 0 && last.at - samples_[from - 1].at <= kWayMs) --from;
    const Sample &previous = samples_[samples_.size() - 2];
    return reaches(edge, area, samples_[from], last) || reaches(edge, area, previous, last);
  }

 private:
  struct Sample {
    QPoint pos;
    qint64 at = 0;
  };
  static constexpr int kSamples = 12;
  static constexpr int kWayMs = 60;    // moves this recent make the direction
  static constexpr int kRestMs = 250;  // no move for longer: it rested
  static constexpr int kNearPx = 4;    // so close to the edge a slow pointer leaves too
  // Beyond the time since the last move: moves come in steps, and a flick gets faster.
  static constexpr int kAheadMs = 30;
  static constexpr int kLateMs = 40;

  bool reaches(Qt::Edge edge, const QSize &area, const Sample &from, const Sample &to) const {
    constexpr double never = std::numeric_limits<double>::infinity();
    const double ms = double(std::max<qint64>(1, to.at - from.at));
    const double vx = (to.pos.x() - from.pos.x()) / ms, vy = (to.pos.y() - from.pos.y()) / ms;
    const auto time = [&](Qt::Edge side) {
      switch (side) {
        case Qt::TopEdge: return vy < 0 ? to.pos.y() / -vy : never;
        case Qt::BottomEdge: return vy > 0 ? (area.height() - 1 - to.pos.y()) / vy : never;
        case Qt::LeftEdge: return vx < 0 ? to.pos.x() / -vx : never;
        case Qt::RightEdge: return vx > 0 ? (area.width() - 1 - to.pos.x()) / vx : never;
      }
      return never;
    };
    const double needed = time(edge);
    if (needed == never) return false;
    for (const Qt::Edge other : {Qt::TopEdge, Qt::BottomEdge, Qt::LeftEdge, Qt::RightEdge})
      if (other != edge && time(other) < needed) return false;
    const int distance = edge == Qt::TopEdge    ? to.pos.y()
                         : edge == Qt::LeftEdge ? to.pos.x()
                         : edge == Qt::RightEdge ? area.width() - 1 - to.pos.x()
                                                 : area.height() - 1 - to.pos.y();
    if (distance <= kNearPx) return true;
    return needed <= double(std::min<qint64>(sinceLast_.elapsed(), kLateMs) + kAheadMs);
  }

  QList<Sample> samples_;
  QElapsedTimer clock_;
  QElapsedTimer sinceLast_;
};

}  // namespace dalinira::layout
