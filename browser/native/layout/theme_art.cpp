#include "layout/theme_art.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QRegularExpression>
#include <QImageReader>
#include <QPaintEvent>
#include <QPainter>
#include <QWidget>

#include <algorithm>
#include <array>

namespace dalinira::theme {

namespace {

const QByteArray kPngSignature("\x89PNG\r\n\x1a\n", 8);

quint32 crc32(const QByteArray &type, const QByteArray &data) {
  static const std::array<quint32, 256> table = [] {
    std::array<quint32, 256> t{};
    for (quint32 n = 0; n < 256; ++n) {
      quint32 c = n;
      for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
      t[n] = c;
    }
    return t;
  }();
  quint32 c = 0xffffffffu;
  for (const QByteArray *part : {&type, &data})
    for (const char ch : *part) c = table[(c ^ static_cast<quint8>(ch)) & 0xff] ^ (c >> 8);
  return c ^ 0xffffffffu;
}

quint32 readU32(const char *p) {
  return (quint32(quint8(p[0])) << 24) | (quint32(quint8(p[1])) << 16) | (quint32(quint8(p[2])) << 8) |
         quint32(quint8(p[3]));
}

quint16 readU16(const char *p) { return quint16((quint16(quint8(p[0])) << 8) | quint16(quint8(p[1]))); }

void appendU32(QByteArray &out, quint32 v) {
  out.append(char(v >> 24)).append(char(v >> 16)).append(char(v >> 8)).append(char(v));
}

bool withinSide(const QSize &size) {
  return size.width() > 0 && size.height() > 0 && size.width() <= kThemeImageMaxSide &&
         size.height() <= kThemeImageMaxSide;
}

qint64 frameBytes(const QSize &size) { return qint64(size.width()) * size.height() * 4; }

int frameDelay(int ms) { return ms <= 10 ? 100 : std::min(ms, 60000); }

struct FrameControl {
  quint32 width = 0, height = 0, x = 0, y = 0;
  int delay = 100;
  quint8 dispose = 0;  // 0 none, 1 background, 2 previous
  quint8 blend = 0;    // 0 source, 1 over
  QByteArray data;     // the frame's zlib stream (IDAT / fdAT payloads)
};

// Qt's own reader (static PNG, JPEG, GIF, WebP; animations frame by frame,
// each the whole canvas).
AnimatedImage decodeWithReader(const QByteArray &bytes, const QByteArray &format, qint64 maxDecodedBytes) {
  AnimatedImage out;
  QBuffer buffer;
  buffer.setData(bytes);
  if (!buffer.open(QIODevice::ReadOnly)) return out;
  QImageReader reader(&buffer, format);
  reader.setDecideFormatFromContent(false);
  reader.setAllocationLimit(int(std::max<qint64>(1, kThemeImageMaxDecodedBytes / (1024 * 1024))));
  if (!reader.canRead()) return out;
  const QSize declared = reader.size();
  if (declared.isValid() && !withinSide(declared)) return out;
  qint64 total = 0;
  while (out.frames.size() < kThemeImageMaxFrames) {
    QImage frame = reader.read();
    if (frame.isNull() || !withinSide(frame.size())) break;
    if (!out.frames.isEmpty() && frame.size() != out.size()) break;
    total += frameBytes(frame.size());
    if (total > maxDecodedBytes) break;
    out.frames.append(frame.convertToFormat(QImage::Format_ARGB32_Premultiplied));
    out.delays.append(frameDelay(reader.nextImageDelay()));
    if (!reader.supportsAnimation() || reader.imageCount() == 1 || !reader.canRead()) break;
  }
  const int loops = reader.loopCount();
  out.plays = loops < 0 ? 0 : (loops == 0 ? 1 : loops + 1);
  if (out.frames.size() <= 1) out.plays = 0;
  return out;
}

}  // namespace

QByteArray pngChunk(const char type[4], const QByteArray &data) {
  const QByteArray kind(type, 4);
  QByteArray out;
  out.reserve(data.size() + 12);
  appendU32(out, quint32(data.size()));
  out.append(kind).append(data);
  appendU32(out, crc32(kind, data));
  return out;
}

AnimatedImage decodeApng(const QByteArray &bytes, qint64 maxDecodedBytes) {
  AnimatedImage none;
  if (!bytes.startsWith(kPngSignature)) return none;
  QByteArray ihdr;
  QByteArray shared;  // PLTE, tRNS, gAMA ... (before the first IDAT)
  bool animated = false;
  bool sawIdat = false;
  int plays = 0;
  QList<FrameControl> frames;
  qsizetype current = -1;  // index into frames
  bool defaultIsFrame = false;  // an fcTL came before the IDAT
  qsizetype pos = kPngSignature.size();
  while (pos + 12 <= bytes.size()) {
    const quint32 length = readU32(bytes.constData() + pos);
    if (length > quint32(bytes.size() - pos - 12)) return none;
    const QByteArray type = bytes.mid(pos + 4, 4);
    const QByteArray data = bytes.mid(pos + 8, length);
    pos += 12 + length;
    if (type == "IHDR") {
      if (length != 13 || !ihdr.isEmpty()) return none;
      ihdr = data;
    } else if (type == "acTL") {
      if (length != 8 || sawIdat) return none;
      animated = true;
      plays = int(std::min<quint32>(readU32(data.constData() + 4), 1000));
    } else if (type == "fcTL") {
      if (length != 26) return none;
      if (frames.size() >= kThemeImageMaxFrames) {
        current = -1;
        continue;
      }
      FrameControl frame;
      frame.width = readU32(data.constData() + 4);
      frame.height = readU32(data.constData() + 8);
      frame.x = readU32(data.constData() + 12);
      frame.y = readU32(data.constData() + 16);
      const quint16 num = readU16(data.constData() + 20);
      const quint16 den = readU16(data.constData() + 22);
      frame.delay = frameDelay(int(qint64(num) * 1000 / (den == 0 ? 100 : den)));
      frame.dispose = quint8(data.at(24));
      frame.blend = quint8(data.at(25));
      if (frame.dispose > 2 || frame.blend > 1) return none;
      if (!sawIdat) defaultIsFrame = true;
      frames.append(frame);
      current = frames.size() - 1;
    } else if (type == "IDAT") {
      sawIdat = true;
      if (defaultIsFrame && current == 0) frames[0].data.append(data);
    } else if (type == "fdAT") {
      if (length < 4) return none;
      if (current >= 0 && sawIdat) frames[current].data.append(data.mid(4));
    } else if (type == "IEND") {
      break;
    } else if (!sawIdat && type != "acTL") {
      // Ancillary and palette chunks every frame's PNG needs.
      if (type == "PLTE" || type == "tRNS" || type == "gAMA" || type == "cHRM" || type == "sRGB" ||
          type == "iCCP" || type == "sBIT")
        shared.append(bytes.mid(pos - 12 - length, 12 + length));
    }
  }
  if (!animated || ihdr.isEmpty()) return none;
  const QSize canvasSize(int(std::min<quint32>(readU32(ihdr.constData()), 1u << 30)),
                         int(std::min<quint32>(readU32(ihdr.constData() + 4), 1u << 30)));
  if (!withinSide(canvasSize)) return none;

  AnimatedImage out;
  out.plays = plays;
  QImage canvas(canvasSize, QImage::Format_ARGB32_Premultiplied);
  canvas.fill(Qt::transparent);
  qint64 total = 0;
  QRect disposeRect;
  quint8 disposeOp = 0;
  QImage saved;
  for (int i = 0; i < frames.size(); ++i) {
    const FrameControl &frame = frames.at(i);
    if (frame.data.isEmpty()) continue;
    const QRect rect(int(std::min<quint32>(frame.x, 1u << 30)), int(std::min<quint32>(frame.y, 1u << 30)),
                     int(std::min<quint32>(frame.width, 1u << 30)), int(std::min<quint32>(frame.height, 1u << 30)));
    if (rect.isEmpty() || !QRect(QPoint(0, 0), canvasSize).contains(rect)) return out.frames.isEmpty() ? none : out;
    total += frameBytes(canvasSize);
    if (total > maxDecodedBytes) break;

    // The frame as a standalone PNG.
    QByteArray header = ihdr;
    header[0] = char(frame.width >> 24);
    header[1] = char(frame.width >> 16);
    header[2] = char(frame.width >> 8);
    header[3] = char(frame.width);
    header[4] = char(frame.height >> 24);
    header[5] = char(frame.height >> 16);
    header[6] = char(frame.height >> 8);
    header[7] = char(frame.height);
    QByteArray png = kPngSignature;
    png.append(pngChunk("IHDR", header)).append(shared).append(pngChunk("IDAT", frame.data));
    png.append(pngChunk("IEND", QByteArray()));
    QImage image;
    if (!image.loadFromData(png, "PNG") || image.size() != rect.size()) break;
    image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);

    // The previous frame's disposal, then this frame.
    if (disposeOp == 1) {
      QPainter painter(&canvas);
      painter.setCompositionMode(QPainter::CompositionMode_Clear);
      painter.fillRect(disposeRect, Qt::transparent);
    } else if (disposeOp == 2 && !saved.isNull()) {
      QPainter painter(&canvas);
      painter.setCompositionMode(QPainter::CompositionMode_Source);
      painter.drawImage(disposeRect.topLeft(), saved);
    }
    disposeRect = rect;
    disposeOp = frame.dispose;
    if (disposeOp == 2 && out.frames.isEmpty()) disposeOp = 1;
    saved = disposeOp == 2 ? canvas.copy(rect) : QImage();
    {
      QPainter painter(&canvas);
      painter.setCompositionMode(frame.blend == 0 ? QPainter::CompositionMode_Source
                                                  : QPainter::CompositionMode_SourceOver);
      painter.drawImage(rect.topLeft(), image);
    }
    out.frames.append(canvas.copy());
    out.delays.append(frame.delay);
  }
  if (out.frames.size() <= 1) out.plays = 0;
  return out;
}

