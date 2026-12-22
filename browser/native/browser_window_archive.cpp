// The tab archive's view of a window's tabs.
#include "browser_window.h"
#include "desktop_tabs/tab_performance_manager.h"
#include "engine/engine_view.h"
#include "session/tab_archive_store.h"
#include "tiling/tile_controller.h"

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
  facts.settled = services_.tabManager->usage().settled();
  return dalinira::reasonsToKeepOpen(facts, rules);
}
