// A tab's container (containers step 1) survives the session file; old files
// and malformed values load as container 0 (no container).
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <cstdlib>
#include <iostream>
#include "session/session_store.h"

#define CHECK(c) do { if (!(c)) { std::cerr << "Failed at " << __LINE__ << ": " << #c << '\n'; std::_Exit(1); } } while (false)

static QJsonArray readTabs(const QString &path) {
  QFile file(path);
  CHECK(file.open(QIODevice::ReadOnly));
  const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
  return doc.isArray() ? doc.array() : doc.object().value(QStringLiteral("tabs")).toArray();
}

static void writeTabs(const QString &path, const QJsonArray &tabs) {
  QFile file(path);
  CHECK(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  file.write(QJsonDocument(QJsonObject{{"version", 1}, {"tabs", tabs}}).toJson());
}

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  QTemporaryDir dir;
  CHECK(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("tabs.session.json"));
  SessionStore store(path);

  SavedTab work;
  work.url = QUrl(QStringLiteral("https://work.example/"));
  work.containerId = 2;
  SavedTab plain;
  plain.url = QUrl(QStringLiteral("https://plain.example/"));
  CHECK(store.saveSavedTabs({work, plain}));

  const QJsonArray saved = readTabs(path);
  CHECK(saved.size() == 2);
  CHECK(saved[0].toObject().value(QStringLiteral("containerId")).toInt() == 2);
  CHECK(!saved[1].toObject().contains(QStringLiteral("containerId")));  // written only when > 0

  auto loaded = store.load();
  CHECK(loaded.size() == 2 && loaded[0].containerId == 2 && loaded[1].containerId == 0);

  // An old file without the key, and values that are not a container id.
  QJsonArray legacy;
  legacy.append(QJsonObject{{"url", "https://old.example/"}, {"title", "Old"}});
  const QList<QJsonValue> invalid{QStringLiteral("2"), -1, 1.5, 70000, true};
  for (qsizetype i = 0; i < invalid.size(); ++i)
    legacy.append(QJsonObject{{"url", QStringLiteral("https://bad%1.example/").arg(i)}, {"title", "Bad"},
                              {"containerId", invalid.at(i)}});
  legacy.append(QJsonObject{{"url", "https://max.example/"}, {"title", "Max"}, {"containerId", 65535}});
  writeTabs(path, legacy);
  loaded = store.load();
  CHECK(loaded.size() == 7);
  for (int i = 0; i < 6; ++i) CHECK(loaded[i].containerId == 0);
  CHECK(loaded[6].containerId == 65535);

  std::cout << "PASS session container id round-trip; legacy and invalid values load as 0" << std::endl;

  // Tab tiling: a saved group (3 tabs, grid, ratios {0.4, 0.6}, slot 1 active) round-trips.
  {
    const QUuid group = QUuid::createUuid();
    QVector<SavedTab> tiled(4);
    for (int i = 0; i < 3; ++i) {
      tiled[i].url = QUrl(QStringLiteral("https://tile%1.example/").arg(i));
      tiled[i].tileGroupId = group;
      tiled[i].tileSlot = i;
      tiled[i].tileLayout = QStringLiteral("grid");
      tiled[i].tileRatios = {0.4, 0.6};
      tiled[i].tileActive = i == 1;
    }
    tiled[3].url = QUrl(QStringLiteral("https://alone.example/"));
    CHECK(store.saveSavedTabs(tiled));
    const QJsonArray raw = readTabs(path);
    CHECK(raw.size() == 4 && !raw[3].toObject().contains(QStringLiteral("tileGroupId")));  // only when tiled
    const auto back = store.load();
    CHECK(back.size() == 4);
    for (int i = 0; i < 3; ++i) {
      CHECK(back[i].tileGroupId == group && back[i].tileSlot == i && back[i].tileLayout == QStringLiteral("grid"));
      CHECK(back[i].tileRatios == QVector<double>({0.4, 0.6}) && back[i].tileActive == (i == 1));
    }
    CHECK(back[3].tileGroupId.isNull() && back[3].tileSlot == -1 && !back[3].tileActive);

    // Old files and bad values: not tiled.
    QJsonArray bad;
    bad.append(QJsonObject{{"url", "https://old-tile.example/"}});
    bad.append(QJsonObject{{"url", "https://bad-slot.example/"}, {"tileGroupId", group.toString()}, {"tileSlot", 7}});
    bad.append(QJsonObject{{"url", "https://bad-id.example/"}, {"tileGroupId", "nope"}, {"tileSlot", 0}});
    bad.append(QJsonObject{{"url", "https://bad-layout.example/"}, {"tileGroupId", group.toString()}, {"tileSlot", 1},
                           {"tileLayout", "spiral"}, {"tileRatios", QJsonArray{"x"}}});
    writeTabs(path, bad);
    const auto old = store.load();
    CHECK(old.size() == 4);
    for (int i = 0; i < 3; ++i) CHECK(old[i].tileGroupId.isNull() && old[i].tileSlot == -1);
    // A known group and slot with a bad layout/ratios keeps the slot; the layout falls back.
    CHECK(old[3].tileGroupId == group && old[3].tileSlot == 1 && old[3].tileLayout == QStringLiteral("columns") &&
          old[3].tileRatios.isEmpty());
  }
  std::cout << "PASS session tile group round-trip; old and invalid values load untiled" << std::endl;
  return 0;
}
