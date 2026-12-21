#include "tiling/tile_layout.h"

#include <QtMath>
#include <algorithm>

namespace dalinira::tiling {

namespace {

TileLayout effectiveLayout(TileLayout layout, int count) {
  return layout == TileLayout::Grid && count < 3 ? TileLayout::Columns : layout;
}

int ratioCount(TileLayout layout, int count) {
  return layout == TileLayout::Grid ? 2 : std::max(0, count - 1);
}

bool validRatios(const QVector<double> &ratios, int expected) {
  if (ratios.size() != expected) return false;
  double previous = 0.0;
  for (double r : ratios) {
    if (!(r > previous) || !(r < 1.0)) return false;
    previous = r;
  }
  return true;
}

struct Segment {
  int start = 0;
  int length = 0;
};

// `n` segments of [start, start+length) with n-1 dividers of `divider` px
// between them, split at the cumulative `fractions` of the space left.
QVector<Segment> split(int start, int length, int n, const QVector<double> &fractions, int divider,
                       QVector<int> *dividerStarts) {
  const int avail = std::max(0, length - (n - 1) * divider);
  QVector<Segment> out;
  int previousEdge = 0;
  for (int i = 0; i < n; ++i) {
    const int edge = i == n - 1 ? avail : qRound(fractions.value(i) * avail);
    out.append({start + previousEdge + i * divider, edge - previousEdge});
    if (i < n - 1 && dividerStarts) dividerStarts->append(start + edge + i * divider);
    previousEdge = edge;
  }
  return out;
}

}  // namespace

QString layoutName(TileLayout layout) {
  switch (layout) {
    case TileLayout::Rows: return QStringLiteral("rows");
    case TileLayout::Grid: return QStringLiteral("grid");
    case TileLayout::Columns: break;
  }
  return QStringLiteral("columns");
}

std::optional<TileLayout> layoutFromName(const QString &name) {
  if (name == QLatin1String("columns")) return TileLayout::Columns;
  if (name == QLatin1String("rows")) return TileLayout::Rows;
  if (name == QLatin1String("grid")) return TileLayout::Grid;
  return std::nullopt;
}

bool ratiosValid(TileLayout layout, int count, const QVector<double> &ratios) {
  count = std::clamp(count, 1, kMaxTiles);
  layout = effectiveLayout(layout, count);
  return validRatios(ratios, ratioCount(layout, count));
}

QVector<double> defaultRatios(TileLayout layout, int count) {
  layout = effectiveLayout(layout, count);
  if (layout == TileLayout::Grid) return {0.5, 0.5};
  QVector<double> ratios;
  const int n = std::max(1, count);
  for (int i = 1; i < n; ++i) ratios.append(double(i) / n);
  return ratios;
}

TileRects computeTileRects(const QRect &area, TileLayout layout, int count, const QVector<double> &ratios,
                           int dividerWidth) {
  count = std::clamp(count, 1, kMaxTiles);
  layout = effectiveLayout(layout, count);
  const QVector<double> r = validRatios(ratios, ratioCount(layout, count)) ? ratios : defaultRatios(layout, count);
  TileRects out;
  if (layout == TileLayout::Grid) {
    QVector<int> columnDivider;
    QVector<int> rowDivider;
    const QVector<Segment> columns = split(area.x(), area.width(), 2, {r[0]}, dividerWidth, &columnDivider);
    const QVector<Segment> rows = split(area.y(), area.height(), 2, {r[1]}, dividerWidth, &rowDivider);
    const auto cell = [&](int column, int row) {
      return QRect(columns[column].start, rows[row].start, columns[column].length, rows[row].length);
    };
    out.dividers.append(QRect(columnDivider[0], area.y(), dividerWidth, area.height()));
    if (count == 4) {
      out.tiles = {cell(0, 0), cell(1, 0), cell(0, 1), cell(1, 1)};
      out.dividers.append(QRect(area.x(), rowDivider[0], area.width(), dividerWidth));
    } else {
      out.tiles = {QRect(columns[0].start, area.y(), columns[0].length, area.height()), cell(1, 0), cell(1, 1)};
      out.dividers.append(QRect(columns[1].start, rowDivider[0], columns[1].length, dividerWidth));
    }
    return out;
  }
  const bool horizontal = layout == TileLayout::Columns;
  QVector<int> dividerStarts;
  const QVector<Segment> segments = horizontal ? split(area.x(), area.width(), count, r, dividerWidth, &dividerStarts)
                                               : split(area.y(), area.height(), count, r, dividerWidth, &dividerStarts);
  for (const Segment &s : segments)
    out.tiles.append(horizontal ? QRect(s.start, area.y(), s.length, area.height())
                                : QRect(area.x(), s.start, area.width(), s.length));
  for (int start : dividerStarts)
    out.dividers.append(horizontal ? QRect(start, area.y(), dividerWidth, area.height())
                                   : QRect(area.x(), start, area.width(), dividerWidth));
  return out;
}

QVector<double> dragDivider(const QRect &area, TileLayout layout, int count, const QVector<double> &ratios,
                            int dividerIndex, const QPoint &pos, int dividerWidth) {
  count = std::clamp(count, 1, kMaxTiles);
  layout = effectiveLayout(layout, count);
  QVector<double> r = validRatios(ratios, ratioCount(layout, count)) ? ratios : defaultRatios(layout, count);
  if (dividerIndex < 0 || dividerIndex >= r.size()) return r;

  // The axis the divider moves on, and the run of fractions it sits in.
  const bool alongX = layout == TileLayout::Columns || (layout == TileLayout::Grid && dividerIndex == 0);
  const int length = alongX ? area.width() : area.height();
  const int offset = alongX ? pos.x() - area.x() : pos.y() - area.y();
  const int minimum = (alongX ? kMinTileWidth : kMinTileHeight) + 1;  // +1: rounding never undershoots
  const int n = layout == TileLayout::Grid ? 2 : count;
  const int index = layout == TileLayout::Grid ? 0 : dividerIndex;
  const int avail = length - (n - 1) * dividerWidth;
  if (avail <= 0) return r;

  QVector<double> run = layout == TileLayout::Grid ? QVector<double>{r[dividerIndex]} : r;
  const double edge = offset - dividerWidth / 2.0 - index * dividerWidth;
  const double minFraction = double(minimum) / avail;
  const double lower = (index == 0 ? 0.0 : run[index - 1]) + minFraction;
  const double upper = (index == run.size() - 1 ? 1.0 : run[index + 1]) - minFraction;
  double fraction = edge / avail;
  fraction = lower <= upper ? std::clamp(fraction, lower, upper) : (lower + upper) / 2.0;
  run[index] = fraction;
  if (!validRatios(run, run.size())) return r;  // too small to honour the minimum: unchanged
  if (layout == TileLayout::Grid) r[dividerIndex] = run[0];
  else r = run;
  return r;
}

bool removeTab(TileGroup &group, quint64 tabId) {
  const int index = group.tabIds.indexOf(tabId);
  if (index < 0) return group.tabIds.size() >= 2;
  group.tabIds.removeAt(index);
  if (group.activeTabId == tabId)
    group.activeTabId = group.tabIds.isEmpty() ? 0
                        : index < group.tabIds.size() ? group.tabIds[index]
                                                      : group.tabIds.last();
  group.layout = effectiveLayout(group.layout, group.tabIds.size());
  group.ratios = defaultRatios(group.layout, group.tabIds.size());
  return group.tabIds.size() >= 2;
}

TileDropTarget computeTileDropTarget(const QRect &area, const QPoint &pos, quint64 draggedTabId,
                                     quint64 currentTabId, const TileGroup *shownGroup, int dividerWidth) {
  TileDropTarget out;
  if (!area.isValid() || area.isEmpty() || !area.contains(pos) || draggedTabId == 0) return out;
  const double nx = double(pos.x() - area.x()) / std::max(1, area.width());
  const double ny = double(pos.y() - area.y()) / std::max(1, area.height());

  // No active tile group yet: split with the current tab on the nearest edge.
  if (!shownGroup) {
    if (currentTabId == 0 || currentTabId == draggedTabId) return out;
    const double dLeft = nx;
    const double dRight = 1.0 - nx;
    const double dTop = ny;
    const double dBottom = 1.0 - ny;
    int slot = 0;
    if (std::min(dLeft, dRight) <= std::min(dTop, dBottom)) {
      out.layout = TileLayout::Columns;
      if (dLeft <= dRight) {
        out.tabIds = {draggedTabId, currentTabId};
        slot = 0;
      } else {
        out.tabIds = {currentTabId, draggedTabId};
        slot = 1;
      }
    } else {
      out.layout = TileLayout::Rows;
      if (dTop <= dBottom) {
        out.tabIds = {draggedTabId, currentTabId};
        slot = 0;
      } else {
        out.tabIds = {currentTabId, draggedTabId};
        slot = 1;
      }
    }
    out.previewRect = computeTileRects(area, out.layout, 2, defaultRatios(out.layout, 2), dividerWidth).tiles.value(slot);
    out.valid = out.previewRect.isValid();
    return out;
  }

  // Dragging a tab already in the shown group swaps it with the hovered tile.
  const int fromSlot = shownGroup->tabIds.indexOf(draggedTabId);
  if (fromSlot >= 0) {
    const TileRects current =
        computeTileRects(area, shownGroup->layout, shownGroup->tabIds.size(), shownGroup->ratios, dividerWidth);
    int targetSlot = -1;
    for (int i = 0; i < current.tiles.size(); ++i) {
      if (current.tiles[i].contains(pos)) {
        targetSlot = i;
        break;
      }
    }
    if (targetSlot < 0 || targetSlot == fromSlot) return out;
    out.layout = shownGroup->layout;
    out.tabIds = shownGroup->tabIds;
    std::swap(out.tabIds[fromSlot], out.tabIds[targetSlot]);
    out.previewRect = current.tiles.value(targetSlot);
    out.valid = out.previewRect.isValid();
    return out;
  }

  // Adding a new tab to an existing group (2 -> 3 or 3 -> 4):
  // Side-by-side columns are only for the initial 2-tile split; 3 tiles always
  // form a 3-tile Grid (1 tall left + 2 stacked right) and 4 tiles always form
  // a 2x2 Grid (2 stacked left + 2 stacked right).
  const int count = shownGroup->tabIds.size();
  if (count < 2 || count >= kMaxTiles) return out;
  const int nextCount = count + 1;
  out.layout = TileLayout::Grid;
  int slot = 0;
  if (count == 2) {
    const quint64 t0 = shownGroup->tabIds[0];
    const quint64 t1 = shownGroup->tabIds[1];
    if (nx < 0.5) {
      out.tabIds = {draggedTabId, t0, t1};
      slot = 0;
    } else if (ny < 0.5) {
      out.tabIds = {t0, draggedTabId, t1};
      slot = 1;
    } else {
      out.tabIds = {t0, t1, draggedTabId};
      slot = 2;
    }
  } else {
    // 3 -> 4 tiles: 2x2 grid (2 stacked on the left, 2 stacked on the right).
    const quint64 t0 = shownGroup->tabIds[0];
    const quint64 t1 = shownGroup->tabIds[1];
    const quint64 t2 = shownGroup->tabIds[2];
    const int col = nx < 0.5 ? 0 : 1;
    const int row = ny < 0.5 ? 0 : 1;
    slot = row * 2 + col;
    if (slot == 0) out.tabIds = {draggedTabId, t1, t0, t2};
    else if (slot == 1) out.tabIds = {t0, draggedTabId, t2, t1};
    else if (slot == 2) out.tabIds = {t0, t1, draggedTabId, t2};
    else out.tabIds = {t0, t1, t2, draggedTabId};
  }
  out.previewRect =
      computeTileRects(area, out.layout, nextCount, defaultRatios(out.layout, nextCount), dividerWidth).tiles.value(slot);
  out.valid = out.previewRect.isValid();
  return out;
}

}  // namespace dalinira::tiling
