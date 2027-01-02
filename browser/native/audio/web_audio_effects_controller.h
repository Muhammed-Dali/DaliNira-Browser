#pragma once

#include <array>

#include <QObject>
#include <QHash>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QStringList>
#include <QVector>
#include <functional>
#include <memory>


namespace dalinira::engine {
class EngineView;
struct DocumentScript;
enum class AudioOperation;
}

namespace dalinira::audio {
struct AudioDspParams;
class PipeWireAudioBridge;
class MicrophoneEffectsController;
class SpectrumTap;
}

#include "../desktop_tabs/tab_performance_manager.h"

// DaliNira's Web Audio effects engine (EQ, tone, reverb, compressor,
// limiter, bass enhancer, auto gain) for web media. The DSP runs in each page
// as a Web Audio graph built from the DALI modules compiled from
// browser/dali/*.dl; tab pages register their EngineView, and the Gecko host's
// fixed audio actor runs the operations.
class WebAudioEffectsController final : public QObject {
  Q_OBJECT

 public:
  struct Status {
    bool engineAvailable = false;
    bool enabled = true;
    int attachedMediaCount = 0;
    QVector<int> sampleRates;
    QString detail;
    // The DSP graph cannot run (module missing, graph/runtime error). Kept as
    // state so the UI never has to parse the localized `detail` text.
    bool hardFailure = false;
    // Catalog key + arguments behind `detail`, so the UI can re-render it in
    // the current language after a live switch.
    QString detailKey;
    QStringList detailArgs;
  };

  // Lightweight counters (tests; DALINIRA_FEATURE_DIAGNOSTICS logging).
  struct Diagnostics {
    quint64 scriptsSent = 0;        // scripts run in, or installed into, pages
    quint64 scriptBytesSent = 0;
    quint64 bootstrapsSent = 0;     // full DALI runtime deliveries
    quint64 injectionBuilds = 0;    // full runtime script (re)builds
    quint64 moduleLoads = 0;        // DALI module files read (once each)
    quint64 moduleRejects = 0;      // DALI module files that failed validation
  };

  // A compiled DALI module (build/dali/*.generated.js, from a .dl preset).
  // Rejects empty, oversized, non-UTF-8, binary, foreign, truncated or
  // unsupported-version files; `error` names the reason.
  static bool validateDaliModule(const QByteArray &bytes, QString *error = nullptr);
  static constexpr qint64 kMaxDaliModuleBytes = 512 * 1024;

  explicit WebAudioEffectsController(QObject *parent = nullptr, bool persistenceEnabled = true);
  ~WebAudioEffectsController() override;