AnimatedImage decodeThemeImage(const QByteArray &bytes, qint64 maxDecodedBytes) {
  if (bytes.startsWith(kPngSignature)) {
    AnimatedImage apng = decodeApng(bytes, maxDecodedBytes);
    if (!apng.isNull()) return apng;
    return decodeWithReader(bytes, "png", maxDecodedBytes);
  }
  if (bytes.startsWith("\xff\xd8\xff")) return decodeWithReader(bytes, "jpeg", maxDecodedBytes);
  if (bytes.startsWith("GIF87a") || bytes.startsWith("GIF89a")) return decodeWithReader(bytes, "gif", maxDecodedBytes);
  if (bytes.startsWith("RIFF") && bytes.mid(8, 4) == "WEBP") return decodeWithReader(bytes, "webp", maxDecodedBytes);
  return {};
}

Qt::Alignment ThemeArtLayer::parseAlignment(const QString &text) {
  Qt::Alignment horizontal = Qt::AlignHCenter;
  Qt::Alignment vertical = Qt::AlignVCenter;
  for (const QString &word : text.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
    if (word == QLatin1String("left")) horizontal = Qt::AlignLeft;
    else if (word == QLatin1String("right")) horizontal = Qt::AlignRight;
    else if (word == QLatin1String("top")) vertical = Qt::AlignTop;
    else if (word == QLatin1String("bottom")) vertical = Qt::AlignBottom;
  }
  return horizontal | vertical;
}

