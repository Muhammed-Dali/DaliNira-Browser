// Unit tests of the shared Web Audio effects engine (WebAudioEffectsController)
// without pages or engine processes: DALI module validation and load-once
// cache, the cached page runtime, engine-neutral pages (a fake EngineView, as
// Gecko tabs register), effects-off and runtime enable, coalescing of
// parameter bursts, and bounded per-page work whatever the tab count.

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QSettings>
#include <QTemporaryDir>
#include <iostream>

#include "audio/audio_platform_policy.h"
#include "audio/web_audio_effects_controller.h"
#include "engine/engine_view.h"

#define CHECK(condition)                                                                    \
  do {                                                                                      \
    if (!(condition)) {                                                                     \
      std::cout << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #condition << std::endl; \
      std::_Exit(1);                                                                        \
    }                                                                                       \
  } while (0)

namespace {

// A tab page of an engine: records the scripts it receives and
// answers like a page whose DALI graph is live.
class FakeEngineView final : public dalinira::engine::EngineView {
 public:
  explicit FakeEngineView(const QUrl &url) : url_(url) {}
  QUrl url() const override { return url_; }
  dalinira::engine::EngineType engineType() const override { return type; }
  dalinira::engine::EngineType type = dalinira::engine::EngineType::Gecko;
  void runJavaScript(const QString &script, std::function<void(const QVariant &)> callback) override {
    scripts.append(script);
    if (callback) callback(QVariantMap{{QStringLiteral("ok"), true}, {QStringLiteral("moduleLoaded"), true},
                                       {QStringLiteral("enabled"), true}, {QStringLiteral("mediaCount"), 1}});
  }
  void requestAudioOperation(dalinira::engine::AudioOperation operation, const QJsonObject &arguments,
                             const QString &referenceScript, std::function<void(const QVariant &)> callback) override {
    operations.append({operation, arguments});
    EngineView::requestAudioOperation(operation, arguments, referenceScript, std::move(callback));
  }
  void configureAudioBootstrap(const QJsonObject &config, const QUrl &localPlayer) override {
    bootstrapConfig = config;
    bootstrapLocalPlayer = localPlayer;
  }
  QJsonObject bootstrapConfig;
  QList<QPair<dalinira::engine::AudioOperation, QJsonObject>> operations;
  QUrl bootstrapLocalPlayer;
  void refreshDocumentScripts() override { ++refreshes; }
  int runtimeDeliveries() const {
    int count = 0;
    for (const QString &script : scripts) count += script.contains(QStringLiteral("daliniraDaliBootstrap")) ? 1 : 0;
    return count;
  }
  QStringList scripts;
  int refreshes = 0;

 private:
  QUrl url_;
};

void pump(int ms) {
  QElapsedTimer timer;
  timer.start();
  while (timer.elapsed() < ms) QApplication::processEvents(QEventLoop::AllEvents, 10);
}

QByteArray readModule(const char *name) {
  QFile file(QCoreApplication::applicationDirPath() + QStringLiteral("/dali/") + QString::fromLatin1(name));
  CHECK(file.open(QIODevice::ReadOnly));
  return file.readAll();
}

const QUrl kMediaPage(QStringLiteral("https://www.youtube.com/watch?v=fixture"));
const QUrl kOtherPage(QStringLiteral("https://example.org/"));

void checkModuleValidation() {
  const char *modules[] = {"web-output-audiophile.generated.js", "web-equalizer-32.generated.js",
                           "web-dynamic-compressor.generated.js", "web-limiter.generated.js",
                           "web-bass-enhancer.generated.js", "web-auto-gain.generated.js"};
  for (const char *name : modules) {
    QString error;
    CHECK(WebAudioEffectsController::validateDaliModule(readModule(name), &error) && error.isEmpty());
  }
  const QByteArray valid = readModule("web-limiter.generated.js");
  QString error;
  CHECK(!WebAudioEffectsController::validateDaliModule(QByteArray(), &error) && !error.isEmpty());
  CHECK(!WebAudioEffectsController::validateDaliModule(valid.left(valid.size() * 7 / 10), &error));  // truncated
  CHECK(error.contains(QStringLiteral("truncated")));
  CHECK(!WebAudioEffectsController::validateDaliModule(valid + QByteArray(1, '\0'), &error));        // binary
  CHECK(!WebAudioEffectsController::validateDaliModule(QByteArray("\xff\xfe\x00garbage", 10), &error));
  QByteArray badUtf8 = valid;
  badUtf8.insert(200, "\xc3\x28");
  CHECK(!WebAudioEffectsController::validateDaliModule(badUtf8, &error) && error.contains(QStringLiteral("UTF-8")));
  CHECK(!WebAudioEffectsController::validateDaliModule("module.exports = { buildGraph: x };", &error));  // foreign
  QByteArray otherVersion = valid;
  otherVersion.replace("dali-lang compiler (v0)", "dali-lang compiler (v9)");
  CHECK(!WebAudioEffectsController::validateDaliModule(otherVersion, &error) && error.contains(QStringLiteral("version")));
  QByteArray noExports = valid;
  noExports.replace("module.exports = {", "const unused = {");
  CHECK(!WebAudioEffectsController::validateDaliModule(noExports, &error));
  QByteArray huge = valid;
  huge.append(QByteArray(WebAudioEffectsController::kMaxDaliModuleBytes, ' '));
  CHECK(!WebAudioEffectsController::validateDaliModule(huge, &error) && error.contains(QStringLiteral("large")));
  std::cout << "[PASS] DALI modules: valid compiled .dl presets accepted; empty/truncated/binary/non-UTF-8/"
               "foreign/other-version/oversized rejected" << std::endl;
}

}  // namespace

