#pragma once

#include "browser_icons.h"
#include "layout/browser_layout.h"

#include <QAbstractItemView>
#include <QBoxLayout>
#include <QComboBox>
#include <QLabel>
#include <QPainter>
#include <QPointer>
#include <QResizeEvent>
#include <QStyledItemDelegate>
#include <QStylePainter>

namespace dalinira::settings_ui {

// An icon in the theme's colors, looked up when it is drawn.
class ThemedIconLabel final : public QWidget {
 public:
  ThemedIconLabel(BrowserIcon icon, QWidget *parent) : QWidget(parent), icon_(BrowserIcons::icon(icon)) {
    setFixedSize(20, 20);
  }

 protected:
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    icon_.paint(&painter, rect(), Qt::AlignCenter, isEnabled() ? QIcon::Normal : QIcon::Disabled);
  }

 private:
  QIcon icon_;
};

// A time to choose, shown as a button: icon, chosen time, arrow. The list
// marks the current choice. Two paired buttons are always equally wide, and
// wide enough for every choice of both.
class DurationButton final : public QComboBox {
 public:
  DurationButton(BrowserIcon icon, QWidget *parent) : QComboBox(parent), icon_(BrowserIcons::icon(icon)) {
    setProperty("durationButton", true);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setMaxVisibleItems(12);
    setItemDelegate(new CheckDelegate(this));
  }
  static void pair(DurationButton *first, DurationButton *second) {
    first->partner_ = second;
    second->partner_ = first;
  }
  // After the choices or their texts changed.
  void refitPair() {
    updateGeometry();
    if (partner_) partner_->updateGeometry();
  }
  int longestText() const {
    ensurePolished();
    int longest = 0;
    for (int i = 0; i < count(); ++i) longest = qMax(longest, fontMetrics().horizontalAdvance(itemText(i)));
    return longest;
  }
  QSize sizeHint() const override {
    const int text = qMax(longestText(), partner_ ? partner_->longestText() : 0);
    return {kEdge + kIcon + kGap + text + kGap + kArrow + kEdge + 2, qMax(40, QComboBox::sizeHint().height())};
  }
  QSize minimumSizeHint() const override { return sizeHint(); }
  void showPopup() override {
    view()->setMinimumWidth(qMax(width(), longestText() + 76));
    QComboBox::showPopup();
  }

 protected:
  void paintEvent(QPaintEvent *) override {
    QStylePainter painter(this);
    QStyleOptionComboBox option;
    initStyleOption(&option);
    option.currentText.clear();
    option.currentIcon = QIcon();
    painter.drawComplexControl(QStyle::CC_ComboBox, option);

    const QIcon::Mode mode = isEnabled() ? QIcon::Normal : QIcon::Disabled;
    icon_.paint(&painter, QRect(kEdge, (height() - kIcon) / 2, kIcon, kIcon), Qt::AlignCenter, mode);
    static const QIcon arrow = BrowserIcons::icon(BrowserIcon::ChevronDown);
    arrow.paint(&painter, QRect(width() - kEdge - kArrow, (height() - kArrow) / 2, kArrow, kArrow), Qt::AlignCenter, mode);
    painter.setPen(textColor(isEnabled()));
    const int left = kEdge + kIcon + kGap;
    const QRect text(left, 0, width() - left - kGap - kArrow - kEdge, height());
    painter.drawText(text, Qt::AlignCenter, ownDirection(fontMetrics().elidedText(currentText(), Qt::ElideRight, text.width())));
  }

 private:
  static constexpr int kEdge = 13, kIcon = 18, kGap = 10, kArrow = 16;

  static QColor textColor(bool enabled) {
    if (!enabled) return QColor(QStringLiteral("#7b8b9c"));
    return QColor(layout::applicationUsesLightTheme() ? QStringLiteral("#17212b") : QStringLiteral("#e6edf5"));
  }

  // The chrome is always left to right; Arabic text still reads its own way.
  static QString ownDirection(const QString &text) {
    return text.isRightToLeft() ? QChar(0x2067) + text + QChar(0x2069) : text;
  }

  // A check mark in front of the current choice.
  class CheckDelegate final : public QStyledItemDelegate {
   public:
    explicit CheckDelegate(DurationButton *button) : QStyledItemDelegate(button), button_(button) {}
    QString displayText(const QVariant &value, const QLocale &locale) const override {
      return ownDirection(QStyledItemDelegate::displayText(value, locale));
    }

