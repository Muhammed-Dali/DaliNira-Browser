#include "top_bar_auto_hide.h"

#include <QCursor>
#include <QEnterEvent>
#include <QEvent>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QSettings>
#include <QTimer>

#include <algorithm>

namespace dalinira::layout {

namespace {
const QString kTopBarAutoHideKey = QStringLiteral("browser/topBarAutoHide");
}

bool topBarAutoHideEnabled() { return QSettings().value(kTopBarAutoHideKey, false).toBool(); }

void setTopBarAutoHideEnabled(bool enabled) {
  QSettings settings;
  settings.setValue(kTopBarAutoHideKey, enabled);
  settings.sync();
}

QString topBarStateName(TopBarState state) {
  switch (state) {
    case TopBarState::Off: return QStringLiteral("off");
    case TopBarState::Docked: return QStringLiteral("docked");
    case TopBarState::Collapsed: return QStringLiteral("collapsed");
    case TopBarState::Revealed: return QStringLiteral("revealed");
  }
  return QStringLiteral("off");
}

TopBarAutoHideController::TopBarAutoHideController(QWidget *window, QBoxLayout *rootLayout,
                                                   const QList<QWidget *> &rows, QObject *parent)
    : QObject(parent), window_(window), rootLayout_(rootLayout), glance_(0) {
  for (QWidget *row : rows) rows_.append(row);
  hideTimer_ = new QTimer(this);
  hideTimer_->setObjectName(QStringLiteral("topBarHideTimer"));
  hideTimer_->setSingleShot(true);
  hideTimer_->setInterval(kAutoHideDelayMs);
  connect(hideTimer_, &QTimer::timeout, this, [this] {
    if (state_ != TopBarState::Revealed) return;
    // X11 knows where the pointer is; elsewhere (Wayland) the position goes
    // stale once it left the window, and the latest event decides.
    if (pointerOnBar_ && host_ && QGuiApplication::platformName() == QLatin1String("xcb") &&
        !host_->rect().contains(host_->mapFromGlobal(QCursor::pos())))
      pointerOnBar_ = false;
    if (held()) hideTimer_->start();
    else setState(TopBarState::Collapsed, true);
  });
  intentTimer_ = new QTimer(this);
  intentTimer_->setObjectName(QStringLiteral("topBarIntentTimer"));
  intentTimer_->setSingleShot(true);
  intentTimer_->setInterval(kRevealIntentMs);
  connect(intentTimer_, &QTimer::timeout, this, [this] {
    if (state_ != TopBarState::Collapsed || userBusyElsewhere()) return;
    reveal();
    pointerOnBar_ = true;  // the edge is under the bar
    ignoreResting_ = false;
  });
}

int TopBarAutoHideController::barHeight() const {
  return contentLayout_ ? contentLayout_->sizeHint().height() : 0;
}

void TopBarAutoHideController::update(bool enabled, bool pageHides, bool fullScreen) {
  fullScreen_ = fullScreen;
  if (!enabled) {
    if (state_ != TopBarState::Off) detach();
    return;
  }
  if (state_ == TopBarState::Off) attach();
  if (!host_) return;
  if (!pageHides || fullScreen_) exit_.clear();
  if (fullScreen_) {
    // Full screen is never covered; leaving it starts hidden on a website.
    setState(TopBarState::Collapsed, false);
  } else if (!pageHides) {
    setState(TopBarState::Docked, false);
  } else if (state_ == TopBarState::Docked) {
    // The page takes the whole window once, here; the bar stays over it for
    // a moment (which site this is) and then glides away by itself.
    setState(TopBarState::Revealed, false);
    ignoreRestingPointer();
    glance(kTabGlanceMs);
  } else if (state_ == TopBarState::Collapsed && holdProbe_ && holdProbe_()) {
    reveal();
  }
  applyGeometry();
}

void TopBarAutoHideController::attach() {
  if (!window_ || !rootLayout_) return;
  if (!host_) {
    host_ = new QWidget(window_);
    host_->setObjectName(QStringLiteral("topBarOverlay"));
    host_->setAttribute(Qt::WA_ShowWithoutActivating);
    host_->setAttribute(Qt::WA_StyledBackground, true);
    host_->setAutoFillBackground(true);
    host_->setMouseTracking(true);
    content_ = new QWidget(host_);
    content_->setObjectName(QStringLiteral("topBarOverlayContent"));
    content_->setAttribute(Qt::WA_StyledBackground, true);
    content_->setMouseTracking(true);
    contentLayout_ = new QVBoxLayout(content_);
    contentLayout_->setContentsMargins(0, 0, 0, 0);
    contentLayout_->setSpacing(0);
    contentLayout_->setSizeConstraint(QLayout::SetNoConstraint);
    if (native_) {
      host_->setProperty("daliniraNativeOverlay", true);
      host_->winId();
    }
  }
  const QPointer<QWidget> focused = window_->focusWidget();
  for (const auto &row : std::as_const(rows_)) {
    if (!row) continue;
    const bool hidden = row->isHidden();
    rootLayout_->removeWidget(row);
    contentLayout_->addWidget(row);
    row->setVisible(!hidden);
  }
  state_ = TopBarState::Docked;
  if (qApp) qApp->installEventFilter(this);
  emit attachedChanged(true);
  if (focused && containsWidget(focused)) focused->setFocus(Qt::OtherFocusReason);
  applyGeometry();
  host_->raise();
  emit stateChanged(state_);
  emit settled();
}

void TopBarAutoHideController::detach() {
  stopSlide();
  hideTimer_->stop();
  intentTimer_->stop();
  if (qApp) qApp->removeEventFilter(this);
  state_ = TopBarState::Off;
  pointerOnBar_ = false;
  if (revealEdge_) revealEdge_->hide();
  if (rootLayout_ && window_) {
    const QPointer<QWidget> focused = window_->focusWidget();
    const bool focusInBar = focused && containsWidget(focused);
    int index = 0;
    for (const auto &row : std::as_const(rows_)) {
      if (!row) continue;
      const bool hidden = row->isHidden();
      if (contentLayout_) contentLayout_->removeWidget(row);
      rootLayout_->insertWidget(index++, row);
      row->setVisible(!hidden);
    }
    emit attachedChanged(false);
    rootLayout_->setContentsMargins(0, 0, 0, 0);
    if (focusInBar && focused) focused->setFocus(Qt::OtherFocusReason);
  }
  if (host_) host_->hide();
  emit stateChanged(state_);
  emit settled();
}

void TopBarAutoHideController::setState(TopBarState next, bool animated) {
  if (!host_ || state_ == next) return;
  const TopBarState previous = state_;
  state_ = next;
  intentTimer_->stop();
  if (next != TopBarState::Revealed) {
    hideTimer_->stop();
    pointerOnBar_ = false;
    windowMove_ = false;
  }
  if (next == TopBarState::Revealed) hideTimer_->start();
  const bool slides = animated && previous != TopBarState::Docked && next != TopBarState::Docked && window_ &&
                      window_->isVisible();
  if (slides) slideTo(next == TopBarState::Revealed ? barHeight() : 0);
  else stopSlide();
  // The page is given or refused the bar's rows only between docked and
  // hidden: revealing never touches its size.
  applyGeometry();
  if (next != TopBarState::Collapsed) host_->raise();
  emit stateChanged(state_);
  if (!slide_) emit settled();
}

// The rows stay at full size and slide behind the window's top edge: the
// overlay itself is only as tall as the part that shows. (A native overlay
// moved above the window would be seen over what is behind the window.)
void TopBarAutoHideController::place(int shownPx) {
  if (!host_ || !content_ || !window_) return;
  const int height = barHeight();
  shownPx_ = std::clamp(shownPx, 0, height);
  const int width = window_->width();
  if (shownPx_ == 0 && pointerTied_ && host_->isVisible()) {
    // KWin keeps the release that ended a window move to itself and sends
    // every pointer move to the surface the move began on, until the next
    // click. A hidden surface gets made-up positions (0,0); one pixel of it
    // left in the corner gets the true ones, so the edge still works.
    host_->setGeometry(0, 0, 1, 1);
    content_->setGeometry(0, 0, width, height);
    return;
  }
  if (shownPx_ == 0) {
    host_->hide();
    // At their place for whoever asks where a button is while they are hidden.
    host_->setGeometry(0, 0, width, std::max(1, height));
    content_->setGeometry(0, 0, width, height);
    return;
  }
  host_->setGeometry(0, 0, width, shownPx_);
  content_->setGeometry(0, shownPx_ - height, width, height);
  if (host_->isHidden()) host_->show();
}

void TopBarAutoHideController::applyGeometry() {
  if (!host_ || !rootLayout_ || state_ == TopBarState::Off) return;
  const int height = barHeight();
  rootLayout_->setContentsMargins(0, state_ == TopBarState::Docked ? height : 0, 0, 0);
  if (!slide_) place(state_ == TopBarState::Collapsed ? 0 : height);
  updateRevealEdge();
}

void TopBarAutoHideController::slideTo(int shownPx) {
  const int from = host_->isVisible() ? shownPx_ : 0;
  stopSlide();
  auto *animation = new QVariantAnimation(this);
  animation->setDuration(kAutoHideSlideMs);
  animation->setEasingCurve(QEasingCurve::OutCubic);
  animation->setStartValue(from);
  animation->setEndValue(shownPx);
  connect(animation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
    // At least a row of pixels on the way: 0 hides the overlay.
    if (slide_) place(std::max(1, value.toInt()));
  });
  connect(animation, &QVariantAnimation::finished, this, [this] {
    slide_.clear();
    applyGeometry();
    emit settled();
  });
  slide_ = animation;
  animation->start(QAbstractAnimation::DeleteWhenStopped);
}

