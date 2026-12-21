#ifndef DALINIRA_TILING_TILE_OVERLAY_H_
#define DALINIRA_TILING_TILE_OVERLAY_H_

// The parts of tab tiling Qt draws over the embedded page: the dividers
// (dragged to resize) and a thin frame around the active tile. Native
// child widgets, so they stay above the engine's embedded window.

#include <QObject>
#include <QPointer>
#include <QRect>
#include <QVector>
#include <functional>

class QWidget;

namespace dalinira::tiling {

class TileOverlay : public QObject {
  Q_OBJECT
 public:
  // dragged(index, pos): divider `index` dragged to `pos` (page coordinates).
  TileOverlay(std::function<void(int, const QPoint &)> dragged, QObject *parent = nullptr);
  ~TileOverlay() override;

  // Shows `dividers` (a vertical one drags left/right) and a frame around
  // `active`, in page coordinates, over `page`; no dividers hides everything.
  void show(QWidget *page, const QVector<QRect> &dividers, const QRect &active);
  void hide();
  // Highlights a split drop zone over `page` while dragging a tab from the
  // side panel onto the page area.
  void showDropZone(QWidget *page, const QRect &rect);
  void hideDropZone();

 private:
  bool eventFilter(QObject *watched, QEvent *event) override;
  QWidget *strip(QVector<QPointer<QWidget>> &pool, int index, const QString &name);

  std::function<void(int, const QPoint &)> dragged_;
  QPointer<QWidget> page_;
  QVector<QPointer<QWidget>> dividers_;
  QVector<QPointer<QWidget>> frame_;
  QVector<QPointer<QWidget>> dropZone_;
  QRect lastDropRect_;
  int dragging_ = -1;
};

}  // namespace dalinira::tiling

#endif  // DALINIRA_TILING_TILE_OVERLAY_H_