int main(int argc, char *argv[]) {
  QApplication app(argc, argv);
  QTemporaryDir directory;
  CHECK(directory.isValid());
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
  QCoreApplication::setOrganizationName(QStringLiteral("DaliNiraTest"));
  QCoreApplication::setApplicationName(QStringLiteral("WebAudioEngineUnit"));
  if (app.arguments().contains(QStringLiteral("--runtime-contract"))) {
    WebAudioEffectsController controller(nullptr, false);
    const auto hash = [](const QString &script) { return QString::fromLatin1(QCryptographicHash::hash(script.toUtf8(), QCryptographicHash::Sha256).toHex()); };
    QJsonArray contract;
    const auto record = [&] {
      const auto script = controller.injectionScript();
      CHECK(script.size() > 40000);
      contract.append(QJsonObject{{"runtime", hash(script)}, {"parameters", hash(controller.parameterUpdateScript())},
        {"band", hash(controller.equalizerBandUpdateScript(3))}, {"length", script.size()}});
    };
    record();
    controller.setEnabled(true); controller.setPreampDb(9.25); controller.setEqualizerBand(3, -7.5);
    controller.setBassDb(4.5); controller.setMidDb(-2.0); controller.setTrebleDb(3.0);
    controller.setStereoExpanderPercent(140); controller.setBalance(-25);
    record();
    controller.setReverbEnabled(true); controller.setCompressorEnabled(true); controller.setLimiterEnabled(true);
    controller.setBassEnhancerEnabled(true); controller.setAutoGainEnabled(true);
    controller.setLimiterGainDb(5); controller.setAutoGainTargetDbfs(-18);
    record();
    std::cout << QJsonDocument(contract).toJson(QJsonDocument::Compact).constData() << std::endl;
    return 0;
  }
  std::cout << "=== WEB AUDIO EFFECTS ENGINE (UNIT) ===" << std::endl;

  checkModuleValidation();

  {
    WebAudioEffectsController controller(nullptr, false);
    controller.setLimiterGainDb(7);
    CHECK(controller.audioConfiguration().value("limiter").toObject().value("gainDb").toDouble() == 7);
    CHECK(controller.audioConfiguration(true).value("limiter") == controller.audioConfiguration().value("limiter"));
    std::cout << "[PASS] limiter gain included in every live update as well as bootstrap" << std::endl;
  }

  {
    // Crossfeed: off by default, bounded, persisted, and part of every update.
    {
      WebAudioEffectsController controller;
      CHECK(!controller.crossfeedEnabled() && controller.crossfeedLevelPercent() == 30.0
            && controller.crossfeedDelayMs() == 0.3 && controller.crossfeedCutoffHz() == 700.0);
      controller.setCrossfeedLevelPercent(150.0);
      controller.setCrossfeedDelayMs(0.0);
      controller.setCrossfeedCutoffHz(50.0);
      CHECK(controller.crossfeedLevelPercent() == 100.0 && controller.crossfeedDelayMs() == 0.1
            && controller.crossfeedCutoffHz() == 300.0);
      controller.setCrossfeedLevelPercent(45.0);
      controller.setCrossfeedDelayMs(0.5);
      controller.setCrossfeedCutoffHz(900.0);
      controller.setCrossfeedEnabled(true);
      const QJsonObject config = controller.audioConfiguration().value("crossfeed").toObject();
      CHECK(config.size() == 4 && config.value("enabled").toBool() && config.value("levelPercent").toDouble() == 45.0
            && config.value("delayMs").toDouble() == 0.5 && config.value("cutoffHz").toDouble() == 900.0);
      CHECK(controller.parameterUpdateScript().contains(QStringLiteral("\"cutoffHz\":900")));
      CHECK(controller.injectionScript().contains(QStringLiteral("\"cutoffHz\":900")));
    }
    {
      WebAudioEffectsController restored;
      CHECK(restored.crossfeedEnabled() && restored.crossfeedLevelPercent() == 45.0
            && restored.crossfeedDelayMs() == 0.5 && restored.crossfeedCutoffHz() == 900.0);
      restored.resetCrossfeed();
      CHECK(restored.crossfeedEnabled() && restored.crossfeedLevelPercent() == 30.0
            && restored.crossfeedDelayMs() == 0.3 && restored.crossfeedCutoffHz() == 700.0);
    }
    QSettings settings;
    settings.setValue(QStringLiteral("audioEffects/web/crossfeed/levelPercent"), QStringLiteral("nan"));
    settings.setValue(QStringLiteral("audioEffects/web/crossfeed/delayMs"), 99.0);
    settings.sync();
    WebAudioEffectsController damaged(nullptr, false);
    CHECK(damaged.crossfeedLevelPercent() == 30.0 && damaged.crossfeedDelayMs() == 2.0);
    settings.clear();
    settings.sync();
    std::cout << "[PASS] crossfeed defaults, bounds, persistence, reset and delivery" << std::endl;
  }

  {
    // Exciter: off by default, bounded, persisted, and part of every update.
    {
      WebAudioEffectsController controller;
      CHECK(!controller.exciterEnabled() && controller.exciterAmountPercent() == 40.0
            && controller.exciterFrequencyHz() == 3000.0 && controller.exciterMixPercent() == 30.0);
      controller.setExciterAmountPercent(150.0);
      controller.setExciterFrequencyHz(10.0);
      controller.setExciterMixPercent(-5.0);
      CHECK(controller.exciterAmountPercent() == 100.0 && controller.exciterFrequencyHz() == 1000.0
            && controller.exciterMixPercent() == 0.0);
      controller.setExciterAmountPercent(55.0);
      controller.setExciterFrequencyHz(4200.0);
      controller.setExciterMixPercent(45.0);
      controller.setExciterEnabled(true);
      const QJsonObject config = controller.audioConfiguration().value("exciter").toObject();
      CHECK(config.size() == 4 && config.value("enabled").toBool() && config.value("amountPercent").toDouble() == 55.0
            && config.value("frequencyHz").toDouble() == 4200.0 && config.value("mixPercent").toDouble() == 45.0);
      CHECK(controller.parameterUpdateScript().contains(QStringLiteral("\"frequencyHz\":4200")));
      CHECK(controller.injectionScript().contains(QStringLiteral("\"frequencyHz\":4200")));
    }
    {
      WebAudioEffectsController restored;
      CHECK(restored.exciterEnabled() && restored.exciterAmountPercent() == 55.0
            && restored.exciterFrequencyHz() == 4200.0 && restored.exciterMixPercent() == 45.0);
      restored.resetExciter();
      CHECK(restored.exciterEnabled() && restored.exciterAmountPercent() == 40.0
            && restored.exciterFrequencyHz() == 3000.0 && restored.exciterMixPercent() == 30.0);
    }
    QSettings settings;
    settings.setValue(QStringLiteral("audioEffects/web/exciter/mixPercent"), QStringLiteral("nan"));
    settings.setValue(QStringLiteral("audioEffects/web/exciter/frequencyHz"), 99999.0);
    settings.sync();
    WebAudioEffectsController damaged(nullptr, false);
    CHECK(damaged.exciterMixPercent() == 30.0 && damaged.exciterFrequencyHz() == 8000.0);
    settings.clear();
    settings.sync();
    std::cout << "[PASS] exciter defaults, bounds, persistence, reset and delivery" << std::endl;
  }

  {
    // Levelling: off by default, bounded, persisted, and part of every update.
    {
      WebAudioEffectsController controller;
      CHECK(!controller.levellingEnabled() && controller.levellingTargetDb() == -16.0
            && controller.levellingMaxGainDb() == 12.0);
      controller.setLevellingTargetDb(-60.0);
      controller.setLevellingMaxGainDb(40.0);
      CHECK(controller.levellingTargetDb() == -24.0 && controller.levellingMaxGainDb() == 18.0);
      controller.setLevellingTargetDb(-18.0);
      controller.setLevellingMaxGainDb(9.0);
      controller.setAutoGainEnabled(true);
      controller.setLevellingEnabled(true);
      const QJsonObject config = controller.audioConfiguration().value("levelling").toObject();
      CHECK(config.size() == 3 && config.value("enabled").toBool() && config.value("targetDb").toDouble() == -18.0
            && config.value("maxGainDb").toDouble() == 9.0);
      // Levelling takes auto gain's place in the page but keeps its setting.
      CHECK(controller.autoGainEnabled() && controller.audioConfiguration().value("autoGain").toObject()
            .value("enabled").toBool());
      CHECK(controller.parameterUpdateScript().contains(QStringLiteral("\"targetDb\":-18")));
      CHECK(controller.injectionScript().contains(QStringLiteral("\"targetDb\":-18")));
      controller.setAutoGainEnabled(false);
    }
    {
      WebAudioEffectsController restored;
      CHECK(restored.levellingEnabled() && restored.levellingTargetDb() == -18.0
            && restored.levellingMaxGainDb() == 9.0);
      restored.resetLevelling();
      CHECK(restored.levellingEnabled() && restored.levellingTargetDb() == -16.0
            && restored.levellingMaxGainDb() == 12.0);
    }
    QSettings settings;
    settings.setValue(QStringLiteral("audioEffects/web/levelling/targetDb"), QStringLiteral("nan"));
    settings.setValue(QStringLiteral("audioEffects/web/levelling/maxGainDb"), 99.0);
    settings.sync();
    WebAudioEffectsController damaged(nullptr, false);
    CHECK(damaged.levellingTargetDb() == -16.0 && damaged.levellingMaxGainDb() == 18.0);
    settings.clear();
    settings.sync();
    std::cout << "[PASS] levelling defaults, bounds, persistence, reset and delivery" << std::endl;
  }

  {
    // Night mode: off by default, bounded, persisted, and it leaves the
    // user's compressor and limiter alone.
    {
      WebAudioEffectsController controller;
      CHECK(!controller.nightEnabled() && controller.nightStrengthPercent() == 50.0);
      controller.setNightStrengthPercent(150.0);
      CHECK(controller.nightStrengthPercent() == 100.0);
      controller.setNightStrengthPercent(70.0);
      const QJsonObject before = controller.audioConfiguration();
      controller.setNightEnabled(true);
      const QJsonObject after = controller.audioConfiguration();
      const QJsonObject config = after.value("night").toObject();
      CHECK(config.size() == 2 && config.value("enabled").toBool() && config.value("strengthPercent").toDouble() == 70.0);
      CHECK(after.value("compressor") == before.value("compressor") && after.value("limiter") == before.value("limiter"));
      CHECK(controller.parameterUpdateScript().contains(QStringLiteral("\"strengthPercent\":70")));
      CHECK(controller.injectionScript().contains(QStringLiteral("\"strengthPercent\":70")));
    }
    {
      WebAudioEffectsController restored;
      CHECK(restored.nightEnabled() && restored.nightStrengthPercent() == 70.0);
      restored.resetNight();
      CHECK(restored.nightEnabled() && restored.nightStrengthPercent() == 50.0);
    }
    QSettings settings;
    settings.setValue(QStringLiteral("audioEffects/web/night/strengthPercent"), QStringLiteral("nan"));
    settings.sync();
    WebAudioEffectsController damaged(nullptr, false);
    CHECK(damaged.nightStrengthPercent() == 50.0);
    settings.clear();
    settings.sync();
    std::cout << "[PASS] night mode defaults, bounds, persistence, reset and delivery" << std::endl;
  }
  {
    QSettings settings;
    settings.clear();
    settings.sync();
    {
      WebAudioEffectsController controller;
      CHECK(!controller.parametricEnabled());
      const int frequencies[] = {60, 150, 400, 1500, 5000, 12000};
      for (int index = 0; index < 6; ++index) {
        const auto band = controller.parametricBand(index);
        CHECK(band.type == (index == 0 ? 1 : index == 5 ? 2 : 0));
        CHECK(band.freqHz == frequencies[index] && band.gainDb == 0.0 && band.q == 1.0);
      }
      CHECK(controller.parametricPreset().isEmpty());
      controller.setParametricBand(1, 9, 5.0, 40.0, 100.0);
      auto band = controller.parametricBand(1);
      CHECK(band.type == 0 && band.freqHz == 20.0 && band.gainDb == 15.0 && band.q == 10.0);
      controller.setParametricBand(6, 1, 100.0, 1.0, 1.0);  // out of range: ignored
      controller.setParametricBand(-1, 1, 100.0, 1.0, 1.0);

      CHECK(WebAudioEffectsController::parametricPresetIds()
            == QStringList({"balanced", "bass", "vocal", "clarity", "warm", "air"}));
      controller.applyParametricPreset(QStringLiteral("bass"));
      CHECK(controller.parametricEnabled() && controller.parametricPreset() == QStringLiteral("bass"));
      band = controller.parametricBand(0);
      CHECK(band.type == 1 && band.freqHz == 48.0 && band.gainDb == 7.4 && band.q == 0.68);
      controller.applyParametricPreset(QStringLiteral("unknown"));
      CHECK(controller.parametricPreset() == QStringLiteral("bass"));
      controller.setParametricBand(3, 5, 900.0, -1.5, 3.0);
      CHECK(controller.parametricPreset().isEmpty());

      const QJsonObject config = controller.audioConfiguration().value("parametric").toObject();
      CHECK(config.size() == 2 && config.value("enabled").toBool() && config.value("bands").toArray().size() == 6);
      const QJsonObject fourth = config.value("bands").toArray().at(3).toObject();
      CHECK(fourth.size() == 4 && fourth.value("type").toInt() == 5 && fourth.value("freqHz").toDouble() == 900.0);
      CHECK(controller.parameterUpdateScript().contains(QStringLiteral("\"freqHz\":900")));
      CHECK(controller.injectionScript().contains(QStringLiteral("\"freqHz\":900")));
      controller.setSiteProfile(QStringLiteral("youtube"), QStringLiteral("music"));
      CHECK(controller.audioConfiguration(false, QUrl(QStringLiteral("https://www.youtube.com/")))
                .value("parametric").toObject() == config);
    }
    {
      WebAudioEffectsController restored;
      CHECK(restored.parametricEnabled());
      const auto band = restored.parametricBand(3);
      CHECK(band.type == 5 && band.freqHz == 900.0 && band.gainDb == -1.5 && band.q == 3.0);
      restored.resetParametric();
      CHECK(restored.parametricEnabled() && restored.parametricBand(3).freqHz == 1500.0
            && restored.parametricBand(0).gainDb == 0.0);
    }
    settings.setValue(QStringLiteral("audioEffects/web/parametric/band2/type"), 42);
    settings.setValue(QStringLiteral("audioEffects/web/parametric/band2/freqHz"), QStringLiteral("nan"));
    settings.setValue(QStringLiteral("audioEffects/web/parametric/band2/q"), 500.0);
    settings.sync();
    WebAudioEffectsController damaged(nullptr, false);
    CHECK(damaged.parametricBand(2).type == 0 && damaged.parametricBand(2).freqHz == 400.0
          && damaged.parametricBand(2).q == 10.0);
    settings.clear();
  }

  {
    // Quiet-volume compensation: off by default, bounded, persisted, and a
    // site profile leaves it to the general setting.
    {
      WebAudioEffectsController controller;
      CHECK(!controller.loudnessEnabled() && controller.loudnessStrengthPercent() == 100.0);
      controller.setLoudnessStrengthPercent(150.0);
      CHECK(controller.loudnessStrengthPercent() == 100.0);
      controller.setLoudnessStrengthPercent(60.0);
      controller.setLoudnessEnabled(true);
      const QJsonObject config = controller.audioConfiguration().value("loudness").toObject();
      CHECK(config.size() == 2 && config.value("enabled").toBool() && config.value("strengthPercent").toDouble() == 60.0);
      CHECK(controller.parameterUpdateScript().contains(QStringLiteral("\"strengthPercent\":60")));
      CHECK(controller.injectionScript().contains(QStringLiteral("\"strengthPercent\":60")));
      controller.setSiteProfile(QStringLiteral("youtube"), QStringLiteral("music"));
      CHECK(controller.audioConfiguration(false, QUrl(QStringLiteral("https://www.youtube.com/")))
                .value("loudness").toObject() == config);
    }
    {
      WebAudioEffectsController restored;
      CHECK(restored.loudnessEnabled() && restored.loudnessStrengthPercent() == 60.0);
      restored.resetLoudness();
      CHECK(restored.loudnessEnabled() && restored.loudnessStrengthPercent() == 100.0);
    }
    QSettings settings;
    settings.setValue(QStringLiteral("audioEffects/web/loudness/strengthPercent"), QStringLiteral("nan"));
    settings.sync();
    WebAudioEffectsController damaged(nullptr, false);
    CHECK(damaged.loudnessStrengthPercent() == 100.0);
    settings.clear();
    settings.sync();
    std::cout << "[PASS] quiet-volume compensation defaults, bounds, persistence, reset and delivery" << std::endl;
  }

  {
    // Dialogue clarity: off by default, bounded, persisted and delivered.
    {
      WebAudioEffectsController controller;
      CHECK(!controller.dialogueEnabled() && controller.dialogueStrengthPercent() == 50.0);
      controller.setDialogueStrengthPercent(150.0);
      CHECK(controller.dialogueStrengthPercent() == 100.0);
      controller.setDialogueStrengthPercent(65.0);
      controller.setDialogueEnabled(true);
      const QJsonObject config = controller.audioConfiguration().value("dialogue").toObject();
      CHECK(config.size() == 2 && config.value("enabled").toBool() && config.value("strengthPercent").toDouble() == 65.0);
      CHECK(controller.parameterUpdateScript().contains(QStringLiteral("\"strengthPercent\":65")));
      CHECK(controller.injectionScript().contains(QStringLiteral("\"strengthPercent\":65")));
    }
    {
      WebAudioEffectsController restored;
      CHECK(restored.dialogueEnabled() && restored.dialogueStrengthPercent() == 65.0);
      restored.resetDialogue();
      CHECK(restored.dialogueEnabled() && restored.dialogueStrengthPercent() == 50.0);
    }
    QSettings settings;
    settings.setValue(QStringLiteral("audioEffects/web/dialogue/strengthPercent"), QStringLiteral("nan"));
    settings.sync();
    WebAudioEffectsController damaged(nullptr, false);
    CHECK(damaged.dialogueStrengthPercent() == 50.0);
    settings.clear();
    settings.sync();
    std::cout << "[PASS] dialogue defaults, bounds, persistence, reset and delivery" << std::endl;
  }

  {
    // Effects off (the default): pages receive nothing at all.
    WebAudioEffectsController controller(nullptr, false);
    CHECK(!controller.enabled());
    FakeEngineView page(kMediaPage);
    controller.registerEngineView(&page, kMediaPage);
    controller.applyToEngineView(&page);
    emit page.loadFinished(true);
    CHECK(page.scripts.isEmpty() && controller.diagnostics().scriptsSent == 0);

    // Enabled at runtime: the open page gets the runtime once, immediately.
    controller.setEnabled(true);
    CHECK(page.runtimeDeliveries() == 1);
    CHECK(page.refreshes == 1);  // its next documents get it at document start
    pump(1200);                  // recovery passes: small parameter scripts only
    CHECK(page.runtimeDeliveries() == 1);
    CHECK(controller.activeGraphViewCount() == 1);

    // A loaded document gets the parameter update.
    page.scripts.clear();
    emit page.loadFinished(true);
    CHECK(page.scripts.size() == 1 && page.scripts.front() == controller.parameterUpdateScript());

    // A page that starts playing sound gets its parameters from the browser
    // again (that may start the page's AudioContext).
    page.scripts.clear();
    emit page.audibleChanged(true);
    CHECK(page.scripts.size() == 1 && page.scripts.front() == controller.parameterUpdateScript());
    emit page.audibleChanged(false);
    CHECK(page.scripts.size() == 1);

    // Disabled at runtime: live graphs are bypassed at once.
    page.scripts.clear();
    controller.setEnabled(false);
    CHECK(page.scripts.size() == 1 && page.scripts.front().contains(QStringLiteral("const enabled = false")));
    std::cout << "[PASS] effects off sends nothing; runtime enable/disable applies immediately" << std::endl;
  }

  {
    // Modules are read once; the runtime is built once per configuration.
    WebAudioEffectsController controller(nullptr, false);
    controller.setEnabled(true);
    controller.resetDiagnostics();
    for (int i = 0; i < 5; ++i) controller.injectionScript();
    CHECK(controller.diagnostics().injectionBuilds <= 1);
    CHECK(controller.diagnostics().moduleLoads <= 6);
    const quint64 loads = controller.diagnostics().moduleLoads;
    controller.setBassDb(3.0);
    for (int i = 0; i < 5; ++i) controller.injectionScript();
    CHECK(controller.diagnostics().injectionBuilds <= 2);
    CHECK(controller.diagnostics().moduleLoads == loads);  // no re-read

    // Bursts: 25 slider steps reach each page as one coalesced update.
    FakeEngineView page(kMediaPage);
    controller.registerEngineView(&page, kMediaPage);
    controller.applyToEngineView(&page);
    pump(1000);  // the enable recovery passes (90/300/850 ms) are over
    page.scripts.clear();
    for (int i = 0; i < 25; ++i) controller.setBassDb(-6.0 + i * 0.5);
    pump(400);
    CHECK(page.scripts.size() == 1);
    std::cout << "[PASS] modules read once, runtime built once per configuration, parameter bursts coalesced" << std::endl;

    // A band change in the same apply window as another setting (preamp)
    // must not take the one-band path and drop that setting.
    page.operations.clear();
    controller.setPreampDb(6.0);
    controller.setEqualizerBand(5, 3.0);
    pump(400);
    bool fullUpdate = false;
    for (const auto &operation : std::as_const(page.operations)) {
      if (operation.first != dalinira::engine::AudioOperation::Parameters) continue;
      fullUpdate = operation.second.value(QStringLiteral("outputPreampDb")).toDouble() == 6.0 &&
                   operation.second.value(QStringLiteral("bands")).toArray().at(5).toDouble() == 3.0;
    }
    CHECK(fullUpdate);
    // A band alone still takes the one-band path.
    page.operations.clear();
    controller.setEqualizerBand(6, 2.0);
    pump(400);
    CHECK(page.operations.size() == 1 && page.operations.first().first == dalinira::engine::AudioOperation::EqualizerBand);
    std::cout << "[PASS] a band change never drops another setting changed in the same window" << std::endl;
  }

  {
    // Tab count: per-page work stays constant and pages leave cleanly.
    WebAudioEffectsController controller(nullptr, false);
    controller.setEnabled(true);
    const auto workFor = [&controller](int tabs) {
      controller.resetDiagnostics();
      QList<FakeEngineView *> pages;
      for (int i = 0; i < tabs; ++i) {
        auto *page = new FakeEngineView(kMediaPage);
        controller.registerEngineView(page, kMediaPage);
        emit page->loadFinished(true);
        pages.append(page);
      }
      CHECK(controller.registeredPageCount() == tabs);
      controller.setBassDb(double(tabs % 7));
      pump(200);
      const quint64 scripts = controller.diagnostics().scriptsSent;
      for (int i = 0; i < tabs; ++i) {
        if (i % 2) controller.unregisterEngineView(pages[i]);
        delete pages[i];  // the other half leave by destruction
      }
      QApplication::processEvents();
      CHECK(controller.registeredPageCount() == 0);
      return scripts;
    };
    const quint64 one = workFor(1);
    const quint64 ten = workFor(10);
    const quint64 fifty = workFor(50);
    std::cout << "  scripts sent: 1 tab=" << one << " 10 tabs=" << ten << " 50 tabs=" << fifty << std::endl;
    CHECK(ten <= one * 10 && fifty <= one * 50);  // linear in pages, nothing per event per page
    CHECK(controller.diagnostics().injectionBuilds <= 1);  // one runtime build shared by all pages
    std::cout << "[PASS] 1/10/50 pages: constant work per page, one shared runtime, no leaked pages" << std::endl;
  }

  {
    // An unavailable optional module leaves the rest of the engine working;
    // an unavailable core module disables delivery without crashing.
    WebAudioEffectsController controller(nullptr, false);
    controller.modules_[WebAudioEffectsController::CompressorModule].relativePath = "dali/missing-compressor.js";
    FakeEngineView page(kMediaPage);
    controller.registerEngineView(&page, kMediaPage);
    controller.setEnabled(true);
    CHECK(page.runtimeDeliveries() == 1);
    CHECK(controller.diagnostics().moduleRejects == 1);

    WebAudioEffectsController broken(nullptr, false);
    broken.modules_[WebAudioEffectsController::OutputModule].relativePath = "dali/missing-output.js";
    FakeEngineView other(kMediaPage);
    broken.registerEngineView(&other, kMediaPage);
    broken.setEnabled(true);  // bootstrap attempt: refused, not crashed
    CHECK(other.runtimeDeliveries() == 0 && broken.diagnostics().bootstrapsSent == 0);
    CHECK(broken.diagnostics().moduleRejects == 1);
    std::cout << "[PASS] missing optional module: engine still runs; missing core module: no delivery, no crash"
              << std::endl;
  }

  {
    // No renderer, AudioContext or playback: check document-scoped delivery.
    WebAudioEffectsController controller(nullptr, false);
    const QUrl local(QStringLiteral("http://127.0.0.1:12345/0123456789abcdef0123456789abcdef/player"));
    FakeEngineView player(local);
    controller.setEnabled(true);
    controller.registerEngineView(&player, local);
    controller.applyToEngineView(&player);
    CHECK(player.bootstrapLocalPlayer.isEmpty() && player.scripts.isEmpty());
    controller.unregisterEngineView(&player);
    player.setProperty("dalinira-trusted-local-media", true);
    controller.registerEngineView(&player, local);
    controller.applyToEngineView(&player);
    CHECK(player.bootstrapLocalPlayer.isEmpty() && player.scripts.isEmpty());
    controller.unregisterEngineView(&player);
    player.setProperty("dalinira-local-media-url", local);
    controller.registerEngineView(&player, local);
    controller.applyToEngineView(&player);
    CHECK(player.bootstrapLocalPlayer == local);
    const QString localScript = controller.injectionScript(player.bootstrapLocalPlayer);
    CHECK(localScript.contains(local.toString()));
    CHECK(localScript.contains(QStringLiteral("String(location.href) === nativeLocalPlayer")));
    CHECK(controller.injectionScript().contains(QStringLiteral("const nativeLocalPlayer = null;")));
    for (const QString &url : {QStringLiteral("file:///tmp/media-player/evil.html"),
                              local.toString() + QStringLiteral("?other=1"),
                              QStringLiteral("http://127.0.0.1:12345/other")}) {
      FakeEngineView foreign{QUrl(url)};
      foreign.setProperty("dalinira-trusted-local-media", true);
      foreign.setProperty("dalinira-local-media-url", QUrl(url));
      controller.registerEngineView(&foreign, QUrl(url));
      controller.applyToEngineView(&foreign);
      CHECK(foreign.bootstrapLocalPlayer.isEmpty() && foreign.scripts.isEmpty());
    }
    std::cout << "[PASS] exact native local-player grant; other loopback documents refused (no playback)" << std::endl;
  }

  {
    // Site profiles: which sites exist, what each profile sends, and that a
    // page always receives the profile of the address it shows.
    using dalinira::audio::audioSiteId;
    CHECK(audioSiteId(kMediaPage) == QStringLiteral("youtube"));
    CHECK(audioSiteId(QUrl(QStringLiteral("https://youtu.be/abc"))) == QStringLiteral("youtube"));
    CHECK(audioSiteId(QUrl(QStringLiteral("https://twitter.com/a"))) == QStringLiteral("x"));
    CHECK(audioSiteId(QUrl(QStringLiteral("https://old.reddit.com/"))) == QStringLiteral("reddit"));
    CHECK(audioSiteId(QUrl(QStringLiteral("https://notyoutube.com/"))).isEmpty());
    CHECK(audioSiteId(QUrl(QStringLiteral("ftp://youtube.com/"))).isEmpty());
    CHECK(audioSiteId(kOtherPage).isEmpty());

    const QUrl reddit(QStringLiteral("https://www.reddit.com/r/fixture"));
    const auto on = [](const QJsonObject &config, const char *module) {
      return config.value(QLatin1String(module)).toObject().value(QStringLiteral("enabled")).toBool();
    };
    {
      WebAudioEffectsController controller;
      controller.setEnabled(true);
      controller.setNightEnabled(true);
      controller.setLevellingEnabled(true);
      CHECK(controller.siteProfile(QStringLiteral("youtube")) == QStringLiteral("general"));
      CHECK(controller.audioConfiguration(false, kMediaPage) == controller.audioConfiguration(false));
      controller.setSiteProfile(QStringLiteral("youtube"), QStringLiteral("film"));
      QJsonObject config = controller.audioConfiguration(false, kMediaPage);
      CHECK(config.value("enabled").toBool() && !on(config, "levelling") && on(config, "dialogue") && on(config, "night"));
      CHECK(on(controller.audioConfiguration(false, reddit), "levelling"));
      CHECK(!on(controller.audioConfiguration(false, reddit), "dialogue"));
      CHECK(controller.levellingEnabled() && !controller.dialogueEnabled());  // user settings untouched
      controller.setSiteProfile(QStringLiteral("youtube"), QStringLiteral("music"));
      config = controller.audioConfiguration(false, kMediaPage);
      CHECK(on(config, "levelling") && !on(config, "dialogue"));
      controller.setSiteProfile(QStringLiteral("youtube"), QStringLiteral("speech"));
      config = controller.audioConfiguration(false, kMediaPage);
      CHECK(on(config, "levelling") && on(config, "dialogue"));
      controller.setSiteProfile(QStringLiteral("youtube"), QStringLiteral("off"));
      CHECK(!controller.audioConfiguration(false, kMediaPage).value("enabled").toBool());
      CHECK(controller.audioConfiguration(false, reddit).value("enabled").toBool());
      CHECK(controller.parameterUpdateScript(kMediaPage).contains(QStringLiteral("const enabled = false;")));
      controller.setSiteProfile(QStringLiteral("youtube"), QStringLiteral("loud"));
      controller.setSiteProfile(QStringLiteral("example"), QStringLiteral("off"));
      CHECK(controller.siteProfile(QStringLiteral("youtube")) == QStringLiteral("off"));
      CHECK(controller.siteProfile(QStringLiteral("example")) == QStringLiteral("general"));
      controller.setSiteProfile(QStringLiteral("reddit"), QStringLiteral("speech"));
      controller.setEnabled(false);  // a profile never switches effects on
      CHECK(!controller.audioConfiguration(false, reddit).value("enabled").toBool());
    }
    {
      WebAudioEffectsController restored;
      CHECK(restored.siteProfile(QStringLiteral("youtube")) == QStringLiteral("off"));
      CHECK(restored.siteProfile(QStringLiteral("reddit")) == QStringLiteral("speech"));
      restored.resetSiteProfiles();
      CHECK(restored.siteProfile(QStringLiteral("youtube")) == QStringLiteral("general"));
      CHECK(restored.siteProfile(QStringLiteral("reddit")) == QStringLiteral("general"));
    }
    QSettings settings;
    settings.setValue(QStringLiteral("audioEffects/web/siteProfiles/youtube"), QStringLiteral("garbage"));
    settings.sync();
    WebAudioEffectsController damaged(nullptr, false);
    CHECK(damaged.siteProfile(QStringLiteral("youtube")) == QStringLiteral("general"));
    settings.clear();
    settings.sync();

    WebAudioEffectsController controller(nullptr, false);
    controller.setSiteProfile(QStringLiteral("youtube"), QStringLiteral("off"));
    controller.setSiteProfile(QStringLiteral("reddit"), QStringLiteral("film"));
    FakeEngineView youtube(kMediaPage);
    FakeEngineView forum(reddit);
    controller.registerEngineView(&youtube, kMediaPage);
    controller.registerEngineView(&forum, reddit);
    controller.setEnabled(true);
    CHECK(youtube.runtimeDeliveries() == 0 && !youtube.bootstrapConfig.value("enabled").toBool());
    CHECK(forum.runtimeDeliveries() == 1 && forum.bootstrapConfig.value("enabled").toBool());
    CHECK(on(forum.bootstrapConfig, "dialogue"));
    // A document may have started with another site's settings: loading an
    // "off" site sends the bypass even though no graph was ever reported.
    youtube.operations.clear();
    emit youtube.loadFinished(true);
    CHECK(youtube.operations.size() == 1 && youtube.operations.first().first == dalinira::engine::AudioOperation::Parameters);
    CHECK(!youtube.operations.first().second.value("enabled").toBool());
    // Navigation hands the next document the new site's profile.
    emit forum.urlChanged(kMediaPage);
    CHECK(!forum.bootstrapConfig.value("enabled").toBool());
    emit forum.urlChanged(reddit);
    CHECK(forum.bootstrapConfig.value("enabled").toBool() && on(forum.bootstrapConfig, "dialogue"));
    // Choosing a profile reaches open pages at once.
    youtube.operations.clear();
    controller.setSiteProfile(QStringLiteral("youtube"), QStringLiteral("general"));
    CHECK(youtube.bootstrapConfig.value("enabled").toBool());
    bool enabledUpdate = false;
    for (const auto &operation : std::as_const(youtube.operations))
      enabledUpdate = enabledUpdate || operation.second.value("enabled").toBool();
    CHECK(enabledUpdate);
    controller.setEnabled(false);
    std::cout << "[PASS] site profiles: mapping, delivery per page address, navigation, off and persistence" << std::endl;
  }

  {
    // User-added sites.
    using dalinira::audio::audioDomainFromInput;
    CHECK(audioDomainFromInput(QStringLiteral("https://www.Dizi.example/izle/1?x=1")) == QStringLiteral("dizi.example"));
    CHECK(audioDomainFromInput(QStringLiteral("  dizi.example ")) == QStringLiteral("dizi.example"));
    for (const char *bad : {"", "localhost", "127.0.0.1", "https://10.0.0.1/", "ftp://dizi.example/", "file:///etc/passwd",
                            "https://user@dizi.example/", "https://dizi.example:8080/", "com.tr", "co.uk",
                            "https://www.youtube.com/", "youtu.be", "twitter.com", "not a site"}) {
      CHECK(audioDomainFromInput(QString::fromLatin1(bad)).isEmpty());
    }
    CHECK(audioDomainFromInput(QStringLiteral("https://music.youtube.com/")) == QStringLiteral("music.youtube.com"));
    {
      // A built-in site's subdomain: its own profile wins, no extra grant, and
      // removing it falls back to the site's row.
      QSettings().clear();
      WebAudioEffectsController own(nullptr, false);
      const QUrl music(QStringLiteral("https://music.youtube.com/watch?v=1"));
      FakeEngineView player(music);
      own.registerEngineView(&player, music);
      own.setEnabled(true);
      own.setSiteProfile(QStringLiteral("youtube"), QStringLiteral("film"));
      CHECK(player.bootstrapConfig.value("dialogue").toObject().value("enabled").toBool());
      CHECK(own.addCustomSite(QStringLiteral("music.youtube.com")));
      CHECK(!player.bootstrapConfig.value("dialogue").toObject().value("enabled").toBool());
      own.setSiteProfile(QStringLiteral("music.youtube.com"), QStringLiteral("music"));
      CHECK(player.bootstrapConfig.value("levelling").toObject().value("enabled").toBool());
      CHECK(player.bootstrapConfig.value("allowedHost").toString().isEmpty());
      player.operations.clear();
      own.removeCustomSite(QStringLiteral("music.youtube.com"));
      for (const auto &operation : std::as_const(player.operations))
        CHECK(operation.second.value("enabled").toBool());
      CHECK(player.bootstrapConfig.value("dialogue").toObject().value("enabled").toBool());
      own.setEnabled(false);
    }
    QSettings().clear();
    const QUrl series(QStringLiteral("https://izle.dizi.example/b1"));
    {
      WebAudioEffectsController controller;
      CHECK(controller.customSites().isEmpty());
      CHECK(controller.addCustomSite(QStringLiteral("https://www.dizi.example/")));
      CHECK(!controller.addCustomSite(QStringLiteral("dizi.example")));
      CHECK(!controller.addCustomSite(QStringLiteral("localhost")));
      controller.setSiteProfile(QStringLiteral("dizi.example"), QStringLiteral("film"));
    }
    {
      WebAudioEffectsController restored;
      CHECK(restored.customSites() == QStringList{QStringLiteral("dizi.example")});
      CHECK(restored.siteProfile(QStringLiteral("dizi.example")) == QStringLiteral("film"));
      for (int i = 0; i < 40; ++i) restored.addCustomSite(QStringLiteral("site%1.example").arg(i));
      CHECK(restored.customSites().size() == 32);
    }
    QSettings settings;
    settings.setValue(QStringLiteral("audioEffects/web/customSites"),
                      QStringList{QStringLiteral("localhost"), QStringLiteral("ok.example"), QStringLiteral("ok.example")});
    settings.sync();
    WebAudioEffectsController damaged(nullptr, false);
    CHECK(damaged.customSites() == QStringList{QStringLiteral("ok.example")});
    settings.clear();
    settings.sync();

    WebAudioEffectsController controller(nullptr, false);
    FakeEngineView page(series);
    FakeEngineView other(kOtherPage);
    FakeEngineView youtube(kMediaPage);
    controller.registerEngineView(&page, series);
    controller.registerEngineView(&other, kOtherPage);
    controller.registerEngineView(&youtube, kMediaPage);
    controller.setEnabled(true);
    CHECK(page.runtimeDeliveries() == 0 && page.operations.isEmpty());
    CHECK(controller.addCustomSite(QStringLiteral("dizi.example")));
    CHECK(page.bootstrapConfig.value("allowedHost").toString() == QStringLiteral("izle.dizi.example"));
    CHECK(other.bootstrapConfig.value("allowedHost").toString().isEmpty() && other.operations.isEmpty());
    CHECK(youtube.bootstrapConfig.value("allowedHost").toString().isEmpty());
    CHECK(!page.operations.isEmpty());
    CHECK(page.operations.last().second.value("allowedHost").toString() == QStringLiteral("izle.dizi.example"));
    controller.setSiteProfile(QStringLiteral("dizi.example"), QStringLiteral("film"));
    CHECK(page.bootstrapConfig.value("dialogue").toObject().value("enabled").toBool());
    page.operations.clear();
    controller.removeCustomSite(QStringLiteral("dizi.example"));
    CHECK(controller.customSites().isEmpty());
    CHECK(controller.siteProfile(QStringLiteral("dizi.example")) == QStringLiteral("general"));
    bool stopped = false;
    for (const auto &operation : std::as_const(page.operations))
      stopped = stopped || !operation.second.value("enabled").toBool();
    CHECK(stopped);
    CHECK(page.bootstrapConfig.value("allowedHost").toString().isEmpty());
    controller.setEnabled(false);
    std::cout << "[PASS] user-added sites: parsing, limit, persistence, per-page grant and removal" << std::endl;
  }

  std::cout << "=== ALL WEB AUDIO EFFECTS ENGINE UNIT TESTS PASSED ===" << std::endl;
  return 0;
}
