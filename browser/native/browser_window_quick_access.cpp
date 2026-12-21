#include "browser_window.h"
#include "desktop_tabs/tab_strip_widget.h"
#include "engine/engine_view.h"
#include "layout/browser_side_panel_controller.h"
#include "i18n/i18n.h"
#include <QMenu>
#include <QSet>
#include <optional>

using dalinira::i18n::I18n;

namespace {
QString shortcutKey(const QUrl &url) {
  return url.toString(QUrl::FullyEncoded);
}
bool sameDocument(const QUrl &left, const QUrl &right) {
  QUrl a = left.adjusted(QUrl::NormalizePathSegments);
  QUrl b = right.adjusted(QUrl::NormalizePathSegments);
  if (a.path().isEmpty()) a.setPath(QStringLiteral("/"));
  if (b.path().isEmpty()) b.setPath(QStringLiteral("/"));
  return a == b;
}
}

bool BrowserWindow::savedSiteShownIn(const BrowserProfileService::QuickAccessItem &item, const QUuid &workspace) const {
  const auto *registry = workspaceRegistry();
  if (!registry) return true;
  // Deleted workspaces do not count; with none left the site is the first's.
  bool anyKnown = false;
  for (const QUuid &id : item.workspaceIds) {
    if (!registry->find(id)) continue;
    anyKnown = true;
    if (id == workspace) return true;
  }
  return !anyKnown && workspace == registry->first().id;
}

QList<BrowserProfileService::QuickAccessItem> BrowserWindow::savedSitesHere() const {
  if (!services_.profileService) return {};
  const auto all = services_.profileService->quickAccessItems(currentEngineScope());
  if (!workspacesActive()) return all;
  // The active workspace's grid only.
  QList<BrowserProfileService::QuickAccessItem> here;
  for (const auto &item : all)
    if (savedSiteShownIn(item, activeWorkspace())) here.append(item);
  return here;
}

QVector<dalinira::layout::SidePanelQuickAccessItem> BrowserWindow::refreshSidePanelQuickAccess() {
  QVector<dalinira::layout::SidePanelQuickAccessItem> rows;
  // Every saved site keeps one owner tab per workspace that shows it, hidden
  // ones too; the grid shows this workspace's sites.
  const auto all = services_.profileService
      ? services_.profileService->quickAccessItems(currentEngineScope())
      : QList<BrowserProfileService::QuickAccessItem>{};
  const auto saved = savedSitesHere();
  QHash<QString, BrowserProfileService::QuickAccessItem> savedItems;
  for (const auto &item : all) savedItems.insert(shortcutKey(item.url), item);
  const auto *registry = workspaceRegistry();
  const bool workspacesOn = workspacesActive();
  // A tab's workspace counts even while workspaces are off, so switching
  // them off and on keeps every owner.
  const auto ownerWorkspace = [registry](const BrowserTabInfo &tab) {
    return registry ? registry->resolve(tab.workspaceId) : QUuid();
  };
  const auto ownerKey = [](const QString &site, const QUuid &workspace) {
    return site + QLatin1Char('\n') + workspace.toString(QUuid::WithoutBraces);
  };
  QSet<QString> bound;      // site + workspace
  QSet<QString> boundSite;  // site, any workspace
  // Independent of the tab's current navigation URL. Removing a shortcut (or
  // its workspace from it) releases the tab back to Open Tabs.
  for (auto &tab : tabs_) {
    if (tab.quickAccessUrl.isEmpty()) continue;
    const QString site = shortcutKey(tab.quickAccessUrl);
    const QString key = ownerKey(site, ownerWorkspace(tab));
    const auto saved = savedItems.constFind(site);
    const bool stays = saved != savedItems.constEnd() && !bound.contains(key) &&
                       (!workspacesOn || savedSiteShownIn(*saved, ownerWorkspace(tab)));
    if (!stays) {
      tab.quickAccessUrl = QUrl{};
      continue;
    }
    tab.quickAccessUrl = saved->url;
    bound.insert(key);
    boundSite.insert(site);
  }
  const int active = tabStrip_ ? tabStrip_->currentIndex() : -1;
  for (const auto &item : saved) {
    const QString site = shortcutKey(item.url);
    const bool hasOwner = workspacesOn ? bound.contains(ownerKey(site, activeWorkspace())) : boundSite.contains(site);
    // Converting the normal layout (or pinning an already-open website)
    // adopts its existing page instead of loading a duplicate browser tab.
    if (navigationInSidePanel() && !hasOwner) {
      int match = -1;
      for (int i = 0; i < tabs_.size(); ++i) {
        const auto &tab = tabs_[i];
        if (tab.isInternal || tab.isTransferProxy || !tab.quickAccessUrl.isEmpty() || !tabVisibleInWorkspace(i) ||
            !sameDocument(tabActionUrl(i), item.url))
          continue;
        if (match < 0 || i == active) match = i;
        if (i == active) break;
      }
      if (match >= 0) {
        tabs_[match].quickAccessUrl = item.url;
        bound.insert(ownerKey(site, ownerWorkspace(tabs_[match])));
        boundSite.insert(site);
      }
    }
    rows.append({item.url, item.title.isEmpty() ? item.url.host() : item.title, bookmarkFavicon(item.url)});
  }
  return rows;
}

