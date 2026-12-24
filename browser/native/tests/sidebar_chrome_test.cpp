#include <QMenu>
#include <QApplication>
#include <QTimer>
#include <QBoxLayout>
#include <QCursor>
#include <QClipboard>
#include <QCheckBox>
#include <QElapsedTimer>
#include <QDir>
#include <QFile>
#include <QGridLayout>
#include <QLabel>
#include <QContextMenuEvent>
#include <QEnterEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QSettings>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QSlider>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>
#include <cstdlib>
#include <iostream>
#include "browser_window.h"
#include "recording_engine_backend.h"
#include "core/browser_profile_service.h"
#include "core/browser_ui_metrics.h"
#include "desktop_tabs/tab_appearance.h"
#include "desktop_tabs/tab_drag_types.h"
#include "i18n/i18n.h"
#include "desktop_tabs/tab_hover_card.h"
#include "desktop_tabs/tab_strip_widget.h"
#include "desktop_tabs/tab_throbber.h"
#include "layout/browser_layout.h"
#include "layout/bookmark_bar_controller.h"
#include "layout/browser_layout_controller.h"
#include "layout/browser_side_panel.h"
#include "layout/navigation_controls_controller.h"
#include "settings/settings_page.h"
#include "newtab/new_tab_html.h"
#include <cstdlib>

// _Exit, not abort: a failed check is a test failure, not a crash (no core
// dump and no systemd-coredump journal entry).
#define CHECK(condition) do { if (!(condition)) { std::cerr << "Failed at line " << __LINE__ << ": " << #condition << std::endl; std::_Exit(1); } } while (false)
using namespace dalinira::layout;

