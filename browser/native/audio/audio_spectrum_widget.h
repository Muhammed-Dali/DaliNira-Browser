#pragma once

#include <QElapsedTimer>
#include <QFrame>
#include <QJsonObject>
#include <QPointer>
#include <QTimer>
#include <QVector>

#include <memory>
#include <vector>

#include "live_spectrum.h"

class QToolButton;
class WebAudioEffectsController;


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

  // For the Media Player's page, which draws the same bars itself: the
  // frequency of every bar; and how many of the lowest belong to the middle
  // bar of the "center" style, the styles with their names, and the palette's
  // colours ("stops" from the bottom up).
  static std::vector<float> barFrequencies();
  static QJsonObject playerLook(const QString &palette);

  State state() const { return state_; }
  QString message() const;
  // Horizontal bar centres in this widget's coordinates.
  QVector<qreal> bandCentres() const;
  // Several thin bars per slider; the middle one stands exactly above it.
  QVector<qreal> barCentres() const;
  qreal barWidth() const;
  QVector<float> levels() const { return spectrum_.levels(); }
  float sliderLevel(int slider) const { return spectrum_.levels().value(slider * kBarsPerSlider + kBarsPerSlider / 2); }

  bool isListening() const { return spectrum_.tap() != nullptr; }
  bool isDrawing() const { return isListening() && state_ == State::Live; }
  bool hasBuffersForTest() const { return spectrum_.hasBuffers(); }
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
  void startListening(std::shared_ptr<dalinira::audio::SpectrumTap> tap);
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
  LiveSpectrum spectrum_;
  QElapsedTimer sinceStart_;
  float rainbowTurn_ = 0.0f;  // 0..1, how far the rainbow has moved
  QTimer timer_;
  State state_ = State::NoSound;
  bool inView_ = true;
  bool settling_ = false;  // just opened: no "no sound" text yet
  qsizetype bassBars_ = 0;  // how many of the lowest levels the "center" style joins in its middle bar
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
