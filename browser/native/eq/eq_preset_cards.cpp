#include "eq_preset_cards.h"

#include "eq_curve.h"
#include "i18n/i18n.h"

#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QStyledItemDelegate>

#include <algorithm>
#include <cmath>

namespace {
constexpr int kRowHeight = 84;

QRect cardRect(const QRect &item) { return item.adjusted(5, 5, -5, -5); }

QRect starRect(const QRect &card) { return {card.right() - 43, card.center().y() - 18, 36, 36}; }

// Where the row's menu is opened: the measurement, or the dots.
QRect menuRect(const QRect &card, bool sources) {
  const int width = sources ? std::clamp(card.width() / 4, 110, 190) : 30;
  return {starRect(card).left() - 6 - width, card.center().y() - 15, width, 30};
}

QPolygonF starShape(const QPointF &center, double radius) {
  QPolygonF star;
  for (int i = 0; i < 10; ++i) {
    const double angle = (i * 36.0 - 90.0) * M_PI / 180.0, reach = i % 2 ? radius * 0.46 : radius;
    star.append(center + QPointF(std::cos(angle), std::sin(angle)) * reach);
  }
  return star;
}

class CardDelegate final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  bool showFocus = false;  // only for keyboard users
  QSize cell;

  QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override { return cell; }

  void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override {
    const auto *model = static_cast<const EqPresetCardModel *>(index.model());
    const EqPresetCard &card = model->card(index.row());
    const bool selected = index.data(EqPresetCardModel::SelectedRole).toBool();
    const bool hovered = option.state & QStyle::State_MouseOver;
    const QRect r = cardRect(option.rect);
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->setPen(QPen(QColor(selected ? 0xff27c8ef : hovered ? 0xff287c93 : 0xff1b5362), selected ? 1.6 : 1.0));
    p->setBrush(QColor(selected ? 0xff092530 : hovered ? 0xff111c22 : 0xff0e151a));
    p->drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);
    if (showFocus && (option.state & QStyle::State_HasFocus)) {
      p->setPen(QPen(QColor(0xffdcfaff), 1.0, Qt::DotLine));
      p->setBrush(Qt::NoBrush);
      p->drawRoundedRect(QRectF(r).adjusted(4, 4, -4, -4), 9, 9);
    }

