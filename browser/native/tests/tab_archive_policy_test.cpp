// Which tabs the tab archive leaves open: the rules alone, then the facts a
// real (offscreen) browser window gives them. No engine, no user profile.
#include <QApplication>
#include <QSettings>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTimeZone>

#include <iostream>

#include "browser_window.h"
#include "desktop_tabs/tab_archive_policy.h"
#include "desktop_tabs/tab_group_model.h"
#include "downloads/general_download_manager.h"
#include "recording_engine_backend.h"
#include "tiling/tile_controller.h"

using dalinira::KeepOpenReason;
using dalinira::KeepOpenReasons;
using dalinira::ProtectedReason;
using dalinira::TabArchiveFacts;
using dalinira::TabArchiveRules;
using dalinira::TabUsageTracker;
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
#define EXPECT_REASONS(actual, expected) \
  do { \
    const auto got = (actual).toInt(); \
    const auto want = KeepOpenReasons(expected).toInt(); \
    if (got != want) { \
      ++failures; \
      std::cerr << "FAIL " << __func__ << " line " << __LINE__ << ": " << #expected << ", got 0x" << std::hex << got \
                << std::dec << std::endl; \
    } \
  } while (false)

constexpr qint64 kMinute = 60 * 1000;
constexpr qint64 kDay = 24 * 60 * kMinute;
const KeepOpenReasons kNone;

TabArchiveFacts oldTab() {
  TabArchiveFacts tab;
  tab.url = QUrl("https://news.example/story?id=4");
  tab.unsavedInput = false;
  tab.reopenable = true;
  tab.unusedMs = 8 * kDay;
  tab.settled = true;
  return tab;
}

template <typename Change>
KeepOpenReasons reasonsAfter(Change change, const TabArchiveRules &rules = {}) {
  TabArchiveFacts tab = oldTab();
  change(tab);
  return dalinira::reasonsToKeepOpen(tab, rules);
}

void everyProtectionKeepsTheTab() {
  EXPECT_REASONS(reasonsAfter([](auto &) {}), kNone);
  EXPECT_REASONS(reasonsAfter([](auto &t) { t.excludedWindow = true; }), KeepOpenReason::PrivateWindow);
  EXPECT_REASONS(reasonsAfter([](auto &t) { t.tor = true; }), KeepOpenReason::TorTab);
  EXPECT_REASONS(reasonsAfter([](auto &t) { t.onScreen = true; }), KeepOpenReason::OnScreen);
  EXPECT_REASONS(reasonsAfter([](auto &t) { t.tiled = true; }), KeepOpenReason::Tiled);
  EXPECT_REASONS(reasonsAfter([](auto &t) { t.pinned = true; }), KeepOpenReason::Pinned);
  EXPECT_REASONS(reasonsAfter([](auto &t) { t.savedSite = true; }), KeepOpenReason::SavedSite);
  EXPECT_REASONS(reasonsAfter([](auto &t) { t.inFolder = true; }), KeepOpenReason::InFolder);
  EXPECT_REASONS(reasonsAfter([](auto &t) { t.moving = true; }), KeepOpenReason::Moving);
  EXPECT_REASONS(reasonsAfter([](auto &t) { t.loading = true; }), KeepOpenReason::Loading);
  EXPECT_REASONS(reasonsAfter([](auto &t) { t.mediaInUse = true; }), KeepOpenReason::Media);
  EXPECT_REASONS(reasonsAfter([](auto &t) { t.capturing = true; }), KeepOpenReason::Capture);
  EXPECT_REASONS(reasonsAfter([](auto &t) { t.leaveWarning = true; }), KeepOpenReason::LeaveWarning);
  EXPECT_REASONS(reasonsAfter([](auto &t) { t.unsavedInput = true; }), KeepOpenReason::UnsavedInput);
  EXPECT_REASONS(reasonsAfter([](auto &t) { t.unsavedInput.reset(); }), KeepOpenReason::UnsavedInput);
  EXPECT_REASONS(reasonsAfter([](auto &t) { t.reopenable = false; }), KeepOpenReason::NotReopenable);
  EXPECT_REASONS(reasonsAfter([](auto &t) { t.settled = false; }), KeepOpenReason::NotSettled);
}

