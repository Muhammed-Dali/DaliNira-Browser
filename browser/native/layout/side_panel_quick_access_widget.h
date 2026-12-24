#pragma once
#include <QWidget>
#include <QIcon>
#include <QUrl>
#include <QVector>
#include <QHash>

class QMenu;
class QGridLayout;
class QLabel;
class QToolButton;
namespace dalinira::layout {
struct SidePanelQuickAccessItem {
  QUrl url;
  QString title;
  QIcon icon;
  bool active = false;
  bool loaded = false;
  // >= 0: a pinned tab (its tab index) that no saved site presents; the url
  // is then empty.
  int tabIndex = -1;
};

// The side panel's pinned grid (Zen's Essentials): saved sites keep a stable
// icon even before they own a live tab; pinned tabs follow, as icons too.
class SidePanelQuickAccessWidget : public QWidget {
  Q_OBJECT
 public:
  explicit SidePanelQuickAccessWidget(QWidget *parent = nullptr);
  void setItems(const QVector<SidePanelQuickAccessItem> &items);
  void refreshAppearance();
 signals:
  void activated(const QUrl &url);
  void removeRequested(const QUrl &url);
  // A not-yet-open site's menu, before it shows: listeners may add items.
  void menuAboutToShow(const QUrl &url, QMenu *menu);
  void tabActivated(int tabIndex);
  void tabContextMenuRequested(int tabIndex, QPoint globalPosition);
  // A pinned tab's icon was dragged and released at `globalPosition`.
  void tabDragReleased(int tabIndex, QPoint globalPosition);
 protected:
  void resizeEvent(QResizeEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;
 private:
  void reflow();
  QToolButton *createButton(const QString &key);
  QLabel *heading_ = nullptr;
  QWidget *grid_ = nullptr;
  QGridLayout *cells_ = nullptr;
  QHash<QString, QToolButton *> buttons_;  // "site:<url>" / "tab:<index>"
  QVector<QToolButton *> order_;
  QPoint pressGlobal_;
};
}  // namespace dalinira::layout
