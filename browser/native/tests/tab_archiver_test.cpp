// The tab archive in real (offscreen) windows: off by default, asks first,
// archives only what the user confirms, closes a tab only once its entry is on
// disk, and its settings, data clearing and container deletion. No engine, no
// user profile.
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QTimer>
#include <QToolButton>

#include <iostream>

#include "browser_window.h"
#include "desktop_tabs/tab_archiver.h"
#include "desktop_tabs/tab_performance_manager.h"
#include "desktop_tabs/tab_strip_widget.h"
#include "engine/gecko/container_registry.h"
#include "recording_engine_backend.h"
#include "settings/settings_page.h"

using dalinira::TabArchiver;
using dalinira::TabArchiveNotice;
using dalinira::session::TabArchiveStore;
using dalinira::test::RecordingView;

namespace {

int failures = 0;
#define EXPECT(c) \
  do { \
    if (!(c)) { \
      ++failures; \
      std::cerr << "FAIL " << __func__ << " line " << __LINE__ << ": " << #c << std::endl; \
    } \
  } while (false)
#define REQUIRE(c) \
  do { \
    EXPECT(c); \
    if (!(c)) return; \
  } while (false)

constexpr qint64 kMinute = 60 * 1000;
constexpr qint64 kDay = 24 * 60 * kMinute;

struct Browser {
  qint64 awake = 0;
  QDateTime now = QDateTime(QDate(2026, 12, 1), QTime(12, 0), QTimeZone::UTC);
  QTemporaryDir directory;
  BrowserProfileService profile{directory.path(), nullptr};
  TabManager tabs{nullptr, {[this] { return awake; }, [this] { return awake; }, [this] { return now; }}};
  SessionStore sessions{directory.path()};
  std::unique_ptr<TabArchiver> archiver;
  BrowserServices services;
  std::unique_ptr<BrowserWindow> window;