void TopBarAutoHideController::stopSlide() {
  if (!slide_) return;
  QVariantAnimation *running = slide_;
  slide_.clear();
  running->disconnect(this);
  running->stop();  // DeleteWhenStopped
}

void TopBarAutoHideController::updateRevealEdge() {
  // A Wayland page's pointer moves pass through this process: nothing needs
  // to lie over the page. An X11 page hides them, so a thin native edge gets
  // the pointer's arrival itself.
  if (!native_ || !window_ || QGuiApplication::platformName().startsWith(QLatin1String("wayland"))) return;
  if (state_ != TopBarState::Collapsed || fullScreen_) {
    if (revealEdge_) revealEdge_->hide();
    return;
  }
  if (!revealEdge_) {
    revealEdge_ = new QWidget(window_);
    revealEdge_->setObjectName(QStringLiteral("topBarRevealEdge"));
    revealEdge_->setAttribute(Qt::WA_ShowWithoutActivating);
    revealEdge_->setAutoFillBackground(true);
    revealEdge_->setFocusPolicy(Qt::NoFocus);
    revealEdge_->setMouseTracking(true);
    revealEdge_->setProperty("daliniraNativeOverlay", true);
    revealEdge_->winId();
  }
  revealEdge_->setGeometry(0, 0, window_->width(), kRevealEdgePx);
  revealEdge_->show();
  revealEdge_->raise();
}

