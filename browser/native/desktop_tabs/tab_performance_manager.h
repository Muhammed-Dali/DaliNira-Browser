#pragma once

#include <algorithm>

#include <QFlags>
#include <QHash>
#include <QList>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QUuid>
#include <QUrl>
#include <cstdint>
#include <functional>
#include <memory>

#include "engine/tab_lifecycle_state.h"
#include "system_memory_pressure_monitor.h"
#include "tab_lifecycle_adapter.h"
#include "tab_manager.h"

namespace dalinira {

/**
 * @brief Categorized reasons why a tab is protected from aggressive lifecycle actions.
 */
enum class ProtectedReason : uint32_t {
  None              = 0,
  Visible           = 1 << 0,  ///< Supported & Detected: Tab is active/visible in its window
  RecentlyAudible   = 1 << 1,  ///< Supported & Detected: Tab is producing or recently produced audio
  RecommendedActive = 1 << 2,  ///< Supported & Detected: the engine recommends keeping the page Active
  MediaPlayback     = 1 << 3,  ///< Supported & Detected: Active media/audio playback detected
  WebRTC            = 1 << 4,  ///< Supported in Model (NOT YET DETECTED): Active WebRTC session
  Camera            = 1 << 5,  ///< Supported in Model (NOT YET DETECTED): Active camera capture
  Microphone        = 1 << 6,  ///< Supported in Model (NOT YET DETECTED): Active microphone capture
  ScreenCapture     = 1 << 7,  ///< Supported in Model (NOT YET DETECTED): Active screen capture
  BrowserDownload   = 1 << 8,  ///< Supported & Detected: a download started by this tab is in progress
  UserPinned        = 1 << 9,  ///< Supported & Detected: Tab is pinned/non-closable by user
  UserAllowlisted   = 1 << 10, ///< Supported & Detected (Phase 2C-1): Domain is user-allowlisted
  FormOrEditState   = 1 << 11, ///< Supported & Detected (Phase 2C-1): Unsaved form/input/edit state latched
  InternalScheme    = 1 << 12, ///< Supported & Detected: Non-http/https URL or internal/New Tab page
  PageDialog        = 1 << 13, ///< Supported & Detected: permission prompt or modal page dialog is open
};
Q_DECLARE_FLAGS(ProtectedReasons, ProtectedReason)
Q_DECLARE_OPERATORS_FOR_FLAGS(ProtectedReasons)

/**
 * @brief Policy requirements for discard eligibility.
 */
enum class DiscardPolicyRequirement {
  IdleAndMemoryPressure,     ///< Requires idle delay AND moderate/critical memory pressure
  IdleOnly,                  ///< Requires idle delay only (Aggressive: full sleep at the timeout)
  LongIdleOrMemoryPressure,  ///< Balanced: full sleep only after long inactivity, or under memory pressure
};

/**
 * @brief Tab sleeping mode (one policy for both engines).
 *
 * Two stages. Light sleep (Frozen) restricts a background page in place: no
 * rendering, timers and events suspended, and the page,
 * its form input, scroll position and history stay in memory, so waking needs
 * no reload. Full sleep
 * (Discarded) releases the page's renderer / web process; waking restores it
 * from saved session state.
 */
enum class PerformancePolicyMode {
  Balanced,           ///< Default: light sleep at the timeout; full sleep only after long inactivity or under memory pressure
  MemorySaver,        ///< Aggressive: shorter timeout, full sleep at the timeout; at once under memory pressure
  MaximumPerformance, ///< Legacy (not offered in Settings): like Balanced with a longer timeout
  Off                 ///< No automatic light or full sleep; manual sleep still works
};

/// What keeps a background tab from sleeping by itself (Settings shows it).
enum class SleepObstacle { Media, UnsavedInput, PageAsks, Prompt, Download, Pinned, NeverSleepSite, PageBusy };

struct SleepSummary {
  int light = 0;  ///< Frozen
  int full = 0;   ///< Discarded
  int waiting = 0;  ///< Restored tabs whose page was not loaded yet: nothing to put to sleep
  QMap<SleepObstacle, int> obstacles;  ///< Tabs per reason; empty with sleeping off
};

/**
 * @brief Performance and activity metadata tracked for each tab.
 * Uses monotonic time to remain immune to wall-clock / NTP shifts.
 */
struct TabPerformanceMetadata {
  TabManager::TabId tabId;
  TabManager::TabKind tabKind = TabManager::TabKind::Web;
  int64_t creationMonotonicMs = 0;
  int64_t lastActivationMonotonicMs = 0;
  int64_t lastVisibleMonotonicMs = 0;
  int64_t lastAudibleChangeMonotonicMs = 0;
  int64_t lastFreezeMonotonicMs = 0;
  int64_t lastResumeMonotonicMs = 0;
  int64_t lastDiscardMonotonicMs = 0;
  int64_t lastRestoreMonotonicMs = 0;
  uint32_t freezeCount = 0;
  uint32_t discardCount = 0;
  uint32_t restoreCount = 0;
  bool visible = false;
  bool recentlyAudible = false;
  bool frozenByDaliNira = false;
  bool discardedByDaliNira = false;
  bool sleptManually = false;
  bool formDirty = false;
  bool allowlisted = false;
  quint64 activationSerial = 0;
  TabLifecycleState lifecycleState = TabLifecycleState::Active;
  TabLifecycleState recommendedState = TabLifecycleState::Active;
  ProtectedReasons protectedReasons = ProtectedReason::None;

