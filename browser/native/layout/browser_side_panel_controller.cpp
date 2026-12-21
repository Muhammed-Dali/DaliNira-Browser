#include "browser_side_panel_controller.h"
#include "browser_layout_controller.h"
#include "desktop_tabs/tab_throbber.h"
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>
#include <QTimer>
#include <algorithm>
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

const QStringList &builtinDaliNiraWallpapers() {
  static const QStringList ids = {
      QStringLiteral("dalinira-dn-aurora"),
      QStringLiteral("dalinira-dn-eclipse"),
      QStringLiteral("dalinira-bee-cyber"),
      QStringLiteral("dalinira-bee-honeycomb"),
      QStringLiteral("dalinira-dn-circuit"),
      QStringLiteral("dalinira-hive-amber"),
      QStringLiteral("dalinira-hive-neon"),
      QStringLiteral("dalinira-flow-lines"),
      QStringLiteral("dalinira-classic-dawn"),
      QStringLiteral("dalinira-classic-dusk"),
      QStringLiteral("dalinira-classic-ocean"),
      QStringLiteral("dalinira-tech-network"),
      QStringLiteral("dalinira-classic-night"),
  };
  return ids;
}

QString builtinWallpaperResourceForId(const QString &id) {
  if (id == QLatin1String("builtin"))
    return QStringLiteral(":/new-tab/dalinira/dalinira-dn-aurora.jpg");
  if (builtinDaliNiraWallpapers().contains(id))
    return QStringLiteral(":/new-tab/dalinira/%1.jpg").arg(id);
  return {};
}

QString builtinWallpaperResourceFromCss(const QString &cssImage) {
  for (const QString &id : builtinDaliNiraWallpapers()) {
    if (cssImage.contains(id))
      return QStringLiteral(":/new-tab/dalinira/%1.jpg").arg(id);
  }
  return {};
}

