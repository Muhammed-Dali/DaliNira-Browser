#pragma once

#include <QObject>
#include <QString>

#include <functional>

class QTimer;

namespace dalinira::audio {

class PipeWireMicrophoneBridge;

// Meeting microphone A2: owns the "Gürültü bastırma" setting (off by default)
// and the virtual microphone's lifetime.
//
// - On: the bridge runs and denoises; new microphone requests get the
//   virtual source.
// - Off while a site records: the bridge passes the microphone through
//   unprocessed until the recording ends, so the call never loses its
//   microphone; then it stops.
// - Off while idle: the bridge stops at once; new requests get the real
//   microphone (A1).
// A bridge that cannot start leaves the setting as chosen and sites on the
// real microphone.
class MicrophoneEffectsController final : public QObject {
  Q_OBJECT

 public:
  static constexpr const char *kSettingKey = "audioEffects/microphone/noiseSuppression";

  // `bridge` may be null (no PipeWire): the setting still works, without effect.
  explicit MicrophoneEffectsController(PipeWireMicrophoneBridge *bridge, QObject *parent = nullptr,
                                       bool persistenceEnabled = true);

  bool noiseSuppression() const { return noiseSuppression_; }
  void setNoiseSuppression(bool enabled);
  // The bridge is running (the virtual microphone exists).
  bool microphoneActive() const;

  // "Dene" (docs/plans/2026-12-14-microphone-meter-design.md): opens the
  // real microphone for kTrialMs so the page's meters move. With the switch
  // off the bridge runs only for the trial. startTrial() while one runs
  // stops it.
  static constexpr int kTrialMs = 10000;
  void startTrial();
  void stopTrial();
  bool trialActive() const;
  int trialRemainingMs() const;
  PipeWireMicrophoneBridge *bridge() const { return bridge_; }
#ifdef DALINIRA_PIPEWIRE_TEST_HOOKS
  void fireTrialTimeoutForTest();
#endif

 signals:
  void noiseSuppressionChanged(bool enabled);
  void trialChanged(bool active);

 private:
  void applyNoiseSuppression(bool enabled);
  void apply();
  QTimer *trialTimer_ = nullptr;

  PipeWireMicrophoneBridge *bridge_ = nullptr;
  bool persistenceEnabled_ = true;
  bool noiseSuppression_ = false;        // in effect now
  bool storedNoiseSuppression_ = false;  // the user's setting (simple mode leaves it alone)
};

}  // namespace dalinira::audio