void sleepProtectionsCountToo() {
  const auto with = [](ProtectedReason reason) {
    return reasonsAfter([reason](auto &t) { t.protections = reason; });
  };
  EXPECT_REASONS(with(ProtectedReason::Visible), KeepOpenReason::OnScreen);
  EXPECT_REASONS(with(ProtectedReason::RecentlyAudible), KeepOpenReason::Media);
  EXPECT_REASONS(with(ProtectedReason::MediaPlayback), KeepOpenReason::Media);
  for (const auto reason : {ProtectedReason::WebRTC, ProtectedReason::Camera, ProtectedReason::Microphone,
                            ProtectedReason::ScreenCapture})
    EXPECT_REASONS(with(reason), KeepOpenReason::Capture);
  EXPECT_REASONS(with(ProtectedReason::BrowserDownload), KeepOpenReason::Download);
  EXPECT_REASONS(with(ProtectedReason::UserPinned), KeepOpenReason::Pinned);
  EXPECT_REASONS(with(ProtectedReason::UserAllowlisted), KeepOpenReason::NeverSleepSite);
  EXPECT_REASONS(with(ProtectedReason::FormOrEditState), KeepOpenReason::UnsavedInput);
  EXPECT_REASONS(with(ProtectedReason::PageDialog), KeepOpenReason::Dialog);
}

void unusedTimeDecides() {
  TabArchiveRules rules;
  rules.unusedAfterMs = 3 * kDay;
  EXPECT_REASONS(reasonsAfter([](auto &t) { t.unusedMs = 3 * kDay; }, rules), kNone);
  EXPECT_REASONS(reasonsAfter([](auto &t) { t.unusedMs = 3 * kDay - 1; }, rules), KeepOpenReason::RecentlyUsed);
  rules.unusedAfterMs = 0;  // never "at once"
  EXPECT_REASONS(reasonsAfter([](auto &) {}, rules), KeepOpenReason::RecentlyUsed);
}

void keepListTakesDomainsAndAddresses() {
  using dalinira::matchesKeepSite;
  using dalinira::normalizeKeepSite;
  EXPECT(normalizeKeepSite("  https://www.Discord.com/ ") == "discord.com");
  EXPECT(normalizeKeepSite("*.reddit.com") == "reddit.com");
  EXPECT(normalizeKeepSite("https://docs.google.com/Document/d/1/#h") == "docs.google.com/Document/d/1");
  EXPECT(normalizeKeepSite("shop.example/item?id=4") == "shop.example/item?id=4");
  for (const char *nothing : {"", "   ", "/", "https://", "?x=1", "dalinira://settings/", "file:///etc/passwd"})
    EXPECT(normalizeKeepSite(nothing).isEmpty());

  for (const char *name : {"gmail", " Gmail ", "gmail/inbox", "www.gmail"}) EXPECT(dalinira::isIncompleteKeepSite(name));
  for (const char *complete : {"mail.google.com", "discord.com/channels", "localhost", "localhost:8080", "192.168.1.5",
                               "http://nas", "http://nas/photos", "", "not a site"})
    EXPECT(!dalinira::isIncompleteKeepSite(complete));

  const QString domain = normalizeKeepSite("discord.com");
  EXPECT(matchesKeepSite(QUrl("https://discord.com/channels/1"), domain));
  EXPECT(matchesKeepSite(QUrl("http://canary.discord.com:8080/"), domain));
  EXPECT(!matchesKeepSite(QUrl("https://notdiscord.com/"), domain));
  EXPECT(!matchesKeepSite(QUrl("https://discord.com.evil.example/"), domain));

  const QString folder = normalizeKeepSite("docs.google.com/document");
  EXPECT(matchesKeepSite(QUrl("https://docs.google.com/document"), folder));
  EXPECT(matchesKeepSite(QUrl("https://docs.google.com/document/d/1?tab=2"), folder));
  EXPECT(!matchesKeepSite(QUrl("https://docs.google.com/documents"), folder));
  EXPECT(!matchesKeepSite(QUrl("https://docs.google.com/spreadsheets"), folder));

  const QString page = normalizeKeepSite("https://shop.example/item?id=4");
  EXPECT(matchesKeepSite(QUrl("https://shop.example/item?id=4#reviews"), page));
  EXPECT(!matchesKeepSite(QUrl("https://shop.example/item?id=42"), page));
  EXPECT(!matchesKeepSite(QUrl("https://shop.example/item"), page));

  EXPECT(matchesKeepSite(QUrl::fromEncoded("https://xn--mnchen-3ya.de/"), normalizeKeepSite(QString::fromUtf8("münchen.de"))));
  EXPECT(!matchesKeepSite(QUrl("https://a.example/"), QString()));

  TabArchiveRules rules;
  rules.keepSites = {"other.example", "news.example/story"};
  EXPECT_REASONS(reasonsAfter([](auto &) {}, rules), KeepOpenReason::KeepSite);
}

