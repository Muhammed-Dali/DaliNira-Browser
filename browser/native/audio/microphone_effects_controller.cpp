#include "microphone_effects_controller.h"

#include "pipewire_microphone_bridge.h"
#include "core/simple_mode.h"

#include <QDebug>
#include <QSettings>
#include <QTimer>

namespace dalinira::audio {

MicrophoneEffectsController::MicrophoneEffectsController(PipeWireMicrophoneBridge *bridge, QObject *parent,
                                                         bool persistenceEnabled)
    : QObject(parent), bridge_(bridge), persistenceEnabled_(persistenceEnabled) {
  if (persistenceEnabled_) storedNoiseSuppression_ = QSettings().value(QLatin1String(kSettingKey), false).toBool();
  const auto inEffect = [this] {
    return core::SimpleMode::effective(QStringLiteral("mic_noise"), storedNoiseSuppression_);
  };
  noiseSuppression_ = inEffect();
  core::SimpleMode::watch(this, {}, [this, inEffect] { applyNoiseSuppression(inEffect()); });
  trialTimer_ = new QTimer(this);
  trialTimer_->setSingleShot(true);
  // Precise: a coarse 10 s timer may run up to 5% long, and the countdown
  // would start at "Dene (11)".
  trialTimer_->setTimerType(Qt::PreciseTimer);
  connect(trialTimer_, &QTimer::timeout, this, &MicrophoneEffectsController::stopTrial);
  if (bridge_) {
    // A call that kept its microphone through a switch-off ends: now the
    // virtual microphone goes away (unless a trial still uses it).
    connect(bridge_, &PipeWireMicrophoneBridge::capturingChanged, this, [this](bool capturing) {
      if (!capturing && !noiseSuppression_ && !bridge_->trialActive() && bridge_->isActive()) bridge_->stop();
    });
    // A trial ended (timeout, second press, page hidden or quit): with the
    // switch off and no site recording, the bridge goes away again.
    connect(bridge_, &PipeWireMicrophoneBridge::trialChanged, this, [this](bool on) {
      if (!on) {
        trialTimer_->stop();
        apply();
      }
      emit trialChanged(on);
    });
  }
  apply();
}

void MicrophoneEffectsController::setNoiseSuppression(bool enabled) {
  if (enabled == noiseSuppression_) return;
  if (!persistenceEnabled_ || !core::SimpleMode::capture(QStringLiteral("mic_noise"), enabled)) {
    storedNoiseSuppression_ = enabled;
    if (persistenceEnabled_) QSettings().setValue(QLatin1String(kSettingKey), enabled);
  }
  applyNoiseSuppression(enabled);
}

void MicrophoneEffectsController::applyNoiseSuppression(bool enabled) {
  if (enabled == noiseSuppression_) return;
  noiseSuppression_ = enabled;
  apply();
  emit noiseSuppressionChanged(enabled);
}

bool MicrophoneEffectsController::microphoneActive() const { return bridge_ && bridge_->isActive(); }

void MicrophoneEffectsController::startTrial() {
  if (!bridge_) return;
  if (bridge_->trialActive()) {
    stopTrial();
    return;
  }
  if (!bridge_->isActive() && (bridge_->isReconnecting() || !bridge_->start())) {
    qInfo().noquote() << "[DaliNira Microphone] trial unavailable:" << bridge_->lastError();
    return;
  }
  bridge_->setTrial(true);
  if (bridge_->trialActive()) trialTimer_->start(kTrialMs);
  else apply();  // the bridge started only for a trial that did not open
}

void MicrophoneEffectsController::stopTrial() {
  if (bridge_ && bridge_->trialActive()) bridge_->setTrial(false);
}

bool MicrophoneEffectsController::trialActive() const { return bridge_ && bridge_->trialActive(); }

int MicrophoneEffectsController::trialRemainingMs() const {
  return trialActive() && trialTimer_->isActive() ? trialTimer_->remainingTime() : 0;
}

#ifdef DALINIRA_PIPEWIRE_TEST_HOOKS
void MicrophoneEffectsController::fireTrialTimeoutForTest() {
  if (!trialTimer_->isActive()) return;
  trialTimer_->stop();
  stopTrial();
}
#endif

void MicrophoneEffectsController::apply() {
  if (!bridge_) return;
  bridge_->setProcessingEnabled(noiseSuppression_);
  if (noiseSuppression_) {
    if (!bridge_->isActive() && !bridge_->isReconnecting() && !bridge_->start())
      qInfo().noquote() << "[DaliNira Microphone] noise suppression unavailable; sites get the real microphone:"
                        << bridge_->lastError();
  } else if (bridge_->isActive() && !bridge_->isCapturing() && !bridge_->trialActive()) {
    bridge_->stop();
  }
}

}  // namespace dalinira::audio
