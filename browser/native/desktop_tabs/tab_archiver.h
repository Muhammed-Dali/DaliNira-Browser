#pragma once

#include <QDateTime>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QUuid>

#include <functional>
#include <optional>

#include "desktop_tabs/tab_archive_notice.h"
#include "desktop_tabs/tab_archive_policy.h"
#include "session/tab_archive_store.h"

class BrowserProfileService;
class TabManager;

namespace dalinira {

// The automatic tab archive of the normal profile: off until the user turns
// it on. It looks now and then for tabs unused long enough in every normal
// window, asks in one of them (TabArchiveNotice), and archives only what the
// user confirms. Without an answer nothing is archived and it asks again
// later. A tab is closed only after its entry is on disk.
class TabArchiver final : public QObject {
  Q_OBJECT

 public:
  struct Timing {
    qint64 unusedAfterMs = 0;  // 0: the user's setting
    qint64 settleMs = 10LL * 60 * 1000;
    qint64 checkEveryMs = 5LL * 60 * 1000;
    qint64 askAgainMs = 24LL * 60 * 60 * 1000;
    qint64 noticeMs = 60LL * 60 * 1000;  // an unanswered notice goes away
    qint64 gatherMs = 60LL * 60 * 1000;  // due tabs wait this long for others
    // DALINIRA_TAB_ARCHIVE_TEST_MINUTES=1..60: that many minutes in place of
    // the days, to try the archive out. It turns nothing on and still asks.
    static Timing fromEnvironment();
  };

  TabArchiver(BrowserProfileService *profile, TabManager *tabs, Timing timing = Timing::fromEnvironment(),
              std::function<QDateTime()> now = [] { return QDateTime::currentDateTimeUtc(); }, QObject *parent = nullptr);
  ~TabArchiver() override;

  session::TabArchiveStore &store() { return store_; }

  static const QList<int> &dayChoices();
  bool enabled() const;
  void setEnabled(bool enabled);
  int days() const;
  void setDays(int days);
  // Normalized entries, see normalizeKeepSite().
  QStringList keepSites() const;
  void setKeepSites(const QStringList &sites);
  TabArchiveRules rules() const;

  // Run by the timer.
  void check() { look(); }
  TabArchiveNotice *notice() const { return notice_; }

 signals:
  void settingsChanged();
  void archiveChanged();

 private:
  // Pages are asked about typed input first; `asked`: those just asked.
  void look(const std::optional<QSet<QUuid>> &asked = std::nullopt);
  // Asks these tabs' pages, then runs `then`. A newer round replaces this one.
  void askPages(const QSet<QUuid> &tabs, std::function<void()> then);
  void ask(const QVector<TabArchiveNotice::Tab> &tabs);
  void archiveChosen();
  void archive(const QSet<QUuid> &chosen);
  void closeNotice();
  void askLater();
  bool mayAskNow();
  void markUsed(const QSet<QUuid> &tabs);

  QPointer<BrowserProfileService> profile_;
  QPointer<TabManager> tabs_;
  Timing timing_;
  std::function<QDateTime()> now_;
  session::TabArchiveStore store_;
  QPointer<TabArchiveNotice> notice_;
  QDateTime askedAt_;
  bool askingPages_ = false;
  quint64 askRound_ = 0;
  QTimer timer_;
};

}  // namespace dalinira