  bool enabled() const { return enabled_; }
  bool persistenceEnabled() const { return persistenceEnabled_; }
  double preampDb() const { return preampDb_; }
  static const QVector<int> &equalizerFrequencies();
  QVector<double> equalizerBands() const { return equalizerBands_; }
  double equalizerBand(int index) const;
  bool isEqualizerActive() const;
  double bassDb() const { return bassDb_; }
  double midDb() const { return midDb_; }
  double trebleDb() const { return trebleDb_; }
  bool isToneActive() const;
  double stereoExpanderPercent() const { return stereoExpanderPercent_; }
  double balance() const { return balance_; }
  bool isSpatialActive() const;
  QString acousticSpace() const { return acousticSpace_; }
  // Module state is deliberately separate from the master Web DSP switch.
  // Stages 3-6 give Reverb, Dynamic Compressor, Limiter and Bass Enhancer processing
  // implementations; the same persistence surface is reserved for later stages.
  bool moduleEnabled(const QString &moduleId) const;
  bool reverbEnabled() const;
  double reverbRoomSizeMs() const { return reverbRoomSizeMs_; }
  double reverbDamping() const { return reverbDamping_; }
  double reverbWetDryDb() const { return reverbWetDryDb_; }
  double reverbHfRatio() const { return reverbHfRatio_; }
  double reverbInputGainDb() const { return reverbInputGainDb_; }
  QString reverbPreset() const { return reverbPreset_; }
  bool compressorEnabled() const;
  double compressorThresholdDb() const { return compressorThresholdDb_; }
  double compressorRatio() const { return compressorRatio_; }
  double compressorAttackMs() const { return compressorAttackMs_; }
  double compressorReleaseMs() const { return compressorReleaseMs_; }
  double compressorMakeupDb() const { return compressorMakeupDb_; }
  double compressorKneeDb() const { return compressorKneeDb_; }
  QString compressorPreset() const { return compressorPreset_; }
  bool limiterEnabled() const;
  double limiterCeilingDb() const { return limiterCeilingDb_; }
  double limiterReleaseMs() const { return limiterReleaseMs_; }
  double limiterLookaheadMs() const { return limiterLookaheadMs_; }
  double limiterGainDb() const { return limiterGainDb_; }
  QString limiterPreset() const { return limiterPreset_; }
  bool bassEnhancerEnabled() const;
  double bassEnhancerFrequencyHz() const { return bassEnhancerFrequencyHz_; }
  double bassEnhancerGainDb() const { return bassEnhancerGainDb_; }
  double bassEnhancerHarmonicsPercent() const { return bassEnhancerHarmonicsPercent_; }
  double bassEnhancerWidth() const { return bassEnhancerWidth_; }
  double bassEnhancerMixPercent() const { return bassEnhancerMixPercent_; }
  bool bassEnhancerDeep() const { return bassEnhancerDeep_; }
  bool autoGainEnabled() const;
  double autoGainTargetDbfs() const { return autoGainTargetDbfs_; }
  double autoGainMaxGainDb() const { return autoGainMaxGainDb_; }
  QString autoGainSpeed() const { return autoGainSpeed_; }
  QString autoGainPreset() const { return autoGainPreset_; }
  bool crossfeedEnabled() const;
  double crossfeedLevelPercent() const { return crossfeedLevelPercent_; }
  double crossfeedDelayMs() const { return crossfeedDelayMs_; }
  double crossfeedCutoffHz() const { return crossfeedCutoffHz_; }
  // Spatial audio (Uzamsal Ses). Modes: "headphone", "speakers", "rotate".
  bool spatialAudioEnabled() const;
  QString spatialAudioMode() const { return spatialAudioMode_; }
  double spatialAudioAngleDeg() const { return spatialAudioAngleDeg_; }
  double spatialAudioHeadphoneRoomPercent() const { return spatialAudioHeadphoneRoomPercent_; }
  double spatialAudioRotateRoomPercent() const { return spatialAudioRotateRoomPercent_; }
  double spatialAudioMixPercent() const { return spatialAudioMixPercent_; }
  double spatialAudioWidthPercent() const { return spatialAudioWidthPercent_; }
  double spatialAudioRotationHz() const { return spatialAudioRotationHz_; }
  bool exciterEnabled() const;
  double exciterAmountPercent() const { return exciterAmountPercent_; }
  double exciterFrequencyHz() const { return exciterFrequencyHz_; }
  double exciterMixPercent() const { return exciterMixPercent_; }
  bool levellingEnabled() const;
  double levellingTargetDb() const { return levellingTargetDb_; }
  double levellingMaxGainDb() const { return levellingMaxGainDb_; }
  bool nightEnabled() const;
  double nightStrengthPercent() const { return nightStrengthPercent_; }
  // One band of the parametric EQ. type: 0 bell, 1 low shelf, 2 high shelf,
  // 3 low pass, 4 high pass, 5 notch, 6 band pass.
  struct ParametricBand {
    int type = 0;
    double freqHz = 1000.0;
    double gainDb = 0.0;
    double q = 1.0;
  };
  static constexpr int kParametricBandCount = 6;
  static QStringList parametricPresetIds();
  bool parametricEnabled() const;
  ParametricBand parametricBand(int index) const;
  // The preset whose values are all in use now, or empty.
  QString parametricPreset() const;
  bool loudnessEnabled() const;
  double loudnessStrengthPercent() const { return loudnessStrengthPercent_; }
  bool dialogueEnabled() const;
  double dialogueStrengthPercent() const { return dialogueStrengthPercent_; }
  dalinira::PerformancePolicyMode performancePolicyMode() const { return policyMode_; }
  bool isPanelVisible() const { return panelVisible_; }
  QString activeSubpanelId() const { return activeSubpanelId_; }
  Status status() const { return status_; }
  Diagnostics diagnostics() const { return diagnostics_; }
  void resetDiagnostics() { diagnostics_ = {}; }

