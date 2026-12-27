#ifdef NDEBUG
#undef NDEBUG
#endif
#include <QApplication>
#include <QAbstractItemView>
#include <QClipboard>
#include <QColor>
#include <QCompleter>
#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QFocusEvent>
#include <QLineEdit>
#include <QPointer>
#include <QEventLoop>
#include <QTimer>
#include <QTemporaryDir>
#include <QSettings>
#include <cassert>
#include <iostream>

#include "browser_window.h"
#include "desktop_tabs/tab_strip_widget.h"
#include "core/browser_profile_service.h"
#include "engine/engine_backend.h"
#include "engine/engine_profile.h"
#include "engine/engine_storage_manager.h"
#include "engine/engine_view.h"
#include "core/workspace_registry.h"
#include "i18n/i18n.h"
#include "recording_engine_backend.h"
#include "tiling/tile_controller.h"
#include <QMenu>
#include <QMessageBox>
#include <QAction>
#include <QHash>
#include <QSet>
#include <memory>

namespace {

using dalinira::engine::EngineCapability;
using dalinira::engine::EngineType;

// An engine-free recording tab: records what the shared menus ask of it.
class RecordingEngineView final : public dalinira::engine::EngineView {
 public:
  explicit RecordingEngineView(QWidget *parent = nullptr, EngineType type = EngineType::Gecko)
      : EngineView(parent), type_(type) {}
  EngineType engineType() const override { return type_; }
  QUrl url() const override { return url_; }
  void load(const QUrl &url) override {
    url_ = url;
    emit urlChanged(url);
  }
  void downloadUrl(const QUrl &url) override { downloads.append(url); }
  void setEngineActive(bool active) override { engineActive = active; }
  bool isEngineActive() const override { return engineActive; }
  void runContextMenuEdit(const QString &command) override { editCommands.append(command); }
  dalinira::engine::WebAppManifest webApp() const override { return app; }
  dalinira::engine::WebAppManifest app;
  QList<QUrl> downloads;
  QStringList editCommands;
  bool engineActive = false;

 private:
  EngineType type_;
  QUrl url_;
};

// Answers capabilities as configured by each menu scenario.
class RecordingBackend final : public dalinira::engine::EngineBackend {
 public:
  explicit RecordingBackend(EngineType type = EngineType::Gecko)
      : type_(type), profile_(std::make_unique<dalinira::engine::EngineProfile>(type, QString())) {}
  EngineType engineType() const override { return type_; }
  QString name() const override { return QStringLiteral("Recording"); }
  QString layoutEngine() const override { return QStringLiteral("Recording"); }
  QString jsEngine() const override { return QStringLiteral("Recording"); }
  bool supportsCapability(EngineCapability capability) const override { return capabilities.contains(capability); }
  bool initialize(const dalinira::engine::EngineStorageManager &) override { return true; }
  dalinira::engine::EngineView *createView(QWidget *parent) override {
    auto *view = new RecordingEngineView(parent, type_);
    views.append(view);
    return view;
  }
  dalinira::engine::EngineProfile *profile() const override { return profile_.get(); }

  QSet<EngineCapability> capabilities;
  QList<RecordingEngineView *> views;

