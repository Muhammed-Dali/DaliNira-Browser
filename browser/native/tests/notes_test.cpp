// Notes (notes/): what is stored and how, the panel, and what is never
// stored; and the rule of simple mode (core/simple_mode.h). No window of the
// browser and no engine: see gecko_browser_window_test --simple-notes for it.
#include "core/simple_mode.h"
#include "i18n/i18n.h"
#include "notes/notes_panel.h"
#include "notes/notes_settings.h"
#include "notes/notes_store.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QToolButton>

#include <cstdlib>
#include <functional>
#include <iostream>

// A failed check ends the test (exit 1), never abort(): no core dump.
#define CHECK(condition)                                                                    \
  do {                                                                                      \
    if (!(condition)) {                                                                     \
      std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #condition << std::endl; \
      std::_Exit(1);                                                                        \
    }                                                                                       \
  } while (false)

using namespace dalinira::notes;
using dalinira::core::SimpleMode;
using dalinira::i18n::I18n;

namespace {
bool waitUntil(const std::function<bool()> &done, int ms = 3000) {
  QElapsedTimer timer;
  timer.start();
  while (!done()) {
    if (timer.elapsed() > ms) return false;
    QApplication::processEvents(QEventLoop::AllEvents, 20);
  }
  return true;
}
QByteArray content(const QString &path) {
  QFile file(path);
  return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
void write(const QString &path, const QByteArray &data) {
  QFile file(path);
  CHECK(file.open(QIODevice::WriteOnly) && file.write(data) == data.size());
}

void testSites() {
  const auto key = [](const char *url) { return NotesStore::siteKey(QUrl(QString::fromLatin1(url))); };
  CHECK(key("https://www.github.com/a/b?c=d#e") == QStringLiteral("github.com"));
  CHECK(key("https://GitHub.com/") == key("http://github.com/other"));
  CHECK(key("https://gist.github.com/") != key("https://github.com/"));
  CHECK(key("http://localhost:8080/") == QStringLiteral("localhost:8080"));
  CHECK(!key("https://user:secret@example.org/").contains(QStringLiteral("secret")));
  for (const char *none : {"dalinira://newtab/", "about:blank", "file:///home/x/a.html", "data:text/html,x", ""})
    CHECK(key(none).isEmpty());
  std::cout << "PASS a site is its host; no page without one has notes of its own" << std::endl;
}

void testStore(const QString &dir) {
  const QString path = dir + QStringLiteral("/notes.json");
  {
    auto store = NotesStore::shared(path);
    CHECK(NotesStore::shared(path) == store);
    CHECK(store->flush() && !QFileInfo::exists(path));  // nothing written: no file
    const QString site = store->add(QStringLiteral("github.com"), QStringLiteral("Çözüm: ışık"));
    store->add({}, QStringLiteral("Süt al"));
    // By itself, without a call.
    CHECK(waitUntil([&] { return QFileInfo::exists(path); }));
    CHECK(QFile::permissions(path) == (QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser));
    store->setText(site, QStringLiteral("Çözüm: ışık açık"));
    store->add(QStringLiteral("example.org"));  // empty: never written
    CHECK(waitUntil([&] { return content(path).contains(QStringLiteral("ışık açık").toUtf8()); }));
    CHECK(!content(path).contains("example.org"));
  }
  {
    NotesStore again(path);  // after a restart
    CHECK(again.notesFor(QStringLiteral("github.com")).size() == 1);
    CHECK(again.notesFor(QStringLiteral("github.com")).first().text == QStringLiteral("Çözüm: ışık açık"));
    CHECK(again.notesFor({}).size() == 1 && again.notesFor(QStringLiteral("example.org")).isEmpty());
    CHECK(again.search(QStringLiteral("SÜT")).size() == 1);
    CHECK(again.search(QStringLiteral("github ışık")).size() == 1 && again.search(QStringLiteral("yok")).isEmpty());
    const QString exported = again.exportText(QStringLiteral("Genel"));
    CHECK(exported.indexOf(QStringLiteral("== Genel ==")) == 0 &&
          exported.indexOf(QStringLiteral("Süt al")) < exported.indexOf(QStringLiteral("== github.com ==")));
    // Delete and undo, also written.
    const QString id = again.notesFor({}).first().id;
    again.remove(id);
    CHECK(again.notesFor({}).isEmpty() && again.canUndoRemove() && again.flush());
    CHECK(!content(path).contains(QStringLiteral("Süt al").toUtf8()));
    CHECK(again.undoRemove() == id && !again.canUndoRemove() && again.flush());
    CHECK(content(path).contains(QStringLiteral("Süt al").toUtf8()));
  }
  std::cout << "PASS notes are kept by themselves, privately, and come back" << std::endl;

  // A damaged file is kept aside; a newer version's is left alone.
  const QString damaged = dir + QStringLiteral("/damaged.json");
  write(damaged, "{\"version\":1,\"notes\":[{\"text\":\"half");
  {
    NotesStore store(damaged);
    CHECK(store.isEmpty());
    store.add({}, QStringLiteral("yeni"));
  }
  const QStringList aside = QDir(dir).entryList({QStringLiteral("damaged.json.damaged-*")});
  CHECK(aside.size() == 1 && content(dir + QLatin1Char('/') + aside.first()).endsWith("half"));
  CHECK(content(damaged).contains("yeni"));
  const QString newer = dir + QStringLiteral("/newer.json");
  write(newer, "{\"version\":99,\"notes\":[]}");
  {
    NotesStore store(newer);
    store.add({}, QStringLiteral("yeni"));
    CHECK(!store.flush() && store.hasError() && !store.isEmpty());
  }
  CHECK(content(newer) == "{\"version\":99,\"notes\":[]}");
  // The disk refuses: said, and the note is still there.
  NotesStore nowhere(dir + QStringLiteral("/missing/notes.json"));
  nowhere.add({}, QStringLiteral("kalır"));
  CHECK(!nowhere.flush() && nowhere.hasError() && nowhere.notesFor({}).size() == 1);
  std::cout << "PASS a file that cannot be read or written is never lost" << std::endl;
}

void testPanel(const QString &dir) {
  const QString path = dir + QStringLiteral("/panel.json");
  auto panel = std::make_unique<NotesPanel>();
  panel->resize(300, 700);
  panel->show();
  const auto editors = [&] { return panel->findChildren<QPlainTextEdit *>(); };
  const auto shownEditors = [&] {
    QList<QPlainTextEdit *> shown;
    for (auto *editor : editors())
      if (editor->isVisibleTo(panel.get())) shown.append(editor);
    return shown;
  };
  const auto button = [&](const char *name) { return panel->findChild<QPushButton *>(QLatin1String(name)); };
  const auto label = [&](const char *name) { return panel->findChild<QLabel *>(QLatin1String(name)); };
  auto kept = NotesStore::shared(path);
  panel->setContext(kept, NotesPanel::Privacy::Kept, QStringLiteral("github.com"));
  CHECK(shownEditors().isEmpty() && label("notesEmpty")->isVisibleTo(panel.get()));
  CHECK(label("notesPasswordHint")->isVisibleTo(panel.get()) &&
        label("notesPasswordHint")->text() == I18n::text(QStringLiteral("notes.no_passwords")));
  CHECK(!label("notesPrivacy")->isVisibleTo(panel.get()));
  button("notesAdd")->click();
  button("notesAdd")->click();  // the empty note is used, not another one
  CHECK(shownEditors().size() == 1);
  shownEditors().first()->setPlainText(QStringLiteral("site notu"));
  button("notesGeneral")->click();
  CHECK(shownEditors().isEmpty());
  button("notesAdd")->click();
  shownEditors().first()->setPlainText(QStringLiteral("genel not"));
  // Rich text arrives as plain text only.
  CHECK(shownEditors().first()->toPlainText() == QStringLiteral("genel not"));
  button("notesSite")->click();
  CHECK(shownEditors().size() == 1 && shownEditors().first()->toPlainText() == QStringLiteral("site notu"));
  // Another site, and back.
  panel->setContext(kept, NotesPanel::Privacy::Kept, QStringLiteral("example.org"));
  CHECK(shownEditors().isEmpty());
  panel->setContext(kept, NotesPanel::Privacy::Kept, QStringLiteral("github.com"));
  CHECK(shownEditors().size() == 1);
  // The search looks in every note.
  auto *search = panel->findChild<QLineEdit *>(QStringLiteral("notesSearch"));
  search->setText(QStringLiteral("genel"));
  CHECK(shownEditors().size() == 1 && shownEditors().first()->toPlainText() == QStringLiteral("genel not"));
  search->clear();
  // Delete and undo.
  shownEditors().first()->parentWidget()->findChild<QToolButton *>(QStringLiteral("noteDelete"))->click();
  CHECK(shownEditors().isEmpty() && button("notesUndo")->isVisibleTo(panel.get()));
  button("notesUndo")->click();
  CHECK(shownEditors().size() == 1 && !button("notesUndo")->isVisibleTo(panel.get()));
  CHECK(panel->exportTo(dir + QStringLiteral("/export.txt")));
  CHECK(content(dir + QStringLiteral("/export.txt")).contains("site notu"));
  // No site (New Tab): general notes only.
  panel->setContext(kept, NotesPanel::Privacy::Kept, {});
  CHECK(!button("notesAdd")->isEnabled() &&
        label("notesEmpty")->text() == I18n::text(QStringLiteral("notes.no_site")));
  std::cout << "PASS the panel's two sections, search, delete, undo and export" << std::endl;

  // A private window and a Tor tab: said, nothing saved is shown, nothing
  // written is saved, nothing exported.
  for (const auto privacy : {NotesPanel::Privacy::PrivateWindow, NotesPanel::Privacy::TorTab}) {
    auto memory = std::make_shared<NotesStore>(QString());
    panel->setContext(memory, privacy, QStringLiteral("github.com"));
    CHECK(label("notesPrivacy")->isVisibleTo(panel.get()));
    CHECK(label("notesPrivacy")->text() ==
          I18n::text(privacy == NotesPanel::Privacy::TorTab ? QStringLiteral("notes.tor_not_kept")
                                                            : QStringLiteral("notes.private_not_kept")));
    for (const char *section : {"notesSite", "notesGeneral"}) {
      button(section)->click();
      CHECK(shownEditors().isEmpty());
    }
    search->setText(QStringLiteral("not"));
    CHECK(shownEditors().isEmpty());
    search->clear();
    button("notesAdd")->click();
    shownEditors().first()->setPlainText(QStringLiteral("gizli-metin"));
    CHECK(!panel->findChild<QToolButton *>(QStringLiteral("notesExport"))->isVisibleTo(panel.get()));
    CHECK(!panel->exportTo(dir + QStringLiteral("/private.txt")));
    CHECK(memory->flush());
  }
  panel->setContext(kept, NotesPanel::Privacy::Kept, QStringLiteral("github.com"));
  CHECK(!label("notesPrivacy")->isVisibleTo(panel.get()));
  panel.reset();
  kept.reset();
  for (const QFileInfo &file : QDir(dir).entryInfoList(QDir::Files | QDir::Hidden))
    CHECK(!content(file.filePath()).contains("gizli-metin"));
  CHECK(content(path).contains("site notu") && content(path).contains("genel not"));
  std::cout << "PASS private and Tor notes are never written; the panel says so" << std::endl;
}

void testSimpleMode() {
  auto &notes = NotesSettings::instance();
  CHECK(!SimpleMode::enabled() && !notes.enabled());  // both off by default
  notes.setEnabled(true);
  int told = 0;
  QObject::connect(&notes, &NotesSettings::enabledChanged, &notes, [&](bool) { ++told; });
  SimpleMode::setEnabled(true);
  CHECK(!notes.enabled() && told == 1);
  CHECK(QSettings().value(QStringLiteral("notes/enabled")).toBool());  // untouched
  // By hand, in simple mode; and the browser ends there (crash): the same.
  notes.setEnabled(true);
  CHECK(notes.enabled() && told == 2);
  SimpleMode::reload();
  CHECK(SimpleMode::enabled() && notes.enabled());
  notes.setEnabled(false);
  CHECK(!notes.enabled() && QSettings().value(QStringLiteral("notes/enabled")).toBool());
  SimpleMode::reload();
  SimpleMode::setEnabled(false);
  CHECK(notes.enabled());
  // Switched on again it starts from "all off".
  SimpleMode::setEnabled(true);
  notes.setEnabled(true);
  SimpleMode::setEnabled(false);
  notes.setEnabled(false);
  SimpleMode::setEnabled(true);
  CHECK(!notes.enabled());
  SimpleMode::setEnabled(false);
  CHECK(!notes.enabled());
  std::cout << "PASS simple mode lies over the settings and never writes them" << std::endl;
}
}  // namespace

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  QTemporaryDir root;
  CHECK(root.isValid());
  for (const auto format : {QSettings::IniFormat, QSettings::NativeFormat})
    QSettings::setPath(format, QSettings::UserScope, root.path() + QStringLiteral("/settings"));
  QSettings::setDefaultFormat(QSettings::IniFormat);
  app.setOrganizationName(QStringLiteral("DaliNiraTest"));
  app.setApplicationName(QStringLiteral("NotesTest"));
  const QString dir = root.path() + QStringLiteral("/notes");
  CHECK(QDir().mkpath(dir));
  testSites();
  testStore(dir);
  testPanel(dir);
  testSimpleMode();
  return 0;
}
