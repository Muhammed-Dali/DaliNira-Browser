#include "side_panel_icon_strip.h"

#include "browser_layout.h"
#include "core/browser_icons.h"
#include "desktop_tabs/tab_appearance.h"
#include "theme_catalog.h"

#include <QDynamicPropertyChangeEvent>
#include <QEvent>

#include <QFrame>
#include <algorithm>
#include <QHash>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QToolButton>
#include <QVBoxLayout>

namespace dalinira::layout {

QVector<SidePanelStripItem> iconStripItems(const QVector<SidePanelTabInfo> &rows, const QVector<bool> &inPinGrid,
                                           int activeIndex, const QVector<SidePanelGroupInfo> &groups) {
  const auto pinGrid = [&](int i) { return i < inPinGrid.size() && inPinGrid[i]; };
  const auto item = [&](int i, bool pinned) {
    SidePanelStripItem entry;
    entry.tabIndex = i;
    entry.icon = rows[i].icon;
    entry.title = rows[i].title;
    entry.active = i == activeIndex;
    entry.pinned = pinned;
    entry.groupId = rows[i].groupId;
    return entry;
  };
  QVector<SidePanelStripItem> out;
  for (int i = 0; i < rows.size(); ++i)
    if (pinGrid(i)) out.append(item(i, true));

  QHash<QUuid, SidePanelGroupInfo> closed;
  for (const auto &group : groups)
    if (group.collapsed && !group.id.isNull()) closed.insert(group.id, group);
  QSet<QUuid> folderShown;
  for (int i = 0; i < rows.size(); ++i) {
    if (pinGrid(i) || rows[i].hidden) continue;
    const auto folder = closed.constFind(rows[i].groupId);
    if (folder == closed.constEnd()) {
      out.append(item(i, false));
      continue;
    }
    if (folderShown.contains(folder->id)) continue;
    folderShown.insert(folder->id);
    SidePanelStripItem entry;
    entry.title = folder->name;
    entry.groupId = folder->id;
    entry.groupColor = folder->color;
    entry.icon = BrowserIcons::tintedIcon(BrowserIcon::Folder, folder->color, folder->color, folder->color);
    out.append(entry);
    // The active tab of a closed folder stays in sight, as in the panel.
    for (int j = i; j < rows.size(); ++j)
      if (j == activeIndex && !pinGrid(j) && !rows[j].hidden && rows[j].groupId == folder->id)
        out.append(item(j, false));
  }
  return out;
}

SidePanelIconStrip::SidePanelIconStrip(QWidget *parent) : QWidget(parent) {
  setObjectName(QStringLiteral("sidePanelIconStrip"));
  setAttribute(Qt::WA_StyledBackground);
  setFixedWidth(kWidth);
  setMouseTracking(true);
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 6, 0, 6);
  layout->setSpacing(0);
  scroll_ = new QScrollArea(this);
  scroll_->setObjectName(QStringLiteral("sidePanelIconStripScroll"));
  scroll_->setFrameShape(QFrame::NoFrame);
  scroll_->setWidgetResizable(true);
  scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  scroll_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);  // the wheel still scrolls
  content_ = new QWidget(scroll_);
  content_->setObjectName(QStringLiteral("sidePanelIconStripContent"));
  column_ = new QVBoxLayout(content_);
  column_->setContentsMargins(0, 0, 0, 0);
  column_->setSpacing(4);
  column_->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
  scroll_->setWidget(content_);
  // Moves over the icons reach the layout controller (it waits for the
  // pointer to rest before revealing the panel).
  content_->setMouseTracking(true);
  scroll_->viewport()->setMouseTracking(true);
  layout->addWidget(scroll_);
  refreshAppearance();
}

