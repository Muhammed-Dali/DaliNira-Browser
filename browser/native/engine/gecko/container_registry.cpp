#include "engine/gecko/container_registry.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <algorithm>

namespace dalinira::engine {

namespace {
// Firefox's container colors (ContextualIdentityService, legacy codes).
const QHash<QString, QColor> &colorTable() {
  static const QHash<QString, QColor> table{
      {QStringLiteral("blue"), QColor(QStringLiteral("#37adff"))},
      {QStringLiteral("turquoise"), QColor(QStringLiteral("#00c79a"))},
      {QStringLiteral("green"), QColor(QStringLiteral("#51cd00"))},
      {QStringLiteral("yellow"), QColor(QStringLiteral("#ffcb00"))},
      {QStringLiteral("orange"), QColor(QStringLiteral("#ff9f00"))},
      {QStringLiteral("red"), QColor(QStringLiteral("#ff613d"))},
      {QStringLiteral("pink"), QColor(QStringLiteral("#ff4bda"))},
      {QStringLiteral("purple"), QColor(QStringLiteral("#af51f5"))},
      {QStringLiteral("toolbar"), QColor(QStringLiteral("#7c7c7d"))}};
  return table;
}
}  // namespace

const QStringList &ContainerRegistry::colorNames() {
  static const QStringList names{QStringLiteral("blue"), QStringLiteral("turquoise"), QStringLiteral("green"),
                                 QStringLiteral("yellow"), QStringLiteral("orange"), QStringLiteral("red"),
                                 QStringLiteral("pink"), QStringLiteral("purple"), QStringLiteral("toolbar")};
  return names;
}

const QStringList &ContainerRegistry::iconNames() {
  static const QStringList names{
      QStringLiteral("fingerprint"), QStringLiteral("briefcase"), QStringLiteral("dollar"), QStringLiteral("cart"),
      QStringLiteral("vacation"), QStringLiteral("gift"), QStringLiteral("food"), QStringLiteral("fruit"),
      QStringLiteral("pet"), QStringLiteral("tree"), QStringLiteral("chill"), QStringLiteral("circle"),
      QStringLiteral("fence")};
  return names;
}

QColor ContainerRegistry::colorCode(const QString &name) { return colorTable().value(name); }

bool ContainerRegistry::validName(const QString &name) {
  const QString trimmed = name.trimmed();
  return !trimmed.isEmpty() && trimmed.size() <= kMaxName;
}

std::optional<ContainerInfo> ContainerRegistry::parse(const QJsonValue &value) {
  if (!value.isObject()) return std::nullopt;
  const QJsonObject o = value.toObject();
  if (o.size() != 4) return std::nullopt;
  const QJsonValue id = o.value(QStringLiteral("userContextId"));
  const QJsonValue name = o.value(QStringLiteral("name"));
  const QJsonValue color = o.value(QStringLiteral("color"));
  const QJsonValue icon = o.value(QStringLiteral("icon"));
  if (!id.isDouble() || id.toDouble() != id.toInt(-1) || id.toInt() < 1 || id.toInt() > kMaxId) return std::nullopt;
  if (!name.isString() || !validName(name.toString()) || name.toString() != name.toString().trimmed()) return std::nullopt;
  if (!color.isString() || !colorNames().contains(color.toString())) return std::nullopt;
  if (!icon.isString() || !iconNames().contains(icon.toString())) return std::nullopt;
  return ContainerInfo{id.toInt(), name.toString(), color.toString(), icon.toString()};
}

std::optional<QList<ContainerInfo>> ContainerRegistry::parseList(const QJsonValue &value) {
  if (!value.isArray() || value.toArray().size() > 1024) return std::nullopt;
  QList<ContainerInfo> out;
  QSet<int> seen;
  for (const QJsonValue &item : value.toArray()) {
    const auto info = parse(item);
    if (!info || seen.contains(info->id)) return std::nullopt;
    seen.insert(info->id);
    out.append(*info);
  }
  std::sort(out.begin(), out.end(), [](const ContainerInfo &a, const ContainerInfo &b) { return a.id < b.id; });
  return out;
}

std::optional<ContainerInfo> ContainerRegistry::find(int id) const {
  for (const ContainerInfo &c : containers_)
    if (c.id == id) return c;
  return std::nullopt;
}

QColor ContainerRegistry::color(int id) const {
  const auto info = find(id);
  return info ? colorCode(info->color) : QColor();
}

void ContainerRegistry::replace(const QList<ContainerInfo> &containers) {
  if (loaded_ && containers_ == containers) return;
  containers_ = containers;
  loaded_ = true;
  emit changed();
}

void ContainerRegistry::upsert(const ContainerInfo &container) {
  QList<ContainerInfo> next = containers_;
  auto it = std::find_if(next.begin(), next.end(), [&](const ContainerInfo &c) { return c.id == container.id; });
  if (it != next.end()) *it = container;
  else next.append(container);
  std::sort(next.begin(), next.end(), [](const ContainerInfo &a, const ContainerInfo &b) { return a.id < b.id; });
  replace(next);
}

void ContainerRegistry::clear() {
  if (!loaded_ && containers_.isEmpty()) return;
  containers_.clear();
  loaded_ = false;
  emit changed();
}

}  // namespace dalinira::engine
