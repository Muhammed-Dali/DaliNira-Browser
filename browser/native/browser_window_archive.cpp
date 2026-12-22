// The tab archive's view of a window's tabs.
#include "browser_window.h"

#include <QApplication>
#include <QBoxLayout>

#include "desktop_tabs/tab_performance_manager.h"
#include "desktop_tabs/tab_strip_widget.h"
#include "engine/engine_view.h"
#include "session/tab_archive_store.h"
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
