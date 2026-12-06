#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QColor>
#include <QElapsedTimer>
#include <QImage>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QTimer>

#include <functional>

class QPainter;
class QWidget;

namespace dalinira::theme {

// A decoded theme image: one frame, or the frames of an animation (APNG,
// GIF, WebP), each the whole canvas, premultiplied ARGB.
struct AnimatedImage {
  QList<QImage> frames;
  QList<int> delays;  // milliseconds, one per frame
  int plays = 0;      // times the animation runs; 0: forever

  bool isNull() const { return frames.isEmpty(); }
  bool isAnimated() const { return frames.size() > 1; }
  QSize size() const { return frames.isEmpty() ? QSize() : frames.constFirst().size(); }
};

// Limits for an image a theme package supplies (the host is not trusted).
inline constexpr int kThemeImageMaxSide = 4096;
inline constexpr int kThemeImageMaxFrames = 400;
inline constexpr qint64 kThemeImageMaxDecodedBytes = 96LL * 1024 * 1024;

// PNG (APNG too), JPEG, GIF or WebP bytes. Frames past maxDecodedBytes (all
// frames' pixels) are dropped: the animation then shows what fits. Null for
// anything else or anything past the limits.
AnimatedImage decodeThemeImage(const QByteArray &bytes, qint64 maxDecodedBytes = kThemeImageMaxDecodedBytes);
// An animated PNG, decoded frame by frame by Qt's PNG decoder (Qt has no
// APNG reader): null when the bytes are not an APNG.
AnimatedImage decodeApng(const QByteArray &bytes, qint64 maxDecodedBytes = kThemeImageMaxDecodedBytes);
// One PNG chunk (length, type, data, CRC-32), for building PNGs.
QByteArray pngChunk(const char type[4], const QByteArray &data);

// One image of a theme: where it sits in the header and how it repeats
// (Firefox: theme_frame at "right top", additional_backgrounds with their
// alignment and tiling).
struct ThemeArtLayer {
  AnimatedImage image;
  Qt::Alignment alignment = Qt::AlignRight | Qt::AlignTop;
  bool repeatX = false;
  bool repeatY = false;

  // "right top", "center bottom", "left" ... (CSS background-position words).
  static Qt::Alignment parseAlignment(const QString &text);
};

// The images a theme's export wrote (the host's list: file, role, alignment,
// tiling), read from `directory` and removed from it. Only plain files named
// by 32 hex digits, at most 8 MiB each, at most 4; anything else is skipped.
// Layers bottom first, in Firefox's order: the additional backgrounds (the
// first of them topmost among them), then the header image over them.
QList<ThemeArtLayer> loadThemeArt(const QString &directory, const QJsonArray &images);

// The worn Firefox theme's images, shared by every window and animated by
// one timer, which runs only while a window that paints them is on screen.
class ThemeArt : public QObject {
  Q_OBJECT

 public:
  static ThemeArt &instance();

  // key: the theme's id and version. Layers bottom first.
  void setLayers(const QString &key, QList<ThemeArtLayer> layers);
  void clear();
  QString key() const { return key_; }
  bool isEmpty() const { return layers_.isEmpty(); }
  // A request for this key is under way (one per theme at a time).
  QString pendingKey() const { return pendingKey_; }
  void setPendingKey(const QString &key) { pendingKey_ = key; }

  // The current frames, laid into `rect` (clipped to it).
  void paint(QPainter &painter, const QRect &rect) const;
  // Which frame each layer shows (tests).
  QList<int> frameIndexes() const;
  // Moves the animation on by `ms` (tests; the timer does it otherwise).
  void advance(int ms);

  // A widget painting the art: the animation runs while one is visible.
  void addViewer(QWidget *viewer);

 signals:
  void changed();
  void frameAdvanced();

 protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

 private:
  explicit ThemeArt(QObject *parent = nullptr);
  void schedule();
  void tick();
  bool anyViewerShown() const;

  struct Playing {
    int frame = 0;
    int elapsed = 0;  // ms into the current frame
    int loops = 0;
    bool done = false;
  };
  QString key_;
  QString pendingKey_;
  QList<ThemeArtLayer> layers_;
  QList<Playing> playing_;
  QList<QPointer<QWidget>> viewers_;
  QTimer timer_;
  QElapsedTimer clock_;
};

// Paints the worn Firefox theme behind a window's header, as Firefox paints
// its toolbox: the frame color, the theme's images over the whole header,
// then the toolbar color (translucent in many themes) over the toolbars. An
// event filter on the window's root widget, whose header widgets are left
// transparent by the window's style sheet while a Firefox theme is worn.
class ThemeBackdrop : public QObject {
  Q_OBJECT

 public:
  ThemeBackdrop(QWidget *root, std::function<QRect()> header, std::function<QRect()> toolbars);

  // Off: the root paints as before. frame: opaque; toolbar: may be
  // translucent.
  void setColors(bool enabled, const QColor &frame, const QColor &toolbar);
  bool isEnabled() const { return enabled_; }

 protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

 private:
  QPointer<QWidget> root_;
  std::function<QRect()> header_;
  std::function<QRect()> toolbars_;
  bool enabled_ = false;
  QColor frame_;
  QColor toolbar_;
};

}  // namespace dalinira::theme
