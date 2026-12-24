// The page cursor's image as handed to Qt: rows without padding, and the same
// picture, size on screen and hotspot as before.
#include "engine/gecko/wayland/gecko_wayland_cursor_image.h"

#include <QColor>
#include <QCoreApplication>

#include <iostream>

using dalinira::engine::wayland::cursorImageWithoutRowPadding;

namespace {
int failures = 0;
void check(bool ok, const char *what, int width = 0, int scale = 0) {
  if (ok) return;
  ++failures;
  std::cerr << "FAIL " << what << " (width " << width << ", scale " << scale << ")" << std::endl;
}
}  // namespace

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  for (const int scale : {1, 2, 3, 4, 5}) {
    for (const int logical : {1, 16, 24, 32, 48, 63, 64, 65, 96, 128, 200, 256}) {
      const int width = logical * scale;
      if (width > 256) continue;
      QImage image(width, 24 * scale, QImage::Format_ARGB32_Premultiplied);
      for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < width; ++x) image.setPixel(x, y, qRgba(x % 100, y % 100, 50, 200));
      const QImage result = cursorImageWithoutRowPadding(image, scale);
      // Qt's row: width * 4 rounded up to 256 bytes. Hyprland's: width * 4.
      check((result.width() * 4 + 255) / 256 * 256 == result.width() * 4, "a row has no padding", width, scale);
      check(result.width() % scale == 0, "the width is a multiple of the scale", width, scale);
      check(result.height() == image.height(), "the height is kept", width, scale);
      check(result.width() >= width && result.width() - width < 64 * scale, "no wider than needed", width, scale);
      check(result.copy(0, 0, width, image.height()) == image, "the cursor's pixels stay in place", width, scale);
      bool clear = true;
      for (int y = 0; y < result.height(); ++y)
        for (int x = width; x < result.width(); ++x) clear = clear && result.pixel(x, y) == 0;
      check(clear, "added pixels are transparent", width, scale);
    }
  }

  QImage opaque(24, 24, QImage::Format_RGB32);
  opaque.fill(Qt::red);
  const QImage widened = cursorImageWithoutRowPadding(opaque, 1);
  check(widened.size() == QSize(64, 24), "an opaque cursor is widened too");
  check(widened.pixelColor(23, 23) == QColor(Qt::red), "an opaque cursor keeps its pixels");
  check(widened.pixelColor(24, 0).alpha() == 0, "an opaque cursor gets no black block");

  QImage fitting(64, 64, QImage::Format_RGB32);
  fitting.fill(Qt::blue);
  check(cursorImageWithoutRowPadding(fitting, 1).cacheKey() == fitting.cacheKey(), "a fitting image is not copied");
  check(cursorImageWithoutRowPadding(QImage(), 1).isNull(), "an empty image stays empty");

  if (failures) return 1;
  std::cout << "PASS cursor rows without padding" << std::endl;
  return 0;
}
