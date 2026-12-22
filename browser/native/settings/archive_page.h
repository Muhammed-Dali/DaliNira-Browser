#pragma once

#include <QColor>
#include <QIcon>
#include <QList>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QWidget>

#include <functional>

#include "session/tab_archive_store.h"

class QComboBox;
class QDateEdit;
class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;

namespace dalinira {

class TabArchiver;

// What opening archived tabs again did (BrowserWindow::reopenArchivedTabs).
struct ReopenedTabs {
  int opened = 0;
  int left = 0;         // could not be opened, still in the archive
  bool removed = true;  // false: opened, but still in the archive too
};

// The archived tabs (dalinira://archive), newest batch first: search by name,
// address and date, open again or delete, one by one or a batch. Its buttons
// act on the tabs it shows, so a search narrows them too.
class ArchivePage final : public QWidget {
  Q_OBJECT

 public:
  struct Container {
    QString name;
    bool gone = false;  // deleted since
  };
  struct Hooks {
    std::function<QIcon(const QUrl &)> icon;                  // a known icon; nothing is fetched
    std::function<Container(int)> container;
    std::function<QString(const QUuid &)> workspace;          // its name; empty: not shown
    std::function<ReopenedTabs(const QSet<QUuid> &, bool show)> reopen;
  };

  ArchivePage(TabArchiver *archiver, Hooks hooks, QWidget *parent = nullptr);

  void refreshAppearance();

 protected:
  void showEvent(QShowEvent *event) override;

 private:
  void retranslate();
  void refresh();
  QWidget *batchCard(const session::ArchiveBatch &batch, QWidget *parent);
  QWidget *tabRow(const session::ArchivedTab &tab, QWidget *parent);
  void open(const QVector<session::ArchivedTab> &tabs, bool show);
  void remove(const QSet<QUuid> &tabs, bool ask);
  void removeAll();
  bool confirmDeleting(qsizetype count, bool damagedCopies);
  // The user's answer; the page stays as it is while a question is open.
  bool ask(const QString &name, const QString &title, const QString &text, const QString &yes, const QString &no);
  void setStatus(std::function<QString()> text);
  bool filtered() const;

  QPointer<TabArchiver> archiver_;
  Hooks hooks_;
  QTimer refreshTimer_;
  bool asking_ = false;
  int shownLimit_ = 0;
  QList<session::ArchiveBatch> found_;
  std::function<QString()> statusText_;

  QLabel *heading_ = nullptr;
  QLineEdit *search_ = nullptr;
  QComboBox *dates_ = nullptr;
  QDateEdit *from_ = nullptr;
  QDateEdit *to_ = nullptr;
  QPushButton *deleteAll_ = nullptr;
  QLabel *problem_ = nullptr;
  QLabel *status_ = nullptr;
  QLabel *empty_ = nullptr;
  QPushButton *more_ = nullptr;
  QWidget *list_ = nullptr;
  QVBoxLayout *layout_ = nullptr;
};

}  // namespace dalinira