QList<ThemeArtLayer> loadThemeArt(const QString &directory, const QJsonArray &images) {
  static const QRegularExpression name(QStringLiteral("^[0-9a-f]{32}$"));
  static const QRegularExpression alignment(
      QStringLiteral("^(left|center|right|top|bottom)( (left|center|right|top|bottom))?$"));
  constexpr qint64 kMaxFileBytes = 8 * 1024 * 1024;
  QList<ThemeArtLayer> frame;
  QList<ThemeArtLayer> additional;
  qint64 budget = kThemeImageMaxDecodedBytes;
  const QDir dir(directory);
  for (const QJsonValue &value : images) {
    if (frame.size() + additional.size() >= 4) break;
    const QJsonObject image = value.toObject();
    const QString file = image.value(QStringLiteral("file")).toString();
    if (directory.isEmpty() || !name.match(file).hasMatch()) continue;
    const QString path = dir.filePath(file);
    const QFileInfo info(path);
    QByteArray bytes;
    if (info.isFile() && !info.isSymLink() && info.size() > 0 && info.size() <= kMaxFileBytes) {
      QFile source(path);
      if (source.open(QIODevice::ReadOnly)) bytes = source.read(kMaxFileBytes + 1);
    }
    QFile::remove(path);
    if (bytes.isEmpty() || bytes.size() > kMaxFileBytes) continue;
    ThemeArtLayer layer;
    layer.image = decodeThemeImage(bytes, budget);
    if (layer.image.isNull()) continue;
    for (const QImage &f : layer.image.frames) budget -= qint64(f.width()) * f.height() * 4;
    const QString align = image.value(QStringLiteral("alignment")).toString();
    layer.alignment = ThemeArtLayer::parseAlignment(alignment.match(align).hasMatch() ? align : QStringLiteral("right top"));
    const QString tiling = image.value(QStringLiteral("tiling")).toString();
    layer.repeatX = tiling == QLatin1String("repeat") || tiling == QLatin1String("repeat-x");
    layer.repeatY = tiling == QLatin1String("repeat") || tiling == QLatin1String("repeat-y");
    if (image.value(QStringLiteral("role")).toString() == QLatin1String("frame")) frame.append(layer);
    else additional.prepend(layer);  // the first additional background on top
    if (budget <= 0) break;
  }
  return additional + frame;  // Firefox: the header image over the others
}