    const QRect menu = menuRect(r, model->hasSources());
    const int free = menu.left() - 16 - (r.left() + 16);
    using dalinira::eq::kCurveHeight, dalinira::eq::kCurveWidth;
    const int graphWidth = free > kCurveWidth + 176 ? kCurveWidth : 0;
    const QRect graph(menu.left() - 16 - graphWidth, r.top() + (r.height() - kCurveHeight) / 2, graphWidth, kCurveHeight);
    const QRect text(r.left() + 16, r.center().y() - 22, free - (graphWidth ? graphWidth + 16 : 0), 44);
    QRect name(text.left(), text.top(), text.width(), 23);
    if (card.detail.isEmpty()) name.moveTop(r.center().y() - 11);
    if (selected) {
      const QRectF mark(name.left(), name.center().y() - 8, 17, 17);
      p->setPen(Qt::NoPen);
      p->setBrush(QColor(0xff27c8ef));
      p->drawEllipse(mark);
      p->setPen(QPen(QColor(0xff04222a), 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      p->setBrush(Qt::NoBrush);
      QPainterPath tick(mark.topLeft() + QPointF(4.8, 8.8));
      tick.lineTo(mark.topLeft() + QPointF(7.6, 11.6));
      tick.lineTo(mark.topLeft() + QPointF(12.4, 5.8));
      p->drawPath(tick);
      name.setLeft(name.left() + 25);
    }
    QFont font = option.font;
    font.setPixelSize(14);
    font.setBold(true);
    p->setFont(font);
    p->setPen(QColor(0xffdcfaff));
    p->drawText(name, Qt::AlignLeft | Qt::AlignVCenter, p->fontMetrics().elidedText(card.name, Qt::ElideRight, name.width()));
    font.setPixelSize(12);
    font.setBold(false);
    p->setFont(font);
    p->setPen(QColor(0xff9caab4));
    p->drawText(QRect(text.left(), text.top() + 23, text.width(), 20), Qt::AlignLeft | Qt::AlignVCenter,
                p->fontMetrics().elidedText(card.detail, Qt::ElideRight, text.width()));

    if (!card.source.isEmpty()) {
      if (card.hasMenu) {
        p->setPen(QColor(hovered ? 0xff6fc3da : 0xff456171));
        p->setBrush(QColor(0xff1b2830));
        p->drawRoundedRect(QRectF(menu).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
        const QPointF arrow(menu.right() - 15, menu.center().y() + 1);
        p->setPen(QPen(QColor(0xffe6f1f5), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p->drawPolyline(QPolygonF({arrow + QPointF(-4, -2), arrow + QPointF(0, 2), arrow + QPointF(4, -2)}));
      }
      p->setPen(QColor(card.hasMenu ? 0xffe6f1f5 : 0xff9caab4));
      const QRect label = menu.adjusted(11, 0, card.hasMenu ? -27 : -4, 0);
      p->drawText(label, Qt::AlignLeft | Qt::AlignVCenter, p->fontMetrics().elidedText(card.source, Qt::ElideRight, label.width()));
    } else if (card.hasMenu) {
      p->setPen(Qt::NoPen);
      p->setBrush(QColor(hovered ? 0xffe6f1f5 : 0xff9caab4));
      for (const int dy : {-6, 0, 6}) p->drawEllipse(QPointF(menu.right() - 14, menu.center().y() + dy), 1.8, 1.8);
    }
    if (graph.width() > 0) dalinira::eq::paintCurve(*p, graph, card.bands);
    p->setPen(QPen(QColor(card.favorite ? 0xffffd24a : hovered ? 0xffe6f1f5 : 0xff6f8089), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p->setBrush(card.favorite ? QBrush(QColor(0xffffd24a)) : Qt::NoBrush);
    p->drawPolygon(starShape(QRectF(starRect(r)).center(), 9.5));
    p->restore();
  }
};
}  // namespace

QVariant EqPresetCardModel::data(const QModelIndex &index, int role) const {
  if (!index.isValid() || index.row() >= cards_.size()) return {};
  const EqPresetCard &card = cards_.at(index.row());
  const bool selected = card.id == selectedId_;
  switch (role) {
    case Qt::DisplayRole: return card.name;
    case IdRole: return card.id;
    case SelectedRole: return selected;
    case FavoriteRole: return card.favorite;
    case Qt::ToolTipRole: return card.detail.isEmpty() ? card.name : card.name + QLatin1Char('\n') + card.detail;
    case Qt::AccessibleTextRole: {
      QStringList parts{card.name};
      if (selected) parts.append(I18n::text(QStringLiteral("eq.selected")));
      if (card.favorite) parts.append(I18n::text(QStringLiteral("eq.favorite")));
      if (!card.detail.isEmpty()) parts.append(card.detail);
      if (!card.source.isEmpty()) parts.append(I18n::text(QStringLiteral("eq.measured_by")).arg(card.source));
      return parts.join(QStringLiteral(", "));
    }
    default: return {};
  }
}

void EqPresetCardModel::setCards(QVector<EqPresetCard> cards) {
  beginResetModel();
  cards_ = std::move(cards);
  hasSources_ = std::any_of(cards_.cbegin(), cards_.cend(), [](const EqPresetCard &card) { return !card.source.isEmpty(); });
  endResetModel();
}

void EqPresetCardModel::setSelectedId(const QString &id) {
  if (id == selectedId_) return;
  selectedId_ = id;
  if (!cards_.isEmpty()) emit dataChanged(index(0), index(int(cards_.size()) - 1), {SelectedRole, Qt::AccessibleTextRole});
}

int EqPresetCardModel::rowOf(const QString &id) const {
  for (int row = 0; row < cards_.size(); ++row)
    if (cards_[row].id == id) return row;
  return -1;
}

EqPresetCardView::EqPresetCardView(QWidget *parent) : QListView(parent) {
  setItemDelegate(new CardDelegate(this));
  setFlow(QListView::LeftToRight);
  setWrapping(true);
  setResizeMode(QListView::Adjust);
  setUniformItemSizes(true);
  setSelectionMode(QAbstractItemView::SingleSelection);
  setEditTriggers(QAbstractItemView::NoEditTriggers);
  setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  setMouseTracking(true);
  setFrameShape(QFrame::NoFrame);
}

void EqPresetCardView::updateGrid() {
  // The scroll bar's place is always left free, so nothing moves sideways
  // when it appears.
  const QSize grid(std::max(1, width() - verticalScrollBar()->sizeHint().width() - 2), kRowHeight);
  if (grid != gridSize()) {
    static_cast<CardDelegate *>(itemDelegate())->cell = grid;
    setGridSize(grid);
  }
  verticalScrollBar()->setSingleStep(grid.height() / 3);
}

void EqPresetCardView::resizeEvent(QResizeEvent *event) {
  updateGrid();
  QListView::resizeEvent(event);
}

void EqPresetCardView::setFocusShown(bool shown) {
  static_cast<CardDelegate *>(itemDelegate())->showFocus = shown;
  viewport()->update();
}

void EqPresetCardView::focusInEvent(QFocusEvent *event) {
  if (event->reason() == Qt::TabFocusReason || event->reason() == Qt::BacktabFocusReason) setFocusShown(true);
  QListView::focusInEvent(event);
}

void EqPresetCardView::keyPressEvent(QKeyEvent *event) {
  setFocusShown(true);
  const QModelIndex index = currentIndex();
  if (index.isValid() && event->modifiers() == Qt::NoModifier) {
    switch (event->key()) {
      case Qt::Key_Space:
      case Qt::Key_Return:
      case Qt::Key_Enter:
      case Qt::Key_Select: emit chosen(index.row()); return;
      case Qt::Key_F2: emit renameRequested(index.row()); return;
      case Qt::Key_Delete: emit deleteRequested(index.row()); return;
      default: break;
    }
  }
  QListView::keyPressEvent(event);
}

void EqPresetCardView::mousePressEvent(QMouseEvent *event) {
  setFocusShown(false);
  pressed_ = event->button() == Qt::LeftButton ? indexAt(event->position().toPoint()) : QModelIndex();
  QListView::mousePressEvent(event);
}

void EqPresetCardView::mouseReleaseEvent(QMouseEvent *event) {
  QListView::mouseReleaseEvent(event);
  const QPoint at = event->position().toPoint();
  const QModelIndex index = indexAt(at);
  const bool clicked = event->button() == Qt::LeftButton && index.isValid() && pressed_ == index;
  pressed_ = QModelIndex();
  if (!clicked) return;
  const EqPresetCard &card = static_cast<EqPresetCardModel *>(model())->card(index.row());
  const QRect rect = cardRect(visualRect(index));
  if (starRect(rect).adjusted(0, -8, 7, 8).contains(at)) emit favoriteToggled(index.row());
  else if (card.hasMenu && menuRect(rect, static_cast<EqPresetCardModel *>(model())->hasSources()).adjusted(-6, -8, 5, 8).contains(at)) openMenu(index);
  else emit chosen(index.row());
}

void EqPresetCardView::contextMenuEvent(QContextMenuEvent *event) {
  const QModelIndex index = event->reason() == QContextMenuEvent::Keyboard ? currentIndex() : indexAt(event->pos());
  if (index.isValid()) openMenu(index);
}

void EqPresetCardView::openMenu(const QModelIndex &index) {
  const QRect button = menuRect(cardRect(visualRect(index)), static_cast<EqPresetCardModel *>(model())->hasSources());
  emit menuRequested(index.row(), viewport()->mapToGlobal(button.bottomLeft() + QPoint(0, 4)));
}
