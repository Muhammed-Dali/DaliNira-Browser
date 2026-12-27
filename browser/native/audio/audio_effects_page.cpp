#include "audio_effects_page.h"

#include "audio_platform_policy.h"
#include "audio_spectrum_widget.h"

#include "engine/engine_view.h"
#include "eq/eq_favorites_box.h"
#include "glow_toggle_switch.h"
#include "web_audio_effects_controller.h"
#include "microphone_effects_controller.h"
#include "microphone_meter.h"
#include "pipewire_microphone_bridge.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDial>
#include <QFocusEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QLinearGradient>
#include <QListWidget>
#include <QMouseEvent>
#include <QPushButton>
#include <QPainter>
#include <QProgressBar>
#include <QRadialGradient>
#include <QScrollArea>
#include <QScrollBar>
#include <QShowEvent>
#include <QHideEvent>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QSlider>
#include <QTimer>
#include <QWheelEvent>
#include <QVBoxLayout>
#include <QtMath>

#include <QEasingCurve>
#include <QPointer>
#include <QVariantAnimation>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include "i18n/i18n.h"
#include "i18n/widget_i18n.h"
#include "i18n/language_manager.h"

namespace {
// `name` is either a catalog key ("audio.*") or an untranslated DSP proper
// name such as "De-esser".
struct ModuleDefinition { const char *id; const char *name; };

QString displayName(const char *nameOrKey) {
  const QString value = QString::fromUtf8(nameOrKey);
  return value.startsWith(QLatin1String("audio.")) ? I18n::text(value) : value;
}

// Controller status text in the active UI language (it may have been
// produced before a live language switch).
QString localizedDetail(const WebAudioEffectsController::Status &status) {
  if (status.detailKey.isEmpty()) return I18n::retranslated(status.detail);
  QString text = I18n::text(status.detailKey);
  for (const QString &arg : status.detailArgs) text = text.arg(arg);
  return text;
}

// Argument for a live-retranslated composed string (widget_i18n.h bind*).
QString nameArg(const char *nameOrKey) {
  const QString value = QString::fromUtf8(nameOrKey);
  return value.startsWith(QLatin1String("audio.")) ? QLatin1Char('@') + value : value;
}
constexpr std::array<ModuleDefinition, 15> kModules = {{
    {"output", "audio.module_output"}, {"microphone", "audio.module_microphone"},
    {"eq32", "audio.module_eq32"},
    {"reverb", "audio.reverb_heading"}, {"compressor", "audio.module_compressor"},
    {"limiter", "audio.limiter"}, {"bassboost", "audio.module_bass_booster"},
    {"autogain", "audio.auto_gain"}, {"peq", "audio.module_parametric"},
    {"crossfeed", "audio.module_crossfeed"}, {"spatialaudio", "audio.module_spatial_audio"},
    {"exciter", "audio.module_exciter"}, {"levelling", "audio.module_levelling_night"},
    {"dialogue", "audio.module_dialogue"}, {"siteprofiles", "audio.module_site_profiles"}
}};

QIcon moduleIcon(const char *id) {
  QIcon icon;
  const QString path = QStringLiteral(":/audio-effects-icons/%1.svg").arg(QString::fromLatin1(id));
  // Explicit variants keep selection/hover from applying a coloured tint.
  for (QIcon::Mode mode : {QIcon::Normal, QIcon::Active, QIcon::Selected, QIcon::Disabled})
    icon.addFile(path, QSize(), mode);
  return icon;
}

// The picture on a button that sets several dials at once.
void setPresetIcon(QPushButton *button, const char *name) {
  button->setIcon(moduleIcon((QByteArray("preset-") + name).constData()));
  button->setIconSize(QSize(18, 18));
}

QFrame *card(QWidget *parent) {
  auto *frame = new QFrame(parent);
  frame->setObjectName(QStringLiteral("audio-effects-card"));
  frame->setFrameShape(QFrame::StyledPanel);
  return frame;
}

QLabel *label(const QString &text, QWidget *parent, const QString &object = {}) {
  auto *result = new QLabel(text, parent);
  if (!object.isEmpty()) result->setObjectName(object);
  result->setWordWrap(true);
  return result;
}

QString frequencyLabel(int frequency) {
  if (frequency < 1000) return QString::number(frequency);
  const double kilohertz = frequency / 1000.0;
  return QStringLiteral("%1k").arg(kilohertz, 0, 'f', frequency % 1000 == 0 ? 0 : 1);
}

QString compactDecimal(double value, int maximumDecimals = 3) {
  QString text = QString::number(value, 'f', maximumDecimals);
  while (text.endsWith(QLatin1Char('0'))) text.chop(1);
  if (text.endsWith(QLatin1Char('.'))) text.chop(1);
  return text;
}

class FrequencyLabel final : public QLabel {
 public:
  explicit FrequencyLabel(const QString &text, QWidget *parent) : QLabel(text, parent) {
    setObjectName(QStringLiteral("audio-effects-eq-frequency"));
    setFixedSize(42, 30);
  }

 protected:
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setPen(QColor(QStringLiteral("#9caab4")));
    QFont font = painter.font();
    font.setPointSize(8);
    painter.setFont(font);
    painter.translate(width() / 2.0, height() / 2.0 + 3.0);
    painter.rotate(-43.0);
    painter.drawText(QRect(-24, -9, 48, 18), Qt::AlignCenter, text());
  }
};

class EffectDial final : public QDial {
 public:
  enum class Style { Tone, Reverb };

  explicit EffectDial(Style style = Style::Tone, QWidget *parent = nullptr) : QDial(parent), style_(style) {
    setNotchesVisible(false);
    setWrapping(false);
    setTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    colorTimer_.setInterval(16);
    connect(this, &QDial::valueChanged, this, [this] { updateTargetColor(); });
    connect(&colorTimer_, &QTimer::timeout, this, [this] {
      const auto step = [](int from, int to) { return from + qRound((to - from) * 0.16); };
      currentCenterColor_.setRgb(step(currentCenterColor_.red(), targetCenterColor_.red()),
                                 step(currentCenterColor_.green(), targetCenterColor_.green()),
                                 step(currentCenterColor_.blue(), targetCenterColor_.blue()));
      update();
      if (qAbs(currentCenterColor_.red() - targetCenterColor_.red()) <= 1
          && qAbs(currentCenterColor_.green() - targetCenterColor_.green()) <= 1
          && qAbs(currentCenterColor_.blue() - targetCenterColor_.blue()) <= 1) {
        currentCenterColor_ = targetCenterColor_;
        colorTimer_.stop();
      }
    });
    updateTargetColor();
  }

  void refreshColor() {
    updateTargetColor();
    update();
  }

 protected:
  void mousePressEvent(QMouseEvent *event) override {
    if (event->button() != Qt::LeftButton) { event->ignore(); return; }
    dragStartPosition_ = event->position();
    dragStartValue_ = value();
    dragging_ = true;
    setFocus(Qt::MouseFocusReason);
    grabMouse();
    event->accept();
  }

  void mouseMoveEvent(QMouseEvent *event) override {
    if (!dragging_) { event->ignore(); return; }
    // Relative vertical dragging avoids QDial's angle-boundary jumps near the top point.
    const double range = std::max(1, maximum() - minimum());
    const int next = qRound(dragStartValue_ + (dragStartPosition_.y() - event->position().y()) * range / 240.0);
    setValue(qBound(minimum(), next, maximum()));
    event->accept();
  }

  void mouseReleaseEvent(QMouseEvent *event) override {
    if (event->button() == Qt::LeftButton && dragging_) {
      dragging_ = false;
      releaseMouse();
      event->accept();
      return;
    }
    event->ignore();
  }

  void wheelEvent(QWheelEvent *event) override {
    const int steps = event->angleDelta().y() != 0 ? event->angleDelta().y() / 120
                                                    : event->pixelDelta().y() / 20;
    if (steps != 0) setValue(qBound(minimum(), value() + steps * singleStep(), maximum()));
    // Do not propagate this event to the scroll area while a dial is under the cursor.
    event->accept();
  }

  void focusOutEvent(QFocusEvent *event) override {
    if (dragging_) {
      dragging_ = false;
      releaseMouse();
    }
    QDial::focusOutEvent(event);
  }

  void paintEvent(QPaintEvent *) override {
    const qreal inset = 8.0;
    const QRectF dialRect = rect().adjusted(inset, inset, -inset, -inset);
    const QPointF centre = dialRect.center();
    const qreal radius = dialRect.width() / 2.0;
    const qreal ratio = maximum() == minimum() ? 0.5
        : qBound(0.0, (value() - minimum()) / static_cast<double>(maximum() - minimum()), 1.0);
    constexpr qreal startDegrees = 225.0;
    constexpr qreal arcDegrees = -270.0;
    const qreal angle = startDegrees + arcDegrees * ratio;

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled()) painter.setOpacity(0.3);
    if (style_ == Style::Reverb) {
      painter.setPen(Qt::NoPen);
      painter.setBrush(QColor(QStringLiteral("#262626")));
      painter.drawEllipse(dialRect);
    }
    QPen basePen(QColor(QStringLiteral("#374045")), 6.0, Qt::SolidLine, Qt::RoundCap);
    painter.setPen(basePen);
    painter.drawArc(dialRect, qRound(startDegrees * 16.0), qRound(arcDegrees * 16.0));
    QPen activePen(QColor(QStringLiteral("#29bdf1")), 6.0, Qt::SolidLine, Qt::RoundCap);
    painter.setPen(activePen);
    painter.drawArc(dialRect, qRound(startDegrees * 16.0), qRound(arcDegrees * ratio * 16.0));

    const qreal radians = qDegreesToRadians(angle);
    const QPointF knob(centre.x() + std::cos(radians) * radius, centre.y() - std::sin(radians) * radius);
    if (style_ == Style::Reverb) {
      painter.setPen(QPen(QColor(QStringLiteral("#57d8ff")), 1.4));
      painter.setBrush(QColor(QStringLiteral("#08202a")));
      painter.drawEllipse(knob, 7.0, 7.0);
      painter.setPen(Qt::NoPen);
      painter.setBrush(QColor(QStringLiteral("#696d70")));
      painter.drawEllipse(centre, 6.0, 6.0);
    } else {
      painter.setPen(QPen(QColor(QStringLiteral("#9af8b8")), 1.2));
      painter.setBrush(QColor(QStringLiteral("#159d58")));
      painter.drawEllipse(knob, 7.0, 7.0);
      painter.setPen(QPen(QColor(QStringLiteral("#05110a")), 1.0));
      painter.setBrush(QColor(QStringLiteral("#0b1711")));
      painter.drawEllipse(centre, 6.6, 6.6);
      painter.setPen(Qt::NoPen);
      painter.setBrush(currentCenterColor_);
      painter.drawEllipse(centre, 4.2, 4.2);
    }
  }

 private:
  static QColor blend(const QColor &from, const QColor &to, double amount) {
    return QColor(qRound(from.red() + (to.red() - from.red()) * amount),
                  qRound(from.green() + (to.green() - from.green()) * amount),
                  qRound(from.blue() + (to.blue() - from.blue()) * amount));
  }

  void updateTargetColor() {
    if (style_ == Style::Reverb) {
      colorTimer_.stop();
      return;
    }
    const double neutral = (minimum() + maximum()) / 2.0;
    const double range = std::max(1.0, std::max(neutral - minimum(), maximum() - neutral));
    const double intensity = qBound(0.0, std::abs(value() - neutral) / range, 1.0);
    const QColor green(QStringLiteral("#35d07f"));
    const QColor yellow(QStringLiteral("#f1d34f"));
    const QColor red(QStringLiteral("#f05b52"));
    targetCenterColor_ = intensity <= 0.5 ? blend(green, yellow, intensity * 2.0)
                                          : blend(yellow, red, (intensity - 0.5) * 2.0);
    if (!colorTimer_.isActive()) colorTimer_.start();
  }

  QColor currentCenterColor_ = QColor(QStringLiteral("#35d07f"));
  QColor targetCenterColor_ = currentCenterColor_;
  QTimer colorTimer_;
  QPointF dragStartPosition_;
  int dragStartValue_ = 0;
  bool dragging_ = false;
  Style style_ = Style::Tone;
};

// Master Gain (Preamp) dial for the Audio Output tab: preserves the original
// steel-blue circular knob body while smoothly coloring ONLY the active radial
// measurement ticks (green -> yellow -> orange -> red) and matching the inner
// circular indicator fill to the active level color.
class PreampDial final : public QDial {
 public:
  explicit PreampDial(QWidget *parent = nullptr) : QDial(parent) {
    setNotchesVisible(true);
    setWrapping(false);
    setTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    animTimer_.setInterval(16);
    connect(&animTimer_, &QTimer::timeout, this, [this] {
      const double diff = targetRatio_ - displayRatio_;
      if (std::abs(diff) <= 0.0008) {
        displayRatio_ = targetRatio_;
        animTimer_.stop();
      } else {
        displayRatio_ += diff * 0.26;
      }
      update();
    });
  }

 protected:
  void sliderChange(SliderChange change) override {
    QDial::sliderChange(change);
    if (change == SliderValueChange || change == SliderRangeChange) {
      syncTargetRatio();
    }
  }

  void wheelEvent(QWheelEvent *event) override {
    const int steps = event->angleDelta().y() != 0 ? event->angleDelta().y() / 120
                                                    : event->pixelDelta().y() / 20;
    if (steps != 0) setValue(qBound(minimum(), value() + steps * singleStep(), maximum()));
    event->accept();
  }

  void hideEvent(QHideEvent *event) override {
    animTimer_.stop();
    displayRatio_ = targetRatio_;
    QDial::hideEvent(event);
  }

  void paintEvent(QPaintEvent *) override {
    if (!hasPainted_) {
      hasPainted_ = true;
      targetRatio_ = currentRatio();
      displayRatio_ = targetRatio_;
    }

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    if (!isEnabled()) painter.setOpacity(0.35);

    const QRectF bounds(rect());
    const QPointF center = bounds.center();
    const qreal half = std::min(bounds.width(), bounds.height()) * 0.5;

    // Match standard QDial sweep: 300 degrees clockwise from 7 o'clock (240 deg)
    // around top (90 deg) to 5 o'clock (-60 deg).
    constexpr double kStartDeg = 240.0;
    constexpr double kSweepDeg = 300.0;
    constexpr int kTickCount = 49;  // -24..+24 dB => 1 dB per tick, major every 6 dB
    const double ratio = qBound(0.0, displayRatio_, 1.0);
    const double tickStep = 1.0 / static_cast<double>(kTickCount - 1);

    const qreal outerMajorR = half - 3.5;
    const qreal outerMinorR = half - 5.0;
    const qreal innerMajorR = half - 13.5;
    const qreal innerMinorR = half - 12.0;

    // 1. Radial measurement ticks: ONLY reached ticks up to the current level
    // light up along a smooth green -> lime -> yellow -> orange -> red ramp.
    for (int i = 0; i < kTickCount; ++i) {
      const double tickT = static_cast<double>(i) * tickStep;
      const double deg = kStartDeg - kSweepDeg * tickT;
      const double rad = qDegreesToRadians(deg);
      const qreal cosA = std::cos(rad);
      const qreal sinA = std::sin(rad);
      const bool major = (i % 6 == 0);

      double active = 0.0;
      if (tickT <= ratio) {
        active = 1.0;
      } else if (tickT - ratio < tickStep) {
        active = 1.0 - (tickT - ratio) / tickStep;
      }

      const QColor inactiveColor = major ? QColor(QStringLiteral("#46535c"))
                                         : QColor(QStringLiteral("#333d45"));
      const QColor tickColor = active > 0.001 ? blendColor(inactiveColor, levelColor(tickT), active)
                                              : inactiveColor;
      const qreal penWidth = (major ? 1.85 : 1.45) + (active * 0.35);

      const qreal rIn = major ? innerMajorR : innerMinorR;
      const qreal rOut = major ? outerMajorR : outerMinorR;
      const QPointF p1(center.x() + cosA * rIn, center.y() - sinA * rIn);
      const QPointF p2(center.x() + cosA * rOut, center.y() - sinA * rOut);

      painter.setPen(QPen(tickColor, penWidth, Qt::SolidLine, Qt::RoundCap));
      painter.drawLine(p1, p2);
    }

    // 2. Knob body: preserve the original muted steel-blue metallic appearance.
    const qreal knobR = half - 19.5;
    const QRectF knobRect(center.x() - knobR, center.y() - knobR, knobR * 2.0, knobR * 2.0);

    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(12, 18, 23, 180));
    painter.drawEllipse(knobRect.translated(0.0, 1.5).adjusted(-1.0, -1.0, 1.0, 1.0));

    QLinearGradient bodyGrad(knobRect.topLeft(), knobRect.bottomRight());
    bodyGrad.setColorAt(0.0, QColor(QStringLiteral("#84b3ca")));
    bodyGrad.setColorAt(0.5, QColor(QStringLiteral("#76a2b8")));
    bodyGrad.setColorAt(1.0, QColor(QStringLiteral("#648ca0")));
    painter.setBrush(bodyGrad);
    painter.setPen(QPen(QColor(QStringLiteral("#3a5361")), 1.2));
    painter.drawEllipse(knobRect);

    // Subtle inner rim highlight so the knob keeps its clean machined edge.
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(255, 255, 255, 38), 1.0));
    painter.drawEllipse(knobRect.adjusted(1.2, 1.2, -1.2, -1.2));

    // 3. Inner circular indicator dot: matches the active level color smoothly.
    const double activeDeg = kStartDeg - kSweepDeg * ratio;
    const double activeRad = qDegreesToRadians(activeDeg);
    const qreal dotOrbit = knobR - 11.5;
    const QPointF dotCenter(center.x() + std::cos(activeRad) * dotOrbit,
                            center.y() - std::sin(activeRad) * dotOrbit);
    const qreal dotR = 6.2;

    const QColor activeColor = levelColor(ratio);
    QRadialGradient dotGrad(dotCenter.x() - dotR * 0.25, dotCenter.y() - dotR * 0.25, dotR * 1.35);
    dotGrad.setColorAt(0.0, activeColor.lighter(128));
    dotGrad.setColorAt(0.55, activeColor);
    dotGrad.setColorAt(1.0, activeColor.darker(130));

    painter.setPen(QPen(QColor(255, 255, 255, 70), 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(dotCenter, dotR + 0.9, dotR + 0.9);

    painter.setPen(QPen(QColor(QStringLiteral("#273e4b")), 1.3));
    painter.setBrush(dotGrad);
    painter.drawEllipse(dotCenter, dotR, dotR);
  }

 private:
  static QColor blendColor(const QColor &a, const QColor &b, double t) {
    const double k = qBound(0.0, t, 1.0);
    return QColor(qRound(a.red() + (b.red() - a.red()) * k),
                  qRound(a.green() + (b.green() - a.green()) * k),
                  qRound(a.blue() + (b.blue() - a.blue()) * k));
  }

  static QColor levelColor(double t) {
    const double x = qBound(0.0, t, 1.0);
    struct Stop { double pos; QColor color; };
    static const Stop kStops[] = {
        {0.00, QColor(QStringLiteral("#22c55e"))},  // Emerald green (start)
        {0.32, QColor(QStringLiteral("#84cc16"))},  // Lime green
        {0.56, QColor(QStringLiteral("#facc15"))},  // Warm yellow
        {0.78, QColor(QStringLiteral("#f97316"))},  // Orange
        {1.00, QColor(QStringLiteral("#ef4444"))},  // Vibrant red (max)
    };
    for (std::size_t i = 0; i + 1 < std::size(kStops); ++i) {
      if (x <= kStops[i + 1].pos) {
        const double localT = (x - kStops[i].pos) / (kStops[i + 1].pos - kStops[i].pos);
        return blendColor(kStops[i].color, kStops[i + 1].color, localT);
      }
    }
    return kStops[std::size(kStops) - 1].color;
  }

  double currentRatio() const {
    const int span = maximum() - minimum();
    if (span <= 0) return 0.5;
    return qBound(0.0, static_cast<double>(value() - minimum()) / static_cast<double>(span), 1.0);
  }

  void syncTargetRatio() {
    targetRatio_ = currentRatio();
    if (!hasPainted_ || !isVisible()) {
      displayRatio_ = targetRatio_;
      animTimer_.stop();
      update();
      return;
    }
    if (!animTimer_.isActive()) animTimer_.start();
  }

  double displayRatio_ = 0.5;
  double targetRatio_ = 0.5;
  bool hasPainted_ = false;
  QTimer animTimer_;
};
}  // namespace

