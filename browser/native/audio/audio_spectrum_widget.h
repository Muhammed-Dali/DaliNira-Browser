#pragma once

#include <QElapsedTimer>
#include <QFrame>
#include <QPointer>
#include <QTimer>
#include <QVector>

#include <cstdint>
#include <memory>
#include <vector>

class QToolButton;
class WebAudioEffectsController;

namespace dalinira::audio {
class SpectrumAnalyzer;
class SpectrumTap;
}

// Live level bars above the 32-band equalizer, showing the sound after the
// effects. Works only while it can be seen: hidden, minimised, scrolled away
// or switched off it has no timer, no buffers and no reader on the audio side.
class AudioSpectrumWidget final : public QFrame {
  Q_OBJECT

 public:
  enum class State { SwitchedOff, EffectsOff, NoNativeBridge, NoSound, Live };

  explicit AudioSpectrumWidget(WebAudioEffectsController *controller, QWidget *parent = nullptr);
  ~AudioSpectrumWidget() override;

  // The equalizer sliders the bars stand above, inside a sideways scrolling
  // viewport: bars follow the sliders and are cut off where they are.
  void followSliders(const QVector<QWidget *> &sliders, QWidget *content, QWidget *viewport);
  // False while the page is scrolled so far that this widget is out of view.
  void setScrolledIntoView(bool inView);

  State state() const { return state_; }
  QString message() const;
  // Horizontal bar centres in this widget's coordinates.
  QVector<qreal> bandCentres() const;
  // Several thin bars per slider; the middle one stands exactly above it.
  QVector<qreal> barCentres() const;
  qreal barWidth() const;
  QVector<float> levels() const { return levels_; }
  float sliderLevel(int slider) const { return levels_.value(slider * kBarsPerSlider + kBarsPerSlider / 2); }

  bool isListening() const { return tap_ != nullptr; }
  bool isDrawing() const { return isListening() && state_ == State::Live; }
  bool hasBuffersForTest() const { return analyzer_ != nullptr || !samples_.empty(); }
  int timerIntervalForTest() const { return timer_.isActive() ? timer_.interval() : 0; }

 protected:
  void paintEvent(QPaintEvent *event) override;
  void showEvent(QShowEvent *event) override;
  void hideEvent(QHideEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;

 private:
  static constexpr int kBarsPerSlider = 7;
  class Plot;
  void refreshActivity();
  void startListening();
  void stopListening();
  void setState(State state);
  void tick();
  bool canBeSeen() const;
  void watchWindow(QWidget *window);
  void refreshControls();
  void refreshMessage();
  QRectF plotRect() const;
  void paintBands(QPainter &painter) const;

  QPointer<WebAudioEffectsController> controller_;
  std::shared_ptr<dalinira::audio::SpectrumTap> tap_;  // set while listening
  std::unique_ptr<dalinira::audio::SpectrumAnalyzer> analyzer_;
  std::vector<float> samples_;
  std::uint64_t startPosition_ = 0;
  std::uint64_t lastPosition_ = 0;
  QElapsedTimer sinceStart_;
  QElapsedTimer sinceTick_;
  QElapsedTimer sinceSound_;
  float rainbowTurn_ = 0.0f;  // 0..1, how far the rainbow has moved
  QTimer timer_;
  State state_ = State::NoSound;
  bool inView_ = true;
  bool settling_ = false;  // just opened: no "no sound" text yet
  QVector<float> levels_;  // 0..1, as drawn
  QVector<float> peaks_;
  QVector<float> peakHold_;  // seconds left before a peak line falls; below zero: falling for so long
  float loudestDb_ = 0.0f;   // follows the loudest bar, so quiet music uses the height too
  QVector<QPointer<QWidget>> sliders_;
  QPointer<QWidget> content_;
  QPointer<QWidget> viewport_;
  QPointer<QWidget> watchedWindow_;
  QPointer<QObject> watchedHandle_;
  QWidget *plot_ = nullptr;  // shown while live
  QToolButton *toggle_ = nullptr;
  QToolButton *styleButton_ = nullptr;
  QToolButton *paletteButton_ = nullptr;
};