 private:
  EngineType type_;
  std::unique_ptr<dalinira::engine::EngineProfile> profile_;
};

struct MenuItem {
  QString text;
  bool enabled = false;
  QString toolTip;
};

// The named items of the menu `open` shows; optionally triggers one of them.
QHash<QString, MenuItem> menuItems(const std::function<void()> &open, const QString &trigger = {},
                                   QStringList *texts = nullptr) {
  auto items = std::make_shared<QHash<QString, MenuItem>>();
  QEventLoop inspection;
  bool inspected = false;
  QTimer::singleShot(30, [items, trigger, texts, &inspection, &inspected] {
    inspected = true;
    inspection.quit();
    auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
    if (!menu) return;
    QAction *chosen = nullptr;
    for (QAction *action : menu->actions()) {
      if (action->isSeparator()) continue;
      if (texts) texts->append(action->text());
      if (!action->objectName().isEmpty())
        items->insert(action->objectName(), {action->text(), action->isEnabled(), action->toolTip()});
      if (!trigger.isEmpty() && action->objectName() == trigger) chosen = action;
    }
    if (chosen) chosen->trigger();
    menu->close();
  });
  open();
  if (!inspected) inspection.exec();
  return *items;
}

void checkLinkSchemes(BrowserWindow &window, RecordingEngineView *view) {
  struct LinkCase { const char *url; bool enabled; };
  const LinkCase cases[] = {
      {"http://files.example/report.txt", true},
      {"https://files.example/report.txt?token=a%2Fb", true},
      {"HTTPS://files.example/%2Freport.txt", true},
      {"file:///tmp/report.txt", false}, {"data:text/plain,report", false},
      {"blob:https://files.example/example-id", false}, {"javascript:void(0)", false},
      {"mailto:person@example.com", false}, {"ftp://files.example/report.txt", false},
      {"dalinira://newtab/", false}, {"relative/report.txt", false}, {"", false}, {"https://[", false}};
  const QString why = I18n::text(QStringLiteral("context.save_link_unavailable_url"));
  for (const auto &test : cases) {
    const QUrl url(QString::fromUtf8(test.url), QUrl::StrictMode);
    const auto before = view->downloads.size();
    const auto items = menuItems([&] { window.showLinkContextMenu(url, {}, QPoint(200, 200)); },
                                 QStringLiteral("contextSaveLinkAction"));
    const auto item = items.value(QStringLiteral("contextSaveLinkAction"));
    assert(item.enabled == test.enabled);
    assert(view->downloads.size() == before + (test.enabled ? 1 : 0));
    if (test.enabled) assert(view->downloads.last() == url);
    else assert(item.toolTip == why);
  }
}

// "Open link in new tab" on an EngineView tab (Gecko, Gecko): the new view
// is created and loaded, but stays an unselected, inactive surface.
void checkBackgroundLinkTab(BrowserWindow &window, RecordingBackend *backend) {
  const QUrl linkUrl(QStringLiteral("https://example.com/background-link"));
  auto *source = window.currentEngineView();
  const int sourceIndex = window.tabStrip()->currentIndex();
  const int before = window.tabCount();
  const auto viewsBefore = backend->views.size();
  menuItems([&] { window.showLinkContextMenu(linkUrl, {}, QPoint(200, 200)); },
            QStringLiteral("contextOpenLinkTabAction"));
  assert(window.tabCount() == before + 1 && backend->views.size() == viewsBefore + 1);
  RecordingEngineView *opened = backend->views.last();
  assert(window.tabInfo(sourceIndex + 1).engineView == opened && opened->url() == linkUrl);
  assert(window.tabStrip()->currentIndex() == sourceIndex && window.currentEngineView() == source);
  assert(!opened->isEngineActive() && "the background surface stays hidden");
  window.switchTab(sourceIndex + 1);
  assert(window.currentEngineView() == opened && opened->isEngineActive());
  window.switchTab(sourceIndex);
  std::cout << "[PASS] " << dalinira::engine::engineKey(opened->engineType()).toStdString()
            << ": Open link in new tab opens a background tab\n";
}

// "Close duplicate tabs (N)" in the tab menu, one window per scenario.
struct DuplicateTabs {
  QTemporaryDir directory;
  BrowserProfileService profile{directory.path(), nullptr, nullptr, false};
  TabManager tabs{nullptr};
  BrowserServices services;
  std::unique_ptr<BrowserWindow> window;

