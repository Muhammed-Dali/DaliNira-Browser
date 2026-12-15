#include "omnibox_permission_chip.h"

#include <QEasingCurve>
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <QVariantAnimation>

#include <algorithm>

namespace {
constexpr int kHeight = 24;
constexpr int kIconSlot = 26;   // icon only (collapsed)
constexpr int kTextPadding = 10;
}  // namespace

OmniboxPermissionChip::OmniboxPermissionChip(QWidget *parent) : QToolButton(parent) {
  setObjectName(QStringLiteral("omniboxPermissionChip"));
  setCursor(Qt::PointingHandCursor);
  setFocusPolicy(Qt::NoFocus);
  setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  setIconSize(QSize(16, 16));
  setFixedHeight(kHeight);
  QFont chipFont = font();
  chipFont.setWeight(QFont::DemiBold);
  setFont(chipFont);

  animation_ = new QVariantAnimation(this);
  animation_->setDuration(kAnimationMs);
  animation_->setEasingCurve(QEasingCurve::OutCubic);
  connect(animation_, &QVariantAnimation::valueChanged, this,
          [this](const QVariant &value) { applyReveal(value.toReal()); });

  hold_ = new QTimer(this);
  hold_->setSingleShot(true);
  hold_->setInterval(kHoldMs);
  connect(hold_, &QTimer::timeout, this, [this] { animateTo(0.0); });

  applyReveal(0.0);
  hide();
}

bool OmniboxPermissionChip::holding() const { return hold_->isActive(); }

void OmniboxPermissionChip::setMode(Mode mode, const QIcon &icon, const QString &text) {
  const Mode previous = mode_;
  mode_ = mode;
  if (mode == Mode::Hidden) {
    hold_->stop();
    animateTo(0.0);
    return;
  }
  // Already shown once for these devices; a device joining (camera, then
  // camera + microphone) changes the text and opens the chip again.
  if (mode == Mode::InUse && previous == Mode::InUse && text == this->text()) return;
  setIcon(icon);
  setText(text);
  show();
  raise();
  if (mode == Mode::Asking) {
    hold_->stop();
  } else {
    hold_->start();
  }
  animateTo(1.0);
}

int OmniboxPermissionChip::fullWidth() const {
  return kIconSlot + QFontMetrics(font()).horizontalAdvance(text()) + kTextPadding;
}

void OmniboxPermissionChip::animateTo(qreal target) {
  target_ = target;
  animation_->stop();
  if (qFuzzyCompare(reveal_ + 1.0, target + 1.0)) {
    applyReveal(target);
    return;
  }
  // Opening is quick; collapsing slides the text away slowly enough to see.
  animation_->setDuration(target > reveal_ ? kAnimationMs : kCollapseMs);
  animation_->setEasingCurve(target > reveal_ ? QEasingCurve::OutCubic : QEasingCurve::InOutCubic);
  animation_->setStartValue(reveal_);
  animation_->setEndValue(target);
  animation_->start();
}

void OmniboxPermissionChip::applyReveal(qreal reveal) {
  reveal_ = std::clamp(reveal, 0.0, 1.0);
  const int width = kIconSlot + qRound(reveal_ * (fullWidth() - kIconSlot));
  setFixedWidth(width);
  // In use, the collapsed chip stays a light-blue microphone circle (Chrome).
  if (reveal_ <= 0.0 && target_ <= 0.0 && mode_ == Mode::Hidden) hide();
  emit widthChanged(isHidden() ? 0 : width);
  update();
}

void OmniboxPermissionChip::finishAnimationForTest() {
  if (animation_->state() != QAbstractAnimation::Running) return;
  const qreal end = animation_->endValue().toReal();
  animation_->stop();
  applyReveal(end);
}

void OmniboxPermissionChip::advanceAnimationForTest(int ms) {
  if (animation_->state() == QAbstractAnimation::Running) animation_->setCurrentTime(ms);
}

qreal OmniboxPermissionChip::textOpacity() const { return reveal_ > 0.0 ? 1.0 : 0.0; }

void OmniboxPermissionChip::fireHoldForTest() {
  if (!hold_->isActive()) return;
  hold_->stop();
  animateTo(0.0);
}

void OmniboxPermissionChip::paintEvent(QPaintEvent *) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing, true);
  const QRectF box = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
  QPainterPath path;
  path.addRoundedRect(box, box.height() / 2, box.height() / 2);
  painter.fillPath(path, QColor(0xa8, 0xc7, 0xfa));  // Chrome's light-blue chip
  const QColor ink(0x0b, 0x1f, 0x3a);
  const QRect iconRect(5, (height() - 16) / 2, 16, 16);
  if (!icon().isNull()) icon().paint(&painter, iconRect);
  if (reveal_ > 0.0 && !text().isEmpty()) {
    painter.setClipRect(QRect(kIconSlot - 4, 0, width() - kIconSlot, height()));
    QColor textInk = ink;
    textInk.setAlphaF(textOpacity());
    painter.setPen(textInk);
    painter.drawText(QRect(kIconSlot - 3, 0, fullWidth() - kIconSlot, height()), Qt::AlignVCenter | Qt::AlignLeft,
                     text());
  }
}
