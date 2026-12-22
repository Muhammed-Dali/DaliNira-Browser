// The tab archive's file: a tab may be closed only after its entry is on disk,
// and a damaged, newer or unwritable file never loses or replaces anything.
// Failures are counted (no abort), so one run reports every broken contract.
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <iostream>

#include "session/tab_archive_store.h"

using dalinira::session::ArchiveBatch;
using dalinira::session::ArchivedTab;
using dalinira::session::TabArchiveStore;
using State = TabArchiveStore::State;

static int failures = 0;
static const char *currentTest = "";
#define EXPECT(c) \
  do { if (!(c)) { ++failures; std::cerr << "FAIL " << currentTest << " line " << __LINE__ << ": " << #c << '\n'; } } while (false)
// For conditions the rest of the test depends on.
#define REQUIRE(c) \
  do { if (!(c)) { ++failures; std::cerr << "FAIL " << currentTest << " line " << __LINE__ << ": " << #c << '\n'; return; } } while (false)

static const QDateTime kMonday = QDateTime::fromString(QStringLiteral("2026-12-14T10:00:00.250Z"), Qt::ISODateWithMs);
static const QDateTime kFriday = kMonday.addDays(4);

static ArchivedTab tab(const char *url, const QString &title = QStringLiteral("Title"), int container = 0) {
  ArchivedTab t;
  t.id = QUuid::createUuid();
  t.url = QUrl(QString::fromUtf8(url));
  t.title = title;
  t.lastUsedAt = kMonday.addDays(-7);
  t.containerId = container;
  return t;
}

static QByteArray readFile(const QString &path) {
  QFile file(path);
  return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

static void writeFile(const QString &path, const QByteArray &data) {
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile file(path);
  EXPECT(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  EXPECT(file.write(data) == data.size());
}

static QStringList archiveFiles(const TabArchiveStore &store) {
  return QFileInfo(store.filePath()).absoluteDir().entryList(QDir::Files | QDir::Hidden, QDir::Name);
}

static void emptyProfileWritesNothing(const QString &dir) {
  TabArchiveStore store(dir);
  EXPECT(store.state() == State::Ready);
  EXPECT(store.batches().isEmpty());
  EXPECT(store.tabCount() == 0);
  EXPECT(store.damagedFilePath().isEmpty());
  // Deleting what is not there (a container without archived tabs) succeeds.
  EXPECT(store.removeContainer(2) && store.removeTabs({QUuid::createUuid()}) && store.removeSince(kMonday));
  EXPECT(store.clear());
  EXPECT(!QFileInfo::exists(dir + QStringLiteral("/archive")));
}

static void batchSurvivesRestart(const QString &dir) {
  ArchivedTab work = tab("https://work.example/a?q=1#part", QStringLiteral("İş notları"), 3);
  work.workspaceId = QUuid::createUuid();
  ArchivedTab plain = tab("http://plain.example/");
  plain.lastUsedAt = {};
  TabArchiveStore store(dir);
  const auto added = store.addBatch({work, plain}, kMonday);
  REQUIRE(added.has_value());
  EXPECT(added->archivedAt == kMonday);
  EXPECT(!added->id.isNull());
  EXPECT(added->tabs == QVector<ArchivedTab>({work, plain}));

  const TabArchiveStore reloaded(dir);
  EXPECT(reloaded.state() == State::Ready);
  REQUIRE(reloaded.batches().size() == 1);
  EXPECT(reloaded.batches().first() == *added);
  EXPECT(reloaded.tabCount() == 2);
}

static void fileIsPrivateAndLeavesNoTemporaries(const QString &dir) {
  TabArchiveStore store(dir);
  REQUIRE(store.addBatch({tab("https://a.example/")}, kMonday).has_value());
  const auto others = QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup |
                      QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther;
  EXPECT(!(QFileInfo(store.filePath()).permissions() & others));
  EXPECT(!(QFileInfo(QFileInfo(store.filePath()).absolutePath()).permissions() & others));
  EXPECT(archiveFiles(store) == QStringList{QStringLiteral("tabs.archive.json")});
}

static void newestBatchComesFirst(const QString &dir) {
  TabArchiveStore store(dir);
  REQUIRE(store.addBatch({tab("https://friday.example/")}, kFriday).has_value());
  REQUIRE(store.addBatch({tab("https://monday.example/")}, kMonday).has_value());
  EXPECT(store.batches().at(0).archivedAt == kFriday);
  EXPECT(TabArchiveStore(dir).batches().at(0).archivedAt == kFriday);
}

static void onlyWebPagesAreStored(const QString &dir) {
  TabArchiveStore store(dir);
  const ArchivedTab good = tab("https://ok.example/");
  ArchivedTab noId = tab("https://noid.example/");
  noId.id = {};
  const auto added = store.addBatch({tab("dalinira://settings/"), tab("about:blank"), tab("file:///etc/passwd"),
                                     tab(""), noId, good}, kMonday);
  REQUIRE(added.has_value());
  EXPECT(added->tabs == QVector<ArchivedTab>{good});
  EXPECT(!store.addBatch({tab("dalinira://newtab/")}, kMonday).has_value());
  EXPECT(!store.addBatch({}, kMonday).has_value());
  EXPECT(!store.addBatch({tab("https://nodate.example/")}, {}).has_value());
  EXPECT(store.batches().size() == 1);
}

// An address that may only be kept without its secret parts would not reopen
// the same page: such a tab is not archived at all and stays open.
static void addressesThatWouldNotReopenAreRefused(const QString &dir) {
  TabArchiveStore store(dir);
  const ArchivedTab whole = tab("https://a.example/?page=2&q=a%20b#top");
  const QVector<ArchivedTab> cut{tab("https://user:hunter2@a.example/"), tab("https://a.example/?token=s3cr3t&page=2"),
                                 tab("https://a.example/#access_token=s3cr3t")};
  for (const ArchivedTab &t : cut) {
    EXPECT(!TabArchiveStore::canStore(t.url));
    EXPECT(!store.addBatch({t}, kMonday).has_value());
  }
  EXPECT(TabArchiveStore::canStore(whole.url));
  EXPECT(!TabArchiveStore::canStore(QUrl(QStringLiteral("dalinira://settings/"))));
  const auto added = store.addBatch(cut + QVector<ArchivedTab>{whole}, kMonday);
  REQUIRE(added.has_value());
  EXPECT(added->tabs == QVector<ArchivedTab>{whole});
  const QByteArray data = readFile(store.filePath());
  EXPECT(!data.contains("s3cr3t") && !data.contains("hunter2"));
}

// A damaged copy may hold any address, so a deletion takes the copies along.
static void deletionsTakeDamagedCopiesAlong(const QString &dir) {
  const QString path = TabArchiveStore(dir).filePath();
  const auto damage = [&path] { writeFile(path, "https://trace.example/ broken"); };
  damage();
  TabArchiveStore byContainer(dir);
  EXPECT(archiveFiles(byContainer).size() == 2);
  EXPECT(byContainer.removeContainer(2));  // no archived tab of its own
  EXPECT(archiveFiles(byContainer) == QStringList{QStringLiteral("tabs.archive.json")});
  EXPECT(byContainer.damagedFilePath().isEmpty());

  damage();
  TabArchiveStore byDate(dir);
  REQUIRE(byDate.addBatch({tab("https://old.example/")}, kMonday));
  EXPECT(byDate.removeSince(kFriday));
  EXPECT(archiveFiles(byDate) == QStringList{QStringLiteral("tabs.archive.json")});
  EXPECT(TabArchiveStore(dir).tabCount() == 1);

  // Deleting single tabs or a batch is no request to forget the rest.
  damage();
  TabArchiveStore byTab(dir);
  const auto added = byTab.addBatch({tab("https://a.example/"), tab("https://b.example/")}, kMonday);
  REQUIRE(added.has_value());
  EXPECT(byTab.removeTabs({added->tabs.first().id}) && byTab.removeBatch(added->id));
  EXPECT(archiveFiles(byTab).size() == 2);
}

static void failedWriteStoresNothing(const QString &dir) {
  TabArchiveStore store(dir);
  REQUIRE(store.addBatch({tab("https://first.example/")}, kMonday).has_value());
  const QByteArray before = readFile(store.filePath());
  const QString folder = QFileInfo(store.filePath()).absolutePath();
  REQUIRE(QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
  QString error;
  EXPECT(!store.addBatch({tab("https://second.example/")}, kFriday, &error).has_value());
  EXPECT(!error.isEmpty());
  EXPECT(store.tabCount() == 1);
  EXPECT(!store.removeTabs({store.batches().value(0).tabs.value(0).id}));
  EXPECT(store.tabCount() == 1);
  EXPECT(readFile(store.filePath()) == before);
  QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
  EXPECT(store.addBatch({tab("https://second.example/")}, kFriday).has_value());
}

static void damagedFileIsKept(const QString &dir) {
  const QString path = TabArchiveStore(dir).filePath();
  for (const QByteArray &damaged : {QByteArray("{\"version\":1,\"batches\":[{"), QByteArray(), QByteArray("[]"),
                                   QByteArray("{\"version\":1}"), QByteArray("{\"batches\":[]}")}) {
    writeFile(path, damaged);
    TabArchiveStore store(dir);
    EXPECT(store.state() == State::Ready);
    EXPECT(store.batches().isEmpty());
    EXPECT(!store.damagedFilePath().isEmpty());
    EXPECT(QFileInfo::exists(store.damagedFilePath()) && readFile(store.damagedFilePath()) == damaged);
    EXPECT(store.addBatch({tab("https://new.example/")}, kMonday).has_value());
    EXPECT(readFile(store.damagedFilePath()) == damaged);
    // Reported once: the next start finds a sound archive.
    EXPECT(TabArchiveStore(dir).damagedFilePath().isEmpty());
  }
  // Each damaged file has its own copy, none replaced another.
  EXPECT(archiveFiles(TabArchiveStore(dir)).size() == 6);
}

static void damagedEntriesDoNotHideSoundOnes(const QString &dir) {
  TabArchiveStore store(dir);
  const auto added = store.addBatch({tab("https://good.example/"), tab("https://bad.example/")}, kMonday);
  REQUIRE(added.has_value());
  QJsonObject root = QJsonDocument::fromJson(readFile(store.filePath())).object();
  QJsonArray batches = root.value(QStringLiteral("batches")).toArray();
  QJsonObject batch = batches.at(0).toObject();
  QJsonArray tabs = batch.value(QStringLiteral("tabs")).toArray();
  QJsonObject bad = tabs.at(1).toObject();
  bad.insert(QStringLiteral("url"), QStringLiteral("javascript:alert(1)"));
  tabs.replace(1, bad);
  batch.insert(QStringLiteral("tabs"), tabs);
  batches.replace(0, batch);
  batches.append(QStringLiteral("not a batch"));
  root.insert(QStringLiteral("batches"), batches);
  const QByteArray damaged = QJsonDocument(root).toJson();
  writeFile(store.filePath(), damaged);

  const TabArchiveStore reloaded(dir);
  EXPECT(reloaded.state() == State::Ready);
  REQUIRE(reloaded.tabCount() == 1);
  EXPECT(reloaded.batches().first().tabs.first() == added->tabs.first());
  EXPECT(!reloaded.damagedFilePath().isEmpty() && readFile(reloaded.damagedFilePath()) == damaged);
  const TabArchiveStore again(dir);
  EXPECT(again.damagedFilePath().isEmpty());
  EXPECT(again.tabCount() == 1);
}

static void damagedFileThatCannotBeKeptIsNotReplaced(const QString &dir) {
  const QString path = TabArchiveStore(dir).filePath();
  writeFile(path, "broken");
  const QString folder = QFileInfo(path).absolutePath();
  REQUIRE(QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
  TabArchiveStore store(dir);
  EXPECT(store.state() == State::Unavailable);
  QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
  EXPECT(!store.addBatch({tab("https://a.example/")}, kMonday).has_value());
  EXPECT(readFile(path) == "broken");
}

static void newerVersionIsUntouched(const QString &dir) {
  const QByteArray newer = "{\"version\":2,\"batches\":{\"other\":\"shape\"}}";
  const QString path = TabArchiveStore(dir).filePath();
  writeFile(path, newer);
  TabArchiveStore store(dir);
  EXPECT(store.state() == State::NewerVersion);
  EXPECT(store.damagedFilePath().isEmpty());
  EXPECT(!store.addBatch({tab("https://a.example/")}, kMonday).has_value());
  EXPECT(!store.removeSince(kMonday));
  EXPECT(readFile(path) == newer);
}

static void unreadableOrForeignPathIsUnavailable(const QString &dir) {
  const QString path = TabArchiveStore(dir).filePath();
  const QString outside = dir + QStringLiteral("/outside.json");
  writeFile(outside, "{\"version\":1,\"batches\":[]}");
  QDir().mkpath(QFileInfo(path).absolutePath());
  REQUIRE(QFile::link(outside, path));
  TabArchiveStore linked(dir);
  EXPECT(linked.state() == State::Unavailable);
  EXPECT(!linked.addBatch({tab("https://a.example/")}, kMonday).has_value());
  EXPECT(readFile(outside) == "{\"version\":1,\"batches\":[]}");
  QFile::remove(path);

  QDir().mkpath(path);
  EXPECT(TabArchiveStore(dir).state() == State::Unavailable);
  QDir().rmdir(path);

  writeFile(path, "{\"version\":1,\"batches\":[]}");
  REQUIRE(QFile::setPermissions(path, QFileDevice::Permissions{}));
  EXPECT(TabArchiveStore(dir).state() == State::Unavailable);
  EXPECT(QFileInfo::exists(path));
}

static void removesTabsAndBatches(const QString &dir) {
  TabArchiveStore store(dir);
  const ArchivedTab a = tab("https://a.example/"), b = tab("https://b.example/"), c = tab("https://c.example/");
  const auto first = store.addBatch({a, b}, kMonday);
  const auto second = store.addBatch({c}, kFriday);
  REQUIRE(first && second);
  EXPECT(store.removeTabs({a.id, QUuid::createUuid()}));
  EXPECT(TabArchiveStore(dir).tabCount() == 2);
  EXPECT(store.removeTabs({c.id}));  // its batch goes with its last tab
  EXPECT(store.batches().size() == 1 && store.batches().first().id == first->id);
  EXPECT(store.removeBatch(first->id));
  EXPECT(store.batches().isEmpty());
  EXPECT(TabArchiveStore(dir).batches().isEmpty());
  EXPECT(store.removeBatch(QUuid::createUuid()));
}

static void removesDeletedContainersTabs(const QString &dir) {
  TabArchiveStore store(dir);
  REQUIRE(store.addBatch({tab("https://a.example/", QStringLiteral("A"), 2), tab("https://b.example/")}, kMonday));
  REQUIRE(store.addBatch({tab("https://c.example/", QStringLiteral("C"), 2)}, kFriday));
  EXPECT(store.tabCountInContainer(2) == 2);
  EXPECT(store.removeContainer(0));  // "no container" is not a container
  EXPECT(store.tabCount() == 3);
  EXPECT(store.removeContainer(2));
  EXPECT(store.tabCountInContainer(2) == 0);
  const TabArchiveStore reloaded(dir);
  EXPECT(reloaded.tabCount() == 1 && reloaded.batches().size() == 1);
}

static void clearsByTimeRange(const QString &dir) {
  TabArchiveStore store(dir);
  REQUIRE(store.addBatch({tab("https://old.example/")}, kMonday));
  REQUIRE(store.addBatch({tab("https://new.example/")}, kFriday));
  EXPECT(!store.removeSince({}));  // no date never means "everything"
  EXPECT(store.removeSince(kFriday));
  const TabArchiveStore reloaded(dir);
  EXPECT(reloaded.batches().size() == 1 && reloaded.batches().first().archivedAt == kMonday);
}

static void clearLeavesNoTrace(const QString &dir) {
  const QString path = TabArchiveStore(dir).filePath();
  writeFile(path, "https://trace.example/ broken");
  TabArchiveStore store(dir);
  REQUIRE(store.addBatch({tab("https://a.example/")}, kMonday));
  EXPECT(archiveFiles(store).size() == 2);
  EXPECT(store.clear());
  EXPECT(store.batches().isEmpty());
  EXPECT(store.damagedFilePath().isEmpty());
  EXPECT(archiveFiles(store).isEmpty());

  // Also what this version cannot read: the user asked for it.
  writeFile(path, "{\"version\":99}");
  TabArchiveStore newer(dir);
  EXPECT(newer.clear());
  EXPECT(newer.state() == State::Ready);
  EXPECT(archiveFiles(newer).isEmpty());
  EXPECT(newer.addBatch({tab("https://a.example/")}, kMonday).has_value());
}

static void searchesNameAddressAndDate(const QString &dir) {
  TabArchiveStore store(dir);
  REQUIRE(store.addBatch({tab("https://news.example/economy", QStringLiteral("İstanbul Haberleri")),
                          tab("https://shop.example/", QStringLiteral("Kitap"))}, kMonday));
  REQUIRE(store.addBatch({tab("https://xn--mnchen-3ya.example/a%20b", QStringLiteral("Stadt IŞIK"))}, kFriday));
  const auto titles = [&store](const QString &query, const QDateTime &from = {}, const QDateTime &to = {}) {
    QStringList found;
    for (const ArchiveBatch &batch : store.search(query, from, to))
      for (const ArchivedTab &t : batch.tabs) found.append(t.title);
    return found;
  };
  EXPECT(titles({}).size() == 3);
  EXPECT(titles(QStringLiteral("  ")).size() == 3);
  EXPECT(titles(QStringLiteral("istanbul")) == QStringList{QStringLiteral("İstanbul Haberleri")});
  EXPECT(titles(QStringLiteral("ISTANBUL")) == QStringList{QStringLiteral("İstanbul Haberleri")});
  EXPECT(titles(QStringLiteral("ışık")) == QStringList{QStringLiteral("Stadt IŞIK")});
  EXPECT(titles(QStringLiteral("SHOP.example")) == QStringList{QStringLiteral("Kitap")});
  EXPECT(titles(QStringLiteral("münchen")) == QStringList{QStringLiteral("Stadt IŞIK")});
  EXPECT(titles(QStringLiteral("economy haberleri")) == QStringList{QStringLiteral("İstanbul Haberleri")});
  EXPECT(titles(QStringLiteral("economy kitap")).isEmpty());
  EXPECT(titles({}, kFriday) == QStringList{QStringLiteral("Stadt IŞIK")});
  EXPECT(titles({}, {}, kFriday).size() == 2);
  EXPECT(titles(QStringLiteral("kitap"), kFriday).isEmpty());
}

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  const struct { const char *name; void (*run)(const QString &); } tests[] = {
#define T(f) {#f, f}
      T(emptyProfileWritesNothing), T(batchSurvivesRestart), T(fileIsPrivateAndLeavesNoTemporaries),
      T(newestBatchComesFirst), T(onlyWebPagesAreStored), T(addressesThatWouldNotReopenAreRefused),
      T(deletionsTakeDamagedCopiesAlong),
      T(failedWriteStoresNothing), T(damagedFileIsKept), T(damagedEntriesDoNotHideSoundOnes),
      T(damagedFileThatCannotBeKeptIsNotReplaced), T(newerVersionIsUntouched),
      T(unreadableOrForeignPathIsUnavailable), T(removesTabsAndBatches), T(removesDeletedContainersTabs),
      T(clearsByTimeRange), T(clearLeavesNoTrace), T(searchesNameAddressAndDate),
#undef T
  };
  for (const auto &test : tests) {
    QTemporaryDir dir;
    if (!dir.isValid()) { std::cerr << "no temporary directory\n"; return 1; }
    currentTest = test.name;
    const int before = failures;
    test.run(dir.path());
    std::cout << (failures == before ? "PASS " : "FAILED ") << test.name << '\n';
  }
  std::cout << failures << " failed checks\n";
  return failures == 0 ? 0 : 1;
}
