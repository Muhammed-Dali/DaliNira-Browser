// Meeting microphone A2 (docs/plans/2026-12-14-meeting-microphone-a2-design.md):
// the virtual microphone bridge's lifetime rules and the noise-suppression
// setting, without a PipeWire daemon. Each case names the break it catches.
#include "microphone_effects_controller.h"
#include "microphone_meter.h"
#include "pipewire_microphone_bridge.h"
#include "pipewire_stream_recovery.h"

#include <QCoreApplication>
#include <QSettings>

#include <cmath>
#include <cstdio>
#include <vector>

using dalinira::audio::MicrophoneEffectsController;
using dalinira::audio::PipeWireMicrophoneBridge;

namespace {
int failures = 0;

void check(bool ok, const char *name) {
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL %s\n", name);
  }
}

QByteArray property(const QList<QPair<QByteArray, QByteArray>> &props, const char *key) {
  for (const auto &entry : props)
    if (entry.first == key) return entry.second;
  return QByteArray("<missing>");
}

// A bridge whose daemon side is replaced: start() succeeds or fails on
// demand, and opening the capture stream is only recorded.
struct FakeBridge {
  PipeWireMicrophoneBridge bridge;
  bool startOk = true;
  int starts = 0;
  int captureOpens = 0;
  int captureCloses = 0;
  FakeBridge() {
    bridge.setStarterForTest([this] {
      ++starts;
      if (startOk) bridge.setActiveForTest(true);
      return startOk;
    });
    bridge.setCaptureOpenerForTest([this](bool open) {
      (open ? captureOpens : captureCloses) += 1;
      return true;
    });
  }
};
}  // namespace

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  QCoreApplication::setOrganizationName(QStringLiteral("DaliNiraMicrophoneTest"));
  QCoreApplication::setApplicationName(QStringLiteral("microphone-effects-test"));
  QSettings().clear();

  // The virtual source is private: never the default, never restored, and
  // named so the Gecko host can pick it.
  {
    const auto source = PipeWireMicrophoneBridge::nodeProperties(true, "dalinira-microphone-1", "g");
    check(property(source, "media.class") == "Audio/Source", "source is an Audio/Source");
    check(property(source, "node.description") == "DaliNira Mikrofon", "source description");
    check(property(source, "node.name") == "dalinira-microphone-1", "source node name");
    check(property(source, "node.virtual") == "true", "source is virtual");
    check(property(source, "priority.session") == "0", "source never becomes the default");
    check(property(source, "priority.driver") == "0", "source never drives the graph");
    check(property(source, "audio.channels") == "1", "source is mono");
    check(property(source, "state.restore-props") == "false", "source volume is not restored");
    const auto capture = PipeWireMicrophoneBridge::nodeProperties(false, "dalinira-microphone-in-1", "g");
    check(property(capture, "media.class") == "Stream/Input/Audio", "capture is an input stream");
    check(property(capture, "media.category") == "Capture", "capture category");
    check(property(capture, "node.group") == "g", "capture shares the source's group");
    check(property(capture, "state.restore-props") == "false", "capture volume is not restored");
  }

  // The real microphone is opened only while a site reads the virtual one,
  // and closed 3 s after it stops; a restart within those 3 s keeps it open.
  {
    FakeBridge fake;
    check(fake.bridge.start(), "test bridge starts");
    check(!fake.bridge.captureOpenForTest(), "no capture stream before a site reads");
    fake.bridge.simulateSourceStreamingForTest(true);
    check(fake.bridge.captureOpenForTest() && fake.captureOpens == 1, "a reading site opens the microphone");
    check(fake.bridge.isCapturing(), "the bridge reports capturing");
    fake.bridge.simulateSourceStreamingForTest(false);
    check(fake.bridge.captureOpenForTest(), "the microphone stays open just after the site stops");
    check(fake.bridge.idleTimerPendingForTest(), "the 3 s idle timer runs");
    check(!fake.bridge.isCapturing(), "the bridge reports not capturing");
    fake.bridge.simulateSourceStreamingForTest(true);
    check(!fake.bridge.idleTimerPendingForTest() && fake.captureOpens == 1,
          "a restart within 3 s keeps the same capture stream");
    fake.bridge.simulateSourceStreamingForTest(false);
    fake.bridge.fireIdleTimerForTest();
    check(!fake.bridge.captureOpenForTest() && fake.captureCloses == 1, "3 s after the site stops, the microphone closes");
    check(PipeWireMicrophoneBridge::kCaptureIdleMs == 3000, "idle delay is 3 s");
  }

  // A lost PipeWire connection rebuilds the bridge on the output bridge's schedule.
  {
    FakeBridge fake;
    fake.bridge.start();
    fake.startOk = false;
    fake.bridge.simulateCoreLostForTest();
    QCoreApplication::processEvents();
    check(fake.bridge.isReconnecting(), "a lost connection starts reconnecting");
    check(fake.bridge.pendingRetryDelayMsForTest() == dalinira::audio::pipewire_recovery::reconnectDelayMs(0),
          "first retry follows the shared schedule");
    fake.bridge.fireRetryForTest();
    check(fake.bridge.pendingRetryDelayMsForTest() == dalinira::audio::pipewire_recovery::reconnectDelayMs(1),
          "a failed retry backs off");
    fake.startOk = true;
    fake.bridge.fireRetryForTest();
    check(!fake.bridge.isReconnecting() && fake.bridge.isActive(), "a successful retry ends reconnecting");
  }

  // The setting: off by default, persisted, and it drives the bridge.
  {
    FakeBridge fake;
    MicrophoneEffectsController controller(&fake.bridge);
    check(!controller.noiseSuppression(), "noise suppression is off by default");
    check(fake.starts == 0 && !controller.microphoneActive(), "off by default creates no virtual microphone");
    controller.setNoiseSuppression(true);
    check(fake.starts == 1 && controller.microphoneActive(), "on starts the virtual microphone");
    check(fake.bridge.processingEnabled(), "on denoises");
    check(QSettings().value(QLatin1String(MicrophoneEffectsController::kSettingKey)).toBool(), "on is saved");
    MicrophoneEffectsController reloaded(nullptr);
    check(reloaded.noiseSuppression(), "the saved value is read back");

    // Off during a call: bypass until the call stops, then the bridge stops.
    fake.bridge.simulateSourceStreamingForTest(true);
    controller.setNoiseSuppression(false);
    check(controller.microphoneActive(), "off during a call keeps the virtual microphone");
    check(!fake.bridge.processingEnabled(), "off during a call passes the microphone through");
    fake.bridge.simulateSourceStreamingForTest(false);
    check(!controller.microphoneActive(), "the bridge stops when the call ends");

    // On again (during nothing), then off while idle: stops at once.
    controller.setNoiseSuppression(true);
    check(controller.microphoneActive() && fake.bridge.processingEnabled(), "on again denoises");
    controller.setNoiseSuppression(false);
    check(!controller.microphoneActive(), "off while idle stops at once");
    check(!QSettings().value(QLatin1String(MicrophoneEffectsController::kSettingKey)).toBool(), "off is saved");
  }

  // A bridge that cannot start: the setting stays usable, no crash.
  {
    FakeBridge fake;
    fake.startOk = false;
    MicrophoneEffectsController controller(&fake.bridge, nullptr, false);
    controller.setNoiseSuppression(true);
    check(controller.noiseSuppression() && !controller.microphoneActive(), "a failed start keeps the setting on");
    MicrophoneEffectsController noBridge(nullptr, nullptr, false);
    noBridge.setNoiseSuppression(true);
    check(noBridge.noiseSuppression() && !noBridge.microphoneActive(), "no PipeWire: the setting still works");
  }

  QSettings().clear();
  // Meter levels (docs/plans/2026-12-14-microphone-meter-design.md): raw and
  // processed peaks, live only while the capture stream is open.
  {
    FakeBridge fake;
    fake.bridge.start();
    std::vector<float> in(480, 0.5f), out(480, 0.05f);
    fake.bridge.publishLevelsForTest(in.data(), out.data(), 480);
    auto closed = fake.bridge.levels();
    check(!closed.live && closed.inputDb == -60.0f && closed.outputDb == -60.0f, "levels: dead while the capture is closed");
    fake.bridge.simulateSourceStreamingForTest(true);
    fake.bridge.publishLevelsForTest(in.data(), out.data(), 480);
    auto live = fake.bridge.levels();
    check(live.live && std::fabs(live.inputDb + 6.02f) < 0.1f && std::fabs(live.outputDb + 26.02f) < 0.1f,
          "levels: raw -6 dB and processed -26 dB while live");
  }

  // "Dene": a trial opens the capture without a site and survives the idle
  // close; ending it closes the capture.
  {
    FakeBridge fake;
    fake.bridge.start();
    int changes = 0;
    bool lastTrial = false;
    QObject::connect(&fake.bridge, &PipeWireMicrophoneBridge::trialChanged, [&](bool on) {
      ++changes;
      lastTrial = on;
    });
    fake.bridge.setTrial(true);
    check(fake.bridge.trialActive() && fake.bridge.captureOpenForTest() && fake.captureOpens == 1 && changes == 1 && lastTrial,
          "trial: opens the capture without a site");
    fake.bridge.setTrial(true);
    check(changes == 1 && fake.captureOpens == 1, "trial: a second start changes nothing");
    fake.bridge.simulateSourceStreamingForTest(true);
    fake.bridge.simulateSourceStreamingForTest(false);
    fake.bridge.fireIdleTimerForTest();
    check(fake.bridge.captureOpenForTest(), "trial: the idle close does not apply during a trial");
    fake.bridge.setTrial(false);
    check(!fake.bridge.trialActive() && !fake.bridge.captureOpenForTest() && changes == 2 && !lastTrial,
          "trial: ending it closes the capture");
  }

  // A trial during a site recording: no second stream, and ending the trial
  // leaves the site's capture open.
  {
    FakeBridge fake;
    fake.bridge.start();
    fake.bridge.simulateSourceStreamingForTest(true);
    fake.bridge.setTrial(true);
    check(fake.captureOpens == 1, "trial: no second capture during a recording");
    fake.bridge.setTrial(false);
    check(fake.bridge.captureOpenForTest() && fake.captureCloses == 0, "trial: ending it keeps the site's capture");
  }

  // Quit during a trial ends it.
  {
    FakeBridge fake;
    fake.bridge.start();
    bool lastTrial = true;
    QObject::connect(&fake.bridge, &PipeWireMicrophoneBridge::trialChanged, [&](bool on) { lastTrial = on; });
    fake.bridge.setTrial(true);
    fake.bridge.shutdown();
    check(!fake.bridge.trialActive() && !lastTrial, "trial: shutdown ends it");
  }

  // The device line: the system's default input, never DaliNira's own source.
  {
    PipeWireMicrophoneBridge bridge;
    int changes = 0;
    QObject::connect(&bridge, &PipeWireMicrophoneBridge::defaultMicrophoneChanged, [&] { ++changes; });
    check(!bridge.defaultMicrophone().present, "device: none before the registry reports one");
    bridge.setDefaultMicrophoneForTest(QStringLiteral("alsa_input.usb-x"), QStringLiteral("Audio/Source"),
                                       QStringLiteral("USB PnP Audio Device"), QStringLiteral("usb"), QString());
    const auto usb = bridge.defaultMicrophone();
    check(usb.present && usb.kind == dalinira::audio::meter::MicrophoneKind::Usb
              && usb.description == QStringLiteral("USB PnP Audio Device") && changes == 1,
          "device: a USB default input is shown");
    bridge.setDefaultMicrophoneForTest(QStringLiteral("alsa_input.usb-x"), QStringLiteral("Audio/Source"),
                                       QStringLiteral("USB PnP Audio Device"), QStringLiteral("usb"), QString());
    check(changes == 1, "device: an unchanged report emits nothing");
    bridge.setDefaultMicrophoneForTest(QStringLiteral("dalinira-microphone-1"), QStringLiteral("Audio/Source"),
                                       QStringLiteral("DaliNira Mikrofon"), QString(), QString());
    check(!bridge.defaultMicrophone().present && changes == 2, "device: DaliNira's own source is never shown");
  }

  // "Dene" in the controller: 10 s, a second press stops it, and with the
  // switch off the bridge runs only for the trial.
  {
    FakeBridge fake;
    MicrophoneEffectsController controller(&fake.bridge, nullptr, false);
    controller.setNoiseSuppression(true);
    int changes = 0;
    QObject::connect(&controller, &MicrophoneEffectsController::trialChanged, [&](bool) { ++changes; });
    check(MicrophoneEffectsController::kTrialMs == 10000, "trial: lasts 10 s");
    controller.startTrial();
    check(controller.trialActive() && fake.bridge.trialActive() && changes == 1, "trial: starts with the switch on");
    const int remaining = controller.trialRemainingMs();
    if (remaining <= 9000 || remaining > 10000) std::fprintf(stderr, "trial remaining %d ms\n", remaining);
    check(remaining > 9000 && remaining <= 10000, "trial: the countdown starts at 10 s, never above");
    controller.fireTrialTimeoutForTest();
    check(!controller.trialActive() && !fake.bridge.trialActive() && changes == 2 && controller.microphoneActive(),
          "trial: ends at the timeout; the switch keeps the bridge");
    controller.startTrial();
    controller.startTrial();
    check(!controller.trialActive() && changes == 4, "trial: a second press stops it");
  }
  {
    FakeBridge fake;
    MicrophoneEffectsController controller(&fake.bridge, nullptr, false);
    controller.startTrial();
    check(fake.starts == 1 && controller.trialActive() && controller.microphoneActive(),
          "trial: with the switch off the bridge starts for the trial");
    controller.fireTrialTimeoutForTest();
    check(!controller.trialActive() && !controller.microphoneActive(), "trial: then it stops again");

    controller.startTrial();
    fake.bridge.simulateSourceStreamingForTest(true);
    controller.fireTrialTimeoutForTest();
    check(controller.microphoneActive(), "trial: a site that started recording keeps the bridge");
    fake.bridge.simulateSourceStreamingForTest(false);
    check(!controller.microphoneActive(), "trial: the bridge stops when that recording ends");

    controller.startTrial();
    controller.stopTrial();
    check(!controller.trialActive() && !controller.microphoneActive(), "trial: stopTrial ends it");
  }
  {
    FakeBridge fake;
    fake.startOk = false;
    MicrophoneEffectsController controller(&fake.bridge, nullptr, false);
    controller.startTrial();
    check(!controller.trialActive(), "trial: a bridge that cannot start gives no trial");
    MicrophoneEffectsController noBridge(nullptr, nullptr, false);
    noBridge.startTrial();
    check(!noBridge.trialActive() && noBridge.bridge() == nullptr, "trial: no PipeWire, no trial");
  }

  // The real microphone's open/close reaches the in-app indicator.
  {
    FakeBridge fake;
    fake.bridge.setActiveForTest(true);
    QList<bool> seen;
    QObject::connect(&fake.bridge, &PipeWireMicrophoneBridge::captureOpenChanged,
                     [&seen](bool open) { seen.append(open); });
    fake.bridge.simulateSourceStreamingForTest(true);
    check(seen == QList<bool>{true}, "indicator: a site opens the real microphone");
    fake.bridge.simulateSourceStreamingForTest(false);
    check(seen == QList<bool>{true}, "indicator: the idle tail keeps it open");
    fake.bridge.fireIdleTimerForTest();
    check(seen == (QList<bool>{true, false}), "indicator: the idle close reports closed");
    fake.bridge.setTrial(true);
    check(seen == (QList<bool>{true, false, true}), "indicator: Dene opens it");
    fake.bridge.stop();
    check(seen == (QList<bool>{true, false, true, false}), "indicator: stop reports closed");
  }

  if (failures == 0) std::printf("PASS: virtual microphone lifetime, reconnect and the noise-suppression setting\n");
  return failures == 0 ? 0 : 1;
}
