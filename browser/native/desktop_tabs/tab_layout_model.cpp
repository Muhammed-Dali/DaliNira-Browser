#include "tab_layout_model.h"

#include <algorithm>

namespace dalinira::desktop_tabs {

namespace {

// Another workspace's tabs take no room: the width math runs on the visible
// tabs only, and indices are mapped between the two lists.
struct VisibleTabs {
  QVector<TabModelItem> items;
  QVector<int> original;  // visible index -> item index
  bool any = false;       // some item is hidden
  // An item index to a visible index: a hidden item maps to the next visible
  // one (or the last); out of range stays out of range.
  int toVisible(int index, int count) const {
    if (index < 0) return -1;
    if (index >= count) return items.size();
    for (int v = 0; v < original.size(); ++v)
      if (original[v] >= index) return v;
    return std::max(0, static_cast<int>(original.size()) - 1);
  }
};

VisibleTabs visibleTabs(const QVector<TabModelItem> &items) {
  VisibleTabs view;
  for (int i = 0; i < items.size(); ++i) {
    if (items[i].hidden) {
      view.any = true;
      continue;
    }
    view.items.append(items[i]);
    view.original.append(i);
  }
  return view;
}

}  // namespace

TabLayoutModel::TabLayoutModel(LayoutMetrics metrics)
    : metrics_(metrics) {}

void TabLayoutModel::setMetrics(const LayoutMetrics &metrics) {
  metrics_ = metrics;
}

int TabLayoutModel::computeUnpinnedTabWidth(int availableWidth, int pinnedCount, int unpinnedCount) const {
  if (unpinnedCount <= 0) return metrics_.preferredTabWidth;

  const int reservedForPinned = pinnedCount * metrics_.pinnedTabWidth;
  const int reservedForNewTab = metrics_.newTabButtonWidth +
                                metrics_.newTabButtonGap + 4;
  const int usableWidth = std::max(0, availableWidth - reservedForPinned - reservedForNewTab);

  if (unpinnedCount == 1) {
    return std::clamp(usableWidth, metrics_.minTabWidth, metrics_.preferredTabWidth);
  }

  // Calculate width per unpinned tab
  const int computedWidth = usableWidth / unpinnedCount;
  return std::clamp(computedWidth, metrics_.minTabWidth, metrics_.preferredTabWidth);
}

int TabLayoutModel::computePreferredTotalWidth(const QVector<TabModelItem> &items) const {
  int total = 0;
  for (const auto &item : items) {
    if (item.hidden) continue;
    total += item.isPinned ? metrics_.pinnedTabWidth : metrics_.preferredTabWidth;
  }
  total += metrics_.newTabButtonWidth + metrics_.newTabButtonGap + 4;
  return total;
}

QVector<TabGeometry> TabLayoutModel::computeLayout(
    int availableWidth,
    const QVector<TabModelItem> &items,
    int activeIndex,
    int draggedIndex,
    int insertionSlot,
    std::optional<QPoint> draggedTabTopLeft,
    const QFont &font,
    int scrollOffset) const {
  QVector<TabGeometry> result;
  const int count = items.size();
  if (count <= 0) return result;

  if (const VisibleTabs view = visibleTabs(items); view.any) {
    const auto visibleIndex = [&](int index) {
      return index >= 0 && index < count && items[index].hidden ? -1 : view.toVisible(index, count);
    };
    const auto visible = computeLayout(availableWidth, view.items, visibleIndex(activeIndex),
                                       visibleIndex(draggedIndex), view.toVisible(insertionSlot, count),
                                       draggedTabTopLeft, font, scrollOffset);
    result.resize(count);
    // A hidden tab sits, empty, where the next visible tab starts.
    int nextLeft = visible.isEmpty() ? 0 : visible.last().logicalRect.right() + 1;
    for (int i = count - 1, v = static_cast<int>(visible.size()) - 1; i >= 0; --i) {
      auto &geom = result[i];
      if (v >= 0 && view.original[v] == i) {
        geom = visible[v--];
        geom.tabIndex = i;
        nextLeft = geom.logicalRect.left();
        continue;
      }
      geom.tabIndex = i;
      geom.tabId = items[i].tabId;
      geom.title = items[i].title;
      geom.icon = items[i].icon;
      geom.isPinned = items[i].isPinned;
      geom.isHidden = true;
      geom.logicalRect = geom.visualRect = QRect(nextLeft, 0, 0, metrics_.tabHeight);
    }
    return result;
  }

  result.resize(count);

  int pinnedCount = 0;
  for (const auto &item : items) {
    if (item.isPinned) ++pinnedCount;
  }
  const int unpinnedCount = count - pinnedCount;
  const int unpinnedWidth = computeUnpinnedTabWidth(availableWidth, pinnedCount, unpinnedCount);

  // If dragging in strip, calculate logical slots for all tabs
  // Sibling tabs shift around insertionSlot
  int currentX = 0;
  const int tabHeight = metrics_.tabHeight;

  // First pass: compute ideal logical slot rects
  QVector<QRect> slotRects(count);
  for (int slot = 0; slot < count; ++slot) {
    // Determine which item is nominally in this slot
    int itemWidth = metrics_.preferredTabWidth;
    // Pinned slots come first
    if (slot < pinnedCount) {
      itemWidth = metrics_.pinnedTabWidth;
    } else {
      itemWidth = unpinnedWidth;
    }

    // Pinned slots are fixed; unpinned slots scroll with the offset.
    const int shift = slot < pinnedCount ? 0 : scrollOffset;
    slotRects[slot] = QRect(currentX - shift, 0, itemWidth, tabHeight);
    currentX += itemWidth;
  }

  QFontMetrics fm(font);

  // Second pass: assign logicalRect and visualRect to each item
  const bool isDragging = (draggedIndex >= 0 && draggedIndex < count);
  const int targetSlot = (isDragging && insertionSlot >= 0 && insertionSlot < count)
                             ? insertionSlot
                             : draggedIndex;

  for (int i = 0; i < count; ++i) {
    auto &geom = result[i];
    geom.tabIndex = i;
    geom.tabId = items[i].tabId;
    geom.title = items[i].title;
    geom.icon = items[i].icon;
    geom.isPinned = items[i].isPinned;
    geom.isAudible = items[i].isAudible;
    geom.isRecording = items[i].isRecording;
    geom.isLoading = items[i].isLoading;
    geom.isSleeping = items[i].isSleeping;
    geom.isTor = items[i].isTor;
    geom.containerColor = items[i].containerColor;
    geom.isActive = (i == activeIndex);
    geom.isDragged = (i == draggedIndex);

    // Calculate ideal slot for item i
    int targetSlotForI = i;
    if (isDragging) {
      if (i == draggedIndex) {
        targetSlotForI = targetSlot;
      } else if (draggedIndex < targetSlot) {
        // Dragged moving right: items in (draggedIndex, targetSlot] shift left by 1
        if (i > draggedIndex && i <= targetSlot) {
          targetSlotForI = i - 1;
        }
      } else if (draggedIndex > targetSlot) {
        // Dragged moving left: items in [targetSlot, draggedIndex) shift right by 1
        if (i >= targetSlot && i < draggedIndex) {
          targetSlotForI = i + 1;
        }
      }
    }

    const int safeSlot = std::clamp(targetSlotForI, 0, count - 1);
    geom.logicalRect = slotRects[safeSlot];

    if (geom.isDragged && draggedTabTopLeft.has_value()) {
      geom.visualRect = QRect(draggedTabTopLeft.value(), QSize(slotRects[safeSlot].width(), tabHeight));
    } else {
      geom.visualRect = geom.logicalRect;
    }

    computeSubRects(geom, fm);
  }

  return result;
}

void TabLayoutModel::computeSubRects(TabGeometry &geom, const QFontMetrics &fm) const {
  Q_UNUSED(fm);
  const QRect r = geom.visualRect;
  if (r.isEmpty()) return;

  const int iconSize = metrics_.faviconSize;
  const int btnSize = metrics_.closeButtonSize;
  const int tabHeight = r.height();
  const int dy = metrics_.contentTopOffset;

  if (geom.isPinned) {
    // Pinned tab: centered favicon, no close button, no text
    const int iconX = r.left() + (r.width() - iconSize) / 2;
    const int iconY = r.top() + dy + (tabHeight - iconSize) / 2;
    geom.faviconRect = QRect(iconX, iconY, iconSize, iconSize);
    geom.closeButtonRect = QRect();
    geom.textRect = QRect();
    geom.audioIconRect = geom.isAudible || geom.isRecording ? QRect(r.right() - 14, r.top() + 4, 12, 12) : QRect();
    return;
  }

  // Normal tab
  int leftOffset = geom.isActive ? metrics_.activeContentLeftPadding
                                 : metrics_.inactiveContentLeftPadding;
  const int iconY = r.top() + dy + (tabHeight - iconSize) / 2;

  // Favicon
  geom.faviconRect = QRect(r.left() + leftOffset, iconY, iconSize, iconSize);
  leftOffset += iconSize + metrics_.faviconTitleSpacing;

  // Close button
  const int btnX = r.right() - btnSize - metrics_.closeButtonTrailingPadding;
  const int btnY = r.top() + dy + (tabHeight - btnSize) / 2;
  geom.closeButtonRect = QRect(btnX, btnY, btnSize, btnSize);

  // Audio indicator (if audible, reserved before close button)
  int rightReserved = btnSize + metrics_.closeButtonTrailingPadding + 4;
  if (geom.isAudible || geom.isRecording) {
    const int audioSize = 14;
    const int audioX = btnX - audioSize - 4;
    const int audioY = r.top() + dy + (tabHeight - audioSize) / 2;
    geom.audioIconRect = QRect(audioX, audioY, audioSize, audioSize);
    rightReserved += audioSize + 4;
  } else {
    geom.audioIconRect = QRect();
  }

  // Title text
  const int textWidth = std::max(0, r.width() - leftOffset - rightReserved);
  if (textWidth > 5) {
    geom.textRect = QRect(r.left() + leftOffset, r.top() + dy, textWidth, tabHeight);
  } else {
    geom.textRect = QRect();
  }
}

int TabLayoutModel::hitTestTabIndex(const QVector<TabGeometry> &geometries, const QPoint &point) const {
  // First check dragged tab if active
  for (const auto &g : geometries) {
    if (g.isHidden) continue;
    if (g.isDragged && g.visualRect.contains(point)) {
      return g.tabIndex;
    }
  }

  // Next check active tab (rendered on top)
  for (const auto &g : geometries) {
    if (g.isActive && !g.isHidden && !g.isDragged && g.visualRect.contains(point)) {
      return g.tabIndex;
    }
  }

  // Check from right to left
  for (int i = geometries.size() - 1; i >= 0; --i) {
    const auto &g = geometries[i];
    if (!g.isActive && !g.isHidden && !g.isDragged && g.visualRect.contains(point)) {
      return g.tabIndex;
    }
  }

  return -1;
}

bool TabLayoutModel::hitTestCloseButton(const TabGeometry &geometry, const QPoint &point) const {
  if (geometry.isPinned || geometry.closeButtonRect.isEmpty()) return false;
  const int margin = metrics_.closeButtonHitMargin;
  return geometry.closeButtonRect.adjusted(-margin, -margin, margin, margin)
      .contains(point);
}

int TabLayoutModel::computeInsertionSlot(
    int availableWidth,
    const QVector<TabModelItem> &items,
    int draggedIndex,
    const QPoint &draggedLocalPoint,
    int scrollOffset) const {
  const int count = items.size();
  if (const VisibleTabs view = visibleTabs(items); view.any) {
    if (draggedIndex < 0 || draggedIndex >= count || items[draggedIndex].hidden) return draggedIndex;
    const int slot = computeInsertionSlot(availableWidth, view.items, view.toVisible(draggedIndex, count),
                                          draggedLocalPoint, scrollOffset);
    return view.original.value(slot, draggedIndex);
  }
  if (count <= 1) return 0;

  int pinnedCount = 0;
  for (const auto &item : items) {
    if (item.isPinned) ++pinnedCount;
  }
  const int unpinnedCount = count - pinnedCount;
  const int unpinnedWidth = computeUnpinnedTabWidth(availableWidth, pinnedCount, unpinnedCount);

  // If the dragged tab is pinned, restrict insertion to pinned range [0, pinnedCount-1]
  const bool isPinned = (draggedIndex >= 0 && draggedIndex < count) ? items[draggedIndex].isPinned : false;
  const int minSlot = isPinned ? 0 : pinnedCount;
  const int maxSlot = isPinned ? std::max(0, pinnedCount - 1) : (count - 1);

  // Compute center X of each slot
  QVector<int> slotCenters(count);
  int currentX = 0;
  for (int s = 0; s < count; ++s) {
    const int itemWidth = (s < pinnedCount) ? metrics_.pinnedTabWidth : unpinnedWidth;
    slotCenters[s] = currentX + itemWidth / 2;
    currentX += itemWidth;
  }

  // Viewport x -> content x: pinned tabs are fixed, unpinned ones scrolled.
  int cursorX = draggedLocalPoint.x();
  if (cursorX >= pinnedCount * metrics_.pinnedTabWidth) cursorX += scrollOffset;

  // Find slot using midpoints between adjacent slot centers as transition boundaries
  int targetSlot = count - 1;
  for (int s = 0; s < count - 1; ++s) {
    const int transitionBoundary = (slotCenters[s] + slotCenters[s + 1]) / 2;
    if (cursorX < transitionBoundary) {
      targetSlot = s;
      break;
    }
  }

  return std::clamp(targetSlot, minSlot, maxSlot);
}

int TabLayoutModel::computeExternalInsertionIndex(
    int availableWidth,
    const QVector<TabModelItem> &items,
    bool draggedTabPinned,
    const QPoint &draggedLocalPoint,
    int scrollOffset) const {
  const int count = items.size();
  if (const VisibleTabs view = visibleTabs(items); view.any) {
    const int index = computeExternalInsertionIndex(availableWidth, view.items, draggedTabPinned,
                                                    draggedLocalPoint, scrollOffset);
    if (index < view.original.size()) return view.original[index];
    return view.original.isEmpty() ? count : view.original.last() + 1;
  }
  if (count == 0) return 0;

  int pinnedCount = 0;
  for (const auto &item : items) {
    if (item.isPinned) ++pinnedCount;
  }
  const int unpinnedCount = count - pinnedCount;
  const int unpinnedWidth = computeUnpinnedTabWidth(
      availableWidth, pinnedCount, unpinnedCount);
  const int minIndex = draggedTabPinned ? 0 : pinnedCount;
  const int maxIndex = draggedTabPinned ? pinnedCount : count;

  int cursorX = draggedLocalPoint.x();
  if (cursorX >= pinnedCount * metrics_.pinnedTabWidth) cursorX += scrollOffset;

  int currentX = 0;
  for (int slot = 0; slot < count; ++slot) {
    const int width = slot < pinnedCount ? metrics_.pinnedTabWidth
                                         : unpinnedWidth;
    if (cursorX < currentX + width / 2) {
      return std::clamp(slot, minIndex, maxIndex);
    }
    currentX += width;
  }
  return maxIndex;
}

namespace {
int countPinned(const QVector<TabModelItem> &items) {
  int pinned = 0;
  for (const auto &item : items) {
    if (item.isPinned && !item.hidden) ++pinned;
  }
  return pinned;
}
int countVisible(const QVector<TabModelItem> &items) {
  int visible = 0;
  for (const auto &item : items) {
    if (!item.hidden) ++visible;
  }
  return visible;
}
}  // namespace

int TabLayoutModel::computePinnedWidth(const QVector<TabModelItem> &items) const {
  return countPinned(items) * metrics_.pinnedTabWidth;
}

int TabLayoutModel::computeViewportWidth(int availableWidth, const QVector<TabModelItem> &items) const {
  const int reservedForNewTab = metrics_.newTabButtonWidth + metrics_.newTabButtonGap + 4;
  return std::max(0, availableWidth - computePinnedWidth(items) - reservedForNewTab);
}

int TabLayoutModel::computeContentWidth(int availableWidth, const QVector<TabModelItem> &items) const {
  const int pinned = countPinned(items);
  const int unpinned = countVisible(items) - pinned;
  if (unpinned <= 0) return 0;
  return unpinned * computeUnpinnedTabWidth(availableWidth, pinned, unpinned);
}

int TabLayoutModel::computeMaxScrollOffset(int availableWidth, const QVector<TabModelItem> &items) const {
  return std::max(0, computeContentWidth(availableWidth, items) - computeViewportWidth(availableWidth, items));
}

int TabLayoutModel::clampScrollOffset(int offset, int availableWidth, const QVector<TabModelItem> &items) const {
  return std::clamp(offset, 0, computeMaxScrollOffset(availableWidth, items));
}

int TabLayoutModel::computeRevealOffset(int availableWidth, const QVector<TabModelItem> &items,
                                        int activeIndex, int currentOffset, int margin) const {
  const int clamped = clampScrollOffset(currentOffset, availableWidth, items);
  if (const VisibleTabs view = visibleTabs(items); view.any) {
    if (activeIndex < 0 || activeIndex >= items.size() || items[activeIndex].hidden) return clamped;
    return computeRevealOffset(availableWidth, view.items, view.toVisible(activeIndex, items.size()),
                               currentOffset, margin);
  }
  const int pinned = countPinned(items);
  if (activeIndex < pinned || activeIndex >= items.size()) return clamped;  // fixed, or no tab

  const int unpinned = items.size() - pinned;
  const int width = computeUnpinnedTabWidth(availableWidth, pinned, unpinned);
  const int viewport = computeViewportWidth(availableWidth, items);
  const int left = (activeIndex - pinned) * width;
  const int right = left + width;
  const int content = unpinned * width;

  int offset = clamped;
  // Keep `margin` px of neighbour content next to the tab (the active tab's
  // shoulders and the edge fade), except at the very ends of the content.
  const int needRight = std::min(right + margin, content);
  const int needLeft = std::max(left - margin, 0);
  if (needRight > offset + viewport) offset = needRight - viewport;
  if (needLeft < offset) offset = needLeft;  // the tab's left edge wins when it cannot all fit
  return clampScrollOffset(offset, availableWidth, items);
}

void TabLayoutModel::applyVisualRect(
    TabGeometry &geometry, const QRect &visualRect, const QFont &font) const {
  geometry.visualRect = visualRect;
  geometry.closeButtonRect = {};
  geometry.faviconRect = {};
  geometry.audioIconRect = {};
  geometry.textRect = {};
  computeSubRects(geometry, QFontMetrics(font));
}

QRect TabLayoutModel::computeDetachBoundary(const QSize &stripSize) const {
  return QRect(0, 0, stripSize.width(), stripSize.height()).adjusted(
      -metrics_.horizontalMagnetism,
      -metrics_.verticalDetachThreshold,
      metrics_.horizontalMagnetism,
      metrics_.verticalDetachThreshold);
}

QRect TabLayoutModel::computeAttachBoundary(const QSize &stripSize) const {
  return QRect(0, 0, stripSize.width(), stripSize.height()).adjusted(
      -metrics_.attachMagnetism,
      -metrics_.attachMagnetism,
      metrics_.attachMagnetism,
      metrics_.attachMagnetism);
}

bool TabLayoutModel::isOutsideDetachBoundary(const QPoint &localPoint, const QSize &stripSize) const {
  const QRect boundary = computeDetachBoundary(stripSize);
  // Horizontal travel is reordering, never detaching. Only crossing the
  // expanded top/bottom edge transitions the session into detach.
  return localPoint.y() < boundary.top() || localPoint.y() > boundary.bottom();
}

QRect TabLayoutModel::computeNewTabButtonRect(int visualTabsRight, const QSize &stripSize) const {
  const int btnW = metrics_.newTabButtonWidth;
  const int btnH = metrics_.newTabButtonWidth;
  // After the last tab, but never past the strip's end: with more tabs than
  // fit, the "+" stays fully inside the strip and the tabs are clipped instead.
  constexpr int kTrailingMargin = 4;
  const int x = std::max(0, std::min(visualTabsRight + 1 + metrics_.newTabButtonGap,
                                     stripSize.width() - btnW - kTrailingMargin));
  // Level with the tabs' close buttons: the same content offset as the tabs.
  const int y = std::clamp((stripSize.height() - btnH) / 2 + metrics_.contentTopOffset, 0,
                           std::max(0, stripSize.height() - btnH));
  return QRect(x, y, btnW, btnH);
}

}  // namespace dalinira::desktop_tabs
