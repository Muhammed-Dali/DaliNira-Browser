// Tab groups as side panel folders, at window level: one group-assignment
// entry point keeps a group's tabs together and never groups a pinned tab.
#include <QApplication>
#include <QSettings>
#include <QTemporaryDir>
#include <cstdlib>
#include <iostream>
#include "browser_window.h"
#include "recording_engine_backend.h"
#include "desktop_tabs/tab_group_model.h"
#include "layout/browser_layout_controller.h"
#include "layout/browser_side_panel.h"
#include <QListWidget>
#include <QToolButton>

#define CHECK(c) do { if (!(c)) { std::cerr << "Failed at " << __LINE__ << ": " << #c << '\n'; std::_Exit(1); } } while (false)
static void settle() { for (int i = 0; i < 8; ++i) QApplication::processEvents(); }

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  dalinira::test::ScopedRecordingBackend backend;
  QSettings().setValue(QStringLiteral("browser/layout"), QStringLiteral("classic"));
  QTemporaryDir directory;
  CHECK(directory.isValid());
  BrowserProfileService profile(directory.path(), nullptr);
  TabManager tabs;
  SessionStore sessions(directory.path());
  BrowserServices services; services.profileService = &profile; services.tabManager = &tabs; services.sessionStore = &sessions;
  BrowserWindow window(services);
  window.resize(1000, 700); window.show();
  const auto open = [&window](const char *url) { return window.tabInfo(window.addNewTab(QUrl(QString::fromLatin1(url)))).id; };
  const uint64_t a = open("https://a.example/"), b = open("https://b.example/"), c = open("https://c.example/"),
                 d = open("https://d.example/");
  settle();
  const auto order = [&window] {
    QVector<uint64_t> ids;
    for (int i = 0; i < window.tabCount(); ++i) ids.push_back(window.tabInfo(i).id);
    return ids;
  };
  CHECK(order() == (QVector<uint64_t>{a, b, c, d}));
  auto *groups = window.groupModel();
  CHECK(groups);

  // A new group, then D joins it: D moves next to A, the group stays together.
  window.createGroupFromExistingTab(a);
  settle();
  const auto groupA = window.groupForTab(a);
  CHECK(groupA.has_value());
  window.assignTabToGroup(d, groupA->id);
  settle();
  CHECK(order() == (QVector<uint64_t>{a, d, b, c}));
  CHECK(window.groupForTab(d).has_value() && window.groupForTab(d)->id == groupA->id);
  CHECK(groups->groupTabCount(groupA->id) == 2);

  // Pinning a grouped tab takes it out of its group; the group keeps A.
  window.toggleTabPin(window.findIndexByTabId(d));
  settle();
  CHECK(window.tabInfo(window.findIndexByTabId(d)).isPinned);
  CHECK(!window.groupForTab(d).has_value());
  CHECK(groups->hasGroup(groupA->id) && groups->groupTabCount(groupA->id) == 1);

  // A pinned tab assigned to a group is unpinned first.
  window.assignTabToGroup(d, groupA->id);
  settle();
  CHECK(!window.tabInfo(window.findIndexByTabId(d)).isPinned);
  CHECK(window.groupForTab(d).has_value());
  window.removeTabFromGroup(d);
  settle();
  CHECK(!window.groupForTab(d).has_value() && groups->groupTabCount(groupA->id) == 1);

  // The group's last tab leaves: the group is gone.
  window.removeTabFromGroup(a);
  settle();
  CHECK(groups->allGroups().isEmpty());

  // In a side layout: pinned tabs are grid icons, groups are folders, and the
  // folder state is the tab strip's own.
  using dalinira::layout::BrowserLayoutMode;
  using dalinira::layout::BrowserSidePanel;
  window.applyLayoutMode(BrowserLayoutMode::VerticalTabsLeft);
  window.layoutController()->setAutoHideEnabled(false);
  settle();
  auto *panel = window.findChild<BrowserSidePanel *>();
  auto *list = window.findChild<QListWidget *>(QStringLiteral("sidePanelTabList"));
  CHECK(panel && list);
  const auto gridTabs = [&window] {
    int count = 0;
    for (auto *button : window.findChildren<QToolButton *>(QStringLiteral("sidePanelQuickAccessButton")))
      if (!button->isHidden() && button->property("quickAccessTab").toInt() >= 0) ++count;
    return count;
  };
  const auto headers = [&window] {
    int count = 0;
    for (auto *header : window.findChildren<QWidget *>(QStringLiteral("sidePanelGroupHeader")))
      if (!header->isHidden()) ++count;
    return count;
  };
  window.toggleTabPin(window.findIndexByTabId(a));
  settle();
  CHECK(gridTabs() == 1);
  CHECK(list->item(panel->rowForTabIndex(window.findIndexByTabId(a)))->isHidden());
  window.createGroupFromExistingTab(b);
  settle();
  const auto groupB = window.groupForTab(b);
  CHECK(groupB.has_value());
  window.assignTabToGroup(c, groupB->id);
  settle();
  CHECK(headers() == 1);

  // The folder header toggles the group's own collapsed state.
  emit panel->groupCollapseToggled(groupB->id);
  settle();
  CHECK(groups->group(groupB->id)->collapsed);
  // A drop onto the folder asks the window to group the tab.
  emit panel->tabGroupDropRequested(window.findIndexByTabId(d), groupB->id);
  settle();
  CHECK(window.groupForTab(d).has_value() && window.groupForTab(d)->id == groupB->id);
  emit panel->tabGroupDropRequested(window.findIndexByTabId(d), QUuid());
  settle();
  CHECK(!window.groupForTab(d).has_value());
  // Dropping on the grid pins; dropping a grid icon on the list unpins.
  emit panel->tabPinDropRequested(window.findIndexByTabId(d), true);
  settle();
  CHECK(window.tabInfo(window.findIndexByTabId(d)).isPinned && gridTabs() == 2);
  emit panel->tabPinDropRequested(window.findIndexByTabId(d), false);
  settle();
  CHECK(!window.tabInfo(window.findIndexByTabId(d)).isPinned && gridTabs() == 1);

  // Classic and back: nothing is lost.
  window.applyLayoutMode(BrowserLayoutMode::Classic);
  settle();
  CHECK(gridTabs() == 0);
  window.applyLayoutMode(BrowserLayoutMode::VerticalTabsLeft);
  settle();
  CHECK(window.tabInfo(window.findIndexByTabId(a)).isPinned && gridTabs() == 1);
  CHECK(groups->group(groupB->id).has_value() && groups->group(groupB->id)->collapsed);
  CHECK(window.groupForTab(b).has_value() && window.groupForTab(c).has_value() && headers() == 1);

  // The side panel's bookmarks list can be hidden from Settings (every
  // window, kept in the profile); new bookmarks do not bring it back.
  {
    auto *bookmarks = panel->findChild<QWidget *>(QStringLiteral("sidePanelBookmarks"));
    CHECK(bookmarks);
    // Off until the user turns it on, even with bookmarks saved.
    CHECK(!dalinira::layout::sidePanelBookmarksVisible());
    dalinira::layout::SidePanelBookmarkNode root{QStringLiteral("Toolbar"), QStringLiteral("toolbar"), {}, {}, {}};
    root.children.push_back({QStringLiteral("A"), {}, QUrl(QStringLiteral("https://a.example/")), {}, {}});
    panel->setBookmarks({root});
    CHECK(bookmarks->isHidden());
    BrowserWindow::applySidePanelBookmarksToAllWindows(true);
    CHECK(!bookmarks->isHidden());
    BrowserWindow::applySidePanelBookmarksToAllWindows(false);
    CHECK(bookmarks->isHidden() && !dalinira::layout::sidePanelBookmarksVisible());
    panel->setBookmarks({root});
    CHECK(bookmarks->isHidden());
    BrowserWindow::applySidePanelBookmarksToAllWindows(true);
    CHECK(!bookmarks->isHidden() && dalinira::layout::sidePanelBookmarksVisible());
    panel->setBookmarks({});
    CHECK(bookmarks->isHidden());  // nothing saved: nothing shown
  }

  // The folder's tabs close: the folder goes.
  window.closeTab(window.findIndexByTabId(c));
  settle();
  window.closeTab(window.findIndexByTabId(b));
  settle();
  CHECK(headers() == 0 && groups->allGroups().isEmpty());
  std::cout << "PASS group assignment keeps groups together, pinned tabs never grouped\n";
  return 0;
}
