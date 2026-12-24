#pragma once

#include <QObject>
#include <QWidget>
#include <QBoxLayout>
#include <QPointer>
#include <QRect>
#include <QTimer>
#include "auto_hide.h"
#include "browser_layout.h"

class QPropertyAnimation;

namespace dalinira::layout {

// Where the side tab panel is, as one explicit state (Zen's compact mode,
// adapted to DaliNira's docked and floating layouts):
//   None      classic layout, horizontal tab strip, no panel
//   Docked    in the body layout beside the page (expanded): pinned (auto-hide
//             off), or while the New Tab page is active
//   Collapsed hidden; the page has the full body width
//   Revealed  over the page (overlay), after the pointer reached the window
//             edge; also kept while a tab is dragged or a panel menu is open
// Holds that keep it visible (New Tab, pinned, dragging, menus) are inputs to
// one evaluation, never separate visibility code paths.
enum class SidePanelState { None, Docked, Collapsed, Revealed };

QString sidePanelStateName(SidePanelState state);

// Auto-hide preference (profile setting, shared by every window and both
// engines): on = the panel hides on websites and is revealed from the window
// edge; off = pinned open. The panel's pin toggle, Settings and the shortcut
// all set it. While unset, the floating layout auto-hides and the docked
// left/right layouts stay pinned (their behavior before the setting existed).
bool sidePanelAutoHideEnabled(BrowserLayoutMode mode);
void setSidePanelAutoHideEnabled(bool enabled);
// Bookmarks list in the side panel (profile setting, every window): hidden
// until turned on in Settings (quick access and pinned tabs come first).
bool sidePanelBookmarksVisible();
void setSidePanelBookmarksVisible(bool visible);
// Icons while hidden (profile setting, every window): with auto-hide in
// effect, a narrow strip of the open tabs' icons stays beside the page while
// the panel is hidden; hovering it reveals the panel. Off by default.
bool sidePanelIconStripEnabled();
void setSidePanelIconStripEnabled(bool enabled);
// Translucent side panel (profile setting, every window): gives the vertical
// tabs panel a theme- and wallpaper-sensitive frosted glass appearance. On by
// default; opacity controls the glass tint density (0-95%) and blur (0-100%).
// When sidePanelWallpaperGlassEnabled() is on (picked via the first hexagon
// card in Customize New Tab), the side panel detaches from theme background
// colors and directly reflects the active New Tab wallpaper/gradient.
constexpr int kDefaultSidePanelOpacity = 45;
constexpr int kMinSidePanelOpacity = 0;
constexpr int kMaxSidePanelOpacity = 95;
constexpr int kDefaultSidePanelBlur = 45;
constexpr int kMinSidePanelBlur = 0;
constexpr int kMaxSidePanelBlur = 100;
bool sidePanelTranslucentEnabled();
void setSidePanelTranslucentEnabled(bool enabled);
bool sidePanelWallpaperGlassEnabled();
void setSidePanelWallpaperGlassEnabled(bool enabled);
int sidePanelOpacity();
void setSidePanelOpacity(int percent);
int sidePanelBlur();
void setSidePanelBlur(int percent);
// Single-row compact top bar (profile setting, Classic layout only): places
// the address bar and horizontal tab strip side-by-side on one top row with a
// draggable resize handle between them. Off by default. Tabs on the left,
// the address section on the right; the address field keeps a readable
// minimum and, until the user drags the handle, takes half the free room.
constexpr int kMinCompactTopBarAddressWidth = 220;
constexpr int kMinCompactTopBarTabStripWidth = 160;
bool compactTopBarEnabled();
void setCompactTopBarEnabled(bool enabled);
// The user's address field width in px; 0 while unset (half the free room).
int compactTopBarAddressWidth();
// 0 or less forgets the width (back to half the free room).
void setCompactTopBarAddressWidth(int width);

class BrowserLayoutController : public QObject {
  Q_OBJECT
 public:
  // Pointer-leave grace before the panel hides (no flicker when the pointer
  // grazes its border), and the edge band that reveals it.
  static constexpr int kHideDelayMs = kAutoHideDelayMs;
  static constexpr int kRevealEdgePx = 6;
  static constexpr int kLeaveSlackPx = kAutoHideLeaveSlackPx;
  static constexpr int kSlideMs = kAutoHideSlideMs;
  // A navigation (leaving New Tab, a submitted address, a bookmark) takes the
  // panel away by itself: a slower glide, wherever the pointer is.
  static constexpr int kNavigationSlideMs = 220;
  // Icons while hidden: the strip's width beside the page, and how long the
  // pointer must rest on it (no move, no click) before the panel is revealed
  // over it; moving between icons to pick one never opens the panel.
  static constexpr int kIconStripWidth = 48;
  static constexpr int kIconStripRevealDelayMs = 600;