  int64_t elapsedSinceCreationMs(int64_t nowMonotonicMs) const {
    return nowMonotonicMs >= creationMonotonicMs ? nowMonotonicMs - creationMonotonicMs : 0;
  }
  int64_t elapsedSinceLastActiveMs(int64_t nowMonotonicMs) const {
    return nowMonotonicMs >= lastActivationMonotonicMs ? nowMonotonicMs - lastActivationMonotonicMs : 0;
  }
  int64_t elapsedSinceLastVisibleMs(int64_t nowMonotonicMs) const {
    return nowMonotonicMs >= lastVisibleMonotonicMs ? nowMonotonicMs - lastVisibleMonotonicMs : 0;
  }
  // Inactivity for the sleep policy: since the tab was last on screen or
  // woken (a manual Wake of a background tab restarts the clock).
  int64_t elapsedSinceLastUseMs(int64_t nowMonotonicMs) const {
    const int64_t lastUse = std::max(lastVisibleMonotonicMs, lastResumeMonotonicMs);
    return nowMonotonicMs >= lastUse ? nowMonotonicMs - lastUse : 0;
  }
};

/**
 * @brief Central event-driven performance and lifecycle manager.
 */
class TabPerformanceManager : public QObject {
  Q_OBJECT

 public:
  // One central product policy: an eligible background page is frozen first,
  // then discarded after this interval. Qt's recommendedState remains the
  // final safety boundary for either transition.
  // Balanced's default inactivity timeout: 5 minutes, so tabs the user flips
  // between during normal browsing stay awake (Settings offers 30 s to 2 h).
  static constexpr int64_t kDefaultBackgroundDiscardDelayMs = 5 * 60 * 1000;
  // Balanced escalates light sleep to full sleep after this much inactivity:
  // four times the timeout, and never before 30 minutes.
  static constexpr int64_t kBalancedFullSleepMinMs = 30 * 60 * 1000;
  static constexpr int kBalancedFullSleepFactor = 4;
  // How long the unsaved-input check before light sleep may take.
  static constexpr int kUnsavedInputCheckTimeoutMs = 2000;
  static constexpr int kLifecycleTransitionTimeoutMs = 5000;
  static constexpr int kMaxDiscardPerEvaluation = 2;                           // Rate limiting burst max
  static constexpr int kReadyDeadlineDispatchMs = 1;
  static constexpr int kMinimumDeadlineRetryMs = 1000;
  // A refused tab is asked again after 1 s, then four times longer after each
  // further refusal, up to 10 minutes. Using the tab starts over.
  static constexpr int kRefusalBackoffFactor = 4;
  static constexpr int kMaximumRefusalRetryMs = 10 * 60 * 1000;

  explicit TabPerformanceManager(TabManager *tabManager, QObject *parent = nullptr);
  ~TabPerformanceManager() override;

  /// Monotonic timestamp in milliseconds since steady_clock epoch.
  static int64_t currentMonotonicMs();

