// Auto-hide top bar (TopBarAutoHideController): the preference, nothing changed
// or watched while it is off, docked on internal pages, hidden on websites with
// the page using the whole window, revealed over the page without resizing it,
// the holds, the pointer rules at the top edge, compact and floating bookmarks
// bars, full screen. Offscreen, no web engine: the window layer only.
#include "layout/bookmark_bar_controller.h"
#include "layout/top_bar_auto_hide.h"

#include <QCursor>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QSettings>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>
#include <QWindow>

#include <cstdlib>
#include <iostream>

using namespace dalinira::layout;

namespace {

// Says which check failed and ends the test, without a crash report.
#define CHECK(condition)                                                          \
  do {                                                                            \
    if (!(condition)) {                                                           \
      std::cout << "FAIL line " << __LINE__ << ": " << #condition << std::endl;   \
      std::_Exit(1);                                                              \
    }                                                                             \
  } while (false)

constexpr int kTabs = 40;
constexpr int kNav = 44;
constexpr int kBookmarks = 32;

void wait(int ms) {
  QElapsedTimer timer;
  timer.start();
  while (timer.elapsed() < ms) QApplication::processEvents(QEventLoop::AllEvents, 10);
}

template <typename Predicate>
bool waitFor(Predicate done, int ms = 4000) {
  QElapsedTimer timer;
  timer.start();
  while (!done()) {
    if (timer.elapsed() > ms) return false;
    QApplication::processEvents(QEventLoop::AllEvents, 10);
  }
  return true;
}

// Counts how often the page is given another size.
struct Page : QLineEdit {
  using QLineEdit::QLineEdit;
  int resizes = 0;
  void resizeEvent(QResizeEvent *event) override {
    ++resizes;
    QLineEdit::resizeEvent(event);
  }
};

// The classic window's column, as BrowserWindow builds it.
struct Window {
  QWidget window;
  QWidget *central = nullptr;
  QVBoxLayout *root = nullptr;
  QWidget *tabs = nullptr;
  QWidget *nav = nullptr;
  QLineEdit *address = nullptr;
  QToolBar *bookmarks = nullptr;
  QWidget *body = nullptr;
  QStackedWidget *pages = nullptr;
  Page *page = nullptr;
  BookmarkBarController *bookmarkBar = nullptr;
  TopBarAutoHideController *bar = nullptr;
  bool prompt = false;

  Window() {
    auto *outer = new QVBoxLayout(&window);
    outer->setContentsMargins(0, 0, 0, 0);
    central = new QWidget;
    outer->addWidget(central);
    root = new QVBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    tabs = new QWidget(central);
    tabs->setFixedHeight(kTabs);
    root->addWidget(tabs);
    nav = new QWidget(central);
    nav->setFixedHeight(kNav);
    address = new QLineEdit(nav);
    root->addWidget(nav);
    bookmarks = new QToolBar(central);
    bookmarks->setFixedHeight(kBookmarks);
    root->addWidget(bookmarks);
    body = new QWidget(central);
    auto *bodyLayout = new QHBoxLayout(body);
    bodyLayout->setContentsMargins(0, 0, 0, 0);
    pages = new QStackedWidget(body);
    page = new Page(pages);
    pages->addWidget(page);
    bodyLayout->addWidget(pages);
    root->addWidget(body, 1);
    bookmarkBar = new BookmarkBarController(bookmarks, root, nav, body, pages, &window);
    bar = new TopBarAutoHideController(&window, root, {tabs, nav}, &window);
    bar->setHoldProbe([this] { return prompt; });
    QObject::connect(bar, &TopBarAutoHideController::attachedChanged, &window, [this](bool attached) {
      bookmarkBar->setDock(attached ? bar->contentLayout() : root, attached ? bar->content() : central);
    });
    const auto placeFloating = [this] {
      bookmarkBar->setTopOverlay(bar->isOverlaying() ? bar->barHeight() : 0, bar->state() == TopBarState::Revealed);
    };
    QObject::connect(bar, &TopBarAutoHideController::stateChanged, &window, placeFloating);
    QObject::connect(bar, &TopBarAutoHideController::settled, &window, placeFloating);
    window.resize(1000, 700);
    window.move(0, 0);
    window.show();
    window.activateWindow();
    page->setFocus();
    wait(40);
  }