void BrowserWindow::activateQuickAccessSite(const QUrl &url) {
  if (!services_.profileService) return;
  QUrl savedUrl;
  // Only this workspace's grid: a new tab then opens in its default container.
  for (const auto &item : savedSitesHere())
    if (shortcutKey(item.url) == shortcutKey(url)) { savedUrl = item.url; break; }
  if (savedUrl.isEmpty()) return;  // The shortcut may have been removed meanwhile.
  refreshSidePanelQuickAccess();
  // This workspace's owner (another workspace may have its own).
  for (int i = 0; i < tabs_.size(); ++i) {
    if (tabs_[i].quickAccessUrl == savedUrl && tabVisibleInWorkspace(i)) { switchTab(i); return; }
  }
  const int index = addNewTab(savedUrl);
  if (index >= 0 && index < tabs_.size()) tabs_[index].quickAccessUrl = savedUrl;
  updateSidePanelTabs();
  updateBookmarkButtonState();
}

bool BrowserWindow::canSaveTabToGrid(int index) const {
  if (index < 0 || index >= tabs_.size() || !services_.profileService || isIncognito()) return false;
  const auto &tab = tabs_[index];
  if (tab.isInternal || tab.isTransferProxy || !tab.quickAccessUrl.isEmpty()) return false;
  const QUrl url = tabActionUrl(index);
  return url.isValid() && (url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("http"));
}

bool BrowserWindow::saveTabToGrid(uint64_t tabId) {
  const int index = findIndexByTabId(tabId);
  if (!canSaveTabToGrid(index)) return false;
  auto *profile = services_.profileService;
  const QString scope = currentEngineScope();
  const QUrl page = tabActionUrl(index);
  const QString title = tabs_[index].title.isEmpty() ? page.host() : tabs_[index].title;
  const auto findSaved = [&]() -> std::optional<BrowserProfileService::QuickAccessItem> {
    for (const auto &item : profile->quickAccessItems(scope))
      if (sameDocument(item.url, page)) return item;
    return std::nullopt;
  };
  const QUuid here = workspacesActive() ? activeWorkspace() : QUuid();
  auto saved = findSaved();
  if (!saved) {
    if (!profile->addQuickAccess(page, title, scope)) return false;
    saved = findSaved();
    if (!saved) return false;
    // A new site belongs to this workspace (untagged while workspaces are off).
    if (!here.isNull()) profile->setQuickAccessWorkspace(saved->url, here, scope);
  } else if (!here.isNull() && !savedSiteShownIn(*saved, here)) {
    profile->setQuickAccessShownIn(saved->url, here, true, scope);  // saved elsewhere: shown here too
  }
  const int owner = findIndexByTabId(tabId);
  if (owner < 0) return false;
  // This tab owns the site here; another owner in the same workspace is
  // released. The stored workspace counts even while workspaces are off, so
  // other workspaces' owners keep their binding.
  const auto *registry = workspaceRegistry();
  const auto ownerWorkspace = [&](int i) { return registry ? registry->resolve(tabs_[i].workspaceId) : QUuid(); };
  for (int i = 0; i < tabs_.size(); ++i)
    if (i != owner && tabs_[i].quickAccessUrl == saved->url && ownerWorkspace(i) == ownerWorkspace(owner))
      tabs_[i].quickAccessUrl = QUrl{};
  tabs_[owner].quickAccessUrl = saved->url;
  updateSidePanelTabs();
  updateBookmarkButtonState();
  return true;
}

