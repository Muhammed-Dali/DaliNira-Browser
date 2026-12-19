#include "navigation_controls_controller.h"
#include "browser_side_panel.h"
#include "browser_layout_controller.h"
#include "core/browser_ui_metrics.h"
#include <QHBoxLayout>
#include <QLineEdit>
#include <QStyle>
#include <QToolButton>
#include <utility>

namespace dalinira::layout {
NavigationControlsController::NavigationControlsController(Controls controls, BrowserSidePanel *panel,
    BrowserLayoutController *layout, QObject *parent)
    : QObject(parent), controls_(controls), sidePanel_(panel), layoutController_(layout) {}

void NavigationControlsController::setInSidePanel(bool inSidePanel, bool fullScreen) {
  auto *navLayout = controls_.navigationBar ? qobject_cast<QHBoxLayout *>(controls_.navigationBar->layout()) : nullptr;
  if (!sidePanel_ || !navLayout || !controls_.topBar || !controls_.address || !controls_.back ||
      !controls_.forward || !controls_.reload || !controls_.bookmark || !controls_.menu ||
      !controls_.minimize || !controls_.maximize || !controls_.close || !controls_.captions) return;
  auto *topLayout = qobject_cast<QHBoxLayout *>(controls_.topBar->layout());
  QWidget *strip = layoutController_ ? layoutController_->windowControlsStrip() : nullptr;
  auto *stripLayout = strip ? qobject_cast<QHBoxLayout *>(strip->layout()) : nullptr;
  if (!topLayout || !stripLayout) return;
  if (inSidePanel == inSidePanel_) return;
  inSidePanel_ = inSidePanel;
  const bool addressFocused = controls_.address->hasFocus();
  const QList<QToolButton *> leading{controls_.back, controls_.forward, controls_.reload, controls_.bookmark};
  using Metrics = dalinira::ui::BrowserChromeMetrics;
  if (inSidePanel) {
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
    controls_.address->setFixedHeight(Metrics::sidePanelAddressHeight);
    controls_.address->setProperty("sidePanel", true);
    controls_.address->style()->unpolish(controls_.address);
    controls_.address->style()->polish(controls_.address);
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
  } else {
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
    controls_.address->setFixedHeight(Metrics::omniboxHeight);
    controls_.address->setProperty("sidePanel", false);
    controls_.address->style()->unpolish(controls_.address);
    controls_.address->style()->polish(controls_.address);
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
    controls_.navigationBar->setVisible(!fullScreen);
  }
  if (addressFocused) {
    if (layoutController_) layoutController_->revealForKeyboard();
    controls_.address->setFocus(Qt::OtherFocusReason);
  }
}

}  // namespace dalinira::layout