// ---- The facts of a window -------------------------------------------------

struct Browser {
  qint64 awake = 0;
  QDateTime now = QDateTime(QDate(2026, 12, 1), QTime(12, 0), QTimeZone::utc());
  QTemporaryDir directory;
  BrowserProfileService profile{directory.path(), nullptr};
  TabManager tabs{nullptr, {[this] { return awake; }, [this] { return awake; }, [this] { return now; }}};
  SessionStore sessions{directory.path()};
  BrowserServices services;
  std::unique_ptr<BrowserWindow> window;

  Browser() {
    services.profileService = &profile;
    services.tabManager = &tabs;
    services.sessionStore = &sessions;
    open();
  }
  void open() {
    window = std::make_unique<BrowserWindow>(services);
    window->resize(1000, 700);
    window->show();
    settle();
  }
  static void settle() {
    for (int i = 0; i < 8; ++i) QApplication::processEvents();
  }
  void pass(qint64 ms) {
    awake += ms;
    now = now.addMSecs(ms);
  }
  uint64_t add(const char *url) {
    const uint64_t id = window->tabInfo(window->addNewTab(QUrl(url))).id;
    settle();
    return id;
  }
  int at(uint64_t id) const { return window->findIndexByTabId(id); }
  QUuid uuid(uint64_t id) const { return window->tabInfo(at(id)).uuid; }
  RecordingView *view(uint64_t id) const { return static_cast<RecordingView *>(window->tabInfo(at(id)).engineView.data()); }
  // The answer once the page was asked for typed input.
  KeepOpenReasons reasons(uint64_t id, const TabArchiveRules &rules = {}) const {
    tabs.performanceManager()->checkUnsavedInput(uuid(id));
    settle();
    return window->reasonsToKeepTabOpen(at(id), rules);
  }
};

