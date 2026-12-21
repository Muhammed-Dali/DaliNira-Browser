#include "navigation_controls_controller.h"
#include "browser_side_panel.h"
#include "browser_layout_controller.h"
#include "core/browser_ui_metrics.h"
#include "i18n/i18n.h"
#include "theme_catalog.h"
#include <QEvent>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QToolButton>
#include <algorithm>
#include <functional>
#include <utility>

namespace dalinira::layout {

namespace {
class CompactTopBarHandle final : public QWidget {
 public:
  CompactTopBarHandle(std::function<int()> currentWidth,
                      std::function<void(int)> onDragWidth,
                      std::function<void()> onDragFinished,
                      std::function<void()> onReset,
                      QWidget *parent = nullptr)
      : QWidget(parent),
        currentWidth_(std::move(currentWidth)),
        onDragWidth_(std::move(onDragWidth)),
        onDragFinished_(std::move(onDragFinished)),
        onReset_(std::move(onReset)) {
    setObjectName(QStringLiteral("compactTopBarSplitterHandle"));
    setFixedSize(8, dalinira::ui::BrowserChromeMetrics::topBarHeight);
    setCursor(Qt::SplitHCursor);
    setAttribute(Qt::WA_Hover, true);
    setMouseTracking(true);
    const QString tip = I18n::text(QStringLiteral("toolbar.compact_resize_handle"));
    setToolTip(tip);
    setAccessibleName(tip);
  }

 protected:
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const bool light = applicationUsesLightTheme();
    QColor color = light ? QColor(38, 52, 66, hovered_ || dragging_ ? 165 : 64)
                         : QColor(220, 228, 240, hovered_ || dragging_ ? 180 : 68);
    if (dragging_) {
      color = dalinira::theme::resolveActiveTheme(light).accent;
    }
    const qreal barW = (hovered_ || dragging_) ? 3.0 : 2.0;
    const qreal barH = 18.0;
    const QRectF barRect((width() - barW) / 2.0, (height() - barH) / 2.0, barW, barH);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawRoundedRect(barRect, barW / 2.0, barW / 2.0);
  }

  void enterEvent(QEnterEvent *event) override {
    hovered_ = true;
    update();
    QWidget::enterEvent(event);
  }

  void leaveEvent(QEvent *event) override {
    hovered_ = false;
    update();
    QWidget::leaveEvent(event);
  }

  void mousePressEvent(QMouseEvent *event) override {
    if (event->button() == Qt::LeftButton) {
      dragging_ = true;
      dragStartGlobalX_ = qRound(event->globalPosition().x());
      dragStartWidth_ = currentWidth_ ? currentWidth_() : kMinCompactTopBarAddressWidth;
      grabMouse();
      update();
      event->accept();
      return;
    }
    QWidget::mousePressEvent(event);
  }

  void mouseMoveEvent(QMouseEvent *event) override {
    if (dragging_) {
      // The address section is right of the handle: dragging left widens it.
      const int delta = qRound(event->globalPosition().x()) - dragStartGlobalX_;
      if (onDragWidth_) onDragWidth_(dragStartWidth_ - delta);
      event->accept();
      return;
    }
    QWidget::mouseMoveEvent(event);
  }

  void mouseReleaseEvent(QMouseEvent *event) override {
    if (dragging_ && event->button() == Qt::LeftButton) {
      dragging_ = false;
      if (mouseGrabber() == this) releaseMouse();
      if (onDragFinished_) onDragFinished_();
      update();
      event->accept();
      return;
    }
    QWidget::mouseReleaseEvent(event);
  }

  void mouseDoubleClickEvent(QMouseEvent *event) override {
    if (event->button() == Qt::LeftButton) {
      if (dragging_) {
        dragging_ = false;
        if (mouseGrabber() == this) releaseMouse();
      }
      if (onReset_) onReset_();
      update();
      event->accept();
      return;
    }
    QWidget::mouseDoubleClickEvent(event);
  }

 private:
  std::function<int()> currentWidth_;
  std::function<void(int)> onDragWidth_;
  std::function<void()> onDragFinished_;
  std::function<void()> onReset_;
  bool hovered_ = false;
  bool dragging_ = false;
  int dragStartGlobalX_ = 0;
  int dragStartWidth_ = kMinCompactTopBarAddressWidth;
};

void repolish(QWidget *widget) {
  if (!widget || !widget->style()) return;
  widget->style()->unpolish(widget);
  widget->style()->polish(widget);
}
}  // namespace