  explicit Browser(bool enabled = true) {
    QSettings().remove(QStringLiteral("tabArchive"));
    QSettings().remove(QStringLiteral("performance"));
    start();
    if (enabled) archiver->setEnabled(true);
    services.profileService = &profile;
    services.tabManager = &tabs;
    services.sessionStore = &sessions;
    services.tabArchiver = archiver.get();
    window = open(services);
  }
  // Also "after a restart": a new archiver with the stored settings.
  void start() {
    archiver.reset();
    archiver = std::make_unique<TabArchiver>(&profile, &tabs, TabArchiver::Timing{}, [this] { return now; });
    services.tabArchiver = archiver.get();
  }
  static std::unique_ptr<BrowserWindow> open(const BrowserServices &services) {
    auto window = std::make_unique<BrowserWindow>(services);
    window->resize(1000, 700);
    window->show();
    settle();
    return window;
  }
  static void settle() {
    for (int i = 0; i < 8; ++i) QApplication::processEvents();
  }
  void pass(qint64 ms) {
    awake += ms;
    now = now.addMSecs(ms);
  }
  uint64_t add(const char *url) { return addTo(*window, url); }
  static uint64_t addTo(BrowserWindow &window, const char *url) {
    const uint64_t id = window.tabInfo(window.addNewTab(QUrl(url))).id;
    settle();
    return id;
  }
  int at(uint64_t id) const { return window->findIndexByTabId(id); }
  bool isOpen(uint64_t id) const { return at(id) >= 0; }
  QUuid uuid(uint64_t id) const { return window->tabInfo(at(id)).uuid; }
  RecordingView *view(uint64_t id) const { return static_cast<RecordingView *>(window->tabInfo(at(id)).engineView.data()); }
  // The question on screen after a check, if any (not the line about a result).
  TabArchiveNotice *look() {
    archiver->check();
    settle();
    auto *notice = archiver->notice();
    return notice && notice->isAsking() ? notice : nullptr;
  }
  void press(const char *button) {
    if (auto *notice = archiver->notice())
      if (auto *found = notice->findChild<QPushButton *>(QLatin1String(button))) found->click();
    settle();
  }
  QStringList archived() {
    QStringList urls;
    const TabArchiveStore onDisk(directory.path());
    for (const auto &batch : onDisk.batches())
      for (const auto &tab : batch.tabs) urls.append(tab.url.toString());
    urls.sort();
    return urls;
  }
};

void offByDefault() {
  Browser b(false);
  EXPECT(!b.archiver->enabled());
  EXPECT(b.archiver->days() == 7);
  b.add("https://a.example/");
  b.add("https://shown.example/");
  b.pass(60 * kDay);
  EXPECT(!b.look());
  EXPECT(b.archived().isEmpty());
  b.archiver->setEnabled(true);
  EXPECT(b.look());
  b.archiver->setEnabled(false);
  Browser::settle();
  EXPECT(!b.archiver->notice());
}

void archivesWhatTheUserConfirms() {
  Browser b;
  const auto a = b.add("https://a.example/page"), c = b.add("https://c.example/");
  const auto shown = b.add("https://shown.example/"), pinned = b.add("https://pinned.example/");
  b.window->toggleTabPin(b.at(pinned));
  b.window->switchTab(b.at(shown));
  b.pass(6 * kDay);
  EXPECT(!b.look());
  b.pass(2 * kDay);
  auto *notice = b.look();
  REQUIRE(notice);
  EXPECT(notice->isVisible() && notice->window() == b.window.get());
  EXPECT(notice->tabs() == (QSet<QUuid>{b.uuid(a), b.uuid(c)}));
  EXPECT(b.isOpen(a) && b.archived().isEmpty());
  b.press("tab-archive-accept");
  EXPECT(!b.isOpen(a) && !b.isOpen(c) && b.isOpen(shown) && b.isOpen(pinned));
  EXPECT(b.archived() == (QStringList{"https://a.example/page", "https://c.example/"}));
  // The page on screen is still the one the user was on, and nothing else loaded.
  EXPECT(b.window->tabInfo(b.window->tabStrip()->currentIndex()).id == shown);
  EXPECT(b.archiver->store().batches().size() == 1);
  EXPECT(b.archiver->store().batches().first().archivedAt == b.now);
  EXPECT(b.archiver->store().batches().first().tabs.first().lastUsedAt == b.now.addDays(-8));
  // What happened is shown, and nothing is asked again today.
  notice = b.archiver->notice();
  REQUIRE(notice);
  EXPECT(!notice->isAsking());
  EXPECT(notice->findChild<QLabel *>("tab-archive-text")->text().contains(QLatin1Char('2')));
  notice->findChild<QToolButton *>("tab-archive-close")->click();
  Browser::settle();
  EXPECT(!b.archiver->notice());
}

void noAnswerArchivesNothing() {
  Browser b;
  const auto a = b.add("https://a.example/");
  b.add("https://shown.example/");
  b.pass(8 * kDay);
  REQUIRE(b.look());
  b.pass(30 * kMinute);
  EXPECT(b.look());
  b.pass(31 * kMinute);
  EXPECT(!b.look());
  EXPECT(b.isOpen(a) && b.archived().isEmpty());
  b.pass(20 * 60 * kMinute);
  EXPECT(!b.look());
  // Not even a restart asks sooner.
  b.start();
  EXPECT(!b.look());
  b.pass(5 * 60 * kMinute);
  EXPECT(b.look());
  // The calendar jumping back never silences it for longer than a day.
  b.press("tab-archive-later");
  b.now = b.now.addYears(-1);
  EXPECT(!b.look());
  b.pass(kDay + 11 * kMinute);
  EXPECT(b.look());
}

void laterAndCancel() {
  Browser b;
  const auto a = b.add("https://a.example/");
  b.add("https://shown.example/");
  b.pass(8 * kDay);
  REQUIRE(b.look());
  b.press("tab-archive-later");
  EXPECT(!b.archiver->notice() && b.isOpen(a) && b.archived().isEmpty());
  b.pass(23 * 60 * kMinute);
  EXPECT(!b.look());
  b.pass(2 * 60 * kMinute);
  REQUIRE(b.look());
  // Cancel: these tabs count as just used.
  b.press("tab-archive-cancel");
  EXPECT(!b.archiver->notice() && b.isOpen(a));
  b.pass(6 * kDay);
  EXPECT(!b.look());
  b.pass(2 * kDay);
  EXPECT(b.look());
}

void choosingTabs() {
  Browser b;
  const auto a = b.add("https://a.example/"), c = b.add("https://c.example/"), d = b.add("https://d.example/");
  b.add("https://shown.example/");
  b.pass(8 * kDay);
  auto *notice = b.look();
  REQUIRE(notice);
  auto *list = notice->findChild<QWidget *>("tab-archive-list");
  REQUIRE(list);
  EXPECT(!list->isVisible());
  b.press("tab-archive-choose");
  EXPECT(list->isVisible());
  const auto rows = list->findChildren<QCheckBox *>();
  REQUIRE(rows.size() == 3);
  const auto rowOf = [&](const char *host) {
    for (auto *row : rows)
      if (row->accessibleName().contains(QLatin1String(host))) return row;
    return rows.first();
  };
  rowOf("a.example")->setChecked(false);
  EXPECT(!notice->chosen().contains(b.uuid(a)));
  // "Pin" protects the tab at once and takes it off the list.
  rowOf("c.example")->parentWidget()->findChild<QToolButton *>("tab-archive-pin")->click();
  Browser::settle();
  EXPECT(b.window->tabInfo(b.at(c)).isPinned);
  EXPECT(notice->tabs() == (QSet<QUuid>{b.uuid(a), b.uuid(d)}));
  b.press("tab-archive-accept");
  EXPECT(b.isOpen(a) && b.isOpen(c) && !b.isOpen(d));
  EXPECT(b.archived() == QStringList{"https://d.example/"});
  // The unticked tab was kept on purpose: not asked again tomorrow.
  b.pass(2 * kDay);
  EXPECT(!b.look());
}

void askedAgainRightBeforeClosing() {
  Browser b;
  const auto a = b.add("https://a.example/"), c = b.add("https://c.example/"), d = b.add("https://d.example/");
  const auto shown = b.add("https://shown.example/");
  b.pass(8 * kDay);
  REQUIRE(b.look());
  b.view(a)->mediaInUse = true;
  b.window->switchTab(b.at(c));
  b.window->switchTab(b.at(shown));
  b.press("tab-archive-accept");
  EXPECT(b.isOpen(a) && b.isOpen(c) && !b.isOpen(d));
  EXPECT(b.archived() == QStringList{"https://d.example/"});
}

void noticeFollowsTheTabs() {
  Browser b;
  const auto a = b.add("https://a.example/"), c = b.add("https://c.example/");
  b.add("https://shown.example/");
  b.pass(8 * kDay);
  auto *notice = b.look();
  REQUIRE(notice);
  b.view(a)->mediaInUse = true;
  REQUIRE(b.look() == notice);
  EXPECT(notice->tabs() == QSet<QUuid>{b.uuid(c)});
  b.window->closeTab(b.at(c));
  Browser::settle();
  EXPECT(!b.look());
  // Asked once today already, also when nothing was left to ask.
  b.view(a)->mediaInUse = false;
  EXPECT(!b.look());
  b.pass(kDay);
  EXPECT(b.look());
}

// Tabs left at different times are asked about together.
void oneStripForAll() {
  Browser b;
  const auto a = b.add("https://a.example/");
  const auto c = b.add("https://c.example/");
  b.pass(20 * kMinute);
  const auto d = b.add("https://d.example/");  // c is left now
  b.pass(20 * kMinute);
  b.add("https://shown.example/");
  b.pass(7 * kDay - 35 * kMinute);
  EXPECT(!b.look());  // a is due, c and d are within the hour
  b.pass(20 * kMinute);
  EXPECT(!b.look());
  b.pass(15 * kMinute);
  auto *notice = b.look();
  REQUIRE(notice);
  EXPECT(notice->tabs() == (QSet<QUuid>{b.uuid(a), b.uuid(c), b.uuid(d)}));
}

// The wait has an end; a tab that becomes due later joins the open strip.
void laterTabsJoinTheStrip() {
  Browser b;
  const auto a = b.add("https://a.example/");
  const auto c = b.add("https://c.example/");
  b.pass(50 * kMinute);
  const auto d = b.add("https://d.example/");
  b.pass(50 * kMinute);
  b.add("https://shown.example/");
  b.pass(7 * kDay - 39 * kMinute);
  auto *notice = b.look();
  REQUIRE(notice);
  EXPECT(notice->tabs() == (QSet<QUuid>{b.uuid(a), b.uuid(c)}));
  // Not while the user is choosing: nobody confirms a tab they did not see.
  b.press("tab-archive-choose");
  b.pass(45 * kMinute);
  REQUIRE(b.look() == notice);
  EXPECT(notice->tabs().size() == 2);
  b.press("tab-archive-choose");
  REQUIRE(b.look() == notice);
  EXPECT(notice->tabs() == (QSet<QUuid>{b.uuid(a), b.uuid(c), b.uuid(d)}));
  EXPECT(notice->chosen().size() == 3);
  EXPECT(notice->findChild<QLabel *>("tab-archive-text")->text().contains(QLatin1Char('3')));
  b.press("tab-archive-accept");
  EXPECT(b.archived().size() == 3);
}

void atMostOncePerDay() {
  Browser b;
  b.add("https://a.example/");
  b.add("https://shown.example/");
  b.pass(8 * kDay);
  REQUIRE(b.look());
  b.start();  // closed while the question was open
  b.pass(20 * 60 * kMinute);
  EXPECT(!b.look());
  b.pass(5 * 60 * kMinute);
  EXPECT(b.look());
}

void openListKeepsTheStrip() {
  Browser b;
  const auto a = b.add("https://a.example/");
  const auto shown = b.add("https://shown.example/");
  b.pass(8 * kDay);
  auto *notice = b.look();
  REQUIRE(notice);
  b.press("tab-archive-choose");
  b.pass(3 * 60 * kMinute);
  EXPECT(b.look() == notice);
  b.now = b.now.addDays(3);  // the clock changed
  EXPECT(b.look() == notice);
  b.pass(20 * kMinute);
  // Looking at a listed tab does not take the list away; it is not archived.
  b.window->switchTab(b.at(a));
  b.window->switchTab(b.at(shown));
  REQUIRE(b.look() == notice);
  b.press("tab-archive-accept");
  EXPECT(b.isOpen(a) && b.archived().isEmpty());
}

void closedListGivesTheFullTimeAgain() {
  Browser b;
  b.add("https://a.example/");
  b.add("https://shown.example/");
  b.pass(8 * kDay);
  auto *notice = b.look();
  REQUIRE(notice);
  b.press("tab-archive-choose");
  b.pass(3 * 60 * kMinute);
  EXPECT(b.look() == notice);
  b.press("tab-archive-choose");
  b.pass(50 * kMinute);
  EXPECT(b.look() == notice);
  b.pass(11 * kMinute);
  EXPECT(!b.look());
}

void unknownInputIsAskedFirst() {
  Browser b;
  const auto a = b.add("https://a.example/"), c = b.add("https://c.example/");
  b.add("https://shown.example/");
  b.view(a)->unsavedInput = true;
  b.pass(8 * kDay);
  auto *notice = b.look();
  REQUIRE(notice);
  EXPECT(notice->tabs() == QSet<QUuid>{b.uuid(c)});
}

// The archive asks the pages itself, whatever tab sleep is set to.
void inputIsCheckedWithSleepOff() {
  Browser b;
  auto *performance = b.tabs.performanceManager();
  const auto mode = performance->policyMode();
  performance->setPolicyMode(dalinira::PerformancePolicyMode::Off);
  const auto a = b.add("https://a.example/");
  b.add("https://shown.example/");
  b.view(a)->unsavedInput = true;
  b.pass(8 * kDay);
  EXPECT(!b.look());
  EXPECT(b.view(a)->inputChecks > 0);
  EXPECT(b.isOpen(a) && b.archived().isEmpty());
  performance->setPolicyMode(mode);
}

void oldInputAnswersAreNotTrusted() {
  Browser b;
  const auto a = b.add("https://a.example/"), c = b.add("https://c.example/");
  b.add("https://shown.example/");
  b.pass(8 * kDay);
  // Answered "nothing typed" earlier, as before light sleep.
  b.tabs.performanceManager()->checkUnsavedInput(b.uuid(a));
  b.view(a)->unsavedInput = true;
  auto *notice = b.look();
  REQUIRE(notice);
  EXPECT(notice->tabs() == QSet<QUuid>{b.uuid(c)});
}

void inputIsCheckedAgainBeforeClosing() {
  Browser b;
  const auto a = b.add("https://a.example/"), c = b.add("https://c.example/"), d = b.add("https://d.example/");
  b.add("https://shown.example/");
  b.pass(8 * kDay);
  REQUIRE(b.look());
  EXPECT(b.archiver->notice()->tabs().size() == 3);
  b.view(a)->unsavedInput = true;
  b.view(c)->unsavedInput = std::nullopt;
  b.press("tab-archive-accept");
  EXPECT(b.isOpen(a) && b.isOpen(c) && !b.isOpen(d));
  EXPECT(b.archived() == QStringList{"https://d.example/"});
}

void unknownInputKeepsTheTab() {
  Browser b;
  const auto a = b.add("https://a.example/");
  b.add("https://shown.example/");
  b.view(a)->unsavedInput = std::nullopt;
  b.pass(8 * kDay);
  EXPECT(!b.look());
  EXPECT(b.isOpen(a));
}

void waitFor(const std::function<bool()> &done) {
  QElapsedTimer timer;
  timer.start();
  while (!done() && timer.elapsed() < 6000) QApplication::processEvents(QEventLoop::AllEvents, 20);
}

void slowAndMissingAnswers() {
  Browser b;
  const auto a = b.add("https://a.example/");
  b.add("https://shown.example/");
  b.view(a)->holdInputAnswers = true;
  b.pass(8 * kDay);
  EXPECT(!b.look());
  EXPECT(!b.look());  // one question at a time
  EXPECT(b.view(a)->heldInputAnswers.size() == 1);
  b.view(a)->answerInputChecks();
  Browser::settle();
  REQUIRE(b.archiver->notice());
  // Nothing closes before the answer, and nothing without one.
  b.press("tab-archive-accept");
  EXPECT(b.isOpen(a) && b.archived().isEmpty());
  b.press("tab-archive-accept");
  EXPECT(b.view(a)->heldInputAnswers.size() == 1);
  waitFor([&] { return !b.archiver->notice() || !b.archiver->notice()->isAsking(); });
  REQUIRE(b.archiver->notice());
  EXPECT(!b.archiver->notice()->isAsking() && b.archiver->notice()->isEnabled());
  b.view(a)->answerInputChecks();  // too late
  Browser::settle();
  EXPECT(b.isOpen(a) && b.archived().isEmpty());
}

// Another page still thinking never swallows the user's click.
void archiveWorksWhileAnotherPageIsAsked() {
  Browser b;
  const auto a = b.add("https://a.example/"), c = b.add("https://c.example/");
  b.add("https://shown.example/");
  b.view(c)->mediaInUse = true;
  b.view(c)->holdInputAnswers = true;
  b.pass(8 * kDay);
  REQUIRE(b.look());
  b.view(c)->mediaInUse = false;
  REQUIRE(b.look());
  EXPECT(b.view(c)->heldInputAnswers.size() == 1);
  b.press("tab-archive-accept");
  EXPECT(!b.isOpen(a) && b.isOpen(c));
  b.view(c)->answerInputChecks();
  Browser::settle();
  EXPECT(b.isOpen(c) && b.archived() == QStringList{"https://a.example/"});
}

void sleepingTabsUseTheAnswerFromBefore() {
  Browser b;
  auto *performance = b.tabs.performanceManager();
  const auto a = b.add("https://a.example/"), c = b.add("https://c.example/");
  b.add("https://shown.example/");
  b.view(a)->canSleep = b.view(c)->canSleep = true;
  b.view(c)->unsavedInput = true;  // the user may still put it to sleep
  EXPECT(performance->sleepTab(b.uuid(a)) && performance->sleepTab(b.uuid(c)));
  const int checks = b.view(a)->inputChecks, typedChecks = b.view(c)->inputChecks;
  b.pass(8 * kDay);
  auto *notice = b.look();
  REQUIRE(notice);
  EXPECT(notice->tabs() == QSet<QUuid>{b.uuid(a)});
  EXPECT(performance->isTabDiscarded(b.uuid(a)) && performance->isTabDiscarded(b.uuid(c)));
  EXPECT(b.view(a)->inputChecks == checks && b.view(c)->inputChecks == typedChecks);
  b.press("tab-archive-accept");
  EXPECT(!b.isOpen(a) && b.isOpen(c));
  EXPECT(b.archived() == QStringList{"https://a.example/"});
}

void sleepingTabWithoutAnAnswerStays() {
  Browser b;
  auto *performance = b.tabs.performanceManager();
  const auto a = b.add("https://a.example/");
  b.add("https://shown.example/");
  b.view(a)->canSleep = true;
  b.view(a)->setLifecycleState(dalinira::TabLifecycleState::Frozen);
  EXPECT(performance->isTabFrozen(b.uuid(a)));
  const int checks = b.view(a)->inputChecks;
  b.pass(8 * kDay);
  EXPECT(!b.look());
  EXPECT(b.view(a)->inputChecks == checks && performance->isTabFrozen(b.uuid(a)));
}

void refusedCloseIsRolledBack() {
  Browser b;
  const auto a = b.add("https://a.example/"), c = b.add("https://c.example/");
  b.add("https://shown.example/");
  b.view(a)->allowClose = false;
  b.pass(8 * kDay);
  REQUIRE(b.look());
  b.press("tab-archive-accept");
  EXPECT(b.isOpen(a) && !b.isOpen(c));
  EXPECT(b.archived() == QStringList{"https://c.example/"});
}

void unwritableArchiveClosesNothing() {
  Browser b;
  const auto a = b.add("https://a.example/");
  b.add("https://shown.example/");
  b.pass(8 * kDay);
  REQUIRE(b.look());
  // A folder in the file's place.
  QDir().mkpath(b.archiver->store().filePath() + "/x");
  b.press("tab-archive-accept");
  EXPECT(b.isOpen(a));
  REQUIRE(b.archiver->notice());
  EXPECT(!b.archiver->notice()->isAsking());
}

void everyNormalWindowOnce() {
  Browser b;
  const auto a = b.add("https://a.example/");
  b.add("https://shown.example/");
  auto second = Browser::open(b.services);
  const auto c = Browser::addTo(*second, "https://c.example/");
  Browser::addTo(*second, "https://shown-too.example/");
  QTemporaryDir directory;
  BrowserProfileService secretProfile(directory.path(), nullptr, nullptr, true);
  BrowserServices secret = b.services;
  secret.profileService = &secretProfile;
  auto privateWindow = Browser::open(secret);
  Browser::addTo(*privateWindow, "https://secret.example/");
  Browser::addTo(*privateWindow, "https://secret-shown.example/");
  b.pass(8 * kDay);
  auto *notice = b.look();
  REQUIRE(notice);
  EXPECT(notice->tabs().size() == 2);
  EXPECT(notice->window() != privateWindow.get());
  b.press("tab-archive-accept");
  EXPECT(!b.isOpen(a) && second->findIndexByTabId(c) < 0);
  EXPECT(b.archived() == (QStringList{"https://a.example/", "https://c.example/"}));
}

void notRightAfterAWakeUp() {
  Browser b;
  b.add("https://a.example/");
  b.add("https://shown.example/");
  b.pass(8 * kDay);
  b.now = b.now.addDays(3);  // the clock changed
  EXPECT(!b.look());
  b.pass(11 * kMinute);
  EXPECT(b.look());
}

void nothingInFullScreen() {
  Browser b;
  b.add("https://a.example/");
  b.add("https://shown.example/");
  b.pass(8 * kDay);
  b.window->showFullScreen();
  Browser::settle();
  EXPECT(!b.look());
  b.window->showNormal();
  Browser::settle();
  auto *notice = b.look();
  REQUIRE(notice);
  b.window->showFullScreen();
  Browser::settle();
  EXPECT(!notice->isVisible());
  b.window->showNormal();
  Browser::settle();
  EXPECT(notice->isVisible());
}

void shortTimesForTryingOut() {
  EXPECT(TabArchiver::Timing::fromEnvironment().unusedAfterMs == 0);
  EXPECT(TabArchiver::Timing::fromEnvironment().askAgainMs == kDay);
  qputenv("DALINIRA_TAB_ARCHIVE_TEST_MINUTES", "2");
  const auto quick = TabArchiver::Timing::fromEnvironment();
  EXPECT(quick.unusedAfterMs == 2 * kMinute && quick.askAgainMs == 2 * kMinute);
  EXPECT(quick.settleMs <= 2 * kMinute && quick.checkEveryMs < kMinute);
  for (const char *invalid : {"0", "-3", "61", "x", ""}) {
    qputenv("DALINIRA_TAB_ARCHIVE_TEST_MINUTES", invalid);
    EXPECT(TabArchiver::Timing::fromEnvironment().unusedAfterMs == 0);
  }
  qunsetenv("DALINIRA_TAB_ARCHIVE_TEST_MINUTES");
}

// ---- Settings --------------------------------------------------------------

SettingsPage *settingsPage(BrowserWindow &window, SettingsPage::Category category) {
  window.showSettings(category);
  Browser::settle();
  return window.findChild<SettingsPage *>();
}

void settingsCard() {
  Browser b(false);
  auto *page = settingsPage(*b.window, SettingsPage::Category::Performance);
  REQUIRE(page);
  auto *toggle = page->findChild<QCheckBox *>("settings-tab-archive-toggle");
  auto *days = page->findChild<QComboBox *>("settings-tab-archive-days");
  auto *input = page->findChild<QLineEdit *>("settings-tab-archive-input");
  auto *add = page->findChild<QPushButton *>("settings-tab-archive-add");
  auto *list = page->findChild<QListWidget *>("settings-tab-archive-list");
  REQUIRE(toggle && days && input && add && list);
  EXPECT(!toggle->isChecked());
  EXPECT(days->currentData().toInt() == 7);
  QList<int> offered;
  for (int i = 0; i < days->count(); ++i) offered.append(days->itemData(i).toInt());
  EXPECT(offered == (QList<int>{1, 3, 7, 14, 30}));
  toggle->setChecked(true);
  days->setCurrentIndex(days->findData(14));
  EXPECT(b.archiver->enabled() && b.archiver->rules().unusedAfterMs == 14 * kDay);
  EXPECT(b.archiver->rules().keepSites.isEmpty());

  input->setText("https://www.shop.example/basket/");
  add->click();
  EXPECT(b.archiver->keepSites() == QStringList{"shop.example/basket"});
  EXPECT(input->text().isEmpty());
  auto *status = page->findChild<QLabel *>("settings-tab-archive-status");
  REQUIRE(status);
  for (const char *refused : {"javascript:alert(1)", "not a site", "ftp://shop.example/", "shop.example/basket"}) {
    input->setText(refused);
    add->click();
    EXPECT(status->isVisible());
    EXPECT(b.archiver->keepSites().size() == 1);
  }

  const QList<QPair<const char *, const char *>> suggested{
      {"Gmail", "https://mail.google.com/mail/u/0/#inbox"},
      {"Outlook", "https://outlook.live.com/mail/0/"},
      {"Google Docs", "https://docs.google.com/document/d/1/edit"},
      {"Office", "https://word.cloud.microsoft/open"},
      {"Notion", "https://www.notion.so/page"},
      {"Discord", "https://discord.com/channels/@me"},
      {"Reddit", "https://old.reddit.com/r/linux"}};
  const auto buttons = page->findChildren<QPushButton *>("settings-tab-archive-suggestion");
  EXPECT(buttons.size() == suggested.size());
  for (const auto &[name, url] : suggested) {
    QPushButton *button = nullptr;
    for (auto *candidate : buttons)
      if (candidate->text().contains(QLatin1String(name))) button = candidate;
    REQUIRE(button);
    EXPECT(button->isEnabled());
    button->click();
    EXPECT(!button->isEnabled());
    const auto sites = b.archiver->keepSites();
    EXPECT(std::any_of(sites.cbegin(), sites.cend(),
                       [&](const QString &site) { return dalinira::matchesKeepSite(QUrl(url), site); }));
  }
  // Rows are not selectable: no highlight behind their text.
  list->setCurrentRow(0);
  EXPECT(list->selectedItems().isEmpty());
  list->setFocus();
  Browser::settle();
  EXPECT(list->hasFocus() && list->count() > 1);
  const QImage rows = list->viewport()->grab().toImage();
  const auto behindText = [&](int row) {
    const QRect place = list->visualItemRect(list->item(row));
    return rows.pixelColor(place.center().x(), place.top() + 4);
  };
  EXPECT(behindText(0) == behindText(1));
  // Every entry can be removed; a removed suggestion can be added again.
  for (qsizetype left = b.archiver->keepSites().size(); left > 0; --left) {
    REQUIRE(list->itemWidget(list->item(0)));
    auto *remove = list->itemWidget(list->item(0))->findChild<QPushButton *>("settings-tab-archive-remove");
    REQUIRE(remove);
    remove->click();
    Browser::settle();
  }
  EXPECT(b.archiver->keepSites().isEmpty());
  EXPECT(buttons.first()->isEnabled());

  b.start();
  EXPECT(b.archiver->enabled() && b.archiver->days() == 14);
}

void privateWindowsHaveNoCard() {
  Browser b;
  QTemporaryDir directory;
  BrowserProfileService secretProfile(directory.path(), nullptr, nullptr, true);
  BrowserServices secret = b.services;
  secret.profileService = &secretProfile;
  auto window = Browser::open(secret);
  auto *page = settingsPage(*window, SettingsPage::Category::Performance);
  REQUIRE(page);
  EXPECT(!page->findChild<QCheckBox *>("settings-tab-archive-toggle"));
}

void store(Browser &b, const char *url, const QDateTime &at, int container = 0) {
  dalinira::session::ArchivedTab tab;
  tab.id = QUuid::createUuid();
  tab.url = QUrl(url);
  tab.title = "Title";
  tab.containerId = container;
  EXPECT(b.archiver->store().addBatch({tab}, at));
}

// Answers the clear-data dialog and its two message boxes.
void clearData(Browser &b, const char *range, bool archive) {
  auto *page = settingsPage(*b.window, SettingsPage::Category::Privacy);
  REQUIRE(page);
  auto *open = page->findChild<QPushButton *>("settings-privacy-clear-data-btn");
  REQUIRE(open);
  int steps = 0;
  bool sent = false;
  QTimer answer;
  QObject::connect(&answer, &QTimer::timeout, [&] {
    QWidget *top = QApplication::activeModalWidget();
    if (!top || ++steps > 200) return;
    if (auto *box = qobject_cast<QMessageBox *>(top)) {
      if (auto *yes = box->button(QMessageBox::Yes)) yes->click();
      else box->accept();
      return;
    }
    auto *dialog = qobject_cast<QDialog *>(top);
    auto *box = dialog ? dialog->findChild<QCheckBox *>("settings-clear-tab-archive") : nullptr;
    if (!box || sent) {
      if (dialog) dialog->reject();
      return;
    }
    sent = true;
    EXPECT(!box->isChecked());
    auto *ranges = dialog->findChild<QComboBox *>();
    ranges->setCurrentIndex(ranges->findData(QLatin1String(range)));
    box->setChecked(archive);
    auto *confirm = dialog->findChild<QPushButton *>("danger");
    EXPECT(confirm->isEnabled() == archive);
    // Queued: a timer does not run again inside its own handler.
    if (archive) QMetaObject::invokeMethod(confirm, &QPushButton::click, Qt::QueuedConnection);
    else dialog->reject();
  });
  answer.start(5);
  open->click();
  EXPECT(sent);
}

void clearingBrowsingData() {
  Browser b;
  const QDateTime real = QDateTime::currentDateTimeUtc();
  store(b, "https://old.example/", real.addDays(-3));
  store(b, "https://new.example/", real.addSecs(-60));
  clearData(b, "day", false);
  EXPECT(b.archived().size() == 2);
  clearData(b, "day", true);
  EXPECT(b.archived() == QStringList{"https://old.example/"});
  clearData(b, "all", true);
  EXPECT(b.archived().isEmpty());
  EXPECT(!QFile::exists(b.archiver->store().filePath()));
}

void deletingAContainer() {
  Browser b;
  for (int i = 0; i < 5; ++i) store(b, "https://in.example/", b.now, 3);
  store(b, "https://out.example/", b.now);
  // The question names the number; when the archive cannot change nothing is deleted.
  dalinira::engine::ContainerRegistry registry;
  registry.replace({{3, "Work", "blue", "circle"}});
  int deleted = 0;
  QString question;
  SettingsPage::Hooks fake;
  fake.containerRegistry = [&] { return &registry; };
  fake.tabArchiver = [&] { return b.archiver.get(); };
  fake.deleteContainer = [&](int, std::function<void(bool)> done) { ++deleted; done(true); };
  SettingsPage page(&b.profile, std::move(fake));
  page.show();
  page.setCategory(SettingsPage::Category::Containers);
  Browser::settle();
  auto *remove = page.findChild<QPushButton *>("containers-delete-button");
  REQUIRE(remove);
  QTimer answer;
  QObject::connect(&answer, &QTimer::timeout, [&] {
    auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
    if (!box) return;
    if (box->objectName() != QLatin1String("containers-delete-confirm")) {
      box->accept();
      return;
    }
    question = box->text();
    for (auto *button : box->buttons())
      if (box->buttonRole(button) == QMessageBox::DestructiveRole) button->click();
  });
  answer.start(5);
  if (auto *list = page.findChild<QListWidget *>("containers-list")) list->setCurrentRow(0);
  const QString folder = QFileInfo(b.archiver->store().filePath()).path();
  QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
  remove->click();
  QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
  EXPECT(question.contains(QLatin1Char('5')));
  EXPECT(deleted == 0 && b.archived().size() == 6);
  remove->click();
  EXPECT(deleted == 1);
  EXPECT(b.archived() == QStringList{"https://out.example/"});
}

}  // namespace

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  dalinira::test::ScopedRecordingBackend backend;
  QSettings().setValue(QStringLiteral("browser/layout"), QStringLiteral("classic"));
  offByDefault();
  archivesWhatTheUserConfirms();
  noAnswerArchivesNothing();
  laterAndCancel();
  choosingTabs();
  askedAgainRightBeforeClosing();
  noticeFollowsTheTabs();
  oneStripForAll();
  laterTabsJoinTheStrip();
  atMostOncePerDay();
  openListKeepsTheStrip();
  closedListGivesTheFullTimeAgain();
  unknownInputIsAskedFirst();
  inputIsCheckedWithSleepOff();
  oldInputAnswersAreNotTrusted();
  inputIsCheckedAgainBeforeClosing();
  unknownInputKeepsTheTab();
  slowAndMissingAnswers();
  archiveWorksWhileAnotherPageIsAsked();
  sleepingTabsUseTheAnswerFromBefore();
  sleepingTabWithoutAnAnswerStays();
  refusedCloseIsRolledBack();
  unwritableArchiveClosesNothing();
  everyNormalWindowOnce();
  notRightAfterAWakeUp();
  nothingInFullScreen();
  shortTimesForTryingOut();
  settingsCard();
  privateWindowsHaveNoCard();
  clearingBrowsingData();
  deletingAContainer();
  std::cout << failures << " failed checks" << std::endl;
  return failures == 0 ? 0 : 1;
}
