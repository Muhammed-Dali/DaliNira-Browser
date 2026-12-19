#pragma once

#include <QWidget>
#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QPointer>
#include <QStringList>
#include <QUuid>
#include <QVector>
#include "side_panel_quick_access_widget.h"
#include "side_panel_bookmarks_widget.h"

class QHBoxLayout;
class QGridLayout;
class QLabel;
class QListWidget;
class QToolButton;
class QTimer;

namespace dalinira::layout { class SidePanelTabList; }

namespace dalinira::layout {

// What the New Tab page paints behind its content (its computed CSS): the
// docked panel shows it through a tinted glass while New Tab is active, as if
// the page's background continued under the panel.
struct NewTabBackdrop {
  bool valid = false;
  QColor baseColor;
  QString cssImage;   // computed background-image: none, linear-gradient(...), url(...)
  QString imagePath;  // local file or resource for a url() image
  QColor overlay;     // the page's dim layer (body::before)
  bool operator==(const NewTabBackdrop &other) const {
    return valid == other.valid && baseColor == other.baseColor && cssImage == other.cssImage &&
           imagePath == other.imagePath && overlay == other.overlay;
  }
};

struct SidePanelTabInfo {
  uint64_t id = 0;
  QString title;
  QIcon icon;
  bool loading = false;
  bool sleeping = false;  // released or frozen by tab sleep (both engines)
  bool hidden = false;  // A saved quick-access row already presents this live tab.
  bool pinned = false;  // shown in the pinned grid, not as a row
  QUuid groupId;        // the tab's group (folder); null: none
};

// A tab group as the panel shows it: a folder header over its tabs.
struct SidePanelGroupInfo {
  QUuid id;
  QString name;
  QColor color;
  bool collapsed = false;
};

class BrowserSidePanel : public QWidget {
  Q_OBJECT
 public:
  explicit BrowserSidePanel(QWidget *parent = nullptr);
  ~BrowserSidePanel() override = default;

  void setTabs(const QStringList &tabTitles, int activeIndex);
  void setTabs(const QVector<SidePanelTabInfo> &tabs, int activeIndex);
  // With folders: a header row before each run of tabs of one group in
  // `groups`. Header rows never change the tab indices the panel reports.
  void setTabs(const QVector<SidePanelTabInfo> &tabs, int activeIndex, const QVector<SidePanelGroupInfo> &groups);
  // The list row of a tab and back; -1 for a header row or no such tab.
  int tabIndexForRow(int row) const;
  int rowForTabIndex(int tabIndex) const;
  void setTabIcon(int index, const QIcon &icon);
  void setQuickAccess(const QVector<SidePanelQuickAccessItem> &items);
  void setBookmarks(const QVector<SidePanelBookmarkNode> &roots);
  // Settings can hide the bookmarks list; it then stays hidden however the
  // bookmarks change.
  void setBookmarksEnabled(bool enabled);
  void setBookmarkIcon(const QUrl &url, const QIcon &icon);
  void setActiveTab(int activeIndex);
  int tabCount() const;
  QString tabTitle(int index) const;
  void requestTabMove(int from, int to);
  // A tab dropped on a list row (`targetRow` == row count: past the last row).
  // Onto a folder's header or tab: it joins that folder. A folder's tab onto
  // an ungrouped row: it leaves its folder, then moves there. Otherwise a move.
  void requestTabDrop(int fromTabIndex, int targetRow);
  void requestTabDetach(int index, const QPoint &globalPosition);
  void requestTabTransfer(BrowserSidePanel *source, int sourceIndex, int targetIndex);
  void retranslateUi();
  void refreshAppearance();

  // Side-panel layouts move the window's navigation controls (back, forward,
  // reload, add-site, main menu) into the panel's top bar, as Zen's sidebar
  // top buttons; they stay the window's own widgets. Empty lists hand them
  // back (the caller re-inserts them in its toolbar).
  void setChromeControls(const QList<QWidget *> &leading, const QList<QWidget *> &trailing);
  void setAddressControl(QWidget *address);
  void setFeatureControls(const QList<QWidget *> &controls);
  // The panel's title-drag area, in panel coordinates: its header row (pin,
  // main menu, caption buttons) with the margin above it, across the panel.
  // Presses on empty space there move the window; a double-click maximizes.
  QRect windowDragArea() const;
  // The pin toggle: pinned = always open, unpinned = auto-hide/hover reveal.
  void setPinned(bool pinned);
  bool isPinned() const { return pinned_; }
  void setPanelOnRight(bool right);
  // The New Tab background to show through (invalid: the panel's own style),
  // and the page area it continues from.
  void setNewTabBackdrop(const NewTabBackdrop &backdrop);
  const NewTabBackdrop &newTabBackdrop() const { return backdrop_; }
  void setBackdropPageArea(QWidget *pageArea) { pageArea_ = pageArea; }

