#include "tiling/tile_overlay.h"

#include "layout/auto_hide.h"

#include <QApplication>
#include <QMouseEvent>
#include <QPalette>
#include <QWidget>
#include <algorithm>

namespace dalinira::tiling {

namespace {
constexpr int kFrameWidth = 2;
constexpr int kDropFrameWidth = 4;
constexpr int kDropInset = 6;
}

TileOverlay::TileOverlay(std::function<void(int, const QPoint &)> dragged, QObject *parent)
    : QObject(parent), dragged_(std::move(dragged)) {}

TileOverlay::~TileOverlay() {
  for (auto &w : dividers_) delete w.data();
  for (auto &w : frame_) delete w.data();
  for (auto &w : dropZone_) delete w.data();
}

QWidget *TileOverlay::strip(QVector<QPointer<QWidget>> &pool, int index, const QString &name) {
  while (pool.size() <= index) pool.append(nullptr);
  QWidget *w = pool[index];
  QWidget *host = page_->window();
  if (w && w->parentWidget() != host) {
    delete w;
    w = nullptr;
  }
  if (!w) {
    // A child of the top-level window, placed in its coordinates: a native
    // child of the page itself stayed where the page was when the page moved
    // (the bookmarks bar shows only on some tabs).
    w = new QWidget(host);
    w->setObjectName(name);
    // Its own native window: drawn above the embedded engine window.
    w->setAttribute(Qt::WA_NativeWindow);
    w->setAttribute(Qt::WA_DontCreateNativeAncestors);
    w->setProperty("daliniraNativeOverlay", true);
    w->setProperty(dalinira::layout::kPageOverlayProperty, true);
    w->setAutoFillBackground(true);
    w->installEventFilter(this);
    pool[index] = w;
  }
  return w;
}

void TileOverlay::show(QWidget *page, const QVector<QRect> &dividers, const QRect &active) {
  if (!page || dividers.isEmpty()) {
    hide();
    return;
  }
  page_ = page;
  QWidget *host = page->window();
  const auto inWindow = [page, host](const QRect &r) { return QRect(page->mapTo(host, r.topLeft()), r.size()); };
  const QPalette palette = QApplication::palette();
  for (int i = 0; i < dividers.size(); ++i) {
    QWidget *w = strip(dividers_, i, QStringLiteral("tile-divider"));
    const bool vertical = dividers[i].height() > dividers[i].width();
    w->setProperty("tileDividerIndex", i);
    w->setCursor(vertical ? Qt::SplitHCursor : Qt::SplitVCursor);
    QPalette p = w->palette();
    p.setColor(QPalette::Window, palette.color(QPalette::Window));
    w->setPalette(p);
    w->setGeometry(inWindow(dividers[i]));
    w->show();
    w->raise();
  }
  for (int i = dividers.size(); i < dividers_.size(); ++i)
    if (dividers_[i]) dividers_[i]->hide();
  // The active tile's frame: four strips just inside its edges.
  const QRect r = active;
  const QVector<QRect> edges{QRect(r.left(), r.top(), r.width(), kFrameWidth),
                             QRect(r.left(), r.bottom() - kFrameWidth + 1, r.width(), kFrameWidth),
                             QRect(r.left(), r.top(), kFrameWidth, r.height()),
                             QRect(r.right() - kFrameWidth + 1, r.top(), kFrameWidth, r.height())};
  for (int i = 0; i < edges.size(); ++i) {
    QWidget *w = strip(frame_, i, QStringLiteral("tile-active-frame"));
    QPalette p = w->palette();
    p.setColor(QPalette::Window, palette.color(QPalette::Highlight));
    w->setPalette(p);
    w->setAttribute(Qt::WA_TransparentForMouseEvents);
    w->setGeometry(inWindow(edges[i]));
    w->show();
    w->raise();
  }
}

void TileOverlay::hide() {
  for (auto &w : dividers_)
    if (w) w->hide();
  for (auto &w : frame_)
    if (w) w->hide();
  dragging_ = -1;
}

void TileOverlay::showDropZone(QWidget *page, const QRect &rect) {
  if (!page || !rect.isValid() || rect.isEmpty()) {
    hideDropZone();
    return;
  }
  const bool sameTarget = (page_ == page && lastDropRect_ == rect && dropZone_.size() == 4 &&
                           dropZone_[0] && dropZone_[0]->isVisible());
  if (sameTarget) return;
  page_ = page;
  lastDropRect_ = rect;
  QWidget *host = page->window();
  const auto inWindow = [page, host](const QRect &r) { return QRect(page->mapTo(host, r.topLeft()), r.size()); };
  const int inset = std::min({kDropInset, std::max(0, rect.width() / 6), std::max(0, rect.height() / 6)});
  const QRect r = rect.adjusted(inset, inset, -inset, -inset);
  const QPalette palette = QApplication::palette();
  const QVector<QRect> edges{QRect(r.left(), r.top(), r.width(), kDropFrameWidth),
                             QRect(r.left(), r.bottom() - kDropFrameWidth + 1, r.width(), kDropFrameWidth),
                             QRect(r.left(), r.top(), kDropFrameWidth, r.height()),
                             QRect(r.right() - kDropFrameWidth + 1, r.top(), kDropFrameWidth, r.height())};
  for (int i = 0; i < edges.size(); ++i) {
    QWidget *w = strip(dropZone_, i, QStringLiteral("tile-drop-zone"));
    QPalette p = w->palette();
    p.setColor(QPalette::Window, palette.color(QPalette::Highlight));
    w->setPalette(p);
    w->setAttribute(Qt::WA_TransparentForMouseEvents);
    w->setGeometry(inWindow(edges[i]));
    w->show();
    w->raise();
  }
}

void TileOverlay::hideDropZone() {
  for (auto &w : dropZone_)
    if (w) w->hide();
  lastDropRect_ = QRect();
}

bool TileOverlay::eventFilter(QObject *watched, QEvent *event) {
  auto *w = qobject_cast<QWidget *>(watched);
  if (!w || !page_ || w->objectName() != QLatin1String("tile-divider")) return false;
  if (event->type() == QEvent::MouseButtonPress) {
    if (static_cast<QMouseEvent *>(event)->button() != Qt::LeftButton) return false;
    dragging_ = w->property("tileDividerIndex").toInt();
    return true;
  }
  if (event->type() == QEvent::MouseMove && dragging_ >= 0) {
    const QPoint pos = page_->mapFromGlobal(static_cast<QMouseEvent *>(event)->globalPosition().toPoint());
    if (dragged_) dragged_(dragging_, pos);
    return true;
  }
  if (event->type() == QEvent::MouseButtonRelease && dragging_ >= 0) {
    dragging_ = -1;
    return true;
  }
  return false;
}

}  // namespace dalinira::tiling
