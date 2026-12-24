// Auto-hiding side tab panel (BrowserLayoutController states): New Tab hold,
// collapse on websites, edge reveal, hide delay, drag/menu holds, left/right,
// fullscreen, "keep open", preference persistence and focus safety. Offscreen,
// no web engine: the panel logic is the window layer's, shared by both.
#include "layout/browser_layout.h"
#include "layout/browser_layout_controller.h"
#include "layout/browser_side_panel.h"
#include "layout/side_panel_icon_strip.h"

#include <QApplication>
#include <QCursor>
#include <QElapsedTimer>
#include <QEnterEvent>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMenu>
#include <QPropertyAnimation>
#include <QSettings>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

#include <cassert>
#include <cstdlib>
#include <iostream>

using namespace dalinira::layout;

namespace {

void wait(int ms) {
  QElapsedTimer timer;
  timer.start();
  while (timer.elapsed() < ms) QApplication::processEvents(QEventLoop::AllEvents, 20);
}

// A browser window's body: [side panel] [page stack] in one row.
struct Window {
  QWidget window;
  QWidget *body = nullptr;
  QHBoxLayout *bodyLayout = nullptr;
  BrowserSidePanel *panel = nullptr;
  QStackedWidget *pages = nullptr;
  QLineEdit *pageInput = nullptr;
  QLineEdit *address = nullptr;
  BrowserLayoutController *controller = nullptr;

  Window() {
    auto *root = new QVBoxLayout(&window);
    root->setContentsMargins(0, 0, 0, 0);
    address = new QLineEdit(&window);
    root->addWidget(address);
    body = new QWidget(&window);
    bodyLayout = new QHBoxLayout(body);
    bodyLayout->setContentsMargins(0, 0, 0, 0);
    bodyLayout->setSpacing(0);
    panel = new BrowserSidePanel(body);
    panel->hide();
    pages = new QStackedWidget(body);
    pageInput = new QLineEdit(pages);
    pages->addWidget(pageInput);
    bodyLayout->addWidget(pages, 1);
    root->addWidget(body, 1);
    controller = new BrowserLayoutController(&window, body, bodyLayout, panel, pages, nullptr, nullptr, nullptr, &window);
    window.resize(1000, 700);
    window.move(0, 0);
    window.show();
    wait(50);
  }

  // The icon strip, as BrowserWindow creates it (a child of the body).
  SidePanelIconStrip *addIconStrip() {
    auto *strip = new SidePanelIconStrip(body);
    controller->setIconStrip(strip);
    return strip;
  }