AudioEffectsPage::AudioEffectsPage(WebAudioEffectsController *controller, QWidget *parent)
    : QWidget(parent), controller_(controller) {
  setObjectName(QStringLiteral("audio-effects-page"));
  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  auto *top = new QFrame(this);
  top->setObjectName(QStringLiteral("audio-effects-topbar"));
  auto *topLayout = new QHBoxLayout(top);
  topLayout->setContentsMargins(18, 10, 18, 10);
  auto *icon = label({}, top, QStringLiteral("audio-effects-top-icon"));
  icon->setPixmap(moduleIcon("output").pixmap(22, 22));
  icon->setAlignment(Qt::AlignCenter);
  icon->setFixedSize(30, 30);
  globalToggle_ = new GlowToggleSwitch(top);
  globalToggle_->setObjectName(QStringLiteral("audio-effects-global-toggle"));
  globalToggle_->setChecked(controller_ && controller_->enabled());
  // The switch alone toggles; its state is spelled out in a plain label
  // beside it, sized by its own (bold) font so it is never clipped.
  globalStateLabel_ = label({}, top, QStringLiteral("audio-effects-global-state"));
  globalStateLabel_->setTextInteractionFlags(Qt::NoTextInteraction);
  globalStateLabel_->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
  statusLabel_ = label({}, top, QStringLiteral("audio-effects-runtime-status"));
  statusLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  topLayout->addWidget(icon);
  topLayout->addWidget(globalToggle_);
  topLayout->addSpacing(8);
  topLayout->addWidget(globalStateLabel_);
  topLayout->addStretch();
  topLayout->addWidget(statusLabel_);
  root->addWidget(top);

  auto *body = new QFrame(this);
  auto *bodyLayout = new QHBoxLayout(body);
  bodyLayout->setContentsMargins(0, 0, 0, 0);
  bodyLayout->setSpacing(0);
  navigation_ = new QListWidget(body);
  navigation_->setObjectName(QStringLiteral("audio-effects-navigation"));
  navigation_->setIconSize(QSize(20, 20));
  navigation_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  for (const ModuleDefinition &module : kModules) {
    auto *item = new QListWidgetItem(moduleIcon(module.id), QString());
    dalinira::i18n::bindItemText(item, QString::fromUtf8(module.name));
    item->setToolTip(displayName(module.name));
    navigation_->addItem(item);
  }
  pages_ = new QStackedWidget(body);
  pages_->setObjectName(QStringLiteral("audio-effects-module-pages"));
  createOutputPage();
  createMicrophonePage();
  createEqualizerPage();
  createReverbPage();
  createCompressorPage();
  createLimiterPage();
  createBassEnhancerPage();
  createAutoGainPage();
  createParametricPage();
  createCrossfeedPage();
  createSpatialAudioPage();
  createExciterPage();
  createLevellingPage();
  createDialoguePage();
  createSiteProfilesPage();
  bodyLayout->addWidget(navigation_);
  bodyLayout->addWidget(pages_, 1);
  root->addWidget(body, 1);

  connect(navigation_, &QListWidget::currentRowChanged, pages_, &QStackedWidget::setCurrentIndex);
  connect(navigation_, &QListWidget::currentRowChanged, this, [this] {
    invalidatePlatformMeter();
    if (controller_) {
      controller_->setPanelVisible(isVisible(), currentSubpanelId());
    }
    updateCompressorMeterPolling();
    updateLimiterMeterPolling();
    updateAutoGainStatusPolling();
    updateMicrophonePolling();
  });
  connect(globalToggle_, &QCheckBox::toggled, controller_, &WebAudioEffectsController::setEnabled);
  controllerSyncTimer_.setSingleShot(true);
  controllerSyncTimer_.setInterval(90);
  connect(&controllerSyncTimer_, &QTimer::timeout, this, &AudioEffectsPage::updateFromController);
  if (controller_) {
    // A drag can produce dozens of state values per second.  The originating
    // control already shows the current value, so repaint the full 32-band
    // page as one short, coalesced update instead of on every audio command.
    connect(controller_, &WebAudioEffectsController::stateChanged, this, &AudioEffectsPage::scheduleControllerSync);
    connect(controller_, &WebAudioEffectsController::statusChanged, this, &AudioEffectsPage::scheduleControllerSync);
    connect(controller_, &WebAudioEffectsController::compressorGainReductionChanged, this,
            [this](double reductionDb, bool available) {
      if (!platformMeterSource_) displayReductionMeter(false, reductionDb, available);
    });
    connect(controller_, &WebAudioEffectsController::limiterReductionChanged, this,
            [this](double reductionDb, bool available) {
      if (!platformMeterSource_) displayReductionMeter(true, reductionDb, available);
    });
  }
  compressorMeterTimer_.setInterval(160);
  connect(&compressorMeterTimer_, &QTimer::timeout, this, [this] {
    requestReductionMeter(false);
  });
  limiterMeterTimer_.setInterval(160);
  connect(&limiterMeterTimer_, &QTimer::timeout, this, [this] {
    requestReductionMeter(true);
  });
  platformMeterTimeout_.setSingleShot(true);
  platformMeterTimeout_.setInterval(600);
  connect(&platformMeterTimeout_, &QTimer::timeout, this, &AudioEffectsPage::invalidatePlatformMeter);
  // Only poll while the active Auto Gain page is visible. This is a low-rate
  // runtime health check, not audio analysis: RMS samples and gain adaptation
  // remain entirely inside the browser graph.
  autoGainStatusTimer_.setInterval(1000);
  connect(&autoGainStatusTimer_, &QTimer::timeout, this, [this] {
    if (controller_) controller_->applyToAllWebViews();
  });
  navigation_->setCurrentRow(0);
  updateFromController();

  setStyleSheet(QStringLiteral(R"CSS(
    QWidget#audio-effects-page { background: #050708; color: #e9edf2; }
    QFrame#audio-effects-topbar { background: #0b1014; border-bottom: 1px solid #15333c; }
    QLabel#audio-effects-top-icon { color: #ffffff; border: 1px solid #454545; border-radius: 8px; background: #101010; font-size: 19px; }
    QLabel#audio-effects-runtime-status { color: #aebfca; font-size: 11px; }
    QLabel#audio-effects-global-state { color: #f3f5f7; font-size: 13px; font-weight: 700; }
    QListWidget#audio-effects-navigation { background: #0a0c0e; border: 0; border-right: 1px solid #20272c; min-width: 205px; max-width: 205px; padding: 8px; outline: 0; }
    QListWidget#audio-effects-navigation::item { color: #e3e8ed; min-height: 36px; margin: 2px 0; padding: 5px 8px; border: 1px solid #20272c; border-radius: 8px; font-weight: 600; }
    QListWidget#audio-effects-navigation::item:hover { background: #111c22; border-color: #287c93; }
    QListWidget#audio-effects-navigation::item:selected { background: #092530; border-color: #27c8ef; color: #edfbff; }
    QScrollArea#audio-effects-content-scroll { border: 0; background: #050708; }
    QWidget#audio-effects-reverb-content, QWidget#audio-effects-reverb-controls,
    QWidget#audio-effects-compressor-content, QWidget#audio-effects-compressor-controls,
    QWidget#audio-effects-limiter-content, QWidget#audio-effects-limiter-controls,
    QWidget#audio-effects-bass-enhancer-content, QWidget#audio-effects-bass-enhancer-controls,
    QWidget#audio-effects-auto-gain-content, QWidget#audio-effects-auto-gain-controls,
    QWidget#audio-effects-peq-content, QWidget#audio-effects-crossfeed-content, QWidget#audio-effects-peq-controls, QWidget#audio-effects-crossfeed-controls, QWidget#audio-effects-spatialaudio-content, QWidget#audio-effects-spatialaudio-controls, QWidget#audio-effects-spatialaudio-mode-page, QWidget#audio-effects-exciter-content, QWidget#audio-effects-levelling-content, QWidget#audio-effects-siteprofiles-content, QWidget#audio-effects-dialogue-content, QWidget#audio-effects-microphone-content, QWidget#audio-effects-microphone-controls, QWidget#audio-effects-night-content, QWidget#audio-effects-loudness-content, QWidget#audio-effects-exciter-controls, QWidget#audio-effects-levelling-controls, QWidget#audio-effects-siteprofiles-controls, QWidget#audio-effects-dialogue-controls, QWidget#audio-effects-night-controls, QWidget#audio-effects-loudness-controls { background: #050708; }
    QFrame#audio-effects-card { background: #0e151a; border: 1px solid #1b5362; border-radius: 12px; }
    QLabel#audio-effects-title { font-size: 24px; font-weight: 700; color: #f3f5f7; }
    QLabel#audio-effects-subtitle, QLabel#audio-effects-detail { color: #9caab4; font-size: 12px; }
    QFrame#audio-effects-reverb-header { background: #050708; border-bottom: 1px solid #121d22; min-height: 106px; }
    QFrame#audio-effects-reverb-icon { background: #101010; border: 1px solid #454545; border-radius: 18px; }
    QLabel#audio-effects-reverb-icon-glyph { color: #ffffff; font-size: 27px; font-weight: 700; }
    QLabel#audio-effects-reverb-title { font-size: 24px; font-weight: 700; color: #f4f7fa; }
    QLabel#audio-effects-reverb-subtitle { color: #aab7c1; font-size: 12px; }

    QDial#audio-effects-reverb-dial { background: #272727; border: 5px solid #333333; border-radius: 58px; }
    QLabel#audio-effects-reverb-value { color: #f3f6f8; font-size: 14px; font-weight: 700; }
    QLabel#audio-effects-reverb-label { color: #9ba7af; font-size: 11px; }
    QFrame#audio-effects-reverb-presets { background: #0b0e10; border: 1px solid #12181c; border-radius: 12px; }
    QLabel#audio-effects-reverb-presets-title { color: #d8e0e5; font-size: 13px; font-weight: 700; }
    QPushButton#audio-effects-reverb-preset { color: #d8e1ec; background: #202838; border: 1px solid #4b5970; border-radius: 8px; padding: 8px 13px; font-weight: 600; }
    QPushButton#audio-effects-reverb-preset:hover { background: #27354a; border-color: #6f9db4; }
    QPushButton#audio-effects-reverb-preset[active="true"] { color: #ecfbff; background: #0d5367; border-color: #32cbed; }
    QFrame#audio-effects-compressor-header { background: #050708; border-bottom: 1px solid #121d22; min-height: 106px; }
    QFrame#audio-effects-compressor-icon { background: #101010; border: 1px solid #454545; border-radius: 18px; }
    QLabel#audio-effects-compressor-icon-glyph { color: #ffffff; font-size: 25px; font-weight: 700; }
    QLabel#audio-effects-compressor-title { font-size: 24px; font-weight: 700; color: #f4f7fa; }
    QLabel#audio-effects-compressor-subtitle { color: #aab7c1; font-size: 12px; }
    QFrame#audio-effects-compressor-presets, QFrame#audio-effects-compressor-meter-card { background: #0b0e10; border: 1px solid #12181c; border-radius: 12px; }
    QLabel#audio-effects-compressor-presets-title, QLabel#audio-effects-compressor-meter-title { color: #d8e0e5; font-size: 13px; font-weight: 700; }
    QPushButton#audio-effects-compressor-preset { color: #d8e1ec; background: #202838; border: 1px solid #4b5970; border-radius: 8px; padding: 8px 13px; font-weight: 600; }
    QPushButton#audio-effects-compressor-preset:hover { background: #27354a; border-color: #6f9db4; }
    QPushButton#audio-effects-compressor-preset[active="true"] { color: #ecfbff; background: #0d5367; border-color: #32cbed; }
    QDial#audio-effects-compressor-dial { background: #272727; border: 5px solid #333333; border-radius: 56px; }
    QLabel#audio-effects-compressor-value { color: #f3f6f8; font-size: 14px; font-weight: 700; }
    QLabel#audio-effects-compressor-label { color: #9ba7af; font-size: 11px; }
    QLabel#audio-effects-compressor-meter-value { color: #64dcff; font-size: 13px; font-weight: 700; }
    QProgressBar#audio-effects-compressor-meter { border: 1px solid #26343b; border-radius: 7px; background: #12181c; min-height: 14px; max-height: 14px; }
    QProgressBar#audio-effects-compressor-meter::chunk { background: #35d07f; width: 3px; margin: 1px 2px 1px 0; }
    QLabel#audio-effects-compressor-meter-marker { color: #89969f; font-size: 10px; }
    QFrame#audio-effects-microphone-meter-card { background: #0b0e10; border: 1px solid #12181c; border-radius: 12px; }
    QLabel#audio-effects-microphone-device { color: #e4edf1; font-size: 13px; font-weight: 700; }
    QLabel#audio-effects-microphone-meter-label { color: #c9d4da; font-size: 12px; }
    QLabel#audio-effects-microphone-meter-value { color: #64dcff; font-size: 12px; font-weight: 700; }
    QLabel#audio-effects-microphone-reduction { color: #35d07f; font-size: 12px; font-weight: 700; }
    QLabel#audio-effects-microphone-hint { color: #89969f; font-size: 12px; }
    QPushButton#audio-effects-microphone-try { color: #04131a; background: #64dcff; border: 0; border-radius: 8px; padding: 8px 22px; font-weight: 700; }
    QPushButton#audio-effects-microphone-try:hover { background: #8be6ff; }
    QPushButton#audio-effects-microphone-try:checked { color: #e6f1f5; background: #1b2830; border: 1px solid #456171; }
    QPushButton#audio-effects-microphone-try:disabled { color: #6b767c; background: #1b2226; }
    QFrame#audio-effects-limiter-header { background: #050708; border-bottom: 1px solid #121d22; min-height: 106px; }
    QFrame#audio-effects-limiter-icon { background: #101010; border: 1px solid #454545; border-radius: 18px; }
    QLabel#audio-effects-limiter-icon-glyph { color: #ffffff; font-size: 25px; font-weight: 700; }
    QLabel#audio-effects-limiter-title { font-size: 24px; font-weight: 700; color: #f4f7fa; }
    QLabel#audio-effects-limiter-subtitle { color: #aab7c1; font-size: 12px; }
    QFrame#audio-effects-limiter-presets, QFrame#audio-effects-limiter-meter-card { background: #0b0e10; border: 1px solid #12181c; border-radius: 12px; }
    QLabel#audio-effects-limiter-presets-title, QLabel#audio-effects-limiter-meter-title { color: #d8e0e5; font-size: 13px; font-weight: 700; }
    QPushButton#audio-effects-limiter-preset { color: #d8e1ec; background: #202838; border: 1px solid #4b5970; border-radius: 8px; padding: 8px 13px; font-weight: 600; }
    QPushButton#audio-effects-limiter-preset:hover { background: #27354a; border-color: #6f9db4; }
    QPushButton#audio-effects-limiter-preset[active="true"] { color: #ecfbff; background: #0d5367; border-color: #32cbed; }
    QDial#audio-effects-limiter-dial { background: #272727; border: 5px solid #333333; border-radius: 56px; }
    QLabel#audio-effects-limiter-value { color: #f3f6f8; font-size: 14px; font-weight: 700; }
    QLabel#audio-effects-limiter-label { color: #9ba7af; font-size: 11px; }
    QLabel#audio-effects-limiter-meter-value { color: #64dcff; font-size: 13px; font-weight: 700; }
    QProgressBar#audio-effects-limiter-meter { border: 1px solid #26343b; border-radius: 7px; background: #12181c; min-height: 14px; max-height: 14px; }
    QProgressBar#audio-effects-limiter-meter::chunk { background: #35d07f; width: 3px; margin: 1px 2px 1px 0; }
    QLabel#audio-effects-limiter-meter-marker { color: #89969f; font-size: 10px; }
    QFrame#audio-effects-bass-enhancer-header { background: #050708; border-bottom: 1px solid #121d22; min-height: 106px; }
    QFrame#audio-effects-bass-enhancer-icon { background: #101010; border: 1px solid #454545; border-radius: 18px; }
    QLabel#audio-effects-bass-enhancer-icon-glyph { color: #ffffff; font-size: 25px; font-weight: 700; }
    QLabel#audio-effects-bass-enhancer-title { font-size: 24px; font-weight: 700; color: #f4f7fa; }
    QLabel#audio-effects-bass-enhancer-subtitle { color: #aab7c1; font-size: 12px; }
    QDial#audio-effects-bass-enhancer-dial { background: #272727; border: 5px solid #333333; border-radius: 58px; }
    QLabel#audio-effects-bass-enhancer-value { color: #f3f6f8; font-size: 14px; font-weight: 700; }
    QLabel#audio-effects-bass-enhancer-label { color: #9ba7af; font-size: 11px; }
    QPushButton#audio-effects-bass-enhancer-deep { color: #d8e1ec; background: #111b20; border: 1px solid #245b69; border-radius: 8px; padding: 8px 16px; font-weight: 650; }
    QPushButton#audio-effects-bass-enhancer-deep:hover { background: #15303a; border-color: #39bada; }
    QPushButton#audio-effects-bass-enhancer-deep[active="true"] { color: #ecfbff; background: #0d5367; border-color: #32cbed; }
    QFrame#audio-effects-auto-gain-header, QFrame#audio-effects-peq-header, QFrame#audio-effects-crossfeed-header, QFrame#audio-effects-spatialaudio-header, QFrame#audio-effects-exciter-header, QFrame#audio-effects-levelling-header, QFrame#audio-effects-siteprofiles-header, QFrame#audio-effects-dialogue-header, QFrame#audio-effects-microphone-header, QFrame#audio-effects-night-header, QFrame#audio-effects-loudness-header { background: #050708; border-bottom: 1px solid #121d22; min-height: 106px; }
    QFrame#audio-effects-auto-gain-icon, QFrame#audio-effects-peq-icon, QFrame#audio-effects-crossfeed-icon, QFrame#audio-effects-spatialaudio-icon, QFrame#audio-effects-exciter-icon, QFrame#audio-effects-levelling-icon, QFrame#audio-effects-siteprofiles-icon, QFrame#audio-effects-dialogue-icon, QFrame#audio-effects-microphone-icon, QFrame#audio-effects-night-icon, QFrame#audio-effects-loudness-icon { background: #101010; border: 1px solid #454545; border-radius: 18px; }
    QLabel#audio-effects-auto-gain-icon-glyph, QLabel#audio-effects-peq-icon-glyph, QLabel#audio-effects-crossfeed-icon-glyph, QLabel#audio-effects-spatialaudio-icon-glyph, QLabel#audio-effects-exciter-icon-glyph, QLabel#audio-effects-levelling-icon-glyph, QLabel#audio-effects-siteprofiles-icon-glyph, QLabel#audio-effects-dialogue-icon-glyph, QLabel#audio-effects-microphone-icon-glyph, QLabel#audio-effects-night-icon-glyph, QLabel#audio-effects-loudness-icon-glyph { color: #ffffff; font-size: 24px; font-weight: 700; }
    QLabel#audio-effects-auto-gain-title, QLabel#audio-effects-peq-title, QLabel#audio-effects-crossfeed-title, QLabel#audio-effects-spatialaudio-title, QLabel#audio-effects-exciter-title, QLabel#audio-effects-levelling-title, QLabel#audio-effects-siteprofiles-title, QLabel#audio-effects-dialogue-title, QLabel#audio-effects-microphone-title, QLabel#audio-effects-night-title, QLabel#audio-effects-loudness-title { font-size: 24px; font-weight: 700; color: #f4f7fa; }
    QLabel#audio-effects-auto-gain-subtitle, QLabel#audio-effects-peq-subtitle, QLabel#audio-effects-crossfeed-subtitle, QLabel#audio-effects-spatialaudio-subtitle, QLabel#audio-effects-exciter-subtitle, QLabel#audio-effects-levelling-subtitle, QLabel#audio-effects-siteprofiles-subtitle, QLabel#audio-effects-dialogue-subtitle, QLabel#audio-effects-microphone-subtitle, QLabel#audio-effects-night-subtitle { color: #aab7c1; font-size: 12px; }
    QDial#audio-effects-auto-gain-dial, QDial#audio-effects-peq-dial, QDial#audio-effects-crossfeed-dial, QDial#audio-effects-spatialaudio-dial, QDial#audio-effects-exciter-dial, QDial#audio-effects-levelling-dial, QDial#audio-effects-siteprofiles-dial, QDial#audio-effects-dialogue-dial, QDial#audio-effects-night-dial, QDial#audio-effects-loudness-dial { background: #272727; border: 5px solid #333333; border-radius: 64px; }
    QLabel#audio-effects-auto-gain-value, QLabel#audio-effects-peq-value, QLabel#audio-effects-crossfeed-value, QLabel#audio-effects-spatialaudio-value, QLabel#audio-effects-exciter-value, QLabel#audio-effects-levelling-value, QLabel#audio-effects-siteprofiles-value, QLabel#audio-effects-dialogue-value, QLabel#audio-effects-night-value, QLabel#audio-effects-loudness-value { color: #f3f6f8; font-size: 15px; font-weight: 700; }
    QLabel#audio-effects-auto-gain-label, QLabel#audio-effects-peq-label, QLabel#audio-effects-crossfeed-label, QLabel#audio-effects-spatialaudio-label, QLabel#audio-effects-exciter-label, QLabel#audio-effects-levelling-label, QLabel#audio-effects-siteprofiles-label, QLabel#audio-effects-dialogue-label, QLabel#audio-effects-microphone-label, QLabel#audio-effects-night-label, QLabel#audio-effects-loudness-label { color: #9ba7af; font-size: 11px; }
    QFrame#audio-effects-auto-gain-presets { background: #0b0e10; border: 1px solid #12181c; border-radius: 12px; }
    QLabel#audio-effects-auto-gain-presets-title { color: #d8e0e5; font-size: 13px; font-weight: 700; }
    QPushButton#audio-effects-auto-gain-preset { color: #d8e1ec; background: #202838; border: 1px solid #4b5970; border-radius: 8px; padding: 9px 16px; font-weight: 600; }
    QPushButton#audio-effects-auto-gain-preset:hover { background: #27354a; border-color: #6f9db4; }
    QPushButton#audio-effects-auto-gain-preset[active="true"] { color: #ecfbff; background: #0d5367; border-color: #32cbed; }
    QLabel#audio-effects-card-title { color: #dcfaff; font-size: 14px; font-weight: 700; }
    QPushButton#audio-effects-reset { color: #e6f1f5; background: #1b2830; border: 1px solid #456171; border-radius: 8px; padding: 8px 18px; font-weight: 700; }
    QPushButton#audio-effects-presets-browser { color: #04222a; background: #2fc4ea; border: 0; border-radius: 8px; padding: 8px 18px; font-weight: 700; }
    QPushButton#audio-effects-presets-browser:hover { background: #55d4f4; }
    QPushButton#audio-effects-reset:hover { background: #25393f; border-color: #6fc3da; }
    QFrame#audio-effects-siteprofiles-whitelist { background: #0b0e10; border: 1px solid #1a262c; border-radius: 10px; }
    QLabel#audio-effects-siteprofiles-whitelist-title { color: #f3f6f8; font-size: 14px; font-weight: 700; }
    QLabel#audio-effects-siteprofiles-whitelist-desc { color: #9ba7af; font-size: 12px; }
    QLineEdit#audio-effects-site-input { color: #e4edf1; background: #14191c; border: 1px solid #293439; border-radius: 5px; padding: 7px 10px; }
    QPushButton[siteButton="true"] { color: #e4edf1; background: #1b2429; border: 1px solid #293439; border-radius: 5px; padding: 6px 14px; }
    QPushButton[siteButton="true"]:hover { background: #24313a; }
    QLabel#audio-effects-site-error { color: #ff8a80; font-size: 12px; }
    QLabel#audio-effects-peq-band { color: #f4f7fa; font-size: 15px; font-weight: 700; }
    QComboBox#audio-effects-peq-type { color: #e4edf1; background: #14191c; border: 1px solid #293439; border-radius: 5px; padding: 5px 10px; min-width: 150px; }
    QComboBox#audio-effects-peq-type QAbstractItemView { color: #e4edf1; background: #11171b; border: 1px solid #28566a; selection-background-color: #123540; }
    QPushButton#audio-effects-peq-preset, QPushButton#audio-effects-spatialaudio-mode { color: #dceff5; background: #10191d; border: 1px solid #293439; border-radius: 7px; padding: 8px 14px; font-weight: 700; }
    QPushButton#audio-effects-peq-preset:hover, QPushButton#audio-effects-spatialaudio-mode:hover { background: #10303a; }
    QPushButton#audio-effects-peq-preset:checked, QPushButton#audio-effects-spatialaudio-mode:checked { background: #12586b; border-color: #27d2ff; color: #ffffff; }
    QDial#audio-effects-preamp { background: #101619; border: 5px solid #253238; border-radius: 64px; }
    QLabel#audio-effects-preamp-value { color: #f4f8fb; font-size: 17px; font-weight: 700; }
    QFrame#audio-effects-eq-analyser { background: #030506; border: 1px solid #1d2529; border-radius: 7px; }
    QFrame#audio-effects-eq-band-panel { background: #0b0f12; border: 1px solid #283338; border-radius: 7px; }
    QLabel#audio-effects-eq-value { color: #c9d7df; font-size: 10px; }
    QLabel#audio-effects-eq-frequency { color: #9caab4; font-size: 10px; }
    QSlider#audio-effects-eq-slider::groove:vertical { background: #174d63; border-radius: 4px; width: 8px; }
    QSlider#audio-effects-eq-slider::sub-page:vertical { background: #174d63; border-radius: 4px; }
    QSlider#audio-effects-eq-slider::add-page:vertical { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #1ba9d3, stop:1 #74e4ff); border-radius: 4px; }
    QSlider#audio-effects-eq-slider::handle:vertical { background: #0f2933; border: 2px solid #27d2ff; border-radius: 8px; height: 12px; width: 12px; margin: 0 -4px; }
    QPushButton#audio-effects-module-reset { color: #ecf3f6; background: #0b0f12; border: 1px solid #20272c; border-radius: 7px; padding: 8px 14px; font-weight: 700; }
    QPushButton#audio-effects-module-reset:hover { background: #111c22; border-color: #287c93; }
    QLabel#audio-effects-eq-favorites-label { color: #9caab4; }
    QComboBox#audio-effects-eq-favorites { color: #e4edf1; background: #14191c; border: 1px solid #293439; border-radius: 5px; padding: 7px 10px; }
    QComboBox#audio-effects-eq-favorites:focus { border-color: #27c8ef; }
    QComboBox#audio-effects-eq-favorites::drop-down { border: 0; width: 24px; }
    QComboBox#audio-effects-eq-favorites QAbstractItemView { color: #e4edf1; background: #11171b; border: 1px solid #28566a; selection-background-color: #123540; }
    QComboBox#audio-effects-acoustic-space { color: #e4edf1; background: #14191c; border: 1px solid #293439; border-radius: 5px; padding: 7px 10px; }
    QComboBox#audio-effects-acoustic-space::drop-down { border: 0; width: 24px; }
    QComboBox#audio-effects-acoustic-space QAbstractItemView { color: #e4edf1; background: #11171b; border: 1px solid #28566a; selection-background-color: #123540; }
    QSlider#audio-effects-balance::groove:horizontal { height: 8px; background: #202b31; border-radius: 4px; }
    QSlider#audio-effects-balance::handle:horizontal { width: 16px; margin: -5px 0; border-radius: 8px; background: #f4f7f8; border: 2px solid #18bfe8; }
    QPushButton#audio-effects-balance-quick { color: #dceff5; background: #10191d; border: 1px solid #1c6275; border-radius: 7px; padding: 7px 10px; font-weight: 700; }
    QPushButton#audio-effects-balance-quick:hover { background: #10303a; }
  )CSS"));
  // Live language switch: static strings and bound composed strings are
  // refreshed by retranslateWidgetTree; controller-driven text is recomputed.
  connect(&dalinira::i18n::LanguageManager::instance(), &dalinira::i18n::LanguageManager::languageChanged,
          this, [this] {
            dalinira::i18n::retranslateWidgetTree(this);
            for (int row = 0; row < navigation_->count() && row < static_cast<int>(kModules.size()); ++row)
              navigation_->item(row)->setToolTip(displayName(kModules[row].name));
            updateFromController();
            refreshMicrophonePanel();
          });
}

void AudioEffectsPage::scheduleControllerSync() {
  if (!controllerSyncTimer_.isActive()) controllerSyncTimer_.start();
}

int AudioEffectsPage::moduleRow(const char *id) const {
  for (int row = 0; row < static_cast<int>(kModules.size()); ++row)
    if (qstrcmp(kModules[row].id, id) == 0) return row;
  return -1;
}

void AudioEffectsPage::showModule(const char *id) {
  const int row = moduleRow(id);
  if (row >= 0) navigation_->setCurrentRow(row);
}

QString AudioEffectsPage::currentSubpanelId() const {
  if (!navigation_) return QStringLiteral("output");
  const int row = navigation_->currentRow();
  if (row >= 0 && row < static_cast<int>(kModules.size())) {
    return QString::fromLatin1(kModules[row].id);
  }
  return QStringLiteral("output");
}

void AudioEffectsPage::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  refreshSiteIcons();  // icons may have arrived since the page was built
  if (controller_) {
    controller_->setPanelVisible(true, currentSubpanelId());
  }
  updateCompressorMeterPolling();
  updateLimiterMeterPolling();
  updateAutoGainStatusPolling();
  updateMicrophonePolling();
}

void AudioEffectsPage::hideEvent(QHideEvent *event) {
  if (controller_) {
    controller_->setPanelVisible(false);
  }
  compressorMeterTimer_.stop();
  limiterMeterTimer_.stop();
  autoGainStatusTimer_.stop();
  updateMicrophonePolling();
  invalidatePlatformMeter();
  if (platformMeterSource_) {
    displayReductionMeter(false, 0.0, false);
    displayReductionMeter(true, 0.0, false);
  }
  QWidget::hideEvent(event);
}

void AudioEffectsPage::setPlatformMeterSource(std::function<dalinira::engine::EngineView *()> source) {
  invalidatePlatformMeter();
  platformMeterSource_ = std::move(source);
}

void AudioEffectsPage::invalidatePlatformMeter() {
  platformMeterTimeout_.stop();
  ++platformMeterGeneration_;
}

void AudioEffectsPage::displayReductionMeter(bool limiter, double reductionDb, bool available) {
  auto *meter = limiter ? limiterReductionMeter_ : compressorGainReductionMeter_;
  auto *value = limiter ? limiterReductionValue_ : compressorGainReductionValue_;
  if (!meter || !value) return;
  const double safeReduction = available ? qBound(limiter ? -20.0 : -24.0, reductionDb, 0.0) : 0.0;
  meter->setValue(qRound(std::abs(safeReduction) * 10.0));
  value->setText(QStringLiteral("%1 dB").arg(safeReduction, 0, 'f', 1));
}

void AudioEffectsPage::requestReductionMeter(bool limiter) {
  if (!controller_) return;
  if (!platformMeterSource_) {
    if (limiter) controller_->requestLimiterReduction();
    else controller_->requestCompressorGainReduction();
    return;
  }
  if (!isVisible() || platformMeterTimeout_.isActive()) return;
  const QPointer<dalinira::engine::EngineView> source(platformMeterSource_());
  if (!source) {
    displayReductionMeter(limiter, 0.0, false);
    return;
  }
  const quint64 generation = ++platformMeterGeneration_;
  const QPointer<WebAudioEffectsController> controller(controller_);
  platformMeterTimeout_.start();
  controller_->requestPlatformReduction(source, limiter,
      [self = QPointer<AudioEffectsPage>(this), controller, source, limiter, generation](double reductionDb, bool available) {
    if (!self || self->platformMeterGeneration_ != generation) return;
    self->platformMeterTimeout_.stop();
    if (self->isVisible() && source && self->platformMeterSource_() == source && controller && controller->enabled() &&
        (limiter ? controller->limiterEnabled() : controller->compressorEnabled()))
      self->displayReductionMeter(limiter, reductionDb, available);
  });
}

void AudioEffectsPage::updateLimiterMeterPolling() {
  const bool shouldPoll = isVisible() && navigation_ && currentSubpanelId() == QLatin1String("limiter")
      && controller_ && controller_->enabled() && controller_->limiterEnabled();
  if (shouldPoll) {
    if (!limiterMeterTimer_.isActive()) limiterMeterTimer_.start();
    requestReductionMeter(true);
    return;
  }
  limiterMeterTimer_.stop();
  if (limiterReductionMeter_) limiterReductionMeter_->setValue(0);
  if (limiterReductionValue_) limiterReductionValue_->setText(QStringLiteral("0.0 dB"));
}

void AudioEffectsPage::updateCompressorMeterPolling() {
  const bool shouldPoll = isVisible() && navigation_ && currentSubpanelId() == QLatin1String("compressor")
      && controller_ && controller_->enabled() && controller_->compressorEnabled();
  if (shouldPoll) {
    if (!compressorMeterTimer_.isActive()) compressorMeterTimer_.start();
    requestReductionMeter(false);
    return;
  }
  compressorMeterTimer_.stop();
  if (compressorGainReductionMeter_) compressorGainReductionMeter_->setValue(0);
  if (compressorGainReductionValue_) compressorGainReductionValue_->setText(QStringLiteral("0.0 dB"));
}

void AudioEffectsPage::updateAutoGainStatusPolling() {
  const bool shouldPoll = isVisible() && navigation_ && currentSubpanelId() == QLatin1String("autogain")
      && controller_ && controller_->enabled() && controller_->autoGainEnabled();
  if (shouldPoll) {
    if (!autoGainStatusTimer_.isActive()) {
      autoGainStatusTimer_.start();
      controller_->applyToAllWebViews();
    }
    return;
  }
  autoGainStatusTimer_.stop();
}

void AudioEffectsPage::createEqualizerPage() {
  auto *scroll = new QScrollArea(pages_);
  scroll->setObjectName(QStringLiteral("audio-effects-content-scroll"));
  scroll->setWidgetResizable(true);
  auto *content = new QWidget(scroll);
  auto *layout = new QVBoxLayout(content);
  // Everything on this page is meant to be seen at once, without scrolling:
  // the fixed parts are compact and the bars get the height that is left.
  layout->setContentsMargins(28, 16, 28, 16);
  layout->setSpacing(12);

  auto *header = new QHBoxLayout;
  auto *heading = new QVBoxLayout;
  heading->addWidget(label(I18n::text(QStringLiteral("audio.eq32_heading")), content, QStringLiteral("audio-effects-title")));
  heading->addWidget(label(I18n::text(QStringLiteral("audio.eq32_desc")), content,
                           QStringLiteral("audio-effects-subtitle")));
  auto *reset = new QPushButton(I18n::text(QStringLiteral("common.reset")), content);
  reset->setObjectName(QStringLiteral("audio-effects-reset"));
  header->addLayout(heading, 1);
  auto *presetBrowser = new QPushButton(I18n::text(QStringLiteral("audio.presets")), content);
  presetBrowser->setObjectName(QStringLiteral("audio-effects-presets-browser"));
  connect(presetBrowser, &QPushButton::clicked, this, &AudioEffectsPage::eqPresetBrowserRequested);
  auto *favoritesLabel = label(I18n::text(QStringLiteral("eq.favorites")), content, QStringLiteral("audio-effects-eq-favorites-label"));
  auto *favorites = new EqFavoritesBox(controller_, favoritesLabel, content);
  favorites->setObjectName(QStringLiteral("audio-effects-eq-favorites"));
  auto *tools = new QHBoxLayout;
  for (QWidget *tool : std::initializer_list<QWidget *>{favoritesLabel, favorites, presetBrowser, reset}) tools->addWidget(tool);
  header->addLayout(tools);
  header->setAlignment(tools, Qt::AlignTop);
  layout->addLayout(header);

  auto *bandsCard = card(content);
  auto *bandsLayout = new QVBoxLayout(bandsCard);
  bandsLayout->setContentsMargins(18, 14, 18, 14);
  auto *analyser = new AudioSpectrumWidget(controller_, bandsCard);
  analyser->setObjectName(QStringLiteral("audio-effects-eq-analyser"));
  analyser->setMinimumHeight(110);
  analyser->setMaximumHeight(210);
  bandsLayout->addWidget(analyser, 3);
  auto *bandPanel = new QFrame(bandsCard);
  bandPanel->setObjectName(QStringLiteral("audio-effects-eq-band-panel"));
  auto *panelLayout = new QVBoxLayout(bandPanel);
  panelLayout->setContentsMargins(12, 12, 12, 7);
  panelLayout->setSpacing(3);
  auto *bandsScroll = new QScrollArea(bandPanel);
  bandsScroll->setObjectName(QStringLiteral("audio-effects-eq-scroll"));
  bandsScroll->setWidgetResizable(true);
  bandsScroll->setFrameShape(QFrame::NoFrame);
  bandsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  bandsScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto *bandsWidget = new QWidget(bandsScroll);
  auto *bandsGrid = new QHBoxLayout(bandsWidget);
  bandsGrid->setContentsMargins(0, 0, 0, 0);
  bandsGrid->setSpacing(0);
  const QVector<int> frequencies = WebAudioEffectsController::equalizerFrequencies();
  bandsWidget->setMinimumWidth(frequencies.size() * 43);
  for (int index = 0; index < frequencies.size(); ++index) {
    auto *band = new QWidget(bandsWidget);
    band->setMinimumWidth(40);
    auto *bandLayout = new QVBoxLayout(band);
    bandLayout->setContentsMargins(2, 4, 2, 0);
    bandLayout->setSpacing(2);
    auto *value = label({}, band, QStringLiteral("audio-effects-eq-value"));
    value->setAlignment(Qt::AlignCenter);
    auto *slider = new QSlider(Qt::Vertical, band);
    slider->setObjectName(QStringLiteral("audio-effects-eq-slider"));
    // The UI must match the controller's safe ±12 dB range; a wider slider
    // would be clamped by the controller and visually jump back on the next update.
    slider->setRange(-120, 120);
    slider->setSingleStep(5);
    slider->setPageStep(10);
    slider->setTickPosition(QSlider::NoTicks);
    slider->setMinimumHeight(130);
    dalinira::i18n::bindAccessibleName(slider, QStringLiteral("audio.eq_band"), {QString::number(frequencies[index])});
    auto *frequency = new FrequencyLabel(frequencyLabel(frequencies[index]), band);
    bandLayout->addWidget(value);
    bandLayout->addWidget(slider, 1, Qt::AlignHCenter);
    bandLayout->addWidget(frequency);
    bandsGrid->addWidget(band, 1);
    equalizerSliders_.push_back(slider);
    equalizerValues_.push_back(value);
    connect(slider, &QSlider::valueChanged, this, [this, index](int value) {
      if (controller_) controller_->setEqualizerBand(index, static_cast<double>(value) / 10.0);
    });
  }
  bandsScroll->setWidget(bandsWidget);
  // Never cut off the frequencies, also with the sideways scroll bar.
  bandsScroll->setMinimumHeight(bandsWidget->minimumSizeHint().height() +
                                bandsScroll->horizontalScrollBar()->sizeHint().height());
  panelLayout->addWidget(bandsScroll);
  bandsCard->setMaximumHeight(600);
  bandsLayout->addWidget(bandPanel, 1);
  analyser->followSliders(QVector<QWidget *>(equalizerSliders_.cbegin(), equalizerSliders_.cend()), bandsWidget,
                          bandsScroll->viewport());
  // Scrolled down to the tone controls, the bars are out of view: they stop.
  const auto trackAnalyser = [scroll, content, analyser] {
    const QRect shown(-content->pos(), scroll->viewport()->size());
    analyser->setScrolledIntoView(shown.intersects(QRect(analyser->mapTo(content, QPoint()), analyser->size())));
  };
  connect(scroll->verticalScrollBar(), &QScrollBar::valueChanged, analyser, trackAnalyser);
  connect(scroll->verticalScrollBar(), &QScrollBar::rangeChanged, analyser, trackAnalyser);
  layout->addWidget(bandsCard, 1);

  auto *moduleRow = new QHBoxLayout;
  auto *toneCard = card(content);
  auto *toneLayout = new QVBoxLayout(toneCard);
  toneLayout->setContentsMargins(20, 12, 20, 12);
  toneLayout->setSpacing(8);
  auto *moduleTitle = label(I18n::text(QStringLiteral("audio.dalinira_module")), toneCard, QStringLiteral("audio-effects-card-title"));
  moduleTitle->setAlignment(Qt::AlignCenter);
  toneLayout->addWidget(moduleTitle);
  auto *dialRow = new QHBoxLayout;
  const struct { const char *title; const char *hint; QDial **dial; QLabel **value; } tones[] = {
      {"audio.tone_bass", "audio.tone_bass_desc", &bassDial_, &bassValue_},
      {"audio.tone_mid", "Peaking • 1.2 kHz", &midDial_, &midValue_},
      {"audio.tone_treble", "High shelf • 10 kHz", &trebleDial_, &trebleValue_},
      {"Stereo Expander", "Stereo Expander", &stereoExpanderDial_, &stereoExpanderValue_}
  };
  for (int index = 0; index < 4; ++index) {
    auto *column = new QVBoxLayout;
    column->setSpacing(3);
    auto *title = label(displayName(tones[index].title), toneCard, QStringLiteral("audio-effects-card-title"));
    title->setAlignment(Qt::AlignCenter);
    auto *dial = new EffectDial(EffectDial::Style::Tone, toneCard);
    dial->setObjectName(QStringLiteral("audio-effects-preamp"));
    // Tone controls use the same ±12 dB domain as the Web Audio controller.
    // A wider UI range would be clamped by the controller and visibly snap back.
    dial->setRange(index == 3 ? 0 : -120, index == 3 ? 200 : 120);
    dial->setSingleStep(index == 3 ? 1 : 5);
    dial->setPageStep(10);
    dial->refreshColor();
    dial->setNotchesVisible(true);
    dial->setFixedSize(96, 96);
    dial->setAccessibleName(displayName(tones[index].title));
    auto *value = label({}, toneCard, QStringLiteral("audio-effects-preamp-value"));
    value->setAlignment(Qt::AlignCenter);
    auto *hint = label(displayName(tones[index].hint), toneCard, QStringLiteral("audio-effects-detail"));
    hint->setAlignment(Qt::AlignCenter);
    *tones[index].dial = dial;
    *tones[index].value = value;
    column->addWidget(title);
    column->addWidget(dial, 0, Qt::AlignHCenter);
    column->addWidget(value);
    column->addWidget(hint);
    dialRow->addLayout(column, 1);
  }
  toneLayout->addLayout(dialRow);
  auto *acousticRow = new QHBoxLayout;
  acousticRow->addWidget(label(I18n::text(QStringLiteral("audio.acoustic_space")), toneCard, QStringLiteral("audio-effects-detail")));
  acousticSpaceSelect_ = new QComboBox(toneCard);
  acousticSpaceSelect_->setObjectName(QStringLiteral("audio-effects-acoustic-space"));
  acousticSpaceSelect_->addItem(I18n::text(QStringLiteral("common.off")), QStringLiteral("off"));
  acousticSpaceSelect_->addItem(I18n::text(QStringLiteral("audio.space_small_room")), QStringLiteral("small"));
  acousticSpaceSelect_->addItem(I18n::text(QStringLiteral("audio.space_medium_room")), QStringLiteral("medium"));
  acousticSpaceSelect_->addItem(I18n::text(QStringLiteral("audio.space_large_room")), QStringLiteral("large"));
  acousticSpaceSelect_->addItem(I18n::text(QStringLiteral("audio.space_hall")), QStringLiteral("hall"));
  acousticRow->addWidget(acousticSpaceSelect_, 1);
  auto *moduleReset = new QPushButton(I18n::text(QStringLiteral("audio.reset_module")), toneCard);
  moduleReset->setObjectName(QStringLiteral("audio-effects-module-reset"));
  acousticRow->addWidget(moduleReset);
  toneLayout->addLayout(acousticRow);
  moduleRow->addWidget(toneCard, 1);

  auto *balanceCard = card(content);
  balanceCard->setMinimumWidth(240);
  auto *balanceLayout = new QVBoxLayout(balanceCard);
  balanceLayout->setContentsMargins(18, 12, 18, 12);
  auto *balanceTitle = label(I18n::text(QStringLiteral("audio.balance_title")), balanceCard, QStringLiteral("audio-effects-card-title"));
  balanceTitle->setAlignment(Qt::AlignCenter);
  balanceValue_ = label({}, balanceCard, QStringLiteral("audio-effects-card-title"));
  balanceValue_->setAlignment(Qt::AlignCenter);
  balanceSlider_ = new QSlider(Qt::Horizontal, balanceCard);
  balanceSlider_->setObjectName(QStringLiteral("audio-effects-balance"));
  balanceSlider_->setRange(-100, 100);
  balanceSlider_->setSingleStep(1);
  balanceSlider_->setPageStep(10);
  balanceSlider_->setAccessibleName(I18n::text(QStringLiteral("audio.balance_accessible")));
  auto *quick = new QHBoxLayout;
  for (const int value : {-10, 0, 10}) {
    auto *button = new QPushButton(value > 0 ? QStringLiteral("+%1").arg(value) : QString::number(value), balanceCard);
    button->setObjectName(QStringLiteral("audio-effects-balance-quick"));
    quick->addWidget(button);
    connect(button, &QPushButton::clicked, this, [this, value] { if (controller_) controller_->setBalance(value); });
  }
  balanceLayout->addWidget(balanceTitle);
  balanceLayout->addWidget(balanceValue_);
  balanceLayout->addWidget(balanceSlider_);
  auto *balanceLabels = new QHBoxLayout;
  balanceLabels->addWidget(label(I18n::text(QStringLiteral("audio.left")), balanceCard, QStringLiteral("audio-effects-detail")));
  auto *centre = label(I18n::text(QStringLiteral("audio.center")), balanceCard, QStringLiteral("audio-effects-detail"));
  centre->setAlignment(Qt::AlignCenter);
  balanceLabels->addWidget(centre, 1);
  auto *right = label(I18n::text(QStringLiteral("audio.right")), balanceCard, QStringLiteral("audio-effects-detail"));
  right->setAlignment(Qt::AlignRight);
  balanceLabels->addWidget(right);
  balanceLayout->addLayout(balanceLabels);
  balanceLayout->addLayout(quick);
  balanceLayout->addStretch();
  moduleRow->addWidget(balanceCard);
  layout->addLayout(moduleRow);
  layout->addStretch();  // very tall windows
  scroll->setWidget(content);
  pages_->addWidget(scroll);

  connect(reset, &QPushButton::clicked, controller_, &WebAudioEffectsController::resetEqualizer);
  connect(bassDial_, &QDial::valueChanged, this, [this](int value) { if (controller_) controller_->setBassDb(value / 10.0); });
  connect(midDial_, &QDial::valueChanged, this, [this](int value) { if (controller_) controller_->setMidDb(value / 10.0); });
  connect(trebleDial_, &QDial::valueChanged, this, [this](int value) { if (controller_) controller_->setTrebleDb(value / 10.0); });
  connect(stereoExpanderDial_, &QDial::valueChanged, this, [this](int value) { if (controller_) controller_->setStereoExpanderPercent(value); });
  connect(balanceSlider_, &QSlider::valueChanged, this, [this](int value) { if (controller_) controller_->setBalance(value); });
  connect(acousticSpaceSelect_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (controller_ && index >= 0) controller_->setAcousticSpace(acousticSpaceSelect_->itemData(index).toString());
  });
  connect(moduleReset, &QPushButton::clicked, controller_, &WebAudioEffectsController::resetEqualizerModule);
}

void AudioEffectsPage::createOutputPage() {
  auto *scroll = new QScrollArea(pages_);
  scroll->setObjectName(QStringLiteral("audio-effects-content-scroll"));
  scroll->setWidgetResizable(true);
  auto *content = new QWidget(scroll);
  auto *layout = new QVBoxLayout(content);
  layout->setContentsMargins(28, 25, 28, 28);
  layout->setSpacing(18);

  auto *header = new QHBoxLayout;
  auto *heading = new QVBoxLayout;
  auto *title = label(I18n::text(QStringLiteral("audio.output_heading")), content, QStringLiteral("audio-effects-title"));
  auto *subtitle = label(I18n::text(QStringLiteral("audio.output_desc")), content, QStringLiteral("audio-effects-subtitle"));
  heading->addWidget(title);
  heading->addWidget(subtitle);
  auto *reset = new QPushButton(I18n::text(QStringLiteral("common.reset")), content);
  reset->setObjectName(QStringLiteral("audio-effects-reset"));
  header->addLayout(heading, 1);
  header->addWidget(reset, 0, Qt::AlignTop);
  layout->addLayout(header);

  auto *runtimeCard = card(content);
  auto *runtimeLayout = new QVBoxLayout(runtimeCard);
  runtimeLayout->setContentsMargins(16, 14, 16, 14);
  runtimeLayout->addWidget(label(I18n::text(QStringLiteral("audio.output_path")), runtimeCard, QStringLiteral("audio-effects-card-title")));
  auto *runtimeDetail = label({}, runtimeCard, QStringLiteral("audio-effects-detail"));
  runtimeDetail->setObjectName(QStringLiteral("audio-effects-output-detail"));
  runtimeLayout->addWidget(runtimeDetail);
  layout->addWidget(runtimeCard);

  auto *gainCard = card(content);
  auto *gainLayout = new QVBoxLayout(gainCard);
  gainLayout->setContentsMargins(20, 18, 20, 18);
  auto *gainTitle = label(I18n::text(QStringLiteral("audio.master_gain")), gainCard, QStringLiteral("audio-effects-card-title"));
  gainTitle->setAlignment(Qt::AlignCenter);
  preampDial_ = new PreampDial(gainCard);
  preampDial_->setObjectName(QStringLiteral("audio-effects-preamp"));
  preampDial_->setRange(-240, 240);
  preampDial_->setSingleStep(1);
  preampDial_->setPageStep(10);
  preampDial_->setNotchesVisible(true);
  preampDial_->setFixedSize(132, 132);
  preampValue_ = label({}, gainCard, QStringLiteral("audio-effects-preamp-value"));
  preampValue_->setAlignment(Qt::AlignCenter);
  auto *gainHint = label(I18n::text(QStringLiteral("audio.master_gain_desc")), gainCard, QStringLiteral("audio-effects-detail"));
  gainHint->setAlignment(Qt::AlignCenter);
  gainLayout->addWidget(gainTitle);
  gainLayout->addWidget(preampDial_, 0, Qt::AlignHCenter);
  gainLayout->addWidget(preampValue_);
  gainLayout->addWidget(gainHint);
  layout->addWidget(gainCard);
  layout->addStretch();
  scroll->setWidget(content);
  pages_->addWidget(scroll);

  connect(reset, &QPushButton::clicked, controller_, &WebAudioEffectsController::resetOutput);
  connect(preampDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setPreampDb(static_cast<double>(value) / 10.0);
  });
}

