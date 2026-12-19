#include "browser_side_panel_controller.h"
#include "browser_layout_controller.h"
#include "desktop_tabs/tab_throbber.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>
#include <QTimer>
#include <utility>

namespace dalinira::layout {
namespace {
QColor cssColor(const QString &text) {
  static const QRegularExpression rgb(QStringLiteral(R"(rgba?\(\s*([\d.]+)[ ,]+([\d.]+)[ ,]+([\d.]+)(?:[ ,/]+([\d.]+))?\s*\))"));
  const auto match = rgb.match(text);
  if (!match.hasMatch()) return QColor(text);
  QColor color(qRound(match.captured(1).toDouble()), qRound(match.captured(2).toDouble()), qRound(match.captured(3).toDouble()));
  if (!match.captured(4).isEmpty()) color.setAlphaF(match.captured(4).toDouble());
  return color;
}
}  // namespace

BrowserSidePanelController::BrowserSidePanelController(BrowserSidePanel *panel, BrowserLayoutController *layout,
    BackgroundPath backgroundPath, QObject *parent)
    : QObject(parent), panel_(panel), layout_(layout), backgroundPath_(std::move(backgroundPath)) {
  connect(layout, &BrowserLayoutController::pinnedChanged, panel, &BrowserSidePanel::setPinned);
  connect(panel, &BrowserSidePanel::tabDragActiveChanged, layout, &BrowserLayoutController::setTabDragActive);
}

BrowserLayoutMode BrowserSidePanelController::preferredDockedMode() {
  return layoutModeFromString(QSettings().value(QStringLiteral("browser/sidePanelDockedMode"),
      QStringLiteral("left_panel")).toString(), BrowserLayoutMode::VerticalTabsLeft);
}

BrowserLayoutMode BrowserSidePanelController::initialLayoutMode() {
  auto mode = currentLayoutMode();
  if (mode == BrowserLayoutMode::VerticalTabsLeft || mode == BrowserLayoutMode::VerticalTabsRight) {
    QSettings().setValue(QStringLiteral("browser/sidePanelDockedMode"), layoutModeToString(mode));
    if (sidePanelAutoHideEnabled(mode)) mode = BrowserLayoutMode::FloatingSidebar;
  } else if (mode == BrowserLayoutMode::FloatingSidebar && !sidePanelAutoHideEnabled(mode)) {
    mode = preferredDockedMode();
  }
  return mode;
}

void BrowserSidePanelController::applyLayoutMode(BrowserLayoutMode mode, bool animated) {
  if (!layout_) return;
  if (mode != BrowserLayoutMode::Classic) {
    const bool autoHide = mode == BrowserLayoutMode::FloatingSidebar;
    if (!autoHide) QSettings().setValue(QStringLiteral("browser/sidePanelDockedMode"), layoutModeToString(mode));
    setSidePanelAutoHideEnabled(autoHide);
    layout_->setAutoHideEnabled(autoHide);
  }
  layout_->setLayoutMode(mode, animated);
  if (panel_) {
    panel_->setPanelOnRight(!layout_->panelOnLeft());
    panel_->setPinned(layout_->isPinned());
  }
  setPersistedLayoutMode(mode);
  updateTabProjection();
}

void BrowserSidePanelController::setTabs(const QVector<TabState> &tabs, int activeIndex) {
  tabs_ = tabs;
  activeIndex_ = activeIndex;
  updateTabProjection();
}

void BrowserSidePanelController::setTabs(const QVector<TabState> &tabs, int activeIndex,
                                        const QVector<SidePanelQuickAccessItem> &items,
                                        const QVector<SidePanelGroupInfo> &groups) {
  quickAccess_ = items;
  groups_ = groups;
  setTabs(tabs, activeIndex);
}

void BrowserSidePanelController::setQuickAccessIcon(const QUrl &url, const QIcon &icon) {
  for (auto &item : quickAccess_) if (item.url == url) item.icon = icon;
  updateTabProjection();
}

void BrowserSidePanelController::updateTabProjection() {
  if (!panel_) return;
  const bool sidebar = layout_ && layout_->currentMode() != BrowserLayoutMode::Classic;
  auto pins = sidebar ? quickAccess_ : QVector<SidePanelQuickAccessItem>{};
  QVector<SidePanelTabInfo> rows;
  rows.reserve(tabs_.size());
  auto &throbber = TabThrobber::instance();
  for (int i = 0; i < tabs_.size(); ++i) {
    auto row = tabs_[i].info;
    if (throbber.isThrobberVisible(tabs_[i].view.data()))
      row.icon = TabThrobber::renderThrobberIcon(
          throbber.frameStep(), panel_->window()->palette(), activeIndex_ == i, panel_->devicePixelRatioF(), 16,
          throbber.cachedFavicon(tabs_[i].view.data()));  // the ring around this load's favicon, as the tab strip
    for (auto &pin : pins) if (pin.url == tabs_[i].quickAccessUrl) {
      pin.loaded = true;
      pin.active = activeIndex_ == i;
      if (throbber.isThrobberVisible(tabs_[i].view.data())) pin.icon = row.icon;
      row.hidden = true;
      break;
    }
    rows.append(row);
  }
  // Then the pinned tabs no saved site presents, as grid icons too.
  if (sidebar) {
    for (int i = 0; i < rows.size(); ++i) {
      if (!rows[i].pinned || rows[i].hidden) continue;
      SidePanelQuickAccessItem item;
      item.title = rows[i].title;
      item.icon = rows[i].icon;
      item.loaded = true;
      item.active = activeIndex_ == i;
      item.tabIndex = i;
      pins.append(item);
      rows[i].hidden = true;
    }
  }
  panel_->setQuickAccess(pins);
  // Keep real tab indices intact for close/drag/hover/transfer actions.
  // Bound pins hide their regular row instead of creating another tab model.
  panel_->setTabs(rows, activeIndex_, groups_);
}

void BrowserSidePanelController::setActivePage(const PageState &page) {
  page_ = page;
  ++pageRevision_;
  if (layout_) layout_->setNewTabActive(page.newTab, page.loading);
  refreshBackdrop();
}

void BrowserSidePanelController::refreshBackdrop() {
  if (backdropQueued_) return;
  backdropQueued_ = true;
  QTimer::singleShot(0, this, [this] {
    backdropQueued_ = false;
    updateBackdrop();
  });
}

bool BrowserSidePanelController::canShowBackdrop() const {
  return panel_ && layout_ && layout_->currentMode() != BrowserLayoutMode::Classic &&
      page_.tabId && page_.view && page_.newTab && !page_.loading;
}

void BrowserSidePanelController::updateBackdrop() {
  if (!panel_) return;
  if (!canShowBackdrop()) {
    panel_->setNewTabBackdrop({});
    return;
  }
  const QString script = QStringLiteral(
      "(()=>{if(!document.body)return '';const b=getComputedStyle(document.body);"
      "return JSON.stringify({image:b.backgroundImage,color:b.backgroundColor,"
      "overlay:getComputedStyle(document.body,'::before').backgroundColor})})()");
  const QPointer<BrowserSidePanelController> self(this);
  const quint64 revision = pageRevision_;
  page_.view->runJavaScript(script, [self, revision](const QVariant &value) {
    if (!self || self->pageRevision_ != revision || !self->canShowBackdrop()) return;
    const QJsonObject css = QJsonDocument::fromJson(value.toString().toUtf8()).object();
    NewTabBackdrop backdrop;
    backdrop.valid = !css.isEmpty();
    backdrop.cssImage = css.value(QStringLiteral("image")).toString();
    backdrop.baseColor = cssColor(css.value(QStringLiteral("color")).toString());
    backdrop.overlay = cssColor(css.value(QStringLiteral("overlay")).toString());
    if (backdrop.cssImage.contains(QLatin1String("managed-background")) && self->backgroundPath_)
      backdrop.imagePath = self->backgroundPath_();
    else if (backdrop.cssImage.contains(QLatin1String("dalinira-dn-aurora")))
      backdrop.imagePath = QStringLiteral(":/new-tab/dalinira/dalinira-dn-aurora.jpg");
    self->panel_->setNewTabBackdrop(backdrop);
  });
}
}  // namespace dalinira::layout
