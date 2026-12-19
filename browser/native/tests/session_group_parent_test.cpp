// A tab group's parent folder id (reserved for nested folders) survives the
// session file and the group model; old session files load without one.
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <cstdlib>
#include <iostream>
#include "desktop_tabs/tab_group_model.h"
#include "session/session_store.h"

#define CHECK(c) do { if (!(c)) { std::cerr << "Failed at " << __LINE__ << ": " << #c << '\n'; std::_Exit(1); } } while (false)

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  QTemporaryDir dir;
  CHECK(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("tabs.session.json"));
  SessionStore store(path);
  const QUuid group = QUuid::createUuid();
  const QUuid parent = QUuid::createUuid();

  SavedTab nested;
  nested.url = QUrl(QStringLiteral("https://nested.example/"));
  nested.groupId = group;
  nested.groupName = QStringLiteral("Proje");
  nested.groupColor = QColor(QStringLiteral("#1a73e8"));
  nested.groupParentId = parent;
  SavedTab top;
  top.url = QUrl(QStringLiteral("https://top.example/"));
  top.groupId = QUuid::createUuid();
  top.groupName = QStringLiteral("İş");
  CHECK(store.saveSavedTabs({nested, top}));

  const auto loaded = store.load();
  CHECK(loaded.size() == 2);
  CHECK(loaded[0].groupParentId == parent);
  CHECK(loaded[1].groupParentId.isNull());

  // A top-level group writes no parent key at all.
  QFile file(path);
  CHECK(file.open(QIODevice::ReadOnly));
  const auto tabs = QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("tabs")).toArray();
  file.close();
  CHECK(tabs.size() == 2);
  CHECK(tabs[0].toObject().value(QStringLiteral("groupParentId")).toString() == parent.toString());
  CHECK(!tabs[1].toObject().contains(QStringLiteral("groupParentId")));

  // A session file written before the field existed.
  const QString legacyPath = dir.filePath(QStringLiteral("legacy.session.json"));
  QFile legacy(legacyPath);
  CHECK(legacy.open(QIODevice::WriteOnly));
  legacy.write(R"({"tabs":[{"url":"https://old.example/","title":"Old","groupId":"{0b0d1c55-1111-4222-8333-944455556666}","groupName":"Eski"}]})");
  legacy.close();
  const auto old = SessionStore(legacyPath).load();
  CHECK(old.size() == 1 && old[0].groupId.has_value());
  CHECK(old[0].groupParentId.isNull());

  // The group model keeps the parent.
  dalinira::desktop_tabs::TabGroupModel model;
  model.addOrUpdateGroup({group, QStringLiteral("Proje"), QColor(QStringLiteral("#1a73e8")), false, parent});
  CHECK(model.group(group).has_value() && model.group(group)->parentId == parent);
  std::cout << "session group parent: PASS\n";
  return 0;
}