NavigationControlsController::NavigationControlsController(Controls controls, BrowserSidePanel *panel,
    BrowserLayoutController *layout, QObject *parent)
    : QObject(parent),
      controls_(controls),
      sidePanel_(panel),
      layoutController_(layout),
      preferredCompactAddressWidth_(compactTopBarAddressWidth()) {
  if (controls_.topBar) {
    controls_.topBar->installEventFilter(this);
  }
}

void NavigationControlsController::setInSidePanel(bool inSidePanel, bool fullScreen) {
  if (inSidePanel) {
    setPlacement(Placement::SidePanel, fullScreen);
  } else if (placement_ == Placement::SidePanel) {
    setPlacement(Placement::ClassicToolbar, fullScreen);
  }
}

void NavigationControlsController::setCompactTopBar(bool compact, bool fullScreen) {
  if (placement_ == Placement::SidePanel) return;
  setPlacement(compact ? Placement::CompactTopBar : Placement::ClassicToolbar, fullScreen);
}

void NavigationControlsController::setPlacement(Placement placement, bool fullScreen) {
  auto *navLayout = controls_.navigationBar ? qobject_cast<QHBoxLayout *>(controls_.navigationBar->layout()) : nullptr;
  if (!sidePanel_ || !navLayout || !controls_.topBar || !controls_.address || !controls_.back ||
      !controls_.forward || !controls_.reload || !controls_.bookmark || !controls_.menu ||
      !controls_.minimize || !controls_.maximize || !controls_.close || !controls_.captions) return;
  auto *topLayout = qobject_cast<QHBoxLayout *>(controls_.topBar->layout());
  QWidget *strip = layoutController_ ? layoutController_->windowControlsStrip() : nullptr;
  auto *stripLayout = strip ? qobject_cast<QHBoxLayout *>(strip->layout()) : nullptr;
  if (!topLayout || !stripLayout) return;
  if (placement == placement_) {
    if (placement_ == Placement::CompactTopBar) {
      controls_.navigationBar->hide();
      updateCompactAddressWidth();
    } else if (placement_ == Placement::ClassicToolbar) {
      controls_.navigationBar->setVisible(!fullScreen);
    }
    return;
  }

  const bool addressFocused = controls_.address->hasFocus();
  const Placement previous = placement_;
  // Normalize back to the canonical ClassicToolbar layout first so transitions
  // between SidePanel and CompactTopBar never drift out of sync.
  if (previous == Placement::SidePanel) {
    leaveSidePanel(placement == Placement::ClassicToolbar && !fullScreen);
  } else if (previous == Placement::CompactTopBar) {
    leaveCompactTopBar(placement == Placement::ClassicToolbar && !fullScreen);
  }

  placement_ = Placement::ClassicToolbar;

  if (placement == Placement::SidePanel) {
    enterSidePanel();
    placement_ = Placement::SidePanel;
  } else if (placement == Placement::CompactTopBar) {
    enterCompactTopBar();
    placement_ = Placement::CompactTopBar;
    updateCompactAddressWidth();
  }

  if (addressFocused) {
    if (placement_ == Placement::SidePanel && layoutController_) layoutController_->revealForKeyboard();
    controls_.address->setFocus(Qt::OtherFocusReason);
  }
}