void AudioEffectsPage::createReverbPage() {
  auto *scroll = new QScrollArea(pages_);
  scroll->setObjectName(QStringLiteral("audio-effects-content-scroll"));
  scroll->setWidgetResizable(true);
  auto *content = new QWidget(scroll);
  content->setObjectName(QStringLiteral("audio-effects-reverb-content"));
  auto *layout = new QVBoxLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  auto *header = new QFrame(content);
  header->setObjectName(QStringLiteral("audio-effects-reverb-header"));
  auto *headerLayout = new QHBoxLayout(header);
  headerLayout->setContentsMargins(20, 15, 20, 15);
  headerLayout->setSpacing(10);
  auto *icon = new QFrame(header);
  icon->setObjectName(QStringLiteral("audio-effects-reverb-icon"));
  icon->setFixedSize(54, 54);
  auto *iconLayout = new QVBoxLayout(icon);
  iconLayout->setContentsMargins(0, 0, 0, 0);
  auto *glyph = label({}, icon, QStringLiteral("audio-effects-reverb-icon-glyph"));
  glyph->setPixmap(moduleIcon("reverb").pixmap(30, 30));
  glyph->setAlignment(Qt::AlignCenter);
  iconLayout->addWidget(glyph);
  auto *heading = new QVBoxLayout;
  heading->setSpacing(4);
  heading->addWidget(label(I18n::text(QStringLiteral("audio.reverb_heading")), header, QStringLiteral("audio-effects-reverb-title")));
  heading->addWidget(label(I18n::text(QStringLiteral("audio.reverb_desc")), header,
                           QStringLiteral("audio-effects-reverb-subtitle")));
  reverbToggle_ = new GlowToggleSwitch(I18n::text(QStringLiteral("common.enable")), header);
  reverbToggle_->setObjectName(QStringLiteral("audio-effects-reverb-toggle"));
  reverbToggle_->setAccessibleName(I18n::text(QStringLiteral("audio.reverb_enable")));
  moduleToggles_.insert(QStringLiteral("reverb"), reverbToggle_);
  headerLayout->addWidget(icon);
  headerLayout->addLayout(heading, 1);
  headerLayout->addWidget(reverbToggle_, 0, Qt::AlignTop | Qt::AlignRight);
  layout->addWidget(header);

  auto *controls = new QWidget(content);
  controls->setObjectName(QStringLiteral("audio-effects-reverb-controls"));
  auto *controlsLayout = new QVBoxLayout(controls);
  controlsLayout->setContentsMargins(20, 28, 20, 24);
  controlsLayout->setSpacing(0);
  auto *knobRow = new QHBoxLayout;
  knobRow->setContentsMargins(10, 0, 10, 0);
  knobRow->setSpacing(18);
  const auto addDial = [controls, knobRow](const QString &caption, int minimum, int maximum, int step,
                                                  QDial **dialTarget, QLabel **valueTarget) {
    auto *column = new QVBoxLayout;
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(5);
    auto *dial = new EffectDial(EffectDial::Style::Reverb, controls);
    dial->setObjectName(QStringLiteral("audio-effects-reverb-dial"));
    dial->setRange(minimum, maximum);
    dial->setSingleStep(step);
    dial->setPageStep(std::max(step, (maximum - minimum) / 24));
    dial->setFixedSize(116, 116);
    dial->setAccessibleName(caption);
    dial->refreshColor();
    auto *value = label({}, controls, QStringLiteral("audio-effects-reverb-value"));
    value->setAlignment(Qt::AlignCenter);
    auto *title = label(caption, controls, QStringLiteral("audio-effects-reverb-label"));
    title->setAlignment(Qt::AlignCenter);
    column->addWidget(dial, 0, Qt::AlignHCenter);
    column->addWidget(value);
    column->addWidget(title);
    knobRow->addLayout(column, 1);
    *dialTarget = dial;
    *valueTarget = value;
  };
  addDial(I18n::text(QStringLiteral("audio.param_room_size")), 0, 30000, 10, &reverbRoomSizeDial_, &reverbRoomSizeValue_);
  addDial(I18n::text(QStringLiteral("audio.param_damping")), 0, 1000, 1, &reverbDampingDial_, &reverbDampingValue_);
  addDial(I18n::text(QStringLiteral("audio.param_wet_dry")), -960, 0, 1, &reverbWetDryDial_, &reverbWetDryValue_);
  addDial(I18n::text(QStringLiteral("audio.param_hf_ratio")), 1, 999, 1, &reverbHfRatioDial_, &reverbHfRatioValue_);
  addDial(I18n::text(QStringLiteral("audio.param_input_gain")), -960, 120, 1, &reverbInputGainDial_, &reverbInputGainValue_);
  controlsLayout->addLayout(knobRow);
  controlsLayout->addSpacing(24);

  auto *presets = new QFrame(controls);
  presets->setObjectName(QStringLiteral("audio-effects-reverb-presets"));
  auto *presetsLayout = new QVBoxLayout(presets);
  presetsLayout->setContentsMargins(17, 14, 17, 16);
  presetsLayout->setSpacing(12);
  presetsLayout->addWidget(label(I18n::text(QStringLiteral("audio.presets_heading")), presets,
                                 QStringLiteral("audio-effects-reverb-presets-title")));
  auto *presetButtons = new QHBoxLayout;
  presetButtons->setContentsMargins(0, 0, 0, 0);
  presetButtons->setSpacing(8);
  const struct { const char *id; const char *title; const char *icon; } presetDefinitions[] = {
      {"smallRoom", "audio.space_small_room", "room"}, {"largeRoom", "audio.space_large_room", "hall"}, {"concertHall", "audio.preset_concert_hall", "columns"},
      {"cathedral", "audio.preset_cathedral", "church"}, {"studioPlate", "Studio Plate", "plate"}, {"arena", "audio.preset_arena", "arena"},
      {"vocalRoom", "Vocal Room", "mic"}, {"ambientWash", "Ambient Wash", "waves"}, {"slapback", "Slapback", "echo"},
      {"dreamVox", "Dream Vox", "cloud"},
  };
  for (const auto &preset : presetDefinitions) {
    const QString id = QString::fromLatin1(preset.id);
    auto *button = new QPushButton(presets);
    dalinira::i18n::bindText(button, QStringLiteral("=%1"), {nameArg(preset.title)});
    setPresetIcon(button, preset.icon);
    button->setObjectName(QStringLiteral("audio-effects-reverb-preset"));
    dalinira::i18n::bindAccessibleName(button, QStringLiteral("audio.reverb_preset"), {nameArg(preset.title)});
    button->setProperty("presetId", id);
    button->setProperty("active", false);
    presetButtons->addWidget(button);
    connect(button, &QPushButton::clicked, this, [this, id] {
      if (controller_) controller_->applyReverbPreset(id);
    });
  }
  presetsLayout->addLayout(presetButtons);
  controlsLayout->addWidget(presets);
  auto *reset = new QPushButton(I18n::text(QStringLiteral("common.reset")), controls);
  reset->setObjectName(QStringLiteral("audio-effects-reset"));
  reset->setAccessibleName(I18n::text(QStringLiteral("audio.reverb_reset")));
  controlsLayout->addWidget(reset, 0, Qt::AlignLeft);
  controlsLayout->addStretch();
  layout->addWidget(controls, 1);
  scroll->setWidget(content);
  pages_->addWidget(scroll);

  connect(reverbToggle_, &QCheckBox::toggled, this, [this](bool checked) {
    if (controller_) controller_->setReverbEnabled(checked);
  });
  connect(reverbRoomSizeDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setReverbRoomSizeMs(value / 10.0);
  });
  connect(reverbDampingDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setReverbDamping(value / 1000.0);
  });
  connect(reverbWetDryDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setReverbWetDryDb(value / 10.0);
  });
  connect(reverbHfRatioDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setReverbHfRatio(value / 1000.0);
  });
  connect(reverbInputGainDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setReverbInputGainDb(value / 10.0);
  });
  connect(reset, &QPushButton::clicked, this, [this] {
    if (controller_) controller_->resetReverb();
  });
}