// --- ThemeArt ---

ThemeArt &ThemeArt::instance() {
  static QPointer<ThemeArt> art;
  if (!art) art = new ThemeArt(QCoreApplication::instance());
  return *art;
}

ThemeArt::ThemeArt(QObject *parent) : QObject(parent) {
  timer_.setSingleShot(true);
  connect(&timer_, &QTimer::timeout, this, &ThemeArt::tick);
}

void ThemeArt::setLayers(const QString &key, QList<ThemeArtLayer> layers) {
  key_ = key;
  if (pendingKey_ == key) pendingKey_.clear();
  layers_ = std::move(layers);
  playing_ = QList<Playing>(layers_.size());
  timer_.stop();
  emit changed();
  schedule();
}

void ThemeArt::clear() {
  pendingKey_.clear();
  if (key_.isEmpty() && layers_.isEmpty()) return;
  key_.clear();
  layers_.clear();
  playing_.clear();
  timer_.stop();
  emit changed();
}

QList<int> ThemeArt::frameIndexes() const {
  QList<int> out;
  for (const Playing &p : playing_) out.append(p.frame);
  return out;
}

void ThemeArt::advance(int ms) {
  if (ms <= 0) return;
  for (int i = 0; i < layers_.size(); ++i) {
    const AnimatedImage &image = layers_.at(i).image;
    Playing &p = playing_[i];
    if (!image.isAnimated() || p.done) continue;
    qint64 cycle = 0;
    for (const int d : image.delays) cycle += d;
    qint64 elapsed = qint64(p.elapsed) + ms;
    // Forever-looping: whole cycles change nothing.
    if (image.plays == 0 && cycle > 0 && elapsed > cycle * 2) elapsed = elapsed % cycle + cycle;
    while (!p.done && elapsed >= image.delays.at(p.frame)) {
      elapsed -= image.delays.at(p.frame);
      if (++p.frame < image.frames.size()) continue;
      ++p.loops;
      if (image.plays > 0 && p.loops >= image.plays) {
        p.frame = int(image.frames.size()) - 1;
        p.done = true;
        elapsed = 0;
      } else {
        p.frame = 0;
      }
    }
    p.elapsed = int(elapsed);
  }
}

void ThemeArt::addViewer(QWidget *viewer) {
  if (!viewer) return;
  viewers_.removeAll(nullptr);
  if (viewers_.contains(viewer)) return;
  viewers_.append(viewer);
  viewer->installEventFilter(this);
  if (QWidget *window = viewer->window(); window != viewer) window->installEventFilter(this);
  schedule();
}

bool ThemeArt::eventFilter(QObject *watched, QEvent *event) {
  switch (event->type()) {
    case QEvent::Show:
    case QEvent::Hide:
    case QEvent::WindowStateChange:
    case QEvent::Destroy:
      QTimer::singleShot(0, this, &ThemeArt::schedule);
      break;
    default:
      break;
  }
  return QObject::eventFilter(watched, event);
}

bool ThemeArt::anyViewerShown() const {
  for (const QPointer<QWidget> &viewer : viewers_) {
    if (viewer && viewer->isVisible() && !viewer->window()->isMinimized()) return true;
  }
  return false;
}

