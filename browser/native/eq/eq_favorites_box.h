#pragma once

#include <QComboBox>
#include <QPointer>

#include <memory>

class EqPresetStore;
class QLabel;
class WebAudioEffectsController;

// The favourites on the equalizer page: choosing one applies it. It shows the
// preset in use, or "Custom" after a slider was moved, and hides itself and
// its label while there are no favourites.
class EqFavoritesBox final : public QComboBox {
  Q_OBJECT
 public:
  EqFavoritesBox(WebAudioEffectsController *controller, QLabel *label, QWidget *parent = nullptr);

 protected:
  // Scrolling over the page must not change the sound.
  void wheelEvent(QWheelEvent *event) override;
  void paintEvent(QPaintEvent *event) override;

 private:
  void refresh();

  QPointer<WebAudioEffectsController> controller_;
  QPointer<QLabel> label_;
  std::shared_ptr<EqPresetStore> store_;
};
