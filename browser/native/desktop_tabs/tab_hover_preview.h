#pragma once

#include "core/simple_mode.h"

#include <QImage>
#include <QPixmap>
#include <QSettings>
#include <QSize>
#include <QtGlobal>

namespace dalinira::desktop_tabs {

// Page preview images in the tab hover card (Settings > Performance). Off by
// default (the user turns it on). Each tab keeps one small image of the page as it was
// when the user last left it; nothing is written to disk.
struct TabHoverPreview {
  static constexpr const char *kSettingsKey = "performance/tabHoverPreviewImages";
  static constexpr int kCardImageWidth = 296;   // the card's content width (logical pixels)
  static constexpr int kCardImageHeight = 166;  // 16:9
  static constexpr int kRefreshAfterMs = 5000;  // an awake page is pictured again on hover after this

  static bool enabled() {
    return core::SimpleMode::effective(QStringLiteral("tab_previews"),
                                       QSettings().value(QLatin1String(kSettingsKey), false).toBool());
  }
  static void setEnabled(bool on) {
    if (!core::SimpleMode::capture(QStringLiteral("tab_previews"), on))
      QSettings().setValue(QLatin1String(kSettingsKey), on);
  }

  // Chrome shows no image for the tab on screen (you are looking at it), and
  // DaliNira never captures native pages or Tor tabs.
  static bool capturable(bool isInternal, bool isTor) { return !isInternal && !isTor; }
  static bool showFor(bool isActive, bool isInternal, bool isTor) {
    return !isActive && capturable(isInternal, isTor) && enabled();
  }

  // Fills the card's image area: scaled to its width, the top of the page
  // kept when the page is taller than 16:9 (a short page is shown whole).
  static QPixmap cardPixmap(const QImage &image, qreal dpr) {
    if (image.isNull() || image.width() < 1 || image.height() < 1) return {};
    dpr = qMax<qreal>(1.0, dpr);
    const int width = qRound(kCardImageWidth * dpr);
    const QImage scaled = image.scaledToWidth(width, Qt::SmoothTransformation);
    const int height = qMin(scaled.height(), qRound(kCardImageHeight * dpr));
    QPixmap pixmap = QPixmap::fromImage(scaled.copy(0, 0, width, height));
    pixmap.setDevicePixelRatio(dpr);
    return pixmap;
  }
};

}  // namespace dalinira::desktop_tabs
