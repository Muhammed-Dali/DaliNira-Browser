#pragma once

#include <QColor>
#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <optional>

namespace dalinira::engine {

// One container (Gecko user context): its own cookies and site data.
// Id 0 is "no container" and never listed.
struct ContainerInfo {
  int id = 0;
  QString name;
  QString color;  // one of ContainerRegistry::colorNames()
  QString icon;   // one of ContainerRegistry::iconNames() (kept for extensions)
  bool operator==(const ContainerInfo &) const = default;
};

// The browser's read-only copy of the host's container list (Gecko's
// ContextualIdentityService). Filled by GeckoSession from containers_sync
// replies and containers-changed events; empty while no session runs.
class ContainerRegistry : public QObject {
  Q_OBJECT
 public:
  static constexpr int kMaxName = 64;
  static constexpr int kMaxId = 65535;
  explicit ContainerRegistry(QObject *parent = nullptr) : QObject(parent) {}

  QList<ContainerInfo> containers() const { return containers_; }
  std::optional<ContainerInfo> find(int id) const;
  bool loaded() const { return loaded_; }
  // The container's color; invalid for 0 and unknown ids.
  QColor color(int id) const;

  static QColor colorCode(const QString &name);
  static const QStringList &colorNames();
  static const QStringList &iconNames();
  static bool validName(const QString &name);
  // Strict: an array of {userContextId, name, color, icon}, ids 1..65535
  // each once, names 1..64 characters, known colors and icons, nothing else.
  static std::optional<ContainerInfo> parse(const QJsonValue &value);
  static std::optional<QList<ContainerInfo>> parseList(const QJsonValue &value);

  // GeckoSession only.
  void replace(const QList<ContainerInfo> &containers);
  void upsert(const ContainerInfo &container);
  void clear();

 signals:
  void changed();

 private:
  QList<ContainerInfo> containers_;
  bool loaded_ = false;
};

}  // namespace dalinira::engine
