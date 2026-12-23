#pragma once

#include "core/browser_icons.h"
#include "core/workspace_registry.h"
#include "engine/gecko/container_registry.h"

#include <QDialog>
#include <QPointer>
#include <QPushButton>

#include <functional>
#include <optional>

class QComboBox;
class QLabel;
class QLineEdit;
class QVBoxLayout;

// The windows that add, rename and delete workspaces and containers, for
// Settings, the side panel's "+" and the workspace menu alike.
namespace dalinira::settings_ui {

// A round color mark; the selected one has a light ring, so it stays visible
// on a selection of the same color.
QIcon colorDot(const QColor &color);
QString colorLabel(const QString &color);
// The nine colors of workspaces and containers, by name.
void fillColorCombo(QComboBox *combo);
// "No container" and the engine's containers, with `stored` chosen. While the
// engine's list is not there, a stored container shows as waiting; once it
// is, a missing one counts as no container. Never emits currentIndexChanged.
void fillContainerCombo(QComboBox *combo, const engine::ContainerRegistry *containers, int stored);

// A push button whose icon keeps the color of its kind in every theme.
class IdentityButton final : public QPushButton {
  Q_OBJECT
 public:
  enum class Kind { Normal, Primary, Danger };
  IdentityButton(BrowserIcon icon, Kind kind, QWidget *parent);

 protected:
  void changeEvent(QEvent *event) override;

 private:
  void tint();
  BrowserIcon icon_;
  Kind kind_;
  bool tinting_ = false;
};

// Icon, large title and one line of explanation above `body()`, a cancel
// and an action button below it. Grows with its texts; never cuts them.
class IdentityWindow : public QDialog {
  Q_OBJECT
 public:
  static constexpr int kMinimumWidth = 460;
  IdentityWindow(BrowserIcon icon, const QString &title, const QString &explanation, const QString &action,
                 IdentityButton::Kind actionKind, QWidget *parent);

 protected:
  QVBoxLayout *body() const { return body_; }
  QPushButton *actionButton() const { return action_; }
  QPushButton *cancelButton() const { return cancel_; }
  void showEvent(QShowEvent *event) override;

 private:
  QVBoxLayout *body_ = nullptr;
  QPushButton *action_ = nullptr;
  QPushButton *cancel_ = nullptr;
};

// Name and color; for a workspace also its icon and default container.
class IdentityDialog final : public IdentityWindow {
  Q_OBJECT
 public:
  enum class Kind { NewWorkspace, EditWorkspace, NewContainer, EditContainer };
  struct Values {
    QString name;
    QString color;
    QString icon;       // workspaces
    int container = 0;  // workspaces
  };
  IdentityDialog(Kind kind, const Values &values, engine::ContainerRegistry *containers, QWidget *parent);
  Values values() const;

 private:
  void validate();
  bool forWorkspace() const { return kind_ == Kind::NewWorkspace || kind_ == Kind::EditWorkspace; }

  Kind kind_;
  Values initial_;
  bool containerChosen_ = false;
  QPointer<engine::ContainerRegistry> containers_;
  QLineEdit *name_ = nullptr;
  QComboBox *color_ = nullptr;
  QLineEdit *icon_ = nullptr;
  QLabel *iconHint_ = nullptr;
  QComboBox *container_ = nullptr;
};

// True when the user chose the delete button; Cancel is the default.
bool confirmDelete(QWidget *parent, const QString &objectName, const QString &title, const QString &question);

// The new workspace; nullopt when cancelled. The next color of the palette
// is suggested.
std::optional<core::WorkspaceInfo> addWorkspaceInteractively(QWidget *parent, core::WorkspaceRegistry *registry,
                                                             engine::ContainerRegistry *containers);
void editWorkspaceInteractively(QWidget *parent, core::WorkspaceRegistry *registry, const QUuid &id,
                                engine::ContainerRegistry *containers);
// Its `tabCount` open tabs go to the first workspace (the second when the
// first is deleted); the last workspace stays.
void deleteWorkspaceInteractively(QWidget *parent, core::WorkspaceRegistry *registry, const QUuid &id, int tabCount,
                                  const QString &objectName);

}  // namespace dalinira::settings_ui
