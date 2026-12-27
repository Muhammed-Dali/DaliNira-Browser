// The presets' data side: what ships, how measurements of one headphone are
// grouped, the drawn curve and the user's own presets. Failures are printed,
// never asserted, so a failing run leaves no core dump.
#include "eq_curve.h"
#include "eq_preset_repository.h"
#include "eq_preset_store.h"
#include "i18n/i18n.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QSet>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <iostream>

namespace {
int failures = 0;

bool check(bool ok, const QString &what) {
  if (!ok) ++failures;
  std::cout << (ok ? "ok    " : "FAIL  ") << qPrintable(what) << std::endl;
  return ok;
}

const EqHeadphoneModel *modelNamed(const EqHeadphones &all, const QString &name) {
  for (const EqHeadphoneModel &model : all.models)
    if (model.name == name) return &model;
  return nullptr;
}

void testMusic() {
  const QVector<EqPreset> music = EqPresetRepository::music();
  if (!check(music.size() == 19, QStringLiteral("19 music presets (%1)").arg(music.size()))) return;
  check(music.first().id == QLatin1String("__flat__") && music.first().bands == QVector<double>(32, 0.0),
        QStringLiteral("Flat comes first and is flat"));
  check(std::all_of(music.cbegin(), music.cend(), [](const EqPreset &p) {
          return p.id.startsWith(QLatin1String("__")) && !p.name.isEmpty() && p.bands.size() == 32;
        }), QStringLiteral("every music preset is complete"));
  check(music[1].id == QLatin1String("__dalinira_bass__") && music[1].bands[0] == 5.5 && music[1].bands[31] == 1.2 &&
            std::abs(music[1].bands[2] - 5.25) < 1e-9,
        QStringLiteral("DaliNira's values are unchanged"));
  // Every description in every language, none left in another one.
  auto &languages = dalinira::i18n::LanguageManager::instance();
  QHash<QString, QStringList> seen;
  for (const QString &language : {QStringLiteral("tr"), QStringLiteral("en"), QStringLiteral("ar"), QStringLiteral("fr")}) {
    languages.setLanguagePreference(language);
    for (const EqPreset &preset : EqPresetRepository::music()) seen[preset.id].append(preset.description);
  }
  bool translated = true;
  for (const QStringList &texts : std::as_const(seen)) {
    translated &= QSet<QString>(texts.cbegin(), texts.cend()).size() == 4;
    for (const QString &text : texts) translated &= !text.isEmpty() && !text.startsWith(QLatin1String("eq."));
  }
  check(translated && seen.value(QStringLiteral("__dalinira_natural__")).value(0) ==
                          QStringLiteral("Günlük dinleme için hafif ve doğal denge"),
        QStringLiteral("descriptions are translated into four languages"));
}

void testHeadphones() {
  const EqHeadphones all = EqPresetRepository::headphones(EqPresetRepository::bundledPath());
  check(all.presets.size() == 1757 && all.invalidCount == 0,
        QStringLiteral("all 1757 AutoEQ presets load (%1)").arg(all.presets.size()));
  QSet<int> reachable;
  qsizetype listed = 0;
  bool sameName = true;
  for (const EqHeadphoneModel &model : all.models) {
    listed += model.measurements.size();
    for (const int index : model.measurements) {
      reachable.insert(index);
      sameName &= all.presets.value(index).name.compare(model.name, Qt::CaseInsensitive) == 0;
    }
  }
  check(!all.presets.isEmpty() && reachable.size() == all.presets.size() && listed == reachable.size(),
        QStringLiteral("grouping loses and repeats nothing"));
  check(sameName, QStringLiteral("a model holds only measurements of its own name"));
  check(all.models.size() == 1094, QStringLiteral("one row per headphone (%1)").arg(all.models.size()));

  const EqHeadphoneModel *sony = modelNamed(all, QStringLiteral("Sony WH-1000XM4"));
  if (check(sony != nullptr, QStringLiteral("Sony WH-1000XM4 exists"))) {
    check(EqPresetRepository::measurementLabels(all, *sony) ==
              QStringList({QStringLiteral("oratory1990"), QStringLiteral("crinacle"), QStringLiteral("Rtings")}),
          QStringLiteral("preferred sources come first"));
  }
  const EqHeadphoneModel *twice = modelNamed(all, QStringLiteral("Audeze Euclid"));
  if (check(twice != nullptr, QStringLiteral("Audeze Euclid exists"))) {
    check(EqPresetRepository::measurementLabels(all, *twice) ==
              QStringList({QStringLiteral("oratory1990"), QStringLiteral("crinacle (1)"),
                           QStringLiteral("crinacle (2)")}),
          QStringLiteral("two measurements of one source can be told apart"));
  }
  check(modelNamed(all, QStringLiteral("AKG N5005 (bass boost)")) &&
            modelNamed(all, QStringLiteral("Sony WH-1000XM4 (ANC on)")),
        QStringLiteral("versions in brackets stay separate"));

  const auto one = EqPresetRepository::headphone(QStringLiteral("Sony_WF-1000XM4_Mellow_preset.json"));
  check(one && one->name == QLatin1String("Sony WF-1000XM4 (Mellow preset)") && one->bands.size() == 32 &&
            one->bands[0] == -6.4 && one->bands[31] == -7.0 &&
            EqPresetRepository::measurementSource(*one) == QLatin1String("crinacle"),
        QStringLiteral("a stored id finds its preset directly, values unchanged"));
  check(!EqPresetRepository::headphone(QStringLiteral("../dalinira_presets.json")) &&
            !EqPresetRepository::headphone(QStringLiteral("missing.json")) &&
            !EqPresetRepository::headphone(QStringLiteral("LICENSE")),
        QStringLiteral("a wrong id finds nothing"));
}

// The picture the user knows: these numbers come from the drawing that was
// here before the page was reworked.
void testCurve() {
  const QRect area(10, 20, 304, 58);
  const QVector<double> silent(32, 0.0);
  QVector<double> bass(32, 0.0), loud(32, 12.0);
  std::fill(bass.begin(), bass.begin() + 8, 6.0);
  for (int i = 0; i < 32; i += 3) loud[i] = -12.0;
  const struct { const QVector<double> *bands; int line; int band; double y; } known[] = {
      {&silent, 0, 0, 48.4344}, {&silent, 0, 9, 51.3170}, {&silent, 0, 24, 48.5663},
      {&silent, 1, 0, 48.5502}, {&silent, 1, 9, 48.7847}, {&silent, 1, 24, 52.1647},
      {&silent, 2, 0, 50.4257}, {&silent, 2, 9, 50.4779}, {&silent, 2, 24, 48.6537},
      {&silent, 3, 0, 55.2173}, {&silent, 3, 9, 54.7558}, {&silent, 3, 24, 53.3798},
      {&silent, 4, 0, 56.1999}, {&silent, 4, 9, 52.2724}, {&silent, 4, 24, 55.0846},
      {&bass, 0, 0, 31.8630}, {&bass, 0, 9, 51.3170}, {&bass, 0, 24, 48.5663},
      {&bass, 1, 0, 32.3102}, {&bass, 1, 9, 48.7847}, {&bass, 1, 24, 52.1647},
      {&bass, 2, 0, 35.1799}, {&bass, 2, 9, 50.4779}, {&bass, 2, 24, 48.6537},
      {&bass, 3, 0, 40.6344}, {&bass, 3, 9, 54.7558}, {&bass, 3, 24, 53.3798},
      {&bass, 4, 0, 45.9256}, {&bass, 4, 9, 52.2724}, {&bass, 4, 24, 55.0846}};
  bool same = true;
  for (const auto &point : known) {
    const auto lines = dalinira::eq::curveLines(*point.bands, area);
    if (!check(lines.size() == 5 && lines[point.line].size() == 32, QStringLiteral("five lines, one point per band"))) return;
    same &= std::abs(lines[point.line][point.band].y() - point.y) < 0.001;
  }
  check(same, QStringLiteral("the lines are the old ones"));
  bool inside = true;
  for (const auto &line : dalinira::eq::curveLines(loud, area))
    for (const QPointF &p : line) inside &= QRectF(area).adjusted(0, 1, 0, -1).contains(p);
  check(inside, QStringLiteral("no line leaves the picture"));
}

void testStore() {
  QTemporaryDir dir;
  const QString path = dir.filePath(QStringLiteral("deep/eq-presets.json"));
  QVector<double> bands(32, 0.0);
  bands[2] = 3.5;
  bands[30] = -4.25;
  EqPresetStore presets(path);
  check(presets.own().isEmpty() && presets.favorites().isEmpty(), QStringLiteral("no file: nothing of the user's"));
  const QString id = presets.add(QStringLiteral("  Araba  "), bands);
  check(id.startsWith(QLatin1String("user:")) && presets.favorites() == QStringList{id},
        QStringLiteral("an own preset is added, as a favourite"));
  check(presets.add(QStringLiteral("   "), bands).isEmpty() && presets.add(QStringLiteral("Kısa"), {1.0}).isEmpty(),
        QStringLiteral("no empty name, no missing bands"));
  const QString rtings = QStringLiteral("Sony_WH-1000XM4_2.json"), oratory = QStringLiteral("Sony_WH-1000XM4_1.json");
  check(presets.setFavorite(rtings, true) && presets.setFavorite(QStringLiteral("__dalinira_jazz__"), true) &&
            presets.replaceFavorite(rtings, oratory), QStringLiteral("music and headphones can be favourites"));
  {
    EqPresetStore again(path);
    const auto favorites = again.favoritePresets();
    check(again.favorites() == QStringList({id, oratory, QStringLiteral("__dalinira_jazz__")}) && favorites.size() == 3 &&
              favorites.value(0).bands == bands && favorites.value(0).name == QLatin1String("Araba") &&
              EqPresetRepository::measurementSource(favorites.value(1)) == QLatin1String("oratory1990") &&
              favorites.value(2).name == QLatin1String("DaliNira Jazz"),
          QStringLiteral("all there after a restart, with the chosen measurement"));
    check(again.setFavorite(id, false) && again.own().size() == 1 && !again.favorites().contains(id),
          QStringLiteral("an own preset without its star is kept"));
    again.setFavorite(id, true);
  }
  // Two pages at once: neither loses the other's change.
  EqPresetStore other(path);
  presets.add(QStringLiteral("Ev"), bands);
  other.add(QStringLiteral("İş"), bands);
  check(EqPresetStore(path).own().size() == 3 && EqPresetStore(path).favorites().size() == 5,
        QStringLiteral("two open stores keep each other's changes"));
  check(presets.rename(id, QStringLiteral("Yol")) && !presets.rename(id, QString()) &&
            !presets.rename(QStringLiteral("user:none"), QStringLiteral("x")) &&
            EqPresetStore(path).own().value(0).name == QLatin1String("Yol"), QStringLiteral("renaming"));
  check(presets.remove(id) && !presets.remove(id) && EqPresetStore(path).own().size() == 2 &&
            !EqPresetStore(path).favorites().contains(id), QStringLiteral("deleting"));

  // A file from before there were favourites: its presets become favourites.
  {
    const QString oldPath = dir.filePath(QStringLiteral("old.json"));
    QByteArray zeros("0");
    for (int i = 1; i < 32; ++i) zeros += ",0";
    QFile file(oldPath);
    if (file.open(QIODevice::WriteOnly))
      file.write("{\"version\":1,\"presets\":[{\"id\":\"user:a\",\"name\":\"A\",\"bands\":[" + zeros +
                 "]},{\"id\":\"user:b\",\"name\":\"B\",\"bands\":[" + zeros + "]}]}");
    file.close();
    EqPresetStore moved(oldPath);
    check(moved.own().size() == 2 && moved.favorites() == QStringList({QStringLiteral("user:a"), QStringLiteral("user:b")}),
          QStringLiteral("presets saved earlier become favourites"));
    check(moved.setFavorite(QStringLiteral("user:a"), false) &&
              EqPresetStore(oldPath).favorites() == QStringList{QStringLiteral("user:b")},
          QStringLiteral("and only once"));
  }

  // Damaged files: nothing crashes, nothing the user had is overwritten.
  const QDir folder(dir.filePath(QStringLiteral("deep")));
  const auto write = [&](const QByteArray &content) {
    QFile file(path);
    if (file.open(QIODevice::WriteOnly)) file.write(content);
  };
  const auto keptAside = [&](const QByteArray &content) {
    for (const QString &name : folder.entryList(QDir::Files)) {
      QFile file(folder.filePath(name));
      if (file.open(QIODevice::ReadOnly) && file.readAll() == content) return true;
    }
    return false;
  };
  const QByteArray broken("{\"version\":1,\"presets\":[{\"id\":\"user:a\"");
  write(broken);
  check(EqPresetStore(path).own().isEmpty(), QStringLiteral("a damaged file gives no presets"));
  EqPresetStore repaired(path);
  check(!repaired.add(QStringLiteral("Yeni"), bands).isEmpty() && EqPresetStore(path).own().size() == 1,
        QStringLiteral("saving works again after damage"));
  check(keptAside(broken), QStringLiteral("the damaged file is kept aside"));
  const QByteArray partly("{\"version\":1,\"presets\":[7,{\"id\":\"user:x\",\"name\":\"X\",\"bands\":[1,2]},"
                          "{\"id\":\"__flat__\",\"name\":\"Sahte\",\"bands\":[0]}]}");
  write(partly);
  check(EqPresetStore(path).own().isEmpty(), QStringLiteral("unusable entries are left out"));
  EqPresetStore(path).add(QStringLiteral("Bir daha"), bands);
  check(keptAside(partly) && keptAside(broken), QStringLiteral("a second damaged file does not replace the first"));
}
}  // namespace

int main(int argc, char *argv[]) {
  QCoreApplication app(argc, argv);
  testMusic();
  testHeadphones();
  testCurve();
  testStore();
  std::cout << (failures ? "FAILED: " : "all passed, failures: ") << failures << std::endl;
  return failures ? 1 : 0;
}
