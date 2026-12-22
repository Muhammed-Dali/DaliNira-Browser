#pragma once

#include <QString>
#include <QUrl>
#include <QVector>
#include <QUuid>
#include <QColor>
#include <optional>

#include "desktop_tabs/tab_usage_tracker.h"

class TabManager;
class QObject;
class QJsonArray;

struct SavedTab final {
  QUrl url;
  QString title;
  bool active = false;
  bool pinned = false;
  std::optional<QUuid> groupId;
  QString groupName;
  QColor groupColor;
  bool groupCollapsed = false;
  QUuid groupParentId;  // TabGroup::parentId (reserved, null for top-level groups)
  // Fully sleeping (discarded) when the session was saved.
  bool sleeping = false;
  QUrl quickAccessUrl;
  // The tab's container (separate cookies and site data); 0 = none.
  int containerId = 0;
  // The tab's workspace; null = the first workspace (also an unknown one).
  QUuid workspaceId;
  // Tab tiling: its tile group (null: not tiled), its slot 0..3 in it, and
  // the group's layout name (columns/rows/grid) and divider ratios (empty:
  // even). tileActive: the group's active tile.
  QUuid tileGroupId;
  int tileSlot = -1;
  QString tileLayout;
  QVector<double> tileRatios;
  bool tileActive = false;
  // How long the tab had not been used; none: just used (the tab on screen, a
  // file of an earlier version, a damaged value).
  std::optional<dalinira::SavedTabUsage> usage;
};

// Persists the open tabs of the browsing workspace.
//
// A store constructed with a directory (the profile's data directory) keeps
// the tab list, order, active tab, pinned/group state and sleeping state in
// <dir>/session/gecko/tabs.session.json. The multi-engine releases kept one
// workspace per engine there (session/chromium, session/webkit); those files
// stay on disk, and seedGeckoWorkspaceIfNeeded() carries the last one the user
// had over once.
//
// A store constructed with a path ending in ".json" is a single session file
// (tests, tools); `engine` is then ignored.
class SessionStore final {
 public:
  explicit SessionStore(QString path, QString defaultEngine = QStringLiteral("gecko"));

  static QString normalizeEngine(const QString &engine);
  // One-time seeding of the Gecko workspace on the first start after an
  // update, when it has none yet: from the workspace of the engine the user
  // last ran (`lastEngine`: "chromium" or "webkit", the retired browser/engine
  // choice), else from the pre-workspace shared session (<dir>/tabs.session.json).
  // The source files are kept as they are. An existing Gecko workspace is
  // never overwritten. Returns true when it seeded the Gecko workspace.
  static bool seedGeckoWorkspaceIfNeeded(const QString &baseDir, const QString &lastEngine);

  QString sessionFilePath(const QString &engine = QString{}) const;

  QVector<SavedTab> load(const QString &engine = QString{}) const;
  bool save(const TabManager &tabs, QObject *ownerWindow, const QString &engine = QString{}, QString *error = nullptr) const;
  bool saveSavedTabs(const QVector<SavedTab> &tabs, const QString &engine = QString{}, QString *error = nullptr) const;

 private:
  static bool writeTabs(const QString &targetPath, const QJsonArray &tabs, QString *error);

  QString path_;
  QString defaultEngine_;
};