QString presetGradientCss(const QString &source) {
  static const QHash<QString, QString> gradients = {
      {QStringLiteral("gradient-violet"), QStringLiteral("linear-gradient(135deg,#251558,#7d2fe4 55%,#da3198)")},
      {QStringLiteral("gradient-aurora"), QStringLiteral("linear-gradient(135deg,#063d62,#087f78 55%,#69c67a)")},
      {QStringLiteral("gradient-ocean"), QStringLiteral("linear-gradient(135deg,#172a77,#176ca4 52%,#26b3c7)")},
      {QStringLiteral("gradient-sunset"), QStringLiteral("linear-gradient(135deg,#5b1838,#c44b43 52%,#f0a13b)")},
      {QStringLiteral("gradient-emerald-night"), QStringLiteral("linear-gradient(135deg,#071a16,#0f5c47 52%,#34d399)")},
      {QStringLiteral("gradient-rose-gold"), QStringLiteral("linear-gradient(135deg,#4c1d32,#b85d79 52%,#f4c7a1)")},
      {QStringLiteral("solid-indigo"), QStringLiteral("linear-gradient(#2638b8,#2638b8)")},
      {QStringLiteral("solid-magenta"), QStringLiteral("linear-gradient(#a51d83,#a51d83)")},
      {QStringLiteral("solid-teal"), QStringLiteral("linear-gradient(#087f78,#087f78)")},
      {QStringLiteral("solid-ember"), QStringLiteral("linear-gradient(#a34420,#a34420)")},
      {QStringLiteral("solid-sky"), QStringLiteral("linear-gradient(#1d7fd8,#1d7fd8)")},
      {QStringLiteral("solid-slate"), QStringLiteral("linear-gradient(#334155,#334155)")},
      {QStringLiteral("abstract-ribbons"), QStringLiteral("linear-gradient(135deg,#070a0f,#3c4654 55%,#171d24)")},
      {QStringLiteral("abstract-geo"), QStringLiteral("linear-gradient(135deg,#1d1838,#2f235c 52%,#13314a)")},
      {QStringLiteral("abstract-waves"), QStringLiteral("linear-gradient(135deg,#0b1d2e,#1b3b54 60%,#38bdf8)")},
      {QStringLiteral("abstract-mesh"), QStringLiteral("linear-gradient(135deg,#f43f5e,#a855f7 50%,#38bdf8)")},
      {QStringLiteral("space-eclipse"), QStringLiteral("linear-gradient(180deg,#09070d,#3a121c 58%,#09070d)")},
      {QStringLiteral("space-nebula"), QStringLiteral("linear-gradient(135deg,#312e81,#9333ea 50%,#06b6d4)")},
      {QStringLiteral("space-ringed"), QStringLiteral("linear-gradient(180deg,#060b1a,#131e3d 62%,#b45309)")},
      {QStringLiteral("space-galaxy"), QStringLiteral("linear-gradient(135deg,#050711,#1e1b4b 50%,#818cf8)")},
      {QStringLiteral("nature-mountains"), QStringLiteral("linear-gradient(180deg,#1e2952,#6b4b7a 52%,#e59a74)")},
      {QStringLiteral("nature-forest"), QStringLiteral("linear-gradient(180deg,#0c2623,#1d544c 60%,#6ca89a)")},
      {QStringLiteral("nature-lake"), QStringLiteral("linear-gradient(180deg,#102a43,#3b7a9e 54%,#0b1e2e)")},
      {QStringLiteral("nature-waterfall"), QStringLiteral("linear-gradient(180deg,#102b2a,#1e5a68 55%,#081b21)")},
      {QStringLiteral("photo-storm-sky"), QStringLiteral("linear-gradient(135deg,#19203d,#354275 50%,#121526)")},
      {QStringLiteral("photo-golden-dunes"), QStringLiteral("linear-gradient(180deg,#5c2839,#c96b45 52%,#f5c27a)")},
      {QStringLiteral("photo-ocean-horizon"), QStringLiteral("linear-gradient(180deg,#16325b,#3a7ca5 55%,#091a2b)")},
      {QStringLiteral("photo-alpine-dawn"), QStringLiteral("linear-gradient(180deg,#2c3e6b,#8b6b99 55%,#f3c6c6)")},
      {QStringLiteral("minimal-paper"), QStringLiteral("linear-gradient(135deg,#f7f5f0,#e8e3d9)")},
      {QStringLiteral("minimal-mist"), QStringLiteral("linear-gradient(180deg,#dbe7f0,#b6cadb)")},
      {QStringLiteral("minimal-charcoal"), QStringLiteral("linear-gradient(180deg,#272c35,#12151b)")},
      {QStringLiteral("minimal-horizon"), QStringLiteral("linear-gradient(180deg,#172030,#25344b 56%,#0f1520)")},
  };
  return gradients.value(source);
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

void BrowserSidePanelController::setIconStrip(SidePanelIconStrip *strip) {
  strip_ = strip;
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
    // A hidden row (another workspace's tab) binds no pin.
    for (auto &pin : pins) if (!row.hidden && pin.url == tabs_[i].quickAccessUrl) {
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
  if (strip_) {
    // A row hidden here but not by the window is shown by the pinned grid.
    QVector<bool> inPinGrid(rows.size(), false);
    for (int i = 0; i < rows.size(); ++i) inPinGrid[i] = !tabs_[i].info.hidden && rows[i].hidden;
    strip_->setItems(iconStripItems(rows, inPinGrid, activeIndex_, groups_));
  }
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

NewTabBackdrop BrowserSidePanelController::resolveNativeNewTabBackdrop() const {
  const QSettings settings;
  const bool visible = settings.value(QStringLiteral("ui_gecko/browser/backgroundVisible"), false).toBool();
  const auto geckoSetting = [&settings](const QString &key, const QVariant &fallback) {
    const QString primary = QStringLiteral("ui_gecko/browser/geckoNewTab/") + key;
    if (settings.contains(primary)) return settings.value(primary, fallback);
    const QString legacy = QStringLiteral("ui_gecko/newtab/") + key;
    if (settings.contains(legacy)) return settings.value(legacy, fallback);
    return fallback;
  };
  const QString theme = geckoSetting(QStringLiteral("theme"), QStringLiteral("plain")).toString();
  if (!visible || theme == QLatin1String("plain")) return {};

  const QString source = settings.value(QStringLiteral("ui_gecko/browser/backgroundSource"),
                                        QStringLiteral("builtin")).toString();
  const int dim = std::clamp(geckoSetting(QStringLiteral("dim"), 0).toInt(), 0, 80);

  NewTabBackdrop backdrop;
  backdrop.baseColor = QColor(0x07, 0x11, 0x1f);
  if (dim > 0) backdrop.overlay = QColor(0, 0, 0, qRound(dim * 2.55));

  if (source == QLatin1String("custom") && backgroundPath_) {
    const QString path = backgroundPath_();
    if (!path.isEmpty() && QFileInfo::exists(path)) {
      backdrop.imagePath = path;
      backdrop.valid = true;
      return backdrop;
    }
  }
  if (source.startsWith(QLatin1String("user-")) && galleryPath_) {
    const QString path = galleryPath_(source);
    if (!path.isEmpty() && QFileInfo::exists(path)) {
      backdrop.imagePath = path;
      backdrop.valid = true;
      return backdrop;
    }
  }
  if (source == QLatin1String("custom-color")) {
    const QColor custom(geckoSetting(QStringLiteral("customColor"),
                                     QStringLiteral("#1e3a5f")).toString());
    if (custom.isValid()) {
      backdrop.baseColor = custom;
      backdrop.valid = true;
      return backdrop;
    }
  }
  const QString grad = presetGradientCss(source);
  if (!grad.isEmpty()) {
    backdrop.cssImage = grad;
    backdrop.valid = true;
    return backdrop;
  }
  const QString builtinRes = builtinWallpaperResourceForId(source);
  if (!builtinRes.isEmpty()) {
    backdrop.imagePath = builtinRes;
    backdrop.valid = true;
    return backdrop;
  }
  // Fallback to default DN Aurora wallpaper when background is visible.
  backdrop.imagePath = QStringLiteral(":/new-tab/dalinira/dalinira-dn-aurora.jpg");
  backdrop.valid = true;
  return backdrop;
}

void BrowserSidePanelController::updateBackdrop() {
  if (!panel_) return;
  // Always keep the panel's persistent wallpaper snapshot up to date so the
  // Wallpaper Glass hexagon mode reflects the user's wallpaper on every tab.
  panel_->setWallpaperBackdrop(resolveNativeNewTabBackdrop());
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
    const QString raw = value.toString().trimmed();
    if (raw.isEmpty()) {
      self->panel_->setNewTabBackdrop(self->resolveNativeNewTabBackdrop());
      return;
    }
    const QJsonObject css = QJsonDocument::fromJson(raw.toUtf8()).object();
    NewTabBackdrop backdrop;
    backdrop.valid = !css.isEmpty();
    backdrop.cssImage = css.value(QStringLiteral("image")).toString();
    backdrop.baseColor = cssColor(css.value(QStringLiteral("color")).toString());
    backdrop.overlay = cssColor(css.value(QStringLiteral("overlay")).toString());
    if (backdrop.cssImage.contains(QLatin1String("managed-background")) && self->backgroundPath_)
      backdrop.imagePath = self->backgroundPath_();
    else if (const QString res = builtinWallpaperResourceFromCss(backdrop.cssImage); !res.isEmpty())
      backdrop.imagePath = res;
    self->panel_->setNewTabBackdrop(backdrop);
  });
}
}  // namespace dalinira::layout
