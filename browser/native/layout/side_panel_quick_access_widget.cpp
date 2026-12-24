#include "side_panel_quick_access_widget.h"
#include "core/browser_ui_metrics.h"
#include "desktop_tabs/tab_appearance.h"
#include "i18n/i18n.h"
#include "i18n/language_manager.h"
#include <QApplication>
#include <QGridLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QSet>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

namespace dalinira::layout {
namespace {
constexpr int kCell = dalinira::ui::BrowserChromeMetrics::sidePanelGridCell;
constexpr int kGap = 4;
}  // namespace

SidePanelQuickAccessWidget::SidePanelQuickAccessWidget(QWidget *parent) : QWidget(parent) {
  setObjectName(QStringLiteral("sidePanelQuickAccess"));
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 2, 0, 4);
  layout->setSpacing(3);
  heading_ = new QLabel(this);
  heading_->setContentsMargins(4, 4, 4, 2);
  layout->addWidget(heading_);
  grid_ = new QWidget(this);
  grid_->setObjectName(QStringLiteral("sidePanelQuickAccessRows"));
  cells_ = new QGridLayout(grid_);
  cells_->setContentsMargins(2, 0, 2, 0);
  cells_->setHorizontalSpacing(kGap);
  cells_->setVerticalSpacing(kGap);
  cells_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  layout->addWidget(grid_);
  const auto translate = [this] {
    heading_->setText(dalinira::i18n::I18n::text(QStringLiteral("sidepanel.quick_access")));
    setAccessibleName(heading_->text());
  };
  connect(&dalinira::i18n::LanguageManager::instance(), &dalinira::i18n::LanguageManager::languageChanged, this, translate);
  translate();
  refreshAppearance();
  hide();
}

void SidePanelQuickAccessWidget::refreshAppearance() {
  setStyleSheet(QStringLiteral(
      "QWidget#sidePanelQuickAccessRows { background:transparent; }"
      "QToolButton#sidePanelQuickAccessButton { padding:0; border:1px solid rgba(125,155,185,0.18);"
      "border-radius:8px; background:rgba(125,155,185,0.08); color:palette(window-text); }"
      "QToolButton#sidePanelQuickAccessButton:hover { background:rgba(125,155,185,0.18); }"
      "QToolButton#sidePanelQuickAccessButton:checked { background:rgba(80,150,200,0.26); border-color:rgba(90,160,210,0.45); }") +
      (desktop_tabs::squareTabsChosen() ? QStringLiteral("QToolButton#sidePanelQuickAccessButton { border-radius:0; }") : QString()));
}

QToolButton *SidePanelQuickAccessWidget::createButton(const QString &key) {
  auto *button = new QToolButton(grid_);
  button->setObjectName(QStringLiteral("sidePanelQuickAccessButton"));
  button->setProperty("dalinira_i18n_skip", true);
  button->setToolButtonStyle(Qt::ToolButtonIconOnly);
  button->setCheckable(true);
  button->setFixedSize(kCell - kGap, kCell - kGap);
  button->setIconSize(QSize(18, 18));
  button->setCursor(Qt::PointingHandCursor);
  button->setContextMenuPolicy(Qt::CustomContextMenu);
  // Clicks and menus read the button's current item: the same button is
  // reused across updates.
  connect(button, &QToolButton::clicked, this, [this, button] {
    const int tab = button->property("quickAccessTab").toInt();
    if (tab >= 0) emit tabActivated(tab);
    else emit activated(button->property("quickAccessUrl").toUrl());
  });
  connect(button, &QWidget::customContextMenuRequested, this, [this, button](const QPoint &pos) {
    const int tab = button->property("quickAccessTab").toInt();
    if (tab >= 0) {
      emit tabContextMenuRequested(tab, button->mapToGlobal(pos));
      return;
    }
    QMenu menu(button);
    auto *remove = menu.addAction(dalinira::i18n::I18n::text(QStringLiteral("bookmark.remove_shortcut")).arg(button->text()));
    // The window may add more (direct connection, before the menu shows).
    emit menuAboutToShow(button->property("quickAccessUrl").toUrl(), &menu);
    if (menu.exec(button->mapToGlobal(pos)) == remove) emit removeRequested(button->property("quickAccessUrl").toUrl());
  });
  button->installEventFilter(this);
  buttons_.insert(key, button);
  return button;
}

void SidePanelQuickAccessWidget::setItems(const QVector<SidePanelQuickAccessItem> &items) {
  const auto keyOf = [](const SidePanelQuickAccessItem &item) {
    return item.tabIndex >= 0 ? QStringLiteral("tab:%1").arg(item.tabIndex)
                              : QStringLiteral("site:") + item.url.toString();
  };
  QSet<QString> kept;
  for (const auto &item : items) kept.insert(keyOf(item));
  for (auto it = buttons_.begin(); it != buttons_.end();) {
    if (kept.contains(it.key())) { ++it; continue; }
    auto *button = it.value();
    cells_->removeWidget(button);
    button->hide();
    button->deleteLater();
    it = buttons_.erase(it);
  }
  order_.clear();
  for (int index = 0; index < items.size(); ++index) {
    const auto &item = items[index];
    const QString key = keyOf(item);
    auto *button = buttons_.value(key);
    if (!button) button = createButton(key);
    const bool site = item.tabIndex < 0;
    button->setProperty("quickAccessUrl", site ? item.url : QUrl());
    button->setProperty("quickAccessTab", item.tabIndex);
    button->setProperty("quickAccessOrder", index);
    button->setProperty("quickAccessLoaded", item.loaded);
    button->setText(item.title.isEmpty() ? item.url.host() : item.title);
    button->setAccessibleName(button->text());
    button->setToolTip(site ? QStringLiteral("%1\n%2").arg(button->text(), item.url.toDisplayString()) : button->text());
    // A saved site without its tab yet: a dimmed icon.
    button->setIcon(item.loaded || item.icon.isNull() ? item.icon
                                                      : QIcon(item.icon.pixmap(18, 18, QIcon::Disabled)));
    button->setChecked(item.active);
    button->show();
    order_.push_back(button);
  }
  reflow();
  setVisible(!items.isEmpty());
}

void SidePanelQuickAccessWidget::reflow() {
  for (auto *button : order_) cells_->removeWidget(button);
  const int available = std::max(kCell, (grid_->width() > 0 ? grid_->width() : width()) - 4);
  const int columns = std::max(1, available / kCell);
  for (int i = 0; i < order_.size(); ++i) cells_->addWidget(order_[i], i / columns, i % columns);
}

void SidePanelQuickAccessWidget::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  reflow();
}

// A pinned tab's icon dragged away (onto the tab list: the panel unpins it).
bool SidePanelQuickAccessWidget::eventFilter(QObject *watched, QEvent *event) {
  auto *button = qobject_cast<QToolButton *>(watched);
  if (button && button->property("quickAccessTab").toInt() >= 0) {
    if (event->type() == QEvent::MouseButtonPress) {
      pressGlobal_ = static_cast<QMouseEvent *>(event)->globalPosition().toPoint();
    } else if (event->type() == QEvent::MouseButtonRelease) {
      const QPoint global = static_cast<QMouseEvent *>(event)->globalPosition().toPoint();
      if ((global - pressGlobal_).manhattanLength() >= QApplication::startDragDistance() &&
          !button->rect().contains(button->mapFromGlobal(global))) {
        button->setDown(false);
        emit tabDragReleased(button->property("quickAccessTab").toInt(), global);
        return true;  // a drag, not a click
      }
    }
  }
  return QWidget::eventFilter(watched, event);
}
}  // namespace dalinira::layout