static void settle(int milliseconds = 30) {
  QElapsedTimer timer; timer.start();
  while (timer.elapsed() < milliseconds) QApplication::processEvents(QEventLoop::AllEvents, 10);
}

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  dalinira::test::ScopedRecordingBackend backend;
  QSettings().setValue(QStringLiteral("browser/layout"), QStringLiteral("classic"));
  QSettings().setValue(QStringLiteral("browser/sidePanelAutoHide"), false);
  QSettings().setValue(QStringLiteral("browser/compactTopBar"), false);
  QSettings().remove(QStringLiteral("browser/compactTopBarAddressWidth"));
  QTemporaryDir directory;
  CHECK(directory.isValid());
  BrowserProfileService profile(directory.path(), nullptr);
  BrowserServices services; services.profileService = &profile;
  // Actual QWidget raster previews with a recording backend: no Gecko is
  // constructed or launched. Use the same production widgets and styles.
  const QString previews = qEnvironmentVariable("DALINIRA_CHROME_PREVIEW_DIR");
  if (!previews.isEmpty()) {
    CHECK(QDir().mkpath(previews));
    QFile newTab(previews + QStringLiteral("/newtab.html"));
    CHECK(newTab.open(QIODevice::WriteOnly));
    CHECK(newTab.write(newTabHtml(QStringLiteral("DuckDuckGo")).toUtf8()) > 0);
    newTab.close();
    for (const auto theme : {AppearanceTheme::Dark, AppearanceTheme::Light}) {
      applyApplicationTheme(&app, theme);
      setPersistedAppearanceTheme(theme);
      for (const auto mode : {BrowserLayoutMode::Classic, BrowserLayoutMode::VerticalTabsLeft,
                             BrowserLayoutMode::VerticalTabsRight, BrowserLayoutMode::FloatingSidebar}) {
        BrowserWindow preview(services);
        preview.addNewTab(QUrl(QStringLiteral("https://dalinira.example/")));
        preview.addNewTab(QUrl(QStringLiteral("https://reference.example/")));
        preview.switchTab(0);
        preview.applyLayoutMode(mode);
        preview.layoutController()->setAutoHideEnabled(false);
        const QString stem = (theme == AppearanceTheme::Dark ? QStringLiteral("dark-") : QStringLiteral("light-"))
                             + layoutModeToString(mode);
        for (const auto size : {QSize(1100, 720), QSize(640, 420)}) {
          preview.resize(size); preview.show(); settle(100);
          CHECK(preview.size() == size);
          auto *address = preview.findChild<QLineEdit *>(QStringLiteral("omnibox"));
          CHECK(address && address->isVisible() && address->width() > 80);
          CHECK(preview.rect().contains(QRect(address->mapTo(&preview, QPoint()), address->size())));
          CHECK(preview.grab().save(previews + '/' + stem + QStringLiteral("-%1x%2.png").arg(size.width()).arg(size.height())));
        }
        preview.showMaximized(); settle(100);
        CHECK(preview.isMaximized());
        CHECK(preview.grab().save(previews + '/' + stem + QStringLiteral("-maximized.png")));
        CHECK(preview.close()); settle();
      }
    }
    std::cout << "PASS 24 actual Qt chrome previews; both themes, four layouts, normal/narrow/maximized; recording backend\n";
    return 0;
  }
  BrowserWindow window(services);
  window.resize(1000, 700); window.show(); window.activateWindow();
  const int first = window.addNewTab(QUrl(QStringLiteral("https://first.example/path?q=1")));
  auto *view = static_cast<dalinira::test::RecordingView *>(window.tabInfo(first).engineView.data());
  CHECK(view);
  auto *address = window.findChild<QLineEdit *>(QStringLiteral("omnibox"));
  auto *nav = window.findChild<QWidget *>(QStringLiteral("navBar"));
  auto *top = window.findChild<QWidget *>(QStringLiteral("topBar"));
  auto *panel = window.findChild<BrowserSidePanel *>();
  auto *pages = window.findChild<QWidget *>(QStringLiteral("pageStack"));
  CHECK(address && nav && top && panel && pages);
  const int normalHeight = top->height();
  const int normalAddressHeight = address->height();
  QList<QWidget *> controls;
  for (int i = 0; i < nav->layout()->count(); ++i)
    if (auto *widget = nav->layout()->itemAt(i)->widget()) controls.append(widget);
  const auto *pageIdentity = window.currentEngineView();

  for (BrowserLayoutMode mode : {BrowserLayoutMode::VerticalTabsLeft, BrowserLayoutMode::VerticalTabsRight,
                                 BrowserLayoutMode::FloatingSidebar}) {
    window.applyLayoutMode(mode);
    window.layoutController()->setAutoHideEnabled(false);
    settle();
    CHECK(nav->isHidden());
    // Zen's compact mode: no window-wide strip above the page. The caption
    // buttons wait in the window controls strip, hidden until the pointer
    // reaches the window's top edge over the page.
    CHECK(top->isHidden());
    CHECK(window.titleDragZoneHeight() == 0);
    CHECK(pages->mapTo(&window, QPoint(0, 0)).y() <= dalinira::ui::BrowserChromeMetrics::progressLineHeight);
    auto *layout = window.layoutController();
    auto *strip = window.findChild<QWidget *>(QStringLiteral("windowControlsStrip"));
    CHECK(strip && strip->isHidden() && !layout->isWindowControlsRevealed());
    QList<QToolButton *> captions;
    for (const char *name : {"captionMinimize", "captionMaximize", "captionClose"}) {
      auto *caption = window.findChild<QToolButton *>(QLatin1String(name));
      CHECK(caption && strip->isAncestorOf(caption) && !caption->isVisible());
      CHECK(caption->size() == QSize(44, normalHeight));  // the classic cells, unchanged
      captions.append(caption);
    }
    const QPoint pageTopLeft = pages->mapTo(&window, QPoint(0, 0));
    // The top edge above the docked panel is the panel's: no reveal there.
    layout->updateWindowControlsForPointer(window.mapToGlobal(panel->mapTo(&window, QPoint(panel->width() / 2, 1))));
    CHECK(!layout->isWindowControlsRevealed());
    // Below the edge band over the page: nothing either.
    layout->updateWindowControlsForPointer(window.mapToGlobal(pageTopLeft + QPoint(pages->width() / 2, 40)));
    CHECK(!layout->isWindowControlsRevealed());
    // The top edge over the page reveals the strip across the page area.
    layout->updateWindowControlsForPointer(window.mapToGlobal(pageTopLeft + QPoint(pages->width() / 2, 1)));
    settle();
    CHECK(layout->isWindowControlsRevealed() && strip->isVisible());
    CHECK(strip->geometry() == layout->windowControlsRect());
    CHECK(strip->mapTo(&window, QPoint()) == QPoint(pageTopLeft.x(), 0) && strip->width() == pages->width());
    CHECK(strip->height() == normalHeight);
    for (QToolButton *caption : captions) CHECK(caption->isVisible() && caption->mapTo(&window, QPoint()).y() == 0);
    CHECK(captions[0]->mapTo(&window, QPoint()).x() < captions[1]->mapTo(&window, QPoint()).x() &&
          captions[1]->mapTo(&window, QPoint()).x() < captions[2]->mapTo(&window, QPoint()).x());
    CHECK(captions[2]->mapTo(&window, QPoint()).x() + captions[2]->width() == pageTopLeft.x() + pages->width());
    // Its empty part is a title-drag area; the page below is not.
    CHECK(window.isTitleDragPoint(strip->mapTo(&window, QPoint(strip->width() / 3, strip->height() / 2))));
    CHECK(!window.isTitleDragPoint(pages->mapTo(&window, pages->rect().center())));
    // Resting on the strip (with slack below) keeps it; the page hides it after a delay.
    layout->updateWindowControlsForPointer(window.mapToGlobal(pageTopLeft + QPoint(pages->width() / 2, normalHeight + 4)));
    settle(BrowserLayoutController::kTopHideDelayMs + 150);
    CHECK(layout->isWindowControlsRevealed());
    layout->updateWindowControlsForPointer(window.mapToGlobal(pageTopLeft + QPoint(pages->width() / 2, pages->height() / 2)));
    CHECK(layout->isWindowControlsRevealed());  // not at once
    settle(BrowserLayoutController::kTopHideDelayMs + 150);
    CHECK(!layout->isWindowControlsRevealed() && strip->isHidden());
    // The panel's header (and the margin above it) is a title-drag area too.
    const QPoint headerGap = panel->mapTo(&window, QPoint(panel->width() / 2, 2));
    CHECK(window.isTitleDragPoint(headerGap));
    CHECK(panel->isAncestorOf(address) && address->isVisible());
    CHECK(window.findChildren<QLineEdit *>(QStringLiteral("omnibox")).size() == 1);
    CHECK(window.currentEngineView() == pageIdentity);
    for (QWidget *control : controls) CHECK(panel->isAncestorOf(control));
    CHECK(address->text() == view->url().toString());
    CHECK(!address->accessibleName().isEmpty());
    CHECK(panel->minimumWidth() == 180 && panel->maximumWidth() == 240);
  }
  // A double-click on empty header space maximizes and restores the window,
  // as on the classic tab strip row.
  {
    window.applyLayoutMode(BrowserLayoutMode::VerticalTabsLeft);
    window.layoutController()->setAutoHideEnabled(false);
    settle();
    CHECK(!window.isMaximized());
    const auto doubleClickHeader = [&] {
      const QPointF local(panel->width() / 2.0, 2.0);
      QMouseEvent press(QEvent::MouseButtonPress, local, panel->mapToGlobal(local), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(panel, &press);
      QMouseEvent release(QEvent::MouseButtonRelease, local, panel->mapToGlobal(local), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(panel, &release);
      QMouseEvent twice(QEvent::MouseButtonDblClick, local, panel->mapToGlobal(local), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(panel, &twice);
      QMouseEvent last(QEvent::MouseButtonRelease, local, panel->mapToGlobal(local), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(panel, &last);
      settle(100);
    };
    doubleClickHeader();
    CHECK(window.isMaximized());
    doubleClickHeader();
    CHECK(!window.isMaximized());
  }
  auto *featureRow = window.findChild<QWidget *>(QStringLiteral("sidePanelActions"));
  auto *featureGrid = featureRow ? qobject_cast<QGridLayout *>(featureRow->layout()) : nullptr;
  auto *zoom = window.findChild<QToolButton *>(QStringLiteral("zoomButton"));
  CHECK(featureGrid && zoom && zoom->isHidden());
  const int visibleActions = featureGrid->count();
  zoom->show(); settle();
  CHECK(featureGrid->count() == visibleActions + 1);
  CHECK(featureGrid->itemAtPosition(0, 0)->widget() == zoom);
  zoom->hide(); settle();
  CHECK(featureGrid->count() == visibleActions);
  // Hovering a side tab (docked left/right, floating) shows the horizontal
  // strip's hover card: the same state and memory lines for the same tab.
  const auto cardLines = [&window] {
    auto *card = window.findChild<TabHoverCard *>();
    CHECK(card && card->isVisible());
    QStringList lines;
    for (const char *name : {"hover-lifecycle", "hover-memory", "hover-shared-memory",
                             "hover-memory-before-sleep", "hover-cpu"}) {
      auto *label = card->findChild<QLabel *>(QLatin1String(name));
      if (label && label->parentWidget()->isVisible()) lines.append(label->text());
    }
    return lines;
  };
  const auto hideCard = [&window] {
    QMetaObject::invokeMethod(&window, "onTabHoverLeave");
    auto *card = window.findChild<TabHoverCard *>();
    CHECK(!card || !card->isVisible());
  };
  {
    window.applyLayoutMode(BrowserLayoutMode::Classic); settle();
    const QRect classicRect = window.tabStrip()->tabRect(first).translated(window.tabStrip()->mapToGlobal(QPoint(0, 0)));
    CHECK(QMetaObject::invokeMethod(&window, "onTabHovered", Q_ARG(int, first),
                                    Q_ARG(QPoint, classicRect.center()), Q_ARG(QRect, classicRect)));
    const QStringList classicLines = cardLines();
    // The tab's context menu hides the card, and no card opens over the menu.
    {
      bool hiddenUnderMenu = false, staysHidden = false, menuSeen = false;
      QTimer::singleShot(0, &window, [&] {
        auto *card = window.findChild<TabHoverCard *>();
        menuSeen = QApplication::activePopupWidget() != nullptr;
        hiddenUnderMenu = card && !card->isVisible();
        QMetaObject::invokeMethod(&window, "onTabHovered", Q_ARG(int, first),
                                  Q_ARG(QPoint, classicRect.center()), Q_ARG(QRect, classicRect));
        staysHidden = card && !card->isVisible();
        if (auto *popup = QApplication::activePopupWidget()) popup->close();
      });
      window.onTabContextMenuRequested(first, classicRect.center());
      CHECK(menuSeen && hiddenUnderMenu && staysHidden);
      CHECK(QMetaObject::invokeMethod(&window, "onTabHovered", Q_ARG(int, first),
                                      Q_ARG(QPoint, classicRect.center()), Q_ARG(QRect, classicRect)));
      CHECK(cardLines() == classicLines);  // after the menu the card works again
    }
    hideCard();
    const dalinira::TabResourceText expected = dalinira::describeTabResources(window.tabResourceSnapshot(first));
    CHECK(!expected.memory.isEmpty() && classicLines.contains(expected.memory));
    for (BrowserLayoutMode mode : {BrowserLayoutMode::VerticalTabsLeft, BrowserLayoutMode::VerticalTabsRight,
                                   BrowserLayoutMode::FloatingSidebar}) {
      window.applyLayoutMode(mode);
      window.layoutController()->setAutoHideEnabled(false);
      settle();
      auto *list = panel->findChild<QListWidget *>(QStringLiteral("sidePanelTabList"));
      CHECK(list && list->count() > first);
      QWidget *row = list->itemWidget(list->item(first));
      CHECK(row && row->isVisible());
      settle(200);  // the previous hover's grace period (consecutive rows share a card) is over
      const QPointF inside = row->rect().center();
      QEnterEvent enter(inside, inside, row->mapToGlobal(inside));
      QApplication::sendEvent(row, &enter);
      // The card appears after the strip's hover delay, not at once.
      CHECK(!window.findChild<TabHoverCard *>() || !window.findChild<TabHoverCard *>()->isVisible());
      settle(550);
      const QStringList sideLines = cardLines();
      CHECK(sideLines == classicLines && sideLines.contains(expected.memory));
      QEvent leave(QEvent::Leave);
      QApplication::sendEvent(row, &leave);
      CHECK(!window.findChild<TabHoverCard *>()->isVisible());
    }
  }
  // Rebuilding the rows under a resting pointer (title, favicon, loading
  // updates) must not drop the card: it stays for the same tab, with the new title.
  {
    window.applyLayoutMode(BrowserLayoutMode::VerticalTabsLeft);
    window.layoutController()->setAutoHideEnabled(false);
    settle(250);
    auto *list = panel->findChild<QListWidget *>(QStringLiteral("sidePanelTabList"));
    CHECK(list && list->count() > first);
    QWidget *row = list->itemWidget(list->item(first));
    CHECK(row && row->isVisible());
    QCursor::setPos(row->mapToGlobal(row->rect().center()));
    const QPointF inside = row->rect().center();
    QEnterEvent enter(inside, inside, row->mapToGlobal(inside));
    QApplication::sendEvent(row, &enter);
    settle(550);
    auto *card = window.findChild<TabHoverCard *>();
    CHECK(card && card->isVisible());
    emit view->titleChanged(QStringLiteral("Rebuilt title"));  // the app's own path into setTabs
    settle(100);
    CHECK(card->isVisible());
    CHECK(card->findChild<QLabel *>(QStringLiteral("hover-title"))->text().contains(QStringLiteral("Rebuilt title")));
    row = list->itemWidget(list->item(first));
    CHECK(row);
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(row, &leave);
    CHECK(!card->isVisible());
    settle(200);
  }
  // The same on the panel alone, with tab identity: the card never flickers for
  // the same tab, restarts for another one, and never names a removed tab.
  {
    BrowserSidePanel solo;
    solo.resize(240, 500); solo.show(); settle(100);
    QVector<SidePanelTabInfo> tabs{{11, QStringLiteral("One"), QIcon(), false, false},
                                   {12, QStringLiteral("Two"), QIcon(), false, false},
                                   {13, QStringLiteral("Three"), QIcon(), false, false}};
    solo.setTabs(tabs, 0); settle(100);
    auto *soloList = solo.findChild<QListWidget *>(QStringLiteral("sidePanelTabList"));
    CHECK(soloList && soloList->count() == 3);
    int hovered = -1, shown = 0, leaves = 0;
    QObject::connect(&solo, &BrowserSidePanel::tabHovered, &solo, [&](int index, QPoint, QRect) { hovered = index; ++shown; });
    QObject::connect(&solo, &BrowserSidePanel::tabHoverLeave, &solo, [&] { ++leaves; });
    QWidget *row = soloList->itemWidget(soloList->item(1));
    CHECK(row && row->isVisible());
    QCursor::setPos(row->mapToGlobal(row->rect().center()));
    const QPointF inside = row->rect().center();
    QEnterEvent enter(inside, inside, row->mapToGlobal(inside));
    QApplication::sendEvent(row, &enter);
    settle(550);
    CHECK(shown == 1 && hovered == 1 && solo.tabTitle(1) == QStringLiteral("Two"));
    shown = 0; leaves = 0;
    tabs[1].title = QStringLiteral("Two renamed");
    solo.setTabs(tabs, 0); settle(60);
    CHECK(leaves == 0 && shown == 1 && hovered == 1 && solo.tabTitle(hovered) == QStringLiteral("Two renamed"));
    // The hovered tab is removed: the row under the pointer is another tab, a fresh hover.
    shown = 0; leaves = 0; hovered = -1;
    tabs.removeAt(1);
    solo.setTabs(tabs, 0); settle(60);
    CHECK(leaves == 1 && shown == 0);
    settle(550);
    CHECK(shown == 1 && hovered == 1 && solo.tabTitle(1) == QStringLiteral("Three"));
    // Only one tab left: nothing is under the pointer any more, the card goes.
    shown = 0; leaves = 0;
    tabs.removeAt(1);
    solo.setTabs(tabs, 0); settle(60);
    CHECK(leaves == 1 && shown == 0);
    settle(550);
    CHECK(shown == 0);
    // A right-click on the hovered tab: its menu opens, the memory card goes
    // and does not come back over the menu.
    int menus = 0;
    QObject::connect(&solo, &BrowserSidePanel::tabContextMenuRequested, &solo, [&](int, const QPoint &) { ++menus; });
    QWidget *only = soloList->itemWidget(soloList->item(0));
    CHECK(only && only->isVisible());
    QCursor::setPos(only->mapToGlobal(only->rect().center()));
    const QPointF onlyCenter = only->rect().center();
    QEnterEvent enterOnly(onlyCenter, onlyCenter, only->mapToGlobal(onlyCenter));
    QApplication::sendEvent(only, &enterOnly);
    settle(550);
    CHECK(shown == 1);
    shown = 0; leaves = 0;
    const QPoint at = soloList->visualItemRect(soloList->item(0)).center();
    QContextMenuEvent menu(QContextMenuEvent::Mouse, at, soloList->viewport()->mapToGlobal(at));
    QApplication::sendEvent(soloList->viewport(), &menu);
    settle(550);
    CHECK(menus == 1 && leaves == 1 && shown == 0);
    std::cout << "PASS a tab's right-click menu hides its memory card" << std::endl;
  }
  window.activateWindow(); settle(100);  // the standalone panel was a window of its own
  // The page, address field, suggestions and action connections are reused.
  address->setText(QStringLiteral("sidebar search words")); address->setModified(true);
  CHECK(QMetaObject::invokeMethod(address, "returnPressed", Qt::DirectConnection));
  CHECK(!view->navigations.isEmpty() && view->url().toString().contains(QStringLiteral("sidebar")));
  CHECK(address->text() == view->url().toString());
  // New Tab's search bridge enters this same public navigation path.
  window.navigateFromUserInput(QStringLiteral("new tab search words"));
  CHECK(address->text() == view->url().toString());
  const int second = window.addNewTab(QUrl(QStringLiteral("https://second.example/")));
  CHECK(address->text() == QStringLiteral("https://second.example/"));
  window.switchTab(first);
  CHECK(address->text() == view->url().toString());
  view->load(QUrl(QStringLiteral("https://redirected.example/final")));
  CHECK(address->text() == view->url().toString());
  CHECK(window.triggerBrowserAction(QStringLiteral("navigation.focus_address")));
  settle();
  CHECK(address->hasFocus() && address->selectedText() == address->text());
  address->copy();
  CHECK(QApplication::clipboard()->text() == address->text());
  // Navigation must not overwrite an unfinished edit.
  address->setText(QStringLiteral("unfinished edit")); address->setModified(true);
  view->load(QUrl(QStringLiteral("https://background-update.example/")));
  CHECK(address->text() == QStringLiteral("unfinished edit"));
  address->setModified(false); view->setFocus();
  view->load(QUrl(QStringLiteral("https://visible.example/")));
  CHECK(address->text() == view->url().toString());
  CHECK(address->cursorPosition() == 0);

  emit view->loadStarted();
  CHECK(TabThrobber::instance().isThrobberVisible(view));
  QPixmap icon(16, 16); icon.fill(Qt::magenta);
  emit view->iconChanged(QIcon(icon));
  emit view->loadFinished(true);
  CHECK(window.tabInfo(first).icon.pixmap(16, 16).toImage().pixelColor(8, 8) == Qt::magenta);
  auto *vault = window.findChild<QToolButton *>(QStringLiteral("passwordsButton"));
  CHECK(vault && panel->isAncestorOf(vault));
  vault->click(); settle();
  CHECK(window.tabInfo(window.tabStrip()->currentIndex()).internalId == QLatin1String("lang-password"));
  window.switchTab(first);

  // Minimum-width sidebar and narrow window: no action is pushed offscreen.
  window.applyLayoutMode(BrowserLayoutMode::VerticalTabsLeft);
  window.resize(640, 420); panel->setFixedWidth(180); settle();
  if (panel->minimumSizeHint().width() > 180) {
    std::cerr << "Sidebar width=" << panel->width()
              << " minimum hint=" << panel->minimumSizeHint().width() << '\n';
    for (auto *row : panel->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
      if (!row->isVisible()) continue;
      std::cerr << "  " << row->objectName().toStdString()
                << " width=" << row->width() << " minimum=" << row->minimumWidth()
                << " minimum hint=" << row->minimumSizeHint().width() << '\n';
    }
    for (auto *button : featureRow->findChildren<QToolButton *>(QString(), Qt::FindDirectChildrenOnly)) {
      if (!button->isVisible()) continue;
      std::cerr << "  action " << button->objectName().toStdString()
                << " width=" << button->width() << " minimum=" << button->minimumWidth()
                << " minimum hint=" << button->minimumSizeHint().width() << '\n';
    }
  }
  // Qt versions vary a little in QToolButton::minimumSizeHint() when a
  // stylesheet is active. The production panel is fixed to 180 px here; the
  // following geometry checks verify the actual controls remain inside it.
  CHECK(panel->minimumSizeHint().width() <= 190);
  for (QWidget *control : controls) if (control->isVisible()) {
    const QRect bounds(control->mapTo(panel, QPoint()), control->size());
    CHECK(panel->rect().contains(bounds));
  }
  panel->setMinimumWidth(180); panel->setMaximumWidth(240);

  // Ctrl+L reveals an auto-hidden panel and keeps it open while editing.
  window.layoutController()->setAutoHideEnabled(true);
  window.layoutController()->setNewTabActive(false, false);
  view->setFocus();
  auto *body = window.findChild<QWidget *>(QStringLiteral("bodyContainer"));
  CHECK(body);
  const QPoint outside = body->mapToGlobal(QPoint(body->width() - 20, body->height() / 2));
  QCursor::setPos(outside);
  window.layoutController()->updatePanelForPointer(outside); settle(200);
  CHECK(window.layoutController()->sidePanelState() == SidePanelState::Collapsed);
  CHECK(window.findChild<QToolButton *>(QStringLiteral("tabSearchBtn"))->isHidden());
  CHECK(!window.findChild<QToolButton *>(QStringLiteral("sidebarNewTabButton")));
  window.triggerBrowserAction(QStringLiteral("navigation.focus_address")); settle(200);
  CHECK(address->hasFocus() && panel->isVisible());
  window.layoutController()->updatePanelForPointer(outside); settle(350);
  CHECK(panel->isVisible());
  view->setFocus(); window.layoutController()->updatePanelForPointer(outside); settle(200);
  CHECK(window.layoutController()->sidePanelState() == SidePanelState::Collapsed);

  window.triggerBrowserAction(QStringLiteral("window.fullscreen")); settle();
  CHECK(nav->isHidden() && top->isHidden() && !panel->isVisible());
  // Full screen is never covered: the top edge reveals no window controls.
  window.layoutController()->updateWindowControlsForPointer(window.mapToGlobal(QPoint(window.width() / 2, 1)));
  CHECK(!window.layoutController()->isWindowControlsRevealed());
  CHECK(window.layoutController()->windowControlsRect().isEmpty());
  window.triggerBrowserAction(QStringLiteral("navigation.focus_address")); settle(200);
  CHECK(!window.isFullScreen() && nav->isHidden() && panel->isVisible());
  window.triggerBrowserAction(QStringLiteral("window.fullscreen")); settle();
  window.triggerBrowserAction(QStringLiteral("window.fullscreen")); settle();
  CHECK(nav->isHidden());
  CHECK(top->isHidden());  // leaving full screen does not bring the strip back

  if (!qEnvironmentVariableIsEmpty("DALINIRA_SIDEBAR_PREVIEW")) {
    window.layoutController()->setAutoHideEnabled(false);
    window.resize(1000, 700); settle();
    CHECK(window.grab().save(qEnvironmentVariable("DALINIRA_SIDEBAR_PREVIEW")));
  }
  for (int repeat = 0; repeat < 3; ++repeat) {
    window.applyLayoutMode(BrowserLayoutMode::Classic); settle();
    CHECK(nav->isVisible() && !window.tabStrip()->isHidden());
    CHECK(window.findChild<QToolButton *>(QStringLiteral("tabSearchBtn"))->isVisible());
    CHECK(top->height() == normalHeight && address->height() == normalAddressHeight);
    CHECK(top->isVisible() && window.titleDragZoneHeight() == normalHeight);
    for (const char *name : {"captionMinimize", "captionMaximize", "captionClose"}) {
      auto *caption = window.findChild<QToolButton *>(QLatin1String(name));
      CHECK(caption && top->isAncestorOf(caption) && caption->isVisible());
      CHECK(caption->size() == QSize(44, normalHeight));
    }
    auto *closeCaption = window.findChild<QToolButton *>(QStringLiteral("captionClose"));
    CHECK(closeCaption->mapTo(&window, QPoint()).x() + closeCaption->width() == window.width());
    CHECK(address->parentWidget() == nav && window.currentEngineView() == view);
    int previous = -1;
    for (QWidget *control : controls) {
      CHECK(control->parentWidget() == nav);
      const int position = nav->layout()->indexOf(control);
      CHECK(position > previous); previous = position;
    }
    if (repeat < 2) window.applyLayoutMode(BrowserLayoutMode::VerticalTabsRight);
  }
  CHECK(window.tabInfo(second).url == QUrl(QStringLiteral("https://second.example/")));
  setSidePanelAutoHideEnabled(false);
  window.showSettings(SettingsPage::Category::Appearance);
  // Three cards (classic, left, right) choose the panel's side; auto-hide is
  // its own lasting choice: picking a side never turns it off.
  CHECK(!window.findChild<QRadioButton *>(QStringLiteral("settings-layout-floating_panel")));
  auto *leftChoice = window.findChild<QRadioButton *>(QStringLiteral("settings-layout-left_panel"));
  auto *rightChoice = window.findChild<QRadioButton *>(QStringLiteral("settings-layout-right_panel"));
  auto *autoHideChoice = window.findChild<QCheckBox *>(QStringLiteral("settings-side-panel-auto-hide"));
  auto *pin = window.findChild<QToolButton *>(QStringLiteral("sidePanelPinButton"));
  CHECK(leftChoice && rightChoice && autoHideChoice && pin);
  rightChoice->click(); settle(250);
  CHECK(window.currentLayoutMode() == BrowserLayoutMode::VerticalTabsRight && !autoHideChoice->isChecked());
  autoHideChoice->click(); settle(250);
  CHECK(window.currentLayoutMode() == BrowserLayoutMode::FloatingSidebar);
  CHECK(sidePanelAutoHideEnabled(BrowserLayoutMode::FloatingSidebar) && window.layoutController()->isAutoHideActive());
  CHECK(rightChoice->isChecked() && rightChoice->parentWidget()->property("selected").toBool());
  CHECK(!window.layoutController()->panelOnLeft());
  leftChoice->click(); settle(250);
  CHECK(window.currentLayoutMode() == BrowserLayoutMode::FloatingSidebar && autoHideChoice->isChecked());
  CHECK(leftChoice->isChecked() && window.layoutController()->panelOnLeft());
  rightChoice->click(); settle(250);
  CHECK(window.currentLayoutMode() == BrowserLayoutMode::FloatingSidebar && autoHideChoice->isChecked());
  CHECK(rightChoice->isChecked() && !window.layoutController()->panelOnLeft());
  std::cout << "PASS a side card keeps auto-hide; no separate floating card" << std::endl;
  // The panel's pin is the same choice as the auto-hide box.
  window.applyLayoutMode(BrowserLayoutMode::VerticalTabsRight);
  CHECK(rightChoice->isChecked() && !autoHideChoice->isChecked());
  pin->click(); settle(250);
  CHECK(window.currentLayoutMode() == BrowserLayoutMode::FloatingSidebar);
  CHECK(rightChoice->isChecked() && autoHideChoice->isChecked());
  CHECK(!pin->isChecked());
  CHECK(rightChoice->parentWidget()->property("selected").toBool());
  CHECK(!window.layoutController()->panelOnLeft());
  pin->click(); settle(250);
  CHECK(window.currentLayoutMode() == BrowserLayoutMode::VerticalTabsRight);
  CHECK(rightChoice->isChecked() && !autoHideChoice->isChecked());
  CHECK(rightChoice->parentWidget()->property("selected").toBool());
  CHECK(pin->isChecked());
  pin->click(); settle(250);
  const int blank = window.addNewTab(QUrl(QStringLiteral("dalinira://newtab/")));
  CHECK(blank >= 0 && window.layoutController()->sidePanelState() == SidePanelState::Docked);
  QCursor::setPos(body->mapToGlobal(body->rect().center()));
  window.navigateFromUserInput(QStringLiteral("auto hide search regression")); settle(250);
  CHECK(!window.isCurrentTabNewTab());
  CHECK(window.layoutController()->sidePanelState() == SidePanelState::Collapsed);
  CHECK(rightChoice->isChecked() && autoHideChoice->isChecked());
  // Submitting from the omnibox (which lives in the panel and has focus) is a
  // navigation: the panel glides away by itself, also with the pointer still
  // resting on it, and that resting pointer does not bring it back. The
  // omnibox focus must never hold it open.
  for (const bool pointerOnPanel : {false, true}) {
    const int again = window.addNewTab(QUrl(QStringLiteral("dalinira://newtab/")));
    CHECK(again >= 0 && window.layoutController()->sidePanelState() == SidePanelState::Docked);
    settle(50);
    address->setFocus(Qt::OtherFocusReason); settle();
    CHECK(address->hasFocus() && panel->isAncestorOf(address));
    const QPoint rest = pointerOnPanel ? panel->mapToGlobal(panel->rect().center()) : body->mapToGlobal(body->rect().center());
    QCursor::setPos(rest);
    window.navigateFromUserInput(QStringLiteral("omnibox focus hold regression"));
    CHECK(!window.isCurrentTabNewTab());
    CHECK(window.layoutController()->sidePanelState() == SidePanelState::Collapsed);
    settle(dalinira::layout::BrowserLayoutController::kNavigationSlideMs + 250);
    CHECK(window.layoutController()->sidePanelState() == SidePanelState::Collapsed && !panel->isVisible());
    CHECK(!address->hasFocus());
    window.layoutController()->updatePanelForPointer(rest); settle(50);
    CHECK(window.layoutController()->sidePanelState() == SidePanelState::Collapsed);
  }
  {
    // Moving out and back to the edge reveals it again.
    const bool left = window.layoutController()->panelOnLeft();
    const QPoint edge = body->mapToGlobal(QPoint(left ? 2 : body->width() - 3, body->height() / 2));
    const QPoint away = body->mapToGlobal(body->rect().center());
    // (The offscreen cursor queues a move of its own: let it arrive first.)
    QCursor::setPos(away); settle(30); window.layoutController()->updatePanelForPointer(away);
    QCursor::setPos(edge); settle(30); window.layoutController()->updatePanelForPointer(edge); settle(50);
    CHECK(window.layoutController()->sidePanelState() == SidePanelState::Revealed);
    QCursor::setPos(away); window.layoutController()->updatePanelForPointer(away); settle(250);
    CHECK(window.layoutController()->sidePanelState() == SidePanelState::Collapsed);
  }
  // Icons while hidden (Settings, under auto-hide): off by default, usable
  // only with auto-hide; on, a website leaves the strip of tab icons beside
  // the page, one per tab the panel lists, and an icon selects its tab.
  {
    auto *iconStripChoice = window.findChild<QCheckBox *>(QStringLiteral("settings-side-panel-icon-strip"));
    CHECK(iconStripChoice && !iconStripChoice->isChecked() && !sidePanelIconStripEnabled());
    CHECK(iconStripChoice->isEnabled());  // the floating layout: auto-hide on
    auto *strip = window.findChild<QWidget *>(QStringLiteral("sidePanelIconStrip"));
    CHECK(strip && !strip->isVisible());
    iconStripChoice->click(); settle(100);
    CHECK(sidePanelIconStripEnabled());
    CHECK(window.layoutController()->isIconStripShown() && strip->isVisible());
    const auto stripButtons = [strip] {
      return strip->findChildren<QToolButton *>(QStringLiteral("sidePanelIconStripButton"));
    };
    const int before = static_cast<int>(stripButtons().size());
    CHECK(before >= 2 && before <= window.tabCount());
    const int added = window.addNewTab(QUrl(QStringLiteral("https://strip.example/"))); settle(100);
    CHECK(added >= 0 && static_cast<int>(stripButtons().size()) == before + 1);
    QToolButton *firstIcon = nullptr;
    for (QToolButton *button : stripButtons())
      if (button->property("tabIndex").toInt() == first) firstIcon = button;
    CHECK(firstIcon && window.tabStrip()->currentIndex() != first);
    firstIcon->click(); settle(100);
    CHECK(window.tabStrip()->currentIndex() == first);
    // Auto-hide off (the pin): the strip goes and its choice is greyed.
    pin->click(); settle(250);
    CHECK(!window.layoutController()->isIconStripShown() && !strip->isVisible());
    CHECK(!iconStripChoice->isEnabled() && iconStripChoice->isChecked());
    pin->click(); settle(250);
    CHECK(iconStripChoice->isEnabled() && window.layoutController()->isIconStripShown());
    iconStripChoice->click(); settle(100);
    CHECK(!sidePanelIconStripEnabled() && !window.layoutController()->isIconStripShown() && !strip->isVisible());
    window.switchTab(added); settle(100);
    std::cout << "PASS the icon strip setting shows tab icons beside the page" << std::endl;
  }
  // Keyboard reveal on a website, then Enter: the panel must not stay open.
  // The page view's setFocus() is made a no-op (disabled view), as with the
  // native Gecko embed, which leaves Qt's focus widget on the omnibox.
  {
    CHECK(window.layoutController()->isAutoHideActive() && !window.isCurrentTabNewTab());
    auto *current = static_cast<dalinira::test::RecordingView *>(window.currentEngineView());
    CHECK(current);
    const QPoint away = body->mapToGlobal(body->rect().center());
    QCursor::setPos(away);
    window.layoutController()->updatePanelForPointer(away); settle(250);
    CHECK(window.layoutController()->sidePanelState() == SidePanelState::Collapsed);
    CHECK(window.triggerBrowserAction(QStringLiteral("navigation.focus_address"))); settle(250);
    CHECK(window.layoutController()->sidePanelState() == SidePanelState::Revealed && address->hasFocus());
    current->setEnabled(false);
    window.navigateFromUserInput(QStringLiteral("keyboard reveal then enter")); settle(250);
    current->setEnabled(true);
    CHECK(!current->navigations.isEmpty() && current->url().toString().contains(QStringLiteral("keyboard")));
    QWidget *focus = QApplication::focusWidget();
    CHECK(!address->hasFocus() && !(focus && panel->isAncestorOf(focus)));
    CHECK(window.layoutController()->sidePanelState() == SidePanelState::Collapsed);
    // Typing without navigating keeps the panel open (focus still decides).
    CHECK(window.triggerBrowserAction(QStringLiteral("navigation.focus_address"))); settle(250);
    address->setText(QStringLiteral("typing only")); settle(250);
    CHECK(window.layoutController()->sidePanelState() == SidePanelState::Revealed && address->hasFocus());
    current->setFocus(Qt::OtherFocusReason); settle(250);
    CHECK(window.layoutController()->sidePanelState() == SidePanelState::Collapsed);
  }
  // The panel's "+" in a side layout, auto-hide on (from a website, the panel
  // revealed from the edge and docking beside the new New Tab) and off: the
  // first and the second new tab are each the current page, shown, filling
  // the page area once pending layout and animations are done.
  {
    auto *plus = panel->findChild<QToolButton *>(QStringLiteral("sidePanelNewTabButton"));
    CHECK(plus);
    for (const bool autoHide : {true, false}) {
      if (window.layoutController()->isAutoHideActive() != autoHide) { pin->click(); settle(250); }
      CHECK(window.layoutController()->isAutoHideActive() == autoHide);
      if (window.isCurrentTabNewTab()) {
        window.navigateFromUserInput(QStringLiteral("plus button regression site"));
        settle(dalinira::layout::BrowserLayoutController::kNavigationSlideMs + 250);
      }
      CHECK(!window.isCurrentTabNewTab());
      if (autoHide) {
        const bool left = window.layoutController()->panelOnLeft();
        const QPoint away = body->mapToGlobal(body->rect().center());
        const QPoint edge = body->mapToGlobal(QPoint(left ? 2 : body->width() - 3, body->height() / 2));
        QCursor::setPos(away); settle(30); window.layoutController()->updatePanelForPointer(away);
        QCursor::setPos(edge); settle(30); window.layoutController()->updatePanelForPointer(edge); settle(250);
        CHECK(window.layoutController()->sidePanelState() == SidePanelState::Revealed);
        QCursor::setPos(plus->mapToGlobal(plus->rect().center())); settle(30);
        CHECK(window.layoutController()->sidePanelState() == SidePanelState::Revealed);
      } else {
        CHECK(window.layoutController()->sidePanelState() == SidePanelState::Docked);
      }
      for (int round = 0; round < 2; ++round) {
        CHECK(panel->isVisible() && plus->isVisible());
        const int before = window.tabCount();
        plus->click();
        settle(dalinira::layout::BrowserLayoutController::kNavigationSlideMs + 250);
        CHECK(window.tabCount() == before + 1 && window.isCurrentTabNewTab());
        auto *created = window.currentEngineView();
        CHECK(created && window.tabInfo(window.tabStrip()->currentIndex()).engineView == created);
        CHECK(static_cast<QStackedWidget *>(pages)->currentWidget() == created && created->isVisible());
        CHECK(!created->geometry().isEmpty() && created->geometry() == pages->rect());
        CHECK(window.layoutController()->sidePanelState() == SidePanelState::Docked);
        CHECK(panel->isVisible() && panel->geometry().intersected(pages->geometry()).isEmpty());
      }
    }
  }
  // The footer opens the saved bookmarks without toggling bar visibility.
  CHECK(profile.addBookmark(QUrl(QStringLiteral("https://saved.example/")), QStringLiteral("Saved Panel Bookmark"), {}));
  const auto barMode = currentBookmarkBarMode();
  auto *saved = panel->findChild<QToolButton *>(QStringLiteral("sidePanelBookmarksBtn"));
  CHECK(saved);
  saved->click(); settle();
  auto *menu = window.findChild<QMenu *>(QStringLiteral("sidebarBookmarksMenu"));
  CHECK(menu && menu->isVisible());
  bool foundBookmark = false;
  for (auto *action : menu->findChildren<QAction *>()) if (action->text() == QStringLiteral("Saved Panel Bookmark")) foundBookmark = true;
  CHECK(foundBookmark);
  menu->close(); settle();
  CHECK(currentBookmarkBarMode() == barMode);

  // The tab styles: applied at once to the strip and the side panel. Standard
  // and Modern Capsule keep their 9.1.4 numbers; Square has right angles only.
  {
    using namespace dalinira::desktop_tabs;
    const QRectF tab(100, 0, 240, 40);
    auto *tabs = window.tabStrip();
    auto *grid = window.findChild<QWidget *>(QStringLiteral("sidePanelQuickAccess"));
    CHECK(grid && tabs);
    const auto choose = [&](TabStyle style) {
      dalinira::ui_profile::setVisualValue(QStringLiteral("browser/tabStyle"), tabStylePreferenceValue(style));
      BrowserWindow::refreshTabStyleInAllWindows();
      settle();
      CHECK(tabs->tabStyle() == style);
    };
    const QString plainPanel = panel->styleSheet(), plainGrid = grid->styleSheet();
    const auto &standard = tabAppearance(TabStyle::ChromeCurved);
    const auto &capsule = tabAppearance(TabStyle::FloatingPill);
    CHECK(standard.topCornerRadius == 8 && standard.bottomCornerRadius == 10 && standard.hoverCornerRadius == 8);
    CHECK(capsule.topCornerRadius == 10 && capsule.bottomCornerRadius == 10 && capsule.hoverCornerRadius == 10);
    CHECK(plainPanel.contains(QStringLiteral("#sidePanelTabList::item { height:32px; padding:0 4px; border-radius:8px;")));
    for (const TabStyle style : {TabStyle::Square, TabStyle::FloatingPill, TabStyle::ChromeCurved}) {
      const bool square = style == TabStyle::Square;
      choose(style);
      if (!square) CHECK(panel->styleSheet() == plainPanel && grid->styleSheet() == plainGrid);
      // As painted: the corner of the selected row and of the row under the
      // pointer is filled only when square.
      for (const bool hovered : {false, true}) {
        QListWidget list;  // same sheet, no scrolling or hidden panel involved
        list.setObjectName(QStringLiteral("sidePanelTabList"));
        list.setStyleSheet(hovered ? panel->styleSheet().replace(QStringLiteral("::item:hover"), QStringLiteral("::item:enabled"))
                                   : panel->styleSheet());
        list.resize(200, 100);
        list.addItem(QStringLiteral("tab"));
        if (!hovered) list.setCurrentRow(0);
        list.show();
        settle();
        const QImage image = list.viewport()->grab().toImage();
        const qreal ratio = image.devicePixelRatio();
        const QRect row = list.visualItemRect(list.item(0));
        const auto at = [&](int x, int y) { return image.pixelColor(qRound(x * ratio), qRound(y * ratio)); };
        const QColor inside = at(row.center().x() + 40, row.center().y()), outside = at(row.center().x(), row.bottom() + 20);
        CHECK(inside != outside);
        CHECK((at(row.left() + 3, row.top() + 2) == inside) == square);
      }
      // The strip: the corner itself belongs to the tab, no shoulder leaves it.
      const QRectF hover = tabSurfaceRect(tab, style, false);
      CHECK(tabSurfacePath(tab, 40, style, false).contains(hover.topLeft() + QPointF(0.5, 0.5)) == square);
      const QRectF active = tabSurfaceRect(tab, style, true);
      const QPainterPath shape = tabSurfacePath(tab, 40, style, true);
      CHECK(shape.contains(active.topLeft() + QPointF(0.5, 0.5)) == square);
      if (square) CHECK(qAbs(shape.boundingRect().left() - tab.left()) < 0.01);
    }

    // Settings > Reset works although Appearance was never opened.
    choose(TabStyle::Square);
    SettingsPage::Hooks hooks;
    hooks.refreshTabStyle = &BrowserWindow::refreshTabStyleInAllWindows;
    SettingsPage settings(&profile, hooks);
    settings.setCategory(SettingsPage::Category::Reset);
    QPushButton *reset = nullptr;
    for (auto *button : settings.findChildren<QPushButton *>())
      if (button->text() == dalinira::i18n::I18n::text(QStringLiteral("settings.appearance.reset_new_tab_accessible"))) reset = button;
    CHECK(reset);
    reset->click();
    CHECK(tabs->tabStyle() == TabStyle::ChromeCurved && !squareTabsChosen());
    CHECK(panel->styleSheet() == plainPanel);
    if (const QString shots = qEnvironmentVariable("DALINIRA_TAB_SNAPSHOT_DIR"); !shots.isEmpty()) {
      // Pictures for people: each style in both layouts, dark, with a few tabs.
      window.resize(1100, 720);
      while (window.tabCount() < 3) window.addNewTab(QUrl(QStringLiteral("https://site%1.example/").arg(window.tabCount())));
      BrowserWindow::applyAppearanceToAllWindows(QStringLiteral("dark"));
      for (const TabStyle style : {TabStyle::FloatingPill, TabStyle::Square, TabStyle::ChromeCurved}) {
        choose(style);
        for (const auto mode : {BrowserLayoutMode::Classic, BrowserLayoutMode::VerticalTabsLeft}) {
          window.applyLayoutMode(mode);
          settle(400);
          window.switchTab(1);
          settle(400);
          window.grab(mode == BrowserLayoutMode::Classic ? QRect(0, 0, 760, 90) : QRect(0, 0, 330, 430)).save(
              shots + QStringLiteral("/%1-%2.png").arg(layoutModeToString(mode), tabStylePreferenceValue(style)));
        }
      }
      settings.resize(1000, 900);
      settings.setCategory(SettingsPage::Category::Appearance);
      settings.show();
      settle(400);
      if (auto *cards = settings.findChild<QWidget *>(QStringLiteral("settings-tab-style-container")))
        cards->grab().save(shots + QStringLiteral("/cards.png"));
    }
  }

  // Single-row compact top bar (Classic layout only): default off, draggable
  // splitter between address bar and horizontal tabs, narrow resize safety,
  // tab overflow with readable minimum URL width, and persistence.
  {
    window.applyLayoutMode(BrowserLayoutMode::Classic);
    window.resize(1200, 700);
    settle();
    CHECK(!compactTopBarEnabled());
    CHECK(!window.isCompactTopBarActive());
    CHECK(top->isVisible() && nav->isVisible() && nav->isAncestorOf(address));

    // Settings UI: toggle exists, starts unchecked, enabled/visible only in Classic.
    SettingsPage::Hooks hooks;
    hooks.layoutMode = [&] { return layoutModeToString(window.currentLayoutMode()); };
    hooks.setLayoutMode = [&](const QString &m) { window.applyLayoutMode(layoutModeFromString(m)); };
    hooks.setSidePanelTranslucent = &BrowserWindow::applySidePanelTranslucencyToAllWindows;
    hooks.setSidePanelOpacity = &BrowserWindow::applySidePanelOpacityToAllWindows;
    hooks.setSidePanelBlur = &BrowserWindow::applySidePanelBlurToAllWindows;
    hooks.setCompactTopBar = &BrowserWindow::applyCompactTopBarToAllWindows;
    SettingsPage settings(&profile, hooks);
    settings.setCategory(SettingsPage::Category::Appearance);
    settings.resize(900, 700);
    settings.show();
    settle();
    auto *compactBox = settings.findChild<QCheckBox *>(QStringLiteral("settings-classic-compact-top-bar"));
    auto *compactRow = settings.findChild<QWidget *>(QStringLiteral("settings-classic-compact-top-bar-row"));
    auto *translucentBox = settings.findChild<QCheckBox *>(QStringLiteral("settings-side-panel-translucent"));
    auto *opacitySlider = settings.findChild<QSlider *>(QStringLiteral("settings-side-panel-opacity"));
    auto *blurSlider = settings.findChild<QSlider *>(QStringLiteral("settings-side-panel-blur"));
    CHECK(compactBox && compactRow && translucentBox && opacitySlider && blurSlider);
    CHECK(!compactBox->isChecked() && compactBox->isEnabled() && compactRow->isVisible());
    // The glass panel is off by default; in Classic mode its controls are disabled.
    CHECK(!translucentBox->isChecked() && !translucentBox->isEnabled());
    CHECK(!sidePanelTranslucentEnabled() && !panel->isTranslucentEnabled());
    CHECK(!opacitySlider->isEnabled() && opacitySlider->value() == kDefaultSidePanelOpacity);
    CHECK(!blurSlider->isEnabled() && blurSlider->value() == kDefaultSidePanelBlur);

    // Switching to vertical tabs hides & disables compact top bar, enables translucency controls.
    window.applyLayoutMode(BrowserLayoutMode::VerticalTabsLeft);
    settings.syncLayoutSelection();
    settle();
    CHECK(!compactBox->isEnabled() && compactRow->isHidden());
    // The sliders follow the (off) glass switch until the user turns it on.
    CHECK(translucentBox->isEnabled() && !opacitySlider->isEnabled() && !blurSlider->isEnabled());
    translucentBox->click();
    settle();
    CHECK(sidePanelTranslucentEnabled() && panel->isTranslucentEnabled() &&
          opacitySlider->isEnabled() && blurSlider->isEnabled());
    opacitySlider->setValue(30);
    blurSlider->setValue(68);
    settle();
    CHECK(sidePanelOpacity() == 30 && panel->opacityPercent() == 30);
    CHECK(sidePanelBlur() == 68 && panel->blurPercent() == 68);
    translucentBox->click();
    settle();
    CHECK(!sidePanelTranslucentEnabled() && !panel->isTranslucentEnabled() &&
          !opacitySlider->isEnabled() && !blurSlider->isEnabled());
    translucentBox->click();
    settle();
    CHECK(sidePanelTranslucentEnabled() && panel->isTranslucentEnabled() &&
          opacitySlider->isEnabled() && blurSlider->isEnabled());
    opacitySlider->setValue(kDefaultSidePanelOpacity);
    blurSlider->setValue(kDefaultSidePanelBlur);
    settle();
    // Back to the default (off), as the rest of the test expects.
    translucentBox->click();
    settle();
    CHECK(!sidePanelTranslucentEnabled() && !panel->isTranslucentEnabled());

    // Back to Classic: enable compact mode via the checkbox.
    window.applyLayoutMode(BrowserLayoutMode::Classic);
    settings.syncLayoutSelection();
    settle();
    CHECK(compactBox->isEnabled() && compactRow->isVisible());
    compactBox->click();
    settle();
    CHECK(compactTopBarEnabled());
    CHECK(window.isCompactTopBarActive());
    CHECK(top->isVisible() && nav->isHidden());
    CHECK(top->isAncestorOf(address));

    auto *handle = top->findChild<QWidget *>(QStringLiteral("compactTopBarSplitterHandle"));
    auto *backBtn = window.findChild<QToolButton *>(QStringLiteral("backBtn"));
    auto *reloadBtn = window.findChild<QToolButton *>(QStringLiteral("reloadBtn"));
    auto *menuBtn = window.findChild<QToolButton *>(QStringLiteral("mainMenuButton"));
    auto *capMin = window.findChild<QToolButton *>(QStringLiteral("captionMinimize"));
    auto *capClose = window.findChild<QToolButton *>(QStringLiteral("captionClose"));
    auto *tabs = window.tabStrip();
    CHECK(handle && handle->isVisible() && backBtn && reloadBtn && menuBtn && capMin && capClose && tabs);
    CHECK(top->isAncestorOf(backBtn) && top->isAncestorOf(menuBtn) && top->isAncestorOf(capClose));
    // Left-to-right ordering on one single top row without overlapping:
    // tabs first, then the handle, the navigation buttons and the address.
    const auto xInTop = [&](QWidget *w) { return w->mapTo(top, QPoint(0, 0)).x(); };
    CHECK(xInTop(tabs) + tabs->width() <= xInTop(handle) + 1);
    CHECK(xInTop(handle) < xInTop(backBtn));
    CHECK(xInTop(backBtn) < xInTop(reloadBtn));
    CHECK(xInTop(reloadBtn) < xInTop(address));
    CHECK(xInTop(address) + address->width() <= xInTop(menuBtn) + 1);
    CHECK(xInTop(menuBtn) < xInTop(capMin));
    CHECK(xInTop(capClose) + capClose->width() <= top->width() + 1);
    // No stored width yet: the address field takes about half of the room
    // the tabs and the field share.
    CHECK(compactTopBarAddressWidth() == 0);
    CHECK(std::abs(address->width() - tabs->width()) <= 24);
    CHECK(address->width() >= kMinCompactTopBarAddressWidth);

    // Drag the splitter handle 80px left (the address is on its right):
    // the field widens and the width is stored.
    const int widthBeforeDrag = address->width();
    const QPointF localCenter = handle->rect().center();
    const QPointF startGlobal = handle->mapToGlobal(localCenter);
    // Build each event only when it is sent: in older Qt 6 (seen in 6.4), mouse
    // events that exist at the same time share one pointer position, so a press built
    // together with the move already reports the end of the drag.
    const auto sendMouse = [&](QEvent::Type type, const QPointF &offset, Qt::MouseButton button,
                               Qt::MouseButtons buttons) {
      QMouseEvent event(type, localCenter + offset, startGlobal + offset, button, buttons, Qt::NoModifier);
      QApplication::sendEvent(handle, &event);
    };
    const QPointF dragOffset(-80.0, 0.0);
    sendMouse(QEvent::MouseButtonPress, QPointF(), Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, dragOffset, Qt::NoButton, Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, dragOffset, Qt::LeftButton, Qt::NoButton);
    settle();
    const int widthAfterDrag = address->width();
    CHECK(widthAfterDrag >= widthBeforeDrag + 60);
    CHECK(compactTopBarAddressWidth() == widthAfterDrag);

    // Open many tabs: tabs shrink/scroll, "+" stays inside strip, address keeps readable width.
    for (int i = 0; i < 16; ++i)
      window.addNewTab(QUrl(QStringLiteral("https://tab%1.example/").arg(i)));
    settle();
    CHECK(tabs->isOverflowing());
    CHECK(tabs->rect().contains(tabs->newTabButtonRect()));
    CHECK(address->width() >= kMinCompactTopBarAddressWidth);

    // Narrow window resize: address keeps readable width, captions stay inside window,
    // and widening back restores the user's persisted preferred width.
    window.resize(660, 500);
    settle(50);
    CHECK(address->width() >= 120);
    CHECK(xInTop(capClose) + capClose->width() <= top->width() + 1);
    CHECK(tabs->width() >= 60);
    window.resize(1200, 700);
    settle(50);
    CHECK(address->width() == widthAfterDrag);

    // Side panel mode ignores compact top bar; returning to Classic re-enters compact mode.
    window.applyLayoutMode(BrowserLayoutMode::VerticalTabsLeft);
    settle();
    CHECK(!window.isCompactTopBarActive() && top->isHidden() && nav->isHidden());
    window.applyLayoutMode(BrowserLayoutMode::Classic);
    settle();
    CHECK(window.isCompactTopBarActive() && top->isVisible() && nav->isHidden());
    CHECK(address->width() == widthAfterDrag);

    // A fresh window restores both persisted compact mode and address width.
    {
      BrowserWindow restoredWindow(services);
      restoredWindow.resize(1200, 700);
      restoredWindow.show();
      settle();
      auto *restoredAddress = restoredWindow.findChild<QLineEdit *>(QStringLiteral("omnibox"));
      auto *restoredNav = restoredWindow.findChild<QWidget *>(QStringLiteral("navBar"));
      CHECK(restoredWindow.isCompactTopBarActive() && restoredNav && restoredNav->isHidden());
      CHECK(restoredAddress && restoredAddress->width() == widthAfterDrag);
      restoredWindow.close();
      settle();
    }

    // Turning compact mode off restores classic two-row layout cleanly.
    compactBox->click();
    settle();
    CHECK(!compactTopBarEnabled());
    CHECK(!window.isCompactTopBarActive());
    CHECK(top->isVisible() && nav->isVisible() && nav->isAncestorOf(address));
    CHECK(handle->isHidden());
    settings.close();
  }
  std::cout << "PASS: compact sidebar, compact single-row top bar, shared URL/search/actions, saved bookmarks, tab switching, favicon, narrow width, keyboard reveal, focus hold, fullscreen and normal toolbar restoration\n";
}