  void bookmarksMode(BookmarkBarMode mode, bool newTab = false) {
    bookmarkBar->update(mode, newTab, false);
    wait(20);
  }
  void website() { bar->update(true, true, false); }
  void internalPage() { bar->update(true, false, false); }
  // A website whose first glance is over.
  void hiddenWebsite() {
    website();
    CHECK(waitFor([this] { return bar->state() == TopBarState::Collapsed; }));
    wait(kAutoHideSlideMs + 60);
  }
  QRect pageRect() const { return QRect(page->mapTo(&window, QPoint(0, 0)), page->size()); }
  bool pageFillsWindow() const { return pageRect() == window.rect(); }
  bool rowsVisible() const { return tabs->isVisible() && nav->isVisible(); }
  void point(int x, int y) {
    const QPoint global = window.mapToGlobal(QPoint(x, y));
    QCursor::setPos(global);
    QMouseEvent move(QEvent::MouseMove, QPointF(window.mapFromGlobal(global)), QPointF(global), Qt::NoButton,
                     Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&window, &move);
  }
  // The pointer moves through `path`, one step every `stepMs` (the events' own
  // time), and is then gone: the window hears no position outside.
  void leaveAfter(std::initializer_list<QPoint> path, int stepMs = 8, int restMs = 0) {
    for (const QPoint &at : path) {
      stamp += stepMs;
      bar->updateForPointer(window.mapToGlobal(at), stamp);
    }
    if (restMs) wait(restMs);
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(window.windowHandle(), &leave);
    stamp += 1000;
  }
  qint64 stamp = 100000;
};

void preference() {
  CHECK(!topBarAutoHideEnabled());
  setTopBarAutoHideEnabled(true);
  CHECK(topBarAutoHideEnabled() && QSettings().value(QStringLiteral("browser/topBarAutoHide")).toBool());
  QSettings().remove(QStringLiteral("browser/topBarAutoHide"));
  std::cout << "preference: off until turned on: ok\n";
}

void offChangesNothing() {
  Window w;
  w.bookmarksMode(BookmarkBarMode::AlwaysShow);
  const QRect page = w.pageRect();
  const int resizes = w.page->resizes;
  CHECK(page.top() == kTabs + kNav + kBookmarks);
  w.bar->update(false, true, false);
  w.bar->reveal();
  w.bar->glance(100);
  w.point(400, 0);
  wait(200);
  CHECK(w.bar->state() == TopBarState::Off && !w.bar->content());
  CHECK(w.tabs->parentWidget() == w.central && w.root->indexOf(w.tabs) == 0 && w.root->indexOf(w.nav) == 1 &&
         w.root->indexOf(w.bookmarks) == 2);
  CHECK(w.pageRect() == page && w.page->resizes == resizes);
  std::cout << "setting off: the window is as before, nothing watched: ok\n";
}

void internalPagesKeepTheBar() {
  Window w;
  w.bookmarksMode(BookmarkBarMode::AlwaysShow);
  const QRect before = w.pageRect();
  w.internalPage();
  wait(50);
  CHECK(w.bar->state() == TopBarState::Docked && w.rowsVisible() && w.bookmarks->isVisible());
  CHECK(w.pageRect() == before);  // the same place as without the setting
  wait(500);
  CHECK(w.bar->state() == TopBarState::Docked);
  w.point(500, 400);
  wait(400);
  CHECK(w.bar->state() == TopBarState::Docked && w.rowsVisible());
  // Off again: every row back in the window's layout, in order.
  w.bar->update(false, false, false);
  wait(50);
  CHECK(w.root->indexOf(w.tabs) == 0 && w.root->indexOf(w.nav) == 1 && w.root->indexOf(w.bookmarks) == 2);
  CHECK(w.rowsVisible() && w.bookmarks->isVisible() && w.pageRect() == before);
  std::cout << "New Tab, Settings: always shown, same geometry; off restores the rows: ok\n";
}

void websiteHidesAndRevealsOverThePage() {
  Window w;
  w.bookmarksMode(BookmarkBarMode::AlwaysShow);
  w.website();
  // The page has the whole window at once; the bar stays a moment over it.
  CHECK(w.bar->state() == TopBarState::Revealed);
  wait(40);
  CHECK(w.pageFillsWindow() && w.rowsVisible());
  w.hiddenWebsite();
  CHECK(!w.tabs->isVisible() && !w.nav->isVisible() && !w.bookmarks->isVisible());
  const int resizes = w.page->resizes;
  // Down the page: nothing. At the edge: only after the pointer stayed.
  w.point(400, 5);
  wait(300);
  CHECK(w.bar->state() == TopBarState::Collapsed);
  w.point(400, 1);
  CHECK(w.bar->state() == TopBarState::Collapsed);
  w.point(400, 30);  // passing by
  wait(300);
  CHECK(w.bar->state() == TopBarState::Collapsed);
  w.point(400, 0);
  CHECK(waitFor([&] { return w.bar->state() == TopBarState::Revealed; }, 1000));
  wait(kAutoHideSlideMs + 60);
  CHECK(w.rowsVisible() && w.bookmarks->isVisible() && w.tabs->mapTo(&w.window, QPoint(0, 0)).y() == 0);
  // The pointer on it keeps it, however long.
  w.point(400, 60);
  wait(450);
  CHECK(w.bar->state() == TopBarState::Revealed);
  // Just off its edge: the side panel's grace; clearly gone: at once.
  w.point(400, kTabs + kNav + kBookmarks + 5);
  CHECK(w.bar->state() == TopBarState::Revealed);
  CHECK(waitFor([&] { return w.bar->state() == TopBarState::Collapsed; }, 1000));
  w.point(400, 0);
  CHECK(waitFor([&] { return w.bar->state() == TopBarState::Revealed; }, 1000));
  w.point(400, 60);
  w.point(400, 500);
  CHECK(w.bar->state() == TopBarState::Collapsed);
  wait(kAutoHideSlideMs + 60);
  CHECK(w.pageFillsWindow() && w.page->resizes == resizes);  // never moved or resized
  std::cout << "website: hidden, revealed over the page from the edge, page untouched: ok\n";
}

void holds() {
  Window w;
  w.hiddenWebsite();
  // Ctrl+L: at its place at once, and open while the address bar has the keyboard.
  w.bar->reveal(false);
  CHECK(w.nav->mapTo(&w.window, QPoint(0, 0)).y() == kTabs);
  w.address->setFocus();
  wait(450);
  CHECK(w.bar->state() == TopBarState::Revealed);
  // The address was submitted: the page takes the keyboard, the bar goes.
  w.bar->releaseKeyboard();
  w.page->setFocus();
  CHECK(waitFor([&] { return w.bar->state() == TopBarState::Collapsed; }, 1000));
  // A prompt, a find bar, a dragged tab, ... (the window's probe).
  w.prompt = true;
  w.website();
  CHECK(w.bar->state() == TopBarState::Revealed);
  wait(450);
  CHECK(w.bar->state() == TopBarState::Revealed);
  w.prompt = false;
  CHECK(waitFor([&] { return w.bar->state() == TopBarState::Collapsed; }, 1000));
  // An open menu keeps it; a menu of the page does not bring it.
  QMenu menu(&w.window);
  menu.addAction(QStringLiteral("One"));
  menu.popup(w.window.mapToGlobal(QPoint(300, 300)));
  w.point(400, 0);
  wait(400);
  CHECK(w.bar->state() == TopBarState::Collapsed);
  menu.close();
  w.bar->reveal();
  menu.popup(w.window.mapToGlobal(QPoint(300, 300)));
  wait(450);
  CHECK(w.bar->state() == TopBarState::Revealed);
  menu.close();
  CHECK(waitFor([&] { return w.bar->state() == TopBarState::Collapsed; }, 1000));
  std::cout << "holds: address bar, prompts, menus: ok\n";
}

// The window manager takes the pointer while it moves the window (Wayland).
void windowMove() {
  Window w;
  w.hiddenWebsite();
  // A move delivered to the hidden bar itself is no pointer at the edge.
  QMouseEvent bogus(QEvent::MouseMove, QPointF(0, 0), QPointF(w.window.mapToGlobal(QPoint(0, 0))), Qt::NoButton,
                    Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(w.tabs, &bogus);
  wait(400);
  CHECK(w.bar->state() == TopBarState::Collapsed);
  w.bar->reveal();
  wait(kAutoHideSlideMs + 40);
  w.window.setProperty(kWindowMoveProperty, true);
  w.window.setProperty(kWindowMoveProperty, QVariant());
  QEvent leave(QEvent::Leave);
  QApplication::sendEvent(&w.window, &leave);
  wait(kAutoHideDelayMs * 3);
  CHECK(w.bar->state() == TopBarState::Revealed);
  // Done: the pointer is back, moves into the page, and the bar goes.
  w.point(300, 10);
  w.point(330, 20);
  w.point(300, 500);
  CHECK(waitFor([&w] { return w.bar->state() == TopBarState::Collapsed; }));
  wait(kAutoHideSlideMs + 60);
  // Until the next click the pointer may stay tied to the bar's own window: a
  // pixel of it stays, and a true position at the edge still opens the bar.
  CHECK(w.bar->content()->parentWidget()->size() == QSize(1, 1));
  w.point(300, 0);
  CHECK(waitFor([&w] { return w.bar->state() == TopBarState::Revealed; }));
  CHECK(w.pageFillsWindow());
  std::cout << "window move: bar stays under the hand, no false reveal after it: ok\n";
}

// The pointer leaves the window over its top edge (a panel above it takes it).
void leavingOverTheTop(bool maximized) {
  Window w;
  if (maximized) w.window.showMaximized();
  wait(40);
  w.window.activateWindow();
  w.hiddenWebsite();
  const int right = w.window.width() - 1, bottom = w.window.height() - 1;
  const auto collapsed = [&w] { return w.bar->state() == TopBarState::Collapsed; };
  const auto revealed = [&w] { return w.bar->state() == TopBarState::Revealed; };
  const int resizes = w.page->resizes;

  // A flick, last seen 60 px below the edge: at once, and for about 1.5 s.
  QElapsedTimer timer;
  timer.start();
  w.leaveAfter({{400, 300}, {402, 220}, {404, 140}, {405, 60}});
  CHECK(revealed());
  wait(TopBarAutoHideController::kRevealIntentMs + 900);
  CHECK(revealed());
  CHECK(waitFor(collapsed, 1500));
  CHECK(timer.elapsed() >= kAutoHideExitMs - 20 && timer.elapsed() < kAutoHideExitMs + 700);
  wait(kAutoHideSlideMs + 60);
  // Slowly over the edge, too.
  w.leaveAfter({{400, 9}, {400, 6}, {400, 4}, {400, 3}}, 40);
  CHECK(revealed());
  // Back onto the bar: it stays, also when the pointer then rests.
  w.point(400, 30);
  wait(kAutoHideExitMs + 500);
  CHECK(revealed());
  // Into the page: the usual rule, at once.
  w.point(400, 500);
  CHECK(collapsed());
  wait(kAutoHideSlideMs + 60);
  // Out over the top and straight back into the page: no waiting either.
  w.leaveAfter({{400, 200}, {400, 130}, {400, 50}});
  CHECK(revealed());
  w.point(400, 20);
  w.point(400, 500);
  CHECK(collapsed());
  wait(kAutoHideSlideMs + 60);

  // The other edges, also near the top corners.
  w.leaveAfter({{200, 300}, {140, 300}, {70, 298}, {10, 296}});
  CHECK(collapsed());
  w.leaveAfter({{right - 200, 60}, {right - 120, 50}, {right - 30, 40}});
  CHECK(collapsed());
  w.leaveAfter({{400, bottom - 200}, {400, bottom - 100}, {400, bottom - 20}});
  CHECK(collapsed());
  // Down from the top edge.
  w.leaveAfter({{400, 3}, {400, 5}, {400, 8}});
  CHECK(collapsed());
  // Another window comes in front: the pointer rested, or was far from the edge.
  w.leaveAfter({{400, 300}, {400, 200}, {400, 100}, {400, 40}}, 8, 300);
  CHECK(collapsed());
  w.leaveAfter({{400, 640}, {400, 620}, {400, 600}});
  CHECK(collapsed());
  w.leaveAfter({{400, 60}, {400, 58}, {400, 56}}, 16);  // slow, around a search box
  CHECK(collapsed());
  w.leaveAfter({{400, 1}});
  CHECK(collapsed());
  // A menu is open.
  QMenu menu(&w.window);
  menu.addAction(QStringLiteral("One"));
  menu.popup(w.window.mapToGlobal(QPoint(300, 300)));
  w.leaveAfter({{400, 200}, {400, 130}, {400, 50}});
  CHECK(collapsed());
  menu.close();
  // Another application's or another window's turn.
  QWidget other;
  other.show();
  other.activateWindow();
  CHECK(waitFor([&] { return QGuiApplication::focusWindow() == other.windowHandle(); }));
  w.leaveAfter({{400, 200}, {400, 130}, {400, 50}});
  CHECK(collapsed());
  other.close();
  w.window.activateWindow();
  CHECK(waitFor([&] { return QGuiApplication::focusWindow() == w.window.windowHandle(); }));
  // Full screen is never covered.
  w.bar->update(true, true, true);
  w.leaveAfter({{400, 200}, {400, 130}, {400, 50}});
  CHECK(collapsed());
  w.bar->update(true, true, false);
  // Positions from above the window itself (KWin after a window move): the
  // same, once per exit.
  w.point(400, 60);
  w.point(400, -30);
  CHECK(revealed());
  CHECK(waitFor(collapsed, 2500));
  w.point(420, -40);
  CHECK(collapsed());
  CHECK(w.page->resizes == resizes);
  std::cout << (maximized ? "maximized" : "normal") << " window: leaving over the top edge brings the bar: ok\n";
}

// Panel at the bottom: the screen ends at the window's top edge and the
// pointer stays on it.
void stoppedAtTheScreenEdge() {
  Window w;
  w.hiddenWebsite();
  w.point(400, 200);
  w.point(400, 0);
  CHECK(waitFor([&] { return w.bar->state() == TopBarState::Revealed; }, 400));
  w.point(400, 500);
  wait(kAutoHideSlideMs + 60);
  // On the way to a search box near the top, touching the edge: nothing.
  w.point(400, 1);
  wait(20);
  w.point(400, 12);
  wait(300);
  CHECK(w.bar->state() == TopBarState::Collapsed);
  std::cout << "the screen's own edge: a short stay opens, a touch does not: ok\n";
}

void glances() {
  Window w;
  w.hiddenWebsite();
  // Another tab by keyboard: shown for a moment, gone by itself, also when
  // the pointer happens to rest where it appears.
  QElapsedTimer timer;
  timer.start();
  w.bar->glance(TopBarAutoHideController::kTabGlanceMs);
  CHECK(w.bar->state() == TopBarState::Revealed);
  w.point(400, 50);
  w.point(400, 51);
  CHECK(waitFor([&] { return w.bar->state() == TopBarState::Collapsed; }, 4000));
  CHECK(timer.elapsed() >= TopBarAutoHideController::kTabGlanceMs - 20);
  // A pointer that then moves on it does keep it.
  w.bar->glance(200);
  w.point(400, 50);
  w.point(460, 50);
  wait(450);
  CHECK(w.bar->state() == TopBarState::Revealed);
  // On an internal page there is nothing to glance at.
  w.internalPage();
  w.bar->glance(100);
  CHECK(w.bar->state() == TopBarState::Docked);
  std::cout << "glances: another tab, resting pointer ignored: ok\n";
}

void fullScreen() {
  Window w;
  w.hiddenWebsite();
  w.bar->update(true, true, true);
  w.bar->reveal();
  w.bar->glance(200);
  w.point(400, 0);
  wait(400);
  CHECK(w.bar->state() == TopBarState::Collapsed && !w.tabs->isVisible() && w.pageFillsWindow());
  w.bar->update(true, true, false);
  CHECK(w.bar->state() == TopBarState::Collapsed);
  // From New Tab: hidden for full screen, docked again after it.
  w.internalPage();
  w.bar->update(true, false, true);
  wait(40);
  CHECK(!w.tabs->isVisible() && w.pageFillsWindow());
  w.internalPage();
  wait(40);
  CHECK(w.bar->state() == TopBarState::Docked && w.rowsVisible());
  std::cout << "full screen is never covered: ok\n";
}

void compactAndBookmarks() {
  Window w;
  w.bookmarksMode(BookmarkBarMode::Never);
  // Compact top bar: one row.
  w.nav->hide();
  w.internalPage();
  wait(40);
  CHECK(w.bar->barHeight() == kTabs && w.pageRect().top() == kTabs);
  w.hiddenWebsite();
  CHECK(w.pageFillsWindow() && w.nav->isHidden());
  w.nav->show();
  CHECK(waitFor([&] { return w.bar->barHeight() == kTabs + kNav; }));
  // A bookmarks bar that comes and goes resizes the revealed bar, not the page.
  w.bar->reveal(false);
  w.prompt = true;
  const int resizes = w.page->resizes;
  w.bookmarksMode(BookmarkBarMode::AlwaysShow);
  CHECK(w.bookmarks->isVisible() && w.bookmarks->parentWidget() == w.bar->content());
  CHECK(w.bar->content()->height() == kTabs + kNav + kBookmarks && w.page->resizes == resizes);
  CHECK(w.bookmarks->mapTo(&w.window, QPoint(0, 0)).y() == kTabs + kNav);
  // Floating bookmarks bar: under the revealed bar, reached from its lower
  // edge, and never from the window's top edge while the bar is hidden.
  w.bookmarksMode(BookmarkBarMode::AutoHideFloating);
  wait(40);
  CHECK(w.bar->content()->height() == kTabs + kNav);
  const int top = w.bookmarkBar->floatingRect(true).top();
  CHECK(top >= kTabs + kNav);
  CHECK(w.bookmarkBar->revealBand().contains(w.window.mapToGlobal(QPoint(300, kTabs + kNav + 2))));
  w.prompt = false;
  CHECK(waitFor([&] { return w.bar->state() == TopBarState::Collapsed; }, 1500));
  CHECK(w.bookmarkBar->revealBand().isEmpty());
  w.bookmarkBar->updateForPointer(w.window.mapToGlobal(QPoint(300, 3)));
  wait(300);
  CHECK(w.bookmarkBar->presentation() == BookmarkBarPresentation::FloatingCollapsed);
  // Off while floating, then docked: under the navigation bar again.
  w.bar->update(false, true, false);
  w.bookmarksMode(BookmarkBarMode::AlwaysShow);
  CHECK(w.root->indexOf(w.bookmarks) == 2 && w.pageRect().top() == kTabs + kNav + kBookmarks);
  std::cout << "compact bar, docked and floating bookmarks bar: ok\n";
}

void resizeAndFocus() {
  Window w;
  w.address->setFocus();
  w.internalPage();
  CHECK(w.window.focusWidget() == w.address);  // moving the rows keeps the keyboard
  w.bar->update(false, false, false);
  CHECK(w.window.focusWidget() == w.address);
  w.page->setFocus();
  w.hiddenWebsite();
  w.window.resize(1300, 800);
  wait(40);
  CHECK(w.pageFillsWindow());
  w.bar->reveal(false);
  CHECK(w.tabs->width() == 1300 && w.bar->content()->width() == 1300);
  w.window.resize(900, 600);
  wait(40);
  CHECK(w.tabs->width() == 900 && w.pageFillsWindow());
  std::cout << "resize and keyboard focus: ok\n";
}

}  // namespace

int main(int argc, char **argv) {
  QTemporaryDir settings;
  CHECK(settings.isValid());
  QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, settings.path());
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
  QApplication app(argc, argv);
  QApplication::setOrganizationName(QStringLiteral("DaliNiraTopBarTest"));
  QApplication::setApplicationName(QStringLiteral("DaliNiraTopBarTest"));
  preference();
  offChangesNothing();
  internalPagesKeepTheBar();
  websiteHidesAndRevealsOverThePage();
  holds();
  windowMove();
  leavingOverTheTop(false);
  leavingOverTheTop(true);
  stoppedAtTheScreenEdge();
  glances();
  fullScreen();
  compactAndBookmarks();
  resizeAndFocus();
  std::cout << "PASS top bar auto-hide" << std::endl;
  return 0;
}
