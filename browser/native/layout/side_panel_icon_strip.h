#pragma once

#include <QColor>
#include <QIcon>
#include <QPointer>
#include <QString>
#include <QUuid>
#include <QVector>
#include <QWidget>

#include "browser_side_panel.h"

class QScrollArea;
class QVBoxLayout;

namespace dalinira::layout {

// One icon of the side panel's icon strip: a tab, or a closed folder.
struct SidePanelStripItem {
  int tabIndex = -1;  // -1: a closed folder
  QIcon icon;
  QString title;
  bool active = false;
  bool pinned = false;
  QUuid groupId;
  QColor groupColor;
};

// The strip's icons from the panel's own rows. `rows` are the panel's
// projected rows (hidden: not shown as a row); `inPinGrid[i]` is true for a
// row the pinned grid shows instead. Pinned icons come first, in tab order;
// then the other shown tabs in tab order. A closed folder is one folder icon
// at its first tab, followed by its active tab, if any.
QVector<SidePanelStripItem> iconStripItems(const QVector<SidePanelTabInfo> &rows, const QVector<bool> &inPinGrid,
                                           int activeIndex, const QVector<SidePanelGroupInfo> &groups);

// The narrow strip that stays beside the page while the auto-hiding side
// panel is hidden ("show icons while hidden"): the open tabs' icons. The
// layout controller places and shows it; hovering it reveals the full panel.
class SidePanelIconStrip : public QWidget {
  Q_OBJECT
 public:
  static constexpr int kWidth = 48;

  explicit SidePanelIconStrip(QWidget *parent = nullptr);
  void setItems(const QVector<SidePanelStripItem> &items);
  // A loading frame (or the favicon again) for the strip's icon of a tab.
  void setTabIcon(int tabIndex, const QIcon &icon);
  // The appearance theme changed (light, dark). The dynamic property
  // "panelOnRight" (set by the layout controller) puts the active tab's
  // accent line on the strip's outer edge.
  void refreshAppearance();

 protected:
  bool event(QEvent *event) override;

 signals:
  void tabSelected(int index);

 private:
  QScrollArea *scroll_ = nullptr;
  QWidget *content_ = nullptr;
  QVBoxLayout *column_ = nullptr;
};

}  // namespace dalinira::layout