void AudioEffectsPage::createCompressorPage() {
  auto *scroll = new QScrollArea(pages_);
  scroll->setObjectName(QStringLiteral("audio-effects-content-scroll"));
  scroll->setWidgetResizable(true);
  auto *content = new QWidget(scroll);
  content->setObjectName(QStringLiteral("audio-effects-compressor-content"));
  auto *layout = new QVBoxLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  auto *header = new QFrame(content);
  header->setObjectName(QStringLiteral("audio-effects-compressor-header"));
  auto *headerLayout = new QHBoxLayout(header);
  headerLayout->setContentsMargins(20, 15, 20, 15);
  headerLayout->setSpacing(10);
  auto *icon = new QFrame(header);
  icon->setObjectName(QStringLiteral("audio-effects-compressor-icon"));
  icon->setFixedSize(54, 54);
  auto *iconLayout = new QVBoxLayout(icon);
  iconLayout->setContentsMargins(0, 0, 0, 0);
  auto *glyph = label({}, icon, QStringLiteral("audio-effects-compressor-icon-glyph"));
  glyph->setPixmap(moduleIcon("compressor").pixmap(30, 30));
  glyph->setAlignment(Qt::AlignCenter);
  iconLayout->addWidget(glyph);
  auto *heading = new QVBoxLayout;
  heading->setSpacing(4);
  heading->addWidget(label(I18n::text(QStringLiteral("audio.module_compressor")), header, QStringLiteral("audio-effects-compressor-title")));
  heading->addWidget(label(I18n::text(QStringLiteral("audio.compressor_desc")), header,
                           QStringLiteral("audio-effects-compressor-subtitle")));
  compressorToggle_ = new GlowToggleSwitch(I18n::text(QStringLiteral("common.enable")), header);
  compressorToggle_->setObjectName(QStringLiteral("audio-effects-compressor-toggle"));
  compressorToggle_->setAccessibleName(I18n::text(QStringLiteral("audio.compressor_enable")));
  moduleToggles_.insert(QStringLiteral("compressor"), compressorToggle_);
  headerLayout->addWidget(icon);
  headerLayout->addLayout(heading, 1);
  headerLayout->addWidget(compressorToggle_, 0, Qt::AlignTop | Qt::AlignRight);
  layout->addWidget(header);

  auto *controls = new QWidget(content);
  controls->setObjectName(QStringLiteral("audio-effects-compressor-controls"));
  auto *controlsLayout = new QVBoxLayout(controls);
  controlsLayout->setContentsMargins(20, 20, 20, 24);
  controlsLayout->setSpacing(18);

  auto *presets = new QFrame(controls);
  presets->setObjectName(QStringLiteral("audio-effects-compressor-presets"));
  auto *presetsLayout = new QVBoxLayout(presets);
  presetsLayout->setContentsMargins(17, 13, 17, 15);
  presetsLayout->setSpacing(10);
  presetsLayout->addWidget(label(I18n::text(QStringLiteral("audio.presets_heading")), presets,
                                 QStringLiteral("audio-effects-compressor-presets-title")));
  auto *presetButtons = new QHBoxLayout;
  presetButtons->setContentsMargins(0, 0, 0, 0);
  presetButtons->setSpacing(8);
  const struct { const char *id; const char *title; const char *icon; } presetDefinitions[] = {
      {"gentle", "audio.preset_gentle", "feather"}, {"vocal", "audio.preset_vocal", "mic"}, {"night", "audio.preset_night", "moon"},
      {"punch", "audio.preset_punch", "bolt"}, {"broadcast", "audio.preset_broadcast", "antenna"},
  };
  for (const auto &preset : presetDefinitions) {
    const QString id = QString::fromLatin1(preset.id);
    auto *button = new QPushButton(presets);
    dalinira::i18n::bindText(button, QStringLiteral("=%1"), {nameArg(preset.title)});
    setPresetIcon(button, preset.icon);
    button->setObjectName(QStringLiteral("audio-effects-compressor-preset"));
    dalinira::i18n::bindAccessibleName(button, QStringLiteral("audio.compressor_preset"), {nameArg(preset.title)});
    button->setProperty("presetId", id);
    button->setProperty("active", false);
    presetButtons->addWidget(button);
    connect(button, &QPushButton::clicked, this, [this, id] {
      if (controller_) controller_->applyCompressorPreset(id);
    });
  }
  presetsLayout->addLayout(presetButtons);
  controlsLayout->addWidget(presets);

  auto *knobRow = new QHBoxLayout;
  knobRow->setContentsMargins(10, 0, 10, 0);
  knobRow->setSpacing(12);
  const auto addDial = [controls, knobRow](const QString &caption, int minimum, int maximum, int step,
                                            QDial **dialTarget, QLabel **valueTarget) {
    auto *column = new QVBoxLayout;
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(5);
    auto *dial = new EffectDial(EffectDial::Style::Reverb, controls);
    dial->setObjectName(QStringLiteral("audio-effects-compressor-dial"));
    dial->setRange(minimum, maximum);
    dial->setSingleStep(step);
    dial->setPageStep(std::max(step, (maximum - minimum) / 24));
    dial->setFixedSize(112, 112);
    dial->setAccessibleName(caption);
    dial->refreshColor();
    auto *value = label({}, controls, QStringLiteral("audio-effects-compressor-value"));
    value->setAlignment(Qt::AlignCenter);
    auto *title = label(caption, controls, QStringLiteral("audio-effects-compressor-label"));
    title->setAlignment(Qt::AlignCenter);
    column->addWidget(dial, 0, Qt::AlignHCenter);
    column->addWidget(value);
    column->addWidget(title);
    knobRow->addLayout(column, 1);
    *dialTarget = dial;
    *valueTarget = value;
  };
  addDial(I18n::text(QStringLiteral("audio.param_threshold")), -600, 0, 10, &compressorThresholdDial_, &compressorThresholdValue_);
  addDial(I18n::text(QStringLiteral("audio.param_ratio")), 10, 200, 10, &compressorRatioDial_, &compressorRatioValue_);
  addDial(I18n::text(QStringLiteral("audio.param_attack")), 1, 1000, 10, &compressorAttackDial_, &compressorAttackValue_);
  addDial(I18n::text(QStringLiteral("audio.param_release")), 100, 10000, 10, &compressorReleaseDial_, &compressorReleaseValue_);
  addDial(I18n::text(QStringLiteral("audio.param_makeup_gain")), -120, 240, 10, &compressorMakeupDial_, &compressorMakeupValue_);
  addDial(I18n::text(QStringLiteral("audio.param_knee")), 0, 100, 10, &compressorKneeDial_, &compressorKneeValue_);
  controlsLayout->addLayout(knobRow);

  auto *meterCard = new QFrame(controls);
  meterCard->setObjectName(QStringLiteral("audio-effects-compressor-meter-card"));
  auto *meterLayout = new QVBoxLayout(meterCard);
  meterLayout->setContentsMargins(17, 12, 17, 13);
  meterLayout->setSpacing(7);
  auto *meterHeading = new QHBoxLayout;
  meterHeading->addWidget(label(I18n::text(QStringLiteral("audio.gain_reduction")), meterCard,
                                QStringLiteral("audio-effects-compressor-meter-title")));
  meterHeading->addStretch();
  compressorGainReductionValue_ = label(QStringLiteral("0.0 dB"), meterCard,
                                         QStringLiteral("audio-effects-compressor-meter-value"));
  meterHeading->addWidget(compressorGainReductionValue_);
  meterLayout->addLayout(meterHeading);
  compressorGainReductionMeter_ = new QProgressBar(meterCard);
  compressorGainReductionMeter_->setObjectName(QStringLiteral("audio-effects-compressor-meter"));
  compressorGainReductionMeter_->setAccessibleName(I18n::text(QStringLiteral("audio.compressor_gain_reduction")));
  compressorGainReductionMeter_->setRange(0, 240);
  compressorGainReductionMeter_->setValue(0);
  compressorGainReductionMeter_->setTextVisible(false);
  meterLayout->addWidget(compressorGainReductionMeter_);
  auto *markers = new QHBoxLayout;
  markers->setContentsMargins(0, 0, 0, 0);
  const QStringList markerTexts{QStringLiteral("0 dB"), QStringLiteral("-6 dB"), QStringLiteral("-12 dB"),
                                QStringLiteral("-18 dB"), QStringLiteral("-24 dB")};
  for (const QString &text : markerTexts) {
    auto *marker = label(text, meterCard, QStringLiteral("audio-effects-compressor-meter-marker"));
    if (text == markerTexts.front()) marker->setAlignment(Qt::AlignLeft);
    else if (text == markerTexts.back()) marker->setAlignment(Qt::AlignRight);
    else marker->setAlignment(Qt::AlignCenter);
    markers->addWidget(marker, 1);
  }
  meterLayout->addLayout(markers);
  controlsLayout->addWidget(meterCard);

  auto *reset = new QPushButton(I18n::text(QStringLiteral("common.reset")), controls);
  reset->setObjectName(QStringLiteral("audio-effects-reset"));
  reset->setAccessibleName(I18n::text(QStringLiteral("audio.compressor_reset")));
  controlsLayout->addWidget(reset, 0, Qt::AlignLeft);
  controlsLayout->addStretch();
  layout->addWidget(controls, 1);
  scroll->setWidget(content);
  pages_->addWidget(scroll);

  connect(compressorToggle_, &QCheckBox::toggled, this, [this](bool checked) {
    if (controller_) controller_->setCompressorEnabled(checked);
    updateCompressorMeterPolling();
  });
  connect(compressorThresholdDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setCompressorThresholdDb(value / 10.0);
  });
  connect(compressorRatioDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setCompressorRatio(value / 10.0);
  });
  connect(compressorAttackDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setCompressorAttackMs(value / 10.0);
  });
  connect(compressorReleaseDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setCompressorReleaseMs(value / 10.0);
  });
  connect(compressorMakeupDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setCompressorMakeupDb(value / 10.0);
  });
  connect(compressorKneeDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setCompressorKneeDb(value / 10.0);
  });
  connect(reset, &QPushButton::clicked, this, [this] {
    if (controller_) controller_->resetCompressor();
  });
}

void AudioEffectsPage::createLimiterPage() {
  auto *scroll = new QScrollArea(pages_);
  scroll->setObjectName(QStringLiteral("audio-effects-content-scroll"));
  scroll->setWidgetResizable(true);
  auto *content = new QWidget(scroll);
  content->setObjectName(QStringLiteral("audio-effects-limiter-content"));
  auto *layout = new QVBoxLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  auto *header = new QFrame(content);
  header->setObjectName(QStringLiteral("audio-effects-limiter-header"));
  auto *headerLayout = new QHBoxLayout(header);
  headerLayout->setContentsMargins(20, 15, 20, 15);
  headerLayout->setSpacing(10);
  auto *icon = new QFrame(header);
  icon->setObjectName(QStringLiteral("audio-effects-limiter-icon"));
  icon->setFixedSize(54, 54);
  auto *iconLayout = new QVBoxLayout(icon);
  iconLayout->setContentsMargins(0, 0, 0, 0);
  auto *glyph = label({}, icon, QStringLiteral("audio-effects-limiter-icon-glyph"));
  glyph->setPixmap(moduleIcon("limiter").pixmap(30, 30));
  glyph->setAlignment(Qt::AlignCenter);
  iconLayout->addWidget(glyph);
  auto *heading = new QVBoxLayout;
  heading->setSpacing(4);
  heading->addWidget(label(I18n::text(QStringLiteral("audio.limiter")), header, QStringLiteral("audio-effects-limiter-title")));
  heading->addWidget(label(I18n::text(QStringLiteral("audio.limiter_desc")), header,
                           QStringLiteral("audio-effects-limiter-subtitle")));
  limiterToggle_ = new GlowToggleSwitch(I18n::text(QStringLiteral("common.enable")), header);
  limiterToggle_->setObjectName(QStringLiteral("audio-effects-limiter-toggle"));
  limiterToggle_->setAccessibleName(I18n::text(QStringLiteral("audio.limiter_enable")));
  moduleToggles_.insert(QStringLiteral("limiter"), limiterToggle_);
  headerLayout->addWidget(icon);
  headerLayout->addLayout(heading, 1);
  headerLayout->addWidget(limiterToggle_, 0, Qt::AlignTop | Qt::AlignRight);
  layout->addWidget(header);

  auto *controls = new QWidget(content);
  controls->setObjectName(QStringLiteral("audio-effects-limiter-controls"));
  auto *controlsLayout = new QVBoxLayout(controls);
  controlsLayout->setContentsMargins(20, 20, 20, 24);
  controlsLayout->setSpacing(18);

  auto *presets = new QFrame(controls);
  presets->setObjectName(QStringLiteral("audio-effects-limiter-presets"));
  auto *presetsLayout = new QVBoxLayout(presets);
  presetsLayout->setContentsMargins(17, 13, 17, 15);
  presetsLayout->setSpacing(10);
  presetsLayout->addWidget(label(I18n::text(QStringLiteral("audio.presets_heading")), presets,
                                 QStringLiteral("audio-effects-limiter-presets-title")));
  auto *presetButtons = new QHBoxLayout;
  presetButtons->setContentsMargins(0, 0, 0, 0);
  presetButtons->setSpacing(8);
  const struct { const char *id; const char *title; const char *icon; } definitions[] = {
      {"transparent", "audio.preset_transparent", "diamond"}, {"loud", "audio.preset_loud", "loud"}, {"streaming", "audio.preset_streaming", "play"},
      {"night", "audio.preset_night", "moon"}, {"safe", "audio.preset_safe", "shield"},
  };
  for (const auto &preset : definitions) {
    const QString id = QString::fromLatin1(preset.id);
    auto *button = new QPushButton(presets);
    dalinira::i18n::bindText(button, QStringLiteral("=%1"), {nameArg(preset.title)});
    setPresetIcon(button, preset.icon);
    button->setObjectName(QStringLiteral("audio-effects-limiter-preset"));
    dalinira::i18n::bindAccessibleName(button, QStringLiteral("audio.limiter_preset"), {nameArg(preset.title)});
    button->setProperty("presetId", id);
    button->setProperty("active", false);
    presetButtons->addWidget(button);
    connect(button, &QPushButton::clicked, this, [this, id] {
      if (controller_) controller_->applyLimiterPreset(id);
    });
  }
  presetsLayout->addLayout(presetButtons);
  controlsLayout->addWidget(presets);

  auto *knobRow = new QHBoxLayout;
  knobRow->setContentsMargins(45, 0, 45, 0);
  knobRow->setSpacing(30);
  const auto addDial = [controls, knobRow](const QString &caption, int minimum, int maximum, int step,
                                            QDial **dialTarget, QLabel **valueTarget) {
    auto *column = new QVBoxLayout;
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(5);
    auto *dial = new EffectDial(EffectDial::Style::Reverb, controls);
    dial->setObjectName(QStringLiteral("audio-effects-limiter-dial"));
    dial->setRange(minimum, maximum);
    dial->setSingleStep(step);
    dial->setPageStep(std::max(step, (maximum - minimum) / 24));
    dial->setFixedSize(112, 112);
    dial->setAccessibleName(caption);
    dial->refreshColor();
    auto *value = label({}, controls, QStringLiteral("audio-effects-limiter-value"));
    value->setAlignment(Qt::AlignCenter);
    auto *title = label(caption, controls, QStringLiteral("audio-effects-limiter-label"));
    title->setAlignment(Qt::AlignCenter);
    column->addWidget(dial, 0, Qt::AlignHCenter);
    column->addWidget(value);
    column->addWidget(title);
    knobRow->addLayout(column, 1);
    *dialTarget = dial;
    *valueTarget = value;
  };
  addDial(I18n::text(QStringLiteral("audio.param_ceiling")), -120, 0, 1, &limiterCeilingDial_, &limiterCeilingValue_);
  addDial(I18n::text(QStringLiteral("audio.param_release")), 10, 500, 1, &limiterReleaseDial_, &limiterReleaseValue_);
  addDial(I18n::text(QStringLiteral("audio.param_lookahead")), 0, 20, 1, &limiterLookaheadDial_, &limiterLookaheadValue_);
  addDial(I18n::text(QStringLiteral("audio.param_gain")), -12, 12, 1, &limiterGainDial_, &limiterGainValue_);
  controlsLayout->addLayout(knobRow);

  auto *meterCard = new QFrame(controls);
  meterCard->setObjectName(QStringLiteral("audio-effects-limiter-meter-card"));
  auto *meterLayout = new QVBoxLayout(meterCard);
  meterLayout->setContentsMargins(17, 12, 17, 13);
  meterLayout->setSpacing(7);
  auto *meterHeading = new QHBoxLayout;
  meterHeading->addWidget(label(I18n::text(QStringLiteral("audio.limiting_amount")), meterCard,
                                QStringLiteral("audio-effects-limiter-meter-title")));
  meterHeading->addStretch();
  limiterReductionValue_ = label(QStringLiteral("0.0 dB"), meterCard,
                                  QStringLiteral("audio-effects-limiter-meter-value"));
  meterHeading->addWidget(limiterReductionValue_);
  meterLayout->addLayout(meterHeading);
  limiterReductionMeter_ = new QProgressBar(meterCard);
  limiterReductionMeter_->setObjectName(QStringLiteral("audio-effects-limiter-meter"));
  limiterReductionMeter_->setAccessibleName(I18n::text(QStringLiteral("audio.limiter_limiting_amount")));
  limiterReductionMeter_->setRange(0, 200);
  limiterReductionMeter_->setValue(0);
  limiterReductionMeter_->setTextVisible(false);
  meterLayout->addWidget(limiterReductionMeter_);
  auto *markers = new QHBoxLayout;
  markers->setContentsMargins(0, 0, 0, 0);
  const QStringList markerTexts{QStringLiteral("0 dB"), QStringLiteral("-5 dB"), QStringLiteral("-10 dB"),
                                QStringLiteral("-15 dB"), QStringLiteral("-20 dB")};
  for (const QString &text : markerTexts) {
    auto *marker = label(text, meterCard, QStringLiteral("audio-effects-limiter-meter-marker"));
    if (text == markerTexts.front()) marker->setAlignment(Qt::AlignLeft);
    else if (text == markerTexts.back()) marker->setAlignment(Qt::AlignRight);
    else marker->setAlignment(Qt::AlignCenter);
    markers->addWidget(marker, 1);
  }
  meterLayout->addLayout(markers);
  controlsLayout->addWidget(meterCard);

  auto *reset = new QPushButton(I18n::text(QStringLiteral("common.reset")), controls);
  reset->setObjectName(QStringLiteral("audio-effects-reset"));
  reset->setAccessibleName(I18n::text(QStringLiteral("audio.limiter_reset")));
  controlsLayout->addWidget(reset, 0, Qt::AlignLeft);
  controlsLayout->addStretch();
  layout->addWidget(controls, 1);
  scroll->setWidget(content);
  pages_->addWidget(scroll);

  connect(limiterToggle_, &QCheckBox::toggled, this, [this](bool checked) {
    if (controller_) controller_->setLimiterEnabled(checked);
    updateLimiterMeterPolling();
  });
  connect(limiterCeilingDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setLimiterCeilingDb(value / 10.0);
  });
  connect(limiterReleaseDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setLimiterReleaseMs(value);
  });
  connect(limiterLookaheadDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setLimiterLookaheadMs(value);
  });
  connect(limiterGainDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setLimiterGainDb(value);
  });
  connect(reset, &QPushButton::clicked, this, [this] {
    if (controller_) controller_->resetLimiter();
  });
}

void AudioEffectsPage::createBassEnhancerPage() {
  auto *scroll = new QScrollArea(pages_);
  scroll->setObjectName(QStringLiteral("audio-effects-content-scroll"));
  scroll->setWidgetResizable(true);
  auto *content = new QWidget(scroll);
  content->setObjectName(QStringLiteral("audio-effects-bass-enhancer-content"));
  content->setMinimumWidth(720);
  auto *layout = new QVBoxLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  auto *header = new QFrame(content);
  header->setObjectName(QStringLiteral("audio-effects-bass-enhancer-header"));
  auto *headerLayout = new QHBoxLayout(header);
  headerLayout->setContentsMargins(20, 15, 20, 15);
  headerLayout->setSpacing(10);
  auto *icon = new QFrame(header);
  icon->setObjectName(QStringLiteral("audio-effects-bass-enhancer-icon"));
  icon->setFixedSize(54, 54);
  auto *iconLayout = new QVBoxLayout(icon);
  iconLayout->setContentsMargins(0, 0, 0, 0);
  auto *glyph = label({}, icon, QStringLiteral("audio-effects-bass-enhancer-icon-glyph"));
  glyph->setPixmap(moduleIcon("bassboost").pixmap(30, 30));
  glyph->setAlignment(Qt::AlignCenter);
  iconLayout->addWidget(glyph);
  auto *heading = new QVBoxLayout;
  heading->setSpacing(4);
  heading->addWidget(label(I18n::text(QStringLiteral("audio.module_bass_booster")), header,
                           QStringLiteral("audio-effects-bass-enhancer-title")));
  heading->addWidget(label(I18n::text(QStringLiteral("audio.bass_desc")), header,
                           QStringLiteral("audio-effects-bass-enhancer-subtitle")));
  bassEnhancerToggle_ = new GlowToggleSwitch(I18n::text(QStringLiteral("common.enable")), header);
  bassEnhancerToggle_->setObjectName(QStringLiteral("audio-effects-bass-enhancer-toggle"));
  bassEnhancerToggle_->setAccessibleName(I18n::text(QStringLiteral("audio.bass_enable")));
  moduleToggles_.insert(QStringLiteral("bassboost"), bassEnhancerToggle_);
  headerLayout->addWidget(icon);
  headerLayout->addLayout(heading, 1);
  headerLayout->addWidget(bassEnhancerToggle_, 0, Qt::AlignTop | Qt::AlignRight);
  layout->addWidget(header);

  auto *controls = new QWidget(content);
  controls->setObjectName(QStringLiteral("audio-effects-bass-enhancer-controls"));
  auto *controlsLayout = new QVBoxLayout(controls);
  controlsLayout->setContentsMargins(20, 28, 20, 24);
  controlsLayout->setSpacing(18);

  auto *knobRow = new QHBoxLayout;
  knobRow->setContentsMargins(22, 0, 22, 0);
  knobRow->setSpacing(24);
  const auto addDial = [controls, knobRow](const QString &caption, int minimum, int maximum, int step,
                                            QDial **dialTarget, QLabel **valueTarget) {
    auto *column = new QVBoxLayout;
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(5);
    auto *dial = new EffectDial(EffectDial::Style::Reverb, controls);
    dial->setObjectName(QStringLiteral("audio-effects-bass-enhancer-dial"));
    dial->setRange(minimum, maximum);
    dial->setSingleStep(step);
    dial->setPageStep(std::max(step, (maximum - minimum) / 24));
    dial->setFixedSize(112, 112);
    dial->setAccessibleName(caption);
    dial->refreshColor();
    auto *value = label({}, controls, QStringLiteral("audio-effects-bass-enhancer-value"));
    value->setAlignment(Qt::AlignCenter);
    auto *title = label(caption, controls, QStringLiteral("audio-effects-bass-enhancer-label"));
    title->setAlignment(Qt::AlignCenter);
    column->addWidget(dial, 0, Qt::AlignHCenter);
    column->addWidget(value);
    column->addWidget(title);
    knobRow->addLayout(column, 1);
    *dialTarget = dial;
    *valueTarget = value;
  };
  // Integer QDial storage is scaled by ten so the legacy 17.5 dB Deep value
  // remains exact while direct user movement follows the old 1-unit steps.
  addDial(I18n::text(QStringLiteral("audio.param_frequency")), 200, 1200, 10,
          &bassEnhancerFrequencyDial_, &bassEnhancerFrequencyValue_);
  addDial(I18n::text(QStringLiteral("audio.param_gain")), 0, 180, 10,
          &bassEnhancerGainDial_, &bassEnhancerGainValue_);
  addDial(I18n::text(QStringLiteral("audio.param_harmonics")), 0, 1000, 10,
          &bassEnhancerHarmonicsDial_, &bassEnhancerHarmonicsValue_);
  addDial(I18n::text(QStringLiteral("audio.param_width")), 5, 30, 1,
          &bassEnhancerWidthDial_, &bassEnhancerWidthValue_);
  addDial(I18n::text(QStringLiteral("audio.param_mix")), 0, 1000, 10,
          &bassEnhancerMixDial_, &bassEnhancerMixValue_);
  controlsLayout->addLayout(knobRow);

  auto *deep = new QPushButton(I18n::text(QStringLiteral("audio.bass_deep_button")), controls);
  deep->setObjectName(QStringLiteral("audio-effects-bass-enhancer-deep"));
  setPresetIcon(deep, "woofer");
  deep->setAccessibleName(I18n::text(QStringLiteral("audio.bass_deep")));
  deep->setProperty("active", false);
  controlsLayout->addWidget(deep, 0, Qt::AlignLeft);

  auto *reset = new QPushButton(I18n::text(QStringLiteral("common.reset")), controls);
  reset->setObjectName(QStringLiteral("audio-effects-reset"));
  reset->setAccessibleName(I18n::text(QStringLiteral("audio.bass_reset")));
  controlsLayout->addWidget(reset, 0, Qt::AlignLeft);
  controlsLayout->addStretch();
  layout->addWidget(controls, 1);
  scroll->setWidget(content);
  pages_->addWidget(scroll);

  connect(bassEnhancerToggle_, &QCheckBox::toggled, this, [this](bool checked) {
    if (controller_) controller_->setBassEnhancerEnabled(checked);
  });
  connect(bassEnhancerFrequencyDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setBassEnhancerFrequencyHz(value / 10.0);
  });
  connect(bassEnhancerGainDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setBassEnhancerGainDb(value / 10.0);
  });
  connect(bassEnhancerHarmonicsDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setBassEnhancerHarmonicsPercent(value / 10.0);
  });
  connect(bassEnhancerWidthDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setBassEnhancerWidth(value / 10.0);
  });
  connect(bassEnhancerMixDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setBassEnhancerMixPercent(value / 10.0);
  });
  connect(deep, &QPushButton::clicked, this, [this] {
    if (controller_) controller_->applyBassEnhancerDeep();
  });
  connect(reset, &QPushButton::clicked, this, [this] {
    if (controller_) controller_->resetBassEnhancer();
  });
}