  // Tab pages, through the engine-neutral EngineView (the Gecko host's fixed
  // audio actor runs the operations).
  void registerEngineView(dalinira::engine::EngineView *view, const QUrl &initialUrl = QUrl());
  void unregisterEngineView(dalinira::engine::EngineView *view);
  void applyToEngineView(dalinira::engine::EngineView *view);
  // May the local player start now, effects included? True when nothing in
  // the page has to be prepared: effects off (also for this page), or applied
  // by the native bridge outside the page. Else asks the page to prepare.
  bool localPlaybackReady(dalinira::engine::EngineView *view);
  void requestPlatformReduction(dalinira::engine::EngineView *view, bool limiter,
                                std::function<void(double, bool)> done);
  int registeredPageCount() const;
  int audioEnabledWebViewCount() const;
  int activeGraphViewCount() const;

  // Optional DaliNira-only native PipeWire DSP bridge (Linux). When active, all
  // normal Gecko audio (including DRM/Widevine sites like Spotify and Netflix)
  // is processed in real time without Web Audio double-processing.
  void attachNativePipeWireBridge(dalinira::audio::PipeWireAudioBridge *bridge);
  bool isNativePipeWireActive() const;
  // The processed sound of the connected native bridge, or null without one.
  std::shared_ptr<dalinira::audio::SpectrumTap> spectrumTap() const;
  // Live spectrum bars above the 32-band equalizer (appearance only; the
  // sound never depends on them).
  static QStringList spectrumStyleIds();
  static QStringList spectrumPaletteIds();
  bool spectrumShown() const { return spectrumShown_; }
  QString spectrumStyle() const { return spectrumStyle_; }
  QString spectrumPalette() const { return spectrumPalette_; }
  // The same bars in the Media Player, in the equalizer's colour; switched
  // and styled apart from the equalizer's. Off until switched on there, center
  // bass at first.
  bool playerBarsShown() const { return playerBarsShown_; }
  QString playerBarsStyle() const { return playerBarsStyle_; }
  // Meeting microphone A2: the "Mikrofon" card of the Audio Effects page.
  void setMicrophoneEffects(dalinira::audio::MicrophoneEffectsController *microphone) { microphoneEffects_ = microphone; }
  dalinira::audio::MicrophoneEffectsController *microphoneEffects() const { return microphoneEffects_; }
#ifdef DALINIRA_PIPEWIRE_TEST_HOOKS
  dalinira::audio::AudioDspParams nativeDspParamsForTest() const;
  bool nativeReopenPendingForTest() const;
  int nativeReopenIntervalForTest() const;
  void fireNativeReopenForTest();
#endif

  // Sites the user added by domain; effects and profiles work there too.
  static constexpr int kMaxCustomSites = 32;
  QStringList customSites() const { return customSites_; }
  bool addCustomSite(const QString &input);
  void removeCustomSite(const QString &domain);

