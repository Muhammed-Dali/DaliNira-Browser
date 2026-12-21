// Tab tiling, Task 1: tile rectangles, divider strips, divider drags and the
// tile group's tab removal rule. Pure geometry; no window, no engine.
#include <QRegion>
#include <QUuid>
#include <cstdlib>
#include <iostream>

#include "tiling/tile_layout.h"

#define CHECK(condition)                                                                    \
  do {                                                                                      \
    if (!(condition)) {                                                                     \
      std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #condition << std::endl; \
      std::_Exit(1);                                                                        \
    }                                                                                       \
  } while (false)

using namespace dalinira::tiling;

namespace {
// Tiles never overlap each other or a divider; tiles + dividers fill `area`.
bool fullCover(const QRect &area, const TileRects &r) {
  QRegion all;
  for (int i = 0; i < r.tiles.size(); ++i) {
    if (r.tiles[i].isEmpty() || !area.contains(r.tiles[i])) return false;
    for (int j = i + 1; j < r.tiles.size(); ++j)
      if (r.tiles[i].intersects(r.tiles[j])) return false;
    for (const QRect &d : r.dividers)
      if (r.tiles[i].intersects(d)) return false;
    all += r.tiles[i];
  }
  for (const QRect &d : r.dividers) {
    if (!area.contains(d)) return false;
    all += d;
  }
  return all == QRegion(area);
}
}  // namespace