void windowStatesKeepTabs() {
  Browser b;
  const auto a = b.add("https://a.example/"), c = b.add("https://c.example/"), shown = b.add("https://shown.example/");
  EXPECT_REASONS(b.reasons(a), KeepOpenReasons(KeepOpenReason::RecentlyUsed) | KeepOpenReason::NotSettled);
  b.pass(8 * kDay);
  EXPECT_REASONS(b.reasons(a), kNone);
  EXPECT(b.reasons(shown).testFlag(KeepOpenReason::OnScreen));
  EXPECT(b.reasons(shown).testFlag(KeepOpenReason::RecentlyUsed));
  EXPECT_REASONS(b.window->reasonsToKeepTabOpen(-1, {}), KeepOpenReason::NotReopenable);

  b.window->toggleTabPin(b.at(a));
  EXPECT_REASONS(b.reasons(a), KeepOpenReason::Pinned);
  b.window->toggleTabPin(b.at(a));
  EXPECT_REASONS(b.reasons(a), kNone);
  b.window->createGroupFromExistingTab(a);
  EXPECT_REASONS(b.reasons(a), KeepOpenReason::InFolder);
  b.window->removeTabFromGroup(a);
  EXPECT_REASONS(b.reasons(a), kNone);

  auto *perf = b.tabs.performanceManager();
  perf->setSiteAllowlist({"c.example"});
  EXPECT_REASONS(b.reasons(c), KeepOpenReason::NeverSleepSite);
  perf->setSiteAllowlist({});
  TabArchiveRules rules;
  rules.keepSites = {"c.example"};
  EXPECT_REASONS(b.reasons(c, rules), KeepOpenReason::KeepSite);
  b.window->setTabActiveMediaForTesting(b.at(c), false, true);
  EXPECT_REASONS(b.reasons(c), KeepOpenReason::Capture);

  const auto settings = b.window->tabInfo(b.window->addNewTab(QUrl("dalinira://settings/"))).id;
  b.window->switchTab(b.at(shown));
  b.pass(8 * kDay);
  EXPECT(b.reasons(settings).testFlag(KeepOpenReason::NotReopenable));
}

void pageStatesKeepTabs() {
  Browser b;
  const auto a = b.add("https://a.example/");
  b.add("https://shown.example/");
  b.pass(8 * kDay);
  auto *page = b.view(a);
  auto *perf = b.tabs.performanceManager();
  REQUIRE(page);
  EXPECT_REASONS(b.reasons(a), kNone);
  page->mediaInUse = true;
  EXPECT_REASONS(b.reasons(a), KeepOpenReason::Media);
  // Silent and paused video matter to the archive only, never to sleep.
  EXPECT(!(perf->protectedReasons(b.uuid(a)) & (ProtectedReason::MediaPlayback | ProtectedReason::RecentlyAudible)));
  page->mediaInUse = false;
  page->leaveWarning = true;
  EXPECT_REASONS(b.reasons(a), KeepOpenReason::LeaveWarning);
  page->leaveWarning = false;
  page->loading = true;
  EXPECT_REASONS(b.reasons(a), KeepOpenReason::Loading);
  page->loading = false;
  page->setOpenDialog(true);
  EXPECT_REASONS(b.reasons(a), KeepOpenReason::Dialog);
  EXPECT(!perf->canSleepNow(b.uuid(a)));
  page->setOpenDialog(false);
  EXPECT_REASONS(b.reasons(a), kNone);

  // Typed input: the page is asked again for each document.
  page->load(QUrl("https://a.example/form"));
  Browser::settle();
  EXPECT_REASONS(b.window->reasonsToKeepTabOpen(b.at(a), {}), KeepOpenReason::UnsavedInput);
  page->unsavedInput = true;
  EXPECT_REASONS(b.reasons(a), KeepOpenReason::UnsavedInput);
  page->load(QUrl("https://a.example/?token=abc"));
  page->unsavedInput = false;
  Browser::settle();
  EXPECT_REASONS(b.reasons(a), KeepOpenReason::NotReopenable);
}

void downloadsKeepTheirTab() {
  Browser b;
  const auto a = b.add("https://a.example/"), c = b.add("https://c.example/");
  b.add("https://shown.example/");
  b.pass(8 * kDay);
  GeneralDownloadRequest request;
  QTcpServer silent;  // takes the connection and never answers
  REQUIRE(silent.listen(QHostAddress::LocalHost));
  request.url = QUrl(QStringLiteral("http://127.0.0.1:%1/file.bin").arg(silent.serverPort()));
  request.suggestedFileName = "file.bin";
  request.targetDirectory = b.directory.path();
  request.sourceView = b.view(a);
  auto *downloads = b.profile.downloadManager();
  const QUuid job = downloads->enqueue(request);
  REQUIRE(!job.isNull());
  b.settle();
  EXPECT(b.window->reasonsToKeepTabOpen(b.at(a), {}).testFlag(KeepOpenReason::Download));
  EXPECT(!b.window->reasonsToKeepTabOpen(b.at(c), {}).testFlag(KeepOpenReason::Download));
  downloads->cancel(job);
  EXPECT_REASONS(b.reasons(a), kNone);
}