  // Delays and policy configuration
  // When a background tab enters light sleep: the inactivity timeout, unless
  // overridden (setBackgroundFreezeDelayMs; setPolicyMode clears it).
  int64_t backgroundFreezeDelayMs() const;
  void setBackgroundFreezeDelayMs(int64_t delayMs);
  // While DaliNira saves power, background tabs enter light sleep after a
  // minute at the latest: their scripts stop, and waking needs no reload.
  // Full sleep keeps its own time.
  static constexpr int64_t kPowerSavingFreezeMs = 60 * 1000;
  void setPowerSaving(bool saving);
  // When automatic full sleep may happen: the timeout (Aggressive, or under
  // memory pressure) or the long-inactivity threshold (Balanced).
  int64_t fullSleepDelayMs() const;
  // Balanced's long-inactivity threshold; 0 restores the default, a negative
  // value leaves full sleep to memory pressure alone. Never earlier than
  // light sleep, whatever is stored.
  void setBalancedFullSleepAfterMs(int64_t delayMs);
  // The user's choice of that threshold in seconds, saved: 0 for the default,
  // kFullSleepOnlyUnderPressure, or a time.
  static constexpr int kFullSleepOnlyUnderPressure = -1;
  void setFullSleepAfterSeconds(int64_t seconds);
  int64_t fullSleepAfterSeconds() const;
  // The default threshold for this light sleep timeout.
  static int64_t defaultFullSleepDelayMs(int64_t lightSleepMs);

  int64_t backgroundDiscardDelayMs() const;
  void setBackgroundDiscardDelayMs(int64_t delayMs);

  DiscardPolicyRequirement discardPolicyRequirement() const;
  void setDiscardPolicyRequirement(DiscardPolicyRequirement req);

  PerformancePolicyMode policyMode() const;
  void setPolicyMode(PerformancePolicyMode mode);

  bool isDiscardEnabled() const;
  void setDiscardEnabled(bool enabled);

  // User-chosen inactivity timeout before a background tab sleeps; 0 means
  // the mode's default (see effectiveSleepDelayMs()).
  int64_t sleepAfterMs() const { return sleepAfterMs_; }
  void setSleepAfterMs(int64_t delayMs);
  int64_t effectiveSleepDelayMs() const;
  static int64_t modeDefaultSleepDelayMs(PerformancePolicyMode mode);
  // Tabs playing audio/video are protected unless the user allows sleeping them.
  bool sleepMediaTabs() const { return sleepMediaTabs_; }
  void setSleepMediaTabs(bool allowed);
  bool automaticLifecycleEnabled() const { return policyMode_ != PerformancePolicyMode::Off; }

  void loadPersistedSettings();

  SystemMemoryPressureMonitor *memoryPressureMonitor() const;

  // Metadata and protection
  bool hasMetadata(TabManager::TabId id) const;
  TabPerformanceMetadata metadata(TabManager::TabId id) const;
  bool isTabProtected(TabManager::TabId id) const;
  ProtectedReasons protectedReasons(TabManager::TabId id) const;

  /// Returns list of all tracked web tab IDs.
  QList<TabManager::TabId> trackedWebTabs() const;

  /// Safety gate query for lifecycle policies:
  /// Verifies that targetState is not more aggressive than Qt's recommendedState.
  bool isAggressiveStatePermitted(TabManager::TabId id, TabLifecycleState targetState) const;

  // true means the transition was accepted (and may still be pending).
  // State, counters and completion signals change only when it is reached.
  bool canFreeze(TabManager::TabId id) const;
  bool freezeTab(TabManager::TabId id);
  bool canDiscard(TabManager::TabId id) const;
  bool discardTab(TabManager::TabId id);
  bool resumeTab(TabManager::TabId id); // Restores either Frozen or Discarded tab to Active

  // User actions (tab context menu). They skip the inactivity timeout and the
  // mode, but never sleep the tab on screen, an internal page, or a tab with a
  // download, permission prompt or page dialog in progress.
  bool canSleepNow(TabManager::TabId id) const;
  bool sleepTab(TabManager::TabId id);
  // Waking a sleeping tab: the one path for the "Wake this tab" action and for
  // activating the tab (onTabActivated). It restores the same tab in place
  // (resumeTab) and does nothing for a tab that is already awake.
  // Light-sleeping (Frozen) and fully sleeping (Discarded) tabs can be woken.
  bool canWakeNow(TabManager::TabId id) const;
  bool wakeTab(TabManager::TabId id);
  // Sleeps every other eligible tab of the window; pinned tabs and tabs the
  // automatic policy protects (media unless allowed, never-sleep sites,
  // unsaved forms) are left awake. Returns how many requests were accepted.
  int sleepOtherTabs(QObject *ownerWindow, TabManager::TabId keep);
  QList<TabManager::TabId> sleepingTabs() const;
  SleepSummary sleepSummary() const;