// Split view's frame appeared while the bar was already over the page. Wayland
// stacks a window's parts in the order they were shown and has no raise for
// them: shown again, the bar is on top.
void TopBarAutoHideController::raiseOverPageOverlays() {
  raiseQueued_ = false;
  if (state_ != TopBarState::Revealed || !host_ || !host_->isVisible()) return;
  if (QGuiApplication::platformName().startsWith(QLatin1String("wayland"))) {
    // Not under a drag that started on the bar.
    if (QApplication::mouseButtons() != Qt::NoButton) return;
    const QPointer<QWidget> focused = window_ ? window_->focusWidget() : nullptr;
    const bool focusInBar = containsWidget(focused);
    host_->hide();
    host_->show();
    if (focusInBar && focused) focused->setFocus(Qt::OtherFocusReason);
  }
  host_->raise();
}

bool TopBarAutoHideController::containsWidget(const QObject *object) const {
  const auto *widget = qobject_cast<const QWidget *>(object);
  return widget && host_ && (widget == host_ || host_->isAncestorOf(widget));
}

bool TopBarAutoHideController::held() const {
  if (pointerOnBar_ || windowMove_ || !glance_.hasExpired() || userBusyElsewhere()) return true;
  // The address bar (or another field of the bar) has the keyboard, also
  // while another window is in front: a half typed address stays as it is.
  if (window_ && containsWidget(window_->focusWidget())) return true;
  return holdProbe_ && holdProbe_();
}

