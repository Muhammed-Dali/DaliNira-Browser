// Tab groups as folders in the side panel's tab list: header rows never shift
// the tab indices the panel reports, and a collapsed folder hides its tabs
// except the active one.
#include <QApplication>
#include <QListWidget>
#include <QMouseEvent>
#include <QToolButton>
#include <cstdlib>
#include <iostream>
#include "layout/browser_side_panel.h"

#define CHECK(c) do { if (!(c)) { std::cerr << "Failed at " << __LINE__ << ": " << #c << '\n'; std::_Exit(1); } } while (false)

using dalinira::layout::BrowserSidePanel;
using dalinira::layout::SidePanelGroupInfo;
using dalinira::layout::SidePanelTabInfo;

static void settle() { for (int i = 0; i < 6; ++i) QApplication::processEvents(); }

static QPoint rowCenter(QListWidget *list, int row) {
  return list->visualItemRect(list->item(row)).center();
}

static void click(QWidget *widget) {
  const QPointF p(widget->width() / 2.0, widget->height() / 2.0);
  QMouseEvent press(QEvent::MouseButtonPress, p, widget->mapToGlobal(p), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  QMouseEvent release(QEvent::MouseButtonRelease, p, widget->mapToGlobal(p), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(widget, &press);
  QApplication::sendEvent(widget, &release);
}

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  BrowserSidePanel panel;
  panel.resize(260, 700);
  panel.show();
  auto *list = panel.findChild<QListWidget *>(QStringLiteral("sidePanelTabList"));
  CHECK(list);
  const QUuid g = QUuid::createUuid();
  const QVector<SidePanelGroupInfo> groups{{g, QStringLiteral("İş"), QColor(QStringLiteral("#1a73e8")), false}};
  QVector<SidePanelTabInfo> tabs(4);
  for (int i = 0; i < 4; ++i) {
    tabs[i].id = 100 + i;
    tabs[i].title = QStringLiteral("T%1").arg(i);
  }
  tabs[1].groupId = g;
  tabs[2].groupId = g;

  int selected = -1, closed = -1, menu = -1;
  QUuid toggled, groupMenu;
  QObject::connect(&panel, &BrowserSidePanel::tabSelected, [&](int i) { selected = i; });
  QObject::connect(&panel, &BrowserSidePanel::tabCloseRequested, [&](int i) { closed = i; });
  QObject::connect(&panel, &BrowserSidePanel::tabContextMenuRequested, [&](int i, QPoint) { menu = i; });
  QObject::connect(&panel, &BrowserSidePanel::groupCollapseToggled, [&](const QUuid &id) { toggled = id; });
  QObject::connect(&panel, &BrowserSidePanel::groupContextMenuRequested, [&](const QUuid &id, QPoint) { groupMenu = id; });

  // T0, [header], T1, T2, T3.
  panel.setTabs(tabs, 0, groups);
  settle();
  CHECK(list->count() == 5);
  CHECK(panel.tabCount() == 4);
  CHECK(panel.tabIndexForRow(0) == 0);
  CHECK(panel.tabIndexForRow(1) == -1);
  CHECK(panel.tabIndexForRow(2) == 1);
  CHECK(panel.tabIndexForRow(4) == 3);
  CHECK(panel.rowForTabIndex(3) == 4);
  CHECK(panel.tabTitle(3) == QLatin1String("T3"));
  CHECK(!(list->item(1)->flags() & Qt::ItemIsSelectable));
  auto *header = list->itemWidget(list->item(1));
  CHECK(header && header->objectName() == QLatin1String("sidePanelGroupHeader"));

  // Every row action reports the tab index, not the row.
  list->setCurrentRow(4);
  CHECK(selected == 3);
  auto *close = list->itemWidget(list->item(3))->findChild<QToolButton *>(QStringLiteral("sidePanelTabClose"));
  CHECK(close);
  close->click();
  CHECK(closed == 2);
  emit list->customContextMenuRequested(rowCenter(list, 2));
  CHECK(menu == 1);
  emit list->customContextMenuRequested(rowCenter(list, 1));
  CHECK(groupMenu == g && menu == 1);
  click(header);
  CHECK(toggled == g);
  // A header is no tab: a press there starts no drag, and a release away from
  // it folds nothing. Events reach the list as in a real press on the header.
  {
    toggled = {};
    bool dragged = false;
    auto connection = QObject::connect(&panel, &BrowserSidePanel::tabDragActiveChanged, [&](bool on) { dragged |= on; });
    const QPointF start = rowCenter(list, 1);
    const QPointF away = rowCenter(list, 4);
    QMouseEvent press(QEvent::MouseButtonPress, start, list->viewport()->mapToGlobal(start), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QMouseEvent move(QEvent::MouseMove, away, list->viewport()->mapToGlobal(away), Qt::NoButton, Qt::LeftButton,
                     Qt::NoModifier);
    const QPointF inHeader = header->mapFrom(list->viewport(), away.toPoint());
    QMouseEvent release(QEvent::MouseButtonRelease, inHeader, list->viewport()->mapToGlobal(away), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(list->viewport(), &press);
    QApplication::sendEvent(list->viewport(), &move);
    QApplication::sendEvent(header, &release);
    CHECK(!dragged);
    CHECK(toggled.isNull());
    QObject::disconnect(connection);
  }

  // Collapsed: its tabs are hidden, except the active one.
  QVector<SidePanelGroupInfo> collapsed = groups;
  collapsed[0].collapsed = true;
  panel.setTabs(tabs, 0, collapsed);
  CHECK(list->count() == 5 && !list->item(1)->isHidden());
  CHECK(list->item(2)->isHidden() && list->item(3)->isHidden());
  panel.setActiveTab(2);
  CHECK(list->item(3)->isHidden() == false && list->item(2)->isHidden());
  panel.setActiveTab(3);
  CHECK(list->item(2)->isHidden() && list->item(3)->isHidden());
  CHECK(list->currentRow() == 4);

  // A group split by another tab (an old session) shows a header per run.
  QVector<SidePanelTabInfo> split = tabs;
  split[0].groupId = g;
  split[1].groupId = {};
  panel.setTabs(split, 0, groups);
  CHECK(list->count() == 6);
  CHECK(panel.tabIndexForRow(0) == -1 && panel.tabIndexForRow(1) == 0 && panel.tabIndexForRow(3) == -1);

  // Drops: into a folder (its header or one of its tabs), out of a folder (an
  // ungrouped row: leave, then move), inside one folder or outside all (move).
  QStringList events;
  QObject::connect(&panel, &BrowserSidePanel::tabGroupDropRequested, [&](int i, const QUuid &id) {
    events << QStringLiteral("group %1 %2").arg(i).arg(id.isNull() ? QStringLiteral("-") : QStringLiteral("G"));
  });
  QObject::connect(&panel, &BrowserSidePanel::tabMoved, [&](int from, int to) {
    events << QStringLiteral("move %1 %2").arg(from).arg(to);
  });
  const auto drop = [&](int from, int row) {
    events.clear();
    panel.requestTabDrop(from, row);
    return events.join(QLatin1Char(','));
  };
  panel.setTabs(tabs, 0, groups);  // T0, [G], T1, T2, T3
  CHECK(drop(0, 1) == QLatin1String("group 0 G"));          // onto the header
  CHECK(drop(3, 2) == QLatin1String("group 3 G"));          // onto a tab of the folder
  CHECK(drop(1, 4) == QLatin1String("group 1 -,move 1 3")); // out, onto T3
  CHECK(drop(1, 5) == QLatin1String("group 1 -,move 1 3")); // out, past the last row
  CHECK(drop(1, 3) == QLatin1String("move 1 2"));           // inside the folder
  CHECK(drop(0, 4) == QLatin1String("move 0 3"));           // both outside
  CHECK(drop(0, 0) == QString());                           // onto itself
  CHECK(drop(-1, 2) == QString() && drop(9, 2) == QString());

  // No groups: rows are tabs.
  panel.setTabs(tabs, 0);
  CHECK(list->count() == 4 && panel.tabIndexForRow(1) == 1);
  std::cout << "PASS folder rows, row/tab mapping, collapse with the active tab visible\n";

  // A click that slips a few pixels onto the next row (under the drag
  // distance) still selects the pressed tab, and the list takes focus.
  {
    settle();
    selected = -1;
    list->clearFocus();
    const QRect r2 = list->visualItemRect(list->item(2));
    const QPointF pressAt(r2.center().x(), r2.bottom() - 1);
    const QPointF releaseAt(r2.center().x(), r2.bottom() + 3);  // row 3, 4 px away
    CHECK(list->indexAt(releaseAt.toPoint()).row() == 3);
    QWidget *vp = list->viewport();
    QMouseEvent press(QEvent::MouseButtonPress, pressAt, vp->mapToGlobal(pressAt), Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, releaseAt, vp->mapToGlobal(releaseAt), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(vp, &press);
    QApplication::sendEvent(vp, &release);
    settle();
    CHECK(selected == 2);
    CHECK(list->hasFocus());
    std::cout << "PASS a click that slips onto the next row selects the pressed tab\n";
  }
  // A right-click opens the tab's menu only: it never switches to that tab
  // (Chrome, Vivaldi).
  {
    settle();
    selected = -1;
    const int before = list->currentRow();
    const QPointF at = list->visualItemRect(list->item(3)).center();
    CHECK(before != 3);
    QWidget *vp = list->viewport();
    QMouseEvent press(QEvent::MouseButtonPress, at, vp->mapToGlobal(at), Qt::RightButton, Qt::RightButton,
                      Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, at, vp->mapToGlobal(at), Qt::RightButton, Qt::NoButton,
                        Qt::NoModifier);
    QApplication::sendEvent(vp, &press);
    QApplication::sendEvent(vp, &release);
    settle();
    CHECK(selected == -1);
    CHECK(list->currentRow() == before);
    std::cout << "PASS a right-click never switches to the tab\n";
  }
  return 0;
}
