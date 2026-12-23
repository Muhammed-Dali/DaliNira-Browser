#pragma once

#include <QLayout>
#include <QList>
#include <QWidget>

namespace dalinira::settings_ui {

// Puts its widgets side by side and continues on the next line when the
// width runs out, so nothing is cut in a narrow window.
class FlowLayout final : public QLayout {
 public:
  explicit FlowLayout(int gap, QWidget *parent = nullptr) : QLayout(parent), gap_(gap) {
    setContentsMargins(0, 0, 0, 0);
  }
  ~FlowLayout() override { qDeleteAll(items_); }

  void addItem(QLayoutItem *item) override { items_.append(item); }
  int count() const override { return int(items_.size()); }
  QLayoutItem *itemAt(int index) const override { return items_.value(index); }
  QLayoutItem *takeAt(int index) override {
    return index >= 0 && index < items_.size() ? items_.takeAt(index) : nullptr;
  }
  Qt::Orientations expandingDirections() const override { return {}; }
  bool hasHeightForWidth() const override { return true; }
  int heightForWidth(int width) const override { return place(QRect(0, 0, width, 0), false); }
  void setGeometry(const QRect &rect) override {
    QLayout::setGeometry(rect);
    place(rect, true);
  }
  // Everything on one line.
  QSize sizeHint() const override {
    QSize size;
    for (const QLayoutItem *item : items_) {
      if (item->isEmpty()) continue;
      const QSize wanted = item->sizeHint();
      size.rwidth() += wanted.width() + (size.width() > 0 ? gap_ : 0);
      size.setHeight(qMax(size.height(), wanted.height()));
    }
    return size;
  }
  // One widget to a line.
  QSize minimumSize() const override {
    QSize size;
    for (const QLayoutItem *item : items_)
      if (!item->isEmpty()) size = size.expandedTo(item->minimumSize());
    return size;
  }

 private:
  // The height used in `rect`; moves the widgets only when `apply`.
  int place(const QRect &rect, bool apply) const {
    int x = rect.x(), y = rect.y(), line = 0;
    for (QLayoutItem *item : items_) {
      if (item->isEmpty()) continue;
      const QSize size = item->sizeHint().boundedTo(QSize(qMax(rect.width(), item->minimumSize().width()), QWIDGETSIZE_MAX));
      if (x > rect.x() && x + size.width() > rect.x() + rect.width()) {
        x = rect.x();
        y += line + gap_;
        line = 0;
      }
      if (apply) item->setGeometry(QRect(QPoint(x, y), size));
      x += size.width() + gap_;
      line = qMax(line, size.height());
    }
    return y + line - rect.y();
  }

  QList<QLayoutItem *> items_;
  int gap_;
};

}  // namespace dalinira::settings_ui