void NavigationControlsController::enterSidePanel() {
  auto *navLayout = qobject_cast<QHBoxLayout *>(controls_.navigationBar->layout());
  auto *topLayout = qobject_cast<QHBoxLayout *>(controls_.topBar->layout());
  QWidget *strip = layoutController_ ? layoutController_->windowControlsStrip() : nullptr;
  auto *stripLayout = strip ? qobject_cast<QHBoxLayout *>(strip->layout()) : nullptr;
  if (!navLayout || !topLayout || !stripLayout) return;

  const QList<QToolButton *> leading{controls_.back, controls_.forward, controls_.reload, controls_.bookmark};
  using Metrics = dalinira::ui::BrowserChromeMetrics;
  topLayout->setContentsMargins(Metrics::spacingMedium, 0, 0, 0);
  topLayout->setSpacing(Metrics::spacingSmall);
  // Zen's compact mode: no window-wide strip above the page. The caption
  // box (same cells as in the classic tab row) moves to the end of the
  // window controls strip, revealed from the window's top edge.
  topLayout->removeWidget(controls_.captions);
  stripLayout->addWidget(controls_.captions, 0, Qt::AlignTop | Qt::AlignRight);
  controls_.captions->show();
  // Discover all feature controls in toolbar order, including optional ones.
  featureControls_.clear();
  for (int i = 0; i < navLayout->count(); ++i) {
    QWidget *widget = navLayout->itemAt(i)->widget();
    if (widget && widget != controls_.address && widget != controls_.menu &&
        !leading.contains(qobject_cast<QToolButton *>(widget))) featureControls_.append(widget);
  }
  for (QToolButton *button : leading) {
    navLayout->removeWidget(button);
    button->setFixedSize(Metrics::sidePanelButtonSize, Metrics::sidePanelButtonSize);
    button->setIconSize(QSize(Metrics::sidePanelIconSize, Metrics::sidePanelIconSize));
  }
  controls_.bookmark->setIconSize(QSize(20, 20));
  navLayout->removeWidget(controls_.menu);
  controls_.menu->setFixedSize(Metrics::sidePanelButtonSize, Metrics::sidePanelButtonSize);
  sidePanel_->setChromeControls({controls_.back, controls_.forward, controls_.reload, controls_.bookmark}, {controls_.menu});
  navLayout->removeWidget(controls_.address);
  controls_.address->setMinimumWidth(0);
  controls_.address->setMaximumWidth(QWIDGETSIZE_MAX);
  controls_.address->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  controls_.address->setFixedHeight(Metrics::sidePanelAddressHeight);
  controls_.address->setProperty("sidePanel", true);
  repolish(controls_.address);
  sidePanel_->setAddressControl(controls_.address);
  for (QWidget *control : std::as_const(featureControls_)) {
    navLayout->removeWidget(control);
    if (auto *button = qobject_cast<QToolButton *>(control)) {
      button->setFixedSize(Metrics::sidePanelButtonSize, Metrics::sidePanelButtonSize);
      button->setIconSize(QSize(Metrics::sidePanelIconSize, Metrics::sidePanelIconSize));
      if (button->accessibleName().isEmpty()) button->setAccessibleName(button->toolTip());
    }
  }
  sidePanel_->setFeatureControls(featureControls_);
  controls_.navigationBar->hide();
}

void NavigationControlsController::leaveSidePanel(bool showNavBar) {
  auto *navLayout = qobject_cast<QHBoxLayout *>(controls_.navigationBar->layout());
  auto *topLayout = qobject_cast<QHBoxLayout *>(controls_.topBar->layout());
  QWidget *strip = layoutController_ ? layoutController_->windowControlsStrip() : nullptr;
  auto *stripLayout = strip ? qobject_cast<QHBoxLayout *>(strip->layout()) : nullptr;
  if (!navLayout || !topLayout || !stripLayout) return;

  using Metrics = dalinira::ui::BrowserChromeMetrics;
  topLayout->setContentsMargins(Metrics::spacingMedium, 0, 0, 0);
  topLayout->setSpacing(Metrics::spacingSmall);
  sidePanel_->setChromeControls({}, {});
  sidePanel_->setAddressControl(nullptr);
  sidePanel_->setFeatureControls({});
  // Back to the top bar's last place (after the tab strip), as built.
  stripLayout->removeWidget(controls_.captions);
  controls_.captions->setParent(controls_.topBar);
  topLayout->addWidget(controls_.captions, 0, Qt::AlignTop | Qt::AlignRight);
  controls_.captions->show();
  for (QToolButton *button : {controls_.back, controls_.forward, controls_.reload, controls_.bookmark, controls_.menu}) {
    button->setParent(controls_.navigationBar);
    button->setFixedSize(Metrics::navigationButtonSize, Metrics::navigationButtonSize);
    button->setIconSize(QSize(Metrics::navigationIconSize, Metrics::navigationIconSize));
    button->show();
  }
  controls_.bookmark->setIconSize(QSize(24, 24));
  controls_.address->setParent(controls_.navigationBar);
  controls_.address->setMinimumWidth(0);
  controls_.address->setMaximumWidth(1100);
  controls_.address->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  controls_.address->setFixedHeight(Metrics::omniboxHeight);
  controls_.address->setProperty("sidePanel", false);
  repolish(controls_.address);
  navLayout->insertWidget(0, controls_.back);
  navLayout->insertWidget(1, controls_.forward);
  navLayout->insertWidget(2, controls_.reload);
  // The two flexible spacers that centre the address field (one before the
  // bookmark button, one after the field) never leave this layout: the
  // leading one is item 3 once the three navigation buttons are back.
  navLayout->insertWidget(4, controls_.bookmark);
  navLayout->insertWidget(5, controls_.address, 10);
  controls_.address->show();
  for (QWidget *control : std::as_const(featureControls_)) {
    const bool hidden = control->isHidden();
    control->setParent(controls_.navigationBar);
    if (auto *button = qobject_cast<QToolButton *>(control)) {
      button->setFixedSize(Metrics::navigationButtonSize, Metrics::navigationButtonSize);
      button->setIconSize(QSize(Metrics::navigationIconSize, Metrics::navigationIconSize));
    }
    navLayout->addWidget(control);
    control->setVisible(!hidden);
  }
  featureControls_.clear();
  navLayout->addWidget(controls_.menu);
  controls_.navigationBar->setVisible(showNavBar);
}

