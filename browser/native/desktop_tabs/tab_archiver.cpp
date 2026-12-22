#include "desktop_tabs/tab_archiver.h"

#include <QApplication>
#include <QDebug>
#include <QHash>
#include <QSettings>

#include <algorithm>
#include <memory>

#include "browser_window.h"
#include "core/browser_profile_service.h"
#include "desktop_tabs/tab_manager.h"
#include "desktop_tabs/tab_performance_manager.h"
#include "i18n/i18n.h"

namespace dalinira {
namespace {

using i18n::I18n;

constexpr qint64 kMinuteMs = 60LL * 1000;
constexpr qint64 kDayMs = 24LL * 60 * kMinuteMs;
constexpr int kDefaultDays = 7;
constexpr int kDoneShownMs = 10000;

QString enabledKey() { return QStringLiteral("tabArchive/enabled"); }
QString daysKey() { return QStringLiteral("tabArchive/days"); }
QString keepSitesKey() { return QStringLiteral("tabArchive/keepSites"); }
QString askAgainKey() { return QStringLiteral("tabArchive/askAgainAt"); }

}  // namespace

TabArchiver::Timing TabArchiver::Timing::fromEnvironment() {
  Timing timing;
  const int minutes = qEnvironmentVariableIntValue("DALINIRA_TAB_ARCHIVE_TEST_MINUTES");
  if (minutes < 1 || minutes > 60) return timing;
  timing.unusedAfterMs = timing.askAgainMs = timing.noticeMs = timing.gatherMs = minutes * kMinuteMs;
  timing.settleMs = kMinuteMs / 2;
  timing.checkEveryMs = kMinuteMs / 6;
  return timing;
}

TabArchiver::TabArchiver(BrowserProfileService *profile, TabManager *tabs, Timing timing,
                         std::function<QDateTime()> now, QObject *parent)
    : QObject(parent), profile_(profile), tabs_(tabs), timing_(timing), now_(std::move(now)),
      store_(profile->dataDirectory()) {
  store_.changed = [this] { emit archiveChanged(); };
  connect(&timer_, &QTimer::timeout, this, &TabArchiver::check);
  timer_.start(static_cast<int>(timing_.checkEveryMs));
}

TabArchiver::~TabArchiver() { delete notice_; }

const QList<int> &TabArchiver::dayChoices() {
  static const QList<int> choices{1, 3, 7, 14, 30};
  return choices;
}

bool TabArchiver::enabled() const { return QSettings().value(enabledKey(), false).toBool(); }

void TabArchiver::setEnabled(bool enabled) {
  if (enabled == this->enabled()) return;
  QSettings settings;
  settings.setValue(enabledKey(), enabled);
  settings.remove(askAgainKey());
  if (!enabled) closeNotice();
  emit settingsChanged();
}

int TabArchiver::days() const {
  const int days = QSettings().value(daysKey(), kDefaultDays).toInt();
  return dayChoices().contains(days) ? days : kDefaultDays;
}

void TabArchiver::setDays(int days) {
  if (!dayChoices().contains(days) || days == this->days()) return;
  QSettings().setValue(daysKey(), days);
  emit settingsChanged();
}

QStringList TabArchiver::keepSites() const { return QSettings().value(keepSitesKey()).toStringList(); }

void TabArchiver::setKeepSites(const QStringList &sites) {
  if (sites == keepSites()) return;
  QSettings().setValue(keepSitesKey(), sites);
  emit settingsChanged();
}

TabArchiveRules TabArchiver::rules() const {
  TabArchiveRules rules;
  rules.unusedAfterMs = timing_.unusedAfterMs > 0 ? timing_.unusedAfterMs : days() * kDayMs;
  rules.keepSites = keepSites();
  rules.settleMs = timing_.settleMs;
  return rules;
}

void TabArchiver::askPages(const QSet<QUuid> &tabs, std::function<void()> then) {
  askingPages_ = true;
  const quint64 round = ++askRound_;
  const auto left = std::make_shared<qsizetype>(tabs.size() + 1);
  const std::function<void()> answered = [self = QPointer<TabArchiver>(this), left, round, then = std::move(then)] {
    if (--*left > 0 || !self || self->askRound_ != round) return;
    self->askingPages_ = false;
    then();
  };
  for (const QUuid &tab : tabs) {
    if (tabs_) tabs_->performanceManager()->checkUnsavedInput(tab, answered);
    else answered();
  }
  answered();
}

void TabArchiver::look(const std::optional<QSet<QUuid>> &asked) {
  if (askingPages_) return;
  const bool mayAsk = mayAskNow();
  const bool asking = notice_ && notice_->isAsking();
  // Off; just woken up; or the clock changed: not now, and no day is lost.
  if (!profile_ || !tabs_ || !enabled() || !tabs_->usage().settled(timing_.settleMs)) {
    if (asking && !(enabled() && notice_->isChoosing())) closeNotice();
    return;
  }

  const TabArchiveRules rules = this->rules();
  QVector<TabArchiveNotice::Tab> unused;
  const QSet<QUuid> shown = asking ? notice_->tabs() : QSet<QUuid>();
  QSet<QUuid> toAsk;
  bool moreSoon = false;    // others become due within the gathering time
  qint64 longestDueMs = 0;  // how long the first of the due tabs has been due
  for (BrowserWindow *window : BrowserWindow::archiveWindows(profile_)) {
    for (int i = 0; i < window->tabCount(); ++i) {
      const BrowserTabInfo &tab = window->tabInfo(i);
      KeepOpenReasons reasons = window->reasonsToKeepTabOpen(i, rules);
      const auto *performance = tabs_->performanceManager();
      const qint64 dueForMs = tabs_->unusedMs(tab.uuid) - rules.unusedAfterMs;
      const bool unknownInput = !tab.deferredUrl.isValid() && !performance->unsavedInput(tab.uuid);
      // An answer from before sleep counts; a sleeping page is not woken. Any
      // other page answers now, before its tab is offered.
      const bool askable = !tab.deferredUrl.isValid() && !performance->isTabFrozen(tab.uuid) &&
                           !performance->isTabDiscarded(tab.uuid);
      if (askable && !shown.contains(tab.uuid) && !(asked && asked->contains(tab.uuid)) &&
          (!reasons || (unknownInput && reasons == KeepOpenReason::UnsavedInput))) {
        if (!asked) {
          toAsk.insert(tab.uuid);
          longestDueMs = std::max(longestDueMs, dueForMs);
        }
        continue;
      }
      if (!reasons) {
        unused.append({tab.uuid, tab.title, tab.deferredUrl.isValid() ? tab.deferredUrl : tab.url, tab.icon});
        longestDueMs = std::max(longestDueMs, dueForMs);
      } else if (dueForMs < 0 && dueForMs >= -timing_.gatherMs) {
        // Typed input that is not known yet is asked about once the tab is due.
        reasons.setFlag(KeepOpenReason::RecentlyUsed, false);
        if (unknownInput) reasons.setFlag(KeepOpenReason::UnsavedInput, false);
        if (!reasons) moreSoon = true;
      }
    }
  }

  if (asking) {
    if (notice_->isChoosing()) {
      // Open for as long as the user needs, then the full time again. Only
      // tabs that are gone leave; archiveChosen() checks the others.
      askedAt_ = now_();
      for (const QUuid &id : notice_->tabs())
        if (!tabs_->record(id)) notice_->removeTab(id);
      if (notice_->tabs().isEmpty()) closeNotice();
      return;
    }
    if (askedAt_.msecsTo(now_()) >= timing_.noticeMs) {
      closeNotice();
      askLater();
      return;
    }
    for (const QUuid &id : notice_->tabs())
      if (std::none_of(unused.cbegin(), unused.cend(), [&id](const auto &tab) { return tab.id == id; }))
        notice_->removeTab(id);
    // Tabs that became due since join, but never under the user's hand: nobody
    // confirms a number they have not seen.
    if (!notice_->isInHand()) {
      for (const auto &tab : std::as_const(unused))
        if (!shown.contains(tab.id)) notice_->addTab(tab);
    }
    if (notice_->tabs().isEmpty()) closeNotice();
    else if (!toAsk.isEmpty()) askPages(toAsk, [this, toAsk] { look(toAsk); });
    return;
  }
  if (!mayAsk) return;
  // One question for all: wait a little for tabs that are nearly due.
  if (moreSoon && longestDueMs < timing_.gatherMs) return;
  if (!toAsk.isEmpty()) askPages(toAsk, [this, toAsk] { look(toAsk); });
  else if (!unused.isEmpty()) ask(unused);
}

void TabArchiver::ask(const QVector<TabArchiveNotice::Tab> &tabs) {
  BrowserWindow *host = nullptr;
  for (BrowserWindow *window : BrowserWindow::archiveWindows(profile_)) {
    if (!window->isVisible() || window->isMinimized() || window->isFullScreen()) continue;
    if (!host || window == QApplication::activeWindow()) host = window;
  }
  if (!host) return;  // asked at a later check
  closeNotice();
  notice_ = new TabArchiveNotice(tabs, host);
  askedAt_ = now_();
  askLater();  // once a day, however this one ends
  connect(notice_, &TabArchiveNotice::archiveRequested, this, &TabArchiver::archiveChosen);
  connect(notice_, &TabArchiveNotice::laterRequested, this, [this] {
    closeNotice();
    askLater();
  });
  connect(notice_, &TabArchiveNotice::cancelRequested, this, [this] {
    markUsed(notice_->tabs());
    closeNotice();
    askLater();
  });
  connect(notice_, &TabArchiveNotice::pinRequested, this, [this](const QUuid &id) {
    for (BrowserWindow *window : BrowserWindow::archiveWindows(profile_))
      for (int i = 0; i < window->tabCount(); ++i)
        if (window->tabInfo(i).uuid == id) {
          if (!window->tabInfo(i).isPinned) window->toggleTabPin(i);
          break;  // pinning moves the tab
        }
    notice_->removeTab(id);
    if (notice_->tabs().isEmpty()) closeNotice();
  });
  connect(notice_, &TabArchiveNotice::dismissed, this, &TabArchiver::closeNotice);
  connect(notice_, &TabArchiveNotice::openArchiveRequested, this, [this, window = QPointer<BrowserWindow>(host)] {
    closeNotice();
    if (window) window->showArchive();
  });
  host->showArchiveNotice(notice_);
}

void TabArchiver::archiveChosen() {
  if (!notice_ || !profile_ || !tabs_) return;
  const QSet<QUuid> chosen = notice_->chosen();
  markUsed(notice_->tabs() - chosen);  // kept on purpose
  askLater();
  // The pages are asked again: the answers may be as old as the question.
  notice_->setEnabled(false);
  askPages(chosen, [this, chosen, notice = notice_] {
    if (!notice || notice != notice_) return;  // turned off or closed meanwhile
    notice->setEnabled(true);
    archive(chosen);
  });
}

void TabArchiver::archive(const QSet<QUuid> &chosen) {
  if (!notice_ || !profile_ || !tabs_) return;
  // A tab may have been used since. The user confirmed, so only the hold after
  // a wake-up no longer matters.
  const TabArchiveRules rules = this->rules();
  QHash<QUuid, QPair<QPointer<BrowserWindow>, uint64_t>> places;
  QVector<session::ArchivedTab> leaving;
  for (BrowserWindow *window : BrowserWindow::archiveWindows(profile_)) {
    for (int i = 0; i < window->tabCount(); ++i) {
      const BrowserTabInfo &tab = window->tabInfo(i);
      if (!chosen.contains(tab.uuid)) continue;
      KeepOpenReasons reasons = window->reasonsToKeepTabOpen(i, rules);
      reasons.setFlag(KeepOpenReason::NotSettled, false);
      if (reasons) continue;
      session::ArchivedTab entry;
      entry.id = tab.uuid;
      entry.url = tab.deferredUrl.isValid() ? tab.deferredUrl : tab.engineView->url();
      entry.title = tab.title;
      entry.lastUsedAt = tabs_->usage().toSave(tab.uuid).lastUsedAt;
      entry.containerId = window->tabContainerId(i);
      entry.workspaceId = window->tabWorkspace(i);
      leaving.append(entry);
      places.insert(tab.uuid, {window, tab.id});
    }
  }

  auto closed = std::make_shared<qsizetype>(0);
  const auto result = [closed] {
    return *closed > 0 ? I18n::text(QStringLiteral("tab_archive.done")).arg(*closed)
                       : I18n::text(QStringLiteral("tab_archive.kept_open"));
  };
  if (leaving.isEmpty()) {
    notice_->showResult(result);
    return;
  }
  QString error;
  const auto batch = store_.addBatch(leaving, now_(), &error);
  if (!batch) {
    qWarning().noquote() << "Tab archive:" << error;
    notice_->showResult([] { return I18n::text(QStringLiteral("tab_archive.failed")); });
    return;
  }
  // On disk: now the tabs close. A page may still refuse; its entry goes.
  *closed = batch->tabs.size();
  const QPointer<TabArchiveNotice> notice = notice_;
  notice->showResult(result, true);
  auto *hide = new QTimer(notice);
  connect(hide, &QTimer::timeout, notice, [notice, closed] {
    if (*closed > 0 && !notice->isInHand()) notice->deleteLater();
  });
  hide->start(kDoneShownMs);
  for (const session::ArchivedTab &tab : batch->tabs) {
    const auto [window, tabId] = places.value(tab.id);
    if (!window) continue;
    window->closeArchivedTab(tabId, [self = QPointer<TabArchiver>(this), notice, closed, result, id = tab.id](bool gone) {
      if (gone || !self) return;
      QString problem;
      if (!self->store_.removeTabs({id}, &problem)) qWarning().noquote() << "Tab archive:" << problem;
      --*closed;
      if (notice) notice->showResult(result, *closed > 0);
    });
  }
}

void TabArchiver::closeNotice() {
  if (!notice_) return;
  notice_->hide();
  notice_->deleteLater();  // it may be the sender
  notice_.clear();
}

void TabArchiver::askLater() {
  QSettings().setValue(askAgainKey(), now_().toUTC().addMSecs(timing_.askAgainMs).toString(Qt::ISODate));
}

bool TabArchiver::mayAskNow() {
  const QDateTime at = QDateTime::fromString(QSettings().value(askAgainKey()).toString(), Qt::ISODate);
  if (!at.isValid()) return true;
  // The calendar was set back: never silent for longer than one period.
  if (at > now_().addMSecs(timing_.askAgainMs)) askLater();
  return now_() >= at;
}

void TabArchiver::markUsed(const QSet<QUuid> &tabs) {
  for (const QUuid &tab : tabs)
    if (tabs_ && tabs_->record(tab)) tabs_->usage().markUsed(tab);
}

}  // namespace dalinira
