#ifndef DALINIRA_TILING_TILE_LAYOUT_H_
#define DALINIRA_TILING_TILE_LAYOUT_H_

// Tab tiling: where each tiled page and each divider strip goes. Pure
// geometry, shared by the window's tile controller and its tests.

#include <QPoint>
#include <QRect>
#include <QString>
#include <QUuid>
#include <QVector>
#include <optional>

namespace dalinira::tiling {

constexpr int kMaxTiles = 4;
constexpr int kMinTileWidth = 200;
constexpr int kMinTileHeight = 150;
constexpr int kDividerWidth = 6;

enum class TileLayout { Columns, Rows, Grid };

QString layoutName(TileLayout layout);
std::optional<TileLayout> layoutFromName(const QString &name);

// One tiled set of a window's tabs. tabIds are in slot order. ratios:
// Columns/Rows = count-1 cumulative split fractions in (0,1); Grid =
// {columnSplit, rowSplit}.
struct TileGroup {
  QUuid id;
  TileLayout layout = TileLayout::Columns;
  QVector<quint64> tabIds;
  QVector<double> ratios;
  quint64 activeTabId = 0;
};

// Whether `ratios` fit `count` tiles of `layout` (sorted fractions in (0,1)).
bool ratiosValid(TileLayout layout, int count, const QVector<double> &ratios);

// Even splits for `count` tiles (Grid with fewer than 3 tiles is Columns).
QVector<double> defaultRatios(TileLayout layout, int count);

struct TileRects {
  QVector<QRect> tiles;     // slot order
  QVector<QRect> dividers;  // Columns/Rows: between slots i and i+1; Grid: {vertical, horizontal}
};

// count is clamped to 1..kMaxTiles; invalid ratios fall back to even splits.
// Tiles and dividers never overlap tiles and together fill `area`.
TileRects computeTileRects(const QRect &area, TileLayout layout, int count, const QVector<double> &ratios,
                           int dividerWidth = kDividerWidth);

// The ratios after divider `dividerIndex` is dragged to `pos` (its centre),
// clamped so no tile goes below kMinTileWidth x kMinTileHeight.
QVector<double> dragDivider(const QRect &area, TileLayout layout, int count, const QVector<double> &ratios,
                            int dividerIndex, const QPoint &pos, int dividerWidth = kDividerWidth);

// Removes a tab: ratios reset to even splits, the active tab moves to the
// tab now in its slot (the previous slot when it was last), a Grid of 2
// becomes Columns. Returns whether the group still has 2 or more tabs.
bool removeTab(TileGroup &group, quint64 tabId);

// Target of dropping a dragged tab onto `area` at `pos` (page coordinates).
struct TileDropTarget {
  bool valid = false;
  QRect previewRect;
  TileLayout layout = TileLayout::Columns;
  QVector<quint64> tabIds;
};

// Computes where dropping `draggedTabId` at `pos` inside `area` places it:
// - No shown group: splits with `currentTabId` into Left/Right (Columns) or
//   Top/Bottom (Rows) by nearest edge.
// - Shown group (2-3 tiles) without `draggedTabId`: inserts into the dropped
//   slot (Columns/Rows/Grid, up to kMaxTiles).
// - Shown group already containing `draggedTabId`: swaps with the hovered tile.
TileDropTarget computeTileDropTarget(const QRect &area, const QPoint &pos, quint64 draggedTabId,
                                     quint64 currentTabId, const TileGroup *shownGroup,
                                     int dividerWidth = kDividerWidth);

}  // namespace dalinira::tiling

#endif  // DALINIRA_TILING_TILE_LAYOUT_H_
