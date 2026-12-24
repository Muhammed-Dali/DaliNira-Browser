#pragma once

#include <QBoxLayout>
#include <QDeadlineTimer>
#include <QList>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QVariantAnimation>
#include <QWidget>

#include <functional>
#include <optional>
#include <utility>

#include "auto_hide.h"

class QTimer;

namespace dalinira::layout {

// "Auto-hide top bar" (profile setting, classic layout, every window): off by
// default.
bool topBarAutoHideEnabled();
void setTopBarAutoHideEnabled(bool enabled);

// Where the classic layout's top bar (tabs, address bar, bookmarks bar) is:
//   Off        the setting has no effect here: the bar is part of the window's
//              layout and this class watches nothing
//   Docked     above the page, taking its own rows (New Tab, Settings and the
//              other internal pages)
//   Collapsed  out of sight; the page has the whole window
//   Revealed   over the page, which is never moved or resized by it
enum class TopBarState { Off, Docked, Collapsed, Revealed };

QString topBarStateName(TopBarState state);

// Hides the rows above the page together and brings them back over it. While
// the setting is in effect the rows live in one overlay of the window (as the
// auto-hiding side panel does); docked, the window's layout leaves its height
// free above the page. Event-driven: the pointer at the window's top edge, or
// the window asking for it (a shortcut, a prompt, another tab). One timer runs
// only while the bar is revealed and decides when it may go.
class TopBarAutoHideController : public QObject {
  Q_OBJECT
 public:
  // The band at the window's top edge that reveals the bar: thin, and only
  // for a pointer that stays there for a moment, so that a button at the top
  // of a page stays easy to hit and passing the edge opens nothing.
  static constexpr int kRevealEdgePx = 2;
  static constexpr int kRevealIntentMs = 80;
  // Shown by itself: another tab, and (longer, to be read) another site.
  static constexpr int kTabGlanceMs = 1500;
  static constexpr int kAddressGlanceMs = 3000;

  // `rows`: the widgets above the page, the first ones of `rootLayout`.
  TopBarAutoHideController(QWidget *window, QBoxLayout *rootLayout, const QList<QWidget *> &rows,
                           QObject *parent = nullptr);

  // A Gecko page is a native window: the bar over it must be one too.
  void setNativeOverlay(bool native) { native_ = native; }
  // Anything of the window that keeps a revealed bar open.
  void setHoldProbe(std::function<bool()> probe) { holdProbe_ = std::move(probe); }

  // The window's state. enabled: the setting, in the classic layout.
  // pageHides: the active tab shows a website.
  void update(bool enabled, bool pageHides, bool fullScreen);

  // Brings a hidden bar back until nothing holds it open. animated false: at
  // its place at once, for something about to be placed under it.
  void reveal(bool animated = true);
  // Shows the bar for at least `ms` without the pointer having asked for it.
  void glance(int ms);
  // The user navigated: the page takes the keyboard.
  void releaseKeyboard();
  // Pointer position (global), also from a page that hides moves from Qt.
  // stampMs: the event's own time, 0 if unknown.
  void updateForPointer(const QPoint &globalPos, qint64 stampMs = 0);

  TopBarState state() const { return state_; }
  bool isAttached() const { return state_ != TopBarState::Off; }
  // Hidden or over the page: the page fills the window.
  bool isOverlaying() const { return state_ == TopBarState::Collapsed || state_ == TopBarState::Revealed; }
  // The overlay's inner widget holding the rows, and their layout.
  QWidget *content() const { return content_; }
  QBoxLayout *contentLayout() const { return contentLayout_; }
  int barHeight() const;

 signals:
  // The rows moved into (true) or out of (false) the overlay.
  void attachedChanged(bool attached);
  void stateChanged(TopBarState state);
  // The bar is at its final place (docked, hidden, or fully revealed) or
  // changed its size.
  void settled();

 protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

 private:
  void attach();
  void detach();
  void setState(TopBarState next, bool animated);
  void place(int shownPx);
  void applyGeometry();
  void slideTo(int shownPx);
  void stopSlide();
  void updateRevealEdge();
  void raiseOverPageOverlays();
  bool held() const;
  bool inRevealBand(const QPoint &windowPos) const;
  void ignoreRestingPointer();
  void pointerOnBar(const QPoint &globalPos);
  void pointerLeftBar();
  // The pointer left the window over its top edge: at once, without the wait
  // at the edge (a panel above the window takes a fast pointer right away).
  void pointerLeftOverTop();
  bool containsWidget(const QObject *object) const;

  QPointer<QWidget> window_;
  QPointer<QBoxLayout> rootLayout_;
  QList<QPointer<QWidget>> rows_;
  QPointer<QWidget> host_;
  QPointer<QWidget> content_;
  QBoxLayout *contentLayout_ = nullptr;
  QPointer<QWidget> revealEdge_;
  QPointer<QVariantAnimation> slide_;
  QTimer *hideTimer_ = nullptr;
  QTimer *intentTimer_ = nullptr;
  std::function<bool()> holdProbe_;
  QDeadlineTimer glance_;
  TopBarState state_ = TopBarState::Off;
  bool native_ = false;
  bool fullScreen_ = false;
  bool raiseQueued_ = false;
  int shownPx_ = 0;
  bool pointerOnBar_ = false;  // from the latest pointer event
  // The bar came by itself: a pointer resting where it appeared does not
  // hold it open until it moves.
  bool ignoreResting_ = false;
  bool pointerTied_ = false;  // Wayland, after a window move: until the next click (see place())
  bool windowMove_ = false;  // the window manager moves the window: no pointer events until it is done
  std::optional<QPoint> restingAt_;
  PointerExitTracker exit_;    // in the window's coordinates
  bool exitGlance_ = false;    // glance_ waits for a pointer that left over the top edge
};

}  // namespace dalinira::layout