void TopBarAutoHideController::ignoreRestingPointer() {
  pointerOnBar_ = false;
  ignoreResting_ = true;
  restingAt_.reset();
}

void TopBarAutoHideController::reveal(bool animated) {
  if (fullScreen_) return;
  if (state_ == TopBarState::Collapsed) {
    ignoreRestingPointer();
    setState(TopBarState::Revealed, animated);
  } else if (state_ == TopBarState::Revealed && !animated && slide_) {
    stopSlide();
    applyGeometry();
    emit settled();
  }
}

void TopBarAutoHideController::glance(int ms) {
  if (!isOverlaying() || fullScreen_) return;
  exitGlance_ = false;
  if (glance_.remainingTime() < ms) glance_.setRemainingTime(ms);
  reveal();
}

void TopBarAutoHideController::releaseKeyboard() {
  if (!isOverlaying() || !window_) return;
  if (QWidget *focus = window_->focusWidget(); containsWidget(focus)) focus->clearFocus();
  // The pointer may still rest where the address was picked: not a hold.
  ignoreRestingPointer();
}

bool TopBarAutoHideController::inRevealBand(const QPoint &windowPos) const {
  return window_ && windowPos.y() >= 0 && windowPos.y() < kRevealEdgePx && windowPos.x() >= 0 &&
         windowPos.x() < window_->width();
}

void TopBarAutoHideController::pointerOnBar(const QPoint &globalPos) {
  if (ignoreResting_) {
    if (!restingAt_) restingAt_ = globalPos;
    if ((globalPos - *restingAt_).manhattanLength() < QApplication::startDragDistance()) return;
    ignoreResting_ = false;
  }
  pointerOnBar_ = true;
}

void TopBarAutoHideController::pointerLeftBar() {
  ignoreResting_ = false;
  if (!pointerOnBar_) return;
  pointerOnBar_ = false;
  hideTimer_->start();  // the whole grace from here
}

void TopBarAutoHideController::pointerLeftOverTop() {
  // Not on the way to another application, nor from one in front of this window.
  if (!isOverlaying() || fullScreen_ || windowMove_ || userBusyElsewhere() ||
      !isPartOfWindow(window_, QGuiApplication::focusWindow()))
    return;
  intentTimer_->stop();
  glance(kAutoHideExitMs);
  exitGlance_ = true;
  pointerOnBar_ = false;
  ignoreResting_ = false;  // no pointer rests here: one that comes back holds the bar
}

void TopBarAutoHideController::updateForPointer(const QPoint &globalPos, qint64 stampMs) {
  if (!isOverlaying() || fullScreen_ || !window_) return;
  windowMove_ = false;
  const QPoint pos = window_->mapFromGlobal(globalPos);
  if (!window_->rect().contains(pos)) {
    // Reported from outside (KWin, until the click after a window move).
    const bool overTop = !exit_.isEmpty() && pos.y() < 0 && pos.x() >= 0 && pos.x() < window_->width();
    exit_.clear();
    intentTimer_->stop();
    if (state_ == TopBarState::Revealed) pointerLeftBar();
    if (overTop) pointerLeftOverTop();
    return;
  }
  // A pressed button (a selection, a drag) or a menu is no way to the bar.
  if (userBusyElsewhere()) exit_.clear();
  else exit_.add(pos, stampMs);
  if (exitGlance_) {
    // Back in the window: from here on the usual rules decide.
    exitGlance_ = false;
    glance_.setRemainingTime(0);
  }
  if (state_ == TopBarState::Collapsed) {
    // A selection or a drag passing the edge is not a request for the bar.
    if (!inRevealBand(pos) || userBusyElsewhere()) intentTimer_->stop();
    else if (!intentTimer_->isActive()) intentTimer_->start();
    return;
  }
  const int height = barHeight();
  if (pos.y() >= 0 && pos.y() < height) {
    pointerOnBar(globalPos);
    return;
  }
  const bool wasOnBar = pointerOnBar_;
  pointerLeftBar();
  // Clearly gone into the page: no delay.
  if (wasOnBar && pos.y() > height + kAutoHideLeaveSlackPx && !held()) setState(TopBarState::Collapsed, true);
}

