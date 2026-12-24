#include "audio_dsp_engine.h"
#include "audio_effects_page.h"
#include "core/glow_toggle_switch.h"
#include "engine/engine_view.h"
#include "eq_preset_page.h"
#include "pipewire_audio_bridge.h"
#include "pipewire_stream_recovery.h"
#include "microphone_effects_controller.h"
#include "pipewire_microphone_bridge.h"
#include "web_audio_effects_controller.h"

#include <QApplication>
#include <iostream>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QLabel>
#include <QDial>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonObject>
#include <QListWidget>
#include <QListView>
#include <QMouseEvent>
#include <QProgressBar>
#include <QPixmap>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QSlider>
#include <QTemporaryDir>

#include <cmath>
#include <functional>
#include <vector>
#include <limits>


namespace {
// A tab page whose audibility the test drives.
class FakeAudiblePage final : public dalinira::engine::EngineView {
 public:
  explicit FakeAudiblePage(const QUrl &url) : url_(url) {}
  QUrl url() const override { return url_; }
  bool isAudible() const override { return audible_; }
  void setAudible(bool audible) {
    audible_ = audible;
    emit audibleChanged(audible);
  }
  void requestAudioOperation(dalinira::engine::AudioOperation operation, const QJsonObject &arguments,
                             const QString &referenceScript, std::function<void(const QVariant &)> callback) override {
    Q_UNUSED(operation);
    Q_UNUSED(arguments);
    Q_UNUSED(referenceScript);
    ++audioOperations;
    if (callback) callback(QVariant());
  }
  void configureAudioBootstrap(const QJsonObject &config, const QUrl &localPlayer) override {
    Q_UNUSED(localPlayer);
    bootstrapConfig = config;
  }
  void reopenAudioOutput() override { ++reopenRequests; }
  QJsonObject bootstrapConfig;
  int audioOperations = 0;
  int reopenRequests = 0;

