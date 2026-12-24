#ifndef DALINIRA_TILING_TILE_CONTROLLER_H_
#define DALINIRA_TILING_TILE_CONTROLLER_H_

// Tab tiling for one browser window: its tile groups, which one is shown,
// and the engine's set_tiling for it. The window plugs in through Host.

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QUuid>
#include <QVector>
#include <functional>
#include <optional>

#include "tiling/tile_layout.h"

class QWidget;

namespace dalinira::engine {
class GeckoSession;
}

namespace dalinira::tiling {

class TileOverlay;

class TileController : public QObject {
  Q_OBJECT
 public:
  struct Host {
    std::function<dalinira::engine::GeckoSession *()> session;
    std::function<QString()> windowId;                 // the window's host display window ("" without multi-window)
    std::function<QString(quint64 tabId)> hostTabId;   // "" when the tab has no live host tab
    std::function<quint64()> currentTab;
    std::function<void(quint64 tabId)> activateTab;    // makes it the window's current tab
    std::function<QWidget *()> pageArea;               // the widget the page fills
    std::function<bool()> allowed;                     // not private, not a web app window, setting on
    std::function<bool(quint64 tabId)> tileable;       // a Gecko web page tab (not Settings, not Tor)
  };

  explicit TileController(Host host, QObject *parent = nullptr);
  ~TileController() override;

  bool isAvailable() const;
  // 2..kMaxTiles tabs of this window; a tab in another group leaves it first.
  // Shows the new group with the current tab (or the first) active.
  std::optional<QUuid> tile(const QVector<quint64> &tabIds, TileLayout layout = TileLayout::Columns);
  // Adds a tab of this window to a group with fewer than kMaxTiles tabs (it
  // leaves any other group first); the group's active tile stays.
  bool addToGroup(const QUuid &groupId, quint64 tabId);
  // Tiles a newly created tab with the current tab (2: Columns) or appends it
  // to the shown group (3-4: Grid), activating it; send() waits for its host tab.
  bool openInTile(quint64 newTabId);
  void untile(const QUuid &groupId);
  void untileAll();
  void setLayout(const QUuid &groupId, TileLayout layout);
  // Restores a saved group as is (no activation); invalid groups are dropped.
  bool restoreGroup(const TileGroup &group);

  std::optional<QUuid> groupOf(quint64 tabId) const;
  const TileGroup *group(const QUuid &groupId) const;
  QVector<TileGroup> groups() const { return groups_; }
  std::optional<QUuid> shownGroup() const;
  // The group to save for the tab: its group, or the one that waits while
  // simple mode has tiling off; null: none.
  const TileGroup *savedGroupOf(quint64 tabId) const;

  // The window's current tab changed.
  void tabActivated(quint64 tabId);
  // The tab left this window (closed, moved, detached).
  void tabLeft(quint64 tabId);
  // Page (element) fullscreen of a tiled page: it fills the page area until 0.
  void setFullscreenTab(quint64 tabId);
  quint64 fullscreenTab() const { return fullscreenTab_; }
  // Moves the active tile to the next/previous slot of the shown group.
  void cycleActive(int step);

  // The page area in its own coordinates, and the active tile in it (the
  // whole area when nothing is tiled).
  QRect pageRect() const;
  QRect activeTileRect() const;
  QVector<QRect> dividerRects() const;
  // Drags divider `index` of the shown group to `pos` (page coordinates).
  void dragDivider(int index, const QPoint &pos);
  // Side-panel drag-to-tile: preview and apply dropping `tabId` at `pagePos`
  // (page coordinates).
  TileDropTarget dropTarget(quint64 tabId, const QPoint &pagePos) const;
  bool updateDropPreview(quint64 tabId, const QPoint &pagePos);
  void clearDropPreview();
  bool applyDrop(quint64 tabId, const QPoint &pagePos);

 signals:
  void groupsChanged();
  void activeTileChanged(quint64 tabId);

 private:
  bool eventFilter(QObject *watched, QEvent *event) override;
  TileGroup *mutableGroup(const QUuid &groupId);
  void removeFromGroups(quint64 tabId, bool resend);
  void show(const QUuid &groupId, quint64 activeTabId);
  void hide(quint64 activeTabId);
  void send();
  void sendOff(quint64 activeTabId);
  void watchPageArea();
  void placeOverlay();  // divider and active-frame strips, no IPC
  void connectSession();
  void onTileFocused(const QString &windowId, const QString &hostTabId);

  Host host_;
  QVector<TileGroup> groups_;
  QVector<TileGroup> parked_;  // simple mode: come back with tiling
  std::optional<QUuid> shown_;
  quint64 fullscreenTab_ = 0;
  bool activating_ = false;
  int sendRetries_ = 0;
  int rejectRetries_ = 0;  // reset when a group is shown  // inside host_.activateTab() from show()
  QPointer<QWidget> watchedArea_;
  QPointer<dalinira::engine::GeckoSession> connectedSession_;
  TileOverlay *overlay_ = nullptr;
};

}  // namespace dalinira::tiling

#endif  // DALINIRA_TILING_TILE_CONTROLLER_H_