 public slots:
  void setEnabled(bool enabled);
  void setSpectrumShown(bool shown);
  void setSpectrumStyle(const QString &styleId);
  void setSpectrumPalette(const QString &paletteId);
  void setPlayerBarsShown(bool shown);
  bool setPlayerBarsStyle(const QString &styleId);
  void setPreampDb(double db);
  void resetOutput();
  void setEqualizerBand(int index, double db);
  // A preset preview must affect the live WebAudio graph but must not write
  // QSettings.  Keeping this operation on the controller prevents a second
  // EQ state from drifting away from the DSP state.
  void previewEqualizerBands(const QVector<double> &bands);
  void commitEqualizerBands(const QVector<double> &bands);
  void setBassDb(double db);
  void setMidDb(double db);
  void setTrebleDb(double db);
  void setStereoExpanderPercent(double percent);
  void setBalance(double value);
  void setAcousticSpace(const QString &space);
  void resetEqualizer();
  void resetEqualizerModule();
  void setModuleEnabled(const QString &moduleId, bool enabled);
  void setReverbEnabled(bool enabled);
  void setReverbRoomSizeMs(double value);
  void setReverbDamping(double value);
  void setReverbWetDryDb(double value);
  void setReverbHfRatio(double value);
  void setReverbInputGainDb(double value);
  void applyReverbPreset(const QString &presetId);
  void resetReverb();
  void setCompressorEnabled(bool enabled);
  void setCompressorThresholdDb(double value);
  void setCompressorRatio(double value);
  void setCompressorAttackMs(double value);
  void setCompressorReleaseMs(double value);
  void setCompressorMakeupDb(double value);
  void setCompressorKneeDb(double value);
  void applyCompressorPreset(const QString &presetId);
  void resetCompressor();
  void requestCompressorGainReduction();
  void setLimiterEnabled(bool enabled);
  void setLimiterCeilingDb(double value);
  void setLimiterReleaseMs(double value);
  void setLimiterLookaheadMs(double value);
  void setLimiterGainDb(double value);
  void applyLimiterPreset(const QString &presetId);
  void resetLimiter();
  void requestLimiterReduction();
  void setBassEnhancerEnabled(bool enabled);
  void setBassEnhancerFrequencyHz(double value);
  void setBassEnhancerGainDb(double value);
  void setBassEnhancerHarmonicsPercent(double value);
  void setBassEnhancerWidth(double value);
  void setBassEnhancerMixPercent(double value);
  void applyBassEnhancerDeep();
  void resetBassEnhancer();
  void setAutoGainEnabled(bool enabled);
  void setAutoGainTargetDbfs(double value);
  void setAutoGainMaxGainDb(double value);
  void applyAutoGainPreset(const QString &presetId);
  void resetAutoGain();
  void setCrossfeedEnabled(bool enabled);
  void setCrossfeedLevelPercent(double value);
  void setCrossfeedDelayMs(double value);
  void setCrossfeedCutoffHz(double value);
  void resetCrossfeed();
  void setSpatialAudioEnabled(bool enabled);
  void setSpatialAudioMode(const QString &mode);
  void setSpatialAudioAngleDeg(double value);
  void setSpatialAudioHeadphoneRoomPercent(double value);
  void setSpatialAudioRotateRoomPercent(double value);
  void setSpatialAudioMixPercent(double value);
  void setSpatialAudioWidthPercent(double value);
  void setSpatialAudioRotationHz(double value);
  void resetSpatialAudio();
  void setExciterEnabled(bool enabled);
  void setExciterAmountPercent(double value);
  void setExciterFrequencyHz(double value);
  void setExciterMixPercent(double value);
  void resetExciter();
  void setLevellingEnabled(bool enabled);
  void setLevellingTargetDb(double value);
  void setLevellingMaxGainDb(double value);
  void resetLevelling();
  void setNightEnabled(bool enabled);
  void setNightStrengthPercent(double value);
  void resetNight();
  void setParametricEnabled(bool enabled);
  void setParametricBand(int index, int type, double freqHz, double gainDb, double q);
  void applyParametricPreset(const QString &presetId);
  void resetParametric();
  void setLoudnessEnabled(bool enabled);
  void setLoudnessStrengthPercent(double value);
  void resetLoudness();
  void setDialogueEnabled(bool enabled);
  void setDialogueStrengthPercent(double value);
  void resetDialogue();
  // Per-site profile: "general", "music", "film", "speech" or "off".
  QString siteProfile(const QString &siteId) const;
  void setSiteProfile(const QString &siteId, const QString &profile);
  void resetSiteProfiles();
  // Whitelist mode: when enabled, effects apply only to sites of the profile
  // list (built-in or user-added) whose profile is not "off", and to the local
  // player; every other site is bypassed.
  bool siteWhitelistMode() const { return siteWhitelistMode_; }
  void setSiteWhitelistMode(bool enabled);
  void setPerformancePolicyMode(dalinira::PerformancePolicyMode mode);
  void setPanelVisible(bool visible, const QString &activeSubpanelId = QString());
  void applyToAllWebViews();
  QString injectionScript(const QUrl &localPlayer = {}, const QUrl &pageUrl = {}) const;
  // view: the page object, so the local player keeps its effects in whitelist mode.
  QJsonObject audioConfiguration(bool bootstrap = false, const QUrl &pageUrl = {},
                                 const QObject *view = nullptr) const;
  QString parameterUpdateScript(const QUrl &pageUrl = {}) const;
  QString equalizerBandUpdateScript(int index) const;

 signals:
  void stateChanged();
  void statusChanged(const WebAudioEffectsController::Status &status);
  void spectrumSettingsChanged();
  void compressorGainReductionChanged(double reductionDb, bool available);
  void limiterReductionChanged(double reductionDb, bool available);

