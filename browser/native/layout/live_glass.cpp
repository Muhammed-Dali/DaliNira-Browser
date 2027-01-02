#include "live_glass.h"

#include "../core/power_saving_flag.h"
#include "browser_layout.h"
#include "theme_catalog.h"

#include <QEvent>
#include <QHash>
#include <QLinearGradient>
#include <QPainter>
#include <QTimer>
#include <QWidget>
#include <algorithm>

namespace dalinira::layout {

LiveGlass::LiveGlass(QWidget *target) : QObject(target), target_(target) {
  if (target) target->installEventFilter(this);
}

void LiveGlass::setSource(Source source) {
  stop();
  source_ = std::move(source);
  updatePolling();
}

void LiveGlass::setActive(bool active) {
  if (active_ == active) return;
  active_ = active;
  updatePolling();
}

bool LiveGlass::eventFilter(QObject *watched, QEvent *event) {
  if (watched == target_ && (event->type() == QEvent::Show || event->type() == QEvent::Hide)) updatePolling();
  return QObject::eventFilter(watched, event);
}

void LiveGlass::updatePolling() {
  if (!source_ || !active_ || !target_ || !target_->isVisible()) {
    stop();
    return;
  }
  if (!timer_) {
    timer_ = new QTimer(this);
    timer_->setInterval(kPollIntervalMs);
    connect(timer_, &QTimer::timeout, this, &LiveGlass::poll);
  }
  if (!timer_->isActive()) {
    timer_->start();
    poll();
  }
}

void LiveGlass::stop() {
  if (timer_) timer_->stop();
  if (source_) source_(QRect(), nullptr);
  if (sample_.isNull()) return;
  sample_ = QImage();
  sampleRect_ = QRect();
  cache_ = QPixmap();
  cacheKey_.clear();
  if (target_) target_->update();
}

void LiveGlass::poll() {
  if (!source_ || !target_) return;
  const int interval = dalinira::powerSavingNow ? kPowerSavingPollIntervalMs : kPollIntervalMs;
  if (timer_ && timer_->interval() != interval) timer_->setInterval(interval);
  QRect sampleGlobal;
  const QImage sample = source_(QRect(target_->mapToGlobal(QPoint(0, 0)), target_->size()), &sampleGlobal);
  const QRect local = sample.isNull() || sampleGlobal.isEmpty()
      ? QRect()
      : QRect(target_->mapFromGlobal(sampleGlobal.topLeft()), sampleGlobal.size()).intersected(target_->rect());
  const QImage next = local.isEmpty() ? QImage() : sample;
  // A still page gives the same image (cacheKey): nothing to repaint.
  if (next.cacheKey() == sample_.cacheKey() && local == sampleRect_) return;
  sample_ = next;
  sampleRect_ = local;
  target_->update();
}

QColor LiveGlass::tint(bool neutral, bool light, const QColor &themeWindow) {
  if (neutral || !themeWindow.isValid()) return light ? QColor(246, 248, 252) : QColor(6, 10, 18);
  return themeWindow;
}

QPixmap LiveGlass::render(const std::function<void(QPainter &)> &paintBase, const QString &baseKey,
                          int opacityPercent, int blurPercent, const QColor &tint, bool light) {
  if (sample_.isNull() || sampleRect_.isEmpty() || !target_) return {};
  const QSize size = target_->size().expandedTo(QSize(1, 1));
  const QString key = QStringLiteral("%1|%2|%3,%4,%5x%6|%7x%8|%9|%10|%11|%12")
      .arg(qHash(baseKey)).arg(sample_.cacheKey())
      .arg(sampleRect_.x()).arg(sampleRect_.y()).arg(sampleRect_.width()).arg(sampleRect_.height())
      .arg(size.width()).arg(size.height())
      .arg(opacityPercent).arg(blurPercent).arg(tint.name(QColor::HexArgb)).arg(light);
  if (key == cacheKey_ && !cache_.isNull()) return cache_;

  QImage source = sample_;
  if (blurPercent > 0) {
    // Downscale and smooth back up: a cheap blur of a panel-sized strip.
    const int divisor = std::clamp(2 + qRound((blurPercent / 100.0) * 22.0), 2, 24);
    source = source.scaled(QSize(std::max(1, source.width() / divisor), std::max(1, source.height() / divisor)),
                           Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
  }
  QImage glass(size, QImage::Format_ARGB32_Premultiplied);
  glass.fill(Qt::transparent);
  {
    QPainter p(&glass);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    if (paintBase) paintBase(p);
    p.drawImage(QRectF(sampleRect_), source, QRectF(source.rect()));
    QColor veil = tint;
    veil.setAlpha(std::clamp(qRound(opacityPercent / 100.0 * 255.0), 0, 242));
    if (veil.alpha() > 0) p.fillRect(sampleRect_, veil);
    QLinearGradient sheen(0, 0, 0, glass.height());
    sheen.setColorAt(0.0, light ? QColor(255, 255, 255, 38) : QColor(255, 255, 255, 16));
    sheen.setColorAt(0.35, QColor(255, 255, 255, 0));
    sheen.setColorAt(1.0, light ? QColor(255, 255, 255, 14) : QColor(0, 0, 0, 18));
    p.fillRect(sampleRect_, sheen);
  }
  cache_ = QPixmap::fromImage(glass);
  cacheKey_ = key;
  return cache_;
}

LiveGlassStrip::LiveGlassStrip(QWidget *parent) : QWidget(parent), glass_(new LiveGlass(this)) {}

void LiveGlassStrip::setGlass(bool enabled, bool wallpaperGlass, int opacityPercent, int blurPercent) {
  if (enabled_ == enabled && wallpaperGlass_ == wallpaperGlass && opacityPercent_ == opacityPercent &&
      blurPercent_ == blurPercent)
    return;
  enabled_ = enabled;
  wallpaperGlass_ = wallpaperGlass;
  opacityPercent_ = opacityPercent;
  blurPercent_ = blurPercent;
  glass_->setActive(enabled);
  update();
}

void LiveGlassStrip::paintEvent(QPaintEvent *event) {
  // The style-sheet colour is painted under this (WA_StyledBackground); the
  // glass covers it only where a page sample lies under the strip.
  QWidget::paintEvent(event);
  if (!enabled_) return;
  const bool light = applicationUsesLightTheme();
  const auto theme = dalinira::theme::resolveActiveTheme(light);
  const int veil = std::clamp(opacityPercent_ + kExtraVeilPercent, 0, 100);
  const QPixmap live = glass_->render(nullptr, QString(), veil, blurPercent_,
                                      LiveGlass::tint(wallpaperGlass_ || theme.isDefault, light, theme.windowBg), light);
  if (live.isNull()) return;
  QPainter painter(this);
  painter.drawPixmap(0, 0, live);
}

}  // namespace dalinira::layout