void AudioEffectsPage::createAutoGainPage() {
  auto *scroll = new QScrollArea(pages_);
  scroll->setObjectName(QStringLiteral("audio-effects-content-scroll"));
  scroll->setWidgetResizable(true);
  auto *content = new QWidget(scroll);
  content->setObjectName(QStringLiteral("audio-effects-auto-gain-content"));
  content->setMinimumWidth(660);
  auto *layout = new QVBoxLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  auto *header = new QFrame(content);
  header->setObjectName(QStringLiteral("audio-effects-auto-gain-header"));
  auto *headerLayout = new QHBoxLayout(header);
  headerLayout->setContentsMargins(20, 15, 20, 15);
  headerLayout->setSpacing(10);
  auto *icon = new QFrame(header);
  icon->setObjectName(QStringLiteral("audio-effects-auto-gain-icon"));
  icon->setFixedSize(54, 54);
  auto *iconLayout = new QVBoxLayout(icon);
  iconLayout->setContentsMargins(0, 0, 0, 0);
  auto *glyph = label({}, icon, QStringLiteral("audio-effects-auto-gain-icon-glyph"));
  glyph->setPixmap(moduleIcon("autogain").pixmap(30, 30));
  glyph->setAlignment(Qt::AlignCenter);
  iconLayout->addWidget(glyph);
  auto *heading = new QVBoxLayout;
  heading->setSpacing(4);
  heading->addWidget(label(I18n::text(QStringLiteral("audio.auto_gain")), header,
                           QStringLiteral("audio-effects-auto-gain-title")));
  heading->addWidget(label(I18n::text(QStringLiteral("audio.auto_gain_desc")), header,
                           QStringLiteral("audio-effects-auto-gain-subtitle")));
  autoGainToggle_ = new GlowToggleSwitch(I18n::text(QStringLiteral("common.enable")), header);
  autoGainToggle_->setObjectName(QStringLiteral("audio-effects-auto-gain-toggle"));
  autoGainToggle_->setAccessibleName(I18n::text(QStringLiteral("audio.auto_gain_enable")));
  moduleToggles_.insert(QStringLiteral("autogain"), autoGainToggle_);
  headerLayout->addWidget(icon);
  headerLayout->addLayout(heading, 1);
  headerLayout->addWidget(autoGainToggle_, 0, Qt::AlignTop | Qt::AlignRight);
  layout->addWidget(header);

  auto *controls = new QWidget(content);
  controls->setObjectName(QStringLiteral("audio-effects-auto-gain-controls"));
  auto *controlsLayout = new QVBoxLayout(controls);
  controlsLayout->setContentsMargins(20, 28, 20, 24);
  controlsLayout->setSpacing(18);

  auto *knobRow = new QHBoxLayout;
  knobRow->setContentsMargins(70, 0, 70, 0);
  knobRow->setSpacing(90);
  const auto addDial = [controls, knobRow](const QString &caption, int minimum, int maximum,
                                           QDial **dialTarget, QLabel **valueTarget) {
    auto *column = new QVBoxLayout;
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(6);
    auto *dial = new EffectDial(EffectDial::Style::Reverb, controls);
    dial->setObjectName(QStringLiteral("audio-effects-auto-gain-dial"));
    dial->setRange(minimum, maximum);
    dial->setSingleStep(10);
    dial->setPageStep(20);
    dial->setFixedSize(124, 124);
    dial->setAccessibleName(caption);
    dial->refreshColor();
    auto *value = label({}, controls, QStringLiteral("audio-effects-auto-gain-value"));
    value->setAlignment(Qt::AlignCenter);
    auto *title = label(caption, controls, QStringLiteral("audio-effects-auto-gain-label"));
    title->setAlignment(Qt::AlignCenter);
    column->addWidget(dial, 0, Qt::AlignHCenter);
    column->addWidget(value);
    column->addWidget(title);
    knobRow->addLayout(column, 1);
    *dialTarget = dial;
    *valueTarget = value;
  };
  addDial(I18n::text(QStringLiteral("audio.param_target_level")), -240, 0, &autoGainTargetDial_, &autoGainTargetValue_);
  addDial(I18n::text(QStringLiteral("audio.param_max_gain")), 0, 240, &autoGainMaxGainDial_, &autoGainMaxGainValue_);
  controlsLayout->addLayout(knobRow);

  auto *presets = new QFrame(controls);
  presets->setObjectName(QStringLiteral("audio-effects-auto-gain-presets"));
  auto *presetLayout = new QVBoxLayout(presets);
  presetLayout->setContentsMargins(15, 13, 15, 15);
  presetLayout->setSpacing(10);
  presetLayout->addWidget(label(I18n::text(QStringLiteral("audio.auto_gain_quick_presets")), presets,
                                QStringLiteral("audio-effects-auto-gain-presets-title")));
  auto *presetRow = new QHBoxLayout;
  presetRow->setSpacing(10);
  const std::array<std::pair<const char *, const char *>, 4> presetDefinitions{{
      {"balanced", "audio.preset_balanced"}, {"night", "audio.preset_night_quiet"},
      {"loud", "audio.preset_high_energy"}, {"speech", "audio.preset_speech_clear"},
  }};
  for (const auto &[id, title] : presetDefinitions) {
    auto *button = new QPushButton(displayName(title), presets);  // catalog value: retranslated live
    const QByteArray presetId(id);
    setPresetIcon(button, presetId == "balanced" ? "scales" : presetId == "night" ? "moon"
                          : presetId == "loud" ? "bolt" : "speech");
    button->setObjectName(QStringLiteral("audio-effects-auto-gain-preset"));
    button->setProperty("presetId", QString::fromLatin1(id));
    button->setProperty("active", false);
    presetRow->addWidget(button, 1);
    connect(button, &QPushButton::clicked, this, [this, id] {
      if (controller_) controller_->applyAutoGainPreset(QString::fromLatin1(id));
    });
  }
  presetLayout->addLayout(presetRow);
  controlsLayout->addWidget(presets);

  auto *reset = new QPushButton(I18n::text(QStringLiteral("common.reset")), controls);
  reset->setObjectName(QStringLiteral("audio-effects-reset"));
  reset->setAccessibleName(I18n::text(QStringLiteral("audio.auto_gain_reset")));
  controlsLayout->addWidget(reset, 0, Qt::AlignLeft);
  controlsLayout->addStretch();
  layout->addWidget(controls, 1);
  scroll->setWidget(content);
  pages_->addWidget(scroll);

  connect(autoGainToggle_, &QCheckBox::toggled, this, [this](bool checked) {
    if (controller_) controller_->setAutoGainEnabled(checked);
    updateAutoGainStatusPolling();
  });
  connect(autoGainTargetDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setAutoGainTargetDbfs(value / 10.0);
  });
  connect(autoGainMaxGainDial_, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setAutoGainMaxGainDb(value / 10.0);
  });
  connect(reset, &QPushButton::clicked, this, [this] {
    if (controller_) controller_->resetAutoGain();
  });
}

void AudioEffectsPage::createParametricPage() {
  auto *scroll = new QScrollArea(pages_);
  scroll->setObjectName(QStringLiteral("audio-effects-content-scroll"));
  scroll->setWidgetResizable(true);
  auto *content = new QWidget(scroll);
  content->setObjectName(QStringLiteral("audio-effects-peq-content"));
  content->setMinimumWidth(660);
  auto *layout = new QVBoxLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  auto *header = new QFrame(content);
  header->setObjectName(QStringLiteral("audio-effects-peq-header"));
  auto *headerLayout = new QHBoxLayout(header);
  headerLayout->setContentsMargins(20, 15, 20, 15);
  headerLayout->setSpacing(10);
  auto *icon = new QFrame(header);
  icon->setObjectName(QStringLiteral("audio-effects-peq-icon"));
  icon->setFixedSize(54, 54);
  auto *iconLayout = new QVBoxLayout(icon);
  iconLayout->setContentsMargins(0, 0, 0, 0);
  auto *glyph = label({}, icon, QStringLiteral("audio-effects-peq-icon-glyph"));
  glyph->setPixmap(moduleIcon("peq").pixmap(30, 30));
  glyph->setAlignment(Qt::AlignCenter);
  iconLayout->addWidget(glyph);
  auto *heading = new QVBoxLayout;
  heading->setSpacing(4);
  heading->addWidget(label(I18n::text(QStringLiteral("audio.module_parametric")), header,
                           QStringLiteral("audio-effects-peq-title")));
  heading->addWidget(label(I18n::text(QStringLiteral("audio.parametric_desc")), header,
                           QStringLiteral("audio-effects-peq-subtitle")));
  auto *toggle = new GlowToggleSwitch(I18n::text(QStringLiteral("common.enable")), header);
  toggle->setObjectName(QStringLiteral("audio-effects-peq-toggle"));
  toggle->setAccessibleName(I18n::text(QStringLiteral("audio.parametric_enable")));
  moduleToggles_.insert(QStringLiteral("parametric"), toggle);
  headerLayout->addWidget(icon);
  headerLayout->addLayout(heading, 1);
  headerLayout->addWidget(toggle, 0, Qt::AlignTop | Qt::AlignRight);
  layout->addWidget(header);

  auto *controls = new QWidget(content);
  controls->setObjectName(QStringLiteral("audio-effects-peq-controls"));
  auto *controlsLayout = new QVBoxLayout(controls);
  controlsLayout->setContentsMargins(20, 18, 20, 24);
  controlsLayout->setSpacing(14);

  auto *presetRow = new QHBoxLayout;
  presetRow->setSpacing(8);
  const QStringList presetIds = WebAudioEffectsController::parametricPresetIds();
  const char *presetKeys[] = {"audio.parametric_preset_balanced", "audio.parametric_preset_bass",
                              "audio.parametric_preset_vocal", "audio.parametric_preset_clarity",
                              "audio.parametric_preset_warm", "audio.parametric_preset_air"};
  for (int index = 0; index < 6 && index < presetIds.size(); ++index) {
    auto *button = new QPushButton(I18n::text(QString::fromLatin1(presetKeys[index])), controls);
    button->setObjectName(QStringLiteral("audio-effects-peq-preset"));
    const char *presetIcons[] = {"scales", "woofer", "mic", "sparkle", "flame", "wind"};
    setPresetIcon(button, presetIcons[index]);
    button->setCheckable(true);
    presetRow->addWidget(button);
    parametricPresets_[index] = button;
    connect(button, &QPushButton::clicked, this, [this, id = presetIds[index]] {
      if (!controller_) return;
      controller_->applyParametricPreset(id);
      scheduleControllerSync();  // a click on the active preset must stay checked
    });
  }
  presetRow->addStretch();
  controlsLayout->addLayout(presetRow);

  const char *bandKeys[] = {"audio.parametric_band_sub", "audio.parametric_band_bass",
                            "audio.parametric_band_low_mid", "audio.parametric_band_mid",
                            "audio.parametric_band_high_mid", "audio.parametric_band_high"};
  const char *typeKeys[] = {"audio.filter_bell", "audio.filter_low_shelf", "audio.filter_high_shelf",
                            "audio.filter_low_pass", "audio.filter_high_pass", "audio.filter_notch",
                            "audio.filter_band_pass"};
  const struct { const char *caption; int minimum; int maximum; int step; } dials[] = {
      {"audio.param_parametric_freq", 0, 1000, 10},  // logarithmic, 20 Hz to 20 kHz
      {"audio.param_parametric_gain", -150, 150, 5},
      {"audio.param_parametric_q", 10, 1000, 10},
  };
  for (int band = 0; band < 6; ++band) {
    const QString bandName = I18n::text(QString::fromLatin1(bandKeys[band]));
    auto *head = new QHBoxLayout;
    head->setSpacing(12);
    auto *bandLabel = label(bandName, controls, QStringLiteral("audio-effects-peq-band"));
    bandLabel->setFixedWidth(110);  // keeps the six type boxes in one column
    head->addWidget(bandLabel);
    auto *type = new QComboBox(controls);
    type->setObjectName(QStringLiteral("audio-effects-peq-type"));
    type->setAccessibleName(bandName);
    for (const char *key : typeKeys) type->addItem(I18n::text(QString::fromLatin1(key)));
    head->addWidget(type);
    head->addStretch();
    controlsLayout->addLayout(head);
    parametricTypes_[band] = type;

    auto *knobRow = new QHBoxLayout;
    knobRow->setContentsMargins(40, 0, 40, 0);
    knobRow->setSpacing(40);
    for (int parameter = 0; parameter < 3; ++parameter) {
      const QString caption = I18n::text(QString::fromLatin1(dials[parameter].caption));
      auto *column = new QVBoxLayout;
      column->setSpacing(4);
      auto *dial = new EffectDial(EffectDial::Style::Reverb, controls);
      dial->setObjectName(QStringLiteral("audio-effects-peq-dial"));
      dial->setRange(dials[parameter].minimum, dials[parameter].maximum);
      dial->setSingleStep(dials[parameter].step);
      dial->setPageStep(dials[parameter].step * 3);
      dial->setFixedSize(108, 108);
      dial->setAccessibleName(bandName + QLatin1Char(' ') + caption);
      dial->refreshColor();
      auto *value = label({}, controls, QStringLiteral("audio-effects-peq-value"));
      value->setAlignment(Qt::AlignCenter);
      auto *title = label(caption, controls, QStringLiteral("audio-effects-peq-label"));
      title->setAlignment(Qt::AlignCenter);
      column->addWidget(dial, 0, Qt::AlignHCenter);
      column->addWidget(value);
      column->addWidget(title);
      knobRow->addLayout(column, 1);
      parametricDials_[band * 3 + parameter] = dial;
      parametricValues_[band * 3 + parameter] = value;
      // Only the turned value changes; the other two keep their exact numbers.
      connect(dial, &QDial::valueChanged, this, [this, band, parameter](int position) {
        if (!controller_) return;
        auto next = controller_->parametricBand(band);
        if (parameter == 0) next.freqHz = std::round(20.0 * std::pow(1000.0, position / 1000.0));
        else if (parameter == 1) next.gainDb = position / 10.0;
        else next.q = position / 100.0;
        controller_->setParametricBand(band, next.type, next.freqHz, next.gainDb, next.q);
      });
    }
    controlsLayout->addLayout(knobRow);
    connect(type, &QComboBox::currentIndexChanged, this, [this, band](int index) {
      if (!controller_) return;
      const auto current = controller_->parametricBand(band);
      controller_->setParametricBand(band, index, current.freqHz, current.gainDb, current.q);
    });
  }

  auto *reset = new QPushButton(I18n::text(QStringLiteral("common.reset")), controls);
  reset->setObjectName(QStringLiteral("audio-effects-reset"));
  reset->setAccessibleName(I18n::text(QStringLiteral("audio.parametric_reset")));
  controlsLayout->addWidget(reset, 0, Qt::AlignLeft);
  controlsLayout->addStretch();
  layout->addWidget(controls, 1);
  scroll->setWidget(content);
  pages_->addWidget(scroll);

  connect(toggle, &QCheckBox::toggled, this, [this](bool checked) {
    if (controller_) controller_->setParametricEnabled(checked);
  });
  connect(reset, &QPushButton::clicked, this, [this] {
    if (controller_) controller_->resetParametric();
  });
}

void AudioEffectsPage::createCrossfeedPage() {
  auto *scroll = new QScrollArea(pages_);
  scroll->setObjectName(QStringLiteral("audio-effects-content-scroll"));
  scroll->setWidgetResizable(true);
  auto *content = new QWidget(scroll);
  content->setObjectName(QStringLiteral("audio-effects-crossfeed-content"));
  content->setMinimumWidth(660);
  auto *layout = new QVBoxLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  auto *header = new QFrame(content);
  header->setObjectName(QStringLiteral("audio-effects-crossfeed-header"));
  auto *headerLayout = new QHBoxLayout(header);
  headerLayout->setContentsMargins(20, 15, 20, 15);
  headerLayout->setSpacing(10);
  auto *icon = new QFrame(header);
  icon->setObjectName(QStringLiteral("audio-effects-crossfeed-icon"));
  icon->setFixedSize(54, 54);
  auto *iconLayout = new QVBoxLayout(icon);
  iconLayout->setContentsMargins(0, 0, 0, 0);
  auto *glyph = label({}, icon, QStringLiteral("audio-effects-crossfeed-icon-glyph"));
  glyph->setPixmap(moduleIcon("crossfeed").pixmap(30, 30));
  glyph->setAlignment(Qt::AlignCenter);
  iconLayout->addWidget(glyph);
  auto *heading = new QVBoxLayout;
  heading->setSpacing(4);
  heading->addWidget(label(I18n::text(QStringLiteral("audio.module_crossfeed")), header,
                           QStringLiteral("audio-effects-crossfeed-title")));
  heading->addWidget(label(I18n::text(QStringLiteral("audio.crossfeed_desc")), header,
                           QStringLiteral("audio-effects-crossfeed-subtitle")));
  auto *toggle = new GlowToggleSwitch(I18n::text(QStringLiteral("common.enable")), header);
  toggle->setObjectName(QStringLiteral("audio-effects-crossfeed-toggle"));
  toggle->setAccessibleName(I18n::text(QStringLiteral("audio.crossfeed_enable")));
  moduleToggles_.insert(QStringLiteral("crossfeed"), toggle);
  headerLayout->addWidget(icon);
  headerLayout->addLayout(heading, 1);
  headerLayout->addWidget(toggle, 0, Qt::AlignTop | Qt::AlignRight);
  layout->addWidget(header);

  auto *controls = new QWidget(content);
  controls->setObjectName(QStringLiteral("audio-effects-crossfeed-controls"));
  auto *controlsLayout = new QVBoxLayout(controls);
  controlsLayout->setContentsMargins(20, 28, 20, 24);
  controlsLayout->setSpacing(18);

  auto *knobRow = new QHBoxLayout;
  knobRow->setContentsMargins(40, 0, 40, 0);
  knobRow->setSpacing(40);
  const struct { const char *caption; int minimum; int maximum; int step; } dials[] = {
      {"audio.param_crossfeed_level", 0, 100, 5},
      {"audio.param_crossfeed_delay", 1, 20, 1},
      {"audio.param_crossfeed_cutoff", 300, 2000, 50},
  };
  for (int index = 0; index < 3; ++index) {
    const QString caption = I18n::text(QString::fromLatin1(dials[index].caption));
    auto *column = new QVBoxLayout;
    column->setSpacing(6);
    auto *dial = new EffectDial(EffectDial::Style::Reverb, controls);
    dial->setObjectName(QStringLiteral("audio-effects-crossfeed-dial"));
    dial->setRange(dials[index].minimum, dials[index].maximum);
    dial->setSingleStep(dials[index].step);
    dial->setPageStep(dials[index].step * 2);
    dial->setFixedSize(124, 124);
    dial->setAccessibleName(caption);
    dial->refreshColor();
    auto *value = label({}, controls, QStringLiteral("audio-effects-crossfeed-value"));
    value->setAlignment(Qt::AlignCenter);
    auto *title = label(caption, controls, QStringLiteral("audio-effects-crossfeed-label"));
    title->setAlignment(Qt::AlignCenter);
    column->addWidget(dial, 0, Qt::AlignHCenter);
    column->addWidget(value);
    column->addWidget(title);
    knobRow->addLayout(column, 1);
    crossfeedDials_[index] = dial;
    crossfeedValues_[index] = value;
  }
  controlsLayout->addLayout(knobRow);
  // Spatial audio replaces crossfeed while it is on; the setting is kept.
  crossfeedSpatialNote_ = label(I18n::text(QStringLiteral("audio.crossfeed_spatial_note")), controls,
                                QStringLiteral("audio-effects-crossfeed-label"));
  crossfeedSpatialNote_->setObjectName(QStringLiteral("audio-effects-crossfeed-spatial-note"));
  crossfeedSpatialNote_->setWordWrap(true);
  crossfeedSpatialNote_->setStyleSheet(QStringLiteral("color: #ffcf6e; font-size: 12px;"));
  crossfeedSpatialNote_->setVisible(controller_ && controller_->spatialAudioEnabled());
  controlsLayout->addWidget(crossfeedSpatialNote_);

  auto *reset = new QPushButton(I18n::text(QStringLiteral("common.reset")), controls);
  reset->setObjectName(QStringLiteral("audio-effects-reset"));
  reset->setAccessibleName(I18n::text(QStringLiteral("audio.crossfeed_reset")));
  controlsLayout->addWidget(reset, 0, Qt::AlignLeft);
  controlsLayout->addStretch();
  layout->addWidget(controls, 1);
  scroll->setWidget(content);
  pages_->addWidget(scroll);

  connect(toggle, &QCheckBox::toggled, this, [this](bool checked) {
    if (controller_) controller_->setCrossfeedEnabled(checked);
  });
  connect(crossfeedDials_[0], &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setCrossfeedLevelPercent(value);
  });
  connect(crossfeedDials_[1], &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setCrossfeedDelayMs(value / 10.0);
  });
  connect(crossfeedDials_[2], &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setCrossfeedCutoffHz(value);
  });
  connect(reset, &QPushButton::clicked, this, [this] {
    if (controller_) controller_->resetCrossfeed();
  });
}