bool TopBarAutoHideController::eventFilter(QObject *watched, QEvent *event) {
  switch (event->type()) {
    case QEvent::Resize:
      if (watched == window_) {
        exit_.clear();
        applyGeometry();
      }
      break;
    case QEvent::Show:
      if (state_ == TopBarState::Revealed && !raiseQueued_ && watched->isWidgetType() &&
          watched->property(kPageOverlayProperty).toBool() && static_cast<QWidget *>(watched)->window() == window_) {
        raiseQueued_ = true;
        QTimer::singleShot(0, this, [this] { raiseOverPageOverlays(); });
      }
      break;
    case QEvent::LayoutRequest:
      // A row came or went (the bookmarks bar): the overlay follows.
      if (watched == content_ && !slide_ && content_->height() != barHeight()) {
        applyGeometry();
        emit settled();
      }
      break;
    case QEvent::Enter:
      if (watched == revealEdge_ && state_ == TopBarState::Collapsed) {
        if (!userBusyElsewhere()) intentTimer_->start();
      } else if (watched == host_ && state_ == TopBarState::Revealed && event->spontaneous()) {
        windowMove_ = false;
        pointerOnBar(static_cast<QEnterEvent *>(event)->globalPosition().toPoint());
      }
      break;
    case QEvent::Leave:
      // The window system's own report, for the page, the bar or the window.
      if (isOverlaying() && watched->isWindowType() && isPartOfWindow(window_, static_cast<QWindow *>(watched))) {
        const bool overTop = window_ && exit_.leftThrough(Qt::TopEdge, window_->size());
        exit_.clear();
        if (overTop) pointerLeftOverTop();
      }
      // X11 hides a page's moves but tells where the pointer went from the edge.
      if (watched == revealEdge_ && window_ && QGuiApplication::platformName() == QLatin1String("xcb")) {
        const QPoint pos = window_->mapFromGlobal(QCursor::pos());
        if (pos.y() < 0 && pos.x() >= 0 && pos.x() < window_->width()) pointerLeftOverTop();
      }
      if (watched == revealEdge_ || watched == window_) intentTimer_->stop();
      if ((watched == host_ || watched == window_) && state_ == TopBarState::Revealed) pointerLeftBar();
      break;
    case QEvent::DynamicPropertyChange:
      if (watched == window_ && window_->property(kWindowMoveProperty).toBool()) {
        windowMove_ = state_ == TopBarState::Revealed;
        pointerTied_ = windowMove_;
      }
      break;
    case QEvent::MouseButtonPress:
      if (pointerTied_ && event->spontaneous()) {
        pointerTied_ = false;
        QTimer::singleShot(0, this, [this] { applyGeometry(); });
      }
      break;
    case QEvent::MouseMove: {
      if (!isOverlaying()) break;
      // Wayland can still send moves with a made-up position to a bar that
      // was hidden under the pointer: no pointer is on a hidden widget.
      if (state_ == TopBarState::Collapsed && host_->isHidden() && containsWidget(watched)) break;
      const auto *widget = qobject_cast<QWidget *>(watched);
      if (widget ? widget->window() == window_ : isEmbeddedPageWindowOf(window_, qobject_cast<QWindow *>(watched)))
        updateForPointer(static_cast<QMouseEvent *>(event)->globalPosition().toPoint(),
                         qint64(static_cast<QMouseEvent *>(event)->timestamp()));
      break;
    }
    default:
      break;
  }
  return QObject::eventFilter(watched, event);
}

}  // namespace dalinira::layout
