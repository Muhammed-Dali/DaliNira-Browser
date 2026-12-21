#ifndef DALINIRA_DESKTOP_TABS_TAB_GROUP_POPUP_H_
#define DALINIRA_DESKTOP_TABS_TAB_GROUP_POPUP_H_

#include <QLineEdit>
#include <QPushButton>
#include <QUuid>
#include <QWidget>
#include <QVector>

#include "tab_group_model.h"

namespace dalinira::desktop_tabs {

class TabGroupPopup : public QWidget {
  Q_OBJECT
 public:
  explicit TabGroupPopup(TabGroupModel *model, QWidget *parent = nullptr);
  ~TabGroupPopup() override = default;

  void showForGroup(const QUuid &groupId, const QPoint &globalPosBelowChip);
  void refreshAppearance();
  // "Alana taşı" row: shown only while the window has workspaces to move to.
  void setWorkspaceMoveAvailable(bool available);

 signals:
  void newTabInGroupRequested(const QUuid &groupId);
  void moveGroupToNewWindowRequested(const QUuid &groupId);
  // globalPos: under the row, where the workspace list opens.
  void moveGroupToWorkspaceRequested(const QUuid &groupId, const QPoint &globalPos);
  void closeGroupRequested(const QUuid &groupId);
  void ungroupRequested(const QUuid &groupId);
  void deleteGroupRequested(const QUuid &groupId);

 protected:
  void keyPressEvent(QKeyEvent *event) override;

 private:
  void setupUi();
  void updateColorSelection(const QColor &color);
  void showDeleteConfirmation();

  TabGroupModel *model_ = nullptr;
  QUuid currentGroupId_;

  QLineEdit *nameEdit_ = nullptr;
  QWidget *colorPaletteRow_ = nullptr;
  QVector<QPushButton *> colorButtons_;
  QColor currentGroupColor_;
  QPushButton *moveWorkspaceBtn_ = nullptr;
};

}  // namespace dalinira::desktop_tabs

#endif  // DALINIRA_DESKTOP_TABS_TAB_GROUP_POPUP_H_