void AudioEffectsPage::createSpatialAudioPage() {
  auto *scroll = new QScrollArea(pages_);
  scroll->setObjectName(QStringLiteral("audio-effects-content-scroll"));
  scroll->setWidgetResizable(true);
  auto *content = new QWidget(scroll);
  content->setObjectName(QStringLiteral("audio-effects-spatialaudio-content"));
  content->setMinimumWidth(660);
  auto *layout = new QVBoxLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  auto *header = new QFrame(content);
  header->setObjectName(QStringLiteral("audio-effects-spatialaudio-header"));
  auto *headerLayout = new QHBoxLayout(header);
  headerLayout->setContentsMargins(20, 15, 20, 15);
  headerLayout->setSpacing(10);
  auto *icon = new QFrame(header);
  icon->setObjectName(QStringLiteral("audio-effects-spatialaudio-icon"));
  icon->setFixedSize(54, 54);
  auto *iconLayout = new QVBoxLayout(icon);
  iconLayout->setContentsMargins(0, 0, 0, 0);
  auto *glyph = label({}, icon, QStringLiteral("audio-effects-spatialaudio-icon-glyph"));
  glyph->setPixmap(moduleIcon("spatialaudio").pixmap(30, 30));
  glyph->setAlignment(Qt::AlignCenter);
  iconLayout->addWidget(glyph);
  auto *heading = new QVBoxLayout;
  heading->setSpacing(4);
  heading->addWidget(label(I18n::text(QStringLiteral("audio.module_spatial_audio")), header,
                           QStringLiteral("audio-effects-spatialaudio-title")));
  heading->addWidget(label(I18n::text(QStringLiteral("audio.spatial_audio_desc")), header,
                           QStringLiteral("audio-effects-spatialaudio-subtitle")));
  auto *toggle = new GlowToggleSwitch(I18n::text(QStringLiteral("common.enable")), header);
  toggle->setObjectName(QStringLiteral("audio-effects-spatialaudio-toggle"));
  toggle->setAccessibleName(I18n::text(QStringLiteral("audio.spatial_audio_enable")));
  moduleToggles_.insert(QStringLiteral("spatialaudio"), toggle);
  headerLayout->addWidget(icon);
  headerLayout->addLayout(heading, 1);
  headerLayout->addWidget(toggle, 0, Qt::AlignTop | Qt::AlignRight);
  layout->addWidget(header);

  auto *controls = new QWidget(content);
  controls->setObjectName(QStringLiteral("audio-effects-spatialaudio-controls"));
  auto *controlsLayout = new QVBoxLayout(controls);
  controlsLayout->setContentsMargins(20, 28, 20, 24);
  controlsLayout->setSpacing(18);

  // Mode: headphones (a speaker pair in front), wide speakers, or 8D.
  auto *modeRow = new QHBoxLayout;
  modeRow->setSpacing(8);
  const struct { const char *id; const char *key; } modes[] = {
      {"headphone", "audio.spatial_audio_mode_headphone"},
      {"speakers", "audio.spatial_audio_mode_speakers"},
      {"rotate", "audio.spatial_audio_mode_rotate"},
  };
  for (int index = 0; index < 3; ++index) {
    auto *button = new QPushButton(I18n::text(QString::fromLatin1(modes[index].key)), controls);
    button->setObjectName(QStringLiteral("audio-effects-spatialaudio-mode"));
    button->setProperty("spatialMode", QString::fromLatin1(modes[index].id));
    button->setCheckable(true);
    modeRow->addWidget(button);
    spatialModeButtons_[index] = button;
    connect(button, &QPushButton::clicked, this, [this, id = QString::fromLatin1(modes[index].id)] {
      if (!controller_) return;
      controller_->setSpatialAudioMode(id);
      scheduleControllerSync();  // a click on the active mode must stay checked
    });
  }
  modeRow->addStretch();
  controlsLayout->addLayout(modeRow);

  // One dial page per mode. Speed is in hundredths of a hertz.
  struct DialSpec { const char *param; const char *caption; int minimum; int maximum; int step; };
  const DialSpec headphoneDials[] = {{"angle", "audio.param_spatial_angle", 20, 60, 1},
                                     {"headphoneRoom", "audio.param_spatial_room", 0, 100, 5},
                                     {"mix", "audio.param_spatial_mix", 0, 100, 5}};
  const DialSpec speakerDials[] = {{"width", "audio.param_spatial_width", 0, 100, 5},
                                   {"mix", "audio.param_spatial_mix", 0, 100, 5}};
  const DialSpec rotateDials[] = {{"speed", "audio.param_spatial_speed", 2, 50, 1},
                                  {"rotateRoom", "audio.param_spatial_room", 0, 100, 5},
                                  {"mix", "audio.param_spatial_mix", 0, 100, 5}};
  const struct { const DialSpec *dials; int count; } modeDials[] = {
      {headphoneDials, 3}, {speakerDials, 2}, {rotateDials, 3}};
  spatialModePages_ = new QStackedWidget(controls);
  int dialIndex = 0;
  for (const auto &mode : modeDials) {
    auto *modePage = new QWidget(spatialModePages_);
    modePage->setObjectName(QStringLiteral("audio-effects-spatialaudio-mode-page"));
    auto *knobRow = new QHBoxLayout(modePage);
    knobRow->setContentsMargins(40, 0, 40, 0);
    knobRow->setSpacing(40);
    for (int index = 0; index < mode.count; ++index) {
      const DialSpec &spec = mode.dials[index];
      const QString caption = I18n::text(QString::fromLatin1(spec.caption));
      auto *column = new QVBoxLayout;
      column->setSpacing(6);
      auto *dial = new EffectDial(EffectDial::Style::Reverb, modePage);
      dial->setObjectName(QStringLiteral("audio-effects-spatialaudio-dial"));
      dial->setProperty("spatialParam", QString::fromLatin1(spec.param));
      dial->setRange(spec.minimum, spec.maximum);
      dial->setSingleStep(spec.step);
      dial->setPageStep(spec.step * 2);
      dial->setFixedSize(124, 124);
      dial->setAccessibleName(caption);
      dial->refreshColor();
      auto *value = label({}, modePage, QStringLiteral("audio-effects-spatialaudio-value"));
      value->setAlignment(Qt::AlignCenter);
      auto *title = label(caption, modePage, QStringLiteral("audio-effects-spatialaudio-label"));
      title->setAlignment(Qt::AlignCenter);
      column->addWidget(dial, 0, Qt::AlignHCenter);
      column->addWidget(value);
      column->addWidget(title);
      knobRow->addLayout(column, 1);
      spatialDials_[dialIndex++] = {dial, value, QString::fromLatin1(spec.param)};
      connect(dial, &QDial::valueChanged, this, [this, param = QString::fromLatin1(spec.param)](int position) {
        if (!controller_) return;
        if (param == QLatin1String("angle")) controller_->setSpatialAudioAngleDeg(position);
        else if (param == QLatin1String("headphoneRoom")) controller_->setSpatialAudioHeadphoneRoomPercent(position);
        else if (param == QLatin1String("rotateRoom")) controller_->setSpatialAudioRotateRoomPercent(position);
        else if (param == QLatin1String("mix")) controller_->setSpatialAudioMixPercent(position);
        else if (param == QLatin1String("width")) controller_->setSpatialAudioWidthPercent(position);
        else if (param == QLatin1String("speed")) controller_->setSpatialAudioRotationHz(position / 100.0);
      });
    }
    spatialModePages_->addWidget(modePage);
  }
  controlsLayout->addWidget(spatialModePages_);

  auto *hint = label(I18n::text(QStringLiteral("audio.spatial_audio_hint")), controls,
                     QStringLiteral("audio-effects-spatialaudio-label"));
  hint->setWordWrap(true);
  controlsLayout->addWidget(hint);
  auto *reset = new QPushButton(I18n::text(QStringLiteral("common.reset")), controls);
  reset->setObjectName(QStringLiteral("audio-effects-reset"));
  reset->setAccessibleName(I18n::text(QStringLiteral("audio.spatial_audio_reset")));
  controlsLayout->addWidget(reset, 0, Qt::AlignLeft);
  controlsLayout->addStretch();
  layout->addWidget(controls, 1);
  scroll->setWidget(content);
  pages_->addWidget(scroll);

  connect(toggle, &QCheckBox::toggled, this, [this](bool checked) {
    if (controller_) controller_->setSpatialAudioEnabled(checked);
  });
  connect(reset, &QPushButton::clicked, this, [this] {
    if (controller_) controller_->resetSpatialAudio();
  });
}

void AudioEffectsPage::createExciterPage() {
  auto *scroll = new QScrollArea(pages_);
  scroll->setObjectName(QStringLiteral("audio-effects-content-scroll"));
  scroll->setWidgetResizable(true);
  auto *content = new QWidget(scroll);
  content->setObjectName(QStringLiteral("audio-effects-exciter-content"));
  content->setMinimumWidth(660);
  auto *layout = new QVBoxLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  auto *header = new QFrame(content);
  header->setObjectName(QStringLiteral("audio-effects-exciter-header"));
  auto *headerLayout = new QHBoxLayout(header);
  headerLayout->setContentsMargins(20, 15, 20, 15);
  headerLayout->setSpacing(10);
  auto *icon = new QFrame(header);
  icon->setObjectName(QStringLiteral("audio-effects-exciter-icon"));
  icon->setFixedSize(54, 54);
  auto *iconLayout = new QVBoxLayout(icon);
  iconLayout->setContentsMargins(0, 0, 0, 0);
  auto *glyph = label({}, icon, QStringLiteral("audio-effects-exciter-icon-glyph"));
  glyph->setPixmap(moduleIcon("exciter").pixmap(30, 30));
  glyph->setAlignment(Qt::AlignCenter);
  iconLayout->addWidget(glyph);
  auto *heading = new QVBoxLayout;
  heading->setSpacing(4);
  heading->addWidget(label(I18n::text(QStringLiteral("audio.module_exciter")), header,
                           QStringLiteral("audio-effects-exciter-title")));
  heading->addWidget(label(I18n::text(QStringLiteral("audio.exciter_desc")), header,
                           QStringLiteral("audio-effects-exciter-subtitle")));
  auto *toggle = new GlowToggleSwitch(I18n::text(QStringLiteral("common.enable")), header);
  toggle->setObjectName(QStringLiteral("audio-effects-exciter-toggle"));
  toggle->setAccessibleName(I18n::text(QStringLiteral("audio.exciter_enable")));
  moduleToggles_.insert(QStringLiteral("exciter"), toggle);
  headerLayout->addWidget(icon);
  headerLayout->addLayout(heading, 1);
  headerLayout->addWidget(toggle, 0, Qt::AlignTop | Qt::AlignRight);
  layout->addWidget(header);

  auto *controls = new QWidget(content);
  controls->setObjectName(QStringLiteral("audio-effects-exciter-controls"));
  auto *controlsLayout = new QVBoxLayout(controls);
  controlsLayout->setContentsMargins(20, 28, 20, 24);
  controlsLayout->setSpacing(18);

  auto *knobRow = new QHBoxLayout;
  knobRow->setContentsMargins(40, 0, 40, 0);
  knobRow->setSpacing(40);
  const struct { const char *caption; int minimum; int maximum; int step; } dials[] = {
      {"audio.param_exciter_amount", 0, 100, 5},
      {"audio.param_exciter_frequency", 1000, 8000, 100},
      {"audio.param_exciter_mix", 0, 100, 5},
  };
  for (int index = 0; index < 3; ++index) {
    const QString caption = I18n::text(QString::fromLatin1(dials[index].caption));
    auto *column = new QVBoxLayout;
    column->setSpacing(6);
    auto *dial = new EffectDial(EffectDial::Style::Reverb, controls);
    dial->setObjectName(QStringLiteral("audio-effects-exciter-dial"));
    dial->setRange(dials[index].minimum, dials[index].maximum);
    dial->setSingleStep(dials[index].step);
    dial->setPageStep(dials[index].step * 2);
    dial->setFixedSize(124, 124);
    dial->setAccessibleName(caption);
    dial->refreshColor();
    auto *value = label({}, controls, QStringLiteral("audio-effects-exciter-value"));
    value->setAlignment(Qt::AlignCenter);
    auto *title = label(caption, controls, QStringLiteral("audio-effects-exciter-label"));
    title->setAlignment(Qt::AlignCenter);
    column->addWidget(dial, 0, Qt::AlignHCenter);
    column->addWidget(value);
    column->addWidget(title);
    knobRow->addLayout(column, 1);
    exciterDials_[index] = dial;
    exciterValues_[index] = value;
  }
  controlsLayout->addLayout(knobRow);

  auto *reset = new QPushButton(I18n::text(QStringLiteral("common.reset")), controls);
  reset->setObjectName(QStringLiteral("audio-effects-reset"));
  reset->setAccessibleName(I18n::text(QStringLiteral("audio.exciter_reset")));
  controlsLayout->addWidget(reset, 0, Qt::AlignLeft);
  controlsLayout->addStretch();
  layout->addWidget(controls, 1);
  scroll->setWidget(content);
  pages_->addWidget(scroll);

  connect(toggle, &QCheckBox::toggled, this, [this](bool checked) {
    if (controller_) controller_->setExciterEnabled(checked);
  });
  connect(exciterDials_[0], &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setExciterAmountPercent(value);
  });
  connect(exciterDials_[1], &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setExciterFrequencyHz(value);
  });
  connect(exciterDials_[2], &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setExciterMixPercent(value);
  });
  connect(reset, &QPushButton::clicked, this, [this] {
    if (controller_) controller_->resetExciter();
  });
}

void AudioEffectsPage::createLevellingPage() {
  auto *scroll = new QScrollArea(pages_);
  scroll->setObjectName(QStringLiteral("audio-effects-content-scroll"));
  scroll->setWidgetResizable(true);
  auto *content = new QWidget(scroll);
  content->setObjectName(QStringLiteral("audio-effects-levelling-content"));
  content->setMinimumWidth(900);
  // Three sections side by side: headers in the first row, controls in the second.
  auto *layout = new QGridLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  for (int column = 0; column < 3; ++column) layout->setColumnStretch(column, 1);
  layout->setRowStretch(2, 1);

  auto *header = new QFrame(content);
  header->setObjectName(QStringLiteral("audio-effects-levelling-header"));
  auto *headerLayout = new QVBoxLayout(header);
  headerLayout->setContentsMargins(20, 15, 20, 15);
  headerLayout->setSpacing(10);
  auto *heading = new QVBoxLayout;
  heading->setSpacing(4);
  heading->addWidget(label(I18n::text(QStringLiteral("audio.module_levelling")), header,
                           QStringLiteral("audio-effects-levelling-title")));
  heading->addWidget(label(I18n::text(QStringLiteral("audio.levelling_desc")), header,
                           QStringLiteral("audio-effects-levelling-subtitle")));
  auto *toggle = new GlowToggleSwitch(I18n::text(QStringLiteral("common.enable")), header);
  toggle->setObjectName(QStringLiteral("audio-effects-levelling-toggle"));
  toggle->setAccessibleName(I18n::text(QStringLiteral("audio.levelling_enable")));
  moduleToggles_.insert(QStringLiteral("levelling"), toggle);
  headerLayout->addLayout(heading);
  headerLayout->addStretch();
  toggle->setMinimumWidth(toggle->sizeHint().width() + 16);  // the caption is painted bold
  headerLayout->addWidget(toggle, 0, Qt::AlignLeft);
  layout->addWidget(header, 0, 0);

  auto *controls = new QWidget(content);
  controls->setObjectName(QStringLiteral("audio-effects-levelling-controls"));
  auto *controlsLayout = new QVBoxLayout(controls);
  controlsLayout->setContentsMargins(20, 28, 20, 24);
  controlsLayout->setSpacing(18);

  auto *knobRow = new QHBoxLayout;
  knobRow->setSpacing(12);
  const struct { const char *caption; int minimum; int maximum; int step; } dials[] = {
      {"audio.param_levelling_target", -24, -12, 1},
      {"audio.param_levelling_max_gain", 0, 18, 1},
  };
  for (int index = 0; index < 2; ++index) {
    const QString caption = I18n::text(QString::fromLatin1(dials[index].caption));
    auto *column = new QVBoxLayout;
    column->setSpacing(6);
    auto *dial = new EffectDial(EffectDial::Style::Reverb, controls);
    dial->setObjectName(QStringLiteral("audio-effects-levelling-dial"));
    dial->setRange(dials[index].minimum, dials[index].maximum);
    dial->setSingleStep(dials[index].step);
    dial->setPageStep(dials[index].step * 2);
    dial->setFixedSize(124, 124);
    dial->setAccessibleName(caption);
    dial->refreshColor();
    auto *value = label({}, controls, QStringLiteral("audio-effects-levelling-value"));
    value->setAlignment(Qt::AlignCenter);
    auto *title = label(caption, controls, QStringLiteral("audio-effects-levelling-label"));
    title->setAlignment(Qt::AlignCenter);
    column->addWidget(dial, 0, Qt::AlignHCenter);
    column->addWidget(value);
    column->addWidget(title);
    knobRow->addLayout(column, 1);
    levellingDials_[index] = dial;
    levellingValues_[index] = value;
  }
  controlsLayout->addLayout(knobRow);
  auto *note = label(I18n::text(QStringLiteral("audio.levelling_note")), controls,
                     QStringLiteral("audio-effects-levelling-label"));
  note->setWordWrap(true);
  controlsLayout->addWidget(note);
  auto *profileNote = label(I18n::text(QStringLiteral("audio.site_profile_note")), controls,
                            QStringLiteral("audio-effects-levelling-label"));
  profileNote->setWordWrap(true);
  controlsLayout->addWidget(profileNote);

  controlsLayout->addStretch();
  auto *reset = new QPushButton(I18n::text(QStringLiteral("common.reset")), controls);
  reset->setObjectName(QStringLiteral("audio-effects-reset"));
  reset->setAccessibleName(I18n::text(QStringLiteral("audio.levelling_reset")));
  controlsLayout->addWidget(reset, 0, Qt::AlignLeft);
  layout->addWidget(controls, 1, 0);

  auto *nightHeader = new QFrame(content);
  nightHeader->setObjectName(QStringLiteral("audio-effects-night-header"));
  auto *nightHeaderLayout = new QVBoxLayout(nightHeader);
  nightHeaderLayout->setSpacing(10);
  nightHeaderLayout->setContentsMargins(20, 15, 20, 15);
  auto *nightHeading = new QVBoxLayout;
  nightHeading->setSpacing(4);
  nightHeading->addWidget(label(I18n::text(QStringLiteral("audio.module_night")), nightHeader,
                                QStringLiteral("audio-effects-night-title")));
  nightHeading->addWidget(label(I18n::text(QStringLiteral("audio.night_desc")), nightHeader,
                                QStringLiteral("audio-effects-night-subtitle")));
  auto *nightToggle = new GlowToggleSwitch(I18n::text(QStringLiteral("common.enable")), nightHeader);
  nightToggle->setObjectName(QStringLiteral("audio-effects-night-toggle"));
  nightToggle->setAccessibleName(I18n::text(QStringLiteral("audio.night_enable")));
  moduleToggles_.insert(QStringLiteral("night"), nightToggle);
  nightHeaderLayout->addLayout(nightHeading);
  nightHeaderLayout->addStretch();
  nightToggle->setMinimumWidth(nightToggle->sizeHint().width() + 16);  // the caption is painted bold
  nightHeaderLayout->addWidget(nightToggle, 0, Qt::AlignLeft);
  layout->addWidget(nightHeader, 0, 1);

  auto *nightControls = new QWidget(content);
  nightControls->setObjectName(QStringLiteral("audio-effects-night-controls"));
  auto *nightLayout = new QVBoxLayout(nightControls);
  nightLayout->setContentsMargins(20, 28, 20, 24);
  nightLayout->setSpacing(6);
  const QString strength = I18n::text(QStringLiteral("audio.param_night_strength"));
  auto *nightDial = new EffectDial(EffectDial::Style::Reverb, nightControls);
  nightDial->setObjectName(QStringLiteral("audio-effects-night-dial"));
  nightDial->setRange(0, 100);
  nightDial->setSingleStep(5);
  nightDial->setPageStep(10);
  nightDial->setFixedSize(124, 124);
  nightDial->setAccessibleName(strength);
  nightDial->refreshColor();
  nightDial_ = nightDial;
  nightValue_ = label({}, nightControls, QStringLiteral("audio-effects-night-value"));
  nightValue_->setAlignment(Qt::AlignCenter);
  auto *nightTitle = label(strength, nightControls, QStringLiteral("audio-effects-night-label"));
  nightTitle->setAlignment(Qt::AlignCenter);
  auto *nightReset = new QPushButton(I18n::text(QStringLiteral("common.reset")), nightControls);
  nightReset->setObjectName(QStringLiteral("audio-effects-reset"));
  nightReset->setAccessibleName(I18n::text(QStringLiteral("audio.night_reset")));
  nightLayout->addWidget(nightDial, 0, Qt::AlignHCenter);
  nightLayout->addWidget(nightValue_);
  nightLayout->addWidget(nightTitle);
  nightLayout->addStretch();
  nightLayout->addWidget(nightReset, 0, Qt::AlignLeft);
  layout->addWidget(nightControls, 1, 1);
  auto *loudnessHeader = new QFrame(content);
  loudnessHeader->setObjectName(QStringLiteral("audio-effects-loudness-header"));
  auto *loudnessHeaderLayout = new QVBoxLayout(loudnessHeader);
  loudnessHeaderLayout->setSpacing(10);
  loudnessHeaderLayout->setContentsMargins(20, 15, 20, 15);
  auto *loudnessHeading = new QVBoxLayout;
  loudnessHeading->setSpacing(4);
  loudnessHeading->addWidget(label(I18n::text(QStringLiteral("audio.module_loudness")), loudnessHeader,
                                QStringLiteral("audio-effects-loudness-title")));
  auto *loudnessToggle = new GlowToggleSwitch(I18n::text(QStringLiteral("common.enable")), loudnessHeader);
  loudnessToggle->setObjectName(QStringLiteral("audio-effects-loudness-toggle"));
  loudnessToggle->setAccessibleName(I18n::text(QStringLiteral("audio.loudness_enable")));
  moduleToggles_.insert(QStringLiteral("loudness"), loudnessToggle);
  loudnessHeaderLayout->addLayout(loudnessHeading);
  loudnessHeaderLayout->addStretch();
  loudnessToggle->setMinimumWidth(loudnessToggle->sizeHint().width() + 16);  // the caption is painted bold
  loudnessHeaderLayout->addWidget(loudnessToggle, 0, Qt::AlignLeft);
  layout->addWidget(loudnessHeader, 0, 2);

  auto *loudnessControls = new QWidget(content);
  loudnessControls->setObjectName(QStringLiteral("audio-effects-loudness-controls"));
  auto *loudnessLayout = new QVBoxLayout(loudnessControls);
  loudnessLayout->setContentsMargins(20, 28, 20, 24);
  loudnessLayout->setSpacing(6);
  const QString loudnessStrength = I18n::text(QStringLiteral("audio.param_loudness_strength"));
  auto *loudnessDial = new EffectDial(EffectDial::Style::Reverb, loudnessControls);
  loudnessDial->setObjectName(QStringLiteral("audio-effects-loudness-dial"));
  loudnessDial->setRange(0, 100);
  loudnessDial->setSingleStep(5);
  loudnessDial->setPageStep(10);
  loudnessDial->setFixedSize(124, 124);
  loudnessDial->setAccessibleName(loudnessStrength);
  loudnessDial->refreshColor();
  loudnessDial_ = loudnessDial;
  loudnessValue_ = label({}, loudnessControls, QStringLiteral("audio-effects-loudness-value"));
  loudnessValue_->setAlignment(Qt::AlignCenter);
  auto *loudnessTitle = label(loudnessStrength, loudnessControls, QStringLiteral("audio-effects-loudness-label"));
  loudnessTitle->setAlignment(Qt::AlignCenter);
  auto *loudnessReset = new QPushButton(I18n::text(QStringLiteral("common.reset")), loudnessControls);
  loudnessReset->setObjectName(QStringLiteral("audio-effects-reset"));
  loudnessReset->setAccessibleName(I18n::text(QStringLiteral("audio.loudness_reset")));
  loudnessLayout->addWidget(loudnessDial, 0, Qt::AlignHCenter);
  loudnessLayout->addWidget(loudnessValue_);
  loudnessLayout->addWidget(loudnessTitle);
  loudnessLayout->addStretch();
  loudnessLayout->addWidget(loudnessReset, 0, Qt::AlignLeft);
  layout->addWidget(loudnessControls, 1, 2);
  scroll->setWidget(content);
  pages_->addWidget(scroll);

  connect(loudnessToggle, &QCheckBox::toggled, this, [this](bool checked) {
    if (controller_) controller_->setLoudnessEnabled(checked);
  });
  connect(loudnessDial, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setLoudnessStrengthPercent(value);
  });
  connect(loudnessReset, &QPushButton::clicked, this, [this] {
    if (controller_) controller_->resetLoudness();
  });
  connect(nightToggle, &QCheckBox::toggled, this, [this](bool checked) {
    if (controller_) controller_->setNightEnabled(checked);
  });
  connect(nightDial, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setNightStrengthPercent(value);
  });
  connect(nightReset, &QPushButton::clicked, this, [this] {
    if (controller_) controller_->resetNight();
  });
  connect(toggle, &QCheckBox::toggled, this, [this](bool checked) {
    if (controller_) controller_->setLevellingEnabled(checked);
  });
  connect(levellingDials_[0], &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setLevellingTargetDb(value);
  });
  connect(levellingDials_[1], &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setLevellingMaxGainDb(value);
  });
  connect(reset, &QPushButton::clicked, this, [this] {
    if (controller_) controller_->resetLevelling();
  });
}