 private:
  QUrl url_;
  bool audible_ = false;
};

QDial *dialWithName(AudioEffectsPage &page, const QString &name) {
  for (QDial *dial : page.findChildren<QDial *>()) {
    if (dial->accessibleName() == name) return dial;
  }
  return nullptr;
}

void dragToMaximum(QDial *dial) {
  const QPointF start(dial->width() / 2.0, dial->height() / 2.0);
  const QPointF top(start.x(), start.y() - 180.0);
  QMouseEvent press(QEvent::MouseButtonPress, start, start, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  QMouseEvent move(QEvent::MouseMove, top, top, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
  QMouseEvent release(QEvent::MouseButtonRelease, top, top, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(dial, &press);
  QApplication::sendEvent(dial, &move);
  QApplication::sendEvent(dial, &release);
}

bool clickListIndex(QListView *view, const QModelIndex &index) {
  if (!view || !index.isValid()) return false;
  view->scrollTo(index);
  QApplication::processEvents();
  const QRect rect = view->visualRect(index);
  if (!rect.isValid()) return false;
  const QPointF point = rect.center();
  QMouseEvent press(QEvent::MouseButtonPress, point, point, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  QMouseEvent release(QEvent::MouseButtonRelease, point, point, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(view->viewport(), &press);
  QApplication::sendEvent(view->viewport(), &release);
  return true;
}
}  // namespace

int main(int argc, char *argv[]) {
  QApplication app(argc, argv);
  {
    // WirePlumber saves one volume per application.id; Gecko's page streams
    // carry the same id, so a quiet page volume (Spotify at 30%) came back on
    // the bridge's master output at the next start. Both bridge streams opt
    // out of volume restore.
    for (const bool sink : {true, false}) {
      const auto properties = dalinira::audio::PipeWireAudioBridge::streamProperties(
          sink, QByteArrayLiteral("dalinira-test-node"), QByteArrayLiteral("dalinira-test-group"));
      QHash<QByteArray, QByteArray> byKey;
      for (const auto &property : properties) byKey.insert(property.first, property.second);
      if (byKey.value(QByteArrayLiteral("state.restore-props")) != QByteArrayLiteral("false")
          || byKey.value(QByteArrayLiteral("node.name")) != QByteArrayLiteral("dalinira-test-node")
          || byKey.value(QByteArrayLiteral("media.class"))
                 != (sink ? QByteArrayLiteral("Audio/Sink") : QByteArrayLiteral("Stream/Output/Audio"))) {
        std::cerr << "bridge stream properties: " << (sink ? "sink" : "playback") << " does not opt out of restore\n";
        return 1;
      }
    }
  }
  {
    // PipeWire daemon lost (docs/plans/2026-12-12-pipewire-reconnect-design.md):
    // one teardown per loss, back-off 1 -> 2 -> 5 s, then reconnected. The
    // starter stands in for start(), so the test never touches a real daemon.
    const auto fail = [](const char *what) {
      std::cerr << "bridge reconnect: " << what << '\n';
      return 1;
    };
    dalinira::audio::PipeWireAudioBridge bridge;
    int lost = 0;
    int reconnected = 0;
    int starts = 0;
    int failuresBeforeSuccess = 2;
    QObject::connect(&bridge, &dalinira::audio::PipeWireAudioBridge::connectionLost, [&lost] { ++lost; });
    QObject::connect(&bridge, &dalinira::audio::PipeWireAudioBridge::reconnected, [&reconnected] { ++reconnected; });
    bridge.setStarterForTest([&] {
      ++starts;
      if (failuresBeforeSuccess > 0) {
        --failuresBeforeSuccess;
        return false;
      }
      return true;
    });
    bridge.setActiveForTest(true);
    bridge.simulateCoreLostForTest();
    bridge.simulateCoreLostForTest();  // repeated core errors for one loss
    QCoreApplication::processEvents();
    if (lost != 1) return fail("one loss must emit connectionLost exactly once");
    if (bridge.isActive() || !bridge.isReconnecting()) return fail("a lost bridge is inactive and reconnecting");
    if (bridge.pendingRetryDelayMsForTest() != 250) return fail("first retry after 0.25 s");
    bridge.fireRetryForTest();
    if (bridge.pendingRetryDelayMsForTest() != 500) return fail("second retry after 0.5 s");
    bridge.fireRetryForTest();
    if (bridge.pendingRetryDelayMsForTest() != 1000) return fail("third retry after 1 s");
    bridge.fireRetryForTest();
    if (starts != 3 || reconnected != 1 || bridge.isReconnecting() || bridge.pendingRetryDelayMsForTest() != -1)
      return fail("third attempt succeeds and reconnects once");

    // A later loss starts the schedule again.
    bridge.setActiveForTest(true);
    bridge.simulateCoreLostForTest();
    QCoreApplication::processEvents();
    if (lost != 2 || bridge.pendingRetryDelayMsForTest() != 250) return fail("a new loss restarts at 0.25 s");

    // Quit during back-off: no retry may run after shutdown().
    bridge.shutdown();
    const int startsAtShutdown = starts;
    QElapsedTimer quiet;
    quiet.start();
    while (quiet.elapsed() < 50) QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    if (bridge.pendingRetryDelayMsForTest() != -1 || starts != startsAtShutdown || bridge.isReconnecting())
      return fail("shutdown cancels the pending retry");
  }
  {
    // While the bridge is down the controller stays in native mode: no page
    // may get a Web Audio graph (routing cannot be undone, so the audio would
    // be processed twice once the bridge returns).
    const auto fail = [](const char *what) {
      std::cerr << "native outage: " << what << '\n';
      return 1;
    };
    QTemporaryDir outageDir;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, outageDir.path());
    QCoreApplication::setOrganizationName(QStringLiteral("DaliNiraTest"));
    QCoreApplication::setApplicationName(QStringLiteral("WebAudioEffectsNativeOutage"));
    dalinira::audio::PipeWireAudioBridge bridge;
    // Like a real start(): a successful rebuild leaves the bridge active.
    bridge.setStarterForTest([&bridge] {
      bridge.setActiveForTest(true);
      return true;
    });
    bridge.setActiveForTest(true);
    WebAudioEffectsController controller;
    controller.setEnabled(true);
    controller.attachNativePipeWireBridge(&bridge);
    const QUrl youtube(QStringLiteral("https://www.youtube.com/watch?v=outage"));

    bridge.simulateCoreLostForTest();
    QCoreApplication::processEvents();
    if (controller.status().detailKey != QStringLiteral("audio.status_native_reconnecting"))
      return fail("status shows reconnecting");
    if (controller.audioConfiguration(true, youtube).value(QStringLiteral("enabled")).toBool())
      return fail("in-page effects stay off during the outage");
    const quint64 bootstrapsBefore = controller.diagnostics().bootstrapsSent;
    {
      FakeAudiblePage page(youtube);
      controller.registerEngineView(&page, youtube);
      page.setAudible(true);
      QElapsedTimer settle;
      settle.start();
      while (settle.elapsed() < 200) QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
      if (page.bootstrapConfig.value(QStringLiteral("enabled")).toBool() || page.audioOperations != 0
          || controller.diagnostics().bootstrapsSent != bootstrapsBefore)
        return fail("a page that becomes audible gets no Web Audio graph");
      controller.unregisterEngineView(&page);
    }
    // Gecko does not reopen an output stream it lost (live tests 2026-12-13),
    // and one reopen right after the rebuild can stay silent: tabs are asked
    // again on a schedule until audio reaches the sink. The host acts only on
    // a playing tab.
    {
      using dalinira::audio::pipewire_recovery::reopenOutputDelayMs;
      FakeAudiblePage playing(youtube);
      controller.registerEngineView(&playing, youtube);
      bridge.setLinkedInputForTest(false);
      bridge.fireRetryForTest();
      QCoreApplication::processEvents();
      if (controller.status().detailKey == QStringLiteral("audio.status_native_reconnecting"))
        return fail("reconnected clears the reconnecting status");
      if (playing.reopenRequests != 0) return fail("the first reopen waits");
      if (!controller.nativeReopenPendingForTest() || controller.nativeReopenIntervalForTest() != reopenOutputDelayMs(0))
        return fail("the first reopen is scheduled 0.25 s after the rebuild");
      controller.fireNativeReopenForTest();
      if (playing.reopenRequests != 1) return fail("no audio in the sink: the tab is asked to reopen");
      if (!controller.nativeReopenPendingForTest() || controller.nativeReopenIntervalForTest() != reopenOutputDelayMs(1))
        return fail("still no audio: asked again 0.5 s later");
      bridge.setLinkedInputForTest(true);
      controller.fireNativeReopenForTest();
      if (playing.reopenRequests != 1 || controller.nativeReopenPendingForTest())
        return fail("audio reached the sink: no more reopening");

      // A new loss cancels a pending reopen; with audio never arriving the
      // tab is asked six times, then the controller gives up.
      bridge.setLinkedInputForTest(false);
      bridge.simulateCoreLostForTest();
      QCoreApplication::processEvents();
      bridge.fireRetryForTest();
      QCoreApplication::processEvents();
      bridge.simulateCoreLostForTest();
      QCoreApplication::processEvents();
      if (controller.nativeReopenPendingForTest()) return fail("a new loss cancels the pending reopen");
      bridge.fireRetryForTest();
      QCoreApplication::processEvents();
      playing.reopenRequests = 0;
      for (int attempt = 0; attempt < 10 && controller.nativeReopenPendingForTest(); ++attempt)
        controller.fireNativeReopenForTest();
      if (playing.reopenRequests != 6 || controller.nativeReopenPendingForTest())
        return fail("without audio the tab is asked six times, then no more");
      controller.unregisterEngineView(&playing);
    }

    // The next video of a page starts with the page's own profile: the engine
    // reports a sound only after it began. Another tab does not inherit it.
    controller.setSiteProfile(QStringLiteral("youtube"), QStringLiteral("off"));
    {
      FakeAudiblePage page(youtube);
      controller.registerEngineView(&page, youtube);
      page.setAudible(true);
      if (controller.nativeDspParamsForTest().enabled) return fail("the audible YouTube tab's off profile applies");
      page.setAudible(false);
      if (controller.nativeDspParamsForTest().enabled) return fail("between two videos the page keeps its profile");
      FakeAudiblePage other(QUrl(QStringLiteral("https://example.org/")));
      controller.registerEngineView(&other, QUrl(QStringLiteral("https://example.org/")));
      controller.applyToEngineView(&other);
      if (!controller.nativeDspParamsForTest().enabled)
        return fail("the user opened another tab: the old site's profile must not stick");
      controller.applyToEngineView(&page);
      if (controller.nativeDspParamsForTest().enabled) return fail("back on the page: its profile applies before it sounds");
      other.setAudible(true);
      controller.applyToEngineView(&page);
      if (!controller.nativeDspParamsForTest().enabled) return fail("the tab that is heard decides, not the one in front");
      controller.unregisterEngineView(&other);
      controller.unregisterEngineView(&page);
      if (!controller.nativeDspParamsForTest().enabled) return fail("a closed page leaves no profile behind");
    }
    bridge.shutdown();
  }
  QTemporaryDir directory;
  if (!directory.isValid()) return 1;
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
  QCoreApplication::setOrganizationName(QStringLiteral("DaliNiraTest"));
  QCoreApplication::setApplicationName(QStringLiteral("WebAudioEffectsPersistence"));

  {
    WebAudioEffectsController controller;
    const QVector<int> &frequencies = WebAudioEffectsController::equalizerFrequencies();
    if (controller.enabled() || controller.preampDb() != 0.0 || frequencies.size() != 32
        || frequencies.front() != 20 || frequencies[18] != 1300 || frequencies.back() != 22000
        || controller.reverbEnabled() || controller.reverbRoomSizeMs() != 1000.0 || controller.reverbDamping() != 0.5
        || controller.reverbWetDryDb() != -10.0 || controller.reverbHfRatio() != 0.7 || controller.reverbInputGainDb() != 0.0
        || controller.compressorEnabled() || controller.compressorThresholdDb() != -20.0 || controller.compressorRatio() != 4.0
        || controller.compressorAttackMs() != 10.0 || controller.compressorReleaseMs() != 100.0
        || controller.compressorMakeupDb() != 0.0 || controller.compressorKneeDb() != 3.0
        || !controller.compressorPreset().isEmpty() || controller.limiterEnabled()
        || controller.limiterCeilingDb() != -0.3 || controller.limiterReleaseMs() != 50.0
        || controller.limiterLookaheadMs() != 5.0 || controller.limiterGainDb() != 0.0
        || !controller.limiterPreset().isEmpty() || controller.bassEnhancerEnabled()
        || controller.bassEnhancerFrequencyHz() != 80.0 || controller.bassEnhancerGainDb() != 6.0
        || controller.bassEnhancerHarmonicsPercent() != 50.0 || controller.bassEnhancerWidth() != 1.5
        || controller.bassEnhancerMixPercent() != 50.0 || controller.bassEnhancerDeep()
        || controller.autoGainEnabled() || controller.autoGainTargetDbfs() != -14.0
        || controller.autoGainMaxGainDb() != 12.0 || controller.autoGainSpeed() != QStringLiteral("medium")
        || controller.autoGainPreset() != QStringLiteral("balanced")) return 1;
    const QString runtime = controller.injectionScript();
    struct RuntimeExpectation { const char *what; bool met; };
    const RuntimeExpectation runtimeExpectations[] = {
        {"the media latency hint option", runtime.contains(QStringLiteral("options && options.mediaLatencyHint || 'playback'"))},
        {"idle checks", runtime.contains(QStringLiteral("root.scheduleIdleCheck"))},
        {"one shared AudioContext", runtime.contains(QStringLiteral("root.audioContext = ctx"))},
        {"a rescan on canplay", runtime.contains(QStringLiteral("document.addEventListener('canplay'"))},
        // Local files: only the exact player URL the browser issued, never
        // any file: document because of its scheme.
        {"the local player admitted only by its exact native URL",
         runtime.contains(QStringLiteral("(nativeLocalPlayer && String(location.href) === nativeLocalPlayer)"))},
        {"no file: admission by scheme", !runtime.contains(QStringLiteral("protocol === 'file:'"))},
        {"no local player capability for web pages", runtime.contains(QStringLiteral("const nativeLocalPlayer = null;"))},
        // Silent preloading: a claimed element is held on a closed gain route;
        // the DSP chain is attached only once it is audible, and replaces the
        // closed route.
        {"preloaded media held on a closed gain route", runtime.contains(QStringLiteral("graph.startupGate = new GainNode(ctx, { gain: 0 });"))},
        {"the DSP chain attached only to audible media", runtime.contains(QStringLiteral("if (!graph.graph && !root.isAudibleMedia(element)) continue;"))},
        {"the closed route removed when the DSP chain is built",
         runtime.contains(QStringLiteral("if (graph.startupGate) { graph.startupGate.disconnect(); graph.startupGate = null; }"))},
    };
    for (const RuntimeExpectation &expectation : runtimeExpectations) {
      if (!expectation.met) {
        std::cerr << "[FAIL] page runtime: expected " << expectation.what << std::endl;
        return 1;
      }
    }
    // The native local player: exactly its own URL, still no scheme-wide
    // file: admission.
    const QUrl player = QUrl::fromLocalFile(directory.filePath(QStringLiteral("player.html")));
    const QString localRuntime = controller.injectionScript(player);
    const QString expectedPlayer = QStringLiteral("const nativeLocalPlayer = \"%1\";").arg(player.toString(QUrl::FullyEncoded));
    if (!localRuntime.contains(expectedPlayer) || localRuntime.contains(QStringLiteral("const nativeLocalPlayer = null;"))
        || localRuntime.contains(QStringLiteral("protocol === 'file:'"))) {
      std::cerr << "[FAIL] page runtime for the local player: expected only " << expectedPlayer.toStdString() << std::endl;
      return 1;
    }
    controller.setEnabled(false);
    controller.setPreampDb(7.3);
    controller.setEqualizerBand(0, -12.0);
    controller.setEqualizerBand(17, 6.5);
    controller.setEqualizerBand(31, 12.0);
    controller.setBassDb(4.5);
    controller.setMidDb(-2.0);
    controller.setTrebleDb(3.0);
    controller.setStereoExpanderPercent(135.0);
    controller.setBalance(-10.0);
    controller.setBassDb(12.0);
    controller.setMidDb(12.0);
    if (controller.bassDb() != 12.0 || controller.midDb() != 12.0 || controller.trebleDb() != 3.0
        || controller.stereoExpanderPercent() != 135.0) return 1;
    controller.setTrebleDb(12.0);
    controller.setStereoExpanderPercent(200.0);
    if (controller.bassDb() != 12.0 || controller.midDb() != 12.0 || controller.trebleDb() != 12.0
        || controller.stereoExpanderPercent() != 200.0) return 1;
  }
  {
    WebAudioEffectsController restored;
    if (restored.enabled() || qAbs(restored.preampDb() - 7.3) > 0.001
        || restored.equalizerBands().size() != 32 || restored.equalizerBand(0) != -12.0
        || restored.equalizerBand(17) != 6.5 || restored.equalizerBand(31) != 12.0
        || restored.bassDb() != 12.0 || restored.midDb() != 12.0 || restored.trebleDb() != 12.0
        || restored.stereoExpanderPercent() != 200.0 || restored.balance() != -10.0) return 1;
    restored.setAcousticSpace(QStringLiteral("hall"));
    if (restored.acousticSpace() != QStringLiteral("hall") || restored.bassDb() != 4.5 || restored.midDb() != 1.8
        || restored.trebleDb() != -2.5 || restored.stereoExpanderPercent() != 145.0) return 1;
    restored.resetEqualizerModule();
    if (restored.equalizerBand(17) != 6.5 || restored.preampDb() != 7.3 || restored.acousticSpace() != QStringLiteral("off")
        || restored.bassDb() != 0.0 || restored.midDb() != 0.0 || restored.trebleDb() != 0.0
        || restored.stereoExpanderPercent() != 100.0 || restored.balance() != 0.0) return 1;
    restored.resetEqualizer();
    if (restored.preampDb() != 7.3 || restored.enabled() || restored.bassDb() != 0.0 || restored.midDb() != 0.0
        || restored.trebleDb() != 0.0 || restored.stereoExpanderPercent() != 100.0 || restored.balance() != 0.0) return 1;
    for (const double band : restored.equalizerBands()) if (band != 0.0) return 1;
    restored.resetOutput();
    if (restored.enabled() || restored.preampDb() != 0.0) return 1;
  }
  {
    WebAudioEffectsController baseline;
    const bool enabled = baseline.enabled();
    const double preamp = baseline.preampDb();
    {
      WebAudioEffectsController privateController(nullptr, false);
      privateController.setEnabled(!enabled);
      privateController.setPreampDb(preamp == 5.5 ? -5.5 : 5.5);
    }
    WebAudioEffectsController restored;
    if (restored.enabled() != enabled || restored.preampDb() != preamp) return 1;
  }
  {
    QSettings settings;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    settings.setValue(QStringLiteral("audioEffects/web/output/preampDb"), nan);
    settings.setValue(QStringLiteral("audioEffects/web/equalizer/band0"), nan);
    settings.setValue(QStringLiteral("audioEffects/web/equalizer/bassDb"), nan);
    settings.setValue(QStringLiteral("audioEffects/web/equalizer/stereoExpanderPercent"), nan);
    settings.setValue(QStringLiteral("audioEffects/web/reverb/roomSizeMs"), nan);
    settings.sync();
    WebAudioEffectsController sanitized;
    if (!std::isfinite(sanitized.preampDb()) || sanitized.preampDb() != 0.0
        || !std::isfinite(sanitized.equalizerBand(0)) || sanitized.equalizerBand(0) != 0.0
        || !std::isfinite(sanitized.bassDb()) || sanitized.bassDb() != 0.0
        || !std::isfinite(sanitized.stereoExpanderPercent()) || sanitized.stereoExpanderPercent() != 100.0
        || !std::isfinite(sanitized.reverbRoomSizeMs()) || sanitized.reverbRoomSizeMs() != 1000.0) return 1;
  }
  {
    WebAudioEffectsController controller;
    controller.setAcousticSpace(QStringLiteral("medium"));
    controller.setBalance(8.0);
  }
  {
    WebAudioEffectsController restored;
    if (restored.acousticSpace() != QStringLiteral("medium") || restored.bassDb() != 2.5 || restored.midDb() != 1.0
        || restored.trebleDb() != -1.0 || restored.stereoExpanderPercent() != 120.0 || restored.balance() != 8.0) return 1;
  }
  {
    WebAudioEffectsController controller;
    controller.resetEqualizer();
    AudioEffectsPage page(&controller);
    QDial *bass = dialWithName(page, QStringLiteral("Bas"));
    QDial *mid = dialWithName(page, QStringLiteral("Mid"));
    QDial *treble = dialWithName(page, QStringLiteral("Tiz"));
    QDial *stereo = dialWithName(page, QStringLiteral("Stereo Expander"));
    if (!bass || !mid || !treble || !stereo) {
      qCritical() << "dial lookup failed" << bass << mid << treble << stereo;
      return 1;
    }
    dragToMaximum(bass);
    dragToMaximum(mid);
    dragToMaximum(treble);
    dragToMaximum(stereo);
    if (controller.bassDb() != 12.0 || controller.midDb() != 12.0 || controller.trebleDb() != 12.0
        || controller.stereoExpanderPercent() != 200.0 || bass->value() != 120 || mid->value() != 120
        || treble->value() != 120 || stereo->value() != 200) {
      qCritical() << "independent dial drag failed" << controller.bassDb() << controller.midDb() << controller.trebleDb()
                  << controller.stereoExpanderPercent() << bass->value() << mid->value() << treble->value() << stereo->value();
      return 1;
    }
    QVector<QSlider *> bands;
    for (QSlider *slider : page.findChildren<QSlider *>()) {
      if (slider->objectName() == QStringLiteral("audio-effects-eq-slider")) bands.push_back(slider);
    }
    if (bands.size() != 32 || bands[0]->minimum() != -120 || bands[0]->maximum() != 120) return 1;
    bands[0]->setValue(120);
    bands[1]->setValue(-120);
    bands[2]->setValue(90);
    bands[3]->setValue(-70);
    if (controller.equalizerBand(0) != 12.0 || controller.equalizerBand(1) != -12.0
        || controller.equalizerBand(2) != 9.0 || controller.equalizerBand(3) != -7.0
        || bands[0]->value() != 120 || bands[1]->value() != -120 || bands[2]->value() != 90 || bands[3]->value() != -70) return 1;
  }
  {
    // Module state has a separate persistence domain from the master DSP.  A
    // selected Reverb preset must not enable it, and reset must not disable it.
    WebAudioEffectsController controller;
    controller.setEnabled(true);
    controller.setReverbEnabled(false);
    controller.applyReverbPreset(QStringLiteral("cathedral"));
    if (controller.reverbEnabled() || controller.reverbPreset() != QStringLiteral("cathedral")
        || controller.reverbRoomSizeMs() != 3000.0 || controller.reverbDamping() != 0.2
        || controller.reverbWetDryDb() != -6.0 || controller.reverbHfRatio() != 0.9 || controller.reverbInputGainDb() != 0.0) return 1;
    controller.setReverbEnabled(true);
    controller.setReverbEnabled(false);
    if (controller.reverbEnabled() || controller.reverbPreset() != QStringLiteral("cathedral")
        || controller.reverbRoomSizeMs() != 3000.0) return 1;
    controller.setReverbEnabled(true);
    if (!controller.reverbEnabled() || controller.reverbPreset() != QStringLiteral("cathedral")
        || controller.reverbWetDryDb() != -6.0) return 1;
    controller.setEnabled(false);
    if (controller.enabled() || !controller.reverbEnabled()) return 1;
    controller.resetReverb();
    if (!controller.reverbEnabled() || controller.reverbPreset().size() != 0 || controller.reverbRoomSizeMs() != 1000.0
        || controller.reverbDamping() != 0.5 || controller.reverbWetDryDb() != -10.0 || controller.reverbHfRatio() != 0.7
        || controller.reverbInputGainDb() != 0.0) return 1;
    controller.applyReverbPreset(QStringLiteral("arena"));
    if (!controller.reverbEnabled() || controller.reverbPreset() != QStringLiteral("arena")
        || controller.reverbRoomSizeMs() != 2800.0 || controller.reverbDamping() != 0.28
        || controller.reverbWetDryDb() != -7.0 || controller.reverbHfRatio() != 0.84 || controller.reverbInputGainDb() != 1.0) return 1;
    controller.setModuleEnabled(QStringLiteral("compressor"), true);
    controller.setModuleEnabled(QStringLiteral("limiter"), false);
    if (!controller.moduleEnabled(QStringLiteral("compressor")) || controller.moduleEnabled(QStringLiteral("limiter"))) return 1;
  }
  {
    WebAudioEffectsController restored;
    if (restored.enabled() || !restored.reverbEnabled() || restored.reverbPreset() != QStringLiteral("arena")
        || restored.reverbRoomSizeMs() != 2800.0 || restored.reverbDamping() != 0.28
        || restored.reverbWetDryDb() != -7.0 || restored.reverbHfRatio() != 0.84 || restored.reverbInputGainDb() != 1.0
        || !restored.moduleEnabled(QStringLiteral("compressor")) || restored.moduleEnabled(QStringLiteral("limiter"))) return 1;
  }
  {
    // Exact legacy compressor presets, range validation, persistence and reset
    // isolation. Presets/reset never own either the module or master switch.
    struct Preset {
      const char *id;
      double threshold;
      double ratio;
      double attack;
      double release;
      double makeup;
      double knee;
    };
    const Preset presets[] = {
        {"gentle", -18.0, 2.2, 18.0, 180.0, 1.5, 5.0},
        {"vocal", -24.0, 3.2, 8.0, 120.0, 3.0, 4.0},
        {"night", -30.0, 4.8, 12.0, 260.0, 2.0, 6.0},
        {"punch", -16.0, 5.5, 4.0, 90.0, 2.5, 2.0},
        {"broadcast", -22.0, 6.0, 3.0, 160.0, 4.0, 3.0},
    };
    WebAudioEffectsController controller;
    controller.setEnabled(false);
    controller.setCompressorEnabled(false);
    for (const Preset &preset : presets) {
      controller.applyCompressorPreset(QLatin1String(preset.id));
      if (controller.compressorEnabled() || controller.compressorPreset() != QLatin1String(preset.id)
          || controller.compressorThresholdDb() != preset.threshold || controller.compressorRatio() != preset.ratio
          || controller.compressorAttackMs() != preset.attack || controller.compressorReleaseMs() != preset.release
          || controller.compressorMakeupDb() != preset.makeup || controller.compressorKneeDb() != preset.knee) return 1;
    }
    controller.setCompressorThresholdDb(-999.0);
    controller.setCompressorRatio(999.0);
    controller.setCompressorAttackMs(0.0);
    controller.setCompressorReleaseMs(9999.0);
    controller.setCompressorMakeupDb(-999.0);
    controller.setCompressorKneeDb(999.0);
    if (controller.compressorThresholdDb() != -60.0 || controller.compressorRatio() != 20.0
        || controller.compressorAttackMs() != 0.1 || controller.compressorReleaseMs() != 1000.0
        || controller.compressorMakeupDb() != -12.0 || controller.compressorKneeDb() != 10.0) return 1;
    controller.setCompressorThresholdDb(std::numeric_limits<double>::quiet_NaN());
    controller.setCompressorRatio(std::numeric_limits<double>::infinity());
    if (controller.compressorThresholdDb() != -20.0 || controller.compressorRatio() != 4.0) return 1;

    controller.setPreampDb(2.5);
    controller.setEqualizerBand(7, -3.5);
    controller.setReverbEnabled(true);
    controller.setReverbRoomSizeMs(1500.0);
    controller.setCompressorEnabled(true);
    controller.applyCompressorPreset(QStringLiteral("vocal"));
    controller.resetCompressor();
    if (!controller.compressorEnabled() || controller.enabled() || controller.compressorThresholdDb() != -20.0
        || controller.compressorRatio() != 4.0 || controller.compressorAttackMs() != 10.0
        || controller.compressorReleaseMs() != 100.0 || controller.compressorMakeupDb() != 0.0
        || controller.compressorKneeDb() != 3.0 || !controller.compressorPreset().isEmpty()
        || controller.preampDb() != 2.5 || controller.equalizerBand(7) != -3.5
        || !controller.reverbEnabled() || controller.reverbRoomSizeMs() != 1500.0) return 1;
    controller.applyCompressorPreset(QStringLiteral("broadcast"));
  }
  {
    WebAudioEffectsController restored;
    if (restored.enabled() || !restored.compressorEnabled() || restored.compressorPreset() != QStringLiteral("broadcast")
        || restored.compressorThresholdDb() != -22.0 || restored.compressorRatio() != 6.0
        || restored.compressorAttackMs() != 3.0 || restored.compressorReleaseMs() != 160.0
        || restored.compressorMakeupDb() != 4.0 || restored.compressorKneeDb() != 3.0
        || restored.preampDb() != 2.5 || restored.equalizerBand(7) != -3.5
        || !restored.reverbEnabled() || restored.reverbRoomSizeMs() != 1500.0) return 1;
  }
  {
    struct Preset { const char *id; double ceiling; double release; double lookahead; double gain; };
    const Preset presets[] = {
        {"transparent", -1.0, 180.0, 5.0, 0.0},
        {"loud", -0.5, 90.0, 7.0, 4.0},
        {"streaming", -1.0, 130.0, 6.0, 2.0},
        {"night", -2.0, 240.0, 8.0, -1.0},
        {"safe", -3.0, 180.0, 10.0, 0.0},
    };
    WebAudioEffectsController controller;
    controller.setLimiterEnabled(false);
    for (const Preset &preset : presets) {
      controller.applyLimiterPreset(QLatin1String(preset.id));
      if (controller.limiterEnabled() || controller.limiterPreset() != QLatin1String(preset.id)
          || controller.limiterCeilingDb() != preset.ceiling || controller.limiterReleaseMs() != preset.release
          || controller.limiterLookaheadMs() != preset.lookahead || controller.limiterGainDb() != preset.gain) return 1;
    }
    controller.setLimiterCeilingDb(-99.0);
    controller.setLimiterReleaseMs(9999.0);
    controller.setLimiterLookaheadMs(-1.0);
    controller.setLimiterGainDb(99.0);
    if (controller.limiterCeilingDb() != -12.0 || controller.limiterReleaseMs() != 500.0
        || controller.limiterLookaheadMs() != 0.0 || controller.limiterGainDb() != 12.0) return 1;
    controller.setLimiterCeilingDb(std::numeric_limits<double>::quiet_NaN());
    controller.setLimiterReleaseMs(std::numeric_limits<double>::infinity());
    if (controller.limiterCeilingDb() != -0.3 || controller.limiterReleaseMs() != 50.0) return 1;

    controller.setEnabled(false);
    controller.setPreampDb(3.5);
    controller.setEqualizerBand(9, -4.5);
    controller.setReverbEnabled(true);
    controller.setReverbRoomSizeMs(1700.0);
    controller.setCompressorEnabled(true);
    controller.applyCompressorPreset(QStringLiteral("vocal"));
    controller.setModuleEnabled(QStringLiteral("bassboost"), true);
    controller.setLimiterEnabled(true);
    controller.applyLimiterPreset(QStringLiteral("loud"));
    controller.resetLimiter();
    if (!controller.limiterEnabled() || controller.enabled() || controller.limiterCeilingDb() != -0.3
        || controller.limiterReleaseMs() != 50.0 || controller.limiterLookaheadMs() != 5.0
        || controller.limiterGainDb() != 0.0 || !controller.limiterPreset().isEmpty()
        || controller.preampDb() != 3.5 || controller.equalizerBand(9) != -4.5
        || !controller.reverbEnabled() || controller.reverbRoomSizeMs() != 1700.0
        || !controller.compressorEnabled() || controller.compressorPreset() != QStringLiteral("vocal")
        || !controller.moduleEnabled(QStringLiteral("bassboost"))) return 1;
    controller.applyLimiterPreset(QStringLiteral("streaming"));
  }
  {
    WebAudioEffectsController restored;
    if (restored.enabled() || !restored.limiterEnabled() || restored.limiterPreset() != QStringLiteral("streaming")
        || restored.limiterCeilingDb() != -1.0 || restored.limiterReleaseMs() != 130.0
        || restored.limiterLookaheadMs() != 6.0 || restored.limiterGainDb() != 2.0
        || restored.preampDb() != 3.5 || restored.equalizerBand(9) != -4.5
        || !restored.reverbEnabled() || restored.reverbRoomSizeMs() != 1700.0
        || !restored.compressorEnabled() || restored.compressorPreset() != QStringLiteral("vocal")
        || !restored.moduleEnabled(QStringLiteral("bassboost"))) return 1;
  }
  {
    // Bass Enhancer defaults/ranges come from the legacy scoped Web DALI UI.
    // Deep is the one legacy preset selection, not a separate native/BASS
    // algorithm, and it never owns the module switch in Stage 6.
    WebAudioEffectsController controller;
    controller.setBassEnhancerEnabled(false);
    controller.setBassEnhancerFrequencyHz(-99.0);
    controller.setBassEnhancerGainDb(99.0);
    controller.setBassEnhancerHarmonicsPercent(-1.0);
    controller.setBassEnhancerWidth(99.0);
    controller.setBassEnhancerMixPercent(999.0);
    if (controller.bassEnhancerFrequencyHz() != 20.0 || controller.bassEnhancerGainDb() != 18.0
        || controller.bassEnhancerHarmonicsPercent() != 0.0 || controller.bassEnhancerWidth() != 3.0
        || controller.bassEnhancerMixPercent() != 100.0 || controller.bassEnhancerDeep()) return 1;
    controller.setBassEnhancerFrequencyHz(std::numeric_limits<double>::quiet_NaN());
    controller.setBassEnhancerGainDb(std::numeric_limits<double>::infinity());
    controller.setBassEnhancerHarmonicsPercent(std::numeric_limits<double>::quiet_NaN());
    controller.setBassEnhancerWidth(-std::numeric_limits<double>::infinity());
    controller.setBassEnhancerMixPercent(std::numeric_limits<double>::quiet_NaN());
    if (controller.bassEnhancerFrequencyHz() != 80.0 || controller.bassEnhancerGainDb() != 6.0
        || controller.bassEnhancerHarmonicsPercent() != 50.0 || controller.bassEnhancerWidth() != 1.5
        || controller.bassEnhancerMixPercent() != 50.0) return 1;

    const bool globalBefore = controller.enabled();
    const double preampBefore = controller.preampDb();
    const double eqBefore = controller.equalizerBand(9);
    const bool reverbBefore = controller.reverbEnabled();
    const double reverbRoomBefore = controller.reverbRoomSizeMs();
    const bool compressorBefore = controller.compressorEnabled();
    const double compressorThresholdBefore = controller.compressorThresholdDb();
    const bool limiterBefore = controller.limiterEnabled();
    const double limiterCeilingBefore = controller.limiterCeilingDb();
    controller.applyBassEnhancerDeep();
    if (controller.bassEnhancerEnabled() || !controller.bassEnhancerDeep()
        || controller.bassEnhancerFrequencyHz() != 68.0 || controller.bassEnhancerGainDb() != 17.5
        || controller.bassEnhancerHarmonicsPercent() != 14.0 || controller.bassEnhancerWidth() != 1.2
        || controller.bassEnhancerMixPercent() != 82.0) return 1;
    controller.setBassEnhancerMixPercent(70.0);
    if (controller.bassEnhancerDeep() || controller.bassEnhancerEnabled()) return 1;
    controller.applyBassEnhancerDeep();
    controller.setBassEnhancerEnabled(true);
    controller.setBassEnhancerEnabled(false);
    if (controller.bassEnhancerEnabled() || !controller.bassEnhancerDeep()
        || controller.bassEnhancerGainDb() != 17.5 || controller.bassEnhancerMixPercent() != 82.0) return 1;
    controller.setBassEnhancerEnabled(true);
    controller.setEnabled(false);
    controller.resetBassEnhancer();
    if (!controller.bassEnhancerEnabled() || controller.enabled() || controller.bassEnhancerDeep()
        || controller.bassEnhancerFrequencyHz() != 80.0 || controller.bassEnhancerGainDb() != 6.0
        || controller.bassEnhancerHarmonicsPercent() != 50.0 || controller.bassEnhancerWidth() != 1.5
        || controller.bassEnhancerMixPercent() != 50.0
        || preampBefore != controller.preampDb() || eqBefore != controller.equalizerBand(9)
        || reverbBefore != controller.reverbEnabled() || reverbRoomBefore != controller.reverbRoomSizeMs()
        || compressorBefore != controller.compressorEnabled() || compressorThresholdBefore != controller.compressorThresholdDb()
        || limiterBefore != controller.limiterEnabled() || limiterCeilingBefore != controller.limiterCeilingDb()) return 1;
    Q_UNUSED(globalBefore);
    controller.applyBassEnhancerDeep();
  }
  {
    WebAudioEffectsController restored;
    if (restored.enabled() || !restored.bassEnhancerEnabled() || !restored.bassEnhancerDeep()
        || restored.bassEnhancerFrequencyHz() != 68.0 || restored.bassEnhancerGainDb() != 17.5
        || restored.bassEnhancerHarmonicsPercent() != 14.0 || restored.bassEnhancerWidth() != 1.2
        || restored.bassEnhancerMixPercent() != 82.0) return 1;
  }
  {
    // Stage 7 keeps its module switch independent. Presets, manual knob
    // changes, global bypass and reset must never silently own that switch.
    struct Preset { const char *id; double target; double maxGain; const char *speed; };
    const Preset presets[] = {
        {"balanced", -15.0, 10.0, "medium"},
        {"night", -20.0, 16.0, "slow"},
        {"loud", -12.0, 8.0, "fast"},
        {"speech", -14.0, 14.0, "medium"},
    };
    WebAudioEffectsController controller;
    controller.setAutoGainEnabled(false);
    for (const Preset &preset : presets) {
      controller.applyAutoGainPreset(QLatin1String(preset.id));
      if (controller.autoGainEnabled() || controller.autoGainPreset() != QLatin1String(preset.id)
          || controller.autoGainTargetDbfs() != preset.target || controller.autoGainMaxGainDb() != preset.maxGain
          || controller.autoGainSpeed() != QLatin1String(preset.speed)) return 1;
    }
    controller.setAutoGainTargetDbfs(-999.0);
    controller.setAutoGainMaxGainDb(999.0);
    if (controller.autoGainTargetDbfs() != -24.0 || controller.autoGainMaxGainDb() != 24.0) return 1;
    controller.setAutoGainTargetDbfs(999.0);
    controller.setAutoGainMaxGainDb(-999.0);
    if (controller.autoGainTargetDbfs() != 0.0 || controller.autoGainMaxGainDb() != 0.0) return 1;
    controller.setAutoGainTargetDbfs(std::numeric_limits<double>::quiet_NaN());
    controller.setAutoGainMaxGainDb(std::numeric_limits<double>::infinity());
    if (controller.autoGainTargetDbfs() != -14.0 || controller.autoGainMaxGainDb() != 12.0) return 1;

    controller.applyAutoGainPreset(QStringLiteral("night"));
    controller.setAutoGainTargetDbfs(-19.0);
    controller.setAutoGainMaxGainDb(15.0);
    if (controller.autoGainPreset() != QStringLiteral("night") || controller.autoGainSpeed() != QStringLiteral("slow")) return 1;
    controller.setAutoGainEnabled(true);
    controller.setAutoGainEnabled(false);
    if (controller.autoGainEnabled() || controller.autoGainTargetDbfs() != -19.0
        || controller.autoGainMaxGainDb() != 15.0 || controller.autoGainPreset() != QStringLiteral("night")) return 1;
    controller.setAutoGainEnabled(true);

    controller.setEnabled(false);
    controller.setPreampDb(4.0);
    controller.setEqualizerBand(11, -5.0);
    controller.setReverbEnabled(true);
    controller.setReverbRoomSizeMs(1900.0);
    controller.setCompressorEnabled(true);
    controller.applyCompressorPreset(QStringLiteral("punch"));
    controller.setLimiterEnabled(true);
    controller.applyLimiterPreset(QStringLiteral("safe"));
    controller.setBassEnhancerEnabled(true);
    controller.applyBassEnhancerDeep();
    controller.setModuleEnabled(QStringLiteral("truepeak"), true);
    controller.resetAutoGain();
    if (!controller.autoGainEnabled() || controller.enabled() || controller.autoGainTargetDbfs() != -14.0
        || controller.autoGainMaxGainDb() != 12.0 || controller.autoGainSpeed() != QStringLiteral("medium")
        || controller.autoGainPreset() != QStringLiteral("balanced") || controller.preampDb() != 4.0
        || controller.equalizerBand(11) != -5.0 || !controller.reverbEnabled()
        || controller.reverbRoomSizeMs() != 1900.0 || !controller.compressorEnabled()
        || controller.compressorPreset() != QStringLiteral("punch") || !controller.limiterEnabled()
        || controller.limiterPreset() != QStringLiteral("safe") || !controller.bassEnhancerEnabled()
        || !controller.bassEnhancerDeep() || controller.moduleEnabled(QStringLiteral("truepeak"))) return 1;
    controller.applyAutoGainPreset(QStringLiteral("speech"));
    controller.setAutoGainTargetDbfs(-13.0);
    controller.setAutoGainMaxGainDb(13.0);
    controller.resetBassEnhancer();
    if (!controller.autoGainEnabled() || controller.autoGainPreset() != QStringLiteral("speech")
        || controller.autoGainTargetDbfs() != -13.0 || controller.autoGainMaxGainDb() != 13.0
        || controller.autoGainSpeed() != QStringLiteral("medium")) return 1;
  }
  {
    WebAudioEffectsController restored;
    if (restored.enabled() || !restored.autoGainEnabled() || restored.autoGainTargetDbfs() != -13.0
        || restored.autoGainMaxGainDb() != 13.0 || restored.autoGainSpeed() != QStringLiteral("medium")
        || restored.autoGainPreset() != QStringLiteral("speech") || restored.preampDb() != 4.0
        || restored.equalizerBand(11) != -5.0 || !restored.reverbEnabled()
        || restored.reverbRoomSizeMs() != 1900.0 || !restored.compressorEnabled()
        || restored.compressorPreset() != QStringLiteral("punch") || !restored.limiterEnabled()
        || restored.limiterPreset() != QStringLiteral("safe") || !restored.bassEnhancerEnabled()
        || restored.bassEnhancerDeep() || restored.moduleEnabled(QStringLiteral("truepeak"))) return 1;
  }
  {
    const QString generatedPath = QCoreApplication::applicationDirPath()
        + QStringLiteral("/dali/web-dynamic-compressor.generated.js");
    QFile generated(generatedPath);
    if (!generated.open(QIODevice::ReadOnly | QIODevice::Text)) return 1;
    const QByteArray source = generated.readAll();
    if (!source.contains("DynamicsCompressorNode") || !source.contains("GainNode")
        || !source.contains("Web Dynamic Compressor v1")) return 1;
    QFile limiter(QCoreApplication::applicationDirPath() + QStringLiteral("/dali/web-limiter.generated.js"));
    if (!limiter.open(QIODevice::ReadOnly | QIODevice::Text)) return 1;
    const QByteArray limiterSource = limiter.readAll();
    if (!limiterSource.contains("DynamicsCompressorNode") || !limiterSource.contains("Web Limiter v1")) return 1;
    QFile bassEnhancer(QCoreApplication::applicationDirPath() + QStringLiteral("/dali/web-bass-enhancer.generated.js"));
    if (!bassEnhancer.open(QIODevice::ReadOnly | QIODevice::Text)) return 1;
    const QByteArray bassEnhancerSource = bassEnhancer.readAll();
    if (!bassEnhancerSource.contains("Web Bass Enhancer Native Match v1")
        || !bassEnhancerSource.contains("BiquadFilterNode") || !bassEnhancerSource.contains("lowshelf")
        || !bassEnhancerSource.contains("peaking")) return 1;
    QFile autoGain(QCoreApplication::applicationDirPath() + QStringLiteral("/dali/web-auto-gain.generated.js"));
    if (!autoGain.open(QIODevice::ReadOnly | QIODevice::Text)) return 1;
    const QByteArray autoGainSource = autoGain.readAll();
    if (!autoGainSource.contains("Web Auto Gain Normalize v1") || !autoGainSource.contains("GainNode")) return 1;
  }
  {
    WebAudioEffectsController controller;
    controller.setEnabled(true);
    controller.setReverbEnabled(false);
    controller.setCompressorEnabled(false);
    controller.setLimiterEnabled(false);
    controller.setBassEnhancerEnabled(false);
    controller.resetBassEnhancer();
    controller.setAutoGainEnabled(false);
    controller.resetAutoGain();
    AudioEffectsPage page(&controller);
    auto *navigation = page.findChild<QListWidget *>(QStringLiteral("audio-effects-navigation"));
    auto *stack = page.findChild<QStackedWidget *>(QStringLiteral("audio-effects-module-pages"));
    auto *reverbToggle = page.findChild<QCheckBox *>(QStringLiteral("audio-effects-reverb-toggle"));
    auto *compressorToggle = page.findChild<QCheckBox *>(QStringLiteral("audio-effects-compressor-toggle"));
    auto *compressorMeter = page.findChild<QProgressBar *>(QStringLiteral("audio-effects-compressor-meter"));
    auto *limiterToggle = page.findChild<QCheckBox *>(QStringLiteral("audio-effects-limiter-toggle"));
    auto *limiterMeter = page.findChild<QProgressBar *>(QStringLiteral("audio-effects-limiter-meter"));
    auto *bassEnhancerToggle = page.findChild<QCheckBox *>(QStringLiteral("audio-effects-bass-enhancer-toggle"));
    auto *deep = page.findChild<QPushButton *>(QStringLiteral("audio-effects-bass-enhancer-deep"));
    auto *autoGainToggle = page.findChild<QCheckBox *>(QStringLiteral("audio-effects-auto-gain-toggle"));
    if (!navigation || !stack || !reverbToggle || !compressorToggle || !compressorMeter || !limiterToggle || !limiterMeter
        || !bassEnhancerToggle || !deep || !autoGainToggle
        || reverbToggle->text() != QStringLiteral("Etkinleştir")
        || reverbToggle->parentWidget()->objectName() != QStringLiteral("audio-effects-reverb-header")
        || compressorToggle->text() != QStringLiteral("Etkinleştir")
        || compressorToggle->parentWidget()->objectName() != QStringLiteral("audio-effects-compressor-header")
        || limiterToggle->text() != QStringLiteral("Etkinleştir")
        || limiterToggle->parentWidget()->objectName() != QStringLiteral("audio-effects-limiter-header")
        || bassEnhancerToggle->text() != QStringLiteral("Etkinleştir")
        || bassEnhancerToggle->parentWidget()->objectName() != QStringLiteral("audio-effects-bass-enhancer-header")
        || autoGainToggle->text() != QStringLiteral("Etkinleştir")
        || autoGainToggle->parentWidget()->objectName() != QStringLiteral("audio-effects-auto-gain-header")
        || stack->count() != 15 || navigation->count() != 15) return 1;
    auto *youtubeProfile = page.findChild<QComboBox *>(QStringLiteral("audio-effects-site-profile-youtube"));
    auto *tiktokProfile = page.findChild<QComboBox *>(QStringLiteral("audio-effects-site-profile-tiktok"));
    if (!youtubeProfile || !tiktokProfile || youtubeProfile->count() != 5
        || youtubeProfile->currentData().toString() != QStringLiteral("general")) return 1;
    auto *dialogueToggle = page.findChild<QCheckBox *>(QStringLiteral("audio-effects-dialogue-toggle"));
    const QList<QDial *> dialogueDials = page.findChildren<QDial *>(QStringLiteral("audio-effects-dialogue-dial"));
    if (!dialogueToggle || dialogueToggle->isChecked() || dialogueDials.size() != 1
        || dialogueToggle->parentWidget()->objectName() != QStringLiteral("audio-effects-dialogue-header")
        || stack->widget(page.moduleRow("dialogue"))->findChild<QCheckBox *>(QStringLiteral("audio-effects-dialogue-toggle")) != dialogueToggle)
      return 1;
    auto *levellingToggle = page.findChild<QCheckBox *>(QStringLiteral("audio-effects-levelling-toggle"));
    const QList<QDial *> levellingDials = page.findChildren<QDial *>(QStringLiteral("audio-effects-levelling-dial"));
    if (!levellingToggle || levellingToggle->isChecked() || levellingDials.size() != 2
        || levellingToggle->parentWidget()->objectName() != QStringLiteral("audio-effects-levelling-header")
        || stack->widget(page.moduleRow("levelling"))->findChild<QCheckBox *>(QStringLiteral("audio-effects-levelling-toggle")) != levellingToggle)
      return 1;
    auto *exciterToggle = page.findChild<QCheckBox *>(QStringLiteral("audio-effects-exciter-toggle"));
    const QList<QDial *> exciterDials = page.findChildren<QDial *>(QStringLiteral("audio-effects-exciter-dial"));
    if (!exciterToggle || exciterToggle->isChecked() || exciterDials.size() != 3
        || exciterToggle->parentWidget()->objectName() != QStringLiteral("audio-effects-exciter-header")
        || stack->widget(page.moduleRow("exciter"))->findChild<QCheckBox *>(QStringLiteral("audio-effects-exciter-toggle")) != exciterToggle)
      return 1;
    auto *nightToggle = page.findChild<QCheckBox *>(QStringLiteral("audio-effects-night-toggle"));
    const QList<QDial *> nightDials = page.findChildren<QDial *>(QStringLiteral("audio-effects-night-dial"));
    if (!nightToggle || nightToggle->isChecked() || nightDials.size() != 1
        || nightToggle->parentWidget()->objectName() != QStringLiteral("audio-effects-night-header")
        || stack->widget(page.moduleRow("levelling"))->findChild<QCheckBox *>(QStringLiteral("audio-effects-night-toggle")) != nightToggle)
      return 1;
    auto *loudnessToggle = page.findChild<QCheckBox *>(QStringLiteral("audio-effects-loudness-toggle"));
    auto *loudnessDial = page.findChild<QDial *>(QStringLiteral("audio-effects-loudness-dial"));
    if (!loudnessToggle || loudnessToggle->isChecked() || !loudnessDial || loudnessDial->value() != 50
        || stack->widget(page.moduleRow("levelling"))->findChild<QCheckBox *>(QStringLiteral("audio-effects-loudness-toggle")) != loudnessToggle)
      return 1;
    {
      // A click must leave the switch clean; keyboard focus still shows the ring.
      QWidget host;
      auto *toggle = new GlowToggleSwitch(QStringLiteral("Test"), &host);
      auto *other = new QPushButton(&host);
      other->move(0, 60);
      host.resize(200, 100);
      host.show();
      host.activateWindow();
      app.processEvents();
      other->setFocus();
      const QImage idle = toggle->grab().toImage();
      toggle->setFocus(Qt::MouseFocusReason);
      if (!toggle->hasFocus() || toggle->grab().toImage() != idle) return 1;
      other->setFocus();
      toggle->setFocus(Qt::TabFocusReason);
      if (!toggle->hasFocus() || toggle->grab().toImage() == idle) return 1;
    }
    loudnessDial->setValue(80);
    loudnessToggle->setChecked(true);
    if (!controller.loudnessEnabled() || controller.loudnessStrengthPercent() != 80.0) return 1;
    loudnessToggle->setChecked(false);
    controller.resetLoudness();
    auto *crossfeedToggle = page.findChild<QCheckBox *>(QStringLiteral("audio-effects-crossfeed-toggle"));
    const QList<QDial *> crossfeedDials = page.findChildren<QDial *>(QStringLiteral("audio-effects-crossfeed-dial"));
    if (!crossfeedToggle || crossfeedToggle->isChecked() || crossfeedDials.size() != 3
        || crossfeedToggle->parentWidget()->objectName() != QStringLiteral("audio-effects-crossfeed-header")
        || stack->widget(page.moduleRow("crossfeed"))->findChild<QCheckBox *>(QStringLiteral("audio-effects-crossfeed-toggle")) != crossfeedToggle)
      return 1;
    if (stack->widget(page.moduleRow("output"))->findChild<QCheckBox *>() || stack->widget(page.moduleRow("eq32"))->findChild<QCheckBox *>()) return 1;
    if (stack->widget(page.moduleRow("reverb"))->findChild<QCheckBox *>(QStringLiteral("audio-effects-reverb-toggle")) != reverbToggle) return 1;
    if (stack->widget(page.moduleRow("compressor"))->findChild<QCheckBox *>(QStringLiteral("audio-effects-compressor-toggle")) != compressorToggle) return 1;
    if (stack->widget(page.moduleRow("limiter"))->findChild<QCheckBox *>(QStringLiteral("audio-effects-limiter-toggle")) != limiterToggle) return 1;
    if (stack->widget(page.moduleRow("bassboost"))->findChild<QCheckBox *>(QStringLiteral("audio-effects-bass-enhancer-toggle")) != bassEnhancerToggle) return 1;
    if (stack->widget(page.moduleRow("autogain"))->findChild<QCheckBox *>(QStringLiteral("audio-effects-auto-gain-toggle")) != autoGainToggle) return 1;
    const QList<QCheckBox *> moduleToggles = page.findChildren<QCheckBox *>(QStringLiteral("audio-effects-module-toggle"));
    const QList<QDial *> compressorDials = page.findChildren<QDial *>(QStringLiteral("audio-effects-compressor-dial"));
    const QList<QPushButton *> compressorPresets = page.findChildren<QPushButton *>(QStringLiteral("audio-effects-compressor-preset"));
    const QList<QDial *> limiterDials = page.findChildren<QDial *>(QStringLiteral("audio-effects-limiter-dial"));
    const QList<QPushButton *> limiterPresets = page.findChildren<QPushButton *>(QStringLiteral("audio-effects-limiter-preset"));
    const QList<QDial *> bassEnhancerDials = page.findChildren<QDial *>(QStringLiteral("audio-effects-bass-enhancer-dial"));
    const QList<QDial *> autoGainDials = page.findChildren<QDial *>(QStringLiteral("audio-effects-auto-gain-dial"));
    const QList<QPushButton *> autoGainPresets = page.findChildren<QPushButton *>(QStringLiteral("audio-effects-auto-gain-preset"));
    if (!moduleToggles.isEmpty() || compressorDials.size() != 6 || compressorPresets.size() != 5
        || limiterDials.size() != 4 || limiterPresets.size() != 5
        || bassEnhancerDials.size() != 5 || autoGainDials.size() != 2 || autoGainPresets.size() != 4
        || compressorMeter->minimum() != 0 || compressorMeter->maximum() != 240) return 1;
    QDial *threshold = nullptr;
    QDial *ratio = nullptr;
    QDial *attack = nullptr;
    QDial *release = nullptr;
    QDial *makeup = nullptr;
    QDial *knee = nullptr;
    for (QDial *dial : compressorDials) {
      if (dial->accessibleName() == QStringLiteral("Threshold")) threshold = dial;
      else if (dial->accessibleName() == QStringLiteral("Ratio")) ratio = dial;
      else if (dial->accessibleName() == QStringLiteral("Attack")) attack = dial;
      else if (dial->accessibleName() == QStringLiteral("Release")) release = dial;
      else if (dial->accessibleName() == QStringLiteral("Makeup Gain")) makeup = dial;
      else if (dial->accessibleName() == QStringLiteral("Knee")) knee = dial;
    }
    if (!threshold || !ratio || !attack || !release || !makeup || !knee
        || threshold->minimum() != -600 || threshold->maximum() != 0 || threshold->singleStep() != 10
        || ratio->minimum() != 10 || ratio->maximum() != 200 || ratio->singleStep() != 10
        || attack->minimum() != 1 || attack->maximum() != 1000 || attack->singleStep() != 10
        || release->minimum() != 100 || release->maximum() != 10000 || release->singleStep() != 10
        || makeup->minimum() != -120 || makeup->maximum() != 240 || makeup->singleStep() != 10
        || knee->minimum() != 0 || knee->maximum() != 100 || knee->singleStep() != 10) return 1;
    QDial *ceiling = nullptr;
    QDial *limiterRelease = nullptr;
    QDial *lookahead = nullptr;
    QDial *gain = nullptr;
    for (QDial *dial : limiterDials) {
      if (dial->accessibleName() == QStringLiteral("Ceiling")) ceiling = dial;
      else if (dial->accessibleName() == QStringLiteral("Release")) limiterRelease = dial;
      else if (dial->accessibleName() == QStringLiteral("Lookahead")) lookahead = dial;
      else if (dial->accessibleName() == QStringLiteral("Gain")) gain = dial;
    }
    if (!ceiling || !limiterRelease || !lookahead || !gain
        || ceiling->minimum() != -120 || ceiling->maximum() != 0 || ceiling->singleStep() != 1
        || limiterRelease->minimum() != 10 || limiterRelease->maximum() != 500 || limiterRelease->singleStep() != 1
        || lookahead->minimum() != 0 || lookahead->maximum() != 20 || lookahead->singleStep() != 1
        || gain->minimum() != -12 || gain->maximum() != 12 || gain->singleStep() != 1
        || limiterMeter->minimum() != 0 || limiterMeter->maximum() != 200) return 1;
    QDial *bassFrequency = nullptr;
    QDial *bassGain = nullptr;
    QDial *bassHarmonics = nullptr;
    QDial *bassWidth = nullptr;
    QDial *bassMix = nullptr;
    for (QDial *dial : bassEnhancerDials) {
      if (dial->accessibleName() == QStringLiteral("Frequency")) bassFrequency = dial;
      else if (dial->accessibleName() == QStringLiteral("Gain")) bassGain = dial;
      else if (dial->accessibleName() == QStringLiteral("Harmonics")) bassHarmonics = dial;
      else if (dial->accessibleName() == QStringLiteral("Width")) bassWidth = dial;
      else if (dial->accessibleName() == QStringLiteral("Mix")) bassMix = dial;
    }
    if (!bassFrequency || !bassGain || !bassHarmonics || !bassWidth || !bassMix
        || bassFrequency->minimum() != 200 || bassFrequency->maximum() != 1200 || bassFrequency->singleStep() != 10
        || bassGain->minimum() != 0 || bassGain->maximum() != 180 || bassGain->singleStep() != 10
        || bassHarmonics->minimum() != 0 || bassHarmonics->maximum() != 1000 || bassHarmonics->singleStep() != 10
        || bassWidth->minimum() != 5 || bassWidth->maximum() != 30 || bassWidth->singleStep() != 1
        || bassMix->minimum() != 0 || bassMix->maximum() != 1000 || bassMix->singleStep() != 10) return 1;
    QDial *autoTarget = nullptr;
    QDial *autoMaxGain = nullptr;
    for (QDial *dial : autoGainDials) {
      if (dial->accessibleName() == QStringLiteral("Target Level")) autoTarget = dial;
      else if (dial->accessibleName() == QStringLiteral("Max Gain")) autoMaxGain = dial;
    }
    if (!autoTarget || !autoMaxGain || autoTarget->minimum() != -240 || autoTarget->maximum() != 0
        || autoTarget->singleStep() != 10 || autoMaxGain->minimum() != 0 || autoMaxGain->maximum() != 240
        || autoMaxGain->singleStep() != 10) return 1;
    navigation->setCurrentRow(page.moduleRow("reverb"));
    if (stack->currentIndex() != page.moduleRow("reverb") || reverbToggle->isChecked()) return 1;
    reverbToggle->click();
    if (!controller.reverbEnabled() || !reverbToggle->isChecked()) return 1;
    navigation->setCurrentRow(page.moduleRow("compressor"));
    navigation->setCurrentRow(page.moduleRow("reverb"));
    if (stack->currentIndex() != page.moduleRow("reverb") || !controller.reverbEnabled() || !reverbToggle->isChecked()) return 1;
    QPushButton *cathedral = nullptr;
    for (QPushButton *button : page.findChildren<QPushButton *>(QStringLiteral("audio-effects-reverb-preset"))) {
      if (button->property("presetId").toString() == QStringLiteral("cathedral")) cathedral = button;
    }
    QPushButton *reset = nullptr;
    for (QPushButton *button : page.findChildren<QPushButton *>(QStringLiteral("audio-effects-reset"))) {
      if (button->accessibleName() == QStringLiteral("Reverb Sıfırla")) reset = button;
    }
    if (!cathedral || !reset) return 1;
    cathedral->click();
    if (!controller.reverbEnabled() || controller.reverbPreset() != QStringLiteral("cathedral")) return 1;
    reset->click();
    if (!controller.reverbEnabled() || !controller.reverbPreset().isEmpty() || controller.reverbRoomSizeMs() != 1000.0) return 1;

    navigation->setCurrentRow(page.moduleRow("compressor"));
    QPushButton *vocal = nullptr;
    QPushButton *compressorReset = nullptr;
    for (QPushButton *button : compressorPresets) {
      if (button->property("presetId").toString() == QStringLiteral("vocal")) vocal = button;
    }
    for (QPushButton *button : page.findChildren<QPushButton *>(QStringLiteral("audio-effects-reset"))) {
      if (button->accessibleName() == QStringLiteral("Dinamik Kompresör Sıfırla")) compressorReset = button;
    }
    if (!vocal || !compressorReset || compressorToggle->isChecked()) return 1;
    vocal->click();
    if (controller.compressorEnabled() || controller.compressorPreset() != QStringLiteral("vocal")) return 1;
    compressorToggle->click();
    if (!controller.compressorEnabled() || !compressorToggle->isChecked()) return 1;
    compressorReset->click();
    if (!controller.compressorEnabled() || controller.compressorThresholdDb() != -20.0
        || !controller.compressorPreset().isEmpty()) return 1;
    navigation->setCurrentRow(page.moduleRow("reverb"));
    navigation->setCurrentRow(page.moduleRow("eq32"));
    navigation->setCurrentRow(page.moduleRow("compressor"));
    if (!controller.compressorEnabled() || !compressorToggle->isChecked() || stack->currentIndex() != page.moduleRow("compressor")) return 1;

    navigation->setCurrentRow(page.moduleRow("limiter"));
    QPushButton *streaming = nullptr;
    QPushButton *limiterReset = nullptr;
    for (QPushButton *button : limiterPresets) {
      if (button->property("presetId").toString() == QStringLiteral("streaming")) streaming = button;
    }
    for (QPushButton *button : page.findChildren<QPushButton *>(QStringLiteral("audio-effects-reset"))) {
      if (button->accessibleName() == QStringLiteral("Limiter Sıfırla")) limiterReset = button;
    }
    if (!streaming || !limiterReset || limiterToggle->isChecked()) return 1;
    streaming->click();
    if (controller.limiterEnabled() || controller.limiterPreset() != QStringLiteral("streaming")
        || controller.limiterCeilingDb() != -1.0 || controller.limiterLookaheadMs() != 6.0) return 1;
    limiterToggle->click();
    if (!controller.limiterEnabled() || !limiterToggle->isChecked() || !controller.compressorEnabled()) return 1;
    limiterReset->click();
    if (!controller.limiterEnabled() || controller.limiterCeilingDb() != -0.3
        || controller.limiterReleaseMs() != 50.0 || controller.limiterLookaheadMs() != 5.0
        || controller.limiterGainDb() != 0.0 || !controller.limiterPreset().isEmpty()
        || !controller.compressorEnabled() || !controller.reverbEnabled()) return 1;
    navigation->setCurrentRow(page.moduleRow("compressor"));
    navigation->setCurrentRow(page.moduleRow("reverb"));
    navigation->setCurrentRow(page.moduleRow("eq32"));
    navigation->setCurrentRow(page.moduleRow("limiter"));
    if (stack->currentIndex() != page.moduleRow("limiter") || !controller.limiterEnabled() || !limiterToggle->isChecked()
        || controller.limiterCeilingDb() != -0.3) return 1;

    navigation->setCurrentRow(page.moduleRow("bassboost"));
    if (stack->currentIndex() != page.moduleRow("bassboost") || bassEnhancerToggle->isChecked() || controller.bassEnhancerEnabled()) return 1;
    deep->click();
    if (controller.bassEnhancerEnabled() || !controller.bassEnhancerDeep()
        || controller.bassEnhancerFrequencyHz() != 68.0 || controller.bassEnhancerGainDb() != 17.5
        || controller.bassEnhancerMixPercent() != 82.0) return 1;
    bassEnhancerToggle->click();
    if (!controller.bassEnhancerEnabled() || !bassEnhancerToggle->isChecked()
        || !controller.limiterEnabled() || !controller.compressorEnabled() || !controller.reverbEnabled()) return 1;
    QPushButton *bassReset = nullptr;
    for (QPushButton *button : page.findChildren<QPushButton *>(QStringLiteral("audio-effects-reset"))) {
      if (button->accessibleName() == QStringLiteral("Bas Güçlendirici Sıfırla")) bassReset = button;
    }
    if (!bassReset) return 1;
    bassReset->click();
    if (!controller.bassEnhancerEnabled() || controller.bassEnhancerDeep()
        || controller.bassEnhancerFrequencyHz() != 80.0 || controller.bassEnhancerGainDb() != 6.0
        || controller.bassEnhancerHarmonicsPercent() != 50.0 || controller.bassEnhancerWidth() != 1.5
        || controller.bassEnhancerMixPercent() != 50.0
        || !controller.limiterEnabled() || !controller.compressorEnabled() || !controller.reverbEnabled()) return 1;
    navigation->setCurrentRow(page.moduleRow("limiter"));
    navigation->setCurrentRow(page.moduleRow("compressor"));
    navigation->setCurrentRow(page.moduleRow("reverb"));
    navigation->setCurrentRow(page.moduleRow("eq32"));
    navigation->setCurrentRow(page.moduleRow("bassboost"));
    if (stack->currentIndex() != page.moduleRow("bassboost") || !controller.bassEnhancerEnabled() || !bassEnhancerToggle->isChecked()) return 1;

    navigation->setCurrentRow(page.moduleRow("autogain"));
    if (stack->currentIndex() != page.moduleRow("autogain") || autoGainToggle->isChecked() || controller.autoGainEnabled()) return 1;
    QPushButton *night = nullptr;
    QPushButton *autoGainReset = nullptr;
    for (QPushButton *button : autoGainPresets) {
      if (button->property("presetId").toString() == QStringLiteral("night")) night = button;
    }
    for (QPushButton *button : page.findChildren<QPushButton *>(QStringLiteral("audio-effects-reset"))) {
      if (button->accessibleName() == QStringLiteral("Auto Gain / Normalize Sıfırla")) autoGainReset = button;
    }
    if (!night || !autoGainReset) return 1;
    night->click();
    if (controller.autoGainEnabled() || controller.autoGainPreset() != QStringLiteral("night")
        || controller.autoGainTargetDbfs() != -20.0 || controller.autoGainMaxGainDb() != 16.0
        || controller.autoGainSpeed() != QStringLiteral("slow")) return 1;
    autoTarget->setValue(-190);
    if (controller.autoGainTargetDbfs() != -19.0 || controller.autoGainPreset() != QStringLiteral("night")
        || controller.autoGainSpeed() != QStringLiteral("slow")) return 1;
    autoGainToggle->click();
    if (!controller.autoGainEnabled() || !autoGainToggle->isChecked()) return 1;
    autoGainReset->click();
    if (!controller.autoGainEnabled() || controller.autoGainTargetDbfs() != -14.0
        || controller.autoGainMaxGainDb() != 12.0 || controller.autoGainPreset() != QStringLiteral("balanced")
        || controller.autoGainSpeed() != QStringLiteral("medium") || !controller.bassEnhancerEnabled()
        || !controller.limiterEnabled() || !controller.compressorEnabled() || !controller.reverbEnabled()) return 1;
    navigation->setCurrentRow(page.moduleRow("bassboost"));
    navigation->setCurrentRow(page.moduleRow("limiter"));
    navigation->setCurrentRow(page.moduleRow("compressor"));
    navigation->setCurrentRow(page.moduleRow("autogain"));
    if (stack->currentIndex() != page.moduleRow("autogain") || !controller.autoGainEnabled() || !autoGainToggle->isChecked()
        || controller.autoGainTargetDbfs() != -14.0 || controller.autoGainMaxGainDb() != 12.0
        || controller.autoGainPreset() != QStringLiteral("balanced")) return 1;

    // Crossfeed page: the switch and the three dials drive the controller.
    {
      // Parametric EQ: six rows of Freq / Gain / Q side by side, 18 dials.
      const auto settle = [&app] {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 200) app.processEvents(QEventLoop::AllEvents, 20);
      };
      page.resize(1280, 900);
      page.show();
      navigation->setCurrentRow(page.moduleRow("peq"));
      settle();
      QWidget *peqPage = stack->widget(page.moduleRow("peq"));
      auto *peqToggle = peqPage->findChild<QCheckBox *>(QStringLiteral("audio-effects-peq-toggle"));
      const QList<QComboBox *> types = peqPage->findChildren<QComboBox *>(QStringLiteral("audio-effects-peq-type"));
      const QList<QDial *> dials = peqPage->findChildren<QDial *>(QStringLiteral("audio-effects-peq-dial"));
      const QList<QPushButton *> presets = peqPage->findChildren<QPushButton *>(QStringLiteral("audio-effects-peq-preset"));
      auto *peqReset = peqPage->findChild<QPushButton *>(QStringLiteral("audio-effects-reset"));
      if (!peqToggle || peqToggle->isChecked() || types.size() != 6 || dials.size() != 18 || presets.size() != 6
          || !peqReset) return 1;
      const auto at = [peqPage](QWidget *widget) { return widget->mapTo(peqPage, QPoint(0, 0)); };
      for (int band = 0; band < 6; ++band) {
        QDial *freq = dials[band * 3], *gain = dials[band * 3 + 1], *q = dials[band * 3 + 2];
        if (at(freq).y() != at(gain).y() || at(gain).y() != at(q).y()) return 1;
        if (at(freq).x() >= at(gain).x() || at(gain).x() >= at(q).x()) return 1;
        if (band > 0 && at(freq).y() <= at(dials[(band - 1) * 3]).y()) return 1;
        if (types[band]->count() != 7) return 1;
      }
      // A control with no audible effect for the chosen type is switched off.
      if (types[0]->currentIndex() != 1 || !dials[1]->isEnabled() || dials[2]->isEnabled()) return 1;
      if (!dials[4]->isEnabled() || !dials[5]->isEnabled()) return 1;
      types[1]->setCurrentIndex(3);
      settle();
      if (controller.parametricBand(1).type != 3 || dials[4]->isEnabled() || !dials[5]->isEnabled()) return 1;

      presets[1]->click();
      settle();
      if (!controller.parametricEnabled() || !peqToggle->isChecked()
          || controller.parametricPreset() != QStringLiteral("bass") || !presets[1]->isChecked()) return 1;
      if (dials[0]->value() != 127 || dials[1]->value() != 74 || dials[2]->value() != 68) return 1;
      dials[1]->setValue(-30);
      settle();
      if (controller.parametricBand(0).gainDb != -3.0 || controller.parametricBand(0).freqHz != 48.0
          || controller.parametricBand(0).q != 0.68 || presets[1]->isChecked()) return 1;
      dials[0]->setValue(1000);
      dials[2]->setEnabled(true);
      dials[3]->setValue(0);
      settle();
      if (controller.parametricBand(0).freqHz != 20000.0 || controller.parametricBand(1).freqHz != 20.0) return 1;
      peqReset->click();
      settle();
      if (!controller.parametricEnabled() || controller.parametricBand(0).freqHz != 60.0
          || controller.parametricBand(1).type != 0 || types[1]->currentIndex() != 0) return 1;
      controller.setParametricEnabled(false);
    }
    {
      // Every button that sets the dials carries a picture; reset and the preset browser look different.
      const char *groups[] = {"audio-effects-reverb-preset", "audio-effects-compressor-preset",
                              "audio-effects-limiter-preset", "audio-effects-auto-gain-preset",
                              "audio-effects-peq-preset", "audio-effects-bass-enhancer-deep"};
      const int expected[] = {10, 5, 5, 4, 6, 1};
      for (int group = 0; group < 6; ++group) {
        const QList<QPushButton *> buttons = page.findChildren<QPushButton *>(QString::fromLatin1(groups[group]));
        if (buttons.size() != expected[group]) return 1;
        for (QPushButton *button : buttons)
          if (button->icon().pixmap(18, 18).isNull()) return 1;
      }
      if (!page.findChild<QPushButton *>(QStringLiteral("audio-effects-presets-browser"))) return 1;
    }
    navigation->setCurrentRow(page.moduleRow("crossfeed"));
    crossfeedToggle->click();
    crossfeedDials[0]->setValue(60);    // level, percent
    crossfeedDials[1]->setValue(8);     // delay, tenths of a millisecond
    crossfeedDials[2]->setValue(1200);  // cutoff, Hz
    if (stack->currentIndex() != page.moduleRow("crossfeed") || !controller.crossfeedEnabled() || controller.crossfeedLevelPercent() != 60.0
        || controller.crossfeedDelayMs() != 0.8 || controller.crossfeedCutoffHz() != 1200.0) return 1;
    auto *crossfeedReset = stack->widget(page.moduleRow("crossfeed"))->findChild<QPushButton *>(QStringLiteral("audio-effects-reset"));
    if (!crossfeedReset) return 1;
    crossfeedReset->click();
    if (!controller.crossfeedEnabled() || controller.crossfeedLevelPercent() != 30.0
        || controller.crossfeedDelayMs() != 0.3 || controller.crossfeedCutoffHz() != 700.0) return 1;
    controller.setCrossfeedEnabled(false);

    // Exciter page: the switch and the three dials drive the controller.
    navigation->setCurrentRow(page.moduleRow("exciter"));
    exciterToggle->click();
    exciterDials[0]->setValue(70);    // amount, percent
    exciterDials[1]->setValue(4500);  // frequency, Hz
    exciterDials[2]->setValue(20);    // mix, percent
    if (stack->currentIndex() != page.moduleRow("exciter") || !controller.exciterEnabled() || controller.exciterAmountPercent() != 70.0
        || controller.exciterFrequencyHz() != 4500.0 || controller.exciterMixPercent() != 20.0) return 1;
    auto *exciterReset = stack->widget(page.moduleRow("exciter"))->findChild<QPushButton *>(QStringLiteral("audio-effects-reset"));
    if (!exciterReset) return 1;
    exciterReset->click();
    if (!controller.exciterEnabled() || controller.exciterAmountPercent() != 40.0
        || controller.exciterFrequencyHz() != 3000.0 || controller.exciterMixPercent() != 30.0) return 1;
    controller.setExciterEnabled(false);

    // Levelling page: the switch and the two dials drive the controller.
    navigation->setCurrentRow(page.moduleRow("levelling"));
    levellingToggle->click();
    levellingDials[0]->setValue(-20);  // target, dB
    levellingDials[1]->setValue(6);    // maximum boost, dB
    if (stack->currentIndex() != page.moduleRow("levelling") || !controller.levellingEnabled() || controller.levellingTargetDb() != -20.0
        || controller.levellingMaxGainDb() != 6.0) return 1;
    auto *levellingReset = stack->widget(page.moduleRow("levelling"))->findChild<QPushButton *>(QStringLiteral("audio-effects-reset"));
    if (!levellingReset) return 1;
    levellingReset->click();
    if (!controller.levellingEnabled() || controller.levellingTargetDb() != -16.0
        || controller.levellingMaxGainDb() != 12.0) return 1;
    controller.setLevellingEnabled(false);

    // The night card on the same page.
    nightToggle->click();
    nightDials[0]->setValue(80);  // strength, percent
    if (!controller.nightEnabled() || controller.levellingEnabled() || controller.nightStrengthPercent() != 80.0) return 1;
    const QList<QPushButton *> resets = stack->widget(page.moduleRow("levelling"))->findChildren<QPushButton *>(QStringLiteral("audio-effects-reset"));
    if (resets.size() != 3) return 1;  // levelling, night, quiet listening
    resets[1]->click();
    if (!controller.nightEnabled() || controller.nightStrengthPercent() != 50.0) return 1;
    controller.setNightEnabled(false);
    {
      // The bottom reset puts the quiet-listening dial itself back, not only the value.
      const auto settle = [&app] {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 200) app.processEvents(QEventLoop::AllEvents, 20);
      };
      auto *quietDial = page.findChild<QDial *>(QStringLiteral("audio-effects-loudness-dial"));
      quietDial->setValue(100);
      settle();
      resets[2]->click();
      settle();
      if (controller.loudnessStrengthPercent() != 50.0 || quietDial->value() != 50) return 1;

      // Levelling, night and quiet listening stand side by side, dials on one line.
      QWidget *levelPage = stack->widget(page.moduleRow("levelling"));
      const auto at = [levelPage](QWidget *widget) { return widget->mapTo(levelPage, QPoint(0, 0)); };
      QWidget *headers[3];
      const char *names[] = {"audio-effects-levelling-header", "audio-effects-night-header",
                             "audio-effects-loudness-header"};
      for (int column = 0; column < 3; ++column) {
        headers[column] = levelPage->findChild<QWidget *>(QString::fromLatin1(names[column]));
        if (!headers[column]) return 1;
      }
      QDial *first = levelPage->findChild<QDial *>(QStringLiteral("audio-effects-levelling-dial"));
      QDial *night = levelPage->findChild<QDial *>(QStringLiteral("audio-effects-night-dial"));
      if (!first || !night) return 1;
      if (at(headers[0]).y() != at(headers[1]).y() || at(headers[1]).y() != at(headers[2]).y()) return 1;
      if (at(headers[0]).x() >= at(headers[1]).x() || at(headers[1]).x() >= at(headers[2]).x()) return 1;
      if (at(first).y() != at(night).y() || at(night).y() != at(quietDial).y()) return 1;
      if (at(first).x() >= at(night).x() || at(night).x() >= at(quietDial).x()) return 1;
      if (at(resets[0]).y() != at(resets[1]).y() || at(resets[1]).y() != at(resets[2]).y()) return 1;
    }

    // Dialogue page: the switch and the strength dial drive the controller.
    navigation->setCurrentRow(page.moduleRow("dialogue"));
    dialogueToggle->click();
    dialogueDials[0]->setValue(75);  // strength, percent
    if (stack->currentIndex() != page.moduleRow("dialogue") || !controller.dialogueEnabled() || controller.dialogueStrengthPercent() != 75.0)
      return 1;
    auto *dialogueReset = stack->widget(page.moduleRow("dialogue"))->findChild<QPushButton *>(QStringLiteral("audio-effects-reset"));
    if (!dialogueReset) return 1;
    dialogueReset->click();
    if (!controller.dialogueEnabled() || controller.dialogueStrengthPercent() != 50.0) return 1;
    controller.setDialogueEnabled(false);

    // Site profiles page: each list drives its own site; one button resets all.
    navigation->setCurrentRow(page.moduleRow("siteprofiles"));
    youtubeProfile->setCurrentIndex(youtubeProfile->findData(QStringLiteral("film")));
    tiktokProfile->setCurrentIndex(tiktokProfile->findData(QStringLiteral("off")));
    if (stack->currentIndex() != page.moduleRow("siteprofiles") || controller.siteProfile(QStringLiteral("youtube")) != QStringLiteral("film")
        || controller.siteProfile(QStringLiteral("tiktok")) != QStringLiteral("off")) return 1;
    // Icons come from the browser's provider; without one a letter tile shows.
    auto *youtubeIcon = page.findChild<QLabel *>(QStringLiteral("audio-effects-site-icon-youtube"));
    if (!youtubeIcon || youtubeIcon->pixmap().isNull()) return 1;
    page.setSiteIconProvider([](const QUrl &url) {
      if (!url.host().endsWith(QStringLiteral("youtube.com"))) return QIcon();
      QPixmap red(20, 20);
      red.fill(Qt::red);
      return QIcon(red);
    });
    if (youtubeIcon->pixmap().toImage().pixelColor(10, 10) != QColor(Qt::red)) return 1;
    // Adding and removing the user's own site.
    const auto settle = [](const std::function<bool()> &done) {
      QElapsedTimer timer;
      timer.start();
      while (!done() && timer.elapsed() < 2000) {
        QApplication::processEvents(QEventLoop::AllEvents, 10);
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
      }
      return done();
    };
    auto *siteInput = page.findChild<QLineEdit *>(QStringLiteral("audio-effects-site-input"));
    auto *siteAdd = page.findChild<QPushButton *>(QStringLiteral("audio-effects-site-add"));
    auto *siteError = page.findChild<QLabel *>(QStringLiteral("audio-effects-site-error"));
    if (!siteInput || !siteAdd || !siteError) return 1;
    siteInput->setText(QStringLiteral("localhost"));
    siteAdd->click();
    if (siteError->text().isEmpty() || !controller.customSites().isEmpty()) return 1;
    const QString invalidMessage = siteError->text();
    // A built-in site itself names the row that already covers it.
    siteInput->setText(QStringLiteral("https://www.youtube.com/"));
    siteAdd->click();
    if (!siteError->text().contains(QStringLiteral("YouTube")) || siteError->text() == invalidMessage) return 1;
    siteInput->setText(QStringLiteral("https://www.dizi.example/izle"));
    siteAdd->click();
    const QString row = QStringLiteral("audio-effects-site-profile-dizi.example");
    if (!siteError->text().isEmpty() || !siteInput->text().isEmpty()
        || !settle([&] { return page.findChild<QComboBox *>(row) != nullptr; })) return 1;
    auto *siteRemove = page.findChild<QPushButton *>(QStringLiteral("audio-effects-site-remove-dizi.example"));
    if (!siteRemove) return 1;
    siteRemove->click();
    if (!controller.customSites().isEmpty() || !settle([&] { return page.findChild<QComboBox *>(row) == nullptr; }))
      return 1;
    youtubeProfile = page.findChild<QComboBox *>(QStringLiteral("audio-effects-site-profile-youtube"));
    tiktokProfile = page.findChild<QComboBox *>(QStringLiteral("audio-effects-site-profile-tiktok"));
    if (!youtubeProfile || !tiktokProfile) return 1;
    auto *profilesReset = stack->widget(page.moduleRow("siteprofiles"))->findChild<QPushButton *>(QStringLiteral("audio-effects-reset"));
    if (!profilesReset) return 1;
    profilesReset->click();
    // The page refreshes from the controller after a short coalescing delay.
    QElapsedTimer sync;
    sync.start();
    while (youtubeProfile->currentData().toString() != QStringLiteral("general") && sync.elapsed() < 2000)
      QApplication::processEvents(QEventLoop::AllEvents, 10);
    if (controller.siteProfile(QStringLiteral("youtube")) != QStringLiteral("general")
        || youtubeProfile->currentData().toString() != QStringLiteral("general")) return 1;
  }
  {
    // EQ preset browsing is transactional: live preview cannot leak into the
    // persisted 32-band state, while commit must survive reconstruction.
    WebAudioEffectsController controller;
    QVector<double> original(32, 0.0);
    original[0] = 2.0; original[17] = -3.5; original[31] = 4.0;
    controller.commitEqualizerBands(original);
    QVector<double> candidate(32, 0.0);
    candidate[0] = -24.0; candidate[17] = 6.25; candidate[31] = 24.0;
    controller.previewEqualizerBands(candidate);
    if (controller.equalizerBand(0) != -12.0 || controller.equalizerBand(17) != 6.25 || controller.equalizerBand(31) != 12.0) return 1;
    QSettings settings;
    if (settings.value(QStringLiteral("audioEffects/web/equalizer/band0")).toDouble() != 2.0
        || settings.value(QStringLiteral("audioEffects/web/equalizer/band17")).toDouble() != -3.5
        || settings.value(QStringLiteral("audioEffects/web/equalizer/band31")).toDouble() != 4.0) return 1;
    controller.previewEqualizerBands(original);
    controller.commitEqualizerBands(candidate);
  }
  {
    // The page owns the preview transaction.  A tab close rolls the entire
    // manual curve back, while Tamam converts the preview into persistence.
    WebAudioEffectsController controller;
    QVector<double> manual(32, 0.0);
    manual[2] = 1.75; manual[19] = -4.0; manual[28] = 3.25;
    controller.commitEqualizerBands(manual);
    {
      EqPresetPage page(&controller);
      if (page.repositoryForView().presets().size() != 1776) return 1;
      page.resize(1920, 950);
      page.show();
      app.processEvents();
      const QString screenshotPath = qEnvironmentVariable("DALINIRA_EQ_PRESET_SCREENSHOT_PATH");
      if (!screenshotPath.isEmpty() && !page.grab().save(screenshotPath)) return 1;
      QListView *list = page.findChild<QListView *>(QStringLiteral("eq-preset-list"));
      if (!list || !clickListIndex(list, list->model()->index(1, 0))) return 1;
      if (controller.equalizerBands() != page.repositoryForView().presets().at(1).bands) return 1;
    }
    if (controller.equalizerBands() != manual) return 1;
  }
  {
    WebAudioEffectsController restored;
    if (restored.equalizerBand(2) != 1.75 || restored.equalizerBand(19) != -4.0 || restored.equalizerBand(28) != 3.25) return 1;
  }
  {
    WebAudioEffectsController controller;
    EqPresetPage page(&controller);
    page.resize(1280, 800);
    page.show();
    app.processEvents();
    QListView *list = page.findChild<QListView *>(QStringLiteral("eq-preset-list"));
    QPushButton *ok = page.findChild<QPushButton *>(QStringLiteral("eq-preset-ok"));
    if (!list || !ok || !clickListIndex(list, list->model()->index(2, 0))) return 1;
    const QVector<double> expected = page.repositoryForView().presets().at(2).bands;
    ok->click();
    if (controller.equalizerBands() != expected) return 1;
    AudioEffectsPage equalizerPage(&controller);
    QVector<QSlider *> sliders;
    for (QSlider *slider : equalizerPage.findChildren<QSlider *>()) {
      if (slider->objectName() == QStringLiteral("audio-effects-eq-slider")) sliders.append(slider);
    }
    if (sliders.size() != 32) return 1;
    for (int index = 0; index < sliders.size(); ++index) {
      if (sliders[index]->value() != qRound(expected[index] * 10.0)) return 1;
    }
  }
  {
    WebAudioEffectsController restored;
    EqPresetRepository repository;
    if (!repository.load() || restored.equalizerBands() != repository.presets().at(2).bands) return 1;
  }
  // Spatial audio (Uzamsal Ses): defaults, clamping, corrupt settings,
  // persistence, reset, page config and native DSP params.
  {
    auto fail = [](const char *what) {
      std::cerr << "spatial audio controller: " << what << '\n';
      return 1;
    };
    {
      QSettings settings;
      settings.remove(QStringLiteral("audioEffects/web/spatialAudio"));
    }
    {
      WebAudioEffectsController controller;
      if (controller.spatialAudioEnabled() || controller.spatialAudioMode() != QStringLiteral("headphone")
          || controller.spatialAudioAngleDeg() != 30.0 || controller.spatialAudioHeadphoneRoomPercent() != 35.0
          || controller.spatialAudioRotateRoomPercent() != 45.0 || controller.spatialAudioMixPercent() != 100.0
          || controller.spatialAudioWidthPercent() != 50.0 || controller.spatialAudioRotationHz() != 0.08) {
        return fail("defaults");
      }
      controller.setSpatialAudioAngleDeg(5.0);
      if (controller.spatialAudioAngleDeg() != 20.0) return fail("angle low clamp");
      controller.setSpatialAudioAngleDeg(90.0);
      if (controller.spatialAudioAngleDeg() != 60.0) return fail("angle high clamp");
      controller.setSpatialAudioRotationHz(2.0);
      if (controller.spatialAudioRotationHz() != 0.5) return fail("rotation clamp");
      controller.setSpatialAudioHeadphoneRoomPercent(std::numeric_limits<double>::quiet_NaN());
      if (controller.spatialAudioHeadphoneRoomPercent() != 35.0) return fail("NaN room");
      controller.setSpatialAudioMode(QStringLiteral("sideways"));
      if (controller.spatialAudioMode() != QStringLiteral("headphone")) return fail("unknown mode setter");

      controller.setSpatialAudioEnabled(true);
      controller.setSpatialAudioMode(QStringLiteral("rotate"));
      controller.setSpatialAudioAngleDeg(45.0);
      controller.setSpatialAudioHeadphoneRoomPercent(20.0);
      controller.setSpatialAudioRotateRoomPercent(70.0);
      controller.setSpatialAudioMixPercent(80.0);
      controller.setSpatialAudioWidthPercent(65.0);
      controller.setSpatialAudioRotationHz(0.2);
      const QJsonObject spatial = controller.audioConfiguration().value(QStringLiteral("spatialAudio")).toObject();
      if (!spatial.value(QStringLiteral("enabled")).toBool() || spatial.value(QStringLiteral("mode")).toString() != QStringLiteral("rotate")
          || spatial.value(QStringLiteral("angleDeg")).toDouble() != 45.0 || spatial.value(QStringLiteral("rotationHz")).toDouble() != 0.2) {
        return fail("page config");
      }
      // Both page scripts carry the spatial config and no unfilled slot.
      for (const QString &script : {controller.injectionScript(), controller.parameterUpdateScript()}) {
        if (!script.contains(QStringLiteral("\"mode\":\"rotate\"")) || !script.contains(QStringLiteral("\"rotationHz\":0.2"))) {
          return fail("spatial config in page script");
        }
        static const QRegularExpression unfilled(QStringLiteral("(?:const \\w+ = |: )%[0-9]+\\b"));
        if (script.contains(unfilled)) return fail("unfilled page script slot");
      }
      const dalinira::audio::AudioDspParams params = controller.buildDspParams();
      if (!params.spatialAudio.enabled || params.spatialAudio.mode != dalinira::audio::SpatialAudioMode::Rotate
          || params.spatialAudio.rotateRoomPercent != 70.0f || params.spatialAudio.widthPercent != 65.0f) {
        return fail("native params");
      }
      controller.persist();
    }
    {
      WebAudioEffectsController restored;
      if (!restored.spatialAudioEnabled() || restored.spatialAudioMode() != QStringLiteral("rotate")
          || restored.spatialAudioAngleDeg() != 45.0 || restored.spatialAudioHeadphoneRoomPercent() != 20.0
          || restored.spatialAudioRotateRoomPercent() != 70.0 || restored.spatialAudioMixPercent() != 80.0
          || restored.spatialAudioWidthPercent() != 65.0 || restored.spatialAudioRotationHz() != 0.2) {
        return fail("persistence");
      }
      restored.resetSpatialAudio();
      if (!restored.spatialAudioEnabled() || restored.spatialAudioMode() != QStringLiteral("headphone")
          || restored.spatialAudioAngleDeg() != 30.0 || restored.spatialAudioRotationHz() != 0.08) {
        return fail("reset keeps the switch, restores values");
      }
      restored.setSpatialAudioEnabled(false);
      restored.persist();
    }
    {
      QSettings settings;
      settings.setValue(QStringLiteral("audioEffects/web/spatialAudio/mode"), QStringLiteral("sideways"));
      settings.setValue(QStringLiteral("audioEffects/web/spatialAudio/angleDeg"), 90.0);
      settings.setValue(QStringLiteral("audioEffects/web/spatialAudio/rotationHz"), QStringLiteral("nan"));
    }
    {
      WebAudioEffectsController corrupt;
      if (corrupt.spatialAudioMode() != QStringLiteral("headphone") || corrupt.spatialAudioAngleDeg() != 60.0
          || corrupt.spatialAudioRotationHz() != 0.08) {
        return fail("corrupt settings");
      }
    }
    {
      // The page: its own entry right after Crossfeed, mode buttons drive
      // the controller, and the Crossfeed page says when it is overridden.
      WebAudioEffectsController controller;
      AudioEffectsPage page(&controller);
      const auto settle = [&app] {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 200) app.processEvents(QEventLoop::AllEvents, 20);
      };
      auto *navigation = page.findChild<QListWidget *>(QStringLiteral("audio-effects-navigation"));
      auto *stack = page.findChild<QStackedWidget *>(QStringLiteral("audio-effects-module-pages"));
      auto *content = page.findChild<QWidget *>(QStringLiteral("audio-effects-spatialaudio-content"));
      auto *toggle = page.findChild<QCheckBox *>(QStringLiteral("audio-effects-spatialaudio-toggle"));
      QPushButton *rotate = nullptr;
      const QList<QPushButton *> modeButtons = page.findChildren<QPushButton *>(QStringLiteral("audio-effects-spatialaudio-mode"));
      for (QPushButton *button : modeButtons)
        if (button->property("spatialMode").toString() == QStringLiteral("rotate")) rotate = button;
      if (modeButtons.size() != 3) return fail("three spatial mode buttons");
      auto *note = page.findChild<QLabel *>(QStringLiteral("audio-effects-crossfeed-spatial-note"));
      if (!navigation || !stack || !content || !toggle || !rotate || !note || stack->count() != 15
          || navigation->count() != 15 || !stack->widget(page.moduleRow("spatialaudio"))->isAncestorOf(content)) {
        return fail("spatial page widgets");
      }
      page.resize(1280, 900);
      page.show();
      navigation->setCurrentRow(page.moduleRow("crossfeed"));
      settle();
      if (note->isVisible()) return fail("crossfeed note shown while spatial audio is off");
      controller.setSpatialAudioEnabled(true);
      settle();
      if (!note->isVisible()) return fail("crossfeed note hidden while spatial audio is on");
      navigation->setCurrentRow(page.moduleRow("spatialaudio"));
      settle();
      if (!toggle->isChecked()) return fail("spatial toggle not synced");
      rotate->click();
      if (controller.spatialAudioMode() != QStringLiteral("rotate")) return fail("rotate button");
      settle();
      if (!rotate->isChecked()) return fail("rotate button not checked");
      QList<QDial *> speedDials;
      for (QDial *dial : page.findChildren<QDial *>(QStringLiteral("audio-effects-spatialaudio-dial")))
        if (dial->property("spatialParam").toString() == QStringLiteral("speed")) speedDials.append(dial);
      if (speedDials.size() != 1 || !speedDials.front()->isVisible()) return fail("speed dial for rotate");
      speedDials.front()->setValue(20);  // hundredths of a hertz
      if (controller.spatialAudioRotationHz() != 0.2) return fail("speed dial");
      toggle->click();
      if (controller.spatialAudioEnabled()) return fail("spatial toggle");
      page.hide();
    }
    {
      // The master switch is only the switch: its state is spelled out in a
      // separate label that a click does not toggle, and is never clipped.
      WebAudioEffectsController controller;
      controller.setEnabled(true);
      AudioEffectsPage page(&controller);
      page.resize(1280, 900);
      page.show();
      app.processEvents();
      auto *master = page.findChild<QCheckBox *>(QStringLiteral("audio-effects-global-toggle"));
      auto *state = page.findChild<QLabel *>(QStringLiteral("audio-effects-global-state"));
      if (!master || !state || !master->text().isEmpty()) return fail("master switch carries its own text");
      const auto settleMaster = [&app] {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 200) app.processEvents(QEventLoop::AllEvents, 20);
      };
      settleMaster();
      if (state->text() != QStringLiteral("Ses Efektleri  •  AÇIK")) return fail("master state label on");
      if (state->width() < state->sizeHint().width()) return fail("master state label clipped");
      const QPointF centre(state->width() / 2.0, state->height() / 2.0);
      for (const QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent event(type, centre, state->mapToGlobal(centre), Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(state, &event);
      }
      app.processEvents();
      if (!controller.enabled()) return fail("a click on the state label toggled the effects");
      master->click();
      settleMaster();
      if (controller.enabled() || state->text() != QStringLiteral("Ses Efektleri  •  KAPALI"))
        return fail("master state label off");
      page.hide();
    }
  }
  // Meeting microphone A2: the "Mikrofon" page's noise-suppression switch is
  // off by default and drives the microphone setting both ways.
  {
    const auto fail = [](const char *what) {
      std::cerr << "FAIL microphone page: " << what << std::endl;
      return 1;
    };
    WebAudioEffectsController controller(nullptr, false);
    dalinira::audio::MicrophoneEffectsController microphone(nullptr, nullptr, false);
    controller.setMicrophoneEffects(&microphone);
    AudioEffectsPage page(&controller);
    auto *navigation = page.findChild<QListWidget *>(QStringLiteral("audio-effects-navigation"));
    auto *stack = page.findChild<QStackedWidget *>(QStringLiteral("audio-effects-module-pages"));
    auto *noise = page.findChild<QCheckBox *>(QStringLiteral("audio-effects-microphone-noise-switch"));
    if (!navigation || !stack || !noise) return fail("switch exists");
    if (page.moduleRow("microphone") != 1 || navigation->item(1)->text() != QStringLiteral("Mikrofon")
        || !stack->widget(1)->isAncestorOf(noise))
      return fail("Mikrofon is the second module and holds the switch");
    if (page.moduleRow("output") != 0 || page.moduleRow("eq32") != 2 || page.moduleRow("nope") != -1)
      return fail("moduleRow follows the module order");
    if (noise->isChecked() || !noise->isEnabled()) return fail("off by default and usable");
    noise->click();
    if (!microphone.noiseSuppression()) return fail("the switch turns noise suppression on");
    microphone.setNoiseSuppression(false);
    if (noise->isChecked()) return fail("the switch follows the setting");
    WebAudioEffectsController noMicrophone(nullptr, false);
    AudioEffectsPage plainPage(&noMicrophone);
    auto *disabled = plainPage.findChild<QCheckBox *>(QStringLiteral("audio-effects-microphone-noise-switch"));
    if (!disabled || disabled->isEnabled()) return fail("without a microphone controller the switch is disabled");
    auto *disabledTry = plainPage.findChild<QPushButton *>(QStringLiteral("audio-effects-microphone-try"));
    if (!disabledTry || disabledTry->isEnabled()) return fail("without a microphone controller Dene is disabled");
  }
  // Microphone meters (docs/plans/2026-12-14-microphone-meter-design.md):
  // the device line, two meters, the hint and the "Dene" trial.
  {
    const auto fail = [](const char *what) {
      std::cerr << "FAIL microphone meters: " << what << std::endl;
      return 1;
    };
    dalinira::audio::PipeWireMicrophoneBridge bridge;
    bridge.setStarterForTest([&bridge] {
      bridge.setActiveForTest(true);
      return true;
    });
    bridge.setCaptureOpenerForTest([](bool) { return true; });
    WebAudioEffectsController controller(nullptr, false);
    dalinira::audio::MicrophoneEffectsController microphone(&bridge, nullptr, false);
    controller.setMicrophoneEffects(&microphone);
    AudioEffectsPage page(&controller);
    auto *stack = page.findChild<QStackedWidget *>(QStringLiteral("audio-effects-module-pages"));
    auto *navigation = page.findChild<QListWidget *>(QStringLiteral("audio-effects-navigation"));
    QWidget *micPage = stack ? stack->widget(page.moduleRow("microphone")) : nullptr;
    auto *device = page.findChild<QLabel *>(QStringLiteral("audio-effects-microphone-device"));
    auto *input = page.findChild<QWidget *>(QStringLiteral("audio-effects-microphone-input-meter"));
    auto *output = page.findChild<QWidget *>(QStringLiteral("audio-effects-microphone-output-meter"));
    auto *reduction = page.findChild<QLabel *>(QStringLiteral("audio-effects-microphone-reduction"));
    auto *hint = page.findChild<QLabel *>(QStringLiteral("audio-effects-microphone-hint"));
    auto *tryButton = page.findChild<QPushButton *>(QStringLiteral("audio-effects-microphone-try"));
    if (!micPage || !navigation || !device || !input || !output || !reduction || !hint || !tryButton)
      return fail("all five parts exist");
    if (!micPage->isAncestorOf(device) || !micPage->isAncestorOf(input) || !micPage->isAncestorOf(tryButton))
      return fail("they are on the Mikrofon page");
    if (device->text() != QStringLiteral("Kullanılan mikrofon: sistemin varsayılan mikrofonu"))
      return fail("an unknown device reads as the system default");
    bridge.setDefaultMicrophoneForTest(QStringLiteral("dalinira-microphone-1"), QStringLiteral("Audio/Source"),
                                       QStringLiteral("DaliNira Mikrofon"), QString(), QString());
    if (device->text() != QStringLiteral("Mikrofon bulunamadı")) return fail("no input reads as not found");
    bridge.setDefaultMicrophoneForTest(QStringLiteral("alsa_input.usb-x"), QStringLiteral("Audio/Source"),
                                       QStringLiteral("USB PnP Audio Device"), QStringLiteral("usb"), QString());
    if (device->text() != QStringLiteral("Kullanılan mikrofon: USB PnP Audio Device (USB)"))
      return fail("a USB input is named with its type");
    if (tryButton->text() != QStringLiteral("Dene") || !tryButton->isEnabled()) return fail("Dene is ready");
    if (hint->text() != QStringLiteral("Bir site mikrofonu kullanınca ölçer canlanır.")) return fail("the hint text");

    page.resize(1000, 700);
    page.show();
    navigation->setCurrentRow(page.moduleRow("microphone"));
    if (!page.microphonePollActiveForTest()) return fail("the meters poll while the Mikrofon page shows");
    navigation->setCurrentRow(page.moduleRow("output"));
    if (page.microphonePollActiveForTest()) return fail("no polling on another module");
    navigation->setCurrentRow(page.moduleRow("microphone"));

    tryButton->click();
    if (!microphone.trialActive() || !tryButton->text().startsWith(QStringLiteral("Dene (")))
      return fail("a click starts the trial with a countdown");
    std::vector<float> in(480, 0.5f), out(480, 0.05f);
    bridge.publishLevelsForTest(in.data(), out.data(), 480);
    page.pollMicrophoneLevelsForTest();
    const float inDb = input->property("levelDb").toFloat();
    const float outDb = output->property("levelDb").toFloat();
    if (std::fabs(inDb + 6.02f) > 0.2f || std::fabs(outDb + 26.02f) > 0.2f) return fail("the meters show -6 and -26 dB");
    if (!hint->isHidden()) return fail("the hint hides while the meters are live");
    // The reduction label must not blink on every 50 ms tick around the
    // threshold, and hiding it must not move the layout.
    microphone.setNoiseSuppression(true);
    bridge.publishLevelsForTest(in.data(), out.data(), 480);
    page.pollMicrophoneLevelsForTest();
    if (reduction->isHidden() || reduction->text() != QStringLiteral("(−20 dB)"))
      return fail("the reduction shows while the switch is on");
    std::vector<float> quiet(480, 0.001f);
    bridge.publishLevelsForTest(quiet.data(), quiet.data(), 480);
    page.pollMicrophoneLevelsForTest();
    if (reduction->isHidden()) return fail("one quiet tick does not blink the reduction away");
    for (int tick = 0; tick < 25; ++tick) page.pollMicrophoneLevelsForTest();
    if (!reduction->isHidden()) return fail("the reduction hides after a quiet second");
    if (!reduction->sizePolicy().retainSizeWhenHidden()) return fail("hiding the reduction keeps its space");

    navigation->setCurrentRow(page.moduleRow("output"));
    if (microphone.trialActive()) return fail("leaving the Mikrofon page ends the trial");
    navigation->setCurrentRow(page.moduleRow("microphone"));
    tryButton->click();
    if (!microphone.trialActive()) return fail("Dene starts again");
    page.hide();
    if (microphone.trialActive() || page.microphonePollActiveForTest()) return fail("hiding the page ends the trial");
    page.pollMicrophoneLevelsForTest();
    if (tryButton->text() != QStringLiteral("Dene")) return fail("Dene reads plainly again");
  }
  {
    // Site profiles whitelist mode: default off (today's behaviour). When on,
    // only a site of the existing Site Profiles list (a built-in site or the
    // user's own) whose profile is not "off" gets effects, plus the DaliNira
    // local player; every other site, and nothing audible, bypasses. There is
    // no separate whitelist list.
    const auto fail = [](const char *what) {
      std::cerr << "FAIL site whitelist mode: " << what << '\n';
      return 1;
    };
    QTemporaryDir wlDir;
    if (!wlDir.isValid()) return fail("temp dir");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, wlDir.path());
    QCoreApplication::setOrganizationName(QStringLiteral("DaliNiraTest"));
    QCoreApplication::setApplicationName(QStringLiteral("WebAudioSiteWhitelist"));
    // A stale list from an earlier build must disappear on the next save.
    QSettings().setValue(QStringLiteral("audioEffects/web/siteWhitelist"), QStringList{QStringLiteral("example.org")});

    const QUrl unlistedUrl(QStringLiteral("https://example.org/"));
    const QUrl youtubeUrl(QStringLiteral("https://www.youtube.com/watch?v=wl"));
    const QUrl customUrl(QStringLiteral("https://dizi.example/ep1"));
    const QUrl localPlayerUrl(QStringLiteral("http://127.0.0.1:4000/0123456789abcdef0123456789abcdef/player"));
    const auto enabledFor = [](const WebAudioEffectsController &controller, const QUrl &url) {
      return controller.audioConfiguration(false, url).value(QStringLiteral("enabled")).toBool();
    };

    {
      WebAudioEffectsController controller;
      if (controller.siteWhitelistMode()) return fail("whitelist mode defaults to off");
      controller.setEnabled(true);
      controller.setNightEnabled(true);
      if (!enabledFor(controller, unlistedUrl) || !enabledFor(controller, youtubeUrl))
        return fail("with the mode off an unlisted site is processed as before");

      AudioEffectsPage page(&controller);
      // Taken after the page exists: it sets the active subpanel.
      const QJsonObject youtubeBefore = controller.audioConfiguration(false, youtubeUrl);
      auto *wlToggle = page.findChild<QCheckBox *>(QStringLiteral("audio-effects-site-whitelist-toggle"));
      if (!wlToggle) return fail("the whitelist toggle exists");
      if (wlToggle->isChecked()) return fail("the whitelist toggle starts unchecked");
      if (page.findChild<QLineEdit *>(QStringLiteral("audio-effects-whitelist-input")))
        return fail("there is no separate whitelist input");
      if (page.findChild<QWidget *>(QStringLiteral("audio-effects-site-whitelist-body")))
        return fail("there is no separate whitelist body");
      wlToggle->click();
      if (!controller.siteWhitelistMode() || !wlToggle->isChecked())
        return fail("the toggle switches the controller's mode on");

      // In-page (Web Audio) path, before native PipeWire is attached.
      if (enabledFor(controller, unlistedUrl)) return fail("in-page: an unlisted site bypasses");
      if (controller.audioConfiguration(false, youtubeUrl) != youtubeBefore)
        return fail("in-page: a listed site is unchanged by the mode");

      // Native PipeWire DSP path.
      dalinira::audio::PipeWireAudioBridge bridge;
      bridge.setActiveForTest(true);
      controller.attachNativePipeWireBridge(&bridge);
      if (controller.nativeDspParamsForTest().enabled) return fail("native: nothing audible bypasses");

      FakeAudiblePage unlistedPage(unlistedUrl);
      controller.registerEngineView(&unlistedPage, unlistedUrl);
      unlistedPage.setAudible(true);
      if (controller.nativeDspParamsForTest().enabled) return fail("native: an audible unlisted site bypasses");
      unlistedPage.setAudible(false);
      controller.unregisterEngineView(&unlistedPage);

      FakeAudiblePage ytPage(youtubeUrl);
      controller.registerEngineView(&ytPage, youtubeUrl);
      ytPage.setAudible(true);
      if (!controller.nativeDspParamsForTest().enabled) return fail("native: YouTube on General is processed");
      controller.setSiteProfile(QStringLiteral("youtube"), QStringLiteral("off"));
      if (controller.nativeDspParamsForTest().enabled) return fail("native: YouTube on Off bypasses");
      controller.setSiteProfile(QStringLiteral("youtube"), QStringLiteral("film"));
      auto ytParams = controller.nativeDspParamsForTest();
      if (!ytParams.enabled || ytParams.levellingEnabled || !ytParams.dialogueEnabled || !ytParams.nightEnabled)
        return fail("native: YouTube on Film gets the film overrides and night mode");
      controller.setNightEnabled(false);
      ytParams = controller.nativeDspParamsForTest();
      if (!ytParams.enabled || ytParams.nightEnabled) return fail("native: night mode follows the general setting");
      controller.setNightEnabled(true);
      ytPage.setAudible(false);
      if (!controller.nativeDspParamsForTest().enabled)
        return fail("native: the next video on a listed site is processed from its first moment");
      controller.registerEngineView(&unlistedPage, unlistedUrl);
      controller.applyToEngineView(&unlistedPage);
      if (controller.nativeDspParamsForTest().enabled) return fail("native: an unlisted tab in front bypasses");
      controller.applyToEngineView(&ytPage);
      if (!controller.nativeDspParamsForTest().enabled)
        return fail("native: a listed tab in front is processed from its first sound");
      controller.unregisterEngineView(&unlistedPage);
      controller.unregisterEngineView(&ytPage);

      FakeAudiblePage customPage(customUrl);
      controller.registerEngineView(&customPage, customUrl);
      customPage.setAudible(true);
      if (controller.nativeDspParamsForTest().enabled) return fail("native: dizi.example bypasses before it is listed");
      if (!controller.addCustomSite(QStringLiteral("dizi.example"))) return fail("dizi.example can be added");
      if (!controller.nativeDspParamsForTest().enabled) return fail("native: a user-listed site is processed");
      controller.removeCustomSite(QStringLiteral("dizi.example"));
      if (controller.nativeDspParamsForTest().enabled) return fail("native: a removed user site bypasses again");
      customPage.setAudible(false);
      controller.unregisterEngineView(&customPage);

      FakeAudiblePage playerPage(localPlayerUrl);
      playerPage.setProperty("dalinira-trusted-local-media", true);
      playerPage.setProperty("dalinira-local-media-url", localPlayerUrl);
      controller.registerEngineView(&playerPage, localPlayerUrl);
      playerPage.setAudible(true);
      if (!controller.nativeDspParamsForTest().enabled) return fail("native: the local player keeps its effects");
      // Since 9.1.3 the player waited here for a report no page sends any
      // more, and stayed silent.
      if (playerPage.property("dalinira-audio-graph-active").toBool() || !controller.localPlaybackReady(&playerPage))
        return fail("native: the local player may start at once");
      playerPage.setAudible(false);
      controller.unregisterEngineView(&playerPage);

      // "Hepsini Genel yap" resets the profiles, not the mode.
      controller.resetSiteProfiles();
      if (!controller.siteWhitelistMode() || controller.siteProfile(QStringLiteral("youtube")) != QStringLiteral("general"))
        return fail("resetSiteProfiles keeps the mode on");
      bridge.shutdown();
    }
    {
      WebAudioEffectsController restored;
      if (!restored.siteWhitelistMode()) return fail("the mode survives a new controller");
      if (QSettings().contains(QStringLiteral("audioEffects/web/siteWhitelist")))
        return fail("a stale separate whitelist is removed from the settings");
      AudioEffectsPage page(&restored);
      auto *wlToggle = page.findChild<QCheckBox *>(QStringLiteral("audio-effects-site-whitelist-toggle"));
      if (!wlToggle || !wlToggle->isChecked()) return fail("the restored toggle is checked");
      restored.setEnabled(true);
      // The local player keeps its effects in-page too.
      FakeAudiblePage playerPage(localPlayerUrl);
      playerPage.setProperty("dalinira-trusted-local-media", true);
      playerPage.setProperty("dalinira-local-media-url", localPlayerUrl);
      if (!restored.audioConfiguration(false, localPlayerUrl, &playerPage).value(QStringLiteral("enabled")).toBool())
        return fail("in-page: the local player keeps its effects");
      if (enabledFor(restored, localPlayerUrl)) return fail("in-page: an unmarked loopback page bypasses");
      restored.registerEngineView(&playerPage, localPlayerUrl);
      const int asked = playerPage.audioOperations;
      if (restored.localPlaybackReady(&playerPage) || playerPage.audioOperations == asked)
        return fail("in-page: the player waits for its effects, and asks for them");
      playerPage.setProperty("dalinira-audio-graph-active", true);
      if (!restored.localPlaybackReady(&playerPage)) return fail("in-page: ready once the page reports its effects");
      playerPage.setProperty("dalinira-audio-graph-active", false);
      restored.setEnabled(false);
      if (!restored.localPlaybackReady(&playerPage)) return fail("effects off: nothing to wait for");
      restored.setEnabled(true);
      restored.unregisterEngineView(&playerPage);
      wlToggle->click();
      if (restored.siteWhitelistMode()) return fail("the toggle switches the mode off");
      if (!enabledFor(restored, unlistedUrl)) return fail("with the mode off again an unlisted site is processed");

      dalinira::audio::PipeWireAudioBridge bridge;
      bridge.setActiveForTest(true);
      restored.attachNativePipeWireBridge(&bridge);
      FakeAudiblePage unlistedPage(unlistedUrl);
      restored.registerEngineView(&unlistedPage, unlistedUrl);
      unlistedPage.setAudible(true);
      if (!restored.nativeDspParamsForTest().enabled)
        return fail("native: with the mode off an unlisted site is processed as before");
      unlistedPage.setAudible(false);
      restored.unregisterEngineView(&unlistedPage);
      bridge.shutdown();
    }
  }
  return 0;
}