void ThemeArt::schedule() {
  int wait = -1;
  for (int i = 0; i < layers_.size(); ++i) {
    const AnimatedImage &image = layers_.at(i).image;
    const Playing &p = playing_.at(i);
    if (!image.isAnimated() || p.done) continue;
    const int left = std::max(1, image.delays.at(p.frame) - p.elapsed);
    wait = wait < 0 ? left : std::min(wait, left);
  }
  if (wait < 0 || !anyViewerShown()) {
    timer_.stop();
    return;
  }
  if (!timer_.isActive()) clock_.restart();
  timer_.start(std::max(16, wait));
}

void ThemeArt::tick() {
  const qint64 elapsed = clock_.isValid() ? clock_.restart() : 0;
  const QList<int> before = frameIndexes();
  advance(int(std::min<qint64>(elapsed, 3600000)));
  if (frameIndexes() != before) emit frameAdvanced();
  schedule();
}

void ThemeArt::paint(QPainter &painter, const QRect &rect) const {
  if (layers_.isEmpty() || rect.isEmpty()) return;
  painter.save();
  painter.setClipRect(rect, Qt::IntersectClip);
  for (int i = 0; i < layers_.size(); ++i) {
    const ThemeArtLayer &layer = layers_.at(i);
    if (layer.image.isNull()) continue;
    const QImage &frame = layer.image.frames.at(std::clamp(playing_.at(i).frame, 0, int(layer.image.frames.size()) - 1));
    const int w = frame.width();
    const int h = frame.height();
    int x = rect.left() + (rect.width() - w) / 2;
    if (layer.alignment & Qt::AlignLeft) x = rect.left();
    else if (layer.alignment & Qt::AlignRight) x = rect.right() + 1 - w;
    int y = rect.top() + (rect.height() - h) / 2;
    if (layer.alignment & Qt::AlignTop) y = rect.top();
    else if (layer.alignment & Qt::AlignBottom) y = rect.bottom() + 1 - h;
    int x0 = x, x1 = x + 1, y0 = y, y1 = y + 1;
    if (layer.repeatX) {
      x0 = x;
      while (x0 > rect.left()) x0 -= w;
      x1 = rect.right() + 1;
    }
    if (layer.repeatY) {
      y0 = y;
      while (y0 > rect.top()) y0 -= h;
      y1 = rect.bottom() + 1;
    }
    for (int ty = y0; ty < y1; ty += layer.repeatY ? h : (y1 - y0))
      for (int tx = x0; tx < x1; tx += layer.repeatX ? w : (x1 - x0)) painter.drawImage(QPoint(tx, ty), frame);
  }
  painter.restore();
}

// --- ThemeBackdrop ---

ThemeBackdrop::ThemeBackdrop(QWidget *root, std::function<QRect()> header, std::function<QRect()> toolbars)
    : QObject(root), root_(root), header_(std::move(header)), toolbars_(std::move(toolbars)) {
  if (!root) return;
  root->installEventFilter(this);
  ThemeArt &art = ThemeArt::instance();
  art.addViewer(root);
  connect(&art, &ThemeArt::changed, this, [this] {
    if (root_ && enabled_) root_->update();
  });
  connect(&art, &ThemeArt::frameAdvanced, this, [this] {
    if (root_ && enabled_ && header_) root_->update(header_());
  });
}

void ThemeBackdrop::setColors(bool enabled, const QColor &frame, const QColor &toolbar) {
  if (enabled_ == enabled && frame_ == frame && toolbar_ == toolbar) return;
  enabled_ = enabled;
  frame_ = frame;
  toolbar_ = toolbar;
  if (root_) root_->update();
}

bool ThemeBackdrop::eventFilter(QObject *watched, QEvent *event) {
  if (!enabled_ || watched != root_ || event->type() != QEvent::Paint) return QObject::eventFilter(watched, event);
  auto *paint = static_cast<QPaintEvent *>(event);
  QPainter painter(root_);
  painter.setClipRegion(paint->region());
  painter.fillRect(root_->rect(), frame_.isValid() ? frame_ : root_->palette().window().color());
  const QRect header = header_ ? header_() : QRect();
  if (!header.isEmpty() && header.intersects(paint->rect())) {
    ThemeArt::instance().paint(painter, header);
    const QRect toolbars = toolbars_ ? toolbars_() : QRect();
    if (!toolbars.isEmpty() && toolbar_.isValid()) painter.fillRect(toolbars, toolbar_);
  }
  return true;  // the style sheet's background stays unpainted
}

}  // namespace dalinira::theme