  BrowserLayoutController(QWidget *window,
                          QWidget *bodyContainer,
                          QBoxLayout *bodyLayout,
                          QWidget *sidePanel,
                          QWidget *pageStack,
                          QWidget *topBar = nullptr,
                          QWidget *tabStrip = nullptr,
                          QWidget *navBar = nullptr,
                          QObject *parent = nullptr);
  ~BrowserLayoutController() override = default;

  BrowserLayoutMode currentMode() const { return mode_; }
  void setLayoutMode(BrowserLayoutMode mode, bool animated = true);

  bool isSidePanelVisible() const;
  bool isSidePanelOnLeft() const;
  bool isSidePanelOnRight() const;
  bool isHorizontalTabsVisible() const;
  bool isVerticalTabsEnabled() const;
  bool isBottomTabsEnabled() const;
  bool isFloatingPanelEnabled() const;
  bool preservesPageWidget(QWidget *page) const;

  SidePanelState sidePanelState() const { return state_; }
  // Auto-hide is in effect: a side layout (left, right, floating) that is
  // not pinned.
  bool isAutoHideActive() const;
  bool isPinned() const { return mode_ != BrowserLayoutMode::Classic && !isAutoHideActive(); }
  bool panelOnLeft() const { return mode_ == BrowserLayoutMode::FloatingSidebar ? !floatingOnRight_ : mode_ != BrowserLayoutMode::VerticalTabsRight; }

  // Inputs from the window (shared tab/page state; the engine never matters).
  void setAutoHideEnabled(bool enabled);
  // The active tab is the New Tab page; `loading`: the active tab is loading.
  // Leaving New Tab releases the docked hold immediately, even while loading.
  void setNewTabActive(bool newTab, bool loading);
  void setFullScreen(bool fullScreen);
  void setTabDragActive(bool dragging);
  void revealForKeyboard();
  // A user navigation (the address bar submitted, a bookmark, a search) and
  // the page takes focus: a revealed panel (by focus, keyboard or pointer)
  // glides away at once; only a fresh approach to the edge reveals it again.
  void releaseKeyboardReveal();
  void setNativeOverlayHost(QWidget *host) { nativeOverlayHost_ = host; }
  // The icon strip (a child of the body; hidden until this controller places
  // it). Shown beside the page, on the panel's side, while auto-hide keeps
  // the panel hidden or revealed on a website, never in full screen.
  void setIconStrip(QWidget *strip);
  void setIconStripEnabled(bool enabled);
  bool isIconStripShown() const { return iconStripShown_; }
  void setCompactTopBarEnabled(bool enabled);
  bool isCompactTopBarActive() const { return mode_ == BrowserLayoutMode::Classic && compactTopBarEnabled_; }

  // Pointer position (global): the edge band reveals the panel; leaving it
  // hides it after kHideDelayMs, or at once beyond kLeaveSlackPx. Event-driven
  // only: Qt mouse moves (application filter) and, from an engine page that
  // hides them from Qt, EngineView::pagePointerMoved. No polling.
  // stampMs: the event's own time, 0 if unknown.
  void updatePanelForPointer(const QPoint &globalPos, qint64 stampMs = 0);
  void updateFloatingPanelForPointer(const QPoint &globalPos) { updatePanelForPointer(globalPos); }

  // Zen's compact mode, top edge. Side layouts have no window-wide strip
  // above the page; the window controls (minimize, maximize, close and an
  // empty title-drag area) float over the top of the page area in this strip.
  // It shows while the pointer is at the window's top edge over the page, or
  // on the strip itself, and hides kTopHideDelayMs after it left. Never in the
  // classic layout or in full screen. Event-driven like the panel's reveal.
  static constexpr int kTopRevealEdgePx = 6;
  static constexpr int kTopHideDelayMs = 400;
  static constexpr int kTopHoldSlackPx = 12;
  // Holds the caption box while a side layout is active (the navigation
  // controls controller moves it in and out); hidden until revealed.
  QWidget *windowControlsStrip() const { return topStrip_; }
  bool isWindowControlsRevealed() const { return topStripRevealed_; }
  // Window coordinates: where the strip is when shown (empty: no strip).
  QRect windowControlsRect() const;
  void revealWindowControls();
  void hideWindowControls();
  void updateWindowControlsForPointer(const QPoint &globalPos);

