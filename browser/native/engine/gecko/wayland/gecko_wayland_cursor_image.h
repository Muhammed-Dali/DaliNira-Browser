#pragma once

#include <QImage>

#include <cstring>
#include <numeric>

namespace dalinira::engine::wayland {

// Qt 6.11+ aligns each row of a cursor's shared memory buffer to 256 bytes.
// Some compositors (Hyprland on NVIDIA) read the rows as width * 4 bytes, so
// any padding shears the cursor. A width of a multiple of 64 pixels leaves no
// padding whichever way the row is counted.
inline constexpr int kCursorWidthStep = 64;

// `image` widened to the right with transparent pixels until its rows need no
// padding. Pixels, height and the top left corner (so the hotspot too) stay as
// they are. The width also stays a multiple of `bufferScale`: Wayland ends the
// connection of a client whose buffer is not.
inline QImage cursorImageWithoutRowPadding(const QImage &image, int bufferScale) {
  if (image.isNull()) return image;
  const int step = std::lcm(kCursorWidthStep, qMax(1, bufferScale));
  const int width = (image.width() + step - 1) / step * step;
  if (width == image.width()) return image;
  // An opaque format would turn the added pixels black.
  const QImage source = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
  QImage wide(width, image.height(), QImage::Format_ARGB32_Premultiplied);
  if (source.isNull() || wide.isNull()) return image;
  wide.fill(Qt::transparent);
  for (int y = 0; y < source.height(); ++y)
    std::memcpy(wide.scanLine(y), source.constScanLine(y), size_t(source.width()) * 4);
  wide.setDevicePixelRatio(image.devicePixelRatio());
  return wide;
}

}  // namespace dalinira::engine::wayland