void NavigationControlsController::enterCompactTopBar() {
  auto *navLayout = qobject_cast<QHBoxLayout *>(controls_.navigationBar->layout());
  auto *topLayout = qobject_cast<QHBoxLayout *>(controls_.topBar->layout());
  if (!navLayout || !topLayout) return;

  const QList<QToolButton *> leading{controls_.back, controls_.forward, controls_.reload, controls_.bookmark};
  using Metrics = dalinira::ui::BrowserChromeMetrics;
  topLayout->setContentsMargins(Metrics::spacingMedium, 0, 0, 0);
  topLayout->setSpacing(Metrics::spacingSmall);
  preferredCompactAddressWidth_ = compactTopBarAddressWidth();

  // Discover all feature controls in toolbar order, including optional ones.
  featureControls_.clear();
  for (int i = 0; i < navLayout->count(); ++i) {
    QWidget *widget = navLayout->itemAt(i)->widget();
    if (widget && widget != controls_.address && widget != controls_.menu &&
        !leading.contains(qobject_cast<QToolButton *>(widget))) {
      featureControls_.append(widget);
    }
  }

  // One row: [tab search][workspace][tabs…][+] | handle | [← → ⟳ ☆][address]
  // [features][menu][captions]. The tabs keep the left side; the handle, the
  // navigation buttons and the address field follow the tab strip.
  constexpr int kCompactButtonSize = 28;
  constexpr int kCompactIconSize = 18;
  topLayout->setContentsMargins(Metrics::spacingSmall, 0, 0, 0);
  topLayout->setSpacing(2);
  const int stripIndex = controls_.tabStrip ? topLayout->indexOf(controls_.tabStrip) : -1;
  int insertAt = stripIndex >= 0 ? stripIndex + 1 : 0;
  if (!compactHandle_) {
    compactHandle_ = new CompactTopBarHandle(
        [this] { return controls_.address ? controls_.address->width() : kMinCompactTopBarAddressWidth; },
        [this](int width) { applyDraggedAddressWidth(width); },
        [this] { persistCompactAddressWidth(); },
        [this] { setPreferredCompactAddressWidth(0, true); },
        controls_.topBar);
  }
  compactHandle_->setParent(controls_.topBar);
  topLayout->insertWidget(insertAt++, compactHandle_, 0, Qt::AlignVCenter);
  compactHandle_->show();
  for (QToolButton *button : leading) {
    navLayout->removeWidget(button);
    button->setParent(controls_.topBar);
    button->setFixedSize(kCompactButtonSize, kCompactButtonSize);
    button->setIconSize(QSize(kCompactIconSize, kCompactIconSize));
    button->setProperty("compactToolbarButton", true);
    repolish(button);
    topLayout->insertWidget(insertAt++, button, 0, Qt::AlignVCenter);
    button->show();
  }
  controls_.bookmark->setIconSize(QSize(20, 20));

  navLayout->removeWidget(controls_.address);
  controls_.address->setParent(controls_.topBar);
  controls_.address->setFixedHeight(Metrics::omniboxHeight);
  controls_.address->setMinimumWidth(kMinCompactTopBarAddressWidth);
  // The address field has a fixed width (set in updateCompactAddressWidth);
  // the tab strip takes the rest of the row.
  controls_.address->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  controls_.address->setProperty("compactTopBar", true);
  repolish(controls_.address);
  topLayout->insertWidget(insertAt++, controls_.address, 0, Qt::AlignVCenter);
  controls_.address->show();
  if (controls_.tabStrip) {
    controls_.tabStrip->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    controls_.tabStrip->setMinimumWidth(60);
  }

  // Move feature controls and main menu right before the caption box.
  int rightInsertAt = topLayout->indexOf(controls_.captions);
  if (rightInsertAt < 0) rightInsertAt = topLayout->count();
  for (QWidget *control : std::as_const(featureControls_)) {
    const bool hidden = control->isHidden();
    navLayout->removeWidget(control);
    control->setParent(controls_.topBar);
    if (auto *button = qobject_cast<QToolButton *>(control)) {
      button->setFixedSize(kCompactButtonSize, kCompactButtonSize);
      button->setIconSize(QSize(kCompactIconSize, kCompactIconSize));
      button->setProperty("compactToolbarButton", true);
      repolish(button);
    }
    topLayout->insertWidget(rightInsertAt++, control, 0, Qt::AlignVCenter);
    control->setVisible(!hidden);
  }

  navLayout->removeWidget(controls_.menu);
  controls_.menu->setParent(controls_.topBar);
  controls_.menu->setFixedSize(kCompactButtonSize, kCompactButtonSize);
  controls_.menu->setIconSize(QSize(kCompactIconSize, kCompactIconSize));
  controls_.menu->setProperty("compactToolbarButton", true);
  repolish(controls_.menu);
  topLayout->insertWidget(rightInsertAt++, controls_.menu, 0, Qt::AlignVCenter);
  controls_.menu->show();

  controls_.topBar->setProperty("compactMode", true);
  repolish(controls_.topBar);
  controls_.navigationBar->hide();
}

