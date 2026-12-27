#pragma once

#include <array>
#include <QHash>
#include <QIcon>
#include <QStringList>
#include <QUrl>
#include <QWidget>
#include <QTimer>
#include <QVector>
#include <QElapsedTimer>

#include <functional>

namespace dalinira::engine { class EngineView; }

class QCheckBox;
class QComboBox;
class QDial;
class QPushButton;
class QGridLayout;
class QHideEvent;
class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QShowEvent;
class QStackedWidget;
class QSlider;
class WebAudioEffectsController;
class MicrophoneLevelBar;

class AudioEffectsPage final : public QWidget {
  Q_OBJECT

 public:
  explicit AudioEffectsPage(WebAudioEffectsController *controller, QWidget *parent = nullptr);
  void setPlatformMeterSource(std::function<dalinira::engine::EngineView *()> source);
  // The browser's locally cached site icons; the page never fetches one.
  void setSiteIconProvider(std::function<QIcon(const QUrl &)> provider);
  // Navigation row of a module id ("microphone", "compressor", ...), or -1.
  int moduleRow(const char *id) const;
  void showModule(const char *id);
  // Microphone meters: one poll tick now; whether the 50 ms poll runs.
  void pollMicrophoneLevelsForTest() { pollMicrophoneLevels(); }
  bool microphonePollActiveForTest() const { return microphonePollTimer_.isActive(); }

 signals:
  void eqPresetBrowserRequested();

 protected:
  void showEvent(QShowEvent *event) override;
  void hideEvent(QHideEvent *event) override;

 private:
  void createOutputPage();
  void createEqualizerPage();
  void createReverbPage();
  void createCompressorPage();
  void createLimiterPage();
  void createBassEnhancerPage();
  void createAutoGainPage();
  void createParametricPage();
  void createCrossfeedPage();
  void createSpatialAudioPage();
  void createExciterPage();
  void createLevellingPage();
  void createDialoguePage();
  void createSiteProfilesPage();
  void createMicrophonePage();
  // Microphone page: device line, hint and Dene text; the 50 ms meter poll.
  void refreshMicrophonePanel();
  void pollMicrophoneLevels();
  void updateMicrophonePolling();
  QList<QWidget *> addSiteRow(int row, const QString &id, const QString &name, bool removable);
  void rebuildCustomSiteRows();
  void refreshSiteIcons();
  void updateFromController();
  void scheduleControllerSync();
  void updateCompressorMeterPolling();
  void updateLimiterMeterPolling();
  void updateAutoGainStatusPolling();
  void requestReductionMeter(bool limiter);
  void displayReductionMeter(bool limiter, double reductionDb, bool available);
  void invalidatePlatformMeter();
  QString currentSubpanelId() const;