  QPoint bodyPoint(int x) const { return body->mapToGlobal(QPoint(x, body->height() / 2)); }
  bool pageFillsBody() const { return pages->geometry() == body->rect(); }
  SidePanelState state() const { return controller->sidePanelState(); }
  // Event-driven: no pointer poll timer exists in any state.
  bool noPoll() const { return !window.findChild<QTimer *>(QStringLiteral("floatingPanelPointerPoll")); }
  // The pointer is synthetic here; the poll would read the real one.
  void point(int x) {
    QCursor::setPos(bodyPoint(x));
    controller->updatePanelForPointer(bodyPoint(x));
  }
};

void preference() {
  // Unset: the floating layout auto-hides, the docked layouts stay pinned.
  QSettings().remove(QStringLiteral("browser/sidePanelAutoHide"));
  assert(sidePanelAutoHideEnabled(BrowserLayoutMode::FloatingSidebar));
  assert(!sidePanelAutoHideEnabled(BrowserLayoutMode::VerticalTabsLeft));
  setSidePanelAutoHideEnabled(false);
  assert(!sidePanelAutoHideEnabled(BrowserLayoutMode::FloatingSidebar));
  setSidePanelAutoHideEnabled(true);
  assert(sidePanelAutoHideEnabled(BrowserLayoutMode::VerticalTabsRight));
  assert(QSettings().value(QStringLiteral("browser/sidePanelAutoHide")).toBool());
  QSettings().remove(QStringLiteral("browser/sidePanelAutoHide"));
  std::cout << "preference persists in the profile settings, per-layout default: ok\n";
}

void dockedWithoutAutoHide() {
  Window w;
  w.controller->setLayoutMode(BrowserLayoutMode::VerticalTabsLeft, false);
  assert(w.state() == SidePanelState::Docked);
  wait(30);
  assert(w.panel->isVisible() && w.panel->geometry().right() < w.pages->geometry().left());
  w.controller->setNewTabActive(false, false);
  assert(w.state() == SidePanelState::Docked);  // setting off: the panel stays normal
  w.point(2);
  assert(w.state() == SidePanelState::Docked);
  assert(w.noPoll());
  assert(w.controller->isPinned());
  w.controller->setLayoutMode(BrowserLayoutMode::Classic, false);
  assert(w.state() == SidePanelState::None && !w.panel->isVisible() && w.noPoll());
  std::cout << "setting off: docked panel, classic without panel: ok\n";
}

void newTabAndWebsite() {
  Window w;
  w.controller->setAutoHideEnabled(true);
  w.controller->setNewTabActive(true, false);
  w.controller->setLayoutMode(BrowserLayoutMode::VerticalTabsLeft, false);
  assert(w.state() == SidePanelState::Docked);  // New Tab: open
  // Leave New Tab immediately, even while the engine's loading snapshot is
  // true (including a load-finished event preceding its final state update).
  QCursor::setPos(w.bodyPoint(600));
  w.controller->setNewTabActive(false, true);
  assert(w.state() == SidePanelState::Collapsed);
  w.controller->setNewTabActive(false, false);
  assert(w.state() == SidePanelState::Collapsed);
  wait(30);
  assert(!w.panel->isVisible() && w.pageFillsBody());
  assert(w.noPoll());
  // Back to a New Tab: open again.
  w.controller->setNewTabActive(true, false);
  assert(w.state() == SidePanelState::Docked && w.panel->isVisible());
  // Leaving New Tab while the pointer is on the panel (a website tab picked in
  // it, Enter in its address bar) is a navigation too: the panel goes without
  // any pointer movement, and the pointer resting there does not bring it back.
  wait(30);
  const QPoint onPanel = w.panel->mapToGlobal(w.panel->rect().center());
  QCursor::setPos(onPanel);
  w.controller->setNewTabActive(false, false);
  assert(w.state() == SidePanelState::Collapsed);
  wait(30);
  assert(!w.panel->isVisible() && w.pageFillsBody());
  w.controller->updatePanelForPointer(onPanel);
  wait(BrowserLayoutController::kHideDelayMs + 50);
  assert(w.state() == SidePanelState::Collapsed);
  // A fresh approach to the edge reveals it.
  w.point(2);
  assert(w.state() == SidePanelState::Revealed);
  w.point(w.panel->width() + 200);
  assert(w.state() == SidePanelState::Collapsed);
  // Resting on the window edge itself when it collapsed: not a new approach,
  // until the pointer has left the edge band once.
  w.controller->setNewTabActive(true, false);
  assert(w.state() == SidePanelState::Docked);
  wait(30);
  QCursor::setPos(w.bodyPoint(2));
  w.controller->setNewTabActive(false, false);
  assert(w.state() == SidePanelState::Collapsed);
  w.point(2);
  w.point(4);
  assert(w.state() == SidePanelState::Collapsed);
  w.point(300);
  assert(w.state() == SidePanelState::Collapsed);
  w.point(2);
  assert(w.state() == SidePanelState::Revealed);
  w.point(w.body->width() - 50);
  assert(w.state() == SidePanelState::Collapsed);
  std::cout << "New Tab open, website collapsed after load (also under the pointer), page fills body: ok\n";
}

// The omnibox lives inside the panel: focus there reveals it, but must never
// hold it open after the user navigated away from New Tab or left the panel.
void focusInsidePanel() {
  const auto docked = [](Window &w) {
    w.controller->setAutoHideEnabled(true);
    w.controller->setNewTabActive(true, false);
    w.controller->setLayoutMode(BrowserLayoutMode::VerticalTabsLeft, false);
    assert(w.state() == SidePanelState::Docked);
    wait(30);
    auto *edit = new QLineEdit(w.panel);  // stands for the omnibox
    edit->show();
    edit->setFocus(Qt::OtherFocusReason);
    wait(20);
    assert(QApplication::focusWidget() == edit);
    return edit;
  };
  {
    // Leaving New Tab with focus in the panel and the pointer away: collapses.
    Window w;
    QLineEdit *edit = docked(w);
    QCursor::setPos(w.bodyPoint(600));
    w.controller->setNewTabActive(false, true);  // loading must not matter
    wait(BrowserLayoutController::kSlideMs + 150);
    assert(w.state() == SidePanelState::Collapsed);
    assert(!w.panel->isVisible() && w.pageFillsBody());
    assert(QApplication::focusWidget() != edit);
  }
  {
    // Same, pointer resting on the panel (Enter in the omnibox): it still
    // goes by itself, no pointer movement needed, and stays gone.
    Window w;
    QLineEdit *edit = docked(w);
    const QPoint onPanel = w.panel->mapToGlobal(w.panel->rect().center());
    QCursor::setPos(onPanel);
    w.controller->setNewTabActive(false, true);
    assert(w.state() == SidePanelState::Collapsed);
    wait(BrowserLayoutController::kHideDelayMs + 150);  // the queued focus-out ran
    assert(w.state() == SidePanelState::Collapsed && !w.panel->isVisible() && w.pageFillsBody());
    assert(QApplication::focusWidget() != edit);
    w.controller->updatePanelForPointer(onPanel);
    assert(w.state() == SidePanelState::Collapsed);
  }
  {
    // On a website: keyboard reveal by focusing the panel's field, and focus
    // leaving it hides the panel again.
    Window w;
    w.controller->setAutoHideEnabled(true);
    w.controller->setLayoutMode(BrowserLayoutMode::VerticalTabsLeft, false);
    w.controller->setNewTabActive(false, false);
    assert(w.state() == SidePanelState::Collapsed);
    QCursor::setPos(w.bodyPoint(w.body->width() - 100));
    w.controller->revealForKeyboard();
    assert(w.state() == SidePanelState::Revealed);
    auto *edit = new QLineEdit(w.panel);
    edit->show();
    edit->setFocus(Qt::OtherFocusReason);
    wait(20);
    assert(QApplication::focusWidget() == edit && w.state() == SidePanelState::Revealed);
    w.pageInput->setFocus(Qt::OtherFocusReason);
    wait(BrowserLayoutController::kSlideMs + 150);
    assert(w.state() == SidePanelState::Collapsed && !w.panel->isVisible());
  }
  {
    // Revealed by focus alone (the pointer had left), focus then leaves while
    // the pointer is on the panel: the pointer owns the reveal, so leaving
    // the panel hides it. Used to stay open for good.
    Window w;
    w.controller->setAutoHideEnabled(true);
    w.controller->setLayoutMode(BrowserLayoutMode::VerticalTabsLeft, false);
    w.controller->setNewTabActive(false, false);
    const int far = w.body->width() - 100;
    QCursor::setPos(w.bodyPoint(far));
    w.controller->revealForKeyboard();
    auto *edit = new QLineEdit(w.panel);
    edit->show();
    edit->setFocus(Qt::OtherFocusReason);
    wait(20);
    w.point(far);  // the pointer-reveal ends; focus alone holds it
    wait(BrowserLayoutController::kHideDelayMs + 150);
    assert(w.state() == SidePanelState::Revealed);
    QCursor::setPos(w.panel->mapToGlobal(w.panel->rect().center()));
    w.pageInput->setFocus(Qt::OtherFocusReason);
    wait(30);
    assert(w.state() == SidePanelState::Revealed);  // pointer still on the panel
    w.point(far);
    assert(w.state() == SidePanelState::Collapsed);
  }
  {
    // Pinned panel: focus changes never move it.
    Window w;
    w.controller->setAutoHideEnabled(false);
    w.controller->setLayoutMode(BrowserLayoutMode::VerticalTabsLeft, false);
    auto *edit = new QLineEdit(w.panel);
    edit->show();
    edit->setFocus(Qt::OtherFocusReason);
    w.controller->setNewTabActive(true, false);
    w.controller->setNewTabActive(false, false);
    w.pageInput->setFocus(Qt::OtherFocusReason);
    wait(30);
    assert(w.state() == SidePanelState::Docked && QApplication::focusWidget() == w.pageInput);
  }
  std::cout << "focus inside the panel never holds it open after navigation or focus loss: ok\n";
}

void edgeRevealAndHide(BrowserLayoutMode mode) {
  Window w;
  const bool left = mode != BrowserLayoutMode::VerticalTabsRight;
  w.controller->setAutoHideEnabled(true);
  w.controller->setLayoutMode(mode, false);
  w.controller->setNewTabActive(false, false);
  assert(w.state() == SidePanelState::Collapsed);
  wait(30);
  const int edge = left ? 2 : w.body->width() - 3;
  const int opposite = left ? w.body->width() - 3 : 2;
  const int middle = w.body->width() / 2;
  // Ordinary page movement and the opposite edge never reveal it.
  w.point(middle);
  w.point(opposite);
  w.point(left ? 12 : w.body->width() - 13);
  assert(w.state() == SidePanelState::Collapsed);

  w.pageInput->setFocus();
  wait(20);
  QWidget *focused = QApplication::focusWidget();
  const QRect pageBefore = w.pages->geometry();
  w.point(edge);
  assert(w.state() == SidePanelState::Revealed);
  // The pointer resting on the edge (more moves there, also mid-slide) keeps
  // it open past the hide delay.
  w.point(edge);
  wait(BrowserLayoutController::kHideDelayMs + 150);
  w.point(edge);
  assert(w.state() == SidePanelState::Revealed);
  const QRect panel = w.panel->geometry();
  assert(w.panel->isVisible() && panel.height() == w.body->height());
  assert(left ? panel.left() == 0 : panel.right() == w.body->width() - 1);
  // An overlay: the page is not relaid out, and focus stays where it was.
  assert(w.pages->geometry() == pageBefore && w.pageFillsBody());
  assert(QApplication::focusWidget() == focused);

  // On the panel: stays. Just outside it: hides after the delay, not before.
  w.point(left ? panel.center().x() : panel.center().x());
  assert(w.state() == SidePanelState::Revealed);
  const int justOutside = left ? panel.right() + 12 : panel.left() - 12;
  w.point(justOutside);
  assert(w.state() == SidePanelState::Revealed);
  wait(BrowserLayoutController::kHideDelayMs / 2);
  assert(w.state() == SidePanelState::Revealed);  // no flicker on a graze
  wait(BrowserLayoutController::kHideDelayMs + 150);
  assert(w.state() == SidePanelState::Collapsed);
  // Clearly away: at once.
  w.point(edge);
  assert(w.state() == SidePanelState::Revealed);
  w.point(middle);
  assert(w.state() == SidePanelState::Collapsed);
  std::cout << (left ? "left" : "right") << " edge: reveal over the page, hide after delay, focus kept: ok\n";
}

// The pointer leaves the window over the panel's own edge, too fast to be seen
// on the edge band.
void leavingOverTheEdge(BrowserLayoutMode mode) {
  Window w;
  const bool left = mode != BrowserLayoutMode::VerticalTabsRight;
  w.controller->setAutoHideEnabled(true);
  w.controller->setLayoutMode(mode, false);
  w.controller->setNewTabActive(false, false);
  w.window.activateWindow();
  w.pageInput->setFocus();
  wait(40);
  qint64 stamp = 100000;
  // Distances from the panel's edge, 8 ms apart; then the pointer is gone and
  // the last position inside goes stale.
  const auto leave = [&](std::initializer_list<int> distances) {
    const auto point = [&](int distance) { return w.bodyPoint(left ? distance : w.body->width() - 1 - distance); };
    // (Setting the cursor queues a move of its own: delivered before the rest.)
    QCursor::setPos(point(*(distances.end() - 1)));
    wait(20);
    for (int distance : distances) w.controller->updatePanelForPointer(point(distance), stamp += 8);
    QEvent gone(QEvent::Leave);
    QApplication::sendEvent(w.window.windowHandle(), &gone);
    stamp += 1000;
  };
#define EXIT_CHECK(condition)                                                                \
  do {                                                                                       \
    if (!(condition)) {                                                                      \
      std::cout << "FAIL line " << __LINE__ << ": " << #condition << std::endl;              \
      std::_Exit(1);                                                                         \
    }                                                                                        \
  } while (false)
  leave({300, 220, 140, 60});
  EXIT_CHECK(w.state() == SidePanelState::Revealed);
  wait(900);
  EXIT_CHECK(w.state() == SidePanelState::Revealed);
  wait(kAutoHideExitMs - 900 + 200);
  EXIT_CHECK(w.state() == SidePanelState::Collapsed);
  // Back onto the panel: it stays; then the usual rule.
  leave({300, 220, 140, 60});
  w.point(left ? 60 : w.body->width() - 61);
  wait(kAutoHideExitMs + 200);
  EXIT_CHECK(w.state() == SidePanelState::Revealed);
  w.point(w.body->width() / 2);
  EXIT_CHECK(w.state() == SidePanelState::Collapsed);
  // The opposite edge, and a slow pointer away from the edge: nothing.
  const int width = w.body->width();
  leave({width - 300, width - 200, width - 100, width - 20});
  EXIT_CHECK(w.state() == SidePanelState::Collapsed);
  leave({64, 63, 62, 61});
  EXIT_CHECK(w.state() == SidePanelState::Collapsed);
  std::cout << (left ? "left" : "right") << " edge: leaving the window over it brings the panel: ok\n";
}

void holds() {
  Window w;
  w.controller->setAutoHideEnabled(true);
  w.controller->setLayoutMode(BrowserLayoutMode::VerticalTabsLeft, false);
  w.controller->setNewTabActive(false, false);
  const int far = w.body->width() - 100;

  // Dragging a tab: never hides; afterwards the pointer decides again.
  w.point(2);
  assert(w.state() == SidePanelState::Revealed);
  // Connected as BrowserWindow connects it.
  QObject::connect(w.panel, &BrowserSidePanel::tabDragActiveChanged, w.controller,
                   &BrowserLayoutController::setTabDragActive);
  emit w.panel->tabDragActiveChanged(true);
  w.point(far);
  wait(BrowserLayoutController::kHideDelayMs + 150);
  assert(w.state() == SidePanelState::Revealed);
  emit w.panel->tabDragActiveChanged(false);
  wait(BrowserLayoutController::kHideDelayMs + 150);
  assert(w.state() == SidePanelState::Collapsed);

  // A menu opened from the panel: stays open while it is up.
  w.point(2);
  assert(w.state() == SidePanelState::Revealed);
  QMenu menu(w.panel);
  menu.addAction(QStringLiteral("x"));
  menu.popup(w.panel->mapToGlobal(QPoint(20, 20)));
  wait(50);
  w.point(far);
  wait(BrowserLayoutController::kHideDelayMs + 150);
  assert(w.state() == SidePanelState::Revealed);
  menu.close();
  wait(50);
  w.point(far);
  assert(w.state() == SidePanelState::Collapsed);

  // The pin toggle: pinned stays docked whatever the pointer does; unpinned
  // auto-hides again.
  bool pinnedSignal = false;
  QObject::connect(w.controller, &BrowserLayoutController::pinnedChanged, [&](bool pinned) { pinnedSignal = pinned; });
  w.controller->setAutoHideEnabled(false);
  assert(w.controller->isPinned() && pinnedSignal && w.state() == SidePanelState::Docked);
  w.point(far);
  wait(BrowserLayoutController::kHideDelayMs + 150);
  assert(w.state() == SidePanelState::Docked);
  w.controller->setAutoHideEnabled(true);
  assert(!w.controller->isPinned() && !pinnedSignal && w.state() == SidePanelState::Collapsed);

  // Fullscreen: collapsed, even on New Tab; no edge reveal, no polling.
  w.controller->setNewTabActive(true, false);
  w.controller->setFullScreen(true);
  assert(w.state() == SidePanelState::Collapsed && w.noPoll());
  w.point(2);
  assert(w.state() == SidePanelState::Collapsed);
  w.controller->setFullScreen(false);
  assert(w.state() == SidePanelState::Docked);
  // Fullscreen with auto-hide off also clears the docked panel away.
  w.controller->setAutoHideEnabled(false);
  w.controller->setFullScreen(true);
  assert(w.state() == SidePanelState::Collapsed);
  w.controller->setFullScreen(false);
  assert(w.state() == SidePanelState::Docked);
  std::cout << "drag, menu, keep-open and fullscreen holds: ok\n";
}

void floatingAndAnimation() {
  Window w;
  // New Tab: the floating layout's panel is part of the window too.
  w.controller->setNewTabActive(true, false);
  w.controller->setLayoutMode(BrowserLayoutMode::FloatingSidebar, true);
  assert(w.controller->isAutoHideActive() && w.state() == SidePanelState::Docked);
  wait(30);
  assert(w.panel->isVisible() && w.panel->geometry().right() < w.pages->geometry().left());
  QCursor::setPos(w.bodyPoint(600));
  w.controller->setNewTabActive(false, false);
  assert(w.state() == SidePanelState::Collapsed);
  wait(30);
  assert(w.pageFillsBody() && w.noPoll());
  w.point(2);
  assert(w.state() == SidePanelState::Revealed);
  assert(w.panel->property("floatingCard").toBool());  // the inset, rounded card
  // A short slide: in motion now, settled after kSlideMs, then idle.
  assert(w.panel->geometry().x() != 8);
  w.point(3);  // still on the edge while it slides (left of the inset card)
  wait(BrowserLayoutController::kHideDelayMs + 150);
  assert(w.state() == SidePanelState::Revealed);  // resting on the edge keeps it
  assert(w.panel->geometry().x() == 8);
  w.point(w.body->width() - 50);
  wait(BrowserLayoutController::kSlideMs + 150);
  assert(!w.panel->isVisible());  // hidden, so not in the keyboard focus chain
  // Reduced motion (animations off): immediate.
  w.controller->setLayoutMode(BrowserLayoutMode::FloatingSidebar, false);
  w.point(2);
  assert(w.panel->geometry().x() == 8);
  w.point(w.body->width() - 50);
  assert(!w.panel->isVisible());
  std::cout << "floating layout, slide and reduced motion: ok\n";
}

// A navigation takes the panel away by itself, slowly, wherever the pointer
// is: from Docked it becomes an overlay where it was (the page relaid out once)
// and glides out; only a fresh approach (or the keyboard) reveals it again.
// With the native overlay host a Gecko window uses (the reveal edge widget).
void navigationCollapse() {
  Window w;
  w.controller->setNativeOverlayHost(&w.window);
  w.controller->setAutoHideEnabled(true);
  w.controller->setNewTabActive(true, false);
  w.controller->setLayoutMode(BrowserLayoutMode::VerticalTabsLeft, true);
  assert(w.state() == SidePanelState::Docked);
  wait(30);
  const QRect docked(w.panel->mapToGlobal(QPoint(0, 0)), w.panel->size());
  QCursor::setPos(docked.center());
  w.controller->setNewTabActive(false, false);
  assert(w.state() == SidePanelState::Collapsed);
  // Not snapped away: it glides out from its docked place, at the slower pace.
  assert(w.panel->isVisible());
  assert(QRect(w.panel->mapToGlobal(QPoint(0, 0)), w.panel->size()) == docked);
  auto *glide = w.controller->findChild<QPropertyAnimation *>();
  assert(glide && glide->duration() == BrowserLayoutController::kNavigationSlideMs);
  assert(glide->endValue().toRect().right() < w.panel->parentWidget()->mapFromGlobal(w.body->mapToGlobal(QPoint())).x());
  wait(30);
  assert(w.pageFillsBody());  // the page took the full width once, at the start
  wait(BrowserLayoutController::kNavigationSlideMs + 200);
  assert(w.state() == SidePanelState::Collapsed && !w.panel->isVisible());
  // The pointer resting where the panel was does not bring it back.
  w.controller->updatePanelForPointer(docked.center());
  wait(BrowserLayoutController::kHideDelayMs + 50);
  assert(w.state() == SidePanelState::Collapsed);
  auto *edge = w.window.findChild<QWidget *>(QStringLiteral("sidePanelRevealEdge"));
  assert(edge && edge->isVisible());
  // A new approach to the edge (a native page reports it as the edge's Enter).
  QCursor::setPos(edge->mapToGlobal(edge->rect().center()));
  QEvent enter(QEvent::Enter);
  QApplication::sendEvent(edge, &enter);
  assert(w.state() == SidePanelState::Revealed);
  // A user navigation while it is revealed by the pointer, the pointer on
  // the panel (a bookmark, a search from its address bar): it goes too.
  wait(BrowserLayoutController::kSlideMs + 100);
  const QPoint onPanel = w.panel->mapToGlobal(w.panel->rect().center());
  QCursor::setPos(onPanel);
  w.controller->releaseKeyboardReveal();
  assert(w.state() == SidePanelState::Collapsed);
  wait(BrowserLayoutController::kNavigationSlideMs + 200);
  assert(!w.panel->isVisible());
  w.controller->updatePanelForPointer(onPanel);
  assert(w.state() == SidePanelState::Collapsed);
  // Collapsed with the pointer resting on the edge band itself: the edge
  // appearing under it (its Enter) is not a new approach; leaving it is.
  w.controller->setNewTabActive(true, false);
  assert(w.state() == SidePanelState::Docked);
  wait(30);
  const QPoint band = w.bodyPoint(2);
  QCursor::setPos(band);
  w.controller->setNewTabActive(false, false);
  assert(w.state() == SidePanelState::Collapsed);
  wait(BrowserLayoutController::kNavigationSlideMs + 200);
  assert(edge->isVisible());
  QApplication::sendEvent(edge, &enter);
  assert(w.state() == SidePanelState::Collapsed);
  QCursor::setPos(w.bodyPoint(400));
  QEvent leave(QEvent::Leave);
  QApplication::sendEvent(edge, &leave);
  QCursor::setPos(band);
  QApplication::sendEvent(edge, &enter);
  assert(w.state() == SidePanelState::Revealed);
  // The keyboard reveal is never suppressed.
  w.point(w.body->width() - 50);
  assert(w.state() == SidePanelState::Collapsed);
  w.controller->setNewTabActive(true, false);
  QCursor::setPos(band);
  w.controller->setNewTabActive(false, false);
  w.controller->revealForKeyboard();
  assert(w.state() == SidePanelState::Revealed);
  // Pinned (auto-hide off): a navigation never moves it.
  w.controller->setAutoHideEnabled(false);
  assert(w.state() == SidePanelState::Docked);
  w.controller->setNewTabActive(true, false);
  w.controller->setNewTabActive(false, false);
  w.controller->releaseKeyboardReveal();
  assert(w.state() == SidePanelState::Docked);
  std::cout << "navigation collapses under the pointer, glides out, no re-reveal until a new approach: ok\n";
}

// Glass checks exit without a core dump (no abort).
#define GLASS_CHECK(condition)                                                     \
  do {                                                                             \
    if (!(condition)) {                                                            \
      std::cerr << "Failed at " << __LINE__ << ": " #condition << std::endl;       \
      std::_Exit(1);                                                               \
    }                                                                              \
  } while (false)

// Docked beside New Tab with the glass look on (off by default, the user
// turns it on in Settings), the panel shows the page's background through a
// tinted glass: the purple of the violet preset, darkened, never plain black
// and never the raw page colour (too transparent). With the glass off it
// keeps its own plain surface.
void newTabBackdrop(bool dark) {
  const AppearanceTheme theme = dark ? AppearanceTheme::Dark : AppearanceTheme::Light;
  setPersistedAppearanceTheme(theme);
  // The glass reads light/dark from the application palette, which the
  // browser sets from the saved theme at startup: do the same here.
  applyApplicationTheme(qApp, theme);
  Window w;
  w.controller->setNewTabActive(true, false);
  w.controller->setLayoutMode(BrowserLayoutMode::VerticalTabsLeft, false);
  w.panel->setBackdropPageArea(w.pages);
  wait(30);
  const QPoint sample(w.panel->width() - 20, w.panel->height() - 40);
  NewTabBackdrop violet;
  violet.valid = true;
  violet.baseColor = QColor(7, 17, 31);
  violet.cssImage = QStringLiteral("linear-gradient(135deg, rgb(37, 21, 88), rgb(125, 47, 228) 55%, rgb(218, 49, 152))");
  violet.overlay = QColor(2, 8, 18, 0);

  // Glass off (the default): the New Tab background does not show through.
  GLASS_CHECK(!w.panel->isTranslucentEnabled());
  const QColor opaque = w.panel->grab().toImage().pixelColor(sample);
  w.panel->setNewTabBackdrop(violet);
  wait(30);
  GLASS_CHECK(w.panel->grab().toImage().pixelColor(sample) == opaque);
  w.panel->setNewTabBackdrop({});

  w.panel->setTranslucentEnabled(true);
  wait(30);
  const QColor plain = w.panel->grab().toImage().pixelColor(sample);
  w.panel->setNewTabBackdrop(violet);
  wait(30);
  const QColor glass = w.panel->grab().toImage().pixelColor(sample);
  std::cout << "panel pixel plain rgb(" << plain.red() << "," << plain.green() << "," << plain.blue() << "), glass rgb("
            << glass.red() << "," << glass.green() << "," << glass.blue() << ")" << std::endl;
  // The violet shows through (blue over green), yet the glass keeps the
  // theme's contrast for the panel's text.
  GLASS_CHECK(glass.blue() > glass.green() + 15 && glass != plain);
  if (dark) GLASS_CHECK(glass.blue() > plain.blue() + 20 && glass.lightness() < 110);
  else GLASS_CHECK(glass.lightness() > 150);
  w.panel->setNewTabBackdrop({});
  wait(30);
  GLASS_CHECK(w.panel->grab().toImage().pixelColor(sample) == plain);
  std::cout << (dark ? "dark" : "light") << " theme: New Tab background through the panel's tinted glass: ok\n";
}

// Strip checks exit without a core dump (no abort).
#define STRIP_CHECK(condition)                                                     \
  do {                                                                             \
    if (!(condition)) {                                                            \
      std::cerr << "Failed at " << __LINE__ << ": " #condition << std::endl;       \
      std::_Exit(1);                                                               \
    }                                                                              \
  } while (false)

// "Show icons while hidden": with auto-hide in effect, a website leaves a
// narrow strip of icons beside the page; hovering it (after a short delay)
// reveals the panel over the page, which never moves.
void iconStrip(BrowserLayoutMode mode, bool autoHide) {
  Window w;
  SidePanelIconStrip *strip = w.addIconStrip();
  w.controller->setAutoHideEnabled(autoHide);
  w.controller->setIconStripEnabled(true);
  w.controller->setNewTabActive(false, false);
  w.controller->setLayoutMode(mode, false);
  wait(50);
  const int stripWidth = BrowserLayoutController::kIconStripWidth;
  STRIP_CHECK(w.state() == SidePanelState::Collapsed);
  STRIP_CHECK(w.controller->isIconStripShown() && strip->isVisible());
  STRIP_CHECK(strip->width() == stripWidth && strip->height() == w.body->height());
  STRIP_CHECK(w.pages->width() == w.body->width() - stripWidth);
  if (w.controller->panelOnLeft()) assert(strip->x() == 0 && w.pages->x() == stripWidth);
  else STRIP_CHECK(strip->geometry().right() == w.body->width() - 1 && w.pages->x() == 0);
  const QRect pageGeometry = w.pages->geometry();

  // Hover: not at once, then the panel over the strip and the page.
  const QPointF inside(10, 100);
  QEnterEvent enter(inside, inside, strip->mapToGlobal(inside));
  QApplication::sendEvent(strip, &enter);
  wait(60);
  STRIP_CHECK(w.state() == SidePanelState::Collapsed);
  wait(BrowserLayoutController::kIconStripRevealDelayMs + 80);
  STRIP_CHECK(w.state() == SidePanelState::Revealed);
  STRIP_CHECK(w.pages->geometry() == pageGeometry && strip->isVisible());

  // Leaving the panel for the page: hidden again, the strip stays.
  const int far = w.controller->panelOnLeft() ? w.body->width() - 100 : 100;
  QEvent leave(QEvent::Leave);
  QApplication::sendEvent(strip, &leave);
  w.point(far);
  wait(BrowserLayoutController::kHideDelayMs + 150);
  STRIP_CHECK(w.state() == SidePanelState::Collapsed);
  STRIP_CHECK(w.controller->isIconStripShown() && w.pages->geometry() == pageGeometry);

  // A hover that leaves before the delay reveals nothing.
  QApplication::sendEvent(strip, &enter);
  wait(40);
  QApplication::sendEvent(strip, &leave);
  wait(BrowserLayoutController::kIconStripRevealDelayMs + 80);
  STRIP_CHECK(w.state() == SidePanelState::Collapsed);
  QApplication::sendEvent(strip, &leave);

  // Moving over the strip (choosing an icon) restarts the wait: the panel
  // opens only once the pointer rests; a click cancels it.
  QApplication::sendEvent(strip, &enter);
  const int half = BrowserLayoutController::kIconStripRevealDelayMs * 2 / 3;
  wait(half);
  QMouseEvent move(QEvent::MouseMove, QPointF(10, 140), strip->mapToGlobal(QPointF(10, 140)), Qt::NoButton,
                   Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(strip, &move);
  wait(half);
  STRIP_CHECK(w.state() == SidePanelState::Collapsed);
  wait(half);
  STRIP_CHECK(w.state() == SidePanelState::Revealed);
  QApplication::sendEvent(strip, &leave);
  w.point(far);
  wait(BrowserLayoutController::kHideDelayMs + 150);
  STRIP_CHECK(w.state() == SidePanelState::Collapsed);
  QApplication::sendEvent(strip, &enter);
  wait(half);
  QMouseEvent press(QEvent::MouseButtonPress, QPointF(10, 140), strip->mapToGlobal(QPointF(10, 140)), Qt::LeftButton,
                    Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(strip, &press);
  QMouseEvent release(QEvent::MouseButtonRelease, QPointF(10, 140), strip->mapToGlobal(QPointF(10, 140)),
                      Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(strip, &release);
  wait(BrowserLayoutController::kIconStripRevealDelayMs + 100);
  STRIP_CHECK(w.state() == SidePanelState::Collapsed);
  QApplication::sendEvent(strip, &leave);
  STRIP_CHECK(strip->property("panelOnRight").toBool() == !w.controller->panelOnLeft());

  // A menu open over the revealed panel holds it.
  QApplication::sendEvent(strip, &enter);
  wait(BrowserLayoutController::kIconStripRevealDelayMs + 80);
  STRIP_CHECK(w.state() == SidePanelState::Revealed);
  QApplication::sendEvent(strip, &leave);
  QMenu menu(w.panel);
  menu.addAction(QStringLiteral("x"));
  menu.popup(w.panel->mapToGlobal(QPoint(20, 20)));
  wait(50);
  w.point(far);
  wait(BrowserLayoutController::kHideDelayMs + 150);
  STRIP_CHECK(w.state() == SidePanelState::Revealed);
  menu.close();
  wait(50);
  w.point(far);
  wait(BrowserLayoutController::kHideDelayMs + 150);
  STRIP_CHECK(w.state() == SidePanelState::Collapsed && w.controller->isIconStripShown());

  // New Tab: the panel docked, no strip; back to a website: the strip.
  w.controller->setNewTabActive(true, false);
  wait(50);
  STRIP_CHECK(w.state() == SidePanelState::Docked && !w.controller->isIconStripShown() && !strip->isVisible());
  w.controller->setNewTabActive(false, false);
  wait(BrowserLayoutController::kNavigationSlideMs + 100);
  STRIP_CHECK(w.state() == SidePanelState::Collapsed && w.controller->isIconStripShown());
  STRIP_CHECK(w.pages->geometry() == pageGeometry);

  // Full screen: nothing beside or over the page.
  w.controller->setFullScreen(true);
  wait(50);
  STRIP_CHECK(!w.controller->isIconStripShown() && !strip->isVisible() && w.pageFillsBody());
  w.controller->setFullScreen(false);
  wait(50);
  STRIP_CHECK(w.controller->isIconStripShown() && w.pages->geometry() == pageGeometry);

  // Switched off: the page takes the full width again, no gap left.
  w.controller->setIconStripEnabled(false);
  wait(50);
  STRIP_CHECK(!w.controller->isIconStripShown() && !strip->isVisible() && w.pageFillsBody());
  STRIP_CHECK(w.bodyLayout->indexOf(strip) == -1);
  w.controller->setIconStripEnabled(true);
  wait(50);
  STRIP_CHECK(w.controller->isIconStripShown());

  // The classic layout never shows it.
  w.controller->setLayoutMode(BrowserLayoutMode::Classic, false);
  wait(50);
  STRIP_CHECK(!w.controller->isIconStripShown() && !strip->isVisible() && w.pageFillsBody());
  std::cout << "icon strip (" << layoutModeToString(mode).toStdString() << "): beside the page, hover reveals over it: ok\n";
}

// Without auto-hide (pinned), the setting changes nothing.
void iconStripNeedsAutoHide() {
  Window w;
  SidePanelIconStrip *strip = w.addIconStrip();
  w.controller->setAutoHideEnabled(false);
  w.controller->setIconStripEnabled(true);
  w.controller->setNewTabActive(false, false);
  w.controller->setLayoutMode(BrowserLayoutMode::VerticalTabsLeft, false);
  wait(50);
  STRIP_CHECK(w.state() == SidePanelState::Docked);
  STRIP_CHECK(!w.controller->isIconStripShown() && !strip->isVisible());
  std::cout << "icon strip: pinned panel, no strip: ok\n";
}

}  // namespace

int main(int argc, char **argv) {
  QTemporaryDir config;
  qputenv("XDG_CONFIG_HOME", config.path().toUtf8());
  QApplication app(argc, argv);
  QCoreApplication::setOrganizationName(QStringLiteral("DaliNiraTest"));
  QCoreApplication::setApplicationName(QStringLiteral("SidePanelAutoHide"));
  preference();
  dockedWithoutAutoHide();
  newTabAndWebsite();
  focusInsidePanel();
  edgeRevealAndHide(BrowserLayoutMode::VerticalTabsLeft);
  edgeRevealAndHide(BrowserLayoutMode::VerticalTabsRight);
  leavingOverTheEdge(BrowserLayoutMode::VerticalTabsLeft);
  leavingOverTheEdge(BrowserLayoutMode::VerticalTabsRight);
  holds();
  floatingAndAnimation();
  navigationCollapse();
  newTabBackdrop(true);
  newTabBackdrop(false);
  iconStrip(BrowserLayoutMode::VerticalTabsLeft, true);
  iconStrip(BrowserLayoutMode::VerticalTabsRight, true);
  iconStrip(BrowserLayoutMode::FloatingSidebar, true);
  iconStripNeedsAutoHide();
  std::cout << "side panel auto-hide: all checks passed\n";
  return 0;
}