void SidePanelIconStrip::setItems(const QVector<SidePanelStripItem> &items) {
  // deleteLater: a button may be the sender of the click that changed the
  // tabs. Until then the old ones are hidden and nameless.
  while (QLayoutItem *old = column_->takeAt(0)) {
    if (QWidget *widget = old->widget()) {
      widget->hide();
      widget->setObjectName(QString());
      widget->deleteLater();
    }
    delete old;
  }
  const bool hasPinned = std::any_of(items.cbegin(), items.cend(), [](const auto &i) { return i.pinned; });
  const bool hasOthers = std::any_of(items.cbegin(), items.cend(), [](const auto &i) { return !i.pinned; });
  bool separated = false;
  for (const SidePanelStripItem &entry : items) {
    if (hasPinned && hasOthers && !entry.pinned && !separated) {
      auto *line = new QFrame(content_);
      line->setObjectName(QStringLiteral("sidePanelIconStripSeparator"));
      line->setFixedSize(24, 1);
      column_->addWidget(line, 0, Qt::AlignHCenter);
      separated = true;
    }
    auto *button = new QToolButton(content_);
    button->setObjectName(QStringLiteral("sidePanelIconStripButton"));
    button->setProperty("tabIndex", entry.tabIndex);
    button->setProperty("active", entry.active);
    button->setIcon(entry.icon.isNull() ? BrowserIcons::icon(BrowserIcon::Website) : entry.icon);
    button->setIconSize(QSize(18, 18));
    button->setFixedSize(34, 34);
    button->setToolTip(entry.title);
    button->setAccessibleName(entry.title);
    button->setFocusPolicy(Qt::NoFocus);
    button->setAutoRaise(true);
    button->setMouseTracking(true);
    const int index = entry.tabIndex;
    if (index >= 0)
      connect(button, &QToolButton::clicked, this, [this, index] { emit tabSelected(index); });
    column_->addWidget(button, 0, Qt::AlignHCenter);
  }
}

void SidePanelIconStrip::setTabIcon(int tabIndex, const QIcon &icon) {
  for (QToolButton *button : content_->findChildren<QToolButton *>(QStringLiteral("sidePanelIconStripButton")))
    if (button->property("tabIndex").toInt() == tabIndex && tabIndex >= 0) button->setIcon(icon);
}

bool SidePanelIconStrip::event(QEvent *event) {
  if (event->type() == QEvent::DynamicPropertyChange &&
      static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName() == "panelOnRight")
    refreshAppearance();
  return QWidget::event(event);
}

void SidePanelIconStrip::refreshAppearance() {
  const bool dark = isDarkAppearance(currentAppearanceTheme());
  // The active tab: a 3 px accent line on the strip's outer (window) edge.
  const QString accent = dalinira::theme::resolveActiveTheme(!dark).accent.name();
  const QString edge = property("panelOnRight").toBool() ? QStringLiteral("right") : QStringLiteral("left");
  const QString activeLine = QStringLiteral(
      "#sidePanelIconStripButton[active=\"true\"] { border-%1:3px solid %2; border-top-%1-radius:0;"
      "  border-bottom-%1-radius:0; }").arg(edge, accent);
  const QString square = desktop_tabs::squareTabsChosen() ? QStringLiteral("#sidePanelIconStripButton { border-radius:0; }")
                                                          : QString();
  setStyleSheet((dark ? QStringLiteral(
      "#sidePanelIconStrip { background-color:rgba(6, 8, 11, 0.93); border-left:1px solid rgba(255,255,255,0.07);"
      "  border-right:1px solid rgba(255,255,255,0.07); }"
      "#sidePanelIconStripScroll, #sidePanelIconStripContent { background:transparent; }"
      "#sidePanelIconStripButton { background:transparent; border:none; border-radius:8px; }"
      "#sidePanelIconStripButton:hover { background:rgba(255,255,255,0.10); }"
      "#sidePanelIconStripButton[active=\"true\"] { background:rgba(255,255,255,0.16); }"
      "#sidePanelIconStripSeparator { background:rgba(255,255,255,0.14); }")
                       : QStringLiteral(
      "#sidePanelIconStrip { background-color:rgba(243, 246, 250, 0.96); border-left:1px solid rgba(0,0,0,0.08);"
      "  border-right:1px solid rgba(0,0,0,0.08); }"
      "#sidePanelIconStripScroll, #sidePanelIconStripContent { background:transparent; }"
      "#sidePanelIconStripButton { background:transparent; border:none; border-radius:8px; }"
      "#sidePanelIconStripButton:hover { background:rgba(0,0,0,0.07); }"
      "#sidePanelIconStripButton[active=\"true\"] { background:rgba(0,0,0,0.12); }"
      "#sidePanelIconStripSeparator { background:rgba(0,0,0,0.14); }")) + square + activeLine);
}

}  // namespace dalinira::layout