bool BrowserWindow::removeTabFromGrid(uint64_t tabId) {
  const int index = findIndexByTabId(tabId);
  if (index < 0 || tabs_[index].quickAccessUrl.isEmpty() || !services_.profileService) return false;
  auto *profile = services_.profileService;
  const QString scope = currentEngineScope();
  const QUrl site = tabs_[index].quickAccessUrl;
  tabs_[index].quickAccessUrl = QUrl{};  // the tab stays open as an ordinary one
  // This workspace's grid only; the last grid removes the site.
  bool removeSite = true;
  if (workspacesActive()) {
    const QUuid here = tabWorkspace(index);
    for (const auto &item : profile->quickAccessItems(scope)) {
      if (item.url != site) continue;
      if (!savedSiteShownIn(item, here)) removeSite = false;  // not in this grid: just let go
      break;
    }
    if (removeSite && profile->setQuickAccessShownIn(site, here, false, scope)) removeSite = false;
  }
  if (removeSite) profile->removeQuickAccess(site, scope);
  updateSidePanelTabs();
  updateBookmarkButtonState();
  return true;
}

void BrowserWindow::addSavedSiteWorkspacesMenu(QMenu *menu, const QUrl &site) {
  if (!menu || site.isEmpty() || !workspacesActive() || !services_.profileService) return;
  std::optional<BrowserProfileService::QuickAccessItem> saved;
  for (const auto &item : services_.profileService->quickAccessItems(currentEngineScope()))
    if (shortcutKey(item.url) == shortcutKey(site)) saved = item;
  if (!saved) return;
  QMenu *sub = menu->addMenu(I18n::text(QStringLiteral("side_panel.quick_access.shown_in")));
  sub->setObjectName(QStringLiteral("quickAccessWorkspacesMenu"));
  sub->setStyleSheet(menu->styleSheet());
  const auto workspaces = workspaceRegistry()->workspaces();
  int shownCount = 0;
  for (const auto &workspace : workspaces) shownCount += savedSiteShownIn(*saved, workspace.id) ? 1 : 0;
  const QUrl url = saved->url;
  for (const auto &workspace : workspaces) {
    const bool shown = savedSiteShownIn(*saved, workspace.id);
    QAction *item = sub->addAction(dalinira::core::WorkspaceRegistry::displayIcon(workspace) + QStringLiteral("  ") +
                                   workspace.name);
    item->setCheckable(true);
    item->setChecked(shown);
    item->setData(workspace.id);
    item->setEnabled(!shown || shownCount > 1);  // the last grid: "Kaldır" removes the site
    const QUuid id = workspace.id;
    connect(item, &QAction::triggered, this, [this, url, id](bool checked) {
      if (services_.profileService) services_.profileService->setQuickAccessShownIn(url, id, checked, currentEngineScope());
    });
  }
}

QUrl BrowserWindow::currentQuickAccessSite() const {
  const int index = tabStrip_ ? tabStrip_->currentIndex() : -1;
  return navigationInSidePanel() && index >= 0 && index < tabs_.size() ? tabs_[index].quickAccessUrl : QUrl{};
}