  WebAudioEffectsController *controller_ = nullptr;
  std::function<dalinira::engine::EngineView *()> platformMeterSource_;
  QTimer platformMeterTimeout_;
  QTimer microphonePollTimer_;
  QElapsedTimer microphonePollClock_;
  float microphoneInputShownDb_ = -60.0f;
  float microphoneOutputShownDb_ = -60.0f;
  QLabel *microphoneDevice_ = nullptr;
  MicrophoneLevelBar *microphoneInputMeter_ = nullptr;
  MicrophoneLevelBar *microphoneOutputMeter_ = nullptr;
  QLabel *microphoneInputValue_ = nullptr;
  QLabel *microphoneOutputValue_ = nullptr;
  QLabel *microphoneReduction_ = nullptr;
  int microphoneReductionHold_ = 0;  // poll ticks the reduction label stays up
  QLabel *microphoneHint_ = nullptr;
  QPushButton *microphoneTry_ = nullptr;
  quint64 platformMeterGeneration_ = 0;
  QCheckBox *globalToggle_ = nullptr;
  QLabel *globalStateLabel_ = nullptr;  // "Ses Efektleri • AÇIK/KAPALI"; not clickable
  QCheckBox *reverbToggle_ = nullptr;
  QCheckBox *compressorToggle_ = nullptr;
  QCheckBox *limiterToggle_ = nullptr;
  QCheckBox *bassEnhancerToggle_ = nullptr;
  QCheckBox *autoGainToggle_ = nullptr;
  QLabel *statusLabel_ = nullptr;
  QListWidget *navigation_ = nullptr;
  QStackedWidget *pages_ = nullptr;
  QDial *preampDial_ = nullptr;
  QLabel *preampValue_ = nullptr;
  QVector<QSlider *> equalizerSliders_;
  QVector<QLabel *> equalizerValues_;
  QDial *bassDial_ = nullptr;
  QDial *midDial_ = nullptr;
  QDial *trebleDial_ = nullptr;
  QDial *stereoExpanderDial_ = nullptr;
  QLabel *bassValue_ = nullptr;
  QLabel *midValue_ = nullptr;
  QLabel *trebleValue_ = nullptr;
  QLabel *stereoExpanderValue_ = nullptr;
  QComboBox *acousticSpaceSelect_ = nullptr;
  QSlider *balanceSlider_ = nullptr;
  QLabel *balanceValue_ = nullptr;
  QHash<QString, QCheckBox *> moduleToggles_;
  QDial *reverbRoomSizeDial_ = nullptr;
  QDial *reverbDampingDial_ = nullptr;
  QDial *reverbWetDryDial_ = nullptr;
  QDial *reverbHfRatioDial_ = nullptr;
  QDial *reverbInputGainDial_ = nullptr;
  QLabel *reverbRoomSizeValue_ = nullptr;
  QLabel *reverbDampingValue_ = nullptr;
  QLabel *reverbWetDryValue_ = nullptr;
  QLabel *reverbHfRatioValue_ = nullptr;
  QLabel *reverbInputGainValue_ = nullptr;
  QDial *compressorThresholdDial_ = nullptr;
  QDial *compressorRatioDial_ = nullptr;
  QDial *compressorAttackDial_ = nullptr;
  QDial *compressorReleaseDial_ = nullptr;
  QDial *compressorMakeupDial_ = nullptr;
  QDial *compressorKneeDial_ = nullptr;
  QLabel *compressorThresholdValue_ = nullptr;
  QLabel *compressorRatioValue_ = nullptr;
  QLabel *compressorAttackValue_ = nullptr;
  QLabel *compressorReleaseValue_ = nullptr;
  QLabel *compressorMakeupValue_ = nullptr;
  QLabel *compressorKneeValue_ = nullptr;
  QLabel *compressorGainReductionValue_ = nullptr;
  QProgressBar *compressorGainReductionMeter_ = nullptr;
  QDial *limiterCeilingDial_ = nullptr;
  QDial *limiterReleaseDial_ = nullptr;
  QDial *limiterLookaheadDial_ = nullptr;
  QDial *limiterGainDial_ = nullptr;
  QLabel *limiterCeilingValue_ = nullptr;
  QLabel *limiterReleaseValue_ = nullptr;
  QLabel *limiterLookaheadValue_ = nullptr;
  QLabel *limiterGainValue_ = nullptr;
  QLabel *limiterReductionValue_ = nullptr;
  QProgressBar *limiterReductionMeter_ = nullptr;
  QDial *bassEnhancerFrequencyDial_ = nullptr;
  QDial *bassEnhancerGainDial_ = nullptr;
  QDial *bassEnhancerHarmonicsDial_ = nullptr;
  QDial *bassEnhancerWidthDial_ = nullptr;
  QDial *bassEnhancerMixDial_ = nullptr;
  QLabel *bassEnhancerFrequencyValue_ = nullptr;
  QLabel *bassEnhancerGainValue_ = nullptr;
  QLabel *bassEnhancerHarmonicsValue_ = nullptr;
  QLabel *bassEnhancerWidthValue_ = nullptr;
  QLabel *bassEnhancerMixValue_ = nullptr;
  QDial *autoGainTargetDial_ = nullptr;
  QDial *autoGainMaxGainDial_ = nullptr;
  QLabel *autoGainTargetValue_ = nullptr;
  QLabel *autoGainMaxGainValue_ = nullptr;
  // Level (percent), delay (tenths of a millisecond), cutoff (Hz).
  std::array<QComboBox *, 6> parametricTypes_{};
  std::array<QDial *, 18> parametricDials_{};  // per band: frequency, gain, Q
  std::array<QLabel *, 18> parametricValues_{};
  std::array<QPushButton *, 6> parametricPresets_{};
  std::array<QDial *, 3> crossfeedDials_{};
  std::array<QLabel *, 3> crossfeedValues_{};
  QLabel *crossfeedSpatialNote_ = nullptr;
  // Spatial audio: headphone / speakers / rotate buttons, a dial page per
  // mode, and every dial with its value label and setting name.
  std::array<QPushButton *, 3> spatialModeButtons_{};
  QStackedWidget *spatialModePages_ = nullptr;
  struct SpatialDial { QDial *dial = nullptr; QLabel *value = nullptr; QString param; };
  std::array<SpatialDial, 8> spatialDials_{};
  // Amount (percent), frequency (Hz), mix (percent).
  std::array<QDial *, 3> exciterDials_{};
  std::array<QLabel *, 3> exciterValues_{};
  std::array<QDial *, 2> levellingDials_{};
  std::array<QLabel *, 2> levellingValues_{};
  QDial *nightDial_ = nullptr;
  QLabel *nightValue_ = nullptr;
  QDial *loudnessDial_ = nullptr;
  QLabel *loudnessValue_ = nullptr;
  QDial *dialogueDial_ = nullptr;
  QLabel *dialogueValue_ = nullptr;
  QHash<QString, QComboBox *> siteProfileCombos_;
  QCheckBox *siteWhitelistToggle_ = nullptr;
  std::function<QIcon(const QUrl &)> siteIconProvider_;
  QHash<QString, QLabel *> siteIcons_;
  QHash<QString, QList<QWidget *>> customSiteRows_;
  QStringList shownCustomSites_;
  QGridLayout *siteGrid_ = nullptr;
  QLineEdit *siteInput_ = nullptr;
  QLabel *siteError_ = nullptr;
  QTimer controllerSyncTimer_;
  QTimer compressorMeterTimer_;
  QTimer limiterMeterTimer_;
  QTimer autoGainStatusTimer_;
};