 protected:
  bool eventFilter(QObject *watched, QEvent *event) override;
  bool event(QEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;
  void paintEvent(QPaintEvent *event) override;

 signals:
  void tabSelected(int index);
  void tabCloseRequested(int index);
  // Right-click on a tab: the window shows its shared tab context menu.
  void tabContextMenuRequested(int index, QPoint globalPosition);
  // A tab is being dragged inside or out of the panel (auto-hide holds).
  void tabDragActiveChanged(bool active);
  // The pointer rests on a tab row (shown after a short delay, as on the
  // horizontal tab strip) / left it: the window shows the same hover card
  // (title, site, state, memory) for the tab at `index`.
  void tabHovered(int index, QPoint globalPosition, QRect globalRowRect);
  void tabHoverLeave();
  void tabMoved(int from, int to);
  // A folder header was clicked / right-clicked (the window owns the state).
  void groupCollapseToggled(const QUuid &groupId);
  void groupContextMenuRequested(const QUuid &groupId, QPoint globalPosition);
  // A drop asks the tab to join a group; a null id: to leave its group.
  void tabGroupDropRequested(int tabIndex, const QUuid &groupId);
  // A tab row dropped on the pinned grid (pinned true) or a pinned tab's icon
  // dropped on the tab list (pinned false).
  void tabPinDropRequested(int tabIndex, bool pinned);
  void tabDetachRequested(int index, QPoint globalPosition);
  void tabTransferRequested(BrowserSidePanel *source, int sourceIndex, int targetIndex);
  void newTabRequested();
  void bookmarksRequested();
  void quickAccessActivated(const QUrl &url);
  void bookmarkActivated(const QUrl &url, bool newTab);
  void quickAccessRemoveRequested(const QUrl &url);
  void historyRequested();
  void settingsRequested();
  // The pin toggle was clicked (the window flips the shared preference).
  void pinToggleRequested();

 private:
  void setupUi();
  void updateStyles();

  void updatePinButton();
  // Row visibility: hidden tabs, and tabs of a collapsed folder except the
  // active one.
  void applyRowVisibility();
  QWidget *createGroupHeader(const SidePanelGroupInfo &group, int tabCount);
  void updateCardShape();
  void reflowFeatureControls();
  bool tabRowEvent(QWidget *row, QEvent *event);
  void emitTabHover();
  void endTabHover();
  void suspendTabHoverForRebuild();
  void resumeTabHover();

  QWidget *topBar_ = nullptr;
  QHBoxLayout *topLayout_ = nullptr;
  QWidget *navigationRow_ = nullptr;
  QHBoxLayout *navigationLayout_ = nullptr;
  QWidget *addressRow_ = nullptr;
  QHBoxLayout *addressLayout_ = nullptr;
  QWidget *featureRow_ = nullptr;
  QGridLayout *featureLayout_ = nullptr;
  QList<QPointer<QWidget>> featureControls_;
  bool featureReflowQueued_ = false;
  QToolButton *pinButton_ = nullptr;
  QList<QWidget *> chromeControls_;
  bool pinned_ = false;
  NewTabBackdrop backdrop_;
  QPointer<QWidget> pageArea_;
  QPixmap backdropCache_;
  QString backdropCacheKey_;
  bool onRight_ = false;
  QLabel *tabsHeader_ = nullptr;
  QToolButton *newTabButton_ = nullptr;
  SidePanelTabList *tabList_ = nullptr;
  SidePanelQuickAccessWidget *quickAccess_ = nullptr;
  SidePanelBookmarksWidget *bookmarks_ = nullptr;
  bool bookmarksEnabled_ = true;
  bool bookmarksHaveRoots_ = false;

  QToolButton *bookmarksButton_ = nullptr;
  QToolButton *historyButton_ = nullptr;
  QToolButton *settingsButton_ = nullptr;

  int activeIndex_ = -1;
  bool updating_ = false;
  QVector<SidePanelGroupInfo> groups_;
  QVector<int> tabRows_;  // tab index -> list row (header rows are not tabs)

  QTimer *hoverTimer_ = nullptr;
  QPointer<QWidget> hoverRow_;
  bool hoverCardActive_ = false;
  // A hover carried across a rebuild of the rows (see suspendTabHoverForRebuild).
  struct HoverResume {
    bool queued = false;
    bool showing = false;
    qulonglong id = 0;
    int index = -1;
    int remainingMs = -1;
  };
  HoverResume hoverResume_;
};

} // namespace dalinira::layout