  DuplicateTabs() {
    services.profileService = &profile;
    services.tabManager = &tabs;
    window = std::make_unique<BrowserWindow>(services, true);
    window->resize(1000, 700);
    window->show();
    QApplication::processEvents();
  }
  // A background tab (the window's first tab is always the current one).
  uint64_t add(const char *url, int container = 0, bool pinned = false) {
    const int index = window->addNewTab(QUrl(QString::fromLatin1(url)), -1, pinned, {}, false, container);
    assert(index >= 0);
    return window->tabInfo(index).id;
  }
  int at(uint64_t id) const { return window->findIndexByTabId(id); }
  uint64_t current() const { return window->tabInfo(window->tabStrip()->currentIndex()).id; }
  void select(uint64_t id) { window->switchTab(at(id)); }
  dalinira::test::RecordingView *view(uint64_t id) const {
    return static_cast<dalinira::test::RecordingView *>(window->tabInfo(at(id)).engineView.data());
  }
  QList<uint64_t> open() const {
    QList<uint64_t> ids;
    for (int i = 0; i < window->tabCount(); ++i) ids.append(window->tabInfo(i).id);
    return ids;
  }
  // The menu of the tab `id`; `choose` clicks the action.
  MenuItem menu(uint64_t id, bool choose = false, QStringList *texts = nullptr) {
    const QString name = QStringLiteral("tabCloseDuplicatesAction");
    const auto items = menuItems([&] { window->onTabContextMenuRequested(at(id), QPoint(200, 200)); },
                                 choose ? name : QString(), texts);
    assert(items.contains(name) && "the tab menu offers Close duplicate tabs");
    QApplication::processEvents();
    return items.value(name);
  }
  void expectCount(uint64_t id, int count) {
    const MenuItem item = menu(id);
    assert(item.enabled == (count > 0));
    assert(item.text == (count > 0
        ? I18n::text(QStringLiteral("tab.context.close_duplicates_count")).arg(count)
        : I18n::text(QStringLiteral("tab.context.close_duplicates"))));
  }
};

void checkCloseDuplicateTabs() {
  constexpr const char *kA = "https://a.example/page?q=1";
  constexpr const char *kB = "https://b.example/";
  constexpr const char *kOther = "https://other.example/";
  dalinira::engine::EngineBackend::registerBackend(EngineType::Gecko,
                                                   std::make_unique<dalinira::test::RecordingBackend>());
  dalinira::engine::EngineBackend::setSelectedEngineType(EngineType::Gecko);

  {  // Every duplicate goes, whichever tab was clicked; the whole address counts.
    DuplicateTabs t;
    const auto a1 = t.add(kA), b1 = t.add(kB), shown = t.add(kOther), a2 = t.add(kA), b2 = t.add(kB), a3 = t.add(kA);
    const auto anchor = t.add("https://a.example/page?q=1#part"), query = t.add("https://a.example/page?q=2");
    t.select(shown);
    t.expectCount(shown, 3);
    QStringList texts;
    t.menu(shown, false, &texts);
    const auto others = texts.indexOf(I18n::text(QStringLiteral("tab.context.close_others")));
    assert(others >= 0 &&
           texts.value(others + 1) == I18n::text(QStringLiteral("tab.context.close_duplicates_count")).arg(3));
    t.menu(shown, true);
    assert(t.open() == (QList<uint64_t>{a1, b1, shown, anchor, query}) && "the leftmost of each address stays");
    assert(t.at(a2) < 0 && t.at(b2) < 0 && t.at(a3) < 0);
    assert(t.current() == shown && "closing background tabs keeps the shown tab");
    t.expectCount(shown, 0);
    t.menu(shown, true);
    assert(t.window->tabCount() == 5 && "nothing to close");
  }
  {  // The current tab stays, wherever it is and whichever duplicate was clicked.
    DuplicateTabs t;
    const auto a1 = t.add(kA), a2 = t.add(kA), a3 = t.add(kA);
    t.select(a2);
    t.expectCount(a1, 2);
    t.menu(a1, true);
    assert(t.open() == QList<uint64_t>{a2} && t.current() == a2 && t.at(a3) < 0);
  }
  {  // Pinned tabs never close, and one of them is kept before an unpinned tab.
    DuplicateTabs t;
    const auto pin1 = t.add(kA, 0, true), pin2 = t.add(kA, 0, true), shown = t.add(kOther);
    t.select(shown);
    t.expectCount(shown, 0);
    const auto loose = t.add(kA);
    t.expectCount(shown, 1);
    t.menu(shown, true);
    assert(t.open() == (QList<uint64_t>{pin1, pin2, shown}) && t.at(loose) < 0);
    const auto active = t.add(kA), extra = t.add(kA);
    t.select(active);
    t.expectCount(active, 1);
    t.menu(active, true);
    assert(t.open() == (QList<uint64_t>{pin1, pin2, shown, active}) && t.at(extra) < 0);
  }
  {  // Split view tabs never close, and one is kept before a tab further left.
    DuplicateTabs t;
    const auto shown = t.add(kOther), left = t.add(kA), tiled1 = t.add(kA), tiled2 = t.add(kA);
    t.select(shown);
    dalinira::tiling::TileGroup group;
    group.tabIds = {tiled1, tiled2};
    group.activeTabId = tiled1;
    auto *tiles = t.window->tileController();
    assert(tiles && tiles->restoreGroup(group));
    t.expectCount(shown, 1);
    t.menu(shown, true);
    assert(t.open() == (QList<uint64_t>{shown, tiled1, tiled2}) && t.at(left) < 0);
    t.expectCount(shown, 0);
  }
  {  // The same address in another container is another page.
    DuplicateTabs t;
    const auto shown = t.add(kOther), plain = t.add(kA), work = t.add(kA, 2), personal = t.add(kA, 1);
    t.expectCount(shown, 0);
    const auto work2 = t.add(kA, 2);
    t.expectCount(shown, 1);
    t.menu(shown, true);
    assert(t.open() == (QList<uint64_t>{shown, plain, work, personal}) && t.at(work2) < 0);
  }
  {  // Only the active workspace: other workspaces' tabs neither count nor close.
    DuplicateTabs t;
    const auto general1 = t.add(kA), general2 = t.add(kB), general3 = t.add(kB);
    auto *registry = t.profile.workspaces();
    registry->setEnabled(true);
    const QUuid general = registry->first().id;
    const auto work = registry->add(QStringLiteral("Work"), QString(), QStringLiteral("orange"), 0);
    assert(t.window->workspacesActive() && work.has_value());
    t.window->switchWorkspace(work->id);
    const auto work1 = t.add(kA);
    t.expectCount(work1, 0);
    const auto work2 = t.add(kA);
    t.expectCount(work1, 1);
    t.menu(work1, true);
    assert(t.at(work1) >= 0 && t.at(work2) < 0);
    assert(t.at(general1) >= 0 && t.at(general2) >= 0 && t.at(general3) >= 0);
    assert(t.window->activeWorkspace() == work->id);
    t.window->switchWorkspace(general);
    t.expectCount(general1, 1);
  }
  {  // Restored tabs that were never loaded: compared by their real address, never loaded.
    DuplicateTabs t;
    QVector<SavedTab> saved;
    for (const char *url : {kA, kA, kB, kOther}) {
      SavedTab tab;
      tab.url = QUrl(QString::fromLatin1(url));
      tab.active = url == kOther;
      saved.push_back(tab);
    }
    t.window->restoreSession(saved);
    const auto ids = t.open();
    assert(ids.size() == 4 && t.current() == ids[3]);
    t.expectCount(ids[3], 1);
    t.menu(ids[2], true);
    assert(t.open() == (QList<uint64_t>{ids[0], ids[2], ids[3]}) && t.current() == ids[3]);
    for (const auto id : {ids[0], ids[2]})
      assert(t.window->tabInfo(t.at(id)).deferredUrl.isValid() && t.view(id)->navigations.isEmpty());
  }
  {  // Sleeping tabs are compared and closed asleep.
    DuplicateTabs t;
    const auto shown = t.add(kOther), a1 = t.add(kA), a2 = t.add(kA), b = t.add(kB);
    int changes = 0;
    for (const auto id : {a1, a2, b}) {
      t.view(id)->canSleep = true;
      assert(t.view(id)->setLifecycleState(dalinira::TabLifecycleState::Discarded));
      QObject::connect(t.view(id), &dalinira::engine::EngineView::lifecycleStateChanged, t.window.get(),
                       [&changes] { ++changes; });
    }
    t.expectCount(shown, 1);
    t.menu(shown, true);
    assert(t.open() == (QList<uint64_t>{shown, a1, b}) && t.current() == shown && changes == 0);
  }
  {  // A page with unsaved changes may refuse, as with any closed tab; the rest still close.
    DuplicateTabs t;
    const auto shown = t.add(kOther), a1 = t.add(kA), dirty = t.add(kA), a3 = t.add(kA);
    t.view(dirty)->allowClose = false;
    t.menu(shown, true);
    assert(t.open() == (QList<uint64_t>{shown, a1, dirty}) && t.at(a3) < 0);
    t.expectCount(shown, 1);
  }
  {  // The list is made anew at the click: the last tab of an address never closes.
    DuplicateTabs t;
    const auto shown = t.add(kOther), a1 = t.add(kA), a2 = t.add(kA);
    bool clicked = false;
    QTimer::singleShot(30, [&] {
      auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      assert(menu);
      t.window->closeTab(t.at(a1));
      for (QAction *action : menu->actions()) {
        if (action->objectName() != QLatin1String("tabCloseDuplicatesAction")) continue;
        assert(action->isEnabled());
        clicked = true;
        action->trigger();
      }
      menu->close();
    });
    t.window->onTabContextMenuRequested(t.at(shown), QPoint(200, 200));
    assert(clicked && t.at(a1) < 0 && t.at(a2) >= 0);
  }
  std::cout << "[PASS] tab menu: Close duplicate tabs keeps one tab of each address\n";
}

}  // namespace

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  app.setApplicationName(QStringLiteral("DaliNiraContextMenuTest"));

  QTemporaryDir root;
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, root.path());

  BrowserProfileService profile(root.path() + "/normal", nullptr, nullptr, false);
  BrowserServices services;
  services.profileService = &profile;

  // Record shared UI actions without launching a browser engine or network.
  auto initialBackend = std::make_unique<RecordingBackend>();
  initialBackend->capabilities = {EngineCapability::Navigation, EngineCapability::History,
      EngineCapability::Popups, EngineCapability::Print, EngineCapability::PrintToPdf,
      EngineCapability::PageSave, EngineCapability::Translation, EngineCapability::DevTools,
      EngineCapability::PrivateProfile, EngineCapability::Downloads};
  dalinira::engine::EngineBackend::registerBackend(EngineType::Gecko, std::move(initialBackend));
  dalinira::engine::EngineBackend::setSelectedEngineType(EngineType::Gecko);

  BrowserWindow window(services, true);
  window.resize(1000, 700);
  window.show();  // CTest uses offscreen; popups still need a visible native owner.
  QApplication::processEvents();

  // 1. Initial tab check
  window.addNewTab(QUrl(QStringLiteral("https://example.com/tab0")));
  window.addNewTab(QUrl(QStringLiteral("https://example.com/tab1")));
  window.addNewTab(QUrl(QStringLiteral("https://example.com/tab2")));
  window.addNewTab(QUrl(QStringLiteral("https://example.com/tab3")));

  assert(window.tabCount() == 4);
  assert(window.tabStrip()->count() == 4);

  // 2. Tab Pinning test
  assert(!window.allTabs()[0].isPinned);
  assert(!window.tabStrip()->isTabPinned(0));

  window.toggleTabPin(2); // Pin tab2 (url: example.com/tab2)
  assert(window.allTabs()[0].isPinned);
  assert(window.tabStrip()->isTabPinned(0));
  assert(window.allTabs()[0].url.toString() == QStringLiteral("https://example.com/tab2"));

  // Unpin it
  window.toggleTabPin(0);
  assert(!window.allTabs()[0].isPinned);
  assert(!window.tabStrip()->isTabPinned(0));

  // 3. Close tabs to the right
  // We have 4 tabs: 0, 1, 2, 3.
  window.closeTabsToRight(1);
  assert(window.tabCount() == 2);
  assert(window.tabStrip()->count() == 2);

  // 4. Close other tabs
  window.addNewTab(QUrl(QStringLiteral("https://example.com/tabExtra")));
  assert(window.tabCount() == 3);
  window.closeOtherTabs(1);
  assert(window.tabCount() == 1);
  assert(window.tabStrip()->count() == 1);

  // 5. Open incognito window
  BrowserWindow *incognitoWin = window.openIncognitoWindow();
  assert(incognitoWin != nullptr);
  assert(incognitoWin->isIncognito());
  assert(incognitoWin->tabCount() >= 1);
  assert(incognitoWin->tabInfo(0).title == QStringLiteral("Yeni Gizli Sekme"));
  assert(incognitoWin->tabStrip()->tabText(0) == QStringLiteral("Yeni Gizli Sekme"));
  delete incognitoWin;

  // A host without negotiated private browsing must still refuse the action.
  auto *recording = static_cast<RecordingBackend *>(dalinira::engine::EngineBackend::instance());
  recording->capabilities.remove(EngineCapability::PrivateProfile);
  bool refusalShown = false;
  QTimer::singleShot(20, [&] {
    auto *notice = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
    assert(notice);
    refusalShown = true;
    notice->accept();
  });
  assert(window.openIncognitoWindow() == nullptr && refusalShown);
  recording->capabilities.insert(EngineCapability::PrivateProfile);

  // 7. Bookmark context menu test
  const QUrl bmUrl(QStringLiteral("https://example.com/testbookmark"));
  profile.toggleBookmark(bmUrl);
  assert(profile.isBookmarked(bmUrl));

  QTimer::singleShot(10, [] {
    if (auto *w = QApplication::activePopupWidget()) {
      w->close();
    }
  });
  window.showBookmarkContextMenu(bmUrl, QStringLiteral("Test BM"), QPoint(100, 100));

  QTimer::singleShot(10, [] {
    if (auto *w = QApplication::activePopupWidget()) {
      w->close();
    }
  });
  window.showBookmarkContextMenu(QUrl(), QString(), QPoint(100, 100));

  // 8. User-initiated background tab opening.
  const int beforeNewTabCount = window.tabCount();
  const int beforeCurrentIndex = window.tabStrip()->currentIndex();
  auto *const beforeCurrentView = window.currentEngineView();
  const QUrl youtubeVideoUrl(QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ"));

  // Gecko's native content menu is asynchronous; wait for its named action.
  menuItems([&] {
    window.showLinkContextMenu(youtubeVideoUrl, QStringLiteral("Never Gonna Give You Up"), QPoint(200, 200));
  }, QStringLiteral("contextOpenLinkTabAction"));

  // 1. Exactly one new tab must be created, right after the current one
  assert(window.tabCount() == beforeNewTabCount + 1);
  const auto &newTab = window.tabInfo(beforeCurrentIndex + 1);
  // 2. Correct destination loaded
  assert(newTab.url == youtubeVideoUrl);
  // 3. Browser alive, view and page non-null
  assert(newTab.engineView != nullptr);
  assert(newTab.engineView->engineType() == EngineType::Gecko);
  // 4. It opened in the background: the current tab stays selected, shown
  assert(window.tabStrip()->currentIndex() == beforeCurrentIndex);
  assert(window.currentEngineView() == beforeCurrentView && window.currentEngineView() != newTab.engineView);
  std::cout << "[PASS] Gecko: Open link in new tab opens a background tab\n";

  // 10. Ordinary browser new tab
  const int beforeOrdinaryNewTab = window.tabCount();
  window.addNewTab(QUrl(QStringLiteral("dalinira://newtab/")));
  assert(window.tabCount() == beforeOrdinaryNewTab + 1);
  assert(window.tabInfo(window.tabCount() - 1).url == QUrl(QStringLiteral("dalinira://newtab/")));
  assert(window.tabStrip()->currentIndex() == window.tabCount() - 1 && "an ordinary new tab is still selected");

  // 11. EngineView context menu signal dispatch (Gecko / Gecko abstraction)
  {
    bool linkSignalReceived = false;
    bool selectionSignalReceived = false;
    bool pageSignalReceived = false;
    QUrl receivedUrl;

    dalinira::engine::EngineView dummyEngineView;
    QObject::connect(&dummyEngineView, &dalinira::engine::EngineView::linkContextMenuRequested,
                     [&linkSignalReceived, &receivedUrl](const QUrl &url, const QString &, const QPoint &) {
      linkSignalReceived = true;
      receivedUrl = url;
    });
    QObject::connect(&dummyEngineView, &dalinira::engine::EngineView::selectionContextMenuRequested,
                     [&selectionSignalReceived](const QString &, const QPoint &) {
      selectionSignalReceived = true;
    });
    QObject::connect(&dummyEngineView, &dalinira::engine::EngineView::pageContextMenuRequested,
                     [&pageSignalReceived](const QPoint &) {
      pageSignalReceived = true;
    });

    emit dummyEngineView.linkContextMenuRequested(youtubeVideoUrl, QStringLiteral("Video"), QPoint(100, 100));
    assert(linkSignalReceived && receivedUrl == youtubeVideoUrl);

    emit dummyEngineView.selectionContextMenuRequested(QStringLiteral("text"), QPoint(100, 100));
    assert(selectionSignalReceived);

    emit dummyEngineView.pageContextMenuRequested(QPoint(100, 100));
    assert(pageSignalReceived);
  }

  // 12. B1, Gecko tab: the menus keep every working item; the two
  //     permanently unavailable link items are gone.
  {
    const int youtubeIndex = [&] {
      for (int i = 0; i < window.tabCount(); ++i)
        if (window.tabInfo(i).url == youtubeVideoUrl) return i;
      return -1;
    }();
    assert(youtubeIndex >= 0);
    window.switchTab(youtubeIndex);
    assert(window.currentEngineView() != nullptr);
    for (const EngineCapability capability : {EngineCapability::Print, EngineCapability::PrintToPdf, EngineCapability::PageSave,
                                              EngineCapability::Translation, EngineCapability::DevTools,
                                              EngineCapability::PrivateProfile, EngineCapability::Downloads})
      assert(window.currentEngineSupports(capability));

    QStringList texts;
    const auto link = menuItems([&] { window.showLinkContextMenu(youtubeVideoUrl, QStringLiteral("Video"), QPoint(200, 200)); },
                                QString(), &texts);
    assert(texts == (QStringList{I18n::text(QStringLiteral("context.open_link_tab")),
                                 I18n::text(QStringLiteral("context.open_link_window")),
                                 I18n::text(QStringLiteral("context.open_link_incognito")),
                                 I18n::text(QStringLiteral("context.save_link_as")),
                                 I18n::text(QStringLiteral("context.copy_link_address")),
                                 I18n::text(QStringLiteral("library.edit_bookmark"))}));
    assert(link.value(QStringLiteral("contextSaveLinkAction")).enabled);
    assert(link.contains(QStringLiteral("contextOpenLinkIncognitoAction")) && !link.contains(QStringLiteral("contextInspectAction")));

    const auto page = menuItems([&] { window.showPageContextMenu(QPoint(200, 200)); });
    const QString why = I18n::text(QStringLiteral("common.unavailable_engine"));
    for (const QString &name : {QStringLiteral("contextSavePageAction"), QStringLiteral("contextPrintAction")})
      assert(page.value(name).enabled && page.value(name).toolTip != why);
    // Translate keeps its own rule (http/https pages only), and never the engine's reason.
    const QString scheme = window.currentTabUrl().scheme();
    const auto translate = page.value(QStringLiteral("contextTranslatePageAction"));
    assert(page.contains(QStringLiteral("contextTranslatePageAction")) && translate.toolTip != why);
    assert(translate.enabled == (scheme == QLatin1String("http") || scheme == QLatin1String("https")));
    assert(!page.contains(QStringLiteral("contextInspectAction")));
    std::cout << "[PASS] Gecko menus: every working item kept, placeholders removed\n";
  }

  // 13. B1, non-Gecko EngineView tab: "Save link as" goes through the
  //     engine's own download path; what the engine lacks is disabled
  //     (saying why) or hidden, never a silent no-op.
  {
    auto ownedBackend = std::make_unique<RecordingBackend>();
    RecordingBackend *backend = ownedBackend.get();
    backend->capabilities = {EngineCapability::Navigation, EngineCapability::PrivateProfile, EngineCapability::Downloads,
                             EngineCapability::Print, EngineCapability::PrintToPdf, EngineCapability::Translation};  // Gecko's
    dalinira::engine::EngineBackend::registerBackend(EngineType::Gecko, std::move(ownedBackend));
    dalinira::engine::EngineBackend::setSelectedEngineType(EngineType::Gecko);
    {
      BrowserWindow engineWindow(services, true);
      engineWindow.resize(1000, 700);
      engineWindow.addNewTab(QUrl(QStringLiteral("https://example.com/engine-page")));
      assert(backend->views.size() == 1 && engineWindow.currentEngineView() == backend->views.first());
      RecordingEngineView *view = backend->views.first();
      const QUrl linkUrl(QStringLiteral("https://files.example.com/report.pdf?id=7"));

      const auto link = menuItems([&] { engineWindow.showLinkContextMenu(linkUrl, QStringLiteral("Report"), QPoint(200, 200)); },
                                  QStringLiteral("contextSaveLinkAction"));
      assert(link.value(QStringLiteral("contextSaveLinkAction")).enabled);
      assert(view->downloads == QList<QUrl>{linkUrl} && "saved through EngineView::downloadUrl with the exact URL");
      assert(link.contains(QStringLiteral("contextOpenLinkIncognitoAction")));
      assert(!link.contains(QStringLiteral("contextInspectAction")) && "no developer tools on this engine");

      const auto page = menuItems([&] { engineWindow.showPageContextMenu(QPoint(200, 200)); });
      assert(page.value(QStringLiteral("contextPrintAction")).enabled);
      assert(page.value(QStringLiteral("contextSavePageAction")).enabled && "falls back to Save as PDF");
      assert(page.value(QStringLiteral("contextTranslatePageAction")).enabled);
      assert(!page.contains(QStringLiteral("contextInspectAction")));
      std::cout << "[PASS] EngineView tab: Save link as uses the engine's download path\n";

      // Gecko: one owned popup, never a nested exec() per request. Repeated
      // requests replace it; the engine's dismiss signal (a page click) and
      // another menu close it; a closed menu is destroyed.
      {
        const auto liveMenus = [&engineWindow] {
          int open = 0;
          for (QMenu *menu : engineWindow.findChildren<QMenu *>(QStringLiteral("geckoContentContextMenu")))
            if (menu->isVisible()) ++open;
          return open;
        };
        engineWindow.showPageContextMenu(QPoint(200, 200));
        QPointer<QMenu> first = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        assert(first && first->objectName() == QLatin1String("geckoContentContextMenu") && liveMenus() == 1 &&
               "Gecko page menu returns at once as the single owned popup");
        emit view->pageContextMenuRequested(QPoint(220, 220));
        emit view->linkContextMenuRequested(linkUrl, QStringLiteral("Report"), QPoint(240, 240));
        QApplication::processEvents();
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        assert(liveMenus() == 1 && !first && "a new request replaces and destroys the previous menu");
        emit view->contextMenuDismissRequested();
        QApplication::processEvents();
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        assert(liveMenus() == 0 && engineWindow.findChildren<QMenu *>(QStringLiteral("geckoContentContextMenu")).isEmpty() &&
               "a page click dismisses and destroys the menu");
        engineWindow.showPageContextMenu(QPoint(200, 200));
        assert(liveMenus() == 1);
        bool contentClosedBeforeBookmark = false;
        menuItems([&] {
          // The bookmark menu is modal (exec): by then the content menu is gone.
          QTimer::singleShot(10, [&] { contentClosedBeforeBookmark = liveMenus() == 0; });
          engineWindow.showBookmarkContextMenu(QUrl(QStringLiteral("https://example.com/b")), QStringLiteral("B"), QPoint(210, 210));
        });
        assert(contentClosedBeforeBookmark && "opening the bookmark menu closes the page menu first");
        QApplication::processEvents();
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        assert(liveMenus() == 0);
        std::cout << "[PASS] Gecko tab: one content menu at a time, dismissed by page clicks and other menus\n";
      }

      // A page text field's edit menu (context-menu-edit-v1): the field's
      // editor state decides the entries, the clipboard decides Paste, and a
      // chosen command goes back to the view that reported the field.
      {
        QGuiApplication::clipboard()->setText(QStringLiteral("pasted words"));
        emit view->editableContextMenuRequested(dalinira::engine::EditCanUndo | dalinira::engine::EditCanSelectAll,
                                                QPoint(200, 200));
        QApplication::processEvents();
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        assert(menu && menu->objectName() == QLatin1String("geckoContentContextMenu") &&
               "the edit menu is the single owned content popup");
        QHash<QString, QAction *> byText;
        for (QAction *action : menu->actions())
          if (!action->isSeparator()) byText.insert(action->text(), action);
        const auto item = [&byText](const char *key) { return byText.value(I18n::text(QString::fromLatin1(key))); };
        assert(byText.size() == 6);
        assert(item("omnibox.context.undo") && item("omnibox.context.undo")->isEnabled());
        assert(item("omnibox.context.cut") && !item("omnibox.context.cut")->isEnabled());
        assert(item("context.copy") && !item("context.copy")->isEnabled());
        assert(item("omnibox.context.paste") && item("omnibox.context.paste")->isEnabled());
        assert(item("omnibox.context.delete") && !item("omnibox.context.delete")->isEnabled());
        assert(item("omnibox.context.select_all") && item("omnibox.context.select_all")->isEnabled());
        item("omnibox.context.paste")->trigger();
        QApplication::processEvents();
        assert(view->editCommands == QStringList{QStringLiteral("paste")} && "the command reaches the view");
        if (QApplication::activePopupWidget()) QApplication::activePopupWidget()->close();
        QApplication::processEvents();
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

        QGuiApplication::clipboard()->clear();
        emit view->editableContextMenuRequested(0, QPoint(200, 200));
        QApplication::processEvents();
        menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        assert(menu);
        for (QAction *action : menu->actions())
          assert((action->isSeparator() || !action->isEnabled()) && "nothing to do: every entry disabled");
        menu->close();
        QApplication::processEvents();
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        std::cout << "[PASS] Gecko tab: a text field's edit menu runs its command in the page\n";
      }

      // The address bar's menu (as in Brave): it replaces an open suggestion
      // list, and the list does not come back when the focus returns from it.
      {
        engineWindow.show();
        QApplication::processEvents();
        auto *omnibox = engineWindow.findChild<QLineEdit *>(QStringLiteral("omnibox"));
        // This window's own list: other windows of the test have one too, and
        // the application's widget list has no stable order.
        QWidget *suggestions = omnibox && omnibox->completer() ? omnibox->completer()->popup() : nullptr;
        assert(omnibox && suggestions && suggestions->objectName() == QLatin1String("omnibox-suggestions"));
        omnibox->clear();
        suggestions->show();  // as if the focused empty bar listed its history
        QApplication::processEvents();
        emit omnibox->customContextMenuRequested(QPoint(10, 5));
        assert(!suggestions->isVisible() && "the menu request closes the suggestion list at once");
        QApplication::processEvents();
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        assert(menu && menu->objectName() == QLatin1String("omniboxContextMenu") && !suggestions->isVisible() &&
               "the address bar menu is the only popup");
        menu->close();
        QApplication::processEvents();
        QFocusEvent back(QEvent::FocusIn, Qt::PopupFocusReason);
        QApplication::sendEvent(omnibox, &back);
        QApplication::processEvents();
        assert(!suggestions->isVisible() && "the focus coming back from the menu does not reopen the list");
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        engineWindow.hide();
        QApplication::processEvents();
        std::cout << "[PASS] address bar menu replaces the suggestion list and keeps it closed\n";
      }

      // An installable page on the manifest's origin shows the Install action.
      {
        engineWindow.show();
        QApplication::processEvents();
        auto *omnibox = engineWindow.findChild<QLineEdit *>(QStringLiteral("omnibox"));
        assert(omnibox);
        QAction *install = nullptr;
        for (QAction *action : omnibox->actions())
          if (action->objectName() == QLatin1String("installAppAction")) install = action;
        assert(install && !install->isVisible() && "hidden on a page that is no web app");
        const QUrl scope(QStringLiteral("https://app.example/"));
        const QUrl start = scope.resolved(QUrl(QStringLiteral("start")));
        const QString appName = QStringLiteral("Example App");
        view->app = {true, appName, start, scope, scope.resolved(QUrl(QStringLiteral("icon.png"))),
                     QColor(QStringLiteral("#ff0000"))};
        emit view->webAppChanged();
        assert(!install->isVisible() && "hidden when the page and manifest have different origins");
        view->load(start);
        emit view->loadFinished(true);
        emit view->webAppChanged();
        assert(install->isVisible() && install->toolTip() == I18n::text(QStringLiteral("webapp.install_action")));
        install->trigger();
        auto *popup = qobject_cast<QDialog *>(QApplication::activePopupWidget());
        assert(popup && popup->objectName() == QLatin1String("webAppPopup") && !popup->isModal());
        auto *name = popup->findChild<QLabel *>(QStringLiteral("webAppName"));
        auto *host = popup->findChild<QLabel *>(QStringLiteral("webAppHost"));
        auto *confirm = popup->findChild<QPushButton *>(QStringLiteral("webAppConfirm"));
        assert(name && name->text() == appName && name->textFormat() == Qt::PlainText);
        assert(host && host->text() == start.host() && host->textFormat() == Qt::PlainText);
        assert(confirm && confirm->isEnabled());
        popup->close();
        view->app = {};
        emit view->webAppChanged();
        assert(!install->isVisible() && "gone when the page is no longer installable");
        engineWindow.hide();
        QApplication::processEvents();
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        std::cout << "[PASS] web app: Install button follows the page and opens the confirmation\n";
      }

      checkLinkSchemes(engineWindow, view);
      checkBackgroundLinkTab(engineWindow, backend);
      {
        auto privateProfile = std::make_shared<BrowserProfileService>(root.path() + QStringLiteral("/private-profile"),
                                                                    nullptr, nullptr, true);
        auto privateServices = services;
        privateServices.profileService = privateProfile.get();
        privateServices.privateProfileOwner = privateProfile;
        privateServices.sessionStore = nullptr;
        BrowserWindow privateWindow(privateServices, true);
        assert(privateWindow.isIncognito());
        privateWindow.addNewTab(QUrl(QStringLiteral("https://example.com/private-engine-page")));
        auto *privateView = static_cast<RecordingEngineView *>(privateWindow.currentEngineView());
        assert(privateView);
        checkLinkSchemes(privateWindow, privateView);
      }
      std::cout << "[PASS] Gecko normal/private menus: HTTP(S) routed exactly; unsupported schemes disabled with reason\n";

      // Reduced-capability backend: unavailable actions stay disabled.
      backend->capabilities = {EngineCapability::Navigation, EngineCapability::History, EngineCapability::Popups};
      const auto downloadsBeforeUnsupported = view->downloads.size();
      const QString why = I18n::text(QStringLiteral("common.unavailable_engine"));
      const auto geckoLink = menuItems([&] { engineWindow.showLinkContextMenu(linkUrl, QStringLiteral("Report"), QPoint(200, 200)); },
                                       QStringLiteral("contextSaveLinkAction"));
      assert(!geckoLink.value(QStringLiteral("contextSaveLinkAction")).enabled &&
             geckoLink.value(QStringLiteral("contextSaveLinkAction")).toolTip == why);
      assert(view->downloads.size() == downloadsBeforeUnsupported && "a disabled item does nothing");
      assert(!geckoLink.contains(QStringLiteral("contextOpenLinkIncognitoAction")));
      const auto geckoPage = menuItems([&] { engineWindow.showPageContextMenu(QPoint(200, 200)); });
      for (const QString &name : {QStringLiteral("contextSavePageAction"), QStringLiteral("contextPrintAction"),
                                  QStringLiteral("contextTranslatePageAction")})
        assert(!geckoPage.value(name).enabled && geckoPage.value(name).toolTip == why);
      std::cout << "[PASS] EngineView tab with Gecko capabilities: unsupported items disabled or hidden\n";
    }
    dalinira::engine::EngineBackend::setSelectedEngineType(EngineType::Gecko);
  }

  {
    auto backend = std::make_unique<RecordingBackend>(EngineType::Gecko);
    backend->capabilities = {EngineCapability::Navigation, EngineCapability::History, EngineCapability::Popups};
    dalinira::engine::EngineBackend::registerBackend(EngineType::Gecko, std::move(backend));
    dalinira::engine::EngineBackend::setSelectedEngineType(EngineType::Gecko);
    {
      BrowserWindow geckoWindow(services, true);
      geckoWindow.addNewTab(QUrl(QStringLiteral("https://example.com/gecko-page")));
      auto *view = static_cast<RecordingEngineView *>(geckoWindow.currentEngineView());
      assert(view && view->engineType() == EngineType::Gecko);
      checkBackgroundLinkTab(geckoWindow, static_cast<RecordingBackend *>(
          dalinira::engine::EngineBackend::backendForType(EngineType::Gecko)));
      for (const QString &url : {QStringLiteral("http://files.example/report"), QStringLiteral("https://files.example/report"),
                                 QStringLiteral("file:///tmp/report.txt"), QStringLiteral("data:text/plain,report")}) {
        const auto items = menuItems([&] { geckoWindow.showLinkContextMenu(QUrl(url), {}, QPoint(200, 200)); },
                                     QStringLiteral("contextSaveLinkAction"));
        const auto item = items.value(QStringLiteral("contextSaveLinkAction"));
        assert(!item.enabled && item.toolTip == I18n::text(QStringLiteral("common.unavailable_engine")));
        assert(view->downloads.isEmpty());
      }
    }
    dalinira::engine::EngineBackend::setSelectedEngineType(EngineType::Gecko);
    std::cout << "[PASS] Gecko menu: capability denial applies to every tested scheme\n";
  }

  checkCloseDuplicateTabs();

  std::cout << "All context menu and tab/bookmark management tests passed successfully!\n";
  return 0;
}
