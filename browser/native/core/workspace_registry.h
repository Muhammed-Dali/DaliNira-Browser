#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUuid>

#include <optional>

class QSettings;

namespace dalinira::core {

// A workspace (Zen model): its own tabs, shown one workspace at a time in a
// window, and the container new opener-less tabs open in.
struct WorkspaceInfo {
  QUuid id;
  QString name;
  QString icon;   // empty, or exactly one grapheme (an emoji or a letter)
  QString color;  // one of WorkspaceRegistry::colorNames()
  int defaultContainer = 0;  // 0 = none; a missing container counts as 0 at use
  bool operator==(const WorkspaceInfo &) const = default;
};

// The profile's workspaces and the on/off switch, stored as JSON in the
// profile's preferences (`workspaces/list`, `workspaces/enabled`). Shared by
// every window of the profile; which workspace is active is per window.
class WorkspaceRegistry final : public QObject {
  Q_OBJECT

 public:
  static constexpr int kMaxName = 32;
  static constexpr int kMaxWorkspaces = 32;
  static constexpr int kMaxContainer = 65535;

  explicit WorkspaceRegistry(QSettings *store, QString defaultName, QObject *parent = nullptr);

  bool enabled() const;
  void setEnabled(bool enabled);
  // Sideways swipes over the side panel switch workspaces (off by default).
  bool swipeSwitch() const;
  void setSwipeSwitch(bool on);

  // Never empty: with nothing (valid) stored, one default workspace.
  QList<WorkspaceInfo> workspaces() const { return workspaces_; }
  std::optional<WorkspaceInfo> find(const QUuid &id) const;
  WorkspaceInfo first() const { return workspaces_.first(); }
  // A known id as it is; a null or unknown one is the first workspace.
  QUuid resolve(const QUuid &id) const;
  // The workspace `step` (±1) away from `from`, wrapping around.
  QUuid next(const QUuid &from, int step) const;

  std::optional<WorkspaceInfo> add(const QString &name, const QString &icon, const QString &color,
                                   int defaultContainer);
  bool update(const WorkspaceInfo &workspace);
  bool remove(const QUuid &id);

  // The same color names as the containers (Firefox's palette).
  static const QStringList &colorNames();
  static bool valid(const WorkspaceInfo &workspace);
  // The icon, or the name's first letter upper-cased.
  static QString displayIcon(const WorkspaceInfo &workspace);

 signals:
  void changed();
  void removed(const QUuid &id, const QUuid &fallback);
  void enabledChanged(bool enabled);
  void swipeSwitchChanged(bool on);

 private:
  void load();
  void store();

  QSettings *store_ = nullptr;
  QString defaultName_;
  QList<WorkspaceInfo> workspaces_;
};

}  // namespace dalinira::core