int main() {
  // Names.
  CHECK(layoutName(TileLayout::Columns) == QLatin1String("columns"));
  CHECK(layoutName(TileLayout::Rows) == QLatin1String("rows"));
  CHECK(layoutName(TileLayout::Grid) == QLatin1String("grid"));
  CHECK(layoutFromName(QStringLiteral("grid")) == TileLayout::Grid);
  CHECK(layoutFromName(QStringLiteral("rows")) == TileLayout::Rows);
  CHECK(!layoutFromName(QStringLiteral("x")).has_value());
  std::cout << "PASS layout names" << std::endl;

  // columns 2 even
  {
    const QRect area(0, 0, 1006, 600);
    const TileRects r = computeTileRects(area, TileLayout::Columns, 2, defaultRatios(TileLayout::Columns, 2));
    CHECK(r.tiles.size() == 2 && r.dividers.size() == 1);
    CHECK(r.tiles[0] == QRect(0, 0, 500, 600));
    CHECK(r.tiles[1] == QRect(506, 0, 500, 600));
    CHECK(r.dividers[0] == QRect(500, 0, 6, 600));
  }
  // rows 3 even
  {
    const QRect area(0, 0, 800, 618);
    const TileRects r = computeTileRects(area, TileLayout::Rows, 3, defaultRatios(TileLayout::Rows, 3));
    CHECK(r.tiles.size() == 3 && r.dividers.size() == 2);
    for (const QRect &t : r.tiles) CHECK(t.height() == 202 && t.width() == 800);
    for (const QRect &d : r.dividers) CHECK(d.height() == 6 && d.width() == 800);
  }
  // grid 4
  {
    const QRect area(0, 0, 1006, 606);
    const TileRects r = computeTileRects(area, TileLayout::Grid, 4, defaultRatios(TileLayout::Grid, 4));
    CHECK(r.tiles.size() == 4 && r.dividers.size() == 2);
    CHECK(r.tiles[0] == QRect(0, 0, 500, 300));
    CHECK(r.tiles[1] == QRect(506, 0, 500, 300));
    CHECK(r.tiles[2] == QRect(0, 306, 500, 300));
    CHECK(r.tiles[3] == QRect(506, 306, 500, 300));
    CHECK(r.dividers[0] == QRect(500, 0, 6, 606));   // vertical, full height
    CHECK(r.dividers[1] == QRect(0, 300, 1006, 6));  // horizontal, full width
  }
  // grid 3: slot 0 = left column, slots 1-2 stacked on the right
  {
    const QRect area(0, 0, 1006, 606);
    const TileRects r = computeTileRects(area, TileLayout::Grid, 3, defaultRatios(TileLayout::Grid, 3));
    CHECK(r.tiles.size() == 3 && r.dividers.size() == 2);
    CHECK(r.tiles[0] == QRect(0, 0, 500, 606));
    CHECK(r.tiles[1] == QRect(506, 0, 500, 300));
    CHECK(r.tiles[2] == QRect(506, 306, 500, 300));
    CHECK(r.dividers[1] == QRect(506, 300, 500, 6));  // right column only
  }
  std::cout << "PASS rectangles: columns, rows, grid 4, grid 3" << std::endl;

  // Every layout x count x area: a full cover, offset areas included.
  for (const QRect &area : {QRect(0, 0, 1006, 606), QRect(40, 70, 1281, 733), QRect(3, 5, 640, 480)})
    for (TileLayout layout : {TileLayout::Columns, TileLayout::Rows, TileLayout::Grid})
      for (int count = 2; count <= kMaxTiles; ++count) {
        const TileRects r = computeTileRects(area, layout, count, defaultRatios(layout, count));
        CHECK(r.tiles.size() == count);
        CHECK(fullCover(area, r));
      }
  std::cout << "PASS full cover for every layout and count" << std::endl;

  // Divider drags clamp to the minimum tile size.
  {
    const QRect area(0, 0, 1006, 606);
    QVector<double> ratios = dragDivider(area, TileLayout::Columns, 2, defaultRatios(TileLayout::Columns, 2), 0,
                                         QPoint(600, 300));
    TileRects r = computeTileRects(area, TileLayout::Columns, 2, ratios);
    CHECK(r.tiles[0].width() > 500 && fullCover(area, r));
    ratios = dragDivider(area, TileLayout::Columns, 2, ratios, 0, QPoint(5000, 300));
    r = computeTileRects(area, TileLayout::Columns, 2, ratios);
    CHECK(r.tiles[1].width() >= kMinTileWidth && fullCover(area, r));
    ratios = dragDivider(area, TileLayout::Columns, 2, ratios, 0, QPoint(-5000, 300));
    r = computeTileRects(area, TileLayout::Columns, 2, ratios);
    CHECK(r.tiles[0].width() >= kMinTileWidth);
    // Rows 3: the second divider cannot pass the first.
    ratios = dragDivider(area, TileLayout::Rows, 3, defaultRatios(TileLayout::Rows, 3), 1, QPoint(10, 0));
    r = computeTileRects(area, TileLayout::Rows, 3, ratios);
    for (const QRect &t : r.tiles) CHECK(t.height() >= kMinTileHeight);
    CHECK(fullCover(area, r));
    // Grid: divider 1 is the row split.
    ratios = dragDivider(area, TileLayout::Grid, 4, defaultRatios(TileLayout::Grid, 4), 1, QPoint(300, 999));
    r = computeTileRects(area, TileLayout::Grid, 4, ratios);
    CHECK(r.tiles[2].height() >= kMinTileHeight && r.tiles[0].height() > 300);
    CHECK(r.tiles[0].width() == 500);  // column split untouched
  }
  std::cout << "PASS divider drags clamp to the minimum tile size" << std::endl;

  // Invalid input never breaks the cover.
  {
    const QRect area(0, 0, 1006, 606);
    TileRects r = computeTileRects(area, TileLayout::Columns, 2, {0.2, 0.3, 0.4});  // wrong length
    CHECK(r.tiles[0] == QRect(0, 0, 500, 606));
    r = computeTileRects(area, TileLayout::Rows, 3, {0.7, 0.2});  // unsorted
    CHECK(fullCover(area, r) && r.tiles[0].height() == r.tiles[1].height());
    r = computeTileRects(area, TileLayout::Columns, 2, {1.5});  // out of range
    CHECK(r.tiles[0].width() == 500);
    r = computeTileRects(area, TileLayout::Columns, 1, {});
    CHECK(r.tiles.size() == 1 && r.tiles[0] == area && r.dividers.isEmpty());
    r = computeTileRects(area, TileLayout::Grid, 5, {});
    CHECK(r.tiles.size() == kMaxTiles && fullCover(area, r));
    r = computeTileRects(area, TileLayout::Grid, 2, {});  // grid needs 3+: columns
    CHECK(r.tiles.size() == 2 && r.tiles[0] == QRect(0, 0, 500, 606));
  }
  std::cout << "PASS invalid input falls back to even splits" << std::endl;

  // removeTab
  {
    TileGroup g;
    g.id = QUuid::createUuid();
    g.layout = TileLayout::Columns;
    g.tabIds = {11, 22, 33};
    g.ratios = {0.2, 0.5};
    g.activeTabId = 22;
    CHECK(removeTab(g, 22));
    CHECK((g.tabIds == QVector<quint64>{11, 33}));
    CHECK(g.ratios == defaultRatios(TileLayout::Columns, 2));
    CHECK(g.activeTabId == 33);  // the next slot
    g.tabIds = {11, 22, 33};
    g.activeTabId = 33;
    CHECK(removeTab(g, 33));
    CHECK(g.activeTabId == 22);  // the last slot: the previous one
    g.activeTabId = 11;
    CHECK(!removeTab(g, 99) || g.tabIds.size() == 2);
    CHECK(g.activeTabId == 11);  // not the active one: unchanged
    CHECK(!removeTab(g, 22));     // 2 -> 1: the group ends
    // A grid group dropping to 2 becomes columns.
    TileGroup grid{QUuid::createUuid(), TileLayout::Grid, {1, 2, 3}, defaultRatios(TileLayout::Grid, 3), 1};
    CHECK(removeTab(grid, 3) && grid.layout == TileLayout::Columns);
  }
  std::cout << "PASS removeTab" << std::endl;

  // computeTileDropTarget (side-panel drag-to-tile drop zones)
  {
    const QRect area(0, 0, 1006, 606);
    // 1 -> 2: Left, Right, Top, Bottom by nearest edge
    auto left = computeTileDropTarget(area, QPoint(80, 303), 2, 1, nullptr);
    CHECK(left.valid && left.layout == TileLayout::Columns && (left.tabIds == QVector<quint64>{2, 1}));
    CHECK(left.previewRect == QRect(0, 0, 500, 606));
    auto right = computeTileDropTarget(area, QPoint(920, 303), 2, 1, nullptr);
    CHECK(right.valid && right.layout == TileLayout::Columns && (right.tabIds == QVector<quint64>{1, 2}));
    CHECK(right.previewRect == QRect(506, 0, 500, 606));
    auto top = computeTileDropTarget(area, QPoint(503, 40), 2, 1, nullptr);
    CHECK(top.valid && top.layout == TileLayout::Rows && (top.tabIds == QVector<quint64>{2, 1}));
    CHECK(top.previewRect == QRect(0, 0, 1006, 300));
    auto bottom = computeTileDropTarget(area, QPoint(503, 570), 2, 1, nullptr);
    CHECK(bottom.valid && bottom.layout == TileLayout::Rows && (bottom.tabIds == QVector<quint64>{1, 2}));
    CHECK(bottom.previewRect == QRect(0, 306, 1006, 300));
    // Dropping current tab onto itself is invalid
    CHECK(!computeTileDropTarget(area, QPoint(80, 303), 1, 1, nullptr).valid);

    // 2 -> 3 always forms a 3-tile Grid (1 tall left + 2 stacked right)
    TileGroup cols2{QUuid::createUuid(), TileLayout::Columns, {1, 2}, defaultRatios(TileLayout::Columns, 2), 1};
    auto g3Left = computeTileDropTarget(area, QPoint(100, 300), 3, 1, &cols2);
    CHECK(g3Left.valid && g3Left.layout == TileLayout::Grid && (g3Left.tabIds == QVector<quint64>{3, 1, 2}));
    CHECK(g3Left.previewRect == QRect(0, 0, 500, 606));
    auto g3TopRight = computeTileDropTarget(area, QPoint(900, 80), 3, 1, &cols2);
    CHECK(g3TopRight.valid && g3TopRight.layout == TileLayout::Grid && (g3TopRight.tabIds == QVector<quint64>{1, 3, 2}));
    CHECK(g3TopRight.previewRect == QRect(506, 0, 500, 300));
    auto g3BotRight = computeTileDropTarget(area, QPoint(900, 540), 3, 1, &cols2);
    CHECK(g3BotRight.valid && g3BotRight.layout == TileLayout::Grid && (g3BotRight.tabIds == QVector<quint64>{1, 2, 3}));
    CHECK(g3BotRight.previewRect == QRect(506, 306, 500, 300));

    // 3 -> 4 always forms a 2x2 Grid (2 stacked left, 2 stacked right)
    TileGroup grid3{QUuid::createUuid(), TileLayout::Grid, {1, 2, 3}, defaultRatios(TileLayout::Grid, 3), 1};
    auto g4TopLeft = computeTileDropTarget(area, QPoint(200, 100), 4, 1, &grid3);
    CHECK(g4TopLeft.valid && g4TopLeft.layout == TileLayout::Grid && (g4TopLeft.tabIds == QVector<quint64>{4, 2, 1, 3}));
    CHECK(g4TopLeft.previewRect == QRect(0, 0, 500, 300));
    auto g4TopRight = computeTileDropTarget(area, QPoint(800, 100), 4, 1, &grid3);
    CHECK(g4TopRight.valid && g4TopRight.layout == TileLayout::Grid && (g4TopRight.tabIds == QVector<quint64>{1, 4, 3, 2}));
    CHECK(g4TopRight.previewRect == QRect(506, 0, 500, 300));
    auto g4BotLeft = computeTileDropTarget(area, QPoint(200, 450), 4, 1, &grid3);
    CHECK(g4BotLeft.valid && g4BotLeft.layout == TileLayout::Grid && (g4BotLeft.tabIds == QVector<quint64>{1, 2, 4, 3}));
    CHECK(g4BotLeft.previewRect == QRect(0, 306, 500, 300));
    auto g4BotRight = computeTileDropTarget(area, QPoint(800, 450), 4, 1, &grid3);
    CHECK(g4BotRight.valid && g4BotRight.layout == TileLayout::Grid && (g4BotRight.tabIds == QVector<quint64>{1, 2, 3, 4}));
    CHECK(g4BotRight.previewRect == QRect(506, 306, 500, 300));
    // Even starting from 3 Columns, dropping a 4th tab forms a 2x2 Grid
    TileGroup cols3{QUuid::createUuid(), TileLayout::Columns, {1, 2, 3}, defaultRatios(TileLayout::Columns, 3), 1};
    auto g4FromCols = computeTileDropTarget(area, QPoint(800, 450), 4, 1, &cols3);
    CHECK(g4FromCols.valid && g4FromCols.layout == TileLayout::Grid && (g4FromCols.tabIds == QVector<quint64>{1, 2, 3, 4}));

    // Already in group: swaps with hovered tile, no-op on self
    auto swap = computeTileDropTarget(area, QPoint(800, 100), 1, 1, &grid3);
    CHECK(swap.valid && (swap.tabIds == QVector<quint64>{2, 1, 3}));
    CHECK(!computeTileDropTarget(area, QPoint(200, 300), 1, 1, &grid3).valid);

    // Full 4-tile group rejects external tab
    TileGroup grid4{QUuid::createUuid(), TileLayout::Grid, {1, 2, 3, 4}, defaultRatios(TileLayout::Grid, 4), 1};
    CHECK(!computeTileDropTarget(area, QPoint(200, 200), 5, 1, &grid4).valid);
  }
  std::cout << "PASS computeTileDropTarget" << std::endl;
  return 0;
}
