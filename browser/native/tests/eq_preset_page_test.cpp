// The EQ presets page as a person uses it: one list with filters, a click that
// applies, undo, favourites, measurements and own presets; and the favourites
// on the equalizer page. Failures are printed,
// never asserted, so a failing run leaves no core dump.
//
// --measure: opening time and memory.  --shots <folder>: pictures.
#include "audio_effects_page.h"
#include "eq_preset_page.h"
#include "eq_preset_repository.h"
#include "eq_preset_store.h"
#include "i18n/i18n.h"
#include "web_audio_effects_controller.h"

#include <QAbstractItemModel>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <QWheelEvent>

#include <malloc.h>

#include <functional>
#include <iostream>
#include <memory>

namespace {
int failures = 0;
const QString kPresetKey = QStringLiteral("audioEffects/web/equalizer/presetId");
const QVector<double> kFlat(32, 0.0);

bool check(bool ok, const QString &what) {
  if (!ok) ++failures;
  std::cout << (ok ? "ok    " : "FAIL  ") << qPrintable(what) << std::endl;
  return ok;
}

bool waitFor(const std::function<bool()> &done, int ms = 5000) {
  QElapsedTimer clock;
  clock.start();
  while (!done()) {
    if (clock.elapsed() > ms) return false;
    QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    QThread::msleep(1);
  }
  return true;
}

QVector<double> bandsOf(const QString &headphoneId) {
  const auto preset = EqPresetRepository::headphone(headphoneId);
  return preset ? preset->bands : QVector<double>();
}

// The page, found only through what is on the screen.
struct View {
  std::unique_ptr<EqPresetPage> page;
  explicit View(WebAudioEffectsController &controller, int width = 1400, int height = 900)
      : page(std::make_unique<EqPresetPage>(&controller)) {
    page->resize(width, height);
    page->show();
    QCoreApplication::processEvents();
  }
  template <typename T>
  T *named(const char *name) const { return page->findChild<T *>(QLatin1String(name)); }
  bool visible(const char *name) const {
    const auto *widget = named<QWidget>(name);
    return widget && widget->isVisible();
  }
  QString text(const char *name) const {
    const auto *label = named<QLabel>(name);
    return label && label->isVisible() ? label->text() : QString();
  }
  void press(const char *name) const {
    if (auto *button = named<QPushButton>(name)) button->click();
    QCoreApplication::processEvents();
  }
  bool checked(const char *name) const {
    const auto *button = named<QPushButton>(name);
    return button && button->isChecked();
  }
  bool headphonesLoaded() const { return page->property("headphonesLoaded").toBool(); }
  QListView *list() const { return named<QListView>("eq-preset-list"); }
  int rows() const { return list() && list()->isVisible() ? list()->model()->rowCount() : 0; }
  QModelIndex row(int index) const { return list()->model()->index(index, 0); }
  QString name(int index) const { return row(index).data(Qt::DisplayRole).toString(); }
  QString id(int index) const { return row(index).data(Qt::UserRole).toString(); }
  int findName(const QString &wanted) const {
    for (int i = 0; i < rows(); ++i)
      if (name(i) == wanted) return i;
    return -1;
  }
  // Rows marked as the chosen one.
  QStringList selected() const {
    QStringList ids;
    for (int i = 0; i < rows(); ++i)
      if (row(i).data(Qt::UserRole + 1).toBool()) ids.append(id(i));
    return ids;
  }
  void click(int index) const { clickAt(index, false); }
  void star(int index) const { clickAt(index, true); }
  void clickAt(int index, bool star) const {
    if (index < 0 || index >= rows()) return;
    list()->scrollTo(row(index));
    QCoreApplication::processEvents();
    const QRect rect = list()->visualRect(row(index));
    const QPointF point(star ? rect.right() - 30 : rect.left() + 40, rect.center().y());
    const QPointF global = list()->viewport()->mapToGlobal(point);
    QMouseEvent down(QEvent::MouseButtonPress, point, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent up(QEvent::MouseButtonRelease, point, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(list()->viewport(), &down);
    QApplication::sendEvent(list()->viewport(), &up);
    QCoreApplication::processEvents();
  }
  void key(int code) const {
    QKeyEvent down(QEvent::KeyPress, code, Qt::NoModifier);
    QApplication::sendEvent(list(), &down);
    QCoreApplication::processEvents();
  }
  // The row's menu, opened with the keyboard's menu key; chooses `data`.
  QStringList menu(int index, const QString &data = {}) const {
    if (index < 0 || index >= rows()) return {};
    list()->setCurrentIndex(row(index));
    const QPoint at = list()->visualRect(row(index)).center();
    QContextMenuEvent ask(QContextMenuEvent::Keyboard, at, list()->mapToGlobal(at));
    QApplication::sendEvent(list(), &ask);
    QStringList entries;
    if (auto *menu = page->findChild<QMenu *>(QStringLiteral("eq-preset-menu"))) {
      QAction *wanted = nullptr;
      for (QAction *action : menu->actions()) {
        if (action->isSeparator()) continue;
        entries.append(action->text());
        if (!data.isEmpty() && action->data().toString() == data) wanted = action;
      }
      if (wanted) wanted->trigger();
      menu->close();
    }
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
    return entries;
  }
  void search(const QString &words) const {
    if (auto *edit = named<QLineEdit>("eq-preset-search")) edit->setText(words);
    QCoreApplication::processEvents();
  }
  void loadAll() const {
    press("eq-filter-all");
    waitFor([this] { return headphonesLoaded(); });
    QCoreApplication::processEvents();
  }
  int findId(const QString &wanted) const {
    for (int i = 0; i < rows(); ++i)
      if (id(i) == wanted) return i;
    return -1;
  }
  bool isFavorite(int index) const { return row(index).data(Qt::UserRole + 2).toBool(); }
  bool onScreen(int index) const {
    return index >= 0 && list()->viewport()->rect().contains(list()->visualRect(row(index)).center());
  }
};

const QString kFilterKey = QStringLiteral("audioEffects/web/eqPresets/filter");
const QString kFlatId = QStringLiteral("__flat__");
constexpr int kMusicCount = 19, kModelCount = 1094;

// Starts from a known sound, as a new user.
void reset(WebAudioEffectsController &controller, const QVector<double> &bands, const QString &presetId = {}) {
  controller.setProperty("eqPresetId", QVariant());
  QSettings().remove(kFilterKey);
  QFile::remove(EqPresetStore::defaultPath());
  if (presetId.isEmpty()) QSettings().remove(kPresetKey);
  else QSettings().setValue(kPresetKey, presetId);
  controller.commitEqualizerBands(bands);
}

QVector<double> manualBands() {
  QVector<double> bands(32, 0.0);
  bands[2] = 1.75;
  bands[19] = -4.0;
  bands[28] = 3.25;
  return bands;
}

QString custom() { return I18n::text(QStringLiteral("eq.custom")); }

void testList() {
  WebAudioEffectsController controller;
  reset(controller, kFlat);
  View view(controller);
  if (!check(view.checked("eq-filter-all") && view.rows() >= kMusicCount, QStringLiteral("a new user sees everything"))) return;
  const QVector<EqPreset> music = EqPresetRepository::music();
  bool musicFirst = true;
  for (int i = 0; i < kMusicCount; ++i) musicFirst &= view.id(i) == music[i].id;
  check(musicFirst, QStringLiteral("music presets come first, before the headphones have loaded"));
  view.loadAll();
  check(view.rows() == kMusicCount + kModelCount, QStringLiteral("then all headphones (%1 rows)").arg(view.rows()));
  check(view.selected() == QStringList{kFlatId} && view.onScreen(0), QStringLiteral("the preset in use is marked"));
  check(!view.named<QWidget>("eq-section-music") && !view.named<QWidget>("eq-preset-bar") && !view.visible("eq-preset-brands"),
        QStringLiteral("no sections, no preview bar, no brands here"));
  // Every one of the 1757 measurements is on some row's menu or is the row.
  const EqHeadphones all = EqPresetRepository::headphones(EqPresetRepository::bundledPath());
  qsizetype reachable = 0;
  for (const EqHeadphoneModel &model : all.models) reachable += view.findName(model.name) >= 0 ? model.measurements.size() : 0;
  check(reachable == 1757, QStringLiteral("all headphone presets are within reach (%1)").arg(reachable));

  view.press("eq-filter-music");
  check(view.rows() == kMusicCount, QStringLiteral("19 music presets"));
  view.search(QStringLiteral("jazz"));
  check(view.rows() == 2 && view.text("eq-preset-results").contains(QLatin1Char('2')), QStringLiteral("search stays inside the filter"));
  view.press("eq-filter-all");
  check(view.rows() >= 2 && view.findName(QStringLiteral("DaliNira Jazz")) == 0, QStringLiteral("the same search in everything"));
  view.search(QString());
  view.press("eq-filter-headphones");
  check(view.rows() == kModelCount && view.visible("eq-preset-brands"), QStringLiteral("headphones, with brand buttons"));
  view.search(QStringLiteral("wh1000xm4"));
  check(view.rows() == 3, QStringLiteral("search ignores dashes and spaces"));
  view.search(QStringLiteral("böyle bir ayar yok"));
  check(view.rows() == 0 && !view.text("eq-preset-empty").isEmpty(), QStringLiteral("no match is said"));
  for (QPushButton *button : view.page->findChildren<QPushButton *>(QStringLiteral("eq-preset-brand")))
    if (button->text() == QLatin1String("Bose")) button->click();
  QCoreApplication::processEvents();
  bool bose = view.rows() > 5;
  for (int i = 0; i < view.rows(); ++i) bose &= view.name(i).startsWith(QLatin1String("Bose"));
  check(bose, QStringLiteral("a brand shows its models"));
  view.page.reset();
  View again(controller);
  check(again.checked("eq-filter-headphones"), QStringLiteral("the last filter is remembered"));

  // Music alone needs no headphone data.
  again.press("eq-filter-music");
  again.page.reset();
  View light(controller);
  waitFor([] { return false; }, 80);
  check(light.checked("eq-filter-music") && !light.headphonesLoaded(), QStringLiteral("no headphone data for the music filter"));
}

void testApplyAndUndo() {
  WebAudioEffectsController controller;
  reset(controller, manualBands(), QStringLiteral("__dalinira_pop__"));
  const QVector<EqPreset> music = EqPresetRepository::music();
  View view(controller);
  view.press("eq-filter-music");
  check(view.selected().isEmpty() && view.text("eq-preset-used").contains(custom()), QStringLiteral("a hand-made sound is called custom"));
  view.click(3);
  check(controller.equalizerBands() == music[3].bands && QSettings().value(kPresetKey).toString() == music[3].id &&
            WebAudioEffectsController().equalizerBands() == music[3].bands,
        QStringLiteral("a click applies and saves at once"));
  check(view.selected() == QStringList{music[3].id} && view.visible("eq-preset-toast") &&
            view.text("eq-preset-toast-text").contains(music[3].name), QStringLiteral("and says so"));
  view.press("eq-preset-undo");
  check(controller.equalizerBands() == manualBands() && WebAudioEffectsController().equalizerBands() == manualBands() &&
            view.selected().isEmpty() && !view.visible("eq-preset-toast") && view.text("eq-preset-used").contains(custom()),
        QStringLiteral("undo brings the hand-made sound back exactly"));
  view.list()->setCurrentIndex(view.row(4));
  view.key(Qt::Key_Space);
  view.list()->setCurrentIndex(view.row(5));
  view.key(Qt::Key_Return);
  check(controller.equalizerBands() == music[5].bands, QStringLiteral("the keyboard applies too"));
  view.press("eq-preset-undo");
  check(controller.equalizerBands() == music[4].bands && view.selected() == QStringList{music[4].id},
        QStringLiteral("undo goes back one step"));
  view.click(6);
  controller.setEqualizerBand(0, 9.0);
  check(!view.visible("eq-preset-toast") && view.selected().isEmpty() && view.text("eq-preset-used").contains(custom()),
        QStringLiteral("a slider moved elsewhere ends the undo"));
  view.click(6);
  view.page.reset();
  check(controller.equalizerBands() == music[6].bands, QStringLiteral("leaving the page changes nothing"));
}

void testComingBack() {
  WebAudioEffectsController controller;
  reset(controller, kFlat);
  const QString xm4 = QStringLiteral("Sony_WH-1000XM4_1.json");
  {
    View view(controller);
    view.loadAll();
    view.click(view.findId(xm4));
    check(controller.equalizerBands() == bandsOf(xm4), QStringLiteral("a headphone is applied"));
  }
  View view(controller);
  waitFor([&] { return view.headphonesLoaded(); });
  QCoreApplication::processEvents();
  check(view.rows() == kMusicCount + kModelCount && view.selected() == QStringList{xm4},
        QStringLiteral("back from the equalizer: the full list, the preset marked"));
  check(view.onScreen(view.findId(xm4)), QStringLiteral("and scrolled to"));
  view.page.reset();
  // An id saved by an older version, another measurement than the first.
  const QString old = QStringLiteral("Sony_WH-1000XM4_2.json");
  reset(controller, bandsOf(old), old);
  View later(controller);
  later.loadAll();
  check(later.selected() == QStringList{old} && later.text("eq-preset-used").contains(QStringLiteral("Sony WH-1000XM4")),
        QStringLiteral("an old saved id is still understood"));
  later.page.reset();
  // Closed while the headphones are still being read.
  { View brief(controller); }
  waitFor([] { return false; }, 100);
  check(true, QStringLiteral("closing while headphones load is harmless"));
}

void testFavorites() {
  WebAudioEffectsController controller;
  reset(controller, manualBands());
  const QString xm4 = QStringLiteral("Sony_WH-1000XM4_1.json");
  {
    View view(controller);
    view.press("eq-filter-favorites");
    check(view.rows() == 0 && view.text("eq-preset-empty").contains(I18n::text(QStringLiteral("eq.favorites_empty"))),
          QStringLiteral("without favourites the star is explained"));
    view.loadAll();
    view.star(2);
    view.star(5);
    view.star(view.findId(xm4));
    check(controller.equalizerBands() == manualBands() && !view.visible("eq-preset-toast"),
          QStringLiteral("a star does not change the sound"));
    check(view.isFavorite(2) && view.isFavorite(5) && !view.isFavorite(3), QStringLiteral("stars are shown"));
    const int row = view.findId(xm4), place = view.list()->verticalScrollBar()->value();
    view.menu(row, QStringLiteral("Sony_WH-1000XM4_2.json"));
    check(view.list()->verticalScrollBar()->value() == place && place > 0, QStringLiteral("the list stays where it is"));
    const auto *button = view.named<QPushButton>("eq-filter-favorites");
    check(button && button->text().contains(QLatin1Char('3')), QStringLiteral("the filter shows how many"));
  }
  QSettings().remove(kFilterKey);
  View view(controller);
  waitFor([&] { return view.headphonesLoaded(); });
  QCoreApplication::processEvents();
  check(view.checked("eq-filter-favorites") && view.rows() == 3, QStringLiteral("three favourites after a restart, shown first"));
  check(view.findId(QStringLiteral("Sony_WH-1000XM4_2.json")) == 2 &&
            view.row(2).data(Qt::AccessibleTextRole).toString().contains(QStringLiteral("Rtings")),
        QStringLiteral("with the chosen measurement"));
  view.star(0);
  check(view.rows() == 2 && EqPresetStore::shared()->favorites().size() == 2, QStringLiteral("the star takes it out again"));
}

void testMeasurements() {
  WebAudioEffectsController controller;
  reset(controller, kFlat);
  View view(controller);
  view.press("eq-filter-headphones");
  waitFor([&] { return view.headphonesLoaded(); });
  view.search(QStringLiteral("wh1000xm4"));
  const QString first = QStringLiteral("Sony_WH-1000XM4_1.json"), other = QStringLiteral("Sony_WH-1000XM4_2.json");
  const int row = view.findName(QStringLiteral("Sony WH-1000XM4"));
  if (!check(row >= 0 && view.id(row) == first, QStringLiteral("oratory1990 is the first choice"))) return;
  view.star(row);
  const QStringList entries = view.menu(row, other);
  check(entries.contains(QStringLiteral("oratory1990")) && entries.contains(QStringLiteral("crinacle")) &&
            entries.contains(QStringLiteral("Rtings")), QStringLiteral("the row offers every measurement"));
  check(controller.equalizerBands() == bandsOf(other) && view.selected() == QStringList{other} &&
            QSettings().value(kPresetKey).toString() == other, QStringLiteral("another measurement is applied at once"));
  check(EqPresetStore::shared()->favorites() == QStringList{other}, QStringLiteral("and the favourite follows it"));
  view.press("eq-preset-undo");
  check(controller.equalizerBands() == kFlat && EqPresetStore::shared()->favorites() == QStringList{first},
        QStringLiteral("undo takes back both"));
}

void testOwnPresets() {
  WebAudioEffectsController controller;
  reset(controller, manualBands());
  View view(controller);
  view.press("eq-mine-save");
  auto *edit = view.named<QLineEdit>("eq-mine-name");
  if (!check(edit && edit->isVisible(), QStringLiteral("saving asks for a name"))) return;
  edit->setText(QStringLiteral("  "));
  view.press("eq-mine-confirm");
  check(EqPresetStore::shared()->own().isEmpty(), QStringLiteral("not without a name"));
  edit->setText(QStringLiteral("Benim sesim"));
  view.press("eq-mine-confirm");
  check(view.checked("eq-filter-favorites") && view.rows() == 1 && view.name(0) == QLatin1String("Benim sesim") &&
            view.isFavorite(0) && !view.visible("eq-mine-name"), QStringLiteral("the own preset is among the favourites"));
  check(controller.equalizerBands() == manualBands() && view.selected().size() == 1 &&
            view.text("eq-preset-used").contains(QStringLiteral("Benim sesim")), QStringLiteral("and is the one in use"));
  view.menu(0, QStringLiteral("rename"));
  edit->setText(QStringLiteral("Yeni ad"));
  view.press("eq-mine-confirm");
  check(view.name(0) == QLatin1String("Yeni ad") && view.text("eq-preset-used").contains(QStringLiteral("Yeni ad")),
        QStringLiteral("renaming"));
  view.star(0);
  view.press("eq-filter-all");
  check(view.findName(QStringLiteral("Yeni ad")) == kMusicCount, QStringLiteral("without its star it is still in the full list"));
  const int row = view.findName(QStringLiteral("Yeni ad"));
  view.menu(row, QStringLiteral("delete"));
  check(view.visible("eq-mine-confirm") && EqPresetStore::shared()->own().size() == 1, QStringLiteral("deleting asks first"));
  view.press("eq-mine-cancel");
  check(EqPresetStore::shared()->own().size() == 1 && !view.visible("eq-mine-confirm"), QStringLiteral("and can be refused"));
  view.menu(row, QStringLiteral("delete"));
  view.press("eq-mine-confirm");
  check(EqPresetStore::shared()->own().isEmpty() && view.findName(QStringLiteral("Yeni ad")) < 0, QStringLiteral("then it is gone"));
  check(controller.equalizerBands() == manualBands() && view.text("eq-preset-used").contains(custom()),
        QStringLiteral("the sound stays, now without a name"));
}

void testEqualizerPage() {
  WebAudioEffectsController controller;
  reset(controller, manualBands());
  AudioEffectsPage page(&controller);
  auto *box = page.findChild<QComboBox *>(QStringLiteral("audio-effects-eq-favorites"));
  if (!check(box != nullptr, QStringLiteral("the equalizer page has a list of favourites"))) return;
  check(box->isHidden(), QStringLiteral("hidden without favourites"));
  const auto store = EqPresetStore::shared();
  const QString xm4 = QStringLiteral("Sony_WH-1000XM4_2.json");
  store->setFavorite(QStringLiteral("__dalinira_jazz__"), true);
  store->setFavorite(xm4, true);
  check(!box->isHidden() && box->currentText() == custom(), QStringLiteral("shown at once; a hand-made sound is custom"));
  const auto pick = [&](const QString &id) {
    const int index = box->findData(id);
    box->setCurrentIndex(index);
    QMetaObject::invokeMethod(box, "activated", Q_ARG(int, index));
  };
  check(controller.equalizerBands() == manualBands(), QStringLiteral("showing it changes nothing"));
  pick(xm4);
  check(controller.equalizerBands() == bandsOf(xm4) && QSettings().value(kPresetKey).toString() == xm4 &&
            box->currentText().contains(QStringLiteral("Sony WH-1000XM4")), QStringLiteral("choosing applies and saves"));
  controller.setEqualizerBand(4, 7.5);
  check(box->currentText() == custom(), QStringLiteral("a moved slider makes it custom"));
  pick(QStringLiteral("__dalinira_jazz__"));
  check(box->currentText() == QLatin1String("DaliNira Jazz") && box->findText(custom()) < 0,
        QStringLiteral("custom leaves the list when it is over"));
  QWheelEvent wheel(QPointF(5, 5), QPointF(5, 5), {}, QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
  const QVector<double> before = controller.equalizerBands();
  QApplication::sendEvent(box, &wheel);
  check(controller.equalizerBands() == before, QStringLiteral("the mouse wheel does not change the sound"));
  store->setFavorite(QStringLiteral("__dalinira_jazz__"), false);
  store->setFavorite(xm4, false);
  check(box->isHidden(), QStringLiteral("gone with the last favourite"));
}

void testAccess() {
  WebAudioEffectsController controller;
  reset(controller, kFlat);
  View view(controller);
  bool named = true;
  for (const char *name : {"eq-preset-back", "eq-filter-favorites", "eq-filter-all", "eq-filter-music", "eq-filter-headphones", "eq-mine-save"}) {
    const auto *button = view.named<QPushButton>(name);
    named &= button && button->isVisible() && button->focusPolicy() == Qt::StrongFocus &&
             !(button->accessibleName().isEmpty() && button->text().isEmpty());
  }
  if (!check(named, QStringLiteral("all buttons are reachable and named"))) return;
  view.menu(1, QStringLiteral("favorite"));
  const QString selected = I18n::text(QStringLiteral("eq.selected")), favorite = I18n::text(QStringLiteral("eq.favorite"));
  const QString first = view.row(0).data(Qt::AccessibleTextRole).toString(), second = view.row(1).data(Qt::AccessibleTextRole).toString();
  check(!view.list()->accessibleName().isEmpty() && first.contains(view.name(0)) && first.contains(selected) &&
            !first.contains(favorite) && second.contains(favorite) && !second.contains(selected),
        QStringLiteral("a screen reader hears name, chosen and favourite; the keyboard can set the star"));
  QPointer<QObject> listener = new QObject;
  QObject::connect(view.page.get(), SIGNAL(backRequested()), listener, SLOT(deleteLater()));
  view.press("eq-preset-back");
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  check(!listener, QStringLiteral("back asks for the equalizer"));
  delete listener;
}

int measure() {
  WebAudioEffectsController controller;
  reset(controller, kFlat);
  for (int run = 0; run < 6; ++run) {
    reset(controller, kFlat);
    const long before = long(mallinfo2().uordblks);
    QElapsedTimer clock;
    clock.start();
    auto view = std::make_unique<View>(controller, 1700, 900);
    view->page->grab();
    const double shown = double(clock.nsecsElapsed()) / 1e6;
    waitFor([&] { return view->headphonesLoaded(); });
    const double loaded = double(clock.nsecsElapsed()) / 1e6;
    clock.restart();
    view->star(3);
    const double starred = double(clock.nsecsElapsed()) / 1e6;
    const long heap = long(mallinfo2().uordblks) - before;
    view.reset();
    waitFor([] { return false; }, 20);
    std::cout << "shown after " << shown << " ms, headphones after " << loaded << " ms, a star takes " << starred << " ms; heap "
              << heap / 1024 << " KiB, left after closing " << (long(mallinfo2().uordblks) - before) / 1024 << " KiB" << std::endl;
  }
  return 0;
}

int shots(const QString &folder) {
  WebAudioEffectsController controller;
  reset(controller, kFlat);
  View view(controller, 1700, 900);
  const auto save = [&](QWidget *widget, const char *name) {
    waitFor([] { return false; }, 80);
    widget->grab().save(folder + QLatin1Char('/') + QLatin1String(name) + QStringLiteral(".png"));
  };
  view.press("eq-filter-favorites");
  save(view.page.get(), "favorites-empty");
  view.loadAll();
  view.star(1);
  view.star(5);
  view.star(view.findId(QStringLiteral("Sony_WH-1000XM4_1.json")));
  EqPresetStore::shared()->add(QStringLiteral("Benim sesim"), manualBands());
  view.press("eq-filter-music");
  view.press("eq-filter-all");
  view.click(4);
  save(view.page.get(), "all");
  view.press("eq-filter-headphones");
  view.search(QStringLiteral("sony wh"));
  view.click(1);
  save(view.page.get(), "headphones");
  view.search(QString());
  view.press("eq-filter-favorites");
  view.click(2);
  save(view.page.get(), "favorites");
  view.menu(3, QStringLiteral("rename"));
  view.page->resize(600, 800);
  save(view.page.get(), "narrow");
  AudioEffectsPage page(&controller);
  page.resize(1700, 900);
  page.showModule("eq32");
  page.show();
  save(&page, "equalizer");
  return 0;
}
}  // namespace

int main(int argc, char *argv[]) {
  QTemporaryDir home;
  qputenv("XDG_DATA_HOME", home.path().toUtf8());
  QApplication app(argc, argv);
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, home.path());
  QCoreApplication::setOrganizationName(QStringLiteral("DaliNiraTest"));
  QCoreApplication::setApplicationName(QStringLiteral("EqPresets"));
  const QStringList arguments = app.arguments();
  if (arguments.value(1) == QLatin1String("--measure")) return measure();
  if (arguments.value(1) == QLatin1String("--shots")) return shots(arguments.value(2));
  testList();
  testApplyAndUndo();
  testComingBack();
  testFavorites();
  testMeasurements();
  testOwnPresets();
  testEqualizerPage();
  testAccess();
  std::cout << (failures ? "FAILED: " : "all passed, failures: ") << failures << std::endl;
  return failures ? 1 : 0;
}
