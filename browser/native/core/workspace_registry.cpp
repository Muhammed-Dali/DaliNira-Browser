#include "core/workspace_registry.h"

#include "core/simple_mode.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSettings>
#include <QTextBoundaryFinder>

namespace dalinira::core {

namespace {

const QString kListKey = QStringLiteral("workspaces/list");
const QString kEnabledKey = QStringLiteral("workspaces/enabled");
const QString kSwipeKey = QStringLiteral("workspaces/swipeSwitch");
// The default workspace keeps one id, stored or not, so tabs saved before the
// list was ever written still name it.
const QUuid kDefaultId = QUuid::fromString(QStringLiteral("{9b8e3f0c-5d1a-4c47-9a2e-67656e656c31}"));

int graphemeCount(const QString &text) {
  QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, text);
  int count = 0;
  while (finder.toNextBoundary() > 0) ++count;
  return count;
}

std::optional<WorkspaceInfo> parse(const QJsonValue &value) {
  if (!value.isObject()) return std::nullopt;
  const QJsonObject object = value.toObject();
  const QJsonValue container = object.value(QStringLiteral("container"));
  const double number = container.toDouble(-1);
  if (!container.isDouble() || number != static_cast<double>(static_cast<int>(number))) return std::nullopt;
  WorkspaceInfo info{QUuid::fromString(object.value(QStringLiteral("id")).toString()),
                     object.value(QStringLiteral("name")).toString(),
                     object.value(QStringLiteral("icon")).toString(),
                     object.value(QStringLiteral("color")).toString(), static_cast<int>(number)};
  if (!WorkspaceRegistry::valid(info)) return std::nullopt;
  return info;
}

}  // namespace

WorkspaceRegistry::WorkspaceRegistry(QSettings *store, QString defaultName, QObject *parent)
    : QObject(parent), store_(store), defaultName_(std::move(defaultName)) {
  load();
  SimpleMode::watch(this, [this] { return enabled(); }, [this] { emit enabledChanged(enabled()); });
}

const QStringList &WorkspaceRegistry::colorNames() {
  static const QStringList names{QStringLiteral("blue"),   QStringLiteral("turquoise"), QStringLiteral("green"),
                                 QStringLiteral("yellow"), QStringLiteral("orange"),    QStringLiteral("red"),
                                 QStringLiteral("pink"),   QStringLiteral("purple"),    QStringLiteral("toolbar")};
  return names;
}

bool WorkspaceRegistry::valid(const WorkspaceInfo &workspace) {
  const QString name = workspace.name.trimmed();
  return !workspace.id.isNull() && name == workspace.name && !name.isEmpty() && name.size() <= kMaxName &&
         (workspace.icon.isEmpty() ||
          (workspace.icon.trimmed() == workspace.icon && graphemeCount(workspace.icon) == 1)) &&
         colorNames().contains(workspace.color) && workspace.defaultContainer >= 0 &&
         workspace.defaultContainer <= kMaxContainer;
}

QString WorkspaceRegistry::displayIcon(const WorkspaceInfo &workspace) {
  if (!workspace.icon.isEmpty()) return workspace.icon;
  QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, workspace.name);
  const int end = finder.toNextBoundary();
  return end > 0 ? workspace.name.left(end).toUpper() : QString();
}

void WorkspaceRegistry::load() {
  workspaces_.clear();
  if (store_) {
    const QJsonDocument document = QJsonDocument::fromJson(store_->value(kListKey).toByteArray());
    QSet<QUuid> seen;
    for (const QJsonValue &value : document.array()) {
      if (workspaces_.size() >= kMaxWorkspaces) break;
      const auto info = parse(value);
      if (!info || seen.contains(info->id)) continue;
      seen.insert(info->id);
      workspaces_.append(*info);
    }
  }
  if (workspaces_.isEmpty())
    workspaces_.append({kDefaultId, defaultName_.trimmed().left(kMaxName), {}, QStringLiteral("blue"), 0});
}

void WorkspaceRegistry::store() {
  if (!store_) return;
  QJsonArray list;
  for (const WorkspaceInfo &info : workspaces_)
    list.append(QJsonObject{{QStringLiteral("id"), info.id.toString()},
                            {QStringLiteral("name"), info.name},
                            {QStringLiteral("icon"), info.icon},
                            {QStringLiteral("color"), info.color},
                            {QStringLiteral("container"), info.defaultContainer}});
  store_->setValue(kListKey, QJsonDocument(list).toJson(QJsonDocument::Compact));
  store_->sync();
}

bool WorkspaceRegistry::enabled() const {
  return store_ && SimpleMode::effective(QStringLiteral("workspaces"), store_->value(kEnabledKey, false).toBool());
}

void WorkspaceRegistry::setEnabled(bool enabled) {
  if (!store_ || this->enabled() == enabled) return;
  if (!SimpleMode::capture(QStringLiteral("workspaces"), enabled)) {
    store_->setValue(kEnabledKey, enabled);
    store_->sync();
  }
  emit enabledChanged(enabled);
}

bool WorkspaceRegistry::swipeSwitch() const {
  return store_ && store_->value(kSwipeKey, false).toBool();
}

void WorkspaceRegistry::setSwipeSwitch(bool on) {
  if (!store_ || swipeSwitch() == on) return;
  store_->setValue(kSwipeKey, on);
  store_->sync();
  emit swipeSwitchChanged(on);
}

std::optional<WorkspaceInfo> WorkspaceRegistry::find(const QUuid &id) const {
  for (const WorkspaceInfo &info : workspaces_)
    if (info.id == id) return info;
  return std::nullopt;
}

QUuid WorkspaceRegistry::resolve(const QUuid &id) const {
  return !id.isNull() && find(id) ? id : first().id;
}

QUuid WorkspaceRegistry::next(const QUuid &from, int step) const {
  const int count = workspaces_.size();
  int index = 0;
  for (int i = 0; i < count; ++i)
    if (workspaces_[i].id == resolve(from)) index = i;
  return workspaces_[((index + step) % count + count) % count].id;
}

std::optional<WorkspaceInfo> WorkspaceRegistry::add(const QString &name, const QString &icon, const QString &color,
                                                    int defaultContainer) {
  const WorkspaceInfo info{QUuid::createUuid(), name.trimmed(), icon.trimmed(), color, defaultContainer};
  if (workspaces_.size() >= kMaxWorkspaces || !valid(info)) return std::nullopt;
  workspaces_.append(info);
  store();
  emit changed();
  return info;
}

bool WorkspaceRegistry::update(const WorkspaceInfo &workspace) {
  if (!valid(workspace)) return false;
  for (WorkspaceInfo &info : workspaces_) {
    if (info.id != workspace.id) continue;
    if (info == workspace) return true;
    info = workspace;
    store();
    emit changed();
    return true;
  }
  return false;
}

bool WorkspaceRegistry::remove(const QUuid &id) {
  if (workspaces_.size() <= 1) return false;
  for (int i = 0; i < workspaces_.size(); ++i) {
    if (workspaces_[i].id != id) continue;
    workspaces_.removeAt(i);
    store();
    emit removed(id, first().id);
    emit changed();
    return true;
  }
  return false;
}

}  // namespace dalinira::core
