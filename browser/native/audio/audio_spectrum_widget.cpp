#include "audio_spectrum_widget.h"

#include "i18n/i18n.h"
#include "i18n/language_manager.h"
#include "i18n/widget_i18n.h"
#include "spectrum_analyzer.h"
#include "spectrum_tap.h"
#include "web_audio_effects_controller.h"

#include <QAction>
#include <QActionGroup>
#include <QHBoxLayout>
#include <QIcon>
#include <QLinearGradient>
#include <QMenu>
#include <QPainter>
#include <QPaintEvent>
#include <QPainterPath>
#include <QPixmap>
#include <QPolygonF>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <array>
#include <cmath>

namespace {
constexpr int kFrameMs = 34;        // at most 30 pictures per second
constexpr int kIdleMs = 250;        // looking for new sound without drawing
constexpr int kSettleMs = 400;      // no "no sound" text right after opening
constexpr int kSoundGapMs = 250;    // longer than any PipeWire block
constexpr int kSilenceStopMs = 3000;
constexpr float kAudiblePeak = 3e-5f;  // about -90 dBFS
constexpr float kStartLoudestDb = -18.0f;
constexpr float kLeastLoudestDb = -50.0f;  // quieter than this stays low
constexpr float kLoudestLevel = 0.94f;     // where the loudest bar stands
constexpr float kContrast = 0.45f;         // 1: height follows the amplitude
constexpr float kTiltDbPerOctave = 1.5f;   // treble carries less energy
constexpr float kRiseSeconds = 0.012f;
constexpr float kFallSeconds = 0.10f;
constexpr float kPeakHoldSeconds = 0.2f;
constexpr float kPeakAcceleration = 4.0f;  // heights per second, per second
constexpr qreal kBarGap = 2.0;
constexpr float kRainbowTurnsPerSecond = 0.1f;
constexpr QColor kPanelColour(0x03, 0x05, 0x06);  // as in the page style

struct Choice { const char *id; const char *nameKey; };
constexpr std::array<Choice, 4> kStyles{{
    {"bars", "audio.spectrum_style_bars"},
    {"led", "audio.spectrum_style_led"},
    {"wave", "audio.spectrum_style_wave"},
    {"turbine", "audio.spectrum_style_turbine"},
}};
constexpr std::array<Choice, 6> kPalettes{{
    {"blue", "audio.spectrum_color_blue"},
    {"traffic", "audio.spectrum_color_traffic"},
    {"purple", "audio.spectrum_color_purple"},
    {"orange", "audio.spectrum_color_orange"},
    {"white", "audio.spectrum_color_white"},
    {"rainbow", "audio.spectrum_color_rainbow"},
}};

// The sliders' frequencies with evenly spread steps between them; the middle
// one of every group is the slider's own.
std::vector<float> barFrequencies(int perSlider) {
  const QVector<int> &sliders = WebAudioEffectsController::equalizerFrequencies();
  std::vector<float> bars;
  bars.reserve(static_cast<std::size_t>(sliders.size() * perSlider));
  for (qsizetype i = 0; i < sliders.size(); ++i) {
    const double own = sliders[i];
    const double up = i + 1 < sliders.size() ? sliders[i + 1] / own : own / sliders[i - 1];
    const double down = i > 0 ? own / sliders[i - 1] : up;
    for (int bar = 0; bar < perSlider; ++bar) {
      const double step = static_cast<double>(bar - perSlider / 2) / perSlider;
      bars.push_back(static_cast<float>(own * std::pow(step < 0.0 ? down : up, step)));
    }
  }
  return bars;
}

QColor rainbowColour(float turn, float saturation) {
  return QColor::fromHsvF(std::min(turn - std::floor(turn), 0.9999f), saturation, 1.0f);
}

// All hues once from `from` to `to`, moved on by `turn` (0..1).
QLinearGradient rainbowGradient(QPointF from, QPointF to, float turn, float saturation) {
  QLinearGradient gradient(from, to);
  constexpr int kSteps = 12;
  for (int i = 0; i <= kSteps; ++i) {
    const float at = static_cast<float>(i) / kSteps;
    gradient.setColorAt(at, rainbowColour(at + turn, saturation));
  }
  return gradient;
}

// From the bottom (quiet) to the top (loud).
QLinearGradient paletteGradient(const QString &id, qreal bottom, qreal top) {
  QLinearGradient gradient(0, bottom, 0, top);
  if (id == QLatin1String("traffic")) {
    gradient.setColorAt(0.0, QColor(0x2b, 0xd9, 0x67));
    gradient.setColorAt(0.5, QColor(0xa8, 0xe0, 0x3a));
    gradient.setColorAt(0.72, QColor(0xff, 0xd2, 0x3a));
    gradient.setColorAt(1.0, QColor(0xff, 0x3f, 0x3f));
  } else if (id == QLatin1String("purple")) {
    gradient.setColorAt(0.0, QColor(0x7a, 0x3c, 0xf0));
    gradient.setColorAt(1.0, QColor(0xff, 0x62, 0xc6));
  } else if (id == QLatin1String("orange")) {
    gradient.setColorAt(0.0, QColor(0xf0, 0x62, 0x0a));
    gradient.setColorAt(1.0, QColor(0xff, 0xc4, 0x5c));
  } else if (id == QLatin1String("white")) {
    gradient.setColorAt(0.0, QColor(0xf2, 0xf6, 0xf8));
    gradient.setColorAt(1.0, QColor(0xf2, 0xf6, 0xf8));
  } else if (id == QLatin1String("rainbow")) {
    return rainbowGradient({0, bottom}, {0, top}, 0.0f, 0.85f);
  } else {
    gradient.setColorAt(0.0, QColor(0x1b, 0xa9, 0xd3));
    gradient.setColorAt(1.0, QColor(0x74, 0xe4, 0xff));
  }
  return gradient;
}

QIcon drawnIcon(const std::function<void(QPainter &)> &draw) {
  QPixmap pixmap(48, 48);  // 16 px at up to three times the density
  pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.scale(3, 3);
  draw(painter);
  painter.end();
  return QIcon(pixmap);
}

QIcon switchIcon(bool on) {
  return drawnIcon([on](QPainter &painter) {
    painter.setPen(QPen(on ? QColor(0x27, 0xd2, 0xff) : QColor(0x7c, 0x8a, 0x92), 1.8, Qt::SolidLine, Qt::RoundCap));
    painter.drawArc(QRectF(2.5, 3, 11, 11), 125 * 16, 290 * 16);
    painter.drawLine(QPointF(8, 1.8), QPointF(8, 7.5));
  });
}

QIcon styleIcon(const QString &style) {
  return drawnIcon([&style](QPainter &painter) {
    const QColor colour(0xc9, 0xd7, 0xdf);
    if (style == QLatin1String("wave")) {
      QPainterPath path(QPointF(1.5, 11));
      path.cubicTo(QPointF(5, 11), QPointF(4.5, 3.5), QPointF(8, 3.5));
      path.cubicTo(QPointF(11.5, 3.5), QPointF(11, 9), QPointF(14.5, 9));
      painter.setPen(QPen(colour, 1.8, Qt::SolidLine, Qt::RoundCap));
      painter.drawPath(path);
      return;
    }
    if (style == QLatin1String("turbine")) {
      constexpr qreal halves[] = {3, 6.5, 4.5};
      for (int i = 0; i < 3; ++i) painter.fillRect(QRectF(2 + i * 4.5, 8 - halves[i], 3, 2 * halves[i]), colour);
      return;
    }
    constexpr qreal heights[] = {6, 12, 9};
    for (int i = 0; i < 3; ++i) painter.fillRect(QRectF(2 + i * 4.5, 14 - heights[i], 3, heights[i]), colour);
    if (style == QLatin1String("led")) {
      painter.setCompositionMode(QPainter::CompositionMode_Clear);
      for (const qreal y : {4.0, 7.0, 10.0}) painter.fillRect(QRectF(0, y, 16, 1), Qt::black);
    }
  });
}

QIcon paletteIcon(const QString &palette) {
  return drawnIcon([&palette](QPainter &painter) {
    painter.setPen(Qt::NoPen);
    painter.setBrush(paletteGradient(palette, 13, 3));
    painter.drawEllipse(QRectF(2.5, 2.5, 11, 11));
  });
}
}  // namespace

