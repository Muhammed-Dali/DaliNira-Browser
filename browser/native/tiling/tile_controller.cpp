#include "tiling/tile_controller.h"

#include <QEvent>
#include <QScopedValueRollback>
#include <QSet>
#include <QTimer>
#include <QWidget>

#include "core/simple_mode.h"
#include "engine/gecko/gecko_session.h"
#include "i18n/i18n.h"
#include "tiling/tile_overlay.h"
#include "tiling/tiling_settings.h"

namespace dalinira::tiling {

TileController::TileController(Host host, QObject *parent) : QObject(parent), host_(std::move(host)) {
  overlay_ = new TileOverlay([this](int index, const QPoint &pos) { dragDivider(index, pos); }, this);
  // Settings › Features off: every group ends, its tabs stay. In simple mode
  // the groups only wait, and are there again with tiling.
  connect(&TilingSettings::instance(), &TilingSettings::enabledChanged, this, [this](bool on) {
    if (!on) {
      if (core::SimpleMode::enabled()) parked_ += groups_;
      untileAll();
      return;
    }
    for (TileGroup g : std::exchange(parked_, {})) {
      g.tabIds.removeIf([this](quint64 id) { return host_.tileable && !host_.tileable(id); });
      restoreGroup(g);
    }
    if (host_.currentTab) tabActivated(host_.currentTab());
  });
}

TileController::~TileController() = default;

bool TileController::isAvailable() const {
  auto *session = host_.session ? host_.session() : nullptr;
  return session && session->supportsTiling() && TilingSettings::instance().enabled() &&
         (!host_.allowed || host_.allowed());
}

std::optional<QUuid> TileController::tile(const QVector<quint64> &tabIds, TileLayout layout) {
  if (!isAvailable() || tabIds.size() < 2 || tabIds.size() > kMaxTiles) return std::nullopt;
  if (QSet<quint64>(tabIds.cbegin(), tabIds.cend()).size() != tabIds.size()) return std::nullopt;
  for (quint64 id : tabIds)
    if (host_.hostTabId(id).isEmpty()) return std::nullopt;
  for (quint64 id : tabIds) removeFromGroups(id, false);
  TileGroup group;
  group.id = QUuid::createUuid();
  group.layout = layout == TileLayout::Grid && tabIds.size() < 3 ? TileLayout::Columns : layout;
  group.tabIds = tabIds;
  group.ratios = defaultRatios(group.layout, tabIds.size());
  const quint64 current = host_.currentTab ? host_.currentTab() : 0;
  group.activeTabId = tabIds.contains(current) ? current : tabIds.first();
  groups_.append(group);
  emit groupsChanged();
  show(group.id, group.activeTabId);
  return group.id;
}

bool TileController::addToGroup(const QUuid &groupId, quint64 tabId) {
  TileGroup *g = mutableGroup(groupId);
  if (!g || !isAvailable() || g->tabIds.contains(tabId) || g->tabIds.size() >= kMaxTiles ||
      host_.hostTabId(tabId).isEmpty())
    return false;
  removeFromGroups(tabId, true);
  g = mutableGroup(groupId);  // removeFromGroups may have changed the list
  if (!g) return false;
  g->tabIds.append(tabId);
  if (g->layout == TileLayout::Grid && g->tabIds.size() < 3) g->layout = TileLayout::Columns;
  else if (g->layout == TileLayout::Columns && g->tabIds.size() >= 3) g->layout = TileLayout::Grid;
  g->ratios = defaultRatios(g->layout, g->tabIds.size());
  emit groupsChanged();
  if (shown_ == groupId) send();
  return true;
}

bool TileController::openInTile(quint64 newTabId) {
  if (!isAvailable() || newTabId == 0 || (host_.tileable && !host_.tileable(newTabId))) return false;
  if (shown_) {
    const QUuid id = *shown_;
    TileGroup *g = mutableGroup(id);
    if (!g || g->tabIds.contains(newTabId) || g->tabIds.size() >= kMaxTiles) return false;
    removeFromGroups(newTabId, false);
    g = mutableGroup(id);
    if (!g) return false;
    g->tabIds.append(newTabId);
    if (g->tabIds.size() >= 3 && g->layout == TileLayout::Columns) g->layout = TileLayout::Grid;
    g->ratios = defaultRatios(g->layout, g->tabIds.size());
    emit groupsChanged();
    show(id, newTabId);
    return true;
  }
  const quint64 current = host_.currentTab ? host_.currentTab() : 0;
  if (current == 0 || current == newTabId || (host_.tileable && !host_.tileable(current))) return false;
  removeFromGroups(current, false);
  removeFromGroups(newTabId, false);
  TileGroup group;
  group.id = QUuid::createUuid();
  group.layout = TileLayout::Columns;
  group.tabIds = {current, newTabId};
  group.ratios = defaultRatios(group.layout, 2);
  group.activeTabId = newTabId;
  groups_.append(group);
  emit groupsChanged();
  show(group.id, newTabId);
  return true;
}

void TileController::untile(const QUuid &groupId) {
  const auto it = std::find_if(groups_.begin(), groups_.end(), [&](const TileGroup &g) { return g.id == groupId; });
  if (it == groups_.end()) return;
  groups_.erase(it);
  if (shown_ == groupId) hide(host_.currentTab ? host_.currentTab() : 0);
  emit groupsChanged();
}

void TileController::untileAll() {
  for (const TileGroup &g : QVector<TileGroup>(groups_)) untile(g.id);
}

void TileController::setLayout(const QUuid &groupId, TileLayout layout) {
  TileGroup *g = mutableGroup(groupId);
  if (!g) return;
  g->layout = layout == TileLayout::Grid && g->tabIds.size() < 3 ? TileLayout::Columns : layout;
  g->ratios = defaultRatios(g->layout, g->tabIds.size());
  if (shown_ == groupId) send();
  emit groupsChanged();
}

bool TileController::restoreGroup(const TileGroup &group) {
  if (group.tabIds.size() < 2 || group.tabIds.size() > kMaxTiles) return false;
  if (QSet<quint64>(group.tabIds.cbegin(), group.tabIds.cend()).size() != group.tabIds.size()) return false;
  for (quint64 id : group.tabIds)
    if (groupOf(id)) return false;
  if (core::SimpleMode::enabled() && !TilingSettings::instance().enabled()) {
    parked_.append(group);
    return true;
  }
  TileGroup g = group;
  if (g.id.isNull()) g.id = QUuid::createUuid();
  if (g.layout == TileLayout::Grid && g.tabIds.size() < 3) g.layout = TileLayout::Columns;
  if (!ratiosValid(g.layout, g.tabIds.size(), g.ratios)) g.ratios = defaultRatios(g.layout, g.tabIds.size());
  if (!g.tabIds.contains(g.activeTabId)) g.activeTabId = g.tabIds.first();
  groups_.append(g);
  emit groupsChanged();
  return true;
}

std::optional<QUuid> TileController::groupOf(quint64 tabId) const {
  for (const TileGroup &g : groups_)
    if (g.tabIds.contains(tabId)) return g.id;
  return std::nullopt;
}

const TileGroup *TileController::savedGroupOf(quint64 tabId) const {
  for (const auto *list : {&groups_, &parked_})
    for (const TileGroup &g : *list)
      if (g.tabIds.contains(tabId)) return &g;
  return nullptr;
}

const TileGroup *TileController::group(const QUuid &groupId) const {
  for (const TileGroup &g : groups_)
    if (g.id == groupId) return &g;
  return nullptr;
}

TileGroup *TileController::mutableGroup(const QUuid &groupId) {
  for (TileGroup &g : groups_)
    if (g.id == groupId) return &g;
  return nullptr;
}

std::optional<QUuid> TileController::shownGroup() const { return shown_; }

void TileController::tabActivated(quint64 tabId) {
  if (activating_) return;  // show() sends once the switch is done
  if (const auto g = groupOf(tabId)) {
    show(*g, tabId);
  } else if (shown_) {
    hide(tabId);
  }
}

void TileController::tabLeft(quint64 tabId) {
  if (fullscreenTab_ == tabId) fullscreenTab_ = 0;
  for (qsizetype i = parked_.size() - 1; i >= 0; --i)
    if (parked_[i].tabIds.contains(tabId) && !removeTab(parked_[i], tabId)) parked_.removeAt(i);
  const std::optional<QUuid> shown = shown_;
  const bool wasActive = shown && group(*shown) && group(*shown)->activeTabId == tabId;
  removeFromGroups(tabId, true);
  // The active tile closed and its group stays: once the window picked its
  // next tab, the group's new active tab is the current one instead.
  if (wasActive && shown_ == shown) {
    const QUuid id = *shown;
    QTimer::singleShot(0, this, [this, id] {
      const TileGroup *g = group(id);
      if (g && host_.activateTab && host_.currentTab && host_.currentTab() != g->activeTabId)
        host_.activateTab(g->activeTabId);
    });
  }
}

void TileController::removeFromGroups(quint64 tabId, bool resend) {
  for (int i = 0; i < groups_.size(); ++i) {
    TileGroup &g = groups_[i];
    if (!g.tabIds.contains(tabId)) continue;
    const bool shown = shown_ == g.id;
    if (removeTab(g, tabId)) {
      if (shown && resend) send();
    } else {
      const quint64 remaining = g.activeTabId;
      groups_.removeAt(i);
      if (shown) {
        shown_.reset();
        overlay_->hide();
        if (resend) sendOff(remaining);
      }
    }
    emit groupsChanged();
    return;
  }
}

void TileController::show(const QUuid &groupId, quint64 activeTabId) {
  TileGroup *g = mutableGroup(groupId);
  if (!g) return;
  connectSession();
  watchPageArea();
  shown_ = groupId;
  rejectRetries_ = 0;
  g->activeTabId = activeTabId;
  if (host_.currentTab && host_.currentTab() != activeTabId && host_.activateTab) {
    QScopedValueRollback<bool> guard(activating_, true);
    host_.activateTab(activeTabId);
  }
  send();
  emit activeTileChanged(activeTabId);
}

void TileController::hide(quint64 activeTabId) {
  shown_.reset();
  overlay_->hide();
  sendOff(activeTabId);
  emit activeTileChanged(activeTabId);
}

void TileController::sendOff(quint64 activeTabId) {
  auto *session = host_.session ? host_.session() : nullptr;
  const QString hostTab = activeTabId ? host_.hostTabId(activeTabId) : QString();
  if (!session || !session->supportsTiling() || hostTab.isEmpty()) return;
  session->setTiling(host_.windowId ? host_.windowId() : QString(), {}, hostTab);
}

void TileController::send() {
  const TileGroup *g = shown_ ? group(*shown_) : nullptr;
  auto *session = host_.session ? host_.session() : nullptr;
  if (!g || !session || !session->supportsTiling()) return;
  if (fullscreenTab_) {
    overlay_->hide();
    sendOff(fullscreenTab_);
    return;
  }
  const TileRects rects = computeTileRects(pageRect(), g->layout, g->tabIds.size(), g->ratios);
  QVector<engine::GeckoTile> tiles;
  for (int i = 0; i < g->tabIds.size(); ++i) {
    const QString hostTab = host_.hostTabId(g->tabIds[i]);
    if (hostTab.isEmpty()) {
      // A tile that is no web page any more (it became Settings, say) leaves
      // the group; the rest is laid out again.
      if (host_.tileable && !host_.tileable(g->tabIds[i])) {
        const quint64 gone = g->tabIds[i];
        QTimer::singleShot(0, this, [this, gone] { tabLeft(gone); });
        return;
      }
      // A tile without its host tab yet (a restored or new tab): try again
      // shortly, for up to 5 s.
      if (sendRetries_ < 50) {
        ++sendRetries_;
        const QUuid id = g->id;
        QTimer::singleShot(100, this, [this, id] {
          if (shown_ == id) send();
        });
      }
      return;
    }
    tiles.append({hostTab, rects.tiles.value(i)});
  }
  sendRetries_ = 0;
  auto *request = session->setTiling(host_.windowId ? host_.windowId() : QString(), tiles, host_.hostTabId(g->activeTabId),
                                     I18n::text(QStringLiteral("tab.tiling_sleeping_pane")));
  // Refused while the host window was still taking its new size (the tiles
  // were laid out for the size Qt already has): send again shortly.
  if (request) {
    const QUuid id = g->id;
    connect(request, &engine::GeckoRequest::finished, this, [this, id](const QString &status) {
      if (status == QLatin1String("completed")) rejectRetries_ = 0;
      if (status != QLatin1String("rejected") || rejectRetries_ >= 20) return;
      ++rejectRetries_;
      QTimer::singleShot(150, this, [this, id] {
        if (shown_ == id) send();
      });
    });
  }
  placeOverlay();
}

void TileController::placeOverlay() {
  const TileGroup *g = shown_ ? group(*shown_) : nullptr;
  if (!g) return;
  const TileRects rects = computeTileRects(pageRect(), g->layout, g->tabIds.size(), g->ratios);
  overlay_->show(host_.pageArea ? host_.pageArea() : nullptr, rects.dividers,
                 rects.tiles.value(g->tabIds.indexOf(g->activeTabId)));
}

void TileController::setFullscreenTab(quint64 tabId) {
  if (fullscreenTab_ == tabId) return;
  fullscreenTab_ = tabId;
  if (!shown_) return;
  if (tabId) {
    overlay_->hide();
    sendOff(tabId);
  } else {
    send();
  }
}

void TileController::cycleActive(int step) {
  const TileGroup *g = shown_ ? group(*shown_) : nullptr;
  if (!g || g->tabIds.isEmpty()) return;
  const int n = g->tabIds.size();
  const int index = std::max(0, int(g->tabIds.indexOf(g->activeTabId)));
  show(g->id, g->tabIds[((index + step) % n + n) % n]);
}

QRect TileController::pageRect() const {
  QWidget *area = host_.pageArea ? host_.pageArea() : nullptr;
  return area ? QRect(QPoint(0, 0), area->size()) : QRect();
}

QRect TileController::activeTileRect() const {
  const TileGroup *g = shown_ ? group(*shown_) : nullptr;
  if (!g || fullscreenTab_) return pageRect();
  return computeTileRects(pageRect(), g->layout, g->tabIds.size(), g->ratios)
      .tiles.value(g->tabIds.indexOf(g->activeTabId), pageRect());
}

QVector<QRect> TileController::dividerRects() const {
  const TileGroup *g = shown_ ? group(*shown_) : nullptr;
  if (!g || fullscreenTab_) return {};
  return computeTileRects(pageRect(), g->layout, g->tabIds.size(), g->ratios).dividers;
}

void TileController::dragDivider(int index, const QPoint &pos) {
  TileGroup *g = shown_ ? mutableGroup(*shown_) : nullptr;
  if (!g || fullscreenTab_) return;
  g->ratios = tiling::dragDivider(pageRect(), g->layout, g->tabIds.size(), g->ratios, index, pos);
  send();
  emit groupsChanged();
}

TileDropTarget TileController::dropTarget(quint64 tabId, const QPoint &pagePos) const {
  if (!isAvailable() || fullscreenTab_ || tabId == 0) return {};
  if ((host_.tileable && !host_.tileable(tabId)) || host_.hostTabId(tabId).isEmpty()) return {};
  const TileGroup *shown = shown_ ? group(*shown_) : nullptr;
  const quint64 current = host_.currentTab ? host_.currentTab() : 0;
  if (!shown) {
    if (current == 0 || (host_.tileable && !host_.tileable(current)) || host_.hostTabId(current).isEmpty())
      return {};
  }
  return computeTileDropTarget(pageRect(), pagePos, tabId, current, shown);
}

bool TileController::updateDropPreview(quint64 tabId, const QPoint &pagePos) {
  const TileDropTarget target = dropTarget(tabId, pagePos);
  if (!target.valid) {
    overlay_->hideDropZone();
    return false;
  }
  overlay_->showDropZone(host_.pageArea ? host_.pageArea() : nullptr, target.previewRect);
  return true;
}

void TileController::clearDropPreview() { overlay_->hideDropZone(); }

bool TileController::applyDrop(quint64 tabId, const QPoint &pagePos) {
  clearDropPreview();
  const TileDropTarget target = dropTarget(tabId, pagePos);
  if (!target.valid || target.tabIds.size() < 2 || target.tabIds.size() > kMaxTiles) return false;
  if (shown_) {
    const QUuid id = *shown_;
    TileGroup *g = mutableGroup(id);
    if (!g) return false;
    if (!g->tabIds.contains(tabId)) {
      removeFromGroups(tabId, false);
      g = mutableGroup(id);
      if (!g) return false;
    }
    g->tabIds = target.tabIds;
    g->layout = target.layout == TileLayout::Grid && g->tabIds.size() < 3 ? TileLayout::Columns : target.layout;
    g->ratios = defaultRatios(g->layout, g->tabIds.size());
    emit groupsChanged();
    show(id, tabId);
    return true;
  }
  const auto created = tile(target.tabIds, target.layout);
  if (!created) return false;
  show(*created, tabId);
  return true;
}

void TileController::watchPageArea() {
  QWidget *area = host_.pageArea ? host_.pageArea() : nullptr;
  if (area == watchedArea_) return;
  if (watchedArea_) watchedArea_->removeEventFilter(this);
  watchedArea_ = area;
  if (area) area->installEventFilter(this);
}

bool TileController::eventFilter(QObject *watched, QEvent *event) {
  if (watched == watchedArea_ && event->type() == QEvent::Resize && shown_) send();
  // Moved in the window, same size: the host tiles are unchanged, only the
  // native divider and frame strips follow the page.
  if (watched == watchedArea_ && event->type() == QEvent::Move && shown_ && !fullscreenTab_) placeOverlay();
  return QObject::eventFilter(watched, event);
}

void TileController::connectSession() {
  auto *session = host_.session ? host_.session() : nullptr;
  if (!session || session == connectedSession_) return;
  if (connectedSession_) disconnect(connectedSession_, nullptr, this, nullptr);
  connectedSession_ = session;
  connect(session, &engine::GeckoSession::tileFocused, this, &TileController::onTileFocused);
  // A group restored at startup is shown before the engine is ready (no
  // tiling yet); it is sent once it is, and again after an engine restart.
  connect(session, &engine::GeckoSession::ready, this, [this] {
    sendRetries_ = 0;
    rejectRetries_ = 0;
    if (shown_) send();
  });
}

void TileController::onTileFocused(const QString &windowId, const QString &hostTabId) {
  const TileGroup *g = shown_ ? group(*shown_) : nullptr;
  if (!g || (host_.windowId && windowId != host_.windowId())) return;
  for (quint64 id : g->tabIds)
    if (host_.hostTabId(id) == hostTabId) {
      if (host_.activateTab) host_.activateTab(id);  // tabActivated() shows it active
      return;
    }
}

}  // namespace dalinira::tiling