void NavigationControlsController::leaveCompactTopBar(bool showNavBar) {
  auto *navLayout = qobject_cast<QHBoxLayout *>(controls_.navigationBar->layout());
  auto *topLayout = qobject_cast<QHBoxLayout *>(controls_.topBar->layout());
  if (!navLayout || !topLayout) return;

  using Metrics = dalinira::ui::BrowserChromeMetrics;
  topLayout->setContentsMargins(Metrics::spacingMedium, 0, 0, 0);
  topLayout->setSpacing(Metrics::spacingSmall);

  if (compactHandle_) {
    topLayout->removeWidget(compactHandle_);
    compactHandle_->hide();
  }
  if (controls_.tabStrip) {
    controls_.tabStrip->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    controls_.tabStrip->setMinimumWidth(0);
  }

  for (QToolButton *button : {controls_.back, controls_.forward, controls_.reload, controls_.bookmark, controls_.menu}) {
    topLayout->removeWidget(button);
    button->setParent(controls_.navigationBar);
    button->setFixedSize(Metrics::navigationButtonSize, Metrics::navigationButtonSize);
    button->setIconSize(QSize(Metrics::navigationIconSize, Metrics::navigationIconSize));
    button->setProperty("compactToolbarButton", false);
    repolish(button);
    button->show();
  }
  controls_.bookmark->setIconSize(QSize(24, 24));

  topLayout->removeWidget(controls_.address);
  controls_.address->setParent(controls_.navigationBar);
  controls_.address->setMinimumWidth(0);
  controls_.address->setMaximumWidth(1100);
  controls_.address->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  controls_.address->setFixedHeight(Metrics::omniboxHeight);
  controls_.address->setProperty("compactTopBar", false);
  repolish(controls_.address);

  navLayout->insertWidget(0, controls_.back);
  navLayout->insertWidget(1, controls_.forward);
  navLayout->insertWidget(2, controls_.reload);
  navLayout->insertWidget(4, controls_.bookmark);
  navLayout->insertWidget(5, controls_.address, 10);
  controls_.address->show();

  for (QWidget *control : std::as_const(featureControls_)) {
    const bool hidden = control->isHidden();
    topLayout->removeWidget(control);
    control->setParent(controls_.navigationBar);
    if (auto *button = qobject_cast<QToolButton *>(control)) {
      button->setFixedSize(Metrics::navigationButtonSize, Metrics::navigationButtonSize);
      button->setIconSize(QSize(Metrics::navigationIconSize, Metrics::navigationIconSize));
      button->setProperty("compactToolbarButton", false);
      repolish(button);
    }
    navLayout->addWidget(control);
    control->setVisible(!hidden);
  }
  featureControls_.clear();
  navLayout->addWidget(controls_.menu);

  controls_.topBar->setProperty("compactMode", false);
  repolish(controls_.topBar);
  controls_.navigationBar->setVisible(showNavBar);
}