 private:
  void applyEnabled(bool enabled);
  // A registered tab page, whichever engine renders it.
  struct Page {
    QPointer<QObject> object;
    QPointer<dalinira::engine::EngineView> engine;
  };
  struct DaliModule {
    const char *relativePath = nullptr;
    bool loaded = false;
    QString source;  // empty when missing or invalid
  };
  enum ModuleIndex { OutputModule, EqModule, CompressorModule, LimiterModule, BassEnhancerModule, AutoGainModule, ModuleCount };

  QString moduleSource(ModuleIndex index) const;
  QString daliModuleSource() const { return moduleSource(OutputModule); }
  QString daliEqModuleSource() const { return moduleSource(EqModule); }
  QString daliCompressorModuleSource() const { return moduleSource(CompressorModule); }
  QString daliLimiterModuleSource() const { return moduleSource(LimiterModule); }
  QString daliBassEnhancerModuleSource() const { return moduleSource(BassEnhancerModule); }
  QString daliAutoGainModuleSource() const { return moduleSource(AutoGainModule); }
  QString buildInjectionScript(const QUrl &pageUrl) const;

  void registerPage(const Page &page, const QUrl &initialUrl);
  void unregisterPage(const QObject *object);
  const Page *findPage(const QObject *object) const;
  void prunePages();
  static QUrl pageUrl(const Page &page);
  static bool pageAlive(const Page &page);
  void runInPage(const Page &page, dalinira::engine::AudioOperation operation, const QJsonObject &arguments,
                 const QString &script, std::function<void(const QVariant &)> callback = {});
  void applyToPage(const Page &page);
  void applySiteProfilesNow();
  QString customSiteFor(const QUrl &url) const;
  QString siteIdFor(const QUrl &url) const;
  QString effectiveSiteProfile(const QObject *view, const QUrl &url) const;
  bool isAudioEligibleView(const QObject *view, const QUrl &url) const;
  void markGraphState(const QPointer<QObject> &object, const QVariant &result) const;
  void applyEqualizerBandToPage(const Page &page, int index);
  void bootstrapPage(const Page &page);
  void updateAudioPolicyForPage(const Page &page, const QUrl &url);
  void updateStatusFromResult(const QVariant &result);
  dalinira::audio::AudioDspParams buildDspParams() const;
  void refreshSoundPage();
  void expectSoundFrom(const Page &page);
  void syncNativePipeWireParams();
  void updateNativePipeWireStatus(bool streaming, int sampleRate);
  // A bridge is attached (for the whole session, connected or not): in-page
  // Web Audio stays off. isNativePipeWireActive() = connected right now.
  bool isNativePipeWireMode() const;
  void showNativeReconnectingStatus();
  void scheduleNativeOutputReopen();
  void runNativeOutputReopen();
  void persist();
  void schedulePersist();
  void scheduleApply();
  void scheduleReverbStateChange(bool clearPreset);
  void scheduleCompressorStateChange(bool clearPreset);
  void scheduleLimiterStateChange(bool clearPreset);
  void scheduleBassEnhancerStateChange(bool clearDeep);
  void scheduleAutoGainStateChange();
  void scheduleCrossfeedStateChange();
  void scheduleSpatialAudioStateChange();
  void scheduleExciterStateChange();
  void scheduleLevellingStateChange();