  bool isTabFrozen(TabManager::TabId id) const;
  bool isTabDiscarded(TabManager::TabId id) const;
  bool isTabLifecycleEligible(TabManager::TabId id) const;
  static bool isSupportedWebScheme(const QUrl &url);
  quint64 deadlineCheckCount() const { return deadlineCheckCount_; }
  int scheduledDeadlineDelayMs() const;

  // Site allowlist model
  static QString normalizeSitePattern(const QString &pattern);
  static bool matchesAllowlistPattern(const QString &host, const QString &pattern);
  void setSiteAllowlist(const QStringList &patterns);
  QStringList siteAllowlist() const;
  bool isUrlAllowlisted(const QUrl &url) const;

  // Form dirty state (spoof-safe latching)
  void setTabFormDirty(TabManager::TabId id, bool dirty);
  bool isTabFormDirty(TabManager::TabId id) const;

  // Whether the page holds typed input, as last answered for this document
  // while hidden; nullopt: not asked, no answer yet or the page could not
  // tell. A sleeping tab keeps the answer from before it slept.
  std::optional<bool> unsavedInput(TabManager::TabId id) const;
  // Asks the page now, whatever the sleep settings and an earlier answer say.
  // `done` runs once, at the latest after the check's time limit. A tab on
  // screen or asleep is not asked (nor woken): `done` runs at once.
  void checkUnsavedInput(TabManager::TabId id, std::function<void()> done = {});

  // External explicit signal hooks (for testing or controller integration)
  void setTabVisible(TabManager::TabId id, bool visible);
  void setMediaPlaybackActive(TabManager::TabId id, bool active);
  void setBrowserDownloadActive(TabManager::TabId id, bool active);
  void setTabPinned(TabManager::TabId id, bool pinned);
  void setPermissionPromptActive(TabManager::TabId id, bool active);
  void setPageDialogActive(TabManager::TabId id, bool active);
  // A restored tab whose page loads at its first selection. Until then it has
  // no page: it is neither checked nor put to sleep, and nothing keeps it awake.
  void setTabWaitingToLoad(TabManager::TabId id, bool waiting);

 signals:
  void tabMetadataChanged(TabManager::TabId id, const dalinira::TabPerformanceMetadata &metadata);
  void tabProtectionChanged(TabManager::TabId id, bool isProtected, dalinira::ProtectedReasons reasons);
  void tabRecentlyAudibleChanged(TabManager::TabId id, bool audible);
  void tabRecommendedStateChanged(TabManager::TabId id, dalinira::TabLifecycleState state);
  void tabLifecycleStateChanged(TabManager::TabId id, dalinira::TabLifecycleState state);
  void tabLifecycleTransitionFailed(TabManager::TabId id, dalinira::TabLifecycleState target);
  void tabFrozen(TabManager::TabId id);
  void tabResumed(TabManager::TabId id);
  void tabAboutToSleep(TabManager::TabId id);
  void tabDiscarded(TabManager::TabId id);
  void tabRestored(TabManager::TabId id);
  void tabFormDirtyChanged(TabManager::TabId id, bool dirty);
  void siteAllowlistChanged(const QStringList &patterns);
  void policyModeChanged(dalinira::PerformancePolicyMode mode);
  void discardEnabledChanged(bool enabled);
  void sleepSettingsChanged();
  // sleepSummary() may answer differently now.
  void sleepSummaryChanged();

 public slots:
  void onTabRegistered(TabManager::TabId id, TabManager::TabKind kind);
  void onTabActivated(TabManager::TabId id);
  void onTabTransferred(TabManager::TabId id, QObject *newOwner, bool detached);
  void onTabRemoved(TabManager::TabId id);
  void onTabUrlChanged(TabManager::TabId id, const QUrl &url);

 private slots:
  void onPageRecentlyAudibleChanged(bool audible);
  void onPageRecommendedStateChanged(dalinira::TabLifecycleState state);
  void onPageLifecycleStateChanged(dalinira::TabLifecycleState state);
  void onPageDialogStateChanged(bool open);
  void onPageLoadStarted();
  void onPageLoadFinished(bool ok);
  void onPageUrlChanged(const QUrl &url);
  void onDeadlineTimeout();

 private:
  void wirePageSignals(TabManager::TabId id, TabLifecycleAdapter *page);
  TabManager::TabId idForSender() const;
  bool isHardProtected(TabManager::TabId id) const;
  // Reasons that keep a tab out of light sleep: everything except unsaved
  // input, which light sleep preserves (and media only while it plays).
  ProtectedReasons lightSleepBlockingReasons(TabManager::TabId id) const;