// Only this opaque surface is painted for a new picture; the styled frame,
// card and page behind it are not.
class AudioSpectrumWidget::Plot final : public QWidget {
 public:
  explicit Plot(AudioSpectrumWidget *owner) : QWidget(owner), owner_(owner) {
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    hide();
  }

 protected:
  void paintEvent(QPaintEvent *event) override {
    QPainter painter(this);
    painter.fillRect(event->rect(), kPanelColour);
    painter.translate(-pos());
    owner_->paintBands(painter);
  }

 private:
  AudioSpectrumWidget *owner_;
};

AudioSpectrumWidget::AudioSpectrumWidget(WebAudioEffectsController *controller, QWidget *parent)
    : QFrame(parent), controller_(controller) {
  const qsizetype bands = WebAudioEffectsController::equalizerFrequencies().size() * kBarsPerSlider;
  levels_.fill(0.0f, bands);
  peaks_.fill(0.0f, bands);
  peakHold_.fill(0.0f, bands);
  dalinira::i18n::bindAccessibleName(this, QStringLiteral("audio.spectrum_name"));
  setStyleSheet(QStringLiteral(R"CSS(
    QToolButton { background: transparent; border: 1px solid transparent; border-radius: 5px; padding: 0; }
    QToolButton:hover { background: #14242b; border-color: #28566a; }
    QToolButton:focus { border-color: #27d2ff; }
    QToolButton::menu-indicator { image: none; width: 0; }
    QMenu { color: #e4edf1; background: #11171b; border: 1px solid #28566a; padding: 4px; }
    QMenu::item { padding: 6px 18px 6px 26px; border-radius: 4px; }
    QMenu::item:selected { background: #123540; }
    QMenu::indicator { width: 12px; height: 12px; margin-left: 7px; }
    QMenu::indicator:checked { background: #27d2ff; border-radius: 6px; }
  )CSS"));

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(6, 4, 6, 4);
  auto *row = new QHBoxLayout;
  row->setSpacing(4);
  row->addStretch();
  const auto addButton = [this, row](const char *name, const QString &textKey) {
    auto *button = new QToolButton(this);
    button->setObjectName(QLatin1String(name));
    button->setFixedSize(24, 22);
    button->setIconSize(QSize(16, 16));
    button->setFocusPolicy(Qt::StrongFocus);
    button->setCursor(Qt::PointingHandCursor);
    dalinira::i18n::bindToolTip(button, textKey);
    dalinira::i18n::bindAccessibleName(button, textKey);
    row->addWidget(button);
    return button;
  };
  toggle_ = addButton("audio-spectrum-toggle", QStringLiteral("audio.spectrum_toggle"));
  styleButton_ = addButton("audio-spectrum-style", QStringLiteral("audio.spectrum_style"));
  paletteButton_ = addButton("audio-spectrum-palette", QStringLiteral("audio.spectrum_color"));
  layout->addLayout(row);
  layout->addStretch();

  plot_ = new Plot(this);

  toggle_->setCheckable(true);
  connect(toggle_, &QToolButton::toggled, this, [this](bool on) {
    if (controller_) controller_->setSpectrumShown(on);
  });
  const auto addMenu = [this](QToolButton *button, const auto &choices, auto choose) {
    auto *menu = new QMenu(button);
    auto *group = new QActionGroup(menu);
    for (const Choice &choice : choices) {
      QAction *action = menu->addAction(QString());
      action->setText(dalinira::i18n::bindComposed(action, "text", QString::fromLatin1(choice.nameKey)));
      action->setData(QString::fromLatin1(choice.id));
      action->setCheckable(true);
      group->addAction(action);
    }
    connect(group, &QActionGroup::triggered, this, [this, choose](QAction *action) {
      if (controller_) (controller_->*choose)(action->data().toString());
    });
    button->setMenu(menu);
    button->setPopupMode(QToolButton::InstantPopup);
  };
  addMenu(styleButton_, kStyles, &WebAudioEffectsController::setSpectrumStyle);
  addMenu(paletteButton_, kPalettes, &WebAudioEffectsController::setSpectrumPalette);

  timer_.setTimerType(Qt::PreciseTimer);
  connect(&timer_, &QTimer::timeout, this, &AudioSpectrumWidget::tick);
  if (controller_) {
    connect(controller_, &WebAudioEffectsController::stateChanged, this, &AudioSpectrumWidget::refreshActivity);
    connect(controller_, &WebAudioEffectsController::statusChanged, this, &AudioSpectrumWidget::refreshActivity);
    connect(controller_, &WebAudioEffectsController::spectrumSettingsChanged, this, [this] {
      refreshControls();
      refreshActivity();
    });
  }
  connect(&dalinira::i18n::LanguageManager::instance(), &dalinira::i18n::LanguageManager::languageChanged, this,
          &AudioSpectrumWidget::refreshMessage);
  refreshControls();
  refreshActivity();
  refreshMessage();
}

AudioSpectrumWidget::~AudioSpectrumWidget() { stopListening(); }

void AudioSpectrumWidget::followSliders(const QVector<QWidget *> &sliders, QWidget *content, QWidget *viewport) {
  sliders_ = QVector<QPointer<QWidget>>(sliders.cbegin(), sliders.cend());
  content_ = content;
  viewport_ = viewport;
  // Scrolled sideways or laid out anew: the bars move along.
  if (content_) content_->installEventFilter(this);
  if (viewport_) viewport_->installEventFilter(this);
}

void AudioSpectrumWidget::setScrolledIntoView(bool inView) {
  if (inView_ == inView) return;
  inView_ = inView;
  refreshActivity();
}

QString AudioSpectrumWidget::message() const {
  switch (state_) {
    case State::SwitchedOff: return I18n::text(QStringLiteral("audio.spectrum_off"));
    case State::EffectsOff: return I18n::text(QStringLiteral("audio.spectrum_effects_off"));
    case State::NoNativeBridge: return I18n::text(QStringLiteral("audio.spectrum_no_bridge"));
    case State::NoSound: return I18n::text(QStringLiteral("audio.spectrum_no_sound"));
    case State::Live: break;
  }
  return {};
}

QVector<qreal> AudioSpectrumWidget::bandCentres() const {
  QVector<qreal> centres;
  centres.reserve(sliders_.size());
  const QWidget *root = window();
  const int own = mapTo(root, QPoint()).x();
  for (const QPointer<QWidget> &slider : sliders_) {
    if (!slider || slider->window() != root) return {};
    centres.push_back(slider->mapTo(root, QPoint()).x() - own + slider->width() / 2.0);
  }
  return centres;
}

QVector<qreal> AudioSpectrumWidget::barCentres() const {
  const QVector<qreal> sliders = bandCentres();
  if (sliders.size() < 2) return {};
  QVector<qreal> bars;
  bars.reserve(sliders.size() * kBarsPerSlider);
  const qreal slot = (sliders[1] - sliders[0]) / kBarsPerSlider;
  for (const qreal slider : sliders)
    for (int bar = 0; bar < kBarsPerSlider; ++bar) bars.push_back(slider + (bar - kBarsPerSlider / 2) * slot);
  return bars;
}

qreal AudioSpectrumWidget::barWidth() const {
  const QVector<qreal> sliders = bandCentres();
  return sliders.size() < 2 ? 0.0 : std::max(2.0, (sliders[1] - sliders[0]) / kBarsPerSlider - kBarGap);
}

bool AudioSpectrumWidget::canBeSeen() const {
  if (!isVisible() || !inView_ || window()->isMinimized()) return false;
  // Wayland does not report minimising; the window is no longer exposed then.
  const QWindow *handle = window()->windowHandle();
  return !handle || handle->isExposed();
}

void AudioSpectrumWidget::watchWindow(QWidget *window) {
  if (watchedWindow_) watchedWindow_->removeEventFilter(this);
  if (watchedHandle_) watchedHandle_->removeEventFilter(this);
  watchedWindow_ = window;
  watchedHandle_ = window ? window->windowHandle() : nullptr;
  if (watchedWindow_) watchedWindow_->installEventFilter(this);
  if (watchedHandle_) watchedHandle_->installEventFilter(this);
}

void AudioSpectrumWidget::showEvent(QShowEvent *event) {
  QFrame::showEvent(event);
  watchWindow(window());
  refreshActivity();
}

void AudioSpectrumWidget::hideEvent(QHideEvent *event) {
  watchWindow(nullptr);
  stopListening();
  QFrame::hideEvent(event);
}

void AudioSpectrumWidget::resizeEvent(QResizeEvent *event) {
  QFrame::resizeEvent(event);
  plot_->setGeometry(plotRect().toAlignedRect());
}

bool AudioSpectrumWidget::eventFilter(QObject *watched, QEvent *event) {
  const QEvent::Type type = event->type();
  if (watched == watchedWindow_) {
    if (type == QEvent::WinIdChange) watchWindow(window());
    if (type == QEvent::WindowStateChange || type == QEvent::WinIdChange) refreshActivity();
  } else if (watched == watchedHandle_) {
    if (type == QEvent::Expose) refreshActivity();
  } else if ((type == QEvent::Move || type == QEvent::Resize) && isDrawing()) {
    plot_->update();
  }
  return QFrame::eventFilter(watched, event);
}

void AudioSpectrumWidget::refreshActivity() {
  const std::shared_ptr<dalinira::audio::SpectrumTap> source = controller_ ? controller_->spectrumTap() : nullptr;
  State blocked = State::Live;
  if (controller_ && !controller_->spectrumShown()) blocked = State::SwitchedOff;
  else if (controller_ && !controller_->enabled()) blocked = State::EffectsOff;
  else if (!source) blocked = State::NoNativeBridge;
  if (blocked != State::Live) {
    stopListening();
    setState(blocked);
    return;
  }
  if (state_ != State::Live) setState(State::NoSound);
  if (!canBeSeen()) {
    stopListening();
  } else if (tap_ != source) {
    stopListening();
    tap_ = source;
    startListening();
  }
}

void AudioSpectrumWidget::startListening() {
  tap_->addReader();
  lastPosition_ = startPosition_ = tap_->position();
  samples_.resize(dalinira::audio::SpectrumAnalyzer::kFrames * 2);
  sinceStart_.start();
  settling_ = true;
  timer_.start(kFrameMs);
}

void AudioSpectrumWidget::stopListening() {
  timer_.stop();
  settling_ = false;
  if (tap_) tap_->removeReader();
  tap_.reset();
  analyzer_.reset();
  std::vector<float>().swap(samples_);
  levels_.fill(0.0f);
  peaks_.fill(0.0f);
  peakHold_.fill(0.0f);
  if (state_ == State::Live) setState(State::NoSound);
}

void AudioSpectrumWidget::setState(State state) {
  if (state_ == state) return;
  state_ = state;
  refreshMessage();
}

void AudioSpectrumWidget::refreshMessage() {
  setAccessibleDescription(message());
  plot_->setVisible(state_ == State::Live);
  update();
}

void AudioSpectrumWidget::tick() {
  using dalinira::audio::SpectrumAnalyzer;
  if (!tap_) return;
  const std::uint64_t end = tap_->position();
  const auto fresh = static_cast<std::size_t>(std::min<std::uint64_t>(end - lastPosition_, SpectrumAnalyzer::kFrames));
  lastPosition_ = end;
  bool audible = false;
  if (fresh > 0 && tap_->read(end, samples_.data(), fresh))
    audible = std::any_of(samples_.cbegin(), samples_.cbegin() + static_cast<std::ptrdiff_t>(2 * fresh),
                          [](float sample) { return std::abs(sample) > kAudiblePeak; });
  if (audible) sinceSound_.start();

  if (state_ != State::Live) {
    if (!audible) {
      if (settling_ && sinceStart_.elapsed() >= kSettleMs) {
        settling_ = false;
        timer_.start(kIdleMs);
        update();
      }
      return;
    }
    settling_ = false;
    analyzer_ = std::make_unique<SpectrumAnalyzer>(barFrequencies(kBarsPerSlider));
    loudestDb_ = kStartLoudestDb;
    sinceTick_.start();
    setState(State::Live);
    timer_.start(kFrameMs);
  }

  const float seconds = std::min(0.1f, static_cast<float>(sinceTick_.restart()) / 1000.0f);
  const std::vector<float> *decibels = nullptr;
  if (sinceSound_.elapsed() < kSoundGapMs) {
    // Only sound heard since this widget started listening; silence before it.
    const auto available = static_cast<std::size_t>(
        std::min<std::uint64_t>(end - startPosition_, SpectrumAnalyzer::kFrames));
    const auto missing = static_cast<std::ptrdiff_t>(2 * (SpectrumAnalyzer::kFrames - available));
    std::fill(samples_.begin(), samples_.begin() + missing, 0.0f);
    if (!tap_->read(end, samples_.data() + missing, available)) return;  // overtaken; the next picture is close
    decibels = &analyzer_->analyze(samples_.data(), tap_->sampleRate());
  }

  const auto bars = static_cast<std::size_t>(levels_.size());
  const auto shownDb = [&](std::size_t bar) {
    return (*decibels)[bar] + kTiltDbPerOctave * 10.0f * static_cast<float>(bar) / static_cast<float>(bars);
  };
  if (decibels) {
    float loudest = kLeastLoudestDb;
    for (std::size_t bar = 0; bar < bars; ++bar) loudest = std::max(loudest, shownDb(bar));
    // Up at once with a loud passage, down slowly after it.
    loudestDb_ += (loudest - loudestDb_) * (1.0f - std::exp(-seconds / (loudest > loudestDb_ ? 0.08f : 0.8f)));
  }
  rainbowTurn_ += seconds * kRainbowTurnsPerSecond;
  rainbowTurn_ -= std::floor(rainbowTurn_);
  const float rise = 1.0f - std::exp(-seconds / kRiseSeconds);
  const float fall = 1.0f - std::exp(-seconds / kFallSeconds);
  bool changed = false;
  bool resting = true;
  for (qsizetype band = 0; band < levels_.size(); ++band) {
    const float target = decibels
        ? std::min(1.0f, kLoudestLevel * std::pow(10.0f, (shownDb(static_cast<std::size_t>(band)) - loudestDb_) *
                                                             kContrast / 20.0f))
        : 0.0f;
    float level = levels_[band] + (target - levels_[band]) * (target > levels_[band] ? rise : fall);
    if (level < 0.004f) level = 0.0f;
    float peak = peaks_[band];
    if (level >= peak) {
      peak = level;
      peakHold_[band] = kPeakHoldSeconds;
    } else {
      peakHold_[band] -= seconds;
      if (peakHold_[band] < 0.0f) peak = std::max(level, peak + kPeakAcceleration * peakHold_[band] * seconds);
    }
    changed |= level != levels_[band] || peak != peaks_[band];
    resting &= level == 0.0f && peak == 0.0f;
    levels_[band] = level;
    peaks_[band] = peak;
  }
  if (changed) plot_->update();
  if (resting && sinceSound_.elapsed() >= kSilenceStopMs) {
    analyzer_.reset();
    setState(State::NoSound);
    timer_.start(kIdleMs);
  }
}

void AudioSpectrumWidget::refreshControls() {
  if (!controller_) return;
  {
    const QSignalBlocker blocker(toggle_);
    toggle_->setChecked(controller_->spectrumShown());
  }
  toggle_->setIcon(switchIcon(controller_->spectrumShown()));
  styleButton_->setIcon(styleIcon(controller_->spectrumStyle()));
  paletteButton_->setIcon(paletteIcon(controller_->spectrumPalette()));
  const auto mark = [](QToolButton *button, const QString &id) {
    for (QAction *action : button->menu()->actions()) action->setChecked(action->data().toString() == id);
  };
  mark(styleButton_, controller_->spectrumStyle());
  mark(paletteButton_, controller_->spectrumPalette());
  plot_->update();
}

QRectF AudioSpectrumWidget::plotRect() const { return QRectF(contentsRect()).adjusted(3, 29, -3, -5); }

void AudioSpectrumWidget::paintEvent(QPaintEvent *event) {
  QFrame::paintEvent(event);
  if (state_ == State::Live || settling_) return;
  QPainter painter(this);
  QFont textFont = font();
  textFont.setPixelSize(13);
  painter.setFont(textFont);
  painter.setPen(QColor(0x9b, 0xa7, 0xaf));
  painter.drawText(contentsRect().adjusted(16, 24, -16, -8), Qt::AlignCenter | Qt::TextWordWrap, message());
}

void AudioSpectrumWidget::paintBands(QPainter &painter) const {
  const QVector<qreal> centres = barCentres();
  if (!controller_ || centres.size() < 2 || centres.size() != levels_.size()) return;
  const QRectF plot = plotRect();
  QRectF visible = plot;
  if (viewport_ && viewport_->window() == window()) {
    const int left = viewport_->mapTo(window(), QPoint()).x() - mapTo(window(), QPoint()).x();
    visible = visible.intersected(QRectF(left, plot.top(), viewport_->width(), plot.height()));
  }
  painter.setClipRect(visible);
  const QString style = controller_->spectrumStyle();
  const bool turbine = style == QLatin1String("turbine");
  // Turbine bars grow both ways from the middle, and so do their colours.
  const qreal middle = std::round(plot.center().y());
  const bool rainbow = controller_->spectrumPalette() == QLatin1String("rainbow");
  const QPointF first(centres.first(), 0);
  const QPointF last(centres.last(), 0);
  QLinearGradient colours = rainbow
      ? rainbowGradient(first, last, rainbowTurn_, 0.85f)
      : paletteGradient(controller_->spectrumPalette(), turbine ? middle : plot.bottom(), plot.top());
  colours.setSpread(QGradient::ReflectSpread);
  const QBrush brush(colours);
  // One plain colour per bar draws a moving rainbow much cheaper than a new
  // gradient for every picture. Its peak lines take the opposite, paler colour.
  const auto along = [&](qsizetype bar) {
    return rainbowTurn_ + static_cast<float>(bar) / static_cast<float>(centres.size());
  };
  const auto barBrush = [&](qsizetype bar) { return rainbow ? QBrush(rainbowColour(along(bar), 0.85f)) : brush; };
  const auto peakBrush = [&](qsizetype bar) {
    return rainbow ? QBrush(rainbowColour(along(bar) + 0.5f, 0.4f)) : brush;
  };
  const auto heightOf = [&plot](float level) { return plot.height() * static_cast<qreal>(level); };

  if (style == QLatin1String("wave")) {
    // Softened over the neighbouring bars. Many short smoothed lines are drawn
    // several times faster than one long smoothed path.
    const auto point = [&](qsizetype bar) {
      const float before = levels_[std::max<qsizetype>(0, bar - 1)];
      const float after = levels_[std::min(levels_.size() - 1, bar + 1)];
      const float level = 0.25f * before + 0.5f * levels_[bar] + 0.25f * after;
      return QPointF(centres[bar], plot.bottom() - 1.5 - (plot.height() - 3.0) * static_cast<qreal>(level));
    };
    QPolygonF curve;
    curve.reserve(centres.size() + 2);
    for (qsizetype bar = 0; bar < centres.size(); ++bar) curve.push_back(point(bar));
    QVector<QLineF> line;
    line.reserve(curve.size() - 1);
    for (qsizetype i = 1; i < curve.size(); ++i) line.push_back({curve[i - 1], curve[i]});
    curve.push_back({centres.last(), plot.bottom()});
    curve.push_back({centres.first(), plot.bottom()});
    // The line covers the fill's edge, so only the line needs smoothing.
    painter.setPen(Qt::NoPen);
    painter.setBrush(brush);
    painter.setOpacity(0.22);
    painter.drawPolygon(curve);
    painter.setOpacity(1.0);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(brush, 2.0, Qt::SolidLine, Qt::SquareCap));
    painter.drawLines(line);
    return;
  }

  // Whole pixels with the same gap everywhere, so thin bars stay sharp.
  const qreal slot = centres[1] - centres[0];
  const auto leftOf = [&](qsizetype bar) { return std::round(centres[bar] - slot / 2.0); };
  const auto widthOf = [&](qsizetype bar) {
    return std::max(2.0, std::round(centres[bar] + slot / 2.0) - leftOf(bar) - kBarGap);
  };
  if (style == QLatin1String("led")) {
    constexpr qreal kBlock = 6.0;  // 4 px lit, 2 px gap
    const int blocks = static_cast<int>(plot.height() / kBlock);
    // Unlit blocks: a tenth of the colour, mixed beforehand because drawing
    // see-through costs more.
    QLinearGradient unlitColours = colours;
    QGradientStops stops = unlitColours.stops();
    for (QGradientStop &stop : stops) {
      const auto mix = [](int colour, int panel) { return (colour + 9 * panel) / 10; };
      stop.second = QColor(mix(stop.second.red(), kPanelColour.red()), mix(stop.second.green(), kPanelColour.green()),
                           mix(stop.second.blue(), kPanelColour.blue()));
    }
    unlitColours.setStops(stops);
    const QBrush unlit(unlitColours);
    for (qsizetype band = 0; band < centres.size(); ++band) {
      const qreal left = leftOf(band);
      const qreal width = widthOf(band);
      const int lit = static_cast<int>(std::lround(blocks * static_cast<qreal>(levels_[band])));
      painter.fillRect(QRectF(left, plot.bottom() - blocks * kBlock, width, (blocks - lit) * kBlock), unlit);
      painter.fillRect(QRectF(left, plot.bottom() - lit * kBlock, width, lit * kBlock), barBrush(band));
    }
    // The gaps, in the panel's own colour.
    for (int block = 1; block <= blocks; ++block)
      painter.fillRect(QRectF(visible.left(), plot.bottom() - block * kBlock, visible.width(), 2.0),
                       kPanelColour);
    return;
  }

  if (turbine) {
    const qreal half = middle - plot.top() - 2.0;
    for (qsizetype band = 0; band < centres.size(); ++band) {
      const qreal left = leftOf(band);
      const qreal width = widthOf(band);
      // At least a dash, so the middle line stays visible where it is quiet.
      const qreal height = std::max(1.0, std::round(half * static_cast<qreal>(levels_[band])));
      painter.fillRect(QRectF(left, middle - height, width, 2.0 * height), barBrush(band));
      if (peaks_[band] > 0.0f) {
        const qreal peak = std::max(height, std::round(half * static_cast<qreal>(peaks_[band])));
        painter.fillRect(QRectF(left, middle - peak - 2.0, width, 2.0), peakBrush(band));
        painter.fillRect(QRectF(left, middle + peak, width, 2.0), peakBrush(band));
      }
    }
    return;
  }

  for (qsizetype band = 0; band < centres.size(); ++band) {
    const qreal left = leftOf(band);
    const qreal width = widthOf(band);
    const qreal height = heightOf(levels_[band]);
    painter.fillRect(QRectF(left, plot.bottom() - height, width, height), barBrush(band));
    if (peaks_[band] > 0.0f)
      painter.fillRect(QRectF(left, std::max(plot.top(), plot.bottom() - heightOf(peaks_[band]) - 3.0), width, 2.0),
                       peakBrush(band));
  }
}
