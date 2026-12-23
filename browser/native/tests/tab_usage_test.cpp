// How long a tab has not been used (for the tab archive): the clock rules, the
// tab manager's marks and the session file. Uses temporary files only.
#include <QApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QWidget>

#include <iostream>

#include "desktop_tabs/tab_manager.h"
#include "desktop_tabs/tab_usage_tracker.h"
#include "session/session_store.h"

using dalinira::SavedTabUsage;
using dalinira::TabUsageTracker;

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
constexpr qint64 kHour = 60 * kMinute;
constexpr qint64 kDay = 24 * kHour;

struct FakeTime {
  qint64 awake = 5000;
  qint64 boot = 9000;
  QDateTime now = QDateTime(QDate(2026, 12, 1), QTime(12, 0), QTimeZone::utc());
  TabUsageTracker::Clock clock() {
    return {[this] { return awake; }, [this] { return boot; }, [this] { return now; }};
  }
  void pass(qint64 ms) {
    awake += ms;
    sleep(ms);
  }
  void sleep(qint64 ms) {
    boot += ms;
    now = now.addMSecs(ms);
  }
};

void agesWhileAwake() {
  FakeTime time;
  TabUsageTracker usage(time.clock());
  const QUuid tab = QUuid::createUuid();
  EXPECT(usage.unusedMs(tab) == 0);
  usage.markUsed(tab);
  time.pass(3 * kDay);
  EXPECT(usage.unusedMs(tab) == 3 * kDay);
  EXPECT(usage.toSave(tab).lastUsedAt == time.now.addDays(-3));
  usage.markUsed(tab);
  EXPECT(usage.unusedMs(tab) == 0);
  time.pass(kHour);
  usage.remove(tab);
  EXPECT(usage.unusedMs(tab) == 0);
}

void suspendCountsAtMostADay() {
  FakeTime time;
  TabUsageTracker usage(time.clock());
  const QUuid tab = QUuid::createUuid();
  usage.markUsed(tab);
  time.pass(kHour);
  time.sleep(8 * kHour);
  EXPECT(usage.unusedMs(tab) == 9 * kHour);
  time.sleep(20 * kDay);
  EXPECT(usage.unusedMs(tab) == 9 * kHour + kDay);
}

void clockChangesAgeNothing() {
  FakeTime time;
  TabUsageTracker usage(time.clock());
  const QUuid tab = QUuid::createUuid();
  usage.markUsed(tab);
  time.now = time.now.addYears(1);
  EXPECT(usage.unusedMs(tab) == 0);
  time.now = time.now.addYears(-3);
  time.pass(kMinute);
  EXPECT(usage.unusedMs(tab) == kMinute);
}

void closedTimeCountsAtMostADay() {
  FakeTime time;
  TabUsageTracker usage(time.clock());
  const QUuid tab = QUuid::createUuid();
  const auto restored = [&](qint64 unused, const QDateTime &savedAt) {
    usage.restore(tab, {unused, savedAt.addMSecs(-unused), savedAt});
    return usage.unusedMs(tab);
  };
  EXPECT(restored(2 * kDay, time.now.addSecs(-3600)) == 2 * kDay + kHour);
  EXPECT(restored(2 * kDay, time.now.addDays(-30)) == 3 * kDay);
  EXPECT(restored(2 * kDay, time.now.addDays(5)) == 2 * kDay);  // the clock went back
  EXPECT(restored(2 * kDay, QDateTime()) == 2 * kDay);
  EXPECT(restored(-5, time.now) == 0);
  // The date shown stays the real one, and time goes on from there.
  const QDateTime lastUsed = time.now.addDays(-32);
  usage.restore(tab, {2 * kDay, lastUsed, time.now.addDays(-30)});
  time.pass(kHour);
  EXPECT(usage.toSave(tab) == (SavedTabUsage{3 * kDay + kHour, lastUsed, time.now}));
}

void holdsAfterStartWakeAndClockChange() {
  FakeTime time;
  TabUsageTracker usage(time.clock());
  EXPECT(!usage.settled());
  time.pass(10 * kMinute);
  EXPECT(usage.settled());
  time.sleep(kHour);
  EXPECT(!usage.settled());
  time.pass(9 * kMinute);
  EXPECT(!usage.settled());
  time.pass(kMinute);
  EXPECT(usage.settled());
  for (const qint64 jump : {kDay, -kHour}) {
    time.now = time.now.addMSecs(jump);
    EXPECT(!usage.settled());
    time.pass(10 * kMinute);
    EXPECT(usage.settled());
  }
  time.now = time.now.addSecs(1);  // an ordinary network time correction
  EXPECT(usage.settled());
}