  // Unsaved input (typed form values) is checked in the page just before light
  // sleep, through the engine adapter; the answer holds until the tab is shown
  // or navigates again (a hidden page cannot be typed into).
  enum class UnsavedInputCheck { NotChecked, Pending, Checked, Unknown };
  void requestUnsavedInputCheck(TabManager::TabId id, std::function<void()> done = {});
  void resetUnsavedInputCheck(TabManager::TabId id);
  QHash<TabManager::TabId, UnsavedInputCheck> unsavedInputChecks_;
  QSet<TabManager::TabId> waitingToLoad_;
  // What the page itself answered; no entry when it could not tell.
  QHash<TabManager::TabId, bool> unsavedInputAnswers_;
  QHash<TabManager::TabId, quint64> unsavedInputRequestSerial_;
  quint64 unsavedInputSerial_ = 0;
  bool applySleep(TabManager::TabId id, bool manual);
  struct PendingTransition {
    quint64 serial;
    TabLifecycleState target;
    TabLifecycleState origin;
    bool manual;
    QPointer<TabLifecycleAdapter> page;
    quint64 watchdogSerial = 0;
    bool awaitingConfirmation = false;
  };
  bool requestTransition(TabManager::TabId id, TabLifecycleState target, bool manual = false);
  void armTransitionTimeout(TabManager::TabId id, quint64 serial);
  void finishTransition(TabManager::TabId id, quint64 serial, bool reached);
  void cancelTransition(TabManager::TabId id, bool sleepingOnly = false);
  QHash<TabManager::TabId, PendingTransition> pendingTransitions_;
  quint64 transitionSerial_ = 0;
  void recomputeProtectedReasons(TabPerformanceMetadata &meta, const TabManager::TabRecord *record);
  bool isLifecycleEligible(const TabManager::TabRecord *record) const;
  // The tab's engine has a mechanism for `state`; the policy neither offers
  // nor attempts a state it lacks (Gecko has none today).
  bool engineSupportsState(TabManager::TabId id, TabLifecycleState state) const;
  // A refused stage waits (kRefusalBackoffFactor); each stage on its own, so
  // that a tab that refuses full sleep still sleeps lightly.
  struct Refusal {
    int count = 0;
    int64_t retryAtMs = 0;
    QString code;
  };
  using Refusals = QHash<TabManager::TabId, Refusal>;
  static int64_t refusalBackoffRemainingMs(const Refusals &refusals, TabManager::TabId id, int64_t now);
  void noteRefusal(TabManager::TabId id, TabLifecycleState target, const QString &code = {});
  void forgetRefusals(TabManager::TabId id);
  void scheduleNextDeadlineCheck();

  TabManager *tabManager_ = nullptr;
  std::unique_ptr<SystemMemoryPressureMonitor> memoryMonitor_;
  int64_t backgroundFreezeDelayOverrideMs_ = -1;  // -1: follow the inactivity timeout
  int64_t balancedFullSleepAfterMs_ = 0;           // 0: defaultFullSleepDelayMs(); -1: memory pressure only
  int64_t backgroundDiscardDelayMs_ = kDefaultBackgroundDiscardDelayMs;
  DiscardPolicyRequirement discardRequirement_ = DiscardPolicyRequirement::LongIdleOrMemoryPressure;
  PerformancePolicyMode policyMode_ = PerformancePolicyMode::Balanced;
  bool discardEnabled_ = true;
  int64_t sleepAfterMs_ = 0;
  bool powerSaving_ = false;
  bool sleepMediaTabs_ = false;

  QTimer *deadlineTimer_ = nullptr;
  bool isTearingDown_ = false;
  quint64 deadlineCheckCount_ = 0;

  QStringList siteAllowlist_;

  QHash<TabManager::TabId, TabPerformanceMetadata> metadataMap_;
  QHash<const TabLifecycleAdapter *, TabManager::TabId> pageToIdMap_;
  QHash<TabManager::TabId, bool> explicitMediaPlayback_;
  QHash<TabManager::TabId, bool> explicitBrowserDownload_;
  QHash<TabManager::TabId, bool> explicitPinned_;
  QHash<TabManager::TabId, bool> explicitFormDirty_;
  QHash<TabManager::TabId, bool> explicitPermissionPrompt_;
  QHash<TabManager::TabId, bool> explicitPageDialog_;
  Refusals lightSleepRefusals_;
  Refusals fullSleepRefusals_;
};

} // namespace dalinira
