#pragma once

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QUrl>
#include <QUuid>
#include "core/engine_ui_profile.h"

namespace dalinira::newtab::shortcuts {
inline constexpr int limit = 10;
inline QUrl validatedUrl(const QString &text) {
  if (text.size() > 2048) return {};
  const QString input = text.trimmed();
  QUrl url(input.contains(QLatin1String("://")) ? input : QStringLiteral("https://") + input);
  if (!url.isValid() || url.host().isEmpty() ||
      (url.scheme() != QLatin1String("https") && url.scheme() != QLatin1String("http")) ||
      !url.userName().isEmpty() || !url.password().isEmpty()) return {};
  if (url.path().isEmpty()) url.setPath(QStringLiteral("/"));
  return url;
}
// Workspaces. An entry's optional "workspaces" list names where it shows;
// no list shows it everywhere (shortcuts from before workspaces, or added
// while they are off). A null workspace means workspaces are off: all show.
inline QList<QUuid> entryWorkspaces(const QJsonObject &entry) {
  QList<QUuid> ids;
  for (const auto &value : entry.value(QStringLiteral("workspaces")).toArray()) {
    const QUuid id = QUuid::fromString(value.toString());
    if (!id.isNull() && !ids.contains(id)) ids.append(id);
  }
  return ids;
}
inline void setEntryWorkspaces(QJsonObject &entry, const QList<QUuid> &ids) {
  if (ids.isEmpty()) {
    entry.remove(QStringLiteral("workspaces"));
    return;
  }
  QJsonArray list;
  for (const QUuid &id : ids) list.append(id.toString(QUuid::WithoutBraces));
  entry.insert(QStringLiteral("workspaces"), list);
}
inline bool shownInWorkspace(const QJsonObject &entry, const QUuid &workspace) {
  if (workspace.isNull()) return true;
  const QList<QUuid> ids = entryWorkspaces(entry);
  return ids.isEmpty() || ids.contains(workspace);
}
// Added in a workspace: shown there (nothing while workspaces are off).
inline void tagForWorkspace(QJsonObject &entry, const QUuid &workspace) {
  if (workspace.isNull()) return;
  QList<QUuid> ids = entryWorkspaces(entry);
  if (!ids.contains(workspace)) ids.append(workspace);
  setEntryWorkspaces(entry, ids);
}
inline QJsonArray visibleIn(const QJsonArray &entries, const QUuid &workspace) {
  QJsonArray visible;
  for (const auto &value : entries)
    if (shownInWorkspace(value.toObject(), workspace)) visible.append(value);
  return visible;
}
inline bool setShownEverywhere(QJsonArray &entries, const QUrl &url, bool everywhere, const QUuid &workspace) {
  if (!everywhere && workspace.isNull()) return false;
  for (int i = 0; i < entries.size(); ++i) {
    QJsonObject entry = entries[i].toObject();
    if (QUrl(entry.value(QStringLiteral("url")).toString()) != url) continue;
    const QList<QUuid> wanted = everywhere ? QList<QUuid>{} : QList<QUuid>{workspace};
    if (entryWorkspaces(entry) == wanted) return false;
    setEntryWorkspaces(entry, wanted);
    entries[i] = entry;
    return true;
  }
  return false;
}
// `from` and `to` index the entries visible in `workspace`. The visible ones
// are reordered within their own stored slots: hidden entries keep theirs.
inline bool moveVisible(QJsonArray &entries, int from, int to, const QUuid &workspace) {
  QList<int> places;
  for (int i = 0; i < entries.size(); ++i)
    if (shownInWorkspace(entries[i].toObject(), workspace)) places.append(i);
  if (from < 0 || to < 0 || from >= places.size() || to >= places.size() || from == to) return false;
  QList<QJsonValue> visible;
  for (int place : places) visible.append(entries[place]);
  visible.move(from, to);
  for (int i = 0; i < places.size(); ++i) entries[places[i]] = visible[i];
  return true;
}
// A deleted workspace: it leaves every list; an entry it alone held moves to
// `first` (never to "everywhere").
inline bool dropWorkspace(QJsonArray &entries, const QUuid &removed, const QUuid &first) {
  bool changed = false;
  for (int i = 0; i < entries.size(); ++i) {
    QJsonObject entry = entries[i].toObject();
    QList<QUuid> ids = entryWorkspaces(entry);
    if (!ids.removeAll(removed)) continue;
    if (ids.isEmpty() && !first.isNull()) ids.append(first);
    setEntryWorkspaces(entry, ids);
    entries[i] = entry;
    changed = true;
  }
  return changed;
}
// Only "name", "url" and "workspaces" are kept from stored entries.
inline QJsonObject cleanEntry(const QString &name, const QUrl &url, const QJsonObject &stored) {
  QJsonObject entry{{QStringLiteral("url"), url.toString(QUrl::FullyEncoded)}, {QStringLiteral("name"), name}};
  setEntryWorkspaces(entry, entryWorkspaces(stored));
  return entry;
}

inline QString source() {
  const QString value = ui_profile::getVisualValue(QStringLiteral("browser/topSitesSource"), QStringLiteral("frequent")).toString();
  return value == QLatin1String("custom") || value == QLatin1String("bookmarks") ? value : QStringLiteral("frequent");
}
inline QJsonArray load() {
  const auto stored = QJsonDocument::fromJson(ui_profile::getVisualValue(QStringLiteral("browser/customShortcuts")).toByteArray()).array();
  QJsonArray result;
  for (const auto &value : stored) {
    const auto entry = value.toObject();
    const QUrl url = validatedUrl(entry.value(QStringLiteral("url")).toString());
    const QString name = entry.value(QStringLiteral("name")).toString().trimmed().left(180);
    if (url.isEmpty() || name.isEmpty()) continue;
    result.append(cleanEntry(name, url, entry));
    if (result.size() == limit) break;
  }
  return result;
}
inline bool add(const QString &name, const QString &text, const QUuid &workspace = {}) {
  const QUrl url = validatedUrl(text);
  const QString title = name.trimmed();
  if (url.isEmpty() || title.isEmpty() || title.size() > 180) return false;
  QJsonArray entries = load();
  if (entries.size() >= limit) return false;
  for (const auto &entry : entries)
    if (QUrl(entry.toObject().value(QStringLiteral("url")).toString()) == url) return false;
  QJsonObject added{{QStringLiteral("name"), title}, {QStringLiteral("url"), url.toString(QUrl::FullyEncoded)}};
  tagForWorkspace(added, workspace);
  entries.append(added);
  ui_profile::setVisualValue(QStringLiteral("browser/customShortcuts"), QJsonDocument(entries).toJson(QJsonDocument::Compact));
  ui_profile::setVisualValue(QStringLiteral("browser/topSitesSource"), QStringLiteral("custom"));
  return true;
}
inline void remove(const QUrl &url) {
  QJsonArray entries;
  for (const auto &entry : load())
    if (QUrl(entry.toObject().value(QStringLiteral("url")).toString()) != validatedUrl(url.toString())) entries.append(entry);
  ui_profile::setVisualValue(QStringLiteral("browser/customShortcuts"), QJsonDocument(entries).toJson(QJsonDocument::Compact));
}
inline bool edit(const QString &original, const QString &name, const QString &text) {
  const QUrl oldUrl = validatedUrl(original), url = validatedUrl(text);
  const QString title = name.trimmed();
  if (oldUrl.isEmpty() || url.isEmpty() || title.isEmpty() || title.size() > 180) return false;
  QJsonArray entries = load();
  int found = -1;
  for (int i = 0; i < entries.size(); ++i) {
    const QUrl stored(entries[i].toObject().value(QStringLiteral("url")).toString());
    if (stored == oldUrl) found = i;
    else if (stored == url) return false;
  }
  if (found < 0) return false;
  entries[found] = cleanEntry(title, url, entries[found].toObject());
  ui_profile::setVisualValue(QStringLiteral("browser/customShortcuts"), QJsonDocument(entries).toJson(QJsonDocument::Compact));
  return true;
}
inline bool reorder(int fromIndex, int toIndex) {
  QJsonArray entries = load();
  if (fromIndex < 0 || fromIndex >= entries.size() || toIndex < 0 || toIndex >= entries.size()) return false;
  if (fromIndex == toIndex) return true;
  const QJsonValue moved = entries.takeAt(fromIndex);
  entries.insert(toIndex, moved);
  ui_profile::setVisualValue(QStringLiteral("browser/customShortcuts"), QJsonDocument(entries).toJson(QJsonDocument::Compact));
  return true;
}
inline QJsonArray loadPinned() {
  const auto stored = QJsonDocument::fromJson(ui_profile::getVisualValue(QStringLiteral("browser/pinnedShortcuts")).toByteArray()).array();
  QJsonArray result;
  for (const auto &value : stored) {
    const auto entry = value.toObject();
    const QUrl url = validatedUrl(entry.value(QStringLiteral("url")).toString());
    const QString name = entry.value(QStringLiteral("name")).toString().trimmed().left(180);
    if (url.isEmpty() || name.isEmpty()) continue;
    result.append(cleanEntry(name, url, entry));
    if (result.size() == limit) break;
  }
  return result;
}
inline bool isPinned(const QUrl &url) {
  const QUrl target = validatedUrl(url.toString());
  if (target.isEmpty()) return false;
  for (const auto &entry : loadPinned())
    if (QUrl(entry.toObject().value(QStringLiteral("url")).toString()) == target) return true;
  return false;
}
inline bool pin(const QString &name, const QUrl &url, const QUuid &workspace = {}) {
  const QUrl target = validatedUrl(url.toString());
  const QString title = name.trimmed().left(180);
  if (target.isEmpty() || title.isEmpty()) return false;
  QJsonArray entries = loadPinned();
  for (const auto &entry : entries)
    if (QUrl(entry.toObject().value(QStringLiteral("url")).toString()) == target) return true;
  if (entries.size() >= limit) return false;
  QJsonObject pinned{{QStringLiteral("name"), title}, {QStringLiteral("url"), target.toString(QUrl::FullyEncoded)}};
  tagForWorkspace(pinned, workspace);
  entries.append(pinned);
  ui_profile::setVisualValue(QStringLiteral("browser/pinnedShortcuts"), QJsonDocument(entries).toJson(QJsonDocument::Compact));
  return true;
}
inline void unpin(const QUrl &url) {
  const QUrl target = validatedUrl(url.toString());
  QJsonArray entries;
  for (const auto &entry : loadPinned())
    if (QUrl(entry.toObject().value(QStringLiteral("url")).toString()) != target) entries.append(entry);
  ui_profile::setVisualValue(QStringLiteral("browser/pinnedShortcuts"), QJsonDocument(entries).toJson(QJsonDocument::Compact));
}
inline bool reorderPinned(int fromIndex, int toIndex) {
  QJsonArray entries = loadPinned();
  if (fromIndex < 0 || fromIndex >= entries.size() || toIndex < 0 || toIndex >= entries.size()) return false;
  if (fromIndex == toIndex) return true;
  const QJsonValue moved = entries.takeAt(fromIndex);
  entries.insert(toIndex, moved);
  ui_profile::setVisualValue(QStringLiteral("browser/pinnedShortcuts"), QJsonDocument(entries).toJson(QJsonDocument::Compact));
  return true;
}
inline bool reorderVisible(int fromIndex, int toIndex, const QUuid &workspace) {
  QJsonArray entries = load();
  if (!moveVisible(entries, fromIndex, toIndex, workspace)) return false;
  ui_profile::setVisualValue(QStringLiteral("browser/customShortcuts"), QJsonDocument(entries).toJson(QJsonDocument::Compact));
  return true;
}
inline bool reorderPinnedVisible(int fromIndex, int toIndex, const QUuid &workspace) {
  QJsonArray entries = loadPinned();
  if (!moveVisible(entries, fromIndex, toIndex, workspace)) return false;
  ui_profile::setVisualValue(QStringLiteral("browser/pinnedShortcuts"), QJsonDocument(entries).toJson(QJsonDocument::Compact));
  return true;
}
// The page's scope items, for a pinned and/or custom shortcut.
inline void setScope(const QUrl &url, bool everywhere, const QUuid &workspace) {
  QJsonArray custom = load(), pinned = loadPinned();
  if (setShownEverywhere(custom, url, everywhere, workspace))
    ui_profile::setVisualValue(QStringLiteral("browser/customShortcuts"), QJsonDocument(custom).toJson(QJsonDocument::Compact));
  if (setShownEverywhere(pinned, url, everywhere, workspace))
    ui_profile::setVisualValue(QStringLiteral("browser/pinnedShortcuts"), QJsonDocument(pinned).toJson(QJsonDocument::Compact));
}
// A deleted workspace leaves both lists.
inline bool dropStoredWorkspace(const QUuid &removed, const QUuid &first) {
  QJsonArray custom = load(), pinned = loadPinned();
  const bool customChanged = dropWorkspace(custom, removed, first);
  const bool pinnedChanged = dropWorkspace(pinned, removed, first);
  if (customChanged)
    ui_profile::setVisualValue(QStringLiteral("browser/customShortcuts"), QJsonDocument(custom).toJson(QJsonDocument::Compact));
  if (pinnedChanged)
    ui_profile::setVisualValue(QStringLiteral("browser/pinnedShortcuts"), QJsonDocument(pinned).toJson(QJsonDocument::Compact));
  return customChanged || pinnedChanged;
}
} // namespace dalinira::newtab::shortcuts