// The tab a window shows is in use until another one is shown there.
void tabManagerMarksUse() {
  FakeTime time;
  TabManager tabs(nullptr, time.clock());
  QObject window, other;
  QWidget firstPage, secondPage, thirdPage;
  const auto first = tabs.registerInternalTab(&firstPage, &window, "1", "one", {});
  const auto second = tabs.registerInternalTab(&secondPage, &window, "2", "two", {});
  const auto third = tabs.registerInternalTab(&thirdPage, &other, "3", "three", {});
  tabs.activate(first);
  time.pass(kDay);
  EXPECT(tabs.unusedMs(first) == 0);       // on screen all the time
  EXPECT(tabs.unusedMs(second) == kDay);   // never opened since it was made
  EXPECT(tabs.unusedMs(third) == kDay);
  tabs.activate(second);
  EXPECT(tabs.unusedMs(first) == 0 && tabs.unusedMs(second) == 0);
  time.pass(kHour);
  EXPECT(tabs.unusedMs(first) == kHour && tabs.unusedMs(second) == 0);
  // A tab moved into the window takes the place of the one shown there.
  tabs.transfer(third, &window, false);
  EXPECT(tabs.unusedMs(second) == 0 && tabs.unusedMs(third) == 0);
  time.pass(kHour);
  EXPECT(tabs.unusedMs(second) == kHour && tabs.unusedMs(third) == 0);
  // Listening counts as use, until it ends.
  tabs.updateRecentlyAudible(first, true);
  time.pass(kHour);
  tabs.updateRecentlyAudible(first, false);
  EXPECT(tabs.unusedMs(first) == 0);
}

QJsonObject savedEntry(const QString &path, int index) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return {};
  return QJsonDocument::fromJson(file.readAll()).object().value("tabs").toArray().at(index).toObject();
}

void sessionFileKeepsUse() {
  QTemporaryDir dir;
  const QString path = dir.filePath("tabs.session.json");
  SessionStore store(path);
  FakeTime time;
  TabManager tabs(nullptr, time.clock());
  QObject window;
  QWidget shownPage, oldPage;
  const auto shown = tabs.registerInternalTab(&shownPage, &window, "shown", "one", {});
  const auto old = tabs.registerInternalTab(&oldPage, &window, "old", "two", {});
  tabs.updateUrl(shown, QUrl("https://shown.example/"));
  tabs.updateUrl(old, QUrl("https://old.example/"));
  tabs.activate(shown);
  const QDateTime lastUsed = time.now;
  time.pass(4 * kDay);
  EXPECT(store.save(tabs, &window));
  EXPECT(!savedEntry(path, 0).contains("usage"));  // on screen: nothing to keep
  auto loaded = store.load();
  REQUIRE(loaded.size() == 2);
  EXPECT(!loaded[0].usage.has_value());
  REQUIRE(loaded[1].usage.has_value());
  EXPECT(*loaded[1].usage == (SavedTabUsage{4 * kDay, lastUsed, time.now}));
  // The other writer of the file keeps it as well.
  EXPECT(store.saveSavedTabs(loaded) && store.load().at(1).usage == loaded[1].usage);
}

void damagedUseIsJustUsed() {
  QTemporaryDir dir;
  const QString path = dir.filePath("tabs.session.json");
  const QString date = QStringLiteral("2026-12-01T12:00:00.000Z");
  QJsonArray entries{QJsonObject{{"url", "https://old-version.example/"}}};
  for (const QJsonValue &usage :
       {QJsonValue("x"), QJsonValue(QJsonObject{}), QJsonValue(QJsonObject{{"unusedMs", -1}, {"savedAt", date}}),
        QJsonValue(QJsonObject{{"unusedMs", 1e30}, {"savedAt", date}}),
        QJsonValue(QJsonObject{{"unusedMs", 5000}, {"savedAt", "yesterday"}})})
    entries.append(QJsonObject{{"url", "https://damaged.example/"}, {"usage", usage}});
  entries.append(QJsonObject{{"url", "https://user:pw@sound.example/"},  // rewritten on load
                             {"usage", QJsonObject{{"unusedMs", 5000}, {"savedAt", date}}}});
  QFile file(path);
  REQUIRE(file.open(QIODevice::WriteOnly));
  file.write(QJsonDocument(QJsonObject{{"version", 1}, {"tabs", entries}}).toJson());
  file.close();
  for (int round = 0; round < 2; ++round) {
    const auto loaded = SessionStore(path).load();
    REQUIRE(loaded.size() == 7);
    for (int i = 0; i < 6; ++i) EXPECT(!loaded[i].usage.has_value());
    EXPECT(loaded[6].usage && loaded[6].usage->unusedMs == 5000);
  }
}

}  // namespace

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  agesWhileAwake();
  suspendCountsAtMostADay();
  clockChangesAgeNothing();
  closedTimeCountsAtMostADay();
  holdsAfterStartWakeAndClockChange();
  tabManagerMarksUse();
  sessionFileKeepsUse();
  damagedUseIsJustUsed();
  std::cout << failures << " failed checks" << std::endl;
  return failures == 0 ? 0 : 1;
}