void splitViewKeepsTabs() {
  Browser b;
  const auto a = b.add("https://a.example/"), c = b.add("https://c.example/"), shown = b.add("https://shown.example/");
  dalinira::tiling::TileGroup group;
  group.id = QUuid::createUuid();
  group.tabIds = {a, c};
  group.activeTabId = a;
  auto *tiles = b.window->tileController();
  REQUIRE(tiles && tiles->restoreGroup(group));
  b.pass(8 * kDay);
  EXPECT_REASONS(b.reasons(c), KeepOpenReason::Tiled);
  // Both were on screen together until now: they start again as just used.
  tiles->untile(group.id);
  Browser::settle();
  b.window->switchTab(b.at(shown));
  EXPECT_REASONS(b.reasons(c), KeepOpenReason::RecentlyUsed);
  EXPECT_REASONS(b.reasons(a), KeepOpenReason::RecentlyUsed);
}

void usageSurvivesARestart() {
  Browser b;
  b.add("https://old.example/");
  b.add("https://shown.example/");
  b.pass(5 * kDay);
  b.window->saveSessionNow();
  auto saved = b.sessions.load();
  b.window.reset();
  Browser::settle();
  b.pass(30 * kDay);
  b.open();
  b.window->restoreSession(saved);
  Browser::settle();
  int old = -1, shown = -1;
  for (int i = 0; i < b.window->tabCount(); ++i) {
    const auto info = b.window->tabInfo(i);
    const QUrl url = info.deferredUrl.isValid() ? info.deferredUrl : info.url;
    if (url.host() == "old.example") old = i;
    if (url.host() == "shown.example") shown = i;
  }
  REQUIRE(old >= 0 && shown >= 0);
  // Five days before, one for the time it was closed. Its page was never
  // loaded, so it holds no typed input.
  EXPECT(b.tabs.unusedMs(b.window->tabInfo(old).uuid) == 6 * kDay);
  EXPECT(b.tabs.unusedMs(b.window->tabInfo(shown).uuid) == 0);
  TabArchiveRules rules;
  rules.unusedAfterMs = 6 * kDay;
  EXPECT_REASONS(b.window->reasonsToKeepTabOpen(old, rules), kNone);
}

void privateWindowsAreLeftOut() {
  Browser b;
  QTemporaryDir directory;
  BrowserProfileService profile(directory.path(), nullptr, nullptr, true);
  BrowserServices services = b.services;
  services.profileService = &profile;
  BrowserWindow window(services);
  REQUIRE(window.isIncognito());
  const int index = window.addNewTab(QUrl("https://secret.example/"));
  window.addNewTab(QUrl("https://secret-too.example/"));
  Browser::settle();
  b.pass(8 * kDay);
  EXPECT(window.reasonsToKeepTabOpen(index, {}).testFlag(KeepOpenReason::PrivateWindow));
}

}  // namespace

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  dalinira::test::ScopedRecordingBackend backend;
  QSettings().setValue(QStringLiteral("browser/layout"), QStringLiteral("classic"));
  everyProtectionKeepsTheTab();
  sleepProtectionsCountToo();
  unusedTimeDecides();
  keepListTakesDomainsAndAddresses();
  windowStatesKeepTabs();
  pageStatesKeepTabs();
  downloadsKeepTheirTab();
  splitViewKeepsTabs();
  usageSurvivesARestart();
  privateWindowsAreLeftOut();
  std::cout << failures << " failed checks" << std::endl;
  return failures == 0 ? 0 : 1;
}