  // Extensibility points for current and future layout styles
  virtual void applyClassicLayout(bool animated);
  virtual void applyLeftPanelLayout(bool animated);
  virtual void applyRightPanelLayout(bool animated);
  virtual void applyVerticalTabsLayout(bool animated);
  virtual void applyFloatingPanelLayout(bool animated);

 protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

 signals:
  void layoutModeChanged(BrowserLayoutMode mode);
  void sidePanelStateChanged(SidePanelState state);
  // The panel's pin state (auto-hide off) for this layout changed.
  void pinnedChanged(bool pinned);

 private:
  SidePanelState targetState() const;
  // `navigation`: a navigation collapse, never held by the resting pointer.
  void evaluate(bool navigation = false);
  void collapseForNavigation();
  bool pointerInRevealBand(const QPoint &globalPos) const;
  bool isEmbeddedPageWindow(const QWindow *window) const;
  void applyState(SidePanelState state);
  void dock();
  void undock();
  QRect overlayRect(bool shown) const;
  QRect overlayGeometry(bool shown) const;
  void prepareNativeOverlay();
  void updateRevealEdge();
  void slideTo(const QRect &target, bool hideAtEnd, int durationMs = kSlideMs);
  QRect outsideBody(const QRect &geometry) const;
  void stopSlide();
  void hidePointerRevealed();
  // The pointer left the window over the panel's own edge.
  void pointerLeftOverPanelEdge();
  bool pointerOverPanel(const QPoint &globalPos) const;
  bool clearPanelFocus();
  void panelFocusLost();
  void updateWindowControlsStrip();
  bool pointerInTopRevealBand(const QPoint &globalPos) const;
  bool pointerOverWindowControls(const QPoint &globalPos) const;
  bool windowControlsBusy() const;
  bool iconStripWanted() const;
  void updateIconStrip();

  QWidget *window_ = nullptr;
  QWidget *bodyContainer_ = nullptr;
  QBoxLayout *bodyLayout_ = nullptr;
  QPointer<QWidget> sidePanel_;
  QPointer<QWidget> nativeOverlayHost_;
  QPointer<QWidget> revealEdge_;
  QPointer<QWidget> topStrip_;
  QPointer<QWidget> topRevealEdge_;
  QTimer *topHideTimer_ = nullptr;
  bool topStripRevealed_ = false;
  bool pointerOnWindowControls_ = false;  // from the latest pointer event
  QWidget *pageStack_ = nullptr;
  QWidget *topBar_ = nullptr;
  QWidget *tabStrip_ = nullptr;
  QWidget *navBar_ = nullptr;
  BrowserLayoutMode mode_{BrowserLayoutMode::Classic};
  SidePanelState state_{SidePanelState::None};
  bool animationsEnabled_ = true;
  int autoHideSetting_ = -1;  // -1 unset (per-layout default), 0 off, 1 on
  bool newTabHold_ = false;
  bool floatingOnRight_ = false;
  bool fullScreen_ = false;
  bool dragging_ = false;
  bool pointerRevealed_ = false;
  // After a navigation collapse with the pointer resting in the edge band:
  // no reveal until the pointer has left the band once.
  bool revealSuppressed_ = false;
  PointerExitTracker exit_;      // in the body's coordinates
  bool pointerOutside_ = false;  // it left over the panel's edge and is not back
  bool navigationCollapse_ = false;  // applyState: the glide of a navigation
  bool docked_ = false;
  int dockedWidth_ = 224;
  QPointer<QPropertyAnimation> slide_;
  QTimer *hideTimer_ = nullptr;
  QPointer<QWidget> iconStrip_;
  bool iconStripEnabled_ = false;
  bool iconStripShown_ = false;
  bool compactTopBarEnabled_ = false;
  bool pointerOnStrip_ = false;  // from the strip's latest Enter/Leave
  QTimer *stripRevealTimer_ = nullptr;
};

} // namespace dalinira::layout
