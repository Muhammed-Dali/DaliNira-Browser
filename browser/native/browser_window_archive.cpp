// The tab archive's view of a window's tabs.
#include "browser_window.h"

#include <QApplication>
#include <QBoxLayout>
#include <QDebug>
#include <QScopedValueRollback>

#include "core/workspace_registry.h"
#include "desktop_tabs/tab_archiver.h"
#include "desktop_tabs/tab_performance_manager.h"
#include "desktop_tabs/tab_strip_widget.h"
#include "engine/engine_view.h"
#include "session/tab_archive_store.h"
#include "settings/archive_page.h"
#include "tiling/tile_controller.h"
#include "tor/tor_ui_widgets.h"

dalinira::KeepOpenReasons BrowserWindow::reasonsToKeepTabOpen(int index, const dalinira::TabArchiveRules &rules) const {
  if (index < 0 || index >= tabs_.size() || !services_.tabManager) return dalinira::KeepOpenReason::NotReopenable;
  const BrowserTabInfo &tab = tabs_.at(index);
  const auto *record = services_.tabManager->record(tab.uuid);
  const auto *performance = services_.tabManager->performanceManager();
  if (!record || !tab.engineView || !performance) return dalinira::KeepOpenReason::NotReopenable;
  // A restored tab the user has not opened yet: its page holds nothing.
  const bool waiting = tab.deferredUrl.isValid();

  dalinira::TabArchiveFacts facts;
  facts.excludedWindow = isIncognito() || isWebAppWindow() || tab.webApp.has_value();
  facts.tor = tab.isTor;
  facts.onScreen = record->active;
  facts.tiled = tiles_ && tiles_->groupOf(tab.id).has_value();
  facts.pinned = tab.isPinned;
  facts.savedSite = !tab.quickAccessUrl.isEmpty();
  facts.inFolder = tab.groupId.has_value();
  facts.moving = tab.isTransferProxy || tab.transferPending;
  facts.loading = !waiting && (tab.isLoading || tab.engineView->isLoading());
  facts.mediaInUse = tab.engineView->isAudible() || tab.engineView->hasMediaInUse();
  facts.capturing = tab.activeCamera || tab.activeMicrophone;
  facts.leaveWarning = tab.engineView->hasLeaveWarning();
  facts.unsavedInput = waiting ? std::optional(false) : performance->unsavedInput(tab.uuid);
  facts.protections = performance->protectedReasons(tab.uuid);
  facts.url = waiting ? tab.deferredUrl : tab.engineView->url();
  // A file player's local address works only while it is open.
  facts.reopenable = !tab.isInternal && dalinira::session::TabArchiveStore::canStore(facts.url) &&
                     !tab.engineView->property("dalinira-trusted-local-media").toBool();
  facts.unusedMs = services_.tabManager->unusedMs(tab.uuid);
  facts.settled = services_.tabManager->usage().settled(rules.settleMs);
  return dalinira::reasonsToKeepOpen(facts, rules);
}

QList<BrowserWindow *> BrowserWindow::archiveWindows(const BrowserProfileService *profile) {
  QList<BrowserWindow *> windows;
  for (QWidget *widget : QApplication::topLevelWidgets()) {
    auto *window = qobject_cast<BrowserWindow *>(widget);
    if (window && profile && window->services_.profileService == profile && !window->isIncognito() &&
        !window->isWebAppWindow() && !window->isCaptureShell_ && !window->property("daliniraTabClosing").toBool())
      windows.append(window);
  }
  return windows;
}

void BrowserWindow::showArchiveNotice(QWidget *notice) {
  // Under the toolbars, above the page and the side panel.
  auto *layout = qobject_cast<QBoxLayout *>(torBanner_->parentWidget()->layout());
  layout->insertWidget(layout->indexOf(torBanner_) + 1, notice);
}

void BrowserWindow::closeArchivedTab(uint64_t tabId, std::function<void(bool closed)> done) {
  const int index = findIndexByTabId(tabId);
  if (index < 0) return done(true);  // gone already
  if (index == tabStrip_->currentIndex() || !tabs_[index].engineView) return done(false);
  tabs_[index].engineView->requestClose([window = QPointer<BrowserWindow>(this), tabId, done](bool allowed) {
    const int current = window && allowed ? window->findIndexByTabId(tabId) : -1;
    if (current >= 0) window->closeTabNow(current, false, true, true);
    done(allowed);
  });
}

dalinira::ReopenedTabs BrowserWindow::reopenArchivedTabs(const QSet<QUuid> &entries, bool show) {
  dalinira::ReopenedTabs result;
  if (!services_.tabArchiver || !services_.tabManager || !archiveWindows(services_.profileService).contains(this))
    return result;
  auto &store = services_.tabArchiver->store();
  // Only what is still there: another window may have opened an entry since.
  QVector<dalinira::session::ArchivedTab> wanted;
  for (const auto &batch : store.batches())
    for (const auto &tab : batch.tabs)
      if (entries.contains(tab.id)) wanted.append(tab);
  result.left = static_cast<int>(wanted.size());

  QSet<QUuid> opened;
  QVector<uint64_t> tabIds;
  for (const auto &tab : std::as_const(wanted)) {
    int index = -1;
    {
      // Unloaded, like a restored tab, until it is recorded and selected.
      const QScopedValueRollback<bool> defer(deferRestoredLoad_, true);
      index = addNewTab(tab.url, -1, false, tab.title, false, containerDeleted(tab.containerId) ? 0 : tab.containerId);
    }
    if (index < 0 || index >= tabs_.size()) continue;
    const auto *registry = workspaceRegistry();
    tabs_[index].workspaceId = registry && registry->find(tab.workspaceId) ? tab.workspaceId : QUuid();
    opened.insert(tab.id);
    tabIds.append(tabs_[index].id);
  }
  if (opened.isEmpty()) return result;
  applyWorkspaceVisibility();
  for (const uint64_t id : std::as_const(tabIds)) syncTabSleepingIndicator(tabs_[findIndexByTabId(id)].uuid);

  if (!saveReopenedTabs(tabIds)) {
    for (const uint64_t id : std::as_const(tabIds)) closeArchivedTab(id, [](bool) {});
    return result;
  }
  result.opened = static_cast<int>(opened.size());
  result.left -= result.opened;
  QString error;
  result.removed = store.removeTabs(opened, &error);
  if (!result.removed) qWarning().noquote() << "Tab archive:" << error;
  if (show && tabIds.size() == 1) switchTab(findIndexByTabId(tabIds.first()));
  return result;
}

// The session file holds one window's tabs. With more windows open it may be
// another one's: the tabs are added to it, and nothing in it is lost.
bool BrowserWindow::saveReopenedTabs(const QVector<uint64_t> &tabIds) {
  if (!services_.sessionStore) return false;
  QString error;
  bool saved = false;
  if (archiveWindows(services_.profileService).size() == 1) {
    saved = services_.sessionStore->save(*services_.tabManager, this, currentEngineScope(), &error);
  } else {
    QVector<SavedTab> tabs = services_.sessionStore->load(currentEngineScope());
    for (const uint64_t id : tabIds) {
      const int index = findIndexByTabId(id);
      SavedTab tab;
      tab.url = tabs_[index].deferredUrl;
      tab.title = tabs_[index].title;
      tab.containerId = tabContainerId(index);
      tab.workspaceId = tabs_[index].workspaceId;
      tabs.append(tab);
    }
    saved = services_.sessionStore->saveSavedTabs(tabs, currentEngineScope(), &error);
  }
  if (!saved) qWarning().noquote() << "Tab archive: session:" << error;
  return saved;
}
