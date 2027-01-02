#pragma once

#include <QColor>
#include <QImage>
#include <QObject>
#include <QPixmap>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QWidget>
#include <functional>

class QPainter;
class QTimer;
class QWidget;

namespace dalinira::layout {

// Live glass. Over a Gecko page the chrome (side panel, window controls
// strip) is a native window, and a native window cannot be translucent:
// instead it paints the page pixels under it, blurred and tinted. The page
// reads back only the area asked for. Polls its source ~30 times a second
// while active and its widget is shown; otherwise the source is told to stop
// (an empty area).
class LiveGlass : public QObject {
 public:
  // Given the widget's area (global coordinates; empty = stop), the page
  // pixels under it and the global area they show (null: none).
  using Source = std::function<QImage(const QRect &globalRect, QRect *sampleGlobalRect)>;
  static constexpr int kPollIntervalMs = 33;
  static constexpr int kPowerSavingPollIntervalMs = 200;

  explicit LiveGlass(QWidget *target);
  void setSource(Source source);
  // Polls only while active and the widget is visible.
  void setActive(bool active);
  bool isActive() const { return active_; }
  bool hasSample() const { return !sample_.isNull(); }
  // One poll now (the timer calls it otherwise).
  void poll();

  // The widget-sized glass: `paintBase` paints the widget's own backdrop
  // (where no page lies under it), then the sample blurred and tinted where
  // it lies. Cached until the sample or an argument changes (`baseKey`
  // names what paintBase draws). Null without a sample.
  QPixmap render(const std::function<void(QPainter &)> &paintBase, const QString &baseKey,
                 int opacityPercent, int blurPercent, const QColor &tint, bool light);

  // The glass veil: neutral (default theme, Wallpaper Glass) or the theme's
  // window colour.
  static QColor tint(bool neutral, bool light, const QColor &themeWindow);

 protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

 private:
  void updatePolling();
  void stop();

  QPointer<QWidget> target_;
  Source source_;
  bool active_ = false;
  QTimer *timer_ = nullptr;
  QImage sample_;     // the page pixels under the widget
  QRect sampleRect_;  // where they lie, in widget coordinates
  QPixmap cache_;
  QString cacheKey_;
};

// The window controls strip of the side layouts (it floats over the page as
// a native window): its style-sheet colour, or live glass while the side
// panel's glass look is on (it follows the panel's switches, opacity and
// blur; a little more veil keeps the caption buttons readable).
class LiveGlassStrip : public QWidget {
 public:
  static constexpr int kExtraVeilPercent = 15;
  explicit LiveGlassStrip(QWidget *parent);
  LiveGlass *glass() const { return glass_; }
  void setGlass(bool enabled, bool wallpaperGlass, int opacityPercent, int blurPercent);
  bool isGlassEnabled() const { return enabled_; }

 protected:
  void paintEvent(QPaintEvent *event) override;

 private:
  LiveGlass *glass_ = nullptr;
  bool enabled_ = false;
  bool wallpaperGlass_ = false;
  int opacityPercent_ = 0;
  int blurPercent_ = 0;
};

}  // namespace dalinira::layout
