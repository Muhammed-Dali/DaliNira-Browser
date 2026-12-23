// WorkspaceRegistry: defaults, validation, persistence, removal fallback,
// strict parsing of the stored list, on/off switch. Display-free.
#include "core/workspace_registry.h"
#include "engine/gecko/container_registry.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTemporaryDir>

#include <cstdlib>
#include <iostream>

using dalinira::core::WorkspaceInfo;
using dalinira::core::WorkspaceRegistry;

namespace {

int failures = 0;

#define CHECK(condition)                                                              \
  do {                                                                                \
    if (!(condition)) {                                                               \
      std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #condition "\n"; \
      ++failures;                                                                     \
    }                                                                                 \
  } while (false)

}  // namespace

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  QTemporaryDir dir;
  CHECK(dir.isValid());
  const QString file = dir.filePath(QStringLiteral("browser-preferences.ini"));

  CHECK(WorkspaceRegistry::colorNames() == dalinira::engine::ContainerRegistry::colorNames());

  // A fresh profile: off, one "Genel" workspace without a container.
  QSettings settings(file, QSettings::IniFormat);
  WorkspaceRegistry registry(&settings, QStringLiteral("Genel"));
  CHECK(!registry.enabled());
  CHECK(registry.workspaces().size() == 1);
  CHECK(registry.first().name == QStringLiteral("Genel"));
  CHECK(registry.first().defaultContainer == 0);
  CHECK(!registry.first().id.isNull());
  CHECK(WorkspaceRegistry::displayIcon(registry.first()) == QStringLiteral("G"));
  const QUuid general = registry.first().id;

  // Switching by swiping: off, told once per change, persisted.
  {
    int told = 0;
    const auto link = QObject::connect(&registry, &WorkspaceRegistry::swipeSwitchChanged, [&] { ++told; });
    CHECK(!registry.swipeSwitch());
    registry.setSwipeSwitch(true);
    registry.setSwipeSwitch(true);
    CHECK(registry.swipeSwitch() && told == 1);
    CHECK(QSettings(file, QSettings::IniFormat).value(QStringLiteral("workspaces/swipeSwitch")).toBool());
    registry.setSwipeSwitch(false);
    CHECK(!registry.swipeSwitch() && told == 2);
    QObject::disconnect(link);
  }

  // Add: valid, persisted, one change notification.
  int changedCount = 0;
  QObject::connect(&registry, &WorkspaceRegistry::changed, [&] { ++changedCount; });
  const auto work = registry.add(QStringLiteral("İş"), QStringLiteral("💼"), QStringLiteral("orange"), 2);
  CHECK(work.has_value());
  CHECK(changedCount == 1);
  CHECK(work && WorkspaceRegistry::displayIcon(*work) == QStringLiteral("💼"));
  {
    QSettings again(file, QSettings::IniFormat);
    WorkspaceRegistry reloaded(&again, QStringLiteral("Genel"));
    CHECK(reloaded.workspaces().size() == 2);
    CHECK(work && reloaded.find(work->id) == work);
    CHECK(reloaded.first().id == general);  // the default is kept once something is stored
  }

  // Invalid adds change nothing.
  CHECK(!registry.add(QStringLiteral("  "), {}, QStringLiteral("blue"), 0));
  CHECK(!registry.add(QString(33, QLatin1Char('a')), {}, QStringLiteral("blue"), 0));
  CHECK(!registry.add(QStringLiteral("x"), QStringLiteral("ab"), QStringLiteral("blue"), 0));
  CHECK(!registry.add(QStringLiteral("x"), {}, QStringLiteral("black"), 0));
  CHECK(!registry.add(QStringLiteral("x"), {}, QStringLiteral("blue"), -1));
  CHECK(!registry.add(QStringLiteral("x"), {}, QStringLiteral("blue"), 70000));
  CHECK(registry.workspaces().size() == 2);
  CHECK(changedCount == 1);
  // A family emoji (one grapheme, several code points) is one icon.
  const auto family = registry.add(QStringLiteral("Ev"), QStringLiteral("👨‍👩‍👧"), QStringLiteral("green"), 0);
  CHECK(family.has_value());
  CHECK(family && registry.remove(family->id));

  // Update and remove.
  if (work) {
    WorkspaceInfo renamed = *work;
    renamed.name = QStringLiteral("Ofis");
    CHECK(registry.update(renamed));
    CHECK(registry.find(work->id)->name == QStringLiteral("Ofis"));
    WorkspaceInfo unknown = renamed;
    unknown.id = QUuid::createUuid();
    CHECK(!registry.update(unknown));
    WorkspaceInfo bad = renamed;
    bad.color = QStringLiteral("black");
    CHECK(!registry.update(bad));
    CHECK(registry.find(work->id)->color == QStringLiteral("orange"));
  }

  // next() wraps around; resolve() maps unknown ids to the first workspace.
  CHECK(work && registry.next(general, 1) == work->id);
  CHECK(work && registry.next(work->id, 1) == general);
  CHECK(work && registry.next(general, -1) == work->id);
  CHECK(registry.resolve(QUuid()) == general);
  CHECK(registry.resolve(QUuid::createUuid()) == general);
  CHECK(work && registry.resolve(work->id) == work->id);

  QList<QPair<QUuid, QUuid>> removed;
  QObject::connect(&registry, &WorkspaceRegistry::removed, [&](const QUuid &id, const QUuid &fallback) { removed.append({id, fallback}); });
  CHECK(work && registry.remove(work->id));
  CHECK(removed.count() == 1);
  CHECK(removed.count() == 1 && removed.first().first == work->id &&
        removed.first().second == general);
  CHECK(!registry.remove(general));  // the last one stays
  CHECK(registry.workspaces().size() == 1);

  // At most 32 workspaces.
  for (int i = registry.workspaces().size(); i < WorkspaceRegistry::kMaxWorkspaces; ++i)
    CHECK(registry.add(QStringLiteral("W%1").arg(i), {}, QStringLiteral("blue"), 0).has_value());
  CHECK(!registry.add(QStringLiteral("one too many"), {}, QStringLiteral("blue"), 0));

  // The switch.
  int enabledCount = 0;
  QObject::connect(&registry, &WorkspaceRegistry::enabledChanged, [&](bool) { ++enabledCount; });
  registry.setEnabled(true);
  registry.setEnabled(true);
  CHECK(enabledCount == 1);
  {
    QSettings again(file, QSettings::IniFormat);
    CHECK(WorkspaceRegistry(&again, QStringLiteral("Genel")).enabled());
  }

  // Strict parsing: a broken entry and a duplicate id are dropped.
  const QString strictFile = dir.filePath(QStringLiteral("strict.ini"));
  const QString keep = QUuid::createUuid().toString();
  {
    QSettings raw(strictFile, QSettings::IniFormat);
    const QJsonObject good{{"id", keep}, {"name", "A"}, {"icon", ""}, {"color", "red"}, {"container", 1}};
    QJsonObject duplicate = good;
    duplicate.insert(QStringLiteral("name"), QStringLiteral("B"));
    const QJsonArray list{QJsonObject{{"id", "x"}}, good, duplicate,
                          QJsonObject{{"id", QUuid::createUuid().toString()}, {"name", "C"}, {"icon", ""},
                                      {"color", "red"}, {"container", 1.5}}};
    raw.setValue(QStringLiteral("workspaces/list"), QJsonDocument(list).toJson(QJsonDocument::Compact));
    raw.sync();
  }
  {
    QSettings raw(strictFile, QSettings::IniFormat);
    WorkspaceRegistry strict(&raw, QStringLiteral("Genel"));
    CHECK(strict.workspaces().size() == 1);
    CHECK(strict.first().id == QUuid::fromString(keep) && strict.first().name == QStringLiteral("A"));
  }
  // Nothing valid stored: the default workspace (with a stable id per load is not required).
  const QString emptyFile = dir.filePath(QStringLiteral("empty.ini"));
  {
    QSettings raw(emptyFile, QSettings::IniFormat);
    raw.setValue(QStringLiteral("workspaces/list"), QByteArray("not json"));
    raw.sync();
    WorkspaceRegistry fallback(&raw, QStringLiteral("Genel"));
    CHECK(fallback.workspaces().size() == 1 && fallback.first().name == QStringLiteral("Genel"));
  }

  if (failures) {
    std::cerr << failures << " check(s) failed\n";
    return EXIT_FAILURE;
  }
  std::cout << "workspace registry: all checks passed\n";
  return EXIT_SUCCESS;
}