void AudioEffectsPage::createDialoguePage() {
  auto *scroll = new QScrollArea(pages_);
  scroll->setObjectName(QStringLiteral("audio-effects-content-scroll"));
  scroll->setWidgetResizable(true);
  auto *content = new QWidget(scroll);
  content->setObjectName(QStringLiteral("audio-effects-dialogue-content"));
  content->setMinimumWidth(660);
  auto *layout = new QVBoxLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  auto *header = new QFrame(content);
  header->setObjectName(QStringLiteral("audio-effects-dialogue-header"));
  auto *headerLayout = new QHBoxLayout(header);
  headerLayout->setContentsMargins(20, 15, 20, 15);
  headerLayout->setSpacing(10);
  auto *icon = new QFrame(header);
  icon->setObjectName(QStringLiteral("audio-effects-dialogue-icon"));
  icon->setFixedSize(54, 54);
  auto *iconLayout = new QVBoxLayout(icon);
  iconLayout->setContentsMargins(0, 0, 0, 0);
  auto *glyph = label({}, icon, QStringLiteral("audio-effects-dialogue-icon-glyph"));
  glyph->setPixmap(moduleIcon("dialogue").pixmap(30, 30));
  glyph->setAlignment(Qt::AlignCenter);
  iconLayout->addWidget(glyph);
  auto *heading = new QVBoxLayout;
  heading->setSpacing(4);
  heading->addWidget(label(I18n::text(QStringLiteral("audio.module_dialogue")), header,
                           QStringLiteral("audio-effects-dialogue-title")));
  heading->addWidget(label(I18n::text(QStringLiteral("audio.dialogue_desc")), header,
                           QStringLiteral("audio-effects-dialogue-subtitle")));
  auto *toggle = new GlowToggleSwitch(I18n::text(QStringLiteral("common.enable")), header);
  toggle->setObjectName(QStringLiteral("audio-effects-dialogue-toggle"));
  toggle->setAccessibleName(I18n::text(QStringLiteral("audio.dialogue_enable")));
  moduleToggles_.insert(QStringLiteral("dialogue"), toggle);
  headerLayout->addWidget(icon);
  headerLayout->addLayout(heading, 1);
  headerLayout->addWidget(toggle, 0, Qt::AlignTop | Qt::AlignRight);
  layout->addWidget(header);

  auto *controls = new QWidget(content);
  controls->setObjectName(QStringLiteral("audio-effects-dialogue-controls"));
  auto *controlsLayout = new QVBoxLayout(controls);
  controlsLayout->setContentsMargins(20, 28, 20, 24);
  controlsLayout->setSpacing(6);
  const QString strength = I18n::text(QStringLiteral("audio.param_dialogue_strength"));
  auto *dial = new EffectDial(EffectDial::Style::Reverb, controls);
  dial->setObjectName(QStringLiteral("audio-effects-dialogue-dial"));
  dial->setRange(0, 100);
  dial->setSingleStep(5);
  dial->setPageStep(10);
  dial->setFixedSize(124, 124);
  dial->setAccessibleName(strength);
  dial->refreshColor();
  dialogueDial_ = dial;
  dialogueValue_ = label({}, controls, QStringLiteral("audio-effects-dialogue-value"));
  dialogueValue_->setAlignment(Qt::AlignCenter);
  auto *title = label(strength, controls, QStringLiteral("audio-effects-dialogue-label"));
  title->setAlignment(Qt::AlignCenter);
  auto *reset = new QPushButton(I18n::text(QStringLiteral("common.reset")), controls);
  reset->setObjectName(QStringLiteral("audio-effects-reset"));
  reset->setAccessibleName(I18n::text(QStringLiteral("audio.dialogue_reset")));
  controlsLayout->addWidget(dial, 0, Qt::AlignHCenter);
  controlsLayout->addWidget(dialogueValue_);
  controlsLayout->addWidget(title);
  auto *profileNote = label(I18n::text(QStringLiteral("audio.site_profile_note")), controls,
                            QStringLiteral("audio-effects-dialogue-label"));
  profileNote->setWordWrap(true);
  controlsLayout->addWidget(profileNote);
  controlsLayout->addWidget(reset, 0, Qt::AlignLeft);
  controlsLayout->addStretch();
  layout->addWidget(controls, 1);
  scroll->setWidget(content);
  pages_->addWidget(scroll);

  connect(toggle, &QCheckBox::toggled, this, [this](bool checked) {
    if (controller_) controller_->setDialogueEnabled(checked);
  });
  connect(dial, &QDial::valueChanged, this, [this](int value) {
    if (controller_) controller_->setDialogueStrengthPercent(value);
  });
  connect(reset, &QPushButton::clicked, this, [this] {
    if (controller_) controller_->resetDialogue();
  });
}

// Meeting microphone A2: noise suppression for what sites hear from the
// microphone. Off by default; independent of the output effects switch.
// A segmented peak meter, -60..0 dBFS. The shown level is also the dynamic
// property "levelDb" (tests read it).
class MicrophoneLevelBar final : public QWidget {
 public:
  explicit MicrophoneLevelBar(QWidget *parent) : QWidget(parent) {
    setMinimumSize(220, 16);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setProperty("levelDb", levelDb_);
  }
  void setLevel(float db) {
    if (db == levelDb_) return;
    levelDb_ = db;
    setProperty("levelDb", db);
    update();
  }

 protected:
  void paintEvent(QPaintEvent *) override {
    constexpr int kSegments = 30;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal gap = 3.0;
    const qreal width = (this->width() - gap * (kSegments - 1)) / kSegments;
    const int lit = qRound((levelDb_ - dalinira::audio::meter::kFloorDb) / -dalinira::audio::meter::kFloorDb * kSegments);
    for (int i = 0; i < kSegments; ++i) {
      QColor color = i >= kSegments - 2 ? QColor(0xff, 0x6b, 0x6b) : i >= kSegments - 6 ? QColor(0xf5, 0xc4, 0x50)
                                                                                      : QColor(0x64, 0xdc, 0xff);
      if (i >= lit) color.setAlpha(45);
      painter.setPen(Qt::NoPen);
      painter.setBrush(color);
      painter.drawRoundedRect(QRectF(i * (width + gap), 0, width, height()), 2, 2);
    }
  }

 private:
  float levelDb_ = dalinira::audio::meter::kFloorDb;
};

void AudioEffectsPage::createMicrophonePage() {
  auto *scroll = new QScrollArea(pages_);
  scroll->setObjectName(QStringLiteral("audio-effects-content-scroll"));
  scroll->setWidgetResizable(true);
  auto *content = new QWidget(scroll);
  content->setObjectName(QStringLiteral("audio-effects-microphone-content"));
  content->setMinimumWidth(660);
  auto *layout = new QVBoxLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  auto *header = new QFrame(content);
  header->setObjectName(QStringLiteral("audio-effects-microphone-header"));
  auto *headerLayout = new QHBoxLayout(header);
  headerLayout->setContentsMargins(20, 15, 20, 15);
  headerLayout->setSpacing(10);
  auto *icon = new QFrame(header);
  icon->setObjectName(QStringLiteral("audio-effects-microphone-icon"));
  icon->setFixedSize(54, 54);
  auto *iconLayout = new QVBoxLayout(icon);
  iconLayout->setContentsMargins(0, 0, 0, 0);
  auto *glyph = label({}, icon, QStringLiteral("audio-effects-microphone-icon-glyph"));
  glyph->setPixmap(moduleIcon("microphone").pixmap(30, 30));
  glyph->setAlignment(Qt::AlignCenter);
  iconLayout->addWidget(glyph);
  auto *heading = new QVBoxLayout;
  heading->setSpacing(4);
  heading->addWidget(label(I18n::text(QStringLiteral("audio.microphone_noise_title")), header,
                           QStringLiteral("audio-effects-microphone-title")));
  auto *subtitle = label(I18n::text(QStringLiteral("audio.microphone_noise_help")), header,
                         QStringLiteral("audio-effects-microphone-subtitle"));
  subtitle->setWordWrap(true);
  heading->addWidget(subtitle);
  auto *toggle = new GlowToggleSwitch(I18n::text(QStringLiteral("common.enable")), header);
  toggle->setObjectName(QStringLiteral("audio-effects-microphone-noise-switch"));
  toggle->setAccessibleName(I18n::text(QStringLiteral("audio.microphone_noise_enable")));
  headerLayout->addWidget(icon);
  headerLayout->addLayout(heading, 1);
  headerLayout->addWidget(toggle, 0, Qt::AlignTop | Qt::AlignRight);
  layout->addWidget(header);
  auto *controls = new QWidget(content);
  controls->setObjectName(QStringLiteral("audio-effects-microphone-controls"));
  auto *controlsLayout = new QVBoxLayout(controls);
  controlsLayout->setContentsMargins(20, 18, 20, 18);
  controlsLayout->setSpacing(12);

  // Device line, two meters, hint and "Dene"
  // (docs/plans/2026-12-14-microphone-meter-design.md).
  auto *card = new QFrame(controls);
  card->setObjectName(QStringLiteral("audio-effects-microphone-meter-card"));
  auto *cardLayout = new QGridLayout(card);
  cardLayout->setContentsMargins(18, 16, 18, 16);
  cardLayout->setHorizontalSpacing(14);
  cardLayout->setVerticalSpacing(12);
  microphoneDevice_ = label({}, card, QStringLiteral("audio-effects-microphone-device"));
  microphoneDevice_->setTextFormat(Qt::PlainText);
  cardLayout->addWidget(microphoneDevice_, 0, 0, 1, 4);
  const auto addMeterRow = [&](int row, const char *key, const QString &name, MicrophoneLevelBar *&bar,
                               QLabel *&value) {
    cardLayout->addWidget(label(I18n::text(QString::fromLatin1(key)), card,
                                QStringLiteral("audio-effects-microphone-meter-label")), row, 0);
    bar = new MicrophoneLevelBar(card);
    bar->setObjectName(name);
    cardLayout->addWidget(bar, row, 1);
    value = label({}, card, QStringLiteral("audio-effects-microphone-meter-value"));
    value->setMinimumWidth(64);
    cardLayout->addWidget(value, row, 2);
  };
  addMeterRow(1, "audio.microphone_input", QStringLiteral("audio-effects-microphone-input-meter"),
              microphoneInputMeter_, microphoneInputValue_);
  addMeterRow(2, "audio.microphone_output", QStringLiteral("audio-effects-microphone-output-meter"),
              microphoneOutputMeter_, microphoneOutputValue_);
  microphoneReduction_ = label({}, card, QStringLiteral("audio-effects-microphone-reduction"));
  microphoneReduction_->setMinimumWidth(72);
  // Hiding it must not shift the meters or the Dene button.
  QSizePolicy reductionPolicy = microphoneReduction_->sizePolicy();
  reductionPolicy.setRetainSizeWhenHidden(true);
  microphoneReduction_->setSizePolicy(reductionPolicy);
  cardLayout->addWidget(microphoneReduction_, 2, 3);
  cardLayout->setColumnStretch(1, 1);
  microphoneHint_ = label(I18n::text(QStringLiteral("audio.microphone_hint")), card,
                          QStringLiteral("audio-effects-microphone-hint"));
  microphoneHint_->setWordWrap(true);
  cardLayout->addWidget(microphoneHint_, 3, 0, 1, 3);
  microphoneTry_ = new QPushButton(card);
  microphoneTry_->setObjectName(QStringLiteral("audio-effects-microphone-try"));
  microphoneTry_->setCheckable(true);
  microphoneTry_->setCursor(Qt::PointingHandCursor);
  microphoneTry_->setToolTip(I18n::text(QStringLiteral("audio.microphone_try_help")));
  cardLayout->addWidget(microphoneTry_, 3, 3, Qt::AlignRight);
  controlsLayout->addWidget(card);
  controlsLayout->addStretch(1);
  layout->addWidget(controls, 1);
  scroll->setWidget(content);
  pages_->addWidget(scroll);

  microphonePollTimer_.setInterval(50);
  connect(&microphonePollTimer_, &QTimer::timeout, this, &AudioEffectsPage::pollMicrophoneLevels);

  auto *microphone = controller_ ? controller_->microphoneEffects() : nullptr;
  toggle->setChecked(microphone && microphone->noiseSuppression());
  toggle->setEnabled(microphone != nullptr);
  microphoneTry_->setEnabled(microphone && microphone->bridge());
  pollMicrophoneLevels();
  refreshMicrophonePanel();
  if (!microphone) return;
  connect(microphoneTry_, &QPushButton::clicked, microphone, [microphone] { microphone->startTrial(); });
  connect(microphone, &dalinira::audio::MicrophoneEffectsController::trialChanged, this, [this] {
    pollMicrophoneLevels();
  });
  if (auto *bridge = microphone->bridge())
    connect(bridge, &dalinira::audio::PipeWireMicrophoneBridge::defaultMicrophoneChanged, this,
            &AudioEffectsPage::refreshMicrophonePanel);
  connect(toggle, &QCheckBox::toggled, microphone, &dalinira::audio::MicrophoneEffectsController::setNoiseSuppression);
  connect(microphone, &dalinira::audio::MicrophoneEffectsController::noiseSuppressionChanged, toggle,
          [toggle](bool enabled) {
            const QSignalBlocker blocker(toggle);
            toggle->setChecked(enabled);
          });
}

void AudioEffectsPage::refreshMicrophonePanel() {
  if (!microphoneDevice_) return;
  auto *microphone = controller_ ? controller_->microphoneEffects() : nullptr;
  auto *bridge = microphone ? microphone->bridge() : nullptr;
  const auto device = bridge ? bridge->defaultMicrophone() : dalinira::audio::PipeWireMicrophoneBridge::MicrophoneDevice{};
  using Kind = dalinira::audio::meter::MicrophoneKind;
  if (!device.known) {
    microphoneDevice_->setText(I18n::text(QStringLiteral("audio.microphone_unknown")));
  } else if (!device.present) {
    microphoneDevice_->setText(I18n::text(QStringLiteral("audio.microphone_none")));
  } else {
    const char *typeKey = device.kind == Kind::Usb         ? "audio.microphone_type_usb"
                          : device.kind == Kind::Bluetooth ? "audio.microphone_type_bluetooth"
                          : device.kind == Kind::Internal  ? "audio.microphone_type_internal"
                                                           : "audio.microphone_type_other";
    microphoneDevice_->setText(I18n::text(QStringLiteral("audio.microphone_device"))
                                   .arg(device.description, I18n::text(QString::fromLatin1(typeKey))));
  }
  if (microphoneHint_) microphoneHint_->setText(I18n::text(QStringLiteral("audio.microphone_hint")));
  if (microphoneTry_) {
    const bool trial = microphone && microphone->trialActive();
    const QSignalBlocker blocker(microphoneTry_);
    microphoneTry_->setChecked(trial);
    const int seconds = trial ? (microphone->trialRemainingMs() + 999) / 1000 : 0;
    microphoneTry_->setText(trial ? I18n::text(QStringLiteral("audio.microphone_try_count")).arg(seconds)
                                  : I18n::text(QStringLiteral("audio.microphone_try")));
  }
}

void AudioEffectsPage::pollMicrophoneLevels() {
  if (!microphoneInputMeter_) return;
  auto *microphone = controller_ ? controller_->microphoneEffects() : nullptr;
  auto *bridge = microphone ? microphone->bridge() : nullptr;
  const auto levels = bridge ? bridge->levels() : dalinira::audio::PipeWireMicrophoneBridge::Levels{};
  const float elapsedMs = microphonePollClock_.isValid() ? static_cast<float>(microphonePollClock_.restart()) : 50.0f;
  if (!microphonePollClock_.isValid()) microphonePollClock_.start();
  namespace meter = dalinira::audio::meter;
  microphoneInputShownDb_ = levels.live ? meter::decay(microphoneInputShownDb_, levels.inputDb, elapsedMs)
                                        : meter::kFloorDb;
  microphoneOutputShownDb_ = levels.live ? meter::decay(microphoneOutputShownDb_, levels.outputDb, elapsedMs)
                                         : meter::kFloorDb;
  microphoneInputMeter_->setLevel(microphoneInputShownDb_);
  microphoneOutputMeter_->setLevel(microphoneOutputShownDb_);
  const auto dbText = [](float db, bool live) {
    if (!live || db <= meter::kFloorDb) return QStringLiteral("—");
    const int rounded = qRound(db);
    return (rounded < 0 ? QStringLiteral("−%1 dB").arg(-rounded) : QStringLiteral("%1 dB").arg(rounded));
  };
  microphoneInputValue_->setText(dbText(microphoneInputShownDb_, levels.live));
  microphoneOutputValue_->setText(dbText(microphoneOutputShownDb_, levels.live));
  // The suppression's effect, while there is something to suppress.
  // Held for a second after the last loud tick, so it does not blink as the
  // level crosses the threshold.
  constexpr int kReductionHoldTicks = 20;
  const int reduction = std::max(0, qRound(microphoneInputShownDb_ - microphoneOutputShownDb_));
  const bool loud = levels.live && microphone && microphone->noiseSuppression() && levels.inputDb > -50.0f
      && reduction > 0;
  if (loud) {
    microphoneReductionHold_ = kReductionHoldTicks;
    microphoneReduction_->setText(QStringLiteral("(−%1 dB)").arg(reduction));
  } else if (microphoneReductionHold_ > 0 && levels.live) {
    --microphoneReductionHold_;
  } else {
    microphoneReductionHold_ = 0;
  }
  microphoneReduction_->setVisible(microphoneReductionHold_ > 0);
  microphoneHint_->setVisible(!levels.live);
  refreshMicrophonePanel();
}

void AudioEffectsPage::updateMicrophonePolling() {
  auto *microphone = controller_ ? controller_->microphoneEffects() : nullptr;
  const bool onPage = isVisible() && navigation_ && currentSubpanelId() == QLatin1String("microphone");
  if (onPage && microphone) {
    if (!microphonePollTimer_.isActive()) {
      microphonePollClock_.invalidate();
      microphonePollTimer_.start();
    }
    return;
  }
  microphonePollTimer_.stop();
  // A trial only makes sense while its meters are in view.
  if (microphone && microphone->trialActive()) microphone->stopTrial();
  pollMicrophoneLevels();
}

QList<QWidget *> AudioEffectsPage::addSiteRow(int row, const QString &id, const QString &name, bool removable) {
  const struct { const char *id; const char *key; } profiles[] = {
      {"general", "audio.site_profile_general"}, {"music", "audio.site_profile_music"},
      {"film", "audio.site_profile_film"},       {"speech", "audio.site_profile_speech"},
      {"off", "audio.site_profile_off"},
  };
  QWidget *parent = siteGrid_->parentWidget();
  auto *icon = label({}, parent, QStringLiteral("audio-effects-site-icon-") + id);
  icon->setFixedSize(20, 20);
  siteIcons_.insert(id, icon);
  auto *title = label(name, parent, QStringLiteral("audio-effects-siteprofiles-value"));
  title->setTextFormat(Qt::PlainText);
  auto *combo = new QComboBox(parent);
  combo->setObjectName(QStringLiteral("audio-effects-site-profile-") + id);
  combo->setAccessibleName(name);
  for (const auto &profile : profiles)
    combo->addItem(I18n::text(QString::fromLatin1(profile.key)), QString::fromLatin1(profile.id));
  if (controller_) combo->setCurrentIndex(combo->findData(controller_->siteProfile(id)));
  siteProfileCombos_.insert(id, combo);
  connect(combo, &QComboBox::currentIndexChanged, this, [this, id, combo] {
    if (controller_) controller_->setSiteProfile(id, combo->currentData().toString());
  });
  siteGrid_->addWidget(icon, row, 0);
  siteGrid_->addWidget(title, row, 1);
  siteGrid_->addWidget(combo, row, 2);
  QList<QWidget *> widgets{icon, title, combo};
  if (removable) {
    auto *remove = new QPushButton(I18n::text(QStringLiteral("audio.site_remove")), parent);
    remove->setObjectName(QStringLiteral("audio-effects-site-remove-") + id);
    remove->setProperty("siteButton", true);
    connect(remove, &QPushButton::clicked, this, [this, id] {
      if (controller_) controller_->removeCustomSite(id);
    });
    siteGrid_->addWidget(remove, row, 3);
    widgets.append(remove);
  }
  return widgets;
}

void AudioEffectsPage::rebuildCustomSiteRows() {
  if (!controller_ || !siteGrid_) return;
  for (auto entry = customSiteRows_.cbegin(); entry != customSiteRows_.cend(); ++entry) {
    siteProfileCombos_.remove(entry.key());
    siteIcons_.remove(entry.key());
    for (QWidget *widget : entry.value()) {
      widget->setObjectName(QString());
      widget->hide();
      siteGrid_->removeWidget(widget);
      widget->deleteLater();
    }
  }
  customSiteRows_.clear();
  shownCustomSites_ = controller_->customSites();
  int row = 6;  // after the built-in sites
  for (const QString &domain : std::as_const(shownCustomSites_))
    customSiteRows_.insert(domain, addSiteRow(row++, domain, domain, true));
  refreshSiteIcons();
}

void AudioEffectsPage::setSiteIconProvider(std::function<QIcon(const QUrl &)> provider) {
  siteIconProvider_ = std::move(provider);
  refreshSiteIcons();
}

void AudioEffectsPage::refreshSiteIcons() {
  static const QHash<QString, QString> builtIn{
      {QStringLiteral("youtube"), QStringLiteral("www.youtube.com")},
      {QStringLiteral("reddit"), QStringLiteral("www.reddit.com")},
      {QStringLiteral("x"), QStringLiteral("x.com")},
      {QStringLiteral("facebook"), QStringLiteral("www.facebook.com")},
      {QStringLiteral("instagram"), QStringLiteral("www.instagram.com")},
      {QStringLiteral("tiktok"), QStringLiteral("www.tiktok.com")},
  };
  for (auto entry = siteIcons_.cbegin(); entry != siteIcons_.cend(); ++entry) {
    const QString host = builtIn.value(entry.key(), entry.key());
    QPixmap pixmap;
    if (siteIconProvider_)
      pixmap = siteIconProvider_(QUrl(QStringLiteral("https://%1/").arg(host))).pixmap(20, 20);
    if (pixmap.isNull()) {  // a plain letter tile
      pixmap = QPixmap(20, 20);
      pixmap.fill(Qt::transparent);
      QPainter painter(&pixmap);
      painter.setRenderHint(QPainter::Antialiasing);
      painter.setPen(Qt::NoPen);
      painter.setBrush(QColor(QStringLiteral("#2c3a42")));
      painter.drawRoundedRect(QRectF(0, 0, 20, 20), 5, 5);
      painter.setPen(Qt::white);
      QFont font = painter.font();
      font.setBold(true);
      font.setPixelSize(11);
      painter.setFont(font);
      painter.drawText(pixmap.rect(), Qt::AlignCenter, entry.key().left(1).toUpper());
    }
    entry.value()->setPixmap(pixmap);
  }
}

void AudioEffectsPage::createSiteProfilesPage() {
  auto *scroll = new QScrollArea(pages_);
  scroll->setObjectName(QStringLiteral("audio-effects-content-scroll"));
  scroll->setWidgetResizable(true);
  auto *content = new QWidget(scroll);
  content->setObjectName(QStringLiteral("audio-effects-siteprofiles-content"));
  content->setMinimumWidth(660);
  auto *layout = new QVBoxLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  auto *header = new QFrame(content);
  header->setObjectName(QStringLiteral("audio-effects-siteprofiles-header"));
  auto *headerLayout = new QHBoxLayout(header);
  headerLayout->setContentsMargins(20, 15, 20, 15);
  headerLayout->setSpacing(10);
  auto *icon = new QFrame(header);
  icon->setObjectName(QStringLiteral("audio-effects-siteprofiles-icon"));
  icon->setFixedSize(54, 54);
  auto *iconLayout = new QVBoxLayout(icon);
  iconLayout->setContentsMargins(0, 0, 0, 0);
  auto *glyph = label({}, icon, QStringLiteral("audio-effects-siteprofiles-icon-glyph"));
  glyph->setPixmap(moduleIcon("siteprofiles").pixmap(30, 30));
  glyph->setAlignment(Qt::AlignCenter);
  iconLayout->addWidget(glyph);
  auto *heading = new QVBoxLayout;
  heading->setSpacing(4);
  heading->addWidget(label(I18n::text(QStringLiteral("audio.module_site_profiles")), header,
                           QStringLiteral("audio-effects-siteprofiles-title")));
  auto *subtitle = label(I18n::text(QStringLiteral("audio.site_profiles_desc")), header,
                         QStringLiteral("audio-effects-siteprofiles-subtitle"));
  subtitle->setWordWrap(true);
  heading->addWidget(subtitle);
  headerLayout->addWidget(icon);
  headerLayout->addLayout(heading, 1);
  layout->addWidget(header);

  auto *whitelistWrap = new QWidget(content);
  auto *whitelistWrapLayout = new QVBoxLayout(whitelistWrap);
  whitelistWrapLayout->setContentsMargins(20, 18, 20, 0);
  whitelistWrapLayout->setSpacing(0);
  auto *whitelistCard = new QFrame(whitelistWrap);
  whitelistCard->setObjectName(QStringLiteral("audio-effects-siteprofiles-whitelist"));
  auto *whitelistCardLayout = new QVBoxLayout(whitelistCard);
  whitelistCardLayout->setContentsMargins(16, 12, 16, 12);
  whitelistCardLayout->setSpacing(12);
  auto *whitelistHeader = new QHBoxLayout;
  whitelistHeader->setSpacing(14);
  auto *whitelistText = new QVBoxLayout;
  whitelistText->setSpacing(4);
  auto *whitelistTitle = label(I18n::text(QStringLiteral("audio.site_whitelist_mode")), whitelistCard,
                               QStringLiteral("audio-effects-siteprofiles-whitelist-title"));
  whitelistTitle->setWordWrap(true);
  auto *whitelistDesc = label(I18n::text(QStringLiteral("audio.site_whitelist_mode_desc")), whitelistCard,
                              QStringLiteral("audio-effects-siteprofiles-whitelist-desc"));
  whitelistDesc->setWordWrap(true);
  whitelistText->addWidget(whitelistTitle);
  whitelistText->addWidget(whitelistDesc);
  siteWhitelistToggle_ = new GlowToggleSwitch(whitelistCard);
  siteWhitelistToggle_->setObjectName(QStringLiteral("audio-effects-site-whitelist-toggle"));
  siteWhitelistToggle_->setAccessibleName(I18n::text(QStringLiteral("audio.site_whitelist_mode")));
  siteWhitelistToggle_->setAccessibleDescription(I18n::text(QStringLiteral("audio.site_whitelist_mode_desc")));
  siteWhitelistToggle_->setChecked(controller_ && controller_->siteWhitelistMode());
  whitelistHeader->addLayout(whitelistText, 1);
  whitelistHeader->addWidget(siteWhitelistToggle_, 0, Qt::AlignVCenter);
  whitelistCardLayout->addLayout(whitelistHeader);
  connect(siteWhitelistToggle_, &QCheckBox::toggled, this, [this](bool checked) {
    if (controller_) controller_->setSiteWhitelistMode(checked);
  });
  whitelistWrapLayout->addWidget(whitelistCard);
  layout->addWidget(whitelistWrap);

  auto *controls = new QWidget(content);
  controls->setObjectName(QStringLiteral("audio-effects-siteprofiles-controls"));
  auto *grid = new QGridLayout(controls);
  grid->setContentsMargins(20, 24, 20, 24);
  grid->setHorizontalSpacing(14);
  grid->setVerticalSpacing(12);
  siteGrid_ = grid;
  // Brand names are the same in every language.
  const struct { const char *id; const char *name; } sites[] = {
      {"youtube", "YouTube"}, {"reddit", "Reddit"},       {"x", "X"},
      {"facebook", "Facebook"}, {"instagram", "Instagram"}, {"tiktok", "TikTok"},
  };
  int row = 0;
  for (const auto &site : sites)
    addSiteRow(row++, QString::fromLatin1(site.id), QString::fromLatin1(site.name), false);
  // The user's own sites take the rows between the built-in ones and the form.
  row += WebAudioEffectsController::kMaxCustomSites;
  siteInput_ = new QLineEdit(controls);
  siteInput_->setObjectName(QStringLiteral("audio-effects-site-input"));
  siteInput_->setPlaceholderText(I18n::text(QStringLiteral("audio.site_add_placeholder")));
  siteInput_->setAccessibleName(I18n::text(QStringLiteral("audio.site_add_placeholder")));
  siteInput_->setMaxLength(2048);
  auto *add = new QPushButton(I18n::text(QStringLiteral("audio.site_add")), controls);
  add->setObjectName(QStringLiteral("audio-effects-site-add"));
  add->setProperty("siteButton", true);
  grid->addWidget(siteInput_, row, 0, 1, 3);
  grid->addWidget(add, row++, 3);
  siteError_ = label({}, controls, QStringLiteral("audio-effects-site-error"));
  siteError_->setWordWrap(true);
  grid->addWidget(siteError_, row++, 0, 1, 4);
  auto *note = label(I18n::text(QStringLiteral("audio.site_add_note")), controls,
                     QStringLiteral("audio-effects-siteprofiles-label"));
  note->setWordWrap(true);
  grid->addWidget(note, row++, 0, 1, 4);
  const auto addSite = [this] {
    if (!controller_) return;
    const QString text = siteInput_->text();
    if (controller_->addCustomSite(text)) {
      siteError_->clear();
      siteInput_->clear();
      return;
    }
    const QString domain = dalinira::audio::audioDomainFromInput(text);
    const QString builtIn = dalinira::audio::audioSiteId(QUrl::fromUserInput(text.trimmed()));
    const QComboBox *row = siteProfileCombos_.value(builtIn);
    if (domain.isEmpty() && row)
      siteError_->setText(I18n::text(QStringLiteral("audio.site_add_builtin")).arg(row->accessibleName()));
    else if (domain.isEmpty())
      siteError_->setText(I18n::text(QStringLiteral("audio.site_add_invalid")));
    else if (controller_->customSites().contains(domain))
      siteError_->setText(I18n::text(QStringLiteral("audio.site_add_listed")));
    else
      siteError_->setText(I18n::text(QStringLiteral("audio.site_add_full")));
  };
  connect(add, &QPushButton::clicked, this, addSite);
  connect(siteInput_, &QLineEdit::returnPressed, this, addSite);
  auto *reset = new QPushButton(I18n::text(QStringLiteral("audio.site_profiles_reset")), controls);
  reset->setObjectName(QStringLiteral("audio-effects-reset"));
  grid->addWidget(reset, row, 0, 1, 4, Qt::AlignLeft);
  grid->setRowStretch(row + 1, 1);
  grid->setColumnStretch(4, 1);
  refreshSiteIcons();
  layout->addWidget(controls, 1);
  scroll->setWidget(content);
  pages_->addWidget(scroll);

  connect(reset, &QPushButton::clicked, this, [this] {
    if (controller_) controller_->resetSiteProfiles();
  });
}

