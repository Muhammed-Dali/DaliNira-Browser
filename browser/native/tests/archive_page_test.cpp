// The archive page (dalinira://archive) in real (offscreen) windows: search,
// opening tabs again where they were, deleting, and the ways to reach it. An
// entry leaves the archive only once its tab is in the saved session. No
// engine, no user profile.
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDateEdit>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>

#include "core/workspace_registry.h"
#include "desktop_tabs/tab_strip_widget.h"
#include "i18n/language_manager.h"
#include "settings/archive_page.h"
#include "tab_archive_test_window.h"

using dalinira::ArchivePage;
using dalinira::session::ArchivedTab;
using namespace dalinira::test;

namespace {

const auto kOwnerOnly = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner;
const auto kReadOnly = QFileDevice::ReadOwner | QFileDevice::ExeOwner;

ArchivedTab entry(const char *url, const char *title, int container = 0, const QUuid &workspace = {}) {
  ArchivedTab tab;
  tab.id = QUuid::createUuid();
  tab.url = QUrl(url);
  tab.title = QString::fromUtf8(title);
  tab.containerId = container;
  tab.workspaceId = workspace;
  return tab;
}

void archive(Browser &b, const QVector<ArchivedTab> &tabs, const QDateTime &at = QDateTime::currentDateTimeUtc()) {
  EXPECT(b.archiver->store().addBatch(tabs, at));
}

// The window's archive tab (a closed one is deleted a little later).
ArchivePage *pageIn(const BrowserWindow &window) {
  for (int i = 0; i < window.tabCount(); ++i)
    if (window.tabInfo(i).internalId == QLatin1String("archive"))
      return qobject_cast<ArchivePage *>(window.tabInfo(i).content.data());
  return nullptr;
}

ArchivePage *openPage(Browser &b) {
  b.window->showArchive();
  Browser::settle();
  auto *page = pageIn(*b.window);
  if (!page) {
    ++failures;
    std::cerr << "FAIL no archive page" << std::endl;
  }
  return page;
}

// The addresses the page lists, top to bottom.
QStringList listed(ArchivePage *page) {
  QStringList urls;
  for (auto *row : page->findChildren<QWidget *>("archive-tab")) urls.append(row->property("url").toString());
  return urls;
}

QWidget *row(ArchivePage *page, const char *url) {
  for (auto *found : page->findChildren<QWidget *>("archive-tab"))
    if (found->property("url").toString() == QLatin1String(url)) return found;
  return nullptr;
}

void click(QWidget *parent, const char *name) {
  auto *button = parent ? parent->findChild<QAbstractButton *>(QLatin1String(name)) : nullptr;
  if (!button || !button->isEnabled()) {
    ++failures;
    std::cerr << "FAIL no usable button " << name << std::endl;
    return;
  }
  button->click();
  Browser::settle();
}

// Clicks a button that asks first; answers it. The question, empty if none.
QString clickAndAnswer(QWidget *parent, const char *name, bool yes) {
  QString question;
  QTimer answer;
  QObject::connect(&answer, &QTimer::timeout, [&] {
    auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
    if (!box) return;
    question = box->text() + box->informativeText();
    for (auto *button : box->buttons())
      if ((box->buttonRole(button) != QMessageBox::RejectRole) == yes) {
        // Queued: a timer does not run again inside its own handler.
        QMetaObject::invokeMethod(button, &QAbstractButton::click, Qt::QueuedConnection);
        break;
      }
    answer.stop();
  });
  answer.start(5);
  click(parent, name);
  return question;
}

void search(ArchivePage *page, const char *text) {
  page->findChild<QLineEdit *>("archive-search")->setText(QString::fromUtf8(text));
  QElapsedTimer timer;
  timer.start();
  while (timer.elapsed() < 400) QApplication::processEvents(QEventLoop::AllEvents, 20);
}

QString status(ArchivePage *page) {
  auto *label = page->findChild<QLabel *>("archive-status");
  return label && label->isVisibleTo(page) ? label->text() : QString();
}

QVector<SavedTab> savedTabs(const Browser &b) { return SessionStore(b.directory.path()).load(); }

const SavedTab *saved(const QVector<SavedTab> &tabs, const char *url) {
  for (const auto &tab : tabs)
    if (tab.url == QUrl(url)) return &tab;
  return nullptr;
}

int tabWith(const BrowserWindow &window, const char *url) {
  for (int i = 0; i < window.tabCount(); ++i) {
    const auto &tab = window.tabInfo(i);
    if ((tab.deferredUrl.isValid() ? tab.deferredUrl : tab.url) == QUrl(url)) return i;
  }
  return -1;
}

int openCount(const BrowserWindow &window, const char *url) {
  int count = 0;
  for (int i = 0; i < window.tabCount(); ++i)
    if (window.tabInfo(i).url == QUrl(url)) ++count;
  return count;
}

void listsBatchesNewestFirst() {
  Browser b;
  auto *page = openPage(b);
  REQUIRE(page);
  EXPECT(listed(page).isEmpty());
  EXPECT(page->findChild<QLabel *>("archive-empty")->isVisibleTo(page));
  const QDateTime now = QDateTime::currentDateTimeUtc();
  archive(b, {entry("https://old.example/", "Old")}, now.addDays(-3));
  archive(b, {entry("https://a.example/", "A"), entry("https://b.example/", "B")}, now);
  // The open page follows the archive.
  Browser::settle();
  EXPECT(listed(page) == (QStringList{"https://a.example/", "https://b.example/", "https://old.example/"}));
  EXPECT(page->findChildren<QWidget *>("archive-batch").size() == 2);
  EXPECT(!page->findChild<QLabel *>("archive-empty")->isVisibleTo(page));
  // One page per window.
  const int count = b.window->tabCount();
  b.add("https://shown.example/");
  b.window->showArchive();
  Browser::settle();
  EXPECT(b.window->tabCount() == count + 1);
  EXPECT(b.window->findChildren<ArchivePage *>().size() == 1);
  EXPECT(b.window->tabInfo(b.window->tabStrip()->currentIndex()).internalId == "archive");
}

void searchesTitleAddressAndDate() {
  Browser b;
  const QDateTime now = QDateTime::currentDateTimeUtc();
  archive(b, {entry("https://news.example/today", "Haberler"), entry("https://shop.example/", "Işıklı lamba")}, now);
  archive(b, {entry("https://week.example/", "Hafta")}, now.addDays(-5));
  archive(b, {entry("https://old.example/", "Eski")}, now.addDays(-90));
  auto *page = openPage(b);
  REQUIRE(page);
  search(page, "ışıklı");
  EXPECT(listed(page) == QStringList{"https://shop.example/"});
  search(page, "news.example");
  EXPECT(listed(page) == QStringList{"https://news.example/today"});
  search(page, "nothing like this");
  EXPECT(listed(page).isEmpty());
  EXPECT(page->findChild<QLabel *>("archive-empty")->isVisibleTo(page));
  search(page, "");
  EXPECT(listed(page).size() == 4);

  auto *dates = page->findChild<QComboBox *>("archive-date");
  auto *from = page->findChild<QDateEdit *>("archive-from"), *to = page->findChild<QDateEdit *>("archive-to");
  REQUIRE(dates && from && to);
  EXPECT(!from->isVisibleTo(page));
  const auto choose = [&](const char *range) {
    dates->setCurrentIndex(dates->findData(QLatin1String(range)));
    Browser::settle();
  };
  choose("today");
  EXPECT(listed(page).size() == 2);
  choose("week");
  EXPECT(listed(page).size() == 3);
  choose("custom");
  EXPECT(from->isVisibleTo(page) && to->isVisibleTo(page));
  // Both days are included, in local time.
  const QDate old = now.addDays(-90).toLocalTime().date();
  from->setDate(old);
  to->setDate(old);
  Browser::settle();
  EXPECT(listed(page) == QStringList{"https://old.example/"});
  // Given the wrong way round, the same days are meant.
  from->setDate(now.toLocalTime().date());
  Browser::settle();
  EXPECT(listed(page).size() == 4);
  choose("all");
  EXPECT(listed(page).size() == 4);
}

void opensOneTabWhereItWas() {
  Browser b;
  archive(b, {entry("https://a.example/page", "Page A", 7), entry("https://b.example/", "B")});
  auto *page = openPage(b);
  REQUIRE(page);
  click(row(page, "https://a.example/page"), "archive-open");
  const int index = tabWith(*b.window, "https://a.example/page");
  REQUIRE(index >= 0);
  EXPECT(index == b.window->tabStrip()->currentIndex());
  EXPECT(b.window->tabContainerId(index) == 7);
  auto *view = b.view(b.window->tabInfo(index).id);
  EXPECT(view->navigations == QList<QUrl>{QUrl("https://a.example/page")});
  EXPECT(b.archived() == QStringList{"https://b.example/"});
  EXPECT(listed(page) == QStringList{"https://b.example/"});
  const auto session = savedTabs(b);
  const auto *stored = saved(session, "https://a.example/page");
  REQUIRE(stored);
  EXPECT(stored->containerId == 7 && stored->title == "Page A");
}

void opensABatchWithoutLoadingIt() {
  Browser b;
  archive(b, {entry("https://a.example/", "A"), entry("https://b.example/", "B", 3)});
  archive(b, {entry("https://other.example/", "Other")}, QDateTime::currentDateTimeUtc().addDays(-1));
  auto *page = openPage(b);
  REQUIRE(page);
  const int shown = b.window->tabStrip()->currentIndex();
  click(page->findChildren<QWidget *>("archive-batch").first(), "archive-open-batch");
  EXPECT(b.window->tabStrip()->currentIndex() == shown);
  const int a = tabWith(*b.window, "https://a.example/"), second = tabWith(*b.window, "https://b.example/");
  REQUIRE(a >= 0 && second >= 0);
  EXPECT(b.window->tabInfo(a).title == "A");
  EXPECT(b.window->tabContainerId(second) == 3);
  auto *view = b.view(b.window->tabInfo(a).id);
  EXPECT(view->navigations.isEmpty());
  EXPECT(b.archived() == QStringList{"https://other.example/"});
  EXPECT(status(page).contains(QLatin1Char('2')));
  search(page, "other");
  EXPECT(status(page).isEmpty());
  EXPECT(saved(savedTabs(b), "https://a.example/") && saved(savedTabs(b), "https://b.example/"));
  b.window->switchTab(a);
  EXPECT(view->navigations == QList<QUrl>{QUrl("https://a.example/")});
  // Not archived again at once: it counts as used now.
  b.window->switchTab(shown);
  EXPECT(!b.look());
}

// A search narrows what "open all" and "delete all" act on.
void batchButtonsMeanWhatIsShown() {
  Browser b;
  archive(b, {entry("https://a.example/", "one"), entry("https://b.example/", "one"), entry("https://c.example/", "two")});
  auto *page = openPage(b);
  REQUIRE(page);
  search(page, "one");
  click(page, "archive-open-batch");
  EXPECT(b.archived() == QStringList{"https://c.example/"});
  EXPECT(tabWith(*b.window, "https://c.example/") < 0);
  archive(b, {entry("https://d.example/", "one"), entry("https://e.example/", "one"), entry("https://f.example/", "two")});
  Browser::settle();
  EXPECT(listed(page) == (QStringList{"https://d.example/", "https://e.example/"}));
  EXPECT(clickAndAnswer(page, "archive-delete-all", true).contains(QLatin1Char('2')));
  EXPECT(b.archived() == (QStringList{"https://c.example/", "https://f.example/"}));
}

void opensInItsWorkspace() {
  Browser b;
  auto *registry = b.profile.workspaces();
  const auto work = registry->add("Work", "", "blue", 5);
  registry->setEnabled(true);
  Browser::settle();
  REQUIRE(work);
  const QUuid first = registry->first().id;
  archive(b, {entry("https://work.example/", "Work", 0, work->id), entry("https://more.example/", "More", 0, work->id)});
  archive(b, {entry("https://gone.example/", "Gone", 0, QUuid::createUuid())}, QDateTime::currentDateTimeUtc().addDays(-1));
  auto *page = openPage(b);
  REQUIRE(page);
  EXPECT(b.window->activeWorkspace() == first);
  click(page->findChildren<QWidget *>("archive-batch").first(), "archive-open-batch");
  const int more = tabWith(*b.window, "https://more.example/");
  REQUIRE(more >= 0);
  EXPECT(b.window->tabWorkspace(more) == work->id);
  // Its own container (none), not the workspace's default one.
  EXPECT(b.window->tabContainerId(more) == 0);
  EXPECT(b.window->activeWorkspace() == first);
  EXPECT(b.window->tabStrip()->isTabHidden(more));
  const auto session = savedTabs(b);
  const auto *stored = saved(session, "https://more.example/");
  EXPECT(stored && stored->workspaceId == work->id);
  // A deleted workspace: the first one. Shown at once, with its workspace.
  b.window->switchWorkspace(work->id);
  b.window->showArchive();
  Browser::settle();
  click(row(page, "https://gone.example/"), "archive-open");
  const int gone = tabWith(*b.window, "https://gone.example/");
  REQUIRE(gone >= 0);
  EXPECT(b.window->tabWorkspace(gone) == first);
  EXPECT(b.window->activeWorkspace() == first);
  EXPECT(b.window->tabStrip()->currentIndex() == gone);
}

void refusedTabStaysArchived() {
  Browser b;
  archive(b, {entry("https://a.example/", "A"), entry("https://b.example/", "B")});
  auto *page = openPage(b);
  REQUIRE(page);
  auto *backend = static_cast<RecordingBackend *>(dalinira::engine::EngineBackend::instance());
  backend->viewsLeft = 0;
  click(row(page, "https://a.example/"), "archive-open");
  EXPECT(tabWith(*b.window, "https://a.example/") < 0);
  EXPECT(b.archived().size() == 2 && listed(page).size() == 2);
  EXPECT(!status(page).isEmpty());
  // Only the ones that opened leave.
  backend->viewsLeft = 1;
  click(page, "archive-open-batch");
  backend->viewsLeft = -1;
  EXPECT(b.archived() == QStringList{"https://b.example/"});
  EXPECT(tabWith(*b.window, "https://a.example/") >= 0 && tabWith(*b.window, "https://b.example/") < 0);
  EXPECT(status(page).contains(QLatin1Char('1')));
}

void unsavedSessionKeepsTheEntry() {
  Browser b;
  archive(b, {entry("https://a.example/", "A")});
  auto *page = openPage(b);
  REQUIRE(page);
  const QString folder = QFileInfo(b.sessions.sessionFilePath()).path();
  QDir().mkpath(folder);
  QFile::setPermissions(folder, kReadOnly);
  click(row(page, "https://a.example/"), "archive-open");
  QFile::setPermissions(folder, kOwnerOnly);
  EXPECT(tabWith(*b.window, "https://a.example/") < 0);
  EXPECT(b.archived() == QStringList{"https://a.example/"});
  EXPECT(!status(page).isEmpty());
  EXPECT(b.window->tabInfo(b.window->tabStrip()->currentIndex()).internalId == "archive");
  click(row(page, "https://a.example/"), "archive-open");
  EXPECT(openCount(*b.window, "https://a.example/") == 1 && b.archived().isEmpty());
}

void unwritableArchiveSaysSo() {
  Browser b;
  archive(b, {entry("https://a.example/", "A"), entry("https://b.example/", "B")});
  auto *page = openPage(b);
  REQUIRE(page);
  const QString folder = QFileInfo(b.archiver->store().filePath()).path();
  QFile::setPermissions(folder, kReadOnly);
  click(row(page, "https://b.example/"), "archive-delete");
  EXPECT(b.archived().size() == 2 && listed(page).size() == 2);
  const QString notDeleted = status(page);
  EXPECT(!notDeleted.isEmpty());
  click(page, "archive-open-batch");
  QFile::setPermissions(folder, kOwnerOnly);
  // The tabs are open; the page says the entries are still there.
  EXPECT(tabWith(*b.window, "https://a.example/") >= 0);
  EXPECT(b.archived().size() == 2);
  EXPECT(!status(page).isEmpty() && status(page) != notDeleted);
}

// Another window's session is not lost to the reopened tab.
void secondWindowKeepsTheSavedSession() {
  Browser b;
  b.add("https://first.example/");
  b.window->saveSessionNow();
  auto second = Browser::open(b.services);
  archive(b, {entry("https://a.example/", "A", 4)});
  second->showArchive();
  Browser::settle();
  auto *page = pageIn(*second);
  REQUIRE(page);
  click(row(page, "https://a.example/"), "archive-open");
  EXPECT(tabWith(*second, "https://a.example/") >= 0 && tabWith(*b.window, "https://a.example/") < 0);
  EXPECT(b.archived().isEmpty());
  const auto session = savedTabs(b);
  EXPECT(saved(session, "https://first.example/"));
  const auto *stored = saved(session, "https://a.example/");
  EXPECT(stored && stored->containerId == 4);
  int active = 0;
  for (const auto &tab : session) active += tab.active;
  EXPECT(active <= 1);
}

// The page dragged to another window works for that one.
void pageFollowsItsWindow() {
  Browser b;
  b.add("https://first.example/");
  archive(b, {entry("https://a.example/", "A")});
  auto *page = openPage(b);
  REQUIRE(page);
  auto second = Browser::open(b.services);
  Browser::addTo(*second, "https://second.example/");
  EXPECT(b.window->transferTabTo(b.window->tabInfo(b.window->tabStrip()->currentIndex()).id, second.get(), -1));
  Browser::settle();
  REQUIRE(pageIn(*second) == page);
  click(row(page, "https://a.example/"), "archive-open");
  EXPECT(tabWith(*second, "https://a.example/") >= 0 && tabWith(*b.window, "https://a.example/") < 0);
}

// Two windows show the same entry: it opens once.
void anEntryOpensOnce() {
  Browser b;
  const auto tab = entry("https://a.example/", "A");
  archive(b, {tab});
  EXPECT(b.window->reopenArchivedTabs({tab.id}, false).opened == 1);
  EXPECT(b.window->reopenArchivedTabs({tab.id}, false).opened == 0);
  EXPECT(openCount(*b.window, "https://a.example/") == 1);
}

void askedBeforeOpeningWithoutItsContainer() {
  ArchivePage::Hooks hooks;
  QSet<QUuid> opened;
  Browser b;
  hooks.container = [](int id) { return ArchivePage::Container{id == 4 ? QString("Work") : QString(), id != 4}; };
  hooks.reopen = [&opened](const QSet<QUuid> &ids, bool) {
    opened = ids;
    return dalinira::ReopenedTabs{int(ids.size()), 0, true};
  };
  const auto gone = entry("https://gone.example/", "Gone", 9), work = entry("https://work.example/", "Work", 4);
  archive(b, {gone, work});
  ArchivePage page(b.archiver.get(), hooks);
  page.show();
  Browser::settle();
  EXPECT(clickAndAnswer(row(&page, "https://work.example/"), "archive-open", true).isEmpty());
  EXPECT(opened == QSet<QUuid>{work.id});
  opened.clear();
  EXPECT(!clickAndAnswer(row(&page, "https://gone.example/"), "archive-open", false).isEmpty());
  EXPECT(opened.isEmpty());
  // "No" leaves out only the tabs whose container is gone.
  clickAndAnswer(&page, "archive-open-batch", false);
  EXPECT(opened == QSet<QUuid>{work.id});
  clickAndAnswer(&page, "archive-open-batch", true);
  EXPECT(opened == (QSet<QUuid>{gone.id, work.id}));
}

void deletingAsksWhenItIsMany() {
  Browser b;
  const QDateTime now = QDateTime::currentDateTimeUtc();
  archive(b, {entry("https://a.example/", "A"), entry("https://b.example/", "B"), entry("https://c.example/", "C")}, now);
  archive(b, {entry("https://alone.example/", "Alone")}, now.addDays(-1));
  archive(b, {entry("https://d.example/", "D")}, now.addDays(-2));
  auto *page = openPage(b);
  REQUIRE(page);
  // One tab goes at once.
  EXPECT(clickAndAnswer(row(page, "https://c.example/"), "archive-delete", true).isEmpty());
  EXPECT(b.archived().size() == 4);
  const auto batch = [&](int i) { return page->findChildren<QWidget *>("archive-batch").at(i); };
  EXPECT(clickAndAnswer(batch(0), "archive-delete-batch", false).contains(QLatin1Char('2')));
  EXPECT(b.archived().size() == 4);
  EXPECT(clickAndAnswer(batch(0), "archive-delete-batch", true).contains(QLatin1Char('2')));
  EXPECT(b.archived() == (QStringList{"https://alone.example/", "https://d.example/"}));
  EXPECT(clickAndAnswer(batch(0), "archive-delete-batch", true).isEmpty());
  EXPECT(b.archived() == QStringList{"https://d.example/"});
  // "Everything" always asks.
  EXPECT(!clickAndAnswer(page, "archive-delete-all", false).isEmpty());
  EXPECT(b.archived().size() == 1);
  clickAndAnswer(page, "archive-delete-all", true);
  EXPECT(b.archived().isEmpty() && listed(page).isEmpty());
  EXPECT(!page->findChild<QAbstractButton *>("archive-delete-all")->isEnabled());
}

void damagedAndUnreadableArchives() {
  Browser b;
  archive(b, {entry("https://a.example/", "A")});
  const QString path = b.archiver->store().filePath();
  const auto write = [&](const QByteArray &data) {
    QFile file(path);
    EXPECT(file.open(QIODevice::WriteOnly) && file.write(data) == data.size());
  };
  write("{broken");
  b.start();
  const QString copy = b.archiver->store().damagedFilePath();
  EXPECT(!copy.isEmpty());
  {
    ArchivePage page(b.archiver.get(), {});
    page.show();
    Browser::settle();
    auto *notice = page.findChild<QLabel *>("archive-problem");
    REQUIRE(notice);
    EXPECT(notice->isVisibleTo(&page) && notice->text().contains(copy));
    // Deleting everything takes the copy too, and says so.
    archive(b, {entry("https://b.example/", "B")});
    Browser::settle();
    clickAndAnswer(&page, "archive-delete-all", true);
    EXPECT(!QFile::exists(copy) && !notice->isVisibleTo(&page));
  }
  QDir().mkpath(QFileInfo(path).path());
  write("{\"version\":99,\"batches\":[]}");
  b.start();
  ArchivePage page(b.archiver.get(), {});
  page.show();
  Browser::settle();
  EXPECT(page.findChild<QLabel *>("archive-problem")->isVisibleTo(&page));
  EXPECT(!page.findChild<QLabel *>("archive-empty")->isVisibleTo(&page));
  EXPECT(!page.findChild<QAbstractButton *>("archive-delete-all")->isEnabled());
}

// Hundreds of tabs: the page shows the first ones and offers the rest.
void longArchives() {
  Browser b;
  const QDateTime now = QDateTime::currentDateTimeUtc();
  for (int i = 0; i < 300; ++i)
    archive(b, {entry(qPrintable(QString("https://n%1.example/").arg(i)), "N")}, now.addSecs(-60 * i));
  auto *page = openPage(b);
  REQUIRE(page);
  const auto first = listed(page).size();
  EXPECT(first >= 100 && first < 300);
  search(page, "n299.example");
  EXPECT(listed(page) == QStringList{"https://n299.example/"});
  search(page, "");
  click(page, "archive-more");
  EXPECT(listed(page).size() > first);
}

QAction *menuAction(Browser &b, bool trigger) {
  QAction *found = nullptr;
  QTimer::singleShot(0, b.window.get(), [&] {
    auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
    if (!menu) return;
    found = menu->findChild<QAction *>("archivePageAction");
    if (found && trigger) found->trigger();
    menu->close();
  });
  b.window->showMainMenu();
  Browser::settle();
  return found;
}

void reachedFromMenuAddressAndNotice() {
  Browser b;
  b.window->toggleTabPin(b.at(b.add("https://pinned.example/")));
  EXPECT(menuAction(b, true));
  EXPECT(pageIn(*b.window));
  b.window->closeTab(b.window->tabStrip()->currentIndex());
  Browser::settle();
  EXPECT(!pageIn(*b.window));
  b.window->addNewTab(QUrl("dalinira://archive"));
  Browser::settle();
  EXPECT(pageIn(*b.window));
  b.window->closeTab(b.window->tabStrip()->currentIndex());
  Browser::settle();

  const auto a = b.add("https://a.example/");
  b.add("https://shown.example/");
  b.pass(8 * kDay);
  auto *notice = b.look();
  REQUIRE(notice);
  auto *open = notice->findChild<QPushButton *>("tab-archive-open");
  REQUIRE(open);
  EXPECT(!open->isVisibleTo(notice));
  b.press("tab-archive-accept");
  EXPECT(!b.isOpen(a));
  EXPECT(open->isVisibleTo(notice));
  b.press("tab-archive-open");
  auto *page = pageIn(*b.window);
  REQUIRE(page);
  EXPECT(listed(page) == QStringList{"https://a.example/"});
  EXPECT(b.window->tabInfo(b.window->tabStrip()->currentIndex()).internalId == "archive");
  EXPECT(!b.archiver->notice());

  // Nothing was archived: there is nothing to open.
  const auto c = b.add("https://c.example/");
  b.add("https://last.example/");
  b.pass(9 * kDay);
  notice = b.look();
  REQUIRE(notice);
  for (int i = 0; i < b.window->tabCount(); ++i)
    if (auto *view = dynamic_cast<RecordingView *>(b.window->tabInfo(i).engineView.data())) view->mediaInUse = true;
  b.press("tab-archive-accept");
  EXPECT(b.isOpen(c));
  EXPECT(!notice->findChild<QPushButton *>("tab-archive-open")->isVisibleTo(notice));
}

void privateWindowsHaveNoArchive() {
  Browser b;
  archive(b, {entry("https://a.example/", "A")});
  QTemporaryDir directory;
  BrowserProfileService secretProfile(directory.path(), nullptr, nullptr, true);
  BrowserServices secret = b.services;
  secret.profileService = &secretProfile;
  b.window = Browser::open(secret);
  EXPECT(!menuAction(b, false));
  b.window->showArchive();
  b.window->addNewTab(QUrl("dalinira://archive"));
  Browser::settle();
  EXPECT(!pageIn(*b.window));
  EXPECT(b.window->reopenArchivedTabs({b.archiver->store().batches().first().tabs.first().id}, true).opened == 0);
  EXPECT(b.archived().size() == 1);
}

void followsTheLanguage() {
  Browser b;
  archive(b, {entry("https://a.example/", "A"), entry("https://b.example/", "B")});
  auto *page = openPage(b);
  REQUIRE(page);
  auto &languages = dalinira::i18n::LanguageManager::instance();
  const QString before = languages.activeLanguageCode();
  const auto text = [page] { return page->findChild<QAbstractButton *>("archive-open-batch")->text(); };
  const auto title = [&b] { return b.window->tabInfo(b.window->tabStrip()->currentIndex()).title; };
  languages.setLanguagePreference(QStringLiteral("en"));
  Browser::settle();
  const QString english = text(), englishTitle = title();
  languages.setLanguagePreference(QStringLiteral("tr"));
  Browser::settle();
  EXPECT(text() != english && title() != englishTitle);
  languages.setLanguagePreference(before);
  Browser::settle();
}

}  // namespace

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  ScopedRecordingBackend backend;
  QSettings().setValue(QStringLiteral("browser/layout"), QStringLiteral("classic"));
  listsBatchesNewestFirst();
  searchesTitleAddressAndDate();
  opensOneTabWhereItWas();
  opensABatchWithoutLoadingIt();
  batchButtonsMeanWhatIsShown();
  opensInItsWorkspace();
  refusedTabStaysArchived();
  unsavedSessionKeepsTheEntry();
  unwritableArchiveSaysSo();
  secondWindowKeepsTheSavedSession();
  pageFollowsItsWindow();
  anEntryOpensOnce();
  askedBeforeOpeningWithoutItsContainer();
  deletingAsksWhenItIsMany();
  damagedAndUnreadableArchives();
  longArchives();
  reachedFromMenuAddressAndNotice();
  privateWindowsHaveNoArchive();
  followsTheLanguage();
  std::cout << failures << " failed checks" << std::endl;
  return failures == 0 ? 0 : 1;
}