  QVector<Page> pages_;
  QSet<const QObject *> bootstrapPages_;
  QSet<int> pendingEqualizerBands_;
  quint64 masterEnableGeneration_ = 0;
  bool forceFullReapply_ = false;
  bool enabled_ = true;         // in effect now
  bool storedEnabled_ = false;  // the user's setting (simple mode leaves it alone)
  double preampDb_ = 0.0;
  QVector<double> equalizerBands_;
  double bassDb_ = 0.0;
  double midDb_ = 0.0;
  double trebleDb_ = 0.0;
  double stereoExpanderPercent_ = 100.0;
  double balance_ = 0.0;
  QString acousticSpace_ = QStringLiteral("off");
  QHash<QString, bool> moduleEnabledStates_;
  double reverbRoomSizeMs_ = 1000.0;
  double reverbDamping_ = 0.5;
  double reverbWetDryDb_ = -10.0;
  double reverbHfRatio_ = 0.7;
  double reverbInputGainDb_ = 0.0;
  QString reverbPreset_;
  double compressorThresholdDb_ = -20.0;
  double compressorRatio_ = 4.0;
  double compressorAttackMs_ = 10.0;
  double compressorReleaseMs_ = 100.0;
  double compressorMakeupDb_ = 0.0;
  double compressorKneeDb_ = 3.0;
  QString compressorPreset_;
  bool compressorMeterRequestPending_ = false;
  quint64 compressorMeterRequestGeneration_ = 0;
  double limiterCeilingDb_ = -0.3;
  double limiterReleaseMs_ = 50.0;
  double limiterLookaheadMs_ = 5.0;
  double limiterGainDb_ = 0.0;
  QString limiterPreset_;
  bool limiterMeterRequestPending_ = false;
  quint64 limiterMeterRequestGeneration_ = 0;
  double bassEnhancerFrequencyHz_ = 80.0;
  double bassEnhancerGainDb_ = 6.0;
  double bassEnhancerHarmonicsPercent_ = 50.0;
  double bassEnhancerWidth_ = 1.5;
  double bassEnhancerMixPercent_ = 50.0;
  bool bassEnhancerDeep_ = false;
  double autoGainTargetDbfs_ = -14.0;
  double autoGainMaxGainDb_ = 12.0;
  QString autoGainSpeed_ = QStringLiteral("medium");
  QString autoGainPreset_ = QStringLiteral("balanced");
  double crossfeedLevelPercent_ = 30.0;
  double crossfeedDelayMs_ = 0.3;
  double crossfeedCutoffHz_ = 700.0;
  QString spatialAudioMode_ = QStringLiteral("headphone");
  double spatialAudioAngleDeg_ = 30.0;
  double spatialAudioHeadphoneRoomPercent_ = 35.0;
  double spatialAudioRotateRoomPercent_ = 45.0;
  double spatialAudioMixPercent_ = 100.0;
  double spatialAudioWidthPercent_ = 50.0;
  double spatialAudioRotationHz_ = 0.08;
  double exciterAmountPercent_ = 40.0;
  double exciterFrequencyHz_ = 3000.0;
  double exciterMixPercent_ = 30.0;
  double levellingTargetDb_ = -16.0;
  double levellingMaxGainDb_ = 12.0;
  double nightStrengthPercent_ = 50.0;
  double loudnessStrengthPercent_ = 50.0;
  std::array<ParametricBand, kParametricBandCount> parametricBands_;
  double dialogueStrengthPercent_ = 50.0;
  QHash<QString, QString> siteProfiles_;  // only non-general
  QStringList customSites_;
  bool siteWhitelistMode_ = false;
  bool spectrumShown_ = true;
  QString spectrumStyle_ = QStringLiteral("bars");
  QString spectrumPalette_ = QStringLiteral("blue");
  bool playerBarsShown_ = false;
  QString playerBarsStyle_ = QStringLiteral("center");
  dalinira::PerformancePolicyMode policyMode_ = dalinira::PerformancePolicyMode::Balanced;
  bool panelVisible_ = false;
  QString activeSubpanelId_;
  Status status_;
  mutable Diagnostics diagnostics_;
  mutable DaliModule modules_[ModuleCount];
  // The full runtime is ~50 KB plus the modules; it is rebuilt only when the
  // configuration it embeds changed (keyed by the parameter script).
  mutable QString injectionScriptCache_;
  mutable QString injectionScriptKey_;
  QTimer persistTimer_;
  QTimer applyTimer_;
  QTimer nativeReopenTimer_;  // next reopen attempt after a PipeWire rebuild
  int nativeReopenAttempt_ = 0;
  bool persistenceEnabled_ = true;
  QPointer<dalinira::audio::PipeWireAudioBridge> nativePipeWireBridge_;
  dalinira::audio::MicrophoneEffectsController *microphoneEffects_ = nullptr;
  // The page whose site profile the native DSP uses: the audible one, or with
  // none audible the one that is expected to sound next.
  QPointer<QObject> soundPage_;
  QUrl soundUrl_;
  friend int main(int argc, char *argv[]);
};

Q_DECLARE_METATYPE(WebAudioEffectsController::Status)