void AudioEffectsPage::updateFromController() {
  if (!controller_) return;
  const WebAudioEffectsController::Status status = controller_->status();
  const QSignalBlocker toggleBlock(globalToggle_);
  const QSignalBlocker dialBlock(preampDial_);
  globalToggle_->setChecked(controller_->enabled());
  globalStateLabel_->setText(controller_->enabled()
      ? I18n::text(QStringLiteral("audio.effects_on"))
      : I18n::text(QStringLiteral("audio.effects_off")));
  for (auto toggle = moduleToggles_.cbegin(); toggle != moduleToggles_.cend(); ++toggle) {
    if (!toggle.value()) continue;
    const QSignalBlocker moduleBlock(toggle.value());
    toggle.value()->setChecked(controller_->moduleEnabled(toggle.key()));
  }
  const QString activePreset = controller_->parametricPreset();
  const QStringList presetIds = WebAudioEffectsController::parametricPresetIds();
  for (int index = 0; index < 6 && index < presetIds.size(); ++index)
    if (parametricPresets_[index]) parametricPresets_[index]->setChecked(presetIds[index] == activePreset);
  for (int band = 0; band < 6 && parametricTypes_[band]; ++band) {
    const auto value = controller_->parametricBand(band);
    const QSignalBlocker typeBlock(parametricTypes_[band]);
    parametricTypes_[band]->setCurrentIndex(value.type);
    const int positions[] = {qRound(1000.0 * std::log(value.freqHz / 20.0) / std::log(1000.0)),
                             qRound(value.gainDb * 10.0), qRound(value.q * 100.0)};
    const QString texts[] = {QStringLiteral("%1 Hz").arg(value.freqHz, 0, 'f', 0),
                             QStringLiteral("%1 dB").arg(value.gainDb, 0, 'f', 1), compactDecimal(value.q, 2)};
    // Shelves ignore Q; pass, notch and band pass ignore gain.
    const bool used[] = {true, value.type <= 2, value.type != 1 && value.type != 2};
    for (int parameter = 0; parameter < 3; ++parameter) {
      QDial *dial = parametricDials_[band * 3 + parameter];
      const QSignalBlocker block(dial);
      dial->setValue(positions[parameter]);
      dial->setEnabled(used[parameter]);
      if (auto *effectDial = dynamic_cast<EffectDial *>(dial)) effectDial->refreshColor();
      parametricValues_[band * 3 + parameter]->setText(texts[parameter]);
    }
  }
  preampDial_->setValue(qRound(controller_->preampDb() * 10.0));
  preampValue_->setText(QStringLiteral("%1 dB").arg(controller_->preampDb(), 0, 'f', 1));
  const QVector<double> bands = controller_->equalizerBands();
  for (int index = 0; index < equalizerSliders_.size() && index < bands.size(); ++index) {
    const QSignalBlocker sliderBlock(equalizerSliders_[index]);
    equalizerSliders_[index]->setValue(qRound(bands[index] * 10.0));
    equalizerValues_[index]->setText(QStringLiteral("%1 dB").arg(bands[index], 0, 'f', 1));
  }
  const struct { QDial *dial; QLabel *value; double db; } tones[] = {
      {bassDial_, bassValue_, controller_->bassDb()}, {midDial_, midValue_, controller_->midDb()}, {trebleDial_, trebleValue_, controller_->trebleDb()}
  };
  for (const auto &tone : tones) {
    if (!tone.dial || !tone.value) continue;
    const QSignalBlocker toneBlock(tone.dial);
    tone.dial->setValue(qRound(tone.db * 10.0));
    if (auto *effectDial = dynamic_cast<EffectDial *>(tone.dial)) effectDial->refreshColor();
    tone.value->setText(QStringLiteral("%1 dB").arg(tone.db, 0, 'f', 1));
  }
  if (stereoExpanderDial_ && stereoExpanderValue_) {
    const QSignalBlocker stereoBlock(stereoExpanderDial_);
    stereoExpanderDial_->setValue(qRound(controller_->stereoExpanderPercent()));
    if (auto *effectDial = dynamic_cast<EffectDial *>(stereoExpanderDial_)) effectDial->refreshColor();
    stereoExpanderValue_->setText(QStringLiteral("%1 %").arg(controller_->stereoExpanderPercent(), 0, 'f', 0));
  }
  if (acousticSpaceSelect_) {
    const QSignalBlocker acousticBlock(acousticSpaceSelect_);
    const int index = acousticSpaceSelect_->findData(controller_->acousticSpace());
    acousticSpaceSelect_->setCurrentIndex(index >= 0 ? index : 0);
  }
  if (balanceSlider_ && balanceValue_) {
    const QSignalBlocker balanceBlock(balanceSlider_);
    balanceSlider_->setValue(qRound(controller_->balance()));
    const double balance = controller_->balance();
    balanceValue_->setText(qFuzzyIsNull(balance) ? I18n::text(QStringLiteral("audio.balance_center"))
                                                : (balance < 0 ? I18n::text(QStringLiteral("audio.balance_left")).arg(qRound(balance))
                                                               : I18n::text(QStringLiteral("audio.balance_right")).arg(qRound(balance))));
  }
  const struct { QDial *dial; QLabel *value; double scaledValue; int scale; QString text; } reverbs[] = {
      {reverbRoomSizeDial_, reverbRoomSizeValue_, controller_->reverbRoomSizeMs(), 10,
       QStringLiteral("%1 ms").arg(controller_->reverbRoomSizeMs(), 0, 'f', 1)},
      {reverbDampingDial_, reverbDampingValue_, controller_->reverbDamping(), 1000,
       compactDecimal(controller_->reverbDamping())},
      {reverbWetDryDial_, reverbWetDryValue_, controller_->reverbWetDryDb(), 10,
       QStringLiteral("%1 dB").arg(controller_->reverbWetDryDb(), 0, 'f', 1)},
      {reverbHfRatioDial_, reverbHfRatioValue_, controller_->reverbHfRatio(), 1000,
       compactDecimal(controller_->reverbHfRatio())},
      {reverbInputGainDial_, reverbInputGainValue_, controller_->reverbInputGainDb(), 10,
       QStringLiteral("%1 dB").arg(controller_->reverbInputGainDb(), 0, 'f', 1)},
  };
  for (const auto &reverb : reverbs) {
    if (!reverb.dial || !reverb.value) continue;
    const QSignalBlocker dialBlock(reverb.dial);
    reverb.dial->setValue(qRound(reverb.scaledValue * reverb.scale));
    if (auto *effectDial = dynamic_cast<EffectDial *>(reverb.dial)) effectDial->refreshColor();
    reverb.value->setText(reverb.text);
  }
  const QString selectedReverbPreset = controller_->reverbPreset();
  for (QPushButton *button : findChildren<QPushButton *>(QStringLiteral("audio-effects-reverb-preset"))) {
    const bool active = button->property("presetId").toString() == selectedReverbPreset;
    if (button->property("active").toBool() == active) continue;
    button->setProperty("active", active);
    button->style()->unpolish(button);
    button->style()->polish(button);
    button->update();
  }
  const struct { QDial *dial; QLabel *value; double scaledValue; int scale; QString text; } compressors[] = {
      {compressorThresholdDial_, compressorThresholdValue_, controller_->compressorThresholdDb(), 10,
       QStringLiteral("%1 dB").arg(controller_->compressorThresholdDb(), 0, 'f', 1)},
      {compressorRatioDial_, compressorRatioValue_, controller_->compressorRatio(), 10,
       QStringLiteral("%1 :1").arg(controller_->compressorRatio(), 0, 'f', 1)},
      {compressorAttackDial_, compressorAttackValue_, controller_->compressorAttackMs(), 10,
       QStringLiteral("%1 ms").arg(controller_->compressorAttackMs(), 0, 'f', 1)},
      {compressorReleaseDial_, compressorReleaseValue_, controller_->compressorReleaseMs(), 10,
       QStringLiteral("%1 ms").arg(controller_->compressorReleaseMs(), 0, 'f', 1)},
      {compressorMakeupDial_, compressorMakeupValue_, controller_->compressorMakeupDb(), 10,
       QStringLiteral("%1 dB").arg(controller_->compressorMakeupDb(), 0, 'f', 1)},
      {compressorKneeDial_, compressorKneeValue_, controller_->compressorKneeDb(), 10,
       QStringLiteral("%1 dB").arg(controller_->compressorKneeDb(), 0, 'f', 1)},
  };
  for (const auto &compressor : compressors) {
    if (!compressor.dial || !compressor.value) continue;
    const QSignalBlocker dialBlock(compressor.dial);
    compressor.dial->setValue(qRound(compressor.scaledValue * compressor.scale));
    if (auto *effectDial = dynamic_cast<EffectDial *>(compressor.dial)) effectDial->refreshColor();
    compressor.value->setText(compressor.text);
  }
  const QString selectedCompressorPreset = controller_->compressorPreset();
  for (QPushButton *button : findChildren<QPushButton *>(QStringLiteral("audio-effects-compressor-preset"))) {
    const bool active = button->property("presetId").toString() == selectedCompressorPreset;
    if (button->property("active").toBool() == active) continue;
    button->setProperty("active", active);
    button->style()->unpolish(button);
    button->style()->polish(button);
    button->update();
  }
  const struct { QDial *dial; QLabel *value; double scaledValue; int scale; QString text; } limiters[] = {
      {limiterCeilingDial_, limiterCeilingValue_, controller_->limiterCeilingDb(), 10,
       QStringLiteral("%1 dB").arg(controller_->limiterCeilingDb(), 0, 'f', 1)},
      {limiterReleaseDial_, limiterReleaseValue_, controller_->limiterReleaseMs(), 1,
       QStringLiteral("%1 ms").arg(controller_->limiterReleaseMs(), 0, 'f', 1)},
      {limiterLookaheadDial_, limiterLookaheadValue_, controller_->limiterLookaheadMs(), 1,
       QStringLiteral("%1 ms").arg(controller_->limiterLookaheadMs(), 0, 'f', 1)},
      {limiterGainDial_, limiterGainValue_, controller_->limiterGainDb(), 1,
       QStringLiteral("%1 dB").arg(controller_->limiterGainDb(), 0, 'f', 1)},
  };
  for (const auto &limiter : limiters) {
    if (!limiter.dial || !limiter.value) continue;
    const QSignalBlocker dialBlock(limiter.dial);
    limiter.dial->setValue(qRound(limiter.scaledValue * limiter.scale));
    if (auto *effectDial = dynamic_cast<EffectDial *>(limiter.dial)) effectDial->refreshColor();
    limiter.value->setText(limiter.text);
  }
  const QString selectedLimiterPreset = controller_->limiterPreset();
  for (QPushButton *button : findChildren<QPushButton *>(QStringLiteral("audio-effects-limiter-preset"))) {
    const bool active = button->property("presetId").toString() == selectedLimiterPreset;
    if (button->property("active").toBool() == active) continue;
    button->setProperty("active", active);
    button->style()->unpolish(button);
    button->style()->polish(button);
    button->update();
  }
  const struct { QDial *dial; QLabel *value; double scaledValue; int scale; QString text; } bassEnhancers[] = {
      {bassEnhancerFrequencyDial_, bassEnhancerFrequencyValue_, controller_->bassEnhancerFrequencyHz(), 10,
       QStringLiteral("%1 Hz").arg(controller_->bassEnhancerFrequencyHz(), 0, 'f', 1)},
      {bassEnhancerGainDial_, bassEnhancerGainValue_, controller_->bassEnhancerGainDb(), 10,
       QStringLiteral("%1 dB").arg(controller_->bassEnhancerGainDb(), 0, 'f', 1)},
      {bassEnhancerHarmonicsDial_, bassEnhancerHarmonicsValue_, controller_->bassEnhancerHarmonicsPercent(), 10,
       QStringLiteral("%1 %").arg(controller_->bassEnhancerHarmonicsPercent(), 0, 'f', 1)},
      {bassEnhancerWidthDial_, bassEnhancerWidthValue_, controller_->bassEnhancerWidth(), 10,
       QString::number(controller_->bassEnhancerWidth(), 'f', 1)},
      {bassEnhancerMixDial_, bassEnhancerMixValue_, controller_->bassEnhancerMixPercent(), 10,
       QStringLiteral("%1 %").arg(controller_->bassEnhancerMixPercent(), 0, 'f', 1)},
  };
  for (const auto &bassEnhancer : bassEnhancers) {
    if (!bassEnhancer.dial || !bassEnhancer.value) continue;
    const QSignalBlocker dialBlock(bassEnhancer.dial);
    bassEnhancer.dial->setValue(qRound(bassEnhancer.scaledValue * bassEnhancer.scale));
    if (auto *effectDial = dynamic_cast<EffectDial *>(bassEnhancer.dial)) effectDial->refreshColor();
    bassEnhancer.value->setText(bassEnhancer.text);
  }
  if (auto *deep = findChild<QPushButton *>(QStringLiteral("audio-effects-bass-enhancer-deep"))) {
    const bool active = controller_->bassEnhancerDeep();
    if (deep->property("active").toBool() != active) {
      deep->setProperty("active", active);
      deep->style()->unpolish(deep);
      deep->style()->polish(deep);
      deep->update();
    }
  }
  const struct { int position; QString text; } crossfeedState[] = {
      {qRound(controller_->crossfeedLevelPercent()),
       QStringLiteral("%1%").arg(controller_->crossfeedLevelPercent(), 0, 'f', 0)},
      {qRound(controller_->crossfeedDelayMs() * 10.0),
       QStringLiteral("%1 ms").arg(controller_->crossfeedDelayMs(), 0, 'f', 1)},
      {qRound(controller_->crossfeedCutoffHz()),
       QStringLiteral("%1 Hz").arg(controller_->crossfeedCutoffHz(), 0, 'f', 0)},
  };
  for (int index = 0; index < 3; ++index) {
    if (!crossfeedDials_[index] || !crossfeedValues_[index]) continue;
    const QSignalBlocker block(crossfeedDials_[index]);
    crossfeedDials_[index]->setValue(crossfeedState[index].position);
    if (auto *effectDial = dynamic_cast<EffectDial *>(crossfeedDials_[index])) effectDial->refreshColor();
    crossfeedValues_[index]->setText(crossfeedState[index].text);
  }
  if (crossfeedSpatialNote_) crossfeedSpatialNote_->setVisible(controller_->spatialAudioEnabled());
  const QString spatialMode = controller_->spatialAudioMode();
  for (int index = 0; index < 3; ++index) {
    QPushButton *button = spatialModeButtons_[index];
    if (!button) continue;
    const QSignalBlocker block(button);
    const bool active = button->property("spatialMode").toString() == spatialMode;
    button->setChecked(active);
    if (active && spatialModePages_) spatialModePages_->setCurrentIndex(index);
  }
  for (const SpatialDial &spatial : spatialDials_) {
    if (!spatial.dial || !spatial.value) continue;
    double setting = 0.0;
    QString text;
    if (spatial.param == QLatin1String("angle")) {
      setting = controller_->spatialAudioAngleDeg();
      text = QStringLiteral("%1°").arg(setting, 0, 'f', 0);
    } else if (spatial.param == QLatin1String("speed")) {
      setting = controller_->spatialAudioRotationHz() * 100.0;
      text = QStringLiteral("%1 Hz").arg(controller_->spatialAudioRotationHz(), 0, 'f', 2);
    } else {
      setting = spatial.param == QLatin1String("headphoneRoom") ? controller_->spatialAudioHeadphoneRoomPercent()
              : spatial.param == QLatin1String("rotateRoom")    ? controller_->spatialAudioRotateRoomPercent()
              : spatial.param == QLatin1String("width")         ? controller_->spatialAudioWidthPercent()
                                                                 : controller_->spatialAudioMixPercent();
      text = QStringLiteral("%1%").arg(setting, 0, 'f', 0);
    }
    const QSignalBlocker block(spatial.dial);
    spatial.dial->setValue(qRound(setting));
    if (auto *effectDial = dynamic_cast<EffectDial *>(spatial.dial)) effectDial->refreshColor();
    spatial.value->setText(text);
  }
  const struct { int position; QString text; } levellingState[] = {
      {qRound(controller_->levellingTargetDb()),
       QStringLiteral("%1 dB").arg(controller_->levellingTargetDb(), 0, 'f', 0)},
      {qRound(controller_->levellingMaxGainDb()),
       QStringLiteral("+%1 dB").arg(controller_->levellingMaxGainDb(), 0, 'f', 0)},
  };
  for (int index = 0; index < 2; ++index) {
    if (!levellingDials_[index] || !levellingValues_[index]) continue;
    const QSignalBlocker block(levellingDials_[index]);
    levellingDials_[index]->setValue(levellingState[index].position);
    if (auto *effectDial = dynamic_cast<EffectDial *>(levellingDials_[index])) effectDial->refreshColor();
    levellingValues_[index]->setText(levellingState[index].text);
  }
  if (nightDial_ && nightValue_) {
    const QSignalBlocker block(nightDial_);
    nightDial_->setValue(qRound(controller_->nightStrengthPercent()));
    if (auto *effectDial = dynamic_cast<EffectDial *>(nightDial_)) effectDial->refreshColor();
    nightValue_->setText(QStringLiteral("%1%").arg(controller_->nightStrengthPercent(), 0, 'f', 0));
  }
  if (loudnessDial_ && loudnessValue_) {
    const QSignalBlocker block(loudnessDial_);
    loudnessDial_->setValue(qRound(controller_->loudnessStrengthPercent()));
    if (auto *effectDial = dynamic_cast<EffectDial *>(loudnessDial_)) effectDial->refreshColor();
    loudnessValue_->setText(QStringLiteral("%1%").arg(controller_->loudnessStrengthPercent(), 0, 'f', 0));
  }
  if (dialogueDial_ && dialogueValue_) {
    const QSignalBlocker block(dialogueDial_);
    dialogueDial_->setValue(qRound(controller_->dialogueStrengthPercent()));
    if (auto *effectDial = dynamic_cast<EffectDial *>(dialogueDial_)) effectDial->refreshColor();
    dialogueValue_->setText(QStringLiteral("%1%").arg(controller_->dialogueStrengthPercent(), 0, 'f', 0));
  }
  if (siteWhitelistToggle_) {
    const QSignalBlocker block(siteWhitelistToggle_);
    siteWhitelistToggle_->setChecked(controller_->siteWhitelistMode());
  }
  if (controller_->customSites() != shownCustomSites_) rebuildCustomSiteRows();
  for (auto combo = siteProfileCombos_.cbegin(); combo != siteProfileCombos_.cend(); ++combo) {
    const QSignalBlocker block(combo.value());
    combo.value()->setCurrentIndex(combo.value()->findData(controller_->siteProfile(combo.key())));
  }
  const struct { int position; QString text; } exciterState[] = {
      {qRound(controller_->exciterAmountPercent()),
       QStringLiteral("%1%").arg(controller_->exciterAmountPercent(), 0, 'f', 0)},
      {qRound(controller_->exciterFrequencyHz()),
       QStringLiteral("%1 Hz").arg(controller_->exciterFrequencyHz(), 0, 'f', 0)},
      {qRound(controller_->exciterMixPercent()),
       QStringLiteral("%1%").arg(controller_->exciterMixPercent(), 0, 'f', 0)},
  };
  for (int index = 0; index < 3; ++index) {
    if (!exciterDials_[index] || !exciterValues_[index]) continue;
    const QSignalBlocker block(exciterDials_[index]);
    exciterDials_[index]->setValue(exciterState[index].position);
    if (auto *effectDial = dynamic_cast<EffectDial *>(exciterDials_[index])) effectDial->refreshColor();
    exciterValues_[index]->setText(exciterState[index].text);
  }
  if (autoGainTargetDial_ && autoGainTargetValue_) {
    const QSignalBlocker block(autoGainTargetDial_);
    autoGainTargetDial_->setValue(qRound(controller_->autoGainTargetDbfs() * 10.0));
    if (auto *effectDial = dynamic_cast<EffectDial *>(autoGainTargetDial_)) effectDial->refreshColor();
    autoGainTargetValue_->setText(QStringLiteral("%1 dBFS").arg(controller_->autoGainTargetDbfs(), 0, 'f', 1));
  }
  if (autoGainMaxGainDial_ && autoGainMaxGainValue_) {
    const QSignalBlocker block(autoGainMaxGainDial_);
    autoGainMaxGainDial_->setValue(qRound(controller_->autoGainMaxGainDb() * 10.0));
    if (auto *effectDial = dynamic_cast<EffectDial *>(autoGainMaxGainDial_)) effectDial->refreshColor();
    autoGainMaxGainValue_->setText(QStringLiteral("%1 dB").arg(controller_->autoGainMaxGainDb(), 0, 'f', 1));
  }
  const QString selectedAutoGainPreset = controller_->autoGainPreset();
  for (QPushButton *button : findChildren<QPushButton *>(QStringLiteral("audio-effects-auto-gain-preset"))) {
    const bool active = button->property("presetId").toString() == selectedAutoGainPreset;
    if (button->property("active").toBool() == active) continue;
    button->setProperty("active", active);
    button->style()->unpolish(button);
    button->style()->polish(button);
    button->update();
  }
  if (autoGainToggle_) {
    const bool hardAutoGainFailure = status.hardFailure;
    autoGainToggle_->setEnabled(!hardAutoGainFailure);
    autoGainToggle_->setText(hardAutoGainFailure ? I18n::text(QStringLiteral("common.unavailable")) : I18n::text(QStringLiteral("common.enable")));
    autoGainToggle_->setToolTip(hardAutoGainFailure ? localizedDetail(status) : QString());
  }
  QString rate;
  if (!status.sampleRates.isEmpty()) {
    QStringList labels;
    for (const int sampleRate : status.sampleRates) labels.push_back(QStringLiteral("%1 kHz").arg(sampleRate / 1000.0, 0, 'f', 1));
    rate = labels.join(QStringLiteral(", "));
  }
  statusLabel_->setText(status.engineAvailable
      ? I18n::text(QStringLiteral("audio.web_dsp_status")).arg(status.enabled ? I18n::text(QStringLiteral("common.on")) : I18n::text(QStringLiteral("audio.bypass")))
            .arg(status.attachedMediaCount).arg(rate.isEmpty() ? QString() : QStringLiteral(" • %1").arg(rate))
      : I18n::text(QStringLiteral("audio.web_dsp_preparing")));
  if (auto *detail = findChild<QLabel *>(QStringLiteral("audio-effects-output-detail"))) {
    detail->setText(localizedDetail(status) + (rate.isEmpty() ? QString() : I18n::text(QStringLiteral("audio.sample_rate_suffix")).arg(rate)));
  }
  updateCompressorMeterPolling();
  updateLimiterMeterPolling();
  updateAutoGainStatusPolling();
}
