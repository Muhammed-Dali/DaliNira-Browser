#include <QApplication>
#include <QIcon>
#include <QImage>
#include <QPixmap>
#include <QPalette>
#include <QWidget>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdlib>
#include <iostream>

#include "tab_throbber.h"

void testStartAndFinishLoading() {
  QWidget view;  // any tab page object
  QObject owner;
  TabThrobber &throbber = TabThrobber::instance();

  assert(!throbber.isLoading(&view));
  throbber.startLoading(&view, &owner);

  assert(throbber.isLoading(&view));
  assert(throbber.isTimerActive());

  throbber.finishLoading(&view, true);
  assert(!throbber.isLoading(&view));
  assert(!throbber.isTimerActive());
  std::cout << "[PASS] testStartAndFinishLoading" << std::endl;
}

void testImmediateActivation() {
  QWidget view;  // any tab page object
  QObject owner;
  TabThrobber &throbber = TabThrobber::instance();

  throbber.startLoading(&view, &owner);

  assert(throbber.isLoading(&view));
  assert(throbber.isThrobberVisible(&view)); // Even fast reloads animate immediately

  throbber.finishLoading(&view, true);
  assert(!throbber.isThrobberVisible(&view));
  std::cout << "[PASS] testImmediateActivation" << std::endl;
}

void testCacheFaviconDuringLoad() {
  QWidget view;  // any tab page object
  QObject owner;
  TabThrobber &throbber = TabThrobber::instance();

  throbber.startLoading(&view, &owner);

  QPixmap px(16, 16);
  px.fill(Qt::red);
  const QIcon favicon(px);

  throbber.cacheFavicon(&view, favicon);
  assert(throbber.isLoading(&view));
  assert(!throbber.cachedFavicon(&view).isNull());

  throbber.finishLoading(&view, true);
  assert(!throbber.isLoading(&view));
  std::cout << "[PASS] testCacheFaviconDuringLoad" << std::endl;
}

void testOwnerUpdate() {
  QWidget view;  // any tab page object
  QObject owner1;
  QObject owner2;
  TabThrobber &throbber = TabThrobber::instance();

  throbber.startLoading(&view, &owner1);
  throbber.updateOwner(&view, &owner2);

  assert(throbber.isLoading(&view));
  throbber.finishLoading(&view, true);
  std::cout << "[PASS] testOwnerUpdate" << std::endl;
}

void testRenderThrobberIcon() {
  QPalette palette;
  const QIcon activeIcon = TabThrobber::renderThrobberIcon(5, palette, true, 1.0);
  const QIcon inactiveIcon = TabThrobber::renderThrobberIcon(5, palette, false, 2.0);

  assert(!activeIcon.isNull());
  assert(!inactiveIcon.isNull());
  assert(!activeIcon.pixmap(16, 16).isNull());
  assert(!inactiveIcon.pixmap(32, 32).isNull());

  std::cout << "[PASS] testRenderThrobberIcon" << std::endl;
}

// Chrome's loading look for a known page: the favicon stays (smaller) in the
// centre and the arc spins as a ring around it; no icon keeps the plain arc.
void testRenderThrobberAroundFavicon() {
  QPalette palette;
  const QColor stroke(QStringLiteral("#1a73e8"));
  palette.setColor(QPalette::Highlight, stroke);
  palette.setColor(QPalette::WindowText, Qt::black);
  QPixmap red(32, 32);
  red.fill(QColor(255, 0, 0));
  const QIcon favicon(red);

  for (const qreal dpr : {1.0, 2.0}) {
    const int device = static_cast<int>(16 * dpr);
    const QImage plain = TabThrobber::renderThrobberIcon(0, palette, true, dpr, 16)
                             .pixmap(QSize(16, 16), dpr).toImage();
    assert(plain.width() == device);
    // Without a centre icon the drawing is unchanged: an empty middle.
    assert(plain.pixelColor(device / 2, device / 2).alpha() == 0);

    bool ringSeen = false;
    for (int frame = 0; frame < 48; ++frame) {
      const QIcon icon = TabThrobber::renderThrobberIcon(frame, palette, true, dpr, 16, favicon);
      assert(!icon.isNull());
      const QImage image = icon.pixmap(QSize(16, 16), dpr).toImage();
      assert(image.width() == device && image.height() == device);
      // The favicon fills the centre, in its own colour.
      const QColor centre = image.pixelColor(device / 2, device / 2);
      assert(centre.red() == 255 && centre.green() == 0 && centre.blue() == 0 && centre.alpha() == 255);
      // 10/16 of the size: the favicon ends inside the ring, a clear gap between.
      assert(image.pixelColor(device / 2, static_cast<int>(2 * dpr)).alpha() == 0);
      assert(image.pixelColor(static_cast<int>(2 * dpr), device / 2).alpha() == 0);
      // The ring runs at the outer edge (top centre: the arc's start point).
      // The 1.5 px stroke's outer edge curves through the top pixel row, so
      // that pixel is almost (not exactly) opaque: compare with a tolerance.
      const QColor top = image.pixelColor(device / 2, 0);
      if (top.alpha() >= 192 && std::abs(top.red() - stroke.red()) <= 12 &&
          std::abs(top.green() - stroke.green()) <= 12 && std::abs(top.blue() - stroke.blue()) <= 12)
        ringSeen = true;
    }
    if (!ringSeen) {
      const QColor top = TabThrobber::renderThrobberIcon(0, palette, true, dpr, 16, favicon)
                             .pixmap(QSize(16, 16), dpr).toImage().pixelColor(device / 2, 0);
      std::cout << "[FAIL] ring pixel at dpr " << dpr << ": " << top.name(QColor::HexArgb).toStdString() << std::endl;
    }
    assert(ringSeen);
  }
  std::cout << "[PASS] testRenderThrobberAroundFavicon" << std::endl;
}

int main(int argc, char *argv[]) {
  QApplication app(argc, argv);

  testStartAndFinishLoading();
  testImmediateActivation();
  testCacheFaviconDuringLoad();
  testOwnerUpdate();
  {
    QObject view, other, owner;
    auto &throbber = TabThrobber::instance();
    throbber.startLoading(&view, &owner);
    QPixmap px(16, 16); px.fill(Qt::yellow);
    throbber.cacheFavicon(&view, QIcon(px));
    throbber.startLoading(&view, &owner); // redirect/replacement without an idle gap
    assert(throbber.isThrobberVisible(&view));
    assert(throbber.cachedFavicon(&view).isNull());
    throbber.cacheFavicon(&view, QIcon(px));
    throbber.cacheFavicon(&view, QIcon()); // next document reports no icon
    assert(throbber.cachedFavicon(&view).isNull());
    throbber.startLoading(&other, &owner);
    throbber.finishLoading(&view, false);
    assert(!throbber.isThrobberVisible(&view));
    assert(throbber.isThrobberVisible(&other) && throbber.isTimerActive());
    throbber.removeView(&other);
    assert(!throbber.isTimerActive());
    auto *destroyed = new QObject;
    throbber.startLoading(destroyed, &owner);
    delete destroyed;
    assert(!throbber.isTimerActive());
    std::cout << "[PASS] replacement, no-icon, failure, multiple tabs and destruction" << std::endl;
  }
  testRenderThrobberIcon();
  testRenderThrobberAroundFavicon();

  std::cout << "All TabThrobber tests passed!" << std::endl;
  return 0;
}
