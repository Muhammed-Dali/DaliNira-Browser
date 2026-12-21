// The side panel's icon strip (auto-hide, "show icons while hidden"): the
// preference, the item projection (pinned first, folders, hidden tabs) and
// the strip widget's buttons. Offscreen, no web engine.
#include "layout/browser_layout_controller.h"
#include "layout/browser_side_panel.h"
#include "layout/side_panel_icon_strip.h"
#include "layout/browser_layout.h"
#include "layout/theme_catalog.h"

#include <QPainter>
#include <QPixmap>

#include <QApplication>
#include <QFrame>
#include <QSettings>
#include <QTemporaryDir>
#include <QToolButton>

#include <cstdlib>
#include <iostream>

using namespace dalinira::layout;

#define CHECK(condition)                                                              \
  do {                                                                                \
    if (!(condition)) {                                                               \
      std::cerr << "Failed at " << __LINE__ << ": " #condition << std::endl;          \
      std::_Exit(1);                                                                  \
    }                                                                                 \
  } while (false)

namespace {

void preference() {
  QSettings().remove(QStringLiteral("browser/sidePanelIconStrip"));
  CHECK(!sidePanelIconStripEnabled());
  setSidePanelIconStripEnabled(true);
  CHECK(sidePanelIconStripEnabled());
  CHECK(QSettings().value(QStringLiteral("browser/sidePanelIconStrip")).toBool());
  setSidePanelIconStripEnabled(false);
  CHECK(!sidePanelIconStripEnabled());
  std::cout << "PASS the icon strip preference is off by default and persists\n";
}

QVector<SidePanelTabInfo> sampleRows(const QUuid &group) {
  QVector<SidePanelTabInfo> rows(5);
  for (int i = 0; i < rows.size(); ++i) {
    rows[i].id = static_cast<uint64_t>(i + 1);
    rows[i].title = QStringLiteral("Tab %1").arg(i);
  }
  rows[0].hidden = true;  // shown in the pinned grid
  rows[2].hidden = true;  // another workspace's tab
  rows[3].groupId = group;
  rows[4].groupId = group;
  return rows;
}

void items() {
  const QUuid group = QUuid::createUuid();
  const QVector<SidePanelGroupInfo> groups{{group, QStringLiteral("Work"), QColor(Qt::red), true}};
  const QVector<bool> inPinGrid{true, false, false, false, false};
  const auto list = iconStripItems(sampleRows(group), inPinGrid, 4, groups);
  CHECK(list.size() == 4);
  CHECK(list[0].tabIndex == 0 && list[0].pinned);
  CHECK(list[1].tabIndex == 1 && !list[1].pinned && !list[1].active);
  CHECK(list[2].tabIndex == -1 && list[2].groupId == group && list[2].groupColor == QColor(Qt::red));
  CHECK(list[3].tabIndex == 4 && list[3].active);
  // An open folder shows its tabs as they are.
  const QVector<SidePanelGroupInfo> open{{group, QStringLiteral("Work"), QColor(Qt::red), false}};
  const auto openList = iconStripItems(sampleRows(group), inPinGrid, 1, open);
  CHECK(openList.size() == 4);
  CHECK(openList[2].tabIndex == 3 && openList[3].tabIndex == 4 && openList[1].active);
  std::cout << "PASS strip items: pinned first, hidden tabs skipped, a closed folder is one icon\n";
}

QList<QToolButton *> buttons(SidePanelIconStrip &strip) {
  return strip.findChildren<QToolButton *>(QStringLiteral("sidePanelIconStripButton"));
}

QToolButton *buttonFor(SidePanelIconStrip &strip, int tabIndex) {
  for (QToolButton *button : buttons(strip))
    if (button->property("tabIndex").toInt() == tabIndex) return button;
  return nullptr;
}

void widget() {
  const QUuid group = QUuid::createUuid();
  const QVector<SidePanelGroupInfo> groups{{group, QStringLiteral("Work"), QColor(Qt::red), true}};
  SidePanelIconStrip strip;
  strip.resize(48, 400);
  strip.show();
  strip.setItems(iconStripItems(sampleRows(group), {true, false, false, false, false}, 4, groups));
  QApplication::processEvents();
  CHECK(buttons(strip).size() == 4);
  CHECK(strip.findChild<QFrame *>(QStringLiteral("sidePanelIconStripSeparator")));
  CHECK(strip.width() == 48);
  QToolButton *active = buttonFor(strip, 4);
  CHECK(active && active->property("active").toBool());
  CHECK(!buttonFor(strip, 1)->property("active").toBool());
  int selected = -100;
  QObject::connect(&strip, &SidePanelIconStrip::tabSelected, [&](int index) { selected = index; });
  buttonFor(strip, 1)->click();
  CHECK(selected == 1);
  selected = -100;
  buttonFor(strip, -1)->click();  // a folder: the hover opens the panel, the click does nothing
  CHECK(selected == -100);
  // Without pinned tabs there is nothing to separate.
  strip.setItems(iconStripItems(sampleRows(group), {false, false, false, false, false}, 1, {}));
  QApplication::processEvents();
  CHECK(buttons(strip).size() == 3);
  CHECK(!strip.findChild<QFrame *>(QStringLiteral("sidePanelIconStripSeparator")));
  std::cout << "PASS the strip shows one button per item and selects tabs\n";

  // A loading ring frame reaches the strip's icon of that tab.
  QPixmap frame(16, 16);
  frame.fill(Qt::magenta);
  const QIcon ring(frame);
  strip.setTabIcon(1, ring);
  CHECK(buttonFor(strip, 1)->icon().cacheKey() == ring.cacheKey());
  strip.setTabIcon(99, ring);  // no such tab: nothing happens
  std::cout << "PASS a loading frame updates the tab's strip icon\n";

  // The active tab has an accent line on the strip's outer edge.
  const QColor accent = dalinira::theme::resolveActiveTheme(
      !dalinira::layout::isDarkAppearance(dalinira::layout::currentAppearanceTheme())).accent;
  const auto near = [](const QColor &a, const QColor &b) {
    return std::abs(a.red() - b.red()) < 40 && std::abs(a.green() - b.green()) < 40 && std::abs(a.blue() - b.blue()) < 40;
  };
  const auto edgePixel = [](QToolButton *button, bool right) {
    const QImage image = button->grab().toImage();
    return image.pixelColor(right ? image.width() - 2 : 1, image.height() / 2);
  };
  QToolButton *activeButton = buttonFor(strip, 1);  // active in the last setItems
  QToolButton *other = buttonFor(strip, 3);  // row 0 is hidden in the last items
  CHECK(activeButton && other && activeButton->property("active").toBool());
  CHECK(near(edgePixel(activeButton, false), accent) && !near(edgePixel(other, false), accent));
  strip.setProperty("panelOnRight", true);
  QApplication::processEvents();
  CHECK(near(edgePixel(activeButton, true), accent) && !near(edgePixel(activeButton, false), accent));
  std::cout << "PASS the active tab's accent line on the outer edge\n";
}

}  // namespace

int main(int argc, char **argv) {
  QTemporaryDir config;
  qputenv("XDG_CONFIG_HOME", config.path().toUtf8());
  QApplication app(argc, argv);
  QCoreApplication::setOrganizationName(QStringLiteral("DaliNiraTest"));
  QCoreApplication::setApplicationName(QStringLiteral("SidePanelIconStrip"));
  preference();
  items();
  widget();
  std::cout << "side panel icon strip: all checks passed\n";
  return 0;
}