   protected:
    void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override {
      QStyledItemDelegate::initStyleOption(option, index);
      option->features |= QStyleOptionViewItem::HasDecoration;
      option->decorationSize = QSize(16, 16);
      const qreal scale = button_->devicePixelRatioF();
      QPixmap mark((QSizeF(16, 16) * scale).toSize());
      mark.setDevicePixelRatio(scale);
      mark.fill(Qt::transparent);
      if (index.row() == button_->currentIndex()) {
        QPainter painter(&mark);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(textColor(true), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(QPolygonF{QPointF(3, 8.5), QPointF(6.5, 12), QPointF(13, 4.5)});
      }
      option->icon = QIcon(mark);
    }

   private:
    DurationButton *button_;
  };

  QIcon icon_;
  QPointer<DurationButton> partner_;
};

// Icon, title, explanation and a duration button. In a narrow window the
// button moves below the explanation. A row that does not apply now is
// faded; `note` then says why. `status` is a few words below the button:
// what the choice does now.
class DurationRow final : public QWidget {
 public:
  DurationRow(BrowserIcon icon, const QString &title, const QString &description, DurationButton *button, QWidget *parent)
      : QWidget(parent), icon_(new ThemedIconLabel(icon, this)), title_(new QLabel(title, this)),
        description_(new QLabel(description, this)), note_(new QLabel(this)),
        status_(new QLabel(this)), button_(button) {
    setObjectName(QStringLiteral("settings-row"));
    setProperty("durationRow", true);
    title_->setObjectName(QStringLiteral("settings-row-title"));
    description_->setObjectName(QStringLiteral("settings-row-description"));
    note_->setObjectName(QStringLiteral("settings-row-note"));
    auto *text = new QVBoxLayout;
    text->setSpacing(3);
    for (QLabel *label : {title_, description_, note_}) {
      label->setWordWrap(true);
      text->addWidget(label);
    }
    note_->hide();
    status_->setObjectName(QStringLiteral("settings-row-status"));
    status_->setAlignment(Qt::AlignCenter);
    status_->hide();
    button_->setParent(this);
    side_ = new QVBoxLayout;
    side_->setSpacing(5);
    side_->addWidget(button_, 0, Qt::AlignHCenter);
    side_->addWidget(status_);
    body_ = new QBoxLayout(QBoxLayout::LeftToRight);
    body_->setSpacing(14);
    body_->addLayout(text, 1);
    body_->addLayout(side_);
    body_->setAlignment(side_, Qt::AlignVCenter);
    auto *line = new QHBoxLayout(this);
    line->setContentsMargins(kSide, 14, kSide, 14);
    line->setSpacing(kIconGap);
    line->addWidget(icon_, 0, Qt::AlignTop);
    line->addLayout(body_, 1);
  }
  void setUsable(bool usable) {
    for (QWidget *part : {static_cast<QWidget *>(icon_), static_cast<QWidget *>(title_),
                          static_cast<QWidget *>(description_), static_cast<QWidget *>(button_)})
      part->setEnabled(usable);
  }
  void setTitle(const QString &title) { title_->setText(title); }
  void setNote(const QString &note) {
    note_->setText(note);
    note_->setVisible(!note.isEmpty());
  }
  void setStatus(const QString &status) {
    status_->setText(status);
    status_->setVisible(!status.isEmpty());
  }
  // The button's width changed.
  void refit() {
    const bool narrow = width() - 2 * kSide - icon_->width() - kIconGap < side_->sizeHint().width() + kMinimumText;
    const auto direction = narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
    if (body_->direction() == direction) return;
    body_->setDirection(direction);
    body_->setAlignment(side_, narrow ? Qt::AlignLeft : Qt::AlignVCenter);
    button_->updateGeometry();  // else Qt keeps the size limit of the old alignment
    updateGeometry();
  }

 protected:
  void resizeEvent(QResizeEvent *event) override {
    QWidget::resizeEvent(event);
    refit();
  }

 private:
  static constexpr int kSide = 18, kIconGap = 14, kMinimumText = 260;
  ThemedIconLabel *icon_;
  QLabel *title_, *description_, *note_, *status_;
  DurationButton *button_;
  QBoxLayout *body_ = nullptr;
  QVBoxLayout *side_ = nullptr;
};

}  // namespace dalinira::settings_ui
