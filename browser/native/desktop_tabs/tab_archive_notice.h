#pragma once

#include <QFrame>
#include <QIcon>
#include <QSet>
#include <QUrl>
#include <QUuid>
#include <QVector>

#include <functional>

class QCheckBox;
class QLabel;
class QPushButton;
class QScrollArea;
class QToolButton;
class QVBoxLayout;

namespace dalinira {

// The strip under a window's toolbar that asks before tabs are archived. It
// takes no focus, blocks nothing and changes nothing by itself: TabArchiver
// acts on its signals. Hidden while its window is in fullscreen.
class TabArchiveNotice final : public QFrame {
  Q_OBJECT

 public:
  struct Tab {
    QUuid id;
    QString title;
    QUrl url;
    QIcon icon;
  };

  explicit TabArchiveNotice(const QVector<Tab> &tabs, QWidget *parent = nullptr);

  QSet<QUuid> tabs() const;
  QSet<QUuid> chosen() const;  // the ticked ones
  void addTab(const Tab &tab);  // at the end, ticked
  void removeTab(const QUuid &id);
  // The list is open: the user is deciding, so the strip must stay as it is.
  bool isChoosing() const;
  // The pointer or the keyboard is on the strip: a click may follow any moment.
  bool isInHand() const;
  // Replaces the question by one line about what happened.
  // `archived`: with a button to the archive.
  void showResult(const std::function<QString()> &text, bool archived = false);
  bool isAsking() const { return !result_; }

 signals:
  void archiveRequested();
  void laterRequested();
  void cancelRequested();
  void pinRequested(const QUuid &id);
  void openArchiveRequested();
  void dismissed();  // the result line's close button

 protected:
  bool eventFilter(QObject *watched, QEvent *event) override;
  void changeEvent(QEvent *event) override;

 private:
  struct Row {
    QUuid id;
    QString title;
    QWidget *widget = nullptr;
    QCheckBox *check = nullptr;
    QToolButton *pin = nullptr;
  };
  void followWindow();
  void appendRow(const Tab &tab);
  void retranslate();
  void updateCounts();
  void applyStyle();

  QVector<Row> rows_;
  std::function<QString()> result_;
  QLabel *text_ = nullptr;
  QLabel *hint_ = nullptr;
  QPushButton *archive_ = nullptr;
  QPushButton *later_ = nullptr;
  QPushButton *cancel_ = nullptr;
  QPushButton *choose_ = nullptr;
  QPushButton *open_ = nullptr;
  QToolButton *close_ = nullptr;
  QScrollArea *list_ = nullptr;
  QVBoxLayout *rowsLayout_ = nullptr;
  bool styling_ = false;
};

}  // namespace dalinira