std::pair<int, int> NavigationControlsController::compactAddressWidthBounds(int *availableOut) const {
  auto *topLayout = controls_.topBar ? qobject_cast<QHBoxLayout *>(controls_.topBar->layout()) : nullptr;
  if (!topLayout) {
    if (availableOut) *availableOut = 0;
    return {kMinCompactTopBarAddressWidth, kMinCompactTopBarAddressWidth};
  }
  const int barWidth = controls_.topBar->width();
  const QMargins m = topLayout->contentsMargins();
  const int spacing = std::max(0, topLayout->spacing());
  int fixedWidth = m.left() + m.right();
  int visibleCount = 0;
  for (int i = 0; i < topLayout->count(); ++i) {
    QWidget *w = topLayout->itemAt(i)->widget();
    if (!w || w->isHidden()) continue;
    if (w == controls_.address || w == controls_.tabStrip) {
      ++visibleCount;
      continue;
    }
    int wWidth = w->sizeHint().width();
    if (w->minimumWidth() > 0 && w->minimumWidth() == w->maximumWidth()) {
      wWidth = w->minimumWidth();
    } else {
      wWidth = std::max(wWidth, w->minimumSizeHint().width());
    }
    if (wWidth <= 0) continue;
    ++visibleCount;
    fixedWidth += wWidth;
  }
  if (visibleCount > 1) fixedWidth += spacing * (visibleCount - 1);

  const int available = std::max(0, barWidth - fixedWidth);
  if (availableOut) *availableOut = available;
  if (available >= kMinCompactTopBarAddressWidth + kMinCompactTopBarTabStripWidth) {
    return {kMinCompactTopBarAddressWidth, available - kMinCompactTopBarTabStripWidth};
  }
  if (available > 0) {
    // Too narrow for both minimums: the caption buttons must stay inside the
    // window, so the tabs keep a small strip and the address field the rest,
    // up to its readable minimum.
    const int tabsFloor = std::min(80, available / 3);
    const int maxAddress = std::max(1, available - tabsFloor);
    return {std::min(kMinCompactTopBarAddressWidth, maxAddress), maxAddress};
  }
  return {120, 120};
}

void NavigationControlsController::updateCompactAddressWidth() {
  if (placement_ != Placement::CompactTopBar || !controls_.topBar || !controls_.address || updatingCompactWidth_) return;
  if (controls_.topBar->width() <= 0) return;
  updatingCompactWidth_ = true;
  int available = 0;
  const auto [minW, maxW] = compactAddressWidthBounds(&available);
  // Until the user drags the handle, the address field takes half the room.
  const int preferred = preferredCompactAddressWidth_ > 0 ? preferredCompactAddressWidth_ : available / 2;
  const int effectiveAddress = std::clamp(preferred, minW, maxW);
  if (controls_.address->minimumWidth() != effectiveAddress || controls_.address->maximumWidth() != effectiveAddress) {
    controls_.address->setFixedWidth(effectiveAddress);
  }
  if (controls_.tabStrip) {
    const int tabMin = std::max(0, std::min(60, available - effectiveAddress));
    if (controls_.tabStrip->minimumWidth() != tabMin) {
      controls_.tabStrip->setMinimumWidth(tabMin);
    }
  }
  updatingCompactWidth_ = false;
}

void NavigationControlsController::applyDraggedAddressWidth(int requestedWidth) {
  if (placement_ != Placement::CompactTopBar) return;
  const auto [minW, maxW] = compactAddressWidthBounds();
  preferredCompactAddressWidth_ = std::clamp(requestedWidth, minW, maxW);
  updateCompactAddressWidth();
}

void NavigationControlsController::persistCompactAddressWidth() {
  setCompactTopBarAddressWidth(preferredCompactAddressWidth_);
}

void NavigationControlsController::setPreferredCompactAddressWidth(int width, bool persist) {
  preferredCompactAddressWidth_ = width <= 0 ? 0 : std::clamp(width, kMinCompactTopBarAddressWidth, 2400);
  if (persist) persistCompactAddressWidth();
  if (placement_ == Placement::CompactTopBar) updateCompactAddressWidth();
}

bool NavigationControlsController::eventFilter(QObject *watched, QEvent *event) {
  if (watched == controls_.topBar && placement_ == Placement::CompactTopBar) {
    switch (event->type()) {
      case QEvent::Resize:
      case QEvent::Show:
      case QEvent::LayoutRequest:
        updateCompactAddressWidth();
        break;
      default:
        break;
    }
  }
  return QObject::eventFilter(watched, event);
}

}  // namespace dalinira::layout
