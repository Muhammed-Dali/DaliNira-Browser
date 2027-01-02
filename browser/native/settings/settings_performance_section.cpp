#include "settings_page.h"
#include "settings_ui_helpers.h"
#include "duration_button.h"
#include "tab_performance_manager.h"
#include "core/power_saver.h"
#include "system_memory_pressure_monitor.h"
#include "process_tree_memory.h"
#include "tab_hover_preview.h"
#include "i18n/language_manager.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QLocale>
#include <QTimer>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QStyle>
#include <vector>
#include "i18n/i18n.h"

using namespace dalinira::settings_ui;

QWidget *SettingsPage::createPerformanceSection() {
  Section section = makeSection(
      I18n::text(QStringLiteral("settings.category.performance")),
      I18n::text(QStringLiteral("settings.performance.description")));

  auto *perfManager = hooks_.performanceManager ? hooks_.performanceManager() : nullptr;

  // --------------------------------------------------------------------------
  // Card 1: SEKME UYKUSU — the tab sleep policy
  // --------------------------------------------------------------------------
  auto *modeCard = makeCard(section.page, I18n::text(QStringLiteral("settings.performance.tab_sleep_card")));

  auto *cardsContainer = new QWidget(modeCard);
  cardsContainer->setObjectName(QStringLiteral("settings-mode-container"));
  auto *cardsLayout = new QVBoxLayout(cardsContainer);
  cardsLayout->setContentsMargins(18, 14, 18, 14);
  cardsLayout->setSpacing(10);

  struct ModeCardInfo {
    dalinira::PerformancePolicyMode mode;
    QString title;
    QString badge;
    QString description;
  };

  const std::vector<ModeCardInfo> modeInfos = {
    { dalinira::PerformancePolicyMode::Off,
      I18n::text(QStringLiteral("common.off")),
      QString(),
      I18n::text(QStringLiteral("settings.performance.mode_off_desc")) },
    { dalinira::PerformancePolicyMode::Balanced,
      I18n::text(QStringLiteral("common.balanced")),
      I18n::text(QStringLiteral("common.recommended")),
      I18n::text(QStringLiteral("settings.performance.mode_balanced_desc")) },
    { dalinira::PerformancePolicyMode::MemorySaver,
      I18n::text(QStringLiteral("shield.aggressive")),
      I18n::text(QStringLiteral("settings.performance.badge_max_saving")),
      I18n::text(QStringLiteral("settings.performance.mode_aggressive_desc")) }
  };

  QVector<QFrame *> modeFrameWidgets;
  QVector<QRadioButton *> modeRadioButtons;

  QSettings preferences;
  const QString initialModeStr = preferences.value(QStringLiteral("performance/policyMode"), QStringLiteral("balanced")).toString().toLower();
  dalinira::PerformancePolicyMode currentMode = dalinira::PerformancePolicyMode::Balanced;
  if (perfManager) {
    currentMode = perfManager->policyMode();
  } else if (initialModeStr == QLatin1String("off")) {
    currentMode = dalinira::PerformancePolicyMode::Off;
  } else if (initialModeStr == QLatin1String("memory_saver")) {
    currentMode = dalinira::PerformancePolicyMode::MemorySaver;
  }
  // The legacy "maximum performance" mode is shown as Balanced (its closest option).
  if (currentMode == dalinira::PerformancePolicyMode::MaximumPerformance) currentMode = dalinira::PerformancePolicyMode::Balanced;

  auto *btnGroup = new QButtonGroup(cardsContainer);

  for (size_t i = 0; i < modeInfos.size(); ++i) {
    const auto &info = modeInfos[i];
    auto *frame = new QFrame(cardsContainer);
    frame->setObjectName(QStringLiteral("settings-mode-card"));
    frame->setProperty("selected", info.mode == currentMode);
    frame->setCursor(Qt::PointingHandCursor);

    auto *fLayout = new QHBoxLayout(frame);
    fLayout->setContentsMargins(16, 12, 16, 12);
    fLayout->setSpacing(12);

    auto *radio = new QRadioButton(frame);
    radio->setChecked(info.mode == currentMode);
    radio->setAccessibleName(info.title);
    radio->setAccessibleDescription(info.description);
    btnGroup->addButton(radio, static_cast<int>(i));
    modeRadioButtons.push_back(radio);

    auto *textBox = new QWidget(frame);
    auto *tLayout = new QVBoxLayout(textBox);
    tLayout->setContentsMargins(0, 0, 0, 0);
    tLayout->setSpacing(2);

    auto *titleRow = new QWidget(textBox);
    auto *trLayout = new QHBoxLayout(titleRow);
    trLayout->setContentsMargins(0, 0, 0, 0);
    trLayout->setSpacing(8);

    auto *titleLabel = new QLabel(info.title, titleRow);
    titleLabel->setObjectName(QStringLiteral("settings-mode-title"));
    trLayout->addWidget(titleLabel);

    if (!info.badge.isEmpty()) {
      auto *badgeLabel = new QLabel(info.badge, titleRow);
      badgeLabel->setObjectName(QStringLiteral("settings-mode-badge"));
      trLayout->addWidget(badgeLabel);
    }
    trLayout->addStretch(1);

    auto *descLabel = new QLabel(info.description, textBox);
    descLabel->setObjectName(QStringLiteral("settings-mode-desc"));
    descLabel->setWordWrap(true);

    tLayout->addWidget(titleRow);
    tLayout->addWidget(descLabel);

    fLayout->addWidget(radio, 0, Qt::AlignVCenter);
    fLayout->addWidget(textBox, 1, Qt::AlignVCenter);

    cardsLayout->addWidget(frame);
    modeFrameWidgets.push_back(frame);
  }

  // Shows the selected card (no policy change).
  auto showModeSelection = [modeInfos, modeFrameWidgets, modeRadioButtons](int index) {
    if (index < 0 || index >= static_cast<int>(modeInfos.size())) return;
    for (int i = 0; i < static_cast<int>(modeFrameWidgets.size()); ++i) {
      const bool isSelected = (i == index);
      modeFrameWidgets[i]->setProperty("selected", isSelected);
      modeFrameWidgets[i]->style()->unpolish(modeFrameWidgets[i]);
      modeFrameWidgets[i]->style()->polish(modeFrameWidgets[i]);
      if (modeRadioButtons[i]->isChecked() != isSelected) modeRadioButtons[i]->setChecked(isSelected);
    }
  };
  // The policy changed elsewhere (Settings › Features "Tab sleeping").
  if (perfManager) {
    connect(perfManager, &dalinira::TabPerformanceManager::policyModeChanged, cardsContainer,
            [modeInfos, showModeSelection](dalinira::PerformancePolicyMode mode) {
      if (mode == dalinira::PerformancePolicyMode::MaximumPerformance) mode = dalinira::PerformancePolicyMode::Balanced;
      for (int i = 0; i < static_cast<int>(modeInfos.size()); ++i)
        if (modeInfos[i].mode == mode) showModeSelection(i);
    });
  }
  auto updateModeSelection = [modeInfos, modeFrameWidgets, modeRadioButtons, perfManager](int index) {
    if (index < 0 || index >= static_cast<int>(modeInfos.size())) return;
    const auto selectedMode = modeInfos[index].mode;
    for (int i = 0; i < static_cast<int>(modeFrameWidgets.size()); ++i) {
      const bool isSelected = (i == index);
      modeFrameWidgets[i]->setProperty("selected", isSelected);
      modeFrameWidgets[i]->style()->unpolish(modeFrameWidgets[i]);
      modeFrameWidgets[i]->style()->polish(modeFrameWidgets[i]);
      if (modeRadioButtons[i]->isChecked() != isSelected) {
        modeRadioButtons[i]->setChecked(isSelected);
      }
    }
    if (perfManager) {
      perfManager->setPolicyMode(selectedMode);
    } else {
      QSettings s;
      switch (selectedMode) {
        case dalinira::PerformancePolicyMode::Off: s.setValue(QStringLiteral("performance/policyMode"), QStringLiteral("off")); break;
        case dalinira::PerformancePolicyMode::Balanced: s.setValue(QStringLiteral("performance/policyMode"), QStringLiteral("balanced")); break;
        case dalinira::PerformancePolicyMode::MemorySaver: s.setValue(QStringLiteral("performance/policyMode"), QStringLiteral("memory_saver")); break;
        case dalinira::PerformancePolicyMode::MaximumPerformance: s.setValue(QStringLiteral("performance/policyMode"), QStringLiteral("maximum_performance")); break;
      }
    }
  };

  connect(btnGroup, &QButtonGroup::idClicked, this, updateModeSelection);

  addRow(modeCard, cardsContainer);
  section.layout->addWidget(modeCard);

  // --------------------------------------------------------------------------
  // Card 2: UYKU ZAMANLAMASI (timeout and media)
  // --------------------------------------------------------------------------
  auto *timingCard = makeCard(section.page, I18n::text(QStringLiteral("settings.performance.timing_card")));
  using dalinira::PerformancePolicyMode;
  using dalinira::TabPerformanceManager;
  const auto shownMode = [perfManager, btnGroup, modeInfos] {
    if (perfManager) {
      const auto mode = perfManager->policyMode();
      return mode == PerformancePolicyMode::MaximumPerformance ? PerformancePolicyMode::Balanced : mode;
    }
    const int index = btnGroup->checkedId();
    return index >= 0 && index < static_cast<int>(modeInfos.size()) ? modeInfos[index].mode : PerformancePolicyMode::Balanced;
  };
  const auto lightSeconds = [perfManager]() -> qint64 {
    return perfManager ? perfManager->sleepAfterMs() / 1000
                       : QSettings().value(QStringLiteral("performance/sleepAfterSeconds"), 0).toLongLong();
  };
  const auto fullSeconds = [perfManager]() -> qint64 {
    return perfManager ? perfManager->fullSleepAfterSeconds()
                       : QSettings().value(QStringLiteral("performance/fullSleepAfterSeconds"), 0).toLongLong();
  };
  const auto durationLabel = [](qint64 seconds) {
    if (seconds < 60) return I18n::text(QStringLiteral("time.seconds")).arg(seconds);
    if (seconds == 60) return I18n::text(QStringLiteral("time.one_minute"));
    if (seconds < 3600) return I18n::text(QStringLiteral("time.minutes")).arg(seconds / 60);
    if (seconds == 3600) return I18n::text(QStringLiteral("time.one_hour"));
    return I18n::text(QStringLiteral("time.hours")).arg(seconds / 3600);
  };

  // Light sleep (settings-sleep-after-combo) is stored as sleepAfterSeconds.
  // Aggressive has no light stage of its own: there the same stored time is
  // the time to full sleep, and is chosen with the full sleep button.
  auto *lightButton = new DurationButton(BrowserIcon::Clock, timingCard);
  lightButton->setObjectName(QStringLiteral("settings-sleep-after-combo"));
  lightButton->setAccessibleName(I18n::text(QStringLiteral("settings.performance.sleep_after_accessible")));
  auto *fullButton = new DurationButton(BrowserIcon::Moon, timingCard);
  fullButton->setObjectName(QStringLiteral("settings-full-sleep-combo"));
  fullButton->setAccessibleName(I18n::text(QStringLiteral("settings.performance.full_sleep_accessible")));
  DurationButton::pair(lightButton, fullButton);
  auto *lightRow = new DurationRow(BrowserIcon::Clock, I18n::text(QStringLiteral("settings.performance.sleep_after")),
                                   I18n::text(QStringLiteral("settings.performance.sleep_after_desc")), lightButton, timingCard);
  auto *fullRow = new DurationRow(BrowserIcon::Moon, I18n::text(QStringLiteral("settings.performance.full_sleep")),
                                  I18n::text(QStringLiteral("settings.performance.full_sleep_desc")), fullButton, timingCard);

  const QList<qint64> sleepTimes{0, 30, 60, 3 * 60, 5 * 60, 10 * 60, 15 * 60, 30 * 60, 60 * 60, 2 * 60 * 60};
  // Shows `choices` (0 is the default, `defaultSeconds` long) and picks `chosen`.
  const auto fill = [durationLabel](DurationButton *button, const QList<qint64> &choices, const QString &defaultTime, int chosen) {
    const QSignalBlocker block(button);
    QList<qint64> present;
    for (int i = 0; i < button->count(); ++i) present.append(button->itemData(i).toLongLong());
    if (present != choices) {
      button->clear();
      for (const qint64 seconds : choices) button->addItem(QString(), seconds);
    }
    for (int i = 0; i < choices.size(); ++i)
      button->setItemText(i, choices[i] == 0  ? I18n::text(QStringLiteral("settings.performance.sleep_after_default")).arg(defaultTime)
                             : choices[i] < 0 ? I18n::text(QStringLiteral("settings.performance.full_sleep_memory_only"))
                                              : durationLabel(choices[i]));
    button->setCurrentIndex(qMax(0, chosen));
  };
  const auto syncTiming = [=] {
    const auto mode = shownMode();
    const bool off = mode == PerformancePolicyMode::Off, aggressive = mode == PerformancePolicyMode::MemorySaver;
    const QString offText = I18n::text(QStringLiteral("common.off"));
    const qint64 modeDefault = TabPerformanceManager::modeDefaultSleepDelayMs(mode) / 1000;
    const QString lightDefault = off ? offText : durationLabel(modeDefault);
    const int lightChoice = static_cast<int>(sleepTimes.indexOf(lightSeconds()));
    fill(lightButton, sleepTimes, lightDefault, lightChoice);
    if (aggressive) {
      fill(fullButton, sleepTimes, lightDefault, lightChoice);
    } else {
      // Full sleep never comes before light sleep: shorter times are left
      // out, and a stored shorter one counts (and shows) as the light time.
      const qint64 light = lightSeconds() > 0 ? lightSeconds() : modeDefault;
      QList<qint64> times{0};
      for (const qint64 seconds : {5 * 60, 10 * 60, 15 * 60, 30 * 60, 60 * 60, 2 * 60 * 60})
        if (seconds >= light) times.append(seconds);
      times.append(TabPerformanceManager::kFullSleepOnlyUnderPressure);
      const qint64 stored = fullSeconds();
      int chosen = 0;
      if (stored < 0) chosen = static_cast<int>(times.size()) - 1;
      else if (stored > 0)
        while (chosen < times.size() - 2 && times[chosen] < stored) ++chosen;
      if (stored > 0) chosen = qMax(1, chosen);
      const QString fullDefault = off ? offText : durationLabel(TabPerformanceManager::defaultFullSleepDelayMs(light * 1000) / 1000);
      fill(fullButton, times, fullDefault, chosen);
    }
    lightRow->setUsable(mode == PerformancePolicyMode::Balanced);
    fullRow->setUsable(!off);
    lightRow->setNote(aggressive ? I18n::text(QStringLiteral("settings.performance.light_sleep_aggressive")) : QString());
    lightButton->refitPair();
    lightRow->refit();
    fullRow->refit();
  };
  const auto storeLight = [perfManager, syncTiming](qint64 seconds) {
    if (perfManager) perfManager->setSleepAfterMs(seconds * 1000);
    else {
      QSettings().setValue(QStringLiteral("performance/sleepAfterSeconds"), seconds);
      syncTiming();
    }
  };
  connect(lightButton, qOverload<int>(&QComboBox::currentIndexChanged), this,
          [storeLight, lightButton](int) { storeLight(lightButton->currentData().toLongLong()); });
  connect(fullButton, qOverload<int>(&QComboBox::currentIndexChanged), this, [perfManager, storeLight, shownMode, fullButton](int) {
    const qint64 seconds = fullButton->currentData().toLongLong();
    if (shownMode() == PerformancePolicyMode::MemorySaver) storeLight(seconds);
    else if (perfManager) perfManager->setFullSleepAfterSeconds(seconds);
    else QSettings().setValue(QStringLiteral("performance/fullSleepAfterSeconds"), seconds);
  });
  syncTiming();
  languageRefreshers_.push_back(syncTiming);
  connect(btnGroup, &QButtonGroup::idClicked, lightButton, [syncTiming](int) { syncTiming(); });
  if (perfManager) {
    connect(perfManager, &TabPerformanceManager::policyModeChanged, lightButton, [syncTiming] { syncTiming(); });
    connect(perfManager, &TabPerformanceManager::sleepSettingsChanged, lightButton, syncTiming);
  }
  addRow(timingCard, lightRow);
  addRow(timingCard, fullRow);

  auto *mediaToggle = new QCheckBox(timingCard);
  mediaToggle->setObjectName(QStringLiteral("settings-sleep-media-toggle"));
  mediaToggle->setAccessibleName(I18n::text(QStringLiteral("settings.performance.sleep_media_tabs")));
  mediaToggle->setChecked(perfManager ? perfManager->sleepMediaTabs()
                                      : preferences.value(QStringLiteral("performance/sleepMediaTabs"), false).toBool());
  connect(mediaToggle, &QCheckBox::toggled, this, [perfManager](bool checked) {
    if (perfManager) perfManager->setSleepMediaTabs(checked);
    else QSettings().setValue(QStringLiteral("performance/sleepMediaTabs"), checked);
  });
  addRow(timingCard, settingRow(
      timingCard,
      I18n::text(QStringLiteral("settings.performance.sleep_media_tabs")),
      I18n::text(QStringLiteral("settings.performance.sleep_media_tabs_desc")),
      mediaToggle,
      BrowserIcon::Audio,
      false));

  // Moving the memory of sleeping tabs to zram. main.cpp reads the choice at
  // start and needs swap in RAM; the other unsafe states pass while running.
  const auto swap = hooks_.swapSafety ? hooks_.swapSafety() : dalinira::currentSwapSafety();
  const bool canCompress = swap != dalinira::SwapSafety::NoSwap && swap != dalinira::SwapSafety::NoZram;
  auto *compressToggle = new QCheckBox(timingCard);
  compressToggle->setObjectName(QStringLiteral("settings-compress-sleeping-toggle"));
  compressToggle->setAccessibleName(I18n::text(QStringLiteral("settings.performance.compress_sleeping_tabs")));
  compressToggle->setChecked(canCompress
                             && preferences.value(QStringLiteral("performance/compressSleepingTabs"), false).toBool());
  compressToggle->setEnabled(canCompress);
  connect(compressToggle, &QCheckBox::toggled, this, [](bool checked) {
    QSettings().setValue(QStringLiteral("performance/compressSleepingTabs"), checked);
  });
  auto *compressRow = settingRow(
      timingCard,
      I18n::text(QStringLiteral("settings.performance.compress_sleeping_tabs")),
      I18n::text(QStringLiteral("settings.performance.compress_sleeping_tabs_desc")),
      compressToggle,
      BrowserIcon::Performance,
      false);
  if (!canCompress) {
    if (auto *description = compressRow->findChild<QLabel *>(QStringLiteral("settings-row-description"))) {
      auto *why = new QLabel(I18n::text(QStringLiteral("settings.performance.compress_sleeping_tabs_unavailable")),
                             description->parentWidget());
      why->setObjectName(QStringLiteral("settings-compress-sleeping-unavailable"));
      why->setWordWrap(true);
      description->parentWidget()->layout()->addWidget(why);
    }
  }
  addRow(timingCard, compressRow);

  // What sleeps now, and why the others do not.
  auto *sleepingRow = settingRow(
      timingCard,
      I18n::text(QStringLiteral("settings.performance.sleeping_tabs")),
      I18n::text(QStringLiteral("settings.performance.never_sleep_rules")),
      nullptr,
      BrowserIcon::Info,
      true);
  auto *sleepingLabel = new QLabel(sleepingRow);
  sleepingLabel->setObjectName(QStringLiteral("settings-sleeping-count-label"));
  sleepingLabel->setWordWrap(true);
  auto *obstacleLabel = new QLabel(sleepingRow);
  obstacleLabel->setObjectName(QStringLiteral("settings-sleep-obstacles-label"));
  obstacleLabel->setWordWrap(true);
  auto *waitingLabel = new QLabel(sleepingRow);
  waitingLabel->setObjectName(QStringLiteral("settings-waiting-tabs-label"));
  waitingLabel->setWordWrap(true);
  if (auto *rules = sleepingRow->findChild<QLabel *>(QStringLiteral("settings-row-description")))
    if (auto *lines = qobject_cast<QVBoxLayout *>(rules->parentWidget()->layout())) {
      lines->insertWidget(1, sleepingLabel);
      lines->insertWidget(2, waitingLabel);
      lines->insertWidget(3, obstacleLabel);
    }
  const auto updateSleeping = [sleepingLabel, waitingLabel, obstacleLabel, perfManager] {
    const auto summary = perfManager ? perfManager->sleepSummary() : dalinira::SleepSummary{};
    sleepingLabel->setText(
        summary.light && summary.full ? I18n::text(QStringLiteral("settings.performance.sleeping_both")).arg(summary.light).arg(summary.full)
        : summary.light ? I18n::text(QStringLiteral("settings.performance.sleeping_light")).arg(summary.light)
        : summary.full  ? I18n::text(QStringLiteral("settings.performance.sleeping_full")).arg(summary.full)
                        : I18n::text(QStringLiteral("settings.performance.no_sleeping_tabs")));
    waitingLabel->setText(summary.waiting ? I18n::text(QStringLiteral("settings.performance.waiting_tabs")).arg(summary.waiting) : QString());
    waitingLabel->setVisible(summary.waiting > 0);
    const auto reason = [](dalinira::SleepObstacle obstacle) {
      switch (obstacle) {
        case dalinira::SleepObstacle::Media: return I18n::text(QStringLiteral("settings.performance.awake_media"));
        case dalinira::SleepObstacle::UnsavedInput: return I18n::text(QStringLiteral("settings.performance.awake_unsaved"));
        case dalinira::SleepObstacle::PageAsks: return I18n::text(QStringLiteral("settings.performance.awake_page_asks"));
        case dalinira::SleepObstacle::Prompt: return I18n::text(QStringLiteral("settings.performance.awake_prompt"));
        case dalinira::SleepObstacle::Download: return I18n::text(QStringLiteral("settings.performance.awake_download"));
        case dalinira::SleepObstacle::Pinned: return I18n::text(QStringLiteral("settings.performance.awake_pinned"));
        case dalinira::SleepObstacle::NeverSleepSite: return I18n::text(QStringLiteral("settings.performance.awake_listed"));
        case dalinira::SleepObstacle::PageBusy: break;
      }
      return I18n::text(QStringLiteral("settings.performance.awake_busy"));
    };
    QStringList reasons;
    for (auto it = summary.obstacles.cbegin(); it != summary.obstacles.cend(); ++it)
      reasons.append(it.value() > 1 ? QStringLiteral("%1 (%2)").arg(reason(it.key())).arg(it.value()) : reason(it.key()));
    obstacleLabel->setText(reasons.isEmpty() ? QString()
                                             : I18n::text(QStringLiteral("settings.performance.kept_awake")).arg(reasons.join(QStringLiteral(" · "))));
    obstacleLabel->setVisible(!reasons.isEmpty());
  };
  updateSleeping();
  languageRefreshers_.push_back(updateSleeping);
  if (perfManager) {
    connect(perfManager, &TabPerformanceManager::tabLifecycleStateChanged, sleepingLabel, [updateSleeping] { updateSleeping(); });
    connect(perfManager, &TabPerformanceManager::tabProtectionChanged, sleepingLabel, [updateSleeping] { updateSleeping(); });
    connect(perfManager, &TabPerformanceManager::tabLifecycleTransitionFailed, sleepingLabel, [updateSleeping] { updateSleeping(); });
    connect(perfManager, &TabPerformanceManager::policyModeChanged, sleepingLabel, [updateSleeping] { updateSleeping(); });
    connect(perfManager, &TabPerformanceManager::sleepSummaryChanged, sleepingLabel, updateSleeping);
  }
  addRow(timingCard, sleepingRow);
  section.layout->addWidget(timingCard);

  // --------------------------------------------------------------------------
  // GÜÇ VE PİL (PowerSaver)
  // --------------------------------------------------------------------------
  using dalinira::PowerSaver;
  auto *powerCard = makeCard(section.page, I18n::text(QStringLiteral("settings.performance.power_card")));
  auto *powerButton = new DurationButton(BrowserIcon::Performance, powerCard);
  powerButton->setObjectName(QStringLiteral("settings-power-saver-combo"));
  powerButton->setAccessibleName(I18n::text(QStringLiteral("settings.performance.power_saver")));
  auto *powerRow = new DurationRow(BrowserIcon::Performance, I18n::text(QStringLiteral("settings.performance.power_saver")),
                                   I18n::text(QStringLiteral("settings.performance.power_saver_desc")), powerButton, powerCard);
  const auto syncPower = [powerButton, powerRow] {
    const auto *saver = PowerSaver::instance();
    const auto mode = saver ? saver->mode() : PowerSaver::storedMode();
    const bool battery = !saver || saver->hasBattery();
    const QString title = I18n::text(battery ? QStringLiteral("settings.performance.power_saver")
                                             : QStringLiteral("settings.performance.power_saver_no_battery"));
    powerRow->setTitle(title);
    powerButton->setAccessibleName(title);
    const QSignalBlocker block(powerButton);
    powerButton->clear();
    powerButton->addItem(I18n::text(QStringLiteral("common.off")), static_cast<int>(PowerSaver::Mode::Off));
    // Without a battery it would never begin; a choice made before stays visible.
    if (battery || mode == PowerSaver::Mode::OnBattery)
      powerButton->addItem(I18n::text(QStringLiteral("settings.performance.power_saver_battery")), static_cast<int>(PowerSaver::Mode::OnBattery));
    powerButton->addItem(I18n::text(QStringLiteral("settings.performance.power_saver_always")), static_cast<int>(PowerSaver::Mode::Always));
    powerButton->setCurrentIndex(powerButton->findData(static_cast<int>(mode)));
    // Plugged in, a laptop's choice is shown but cannot be changed.
    const bool pluggedIn = saver && saver->isPluggedIn();
    QString status;
    if (saver && saver->isActive())
      status = I18n::text(QStringLiteral("settings.performance.power_saver_active"));
    else if (pluggedIn)
      status = I18n::text(QStringLiteral("settings.performance.power_saver_plugged_in"));
    powerRow->setStatus(status);
    powerRow->setUsable(saver != nullptr);
    if (pluggedIn) {
      powerButton->hidePopup();
      powerButton->setEnabled(false);
    }
    powerButton->setToolTip(pluggedIn ? I18n::text(QStringLiteral("settings.performance.power_saver_locked")) : QString());
    powerRow->refit();
  };
  syncPower();
  languageRefreshers_.push_back(syncPower);
  connect(powerButton, qOverload<int>(&QComboBox::currentIndexChanged), this, [powerButton](int) {
    if (auto *saver = PowerSaver::instance()) saver->setMode(static_cast<PowerSaver::Mode>(powerButton->currentData().toInt()));
  });
  if (auto *saver = PowerSaver::instance()) {
    connect(saver, &PowerSaver::modeChanged, powerButton, syncPower);
    connect(saver, &PowerSaver::activeChanged, powerButton, syncPower);
    connect(saver, &PowerSaver::powerSourceChanged, powerButton, syncPower);
    saver->followPowerSource();
  }
  addRow(powerCard, powerRow);
  section.layout->addWidget(powerCard);

  // --------------------------------------------------------------------------
  // Card 3: SİTE İSTİSNALARI (Allowlist Manager)
  // --------------------------------------------------------------------------
  auto *allowlistCard = makeCard(section.page, I18n::text(QStringLiteral("settings.performance.never_sleep_card")));

  auto *allowlistContainer = new QWidget(allowlistCard);
  auto *alLayout = new QVBoxLayout(allowlistContainer);
  alLayout->setContentsMargins(18, 14, 18, 14);
  alLayout->setSpacing(12);

  auto *alDesc = new QLabel(
      I18n::text(QStringLiteral("settings.performance.never_sleep_desc")),
      allowlistContainer);
  alDesc->setObjectName(QStringLiteral("settings-row-description"));
  alDesc->setWordWrap(true);
  alLayout->addWidget(alDesc);

  auto *inputRow = new QWidget(allowlistContainer);
  auto *irLayout = new QHBoxLayout(inputRow);
  irLayout->setContentsMargins(0, 0, 0, 0);
  irLayout->setSpacing(10);

  auto *siteInput = new QLineEdit(inputRow);
  siteInput->setObjectName(QStringLiteral("settings-allowlist-input"));
  siteInput->setPlaceholderText(I18n::text(QStringLiteral("settings.performance.site_input_placeholder")));
  siteInput->setAccessibleName(I18n::text(QStringLiteral("settings.performance.site_input_accessible")));
  siteInput->setClearButtonEnabled(true);

  auto *addBtn = new QPushButton(I18n::text(QStringLiteral("common.add")), inputRow);
  addBtn->setObjectName(QStringLiteral("settings-allowlist-add"));
  addBtn->setAccessibleName(I18n::text(QStringLiteral("settings.performance.add_exception")));

  irLayout->addWidget(siteInput, 1);
  irLayout->addWidget(addBtn, 0);
  alLayout->addWidget(inputRow);

  auto *statusMsg = new QLabel(allowlistContainer);
  statusMsg->setObjectName(QStringLiteral("settings-allowlist-status"));
  statusMsg->setVisible(false);
  alLayout->addWidget(statusMsg);

  auto *siteListWidget = new QListWidget(allowlistContainer);
  siteListWidget->setObjectName(QStringLiteral("settings-allowlist-list"));
  siteListWidget->setAccessibleName(I18n::text(QStringLiteral("settings.performance.exceptions_list")));
  siteListWidget->setMinimumHeight(120);
  siteListWidget->setMaximumHeight(240);
  alLayout->addWidget(siteListWidget);

  auto refreshSiteList = [perfManager, siteListWidget]() {
    siteListWidget->clear();
    QStringList list;
    if (perfManager) {
      list = perfManager->siteAllowlist();
    } else {
      list = QSettings().value(QStringLiteral("performance/siteAllowlist")).toStringList();
    }
    for (const QString &domain : list) {
      if (domain.trimmed().isEmpty()) continue;
      auto *item = new QListWidgetItem(siteListWidget);
      auto *itemWidget = new QWidget;
      auto *iwLayout = new QHBoxLayout(itemWidget);
      iwLayout->setContentsMargins(8, 4, 8, 4);
      iwLayout->setSpacing(10);

      auto *domainLabel = new QLabel(domain, itemWidget);
      domainLabel->setObjectName(QStringLiteral("settings-row-title"));

      auto *removeBtn = new QPushButton(I18n::text(QStringLiteral("common.remove")), itemWidget);
      removeBtn->setProperty("danger", true);
      removeBtn->setAccessibleName(I18n::text(QStringLiteral("settings.performance.remove_exception")).arg(domain));
      removeBtn->setFixedSize(68, 28);

      QObject::connect(removeBtn, &QPushButton::clicked, itemWidget, [perfManager, domain, siteListWidget]() {
        QStringList current;
        if (perfManager) current = perfManager->siteAllowlist();
        else current = QSettings().value(QStringLiteral("performance/siteAllowlist")).toStringList();
        current.removeAll(domain);
        if (perfManager) perfManager->setSiteAllowlist(current);
        else QSettings().setValue(QStringLiteral("performance/siteAllowlist"), current);

        // Remove row from list
        for (int r = 0; r < siteListWidget->count(); ++r) {
          auto *it = siteListWidget->item(r);
          if (it && it->data(Qt::UserRole).toString() == domain) {
            delete siteListWidget->takeItem(r);
            break;
          }
        }
        if (siteListWidget->count() == 0) {
          auto *emptyItem = new QListWidgetItem(I18n::text(QStringLiteral("settings.performance.no_exceptions")), siteListWidget);
          emptyItem->setFlags(Qt::NoItemFlags);
        }
      });

      iwLayout->addWidget(domainLabel, 1);
      iwLayout->addWidget(removeBtn, 0);
      // The row widget draws the domain; item text would be painted under it
      // (doubled text). The stylesheet's item min-height is 46px plus padding.
      item->setSizeHint(QSize(0, 50));
      item->setData(Qt::UserRole, domain);
      item->setData(Qt::AccessibleTextRole, domain);
      siteListWidget->setItemWidget(item, itemWidget);
    }
    if (siteListWidget->count() == 0) {
      auto *emptyItem = new QListWidgetItem(I18n::text(QStringLiteral("settings.performance.no_exceptions")), siteListWidget);
      emptyItem->setFlags(Qt::NoItemFlags);
    }
  };

  refreshSiteList();
  languageRefreshers_.push_back(refreshSiteList);

  auto handleAddSite = [siteInput, statusMsg, perfManager, refreshSiteList]() {
    const QString raw = siteInput->text().trimmed();
    statusMsg->setVisible(false);
    if (raw.isEmpty()) return;

    if (raw.contains(QLatin1String("javascript:"), Qt::CaseInsensitive) ||
        raw.contains(QLatin1String("file:"), Qt::CaseInsensitive) ||
        raw.contains(QLatin1String("data:"), Qt::CaseInsensitive) ||
        raw.contains(QLatin1Char('@'))) {
      statusMsg->setText(I18n::text(QStringLiteral("settings.performance.invalid_site")));
      statusMsg->setStyleSheet(QStringLiteral("color: #f28b82; font-size: 12px;"));
      statusMsg->setVisible(true);
      return;
    }

    const QString normalized = dalinira::TabPerformanceManager::normalizeSitePattern(raw);
    if (normalized.isEmpty() || !normalized.contains(QLatin1Char('.')) || normalized.endsWith(QLatin1Char('.'))) {
      statusMsg->setText(I18n::text(QStringLiteral("settings.performance.invalid_site")));
      statusMsg->setStyleSheet(QStringLiteral("color: #f28b82; font-size: 12px;"));
      statusMsg->setVisible(true);
      return;
    }

    QStringList current;
    if (perfManager) current = perfManager->siteAllowlist();
    else current = QSettings().value(QStringLiteral("performance/siteAllowlist")).toStringList();

    if (current.contains(normalized)) {
      statusMsg->setText(I18n::text(QStringLiteral("settings.performance.site_already_added")));
      statusMsg->setStyleSheet(QStringLiteral("color: #fdd663; font-size: 12px;"));
      statusMsg->setVisible(true);
      return;
    }

    current.append(normalized);
    if (perfManager) perfManager->setSiteAllowlist(current);
    else QSettings().setValue(QStringLiteral("performance/siteAllowlist"), current);

    siteInput->clear();
    statusMsg->setVisible(false);
    refreshSiteList();
  };

  connect(addBtn, &QPushButton::clicked, this, handleAddSite);
  connect(siteInput, &QLineEdit::returnPressed, this, handleAddSite);

  addRow(allowlistCard, allowlistContainer);
  section.layout->addWidget(allowlistCard);
  if (auto *archiveCard = createTabArchiveCard(section.page)) section.layout->addWidget(archiveCard);

  // --------------------------------------------------------------------------
  // Card 4: SİSTEM BELLEK DURUMU (Memory Status Indicator)
  // --------------------------------------------------------------------------
  auto *statusCard = makeCard(section.page, I18n::text(QStringLiteral("settings.performance.memory_status_card")));
  auto *statusLabel = new QLabel(statusCard);
  statusLabel->setObjectName(QStringLiteral("settings-memory-status-label"));

  auto updateMemoryStatus = [statusLabel, perfManager]() {
    dalinira::MemoryPressureLevel level = dalinira::MemoryPressureLevel::Normal;
    if (perfManager && perfManager->memoryPressureMonitor()) {
      level = perfManager->memoryPressureMonitor()->currentPressureLevel();
    }
    QString text;
    QString color;
    switch (level) {
      case dalinira::MemoryPressureLevel::Critical:
        text = I18n::text(QStringLiteral("settings.performance.memory_critical"));
        color = QStringLiteral("#f28b82");
        break;
      case dalinira::MemoryPressureLevel::Moderate:
        text = I18n::text(QStringLiteral("settings.performance.memory_high"));
        color = QStringLiteral("#fdd663");
        break;
      case dalinira::MemoryPressureLevel::Normal:
      default:
        text = I18n::text(QStringLiteral("settings.performance.memory_normal"));
        color = QStringLiteral("#81c995");
        break;
    }
    statusLabel->setText(text);
    statusLabel->setStyleSheet(QStringLiteral("color: %1; font-weight: 600;").arg(color));
  };

  updateMemoryStatus();

  if (perfManager && perfManager->memoryPressureMonitor()) {
    connect(perfManager->memoryPressureMonitor(), &dalinira::SystemMemoryPressureMonitor::pressureLevelChanged,
            statusLabel, [updateMemoryStatus](dalinira::MemoryPressureLevel) {
              updateMemoryStatus();
            });
  }

  addRow(statusCard, settingRow(
      statusCard,
      I18n::text(QStringLiteral("settings.performance.memory_status")),
      I18n::text(QStringLiteral("settings.performance.memory_status_desc")),
      statusLabel,
      BrowserIcon::Info,
      true));

  // DaliNira's own memory: this process and every engine process below it.
  // Sampled only while the label is on screen.
  auto *usageLabel = new QLabel(statusCard);
  usageLabel->setObjectName(QStringLiteral("settings-memory-usage-label"));
  usageLabel->setStyleSheet(QStringLiteral("font-weight: 600;"));
  auto *usageRow = settingRow(
      statusCard,
      I18n::text(QStringLiteral("settings.performance.memory_usage")),
      I18n::text(QStringLiteral("settings.performance.memory_usage_unavailable")),
      usageLabel,
      BrowserIcon::Performance,
      true);
  auto *usageDetail = usageRow->findChild<QLabel *>(QStringLiteral("settings-row-description"));
  usageDetail->setObjectName(QStringLiteral("settings-memory-usage-detail"));
  addRow(statusCard, usageRow);

  auto updateMemoryUsage = [usageLabel, usageDetail]() {
    const auto usage = dalinira::ProcessTreeMemory::sample(QCoreApplication::applicationPid());
    if (!usage.valid) {
      usageLabel->setText(QStringLiteral("—"));
      usageDetail->setText(I18n::text(QStringLiteral("settings.performance.memory_usage_unavailable")));
      return;
    }
    const QLocale locale(dalinira::i18n::LanguageManager::instance().activeLanguageCode());
    const auto size = [&locale](qint64 kb) {
      return locale.formattedDataSize(kb * 1024, 1, QLocale::DataSizeTraditionalFormat);
    };
    usageLabel->setText(size(usage.totalKb));
    usageDetail->setText(I18n::text(QStringLiteral("settings.performance.memory_usage_detail"))
                             .arg(size(usage.interfaceKb), size(usage.enginesKb())));
  };
  updateMemoryUsage();
  languageRefreshers_.push_back(updateMemoryUsage);
  // Page images in the tab hover card (Chrome's "tab preview images").
  auto *previewToggle = new QCheckBox(statusCard);
  previewToggle->setObjectName(QStringLiteral("settings-tab-preview-images-toggle"));
  previewToggle->setAccessibleName(I18n::text(QStringLiteral("settings.performance.tab_preview_images")));
  previewToggle->setChecked(dalinira::desktop_tabs::TabHoverPreview::enabled());
  connect(previewToggle, &QCheckBox::toggled, this,
          [](bool checked) { dalinira::desktop_tabs::TabHoverPreview::setEnabled(checked); });
  addRow(statusCard, settingRow(
      statusCard,
      I18n::text(QStringLiteral("settings.performance.tab_preview_images")),
      I18n::text(QStringLiteral("settings.performance.tab_preview_images_desc")),
      previewToggle,
      BrowserIcon::Info,
      true));

  auto *usageTimer = new QTimer(usageLabel);
  usageTimer->setInterval(3000);
  connect(usageTimer, &QTimer::timeout, usageLabel, [usageLabel, updateMemoryUsage, updateSleeping]() {
    if (!usageLabel->isVisible()) return;
    updateMemoryUsage();
    updateSleeping();  // silent video starts and stops without a signal
  });
  usageTimer->start();
  section.layout->addWidget(statusCard);

  section.layout->addStretch();
  return section.page;
}
