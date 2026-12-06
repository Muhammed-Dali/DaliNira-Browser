#include "extension_registry.h"

#include <QSettings>
#include <QVersionNumber>

#include <utility>

namespace dalinira::engine {

namespace {

const QString kPinnedKey = QStringLiteral("extensions/pinned");
const QString kKnownKey = QStringLiteral("extensions/known");

QString mozExtensionUrl(const QJsonObject &object, const char *key) {
  const QString value = object.value(QString::fromLatin1(key)).toString();
  return value.startsWith(QLatin1String("moz-extension://")) ? value : QString();
}

// Whether `installed` already reached `offered` (an update Gecko applied).
bool reached(const QString &installed, const QString &offered) {
  if (installed.isEmpty() || offered.isEmpty()) return false;
  return QVersionNumber::compare(QVersionNumber::fromString(installed), QVersionNumber::fromString(offered)) >= 0;
}

QStringList strings(const QJsonValue &value) {
  QStringList list;
  for (const QJsonValue &entry : value.toArray())
    if (entry.isString() && !entry.toString().isEmpty()) list.append(entry.toString());
  return list;
}

bool sameState(const ExtensionInfo &a, const ExtensionInfo &b) {
  return a.id == b.id && a.name == b.name && a.description == b.description && a.version == b.version &&
         a.icon == b.icon && a.enabled == b.enabled && a.userDisabled == b.userDisabled && a.pinned == b.pinned &&
         a.popupUrl == b.popupUrl && a.optionsUrl == b.optionsUrl && a.baseUrl == b.baseUrl &&
         a.permissions == b.permissions && a.signedVerified == b.signedVerified && a.signedState == b.signedState &&
         a.policyAllowed == b.policyAllowed && a.canToggle == b.canToggle && a.removable == b.removable &&
         a.updateAvailable == b.updateAvailable && a.origins == b.origins &&
         a.privateBrowsingAllowed == b.privateBrowsingAllowed &&
         a.canChangePrivateBrowsing == b.canChangePrivateBrowsing && a.autoUpdate == b.autoUpdate &&
         a.tested == b.tested && a.support == b.support && a.unsupported == b.unsupported &&
         a.hasSidebar == b.hasSidebar;
}

}  // namespace

ExtensionInfo ExtensionInfo::fromHostJson(const QJsonObject &object) {
  ExtensionInfo info;
  info.id = object.value(QStringLiteral("id")).toString();
  info.name = object.value(QStringLiteral("name")).toString();
  if (info.name.isEmpty()) info.name = info.id;
  info.description = object.value(QStringLiteral("description")).toString();
  info.version = object.value(QStringLiteral("version")).toString();
  info.icon = QByteArray::fromBase64(object.value(QStringLiteral("icon")).toString().toLatin1());
  // "enabled" (current hosts) and "active" (every host) carry the same fact.
  info.enabled = object.contains(QStringLiteral("enabled")) ? object.value(QStringLiteral("enabled")).toBool()
                                                            : object.value(QStringLiteral("active")).toBool();
  info.userDisabled = object.value(QStringLiteral("userDisabled")).toBool();
  info.popupUrl = mozExtensionUrl(object, "popupUrl");
  info.optionsUrl = mozExtensionUrl(object, "optionsUrl");
  info.baseUrl = mozExtensionUrl(object, "baseUrl");
  for (const QJsonValue &permission : object.value(QStringLiteral("permissions")).toArray())
    if (permission.isString() && !permission.toString().isEmpty()) info.permissions.append(permission.toString());
  info.signedVerified = object.contains(QStringLiteral("signed")) ? object.value(QStringLiteral("signed")).toBool()
                                                                  : object.value(QStringLiteral("signedVerified")).toBool();
  info.signedState = object.value(QStringLiteral("signedState")).toInt(-1);
  info.policyAllowed = object.value(QStringLiteral("policyAllowed")).toBool();
  info.canToggle = object.value(QStringLiteral("canToggle")).toBool();
  info.removable = object.contains(QStringLiteral("removable")) ? object.value(QStringLiteral("removable")).toBool()
                                                                : object.value(QStringLiteral("canUninstall")).toBool();
  info.updateAvailable = object.value(QStringLiteral("updateAvailable")).toString();
  for (const QJsonValue &origin : object.value(QStringLiteral("origins")).toArray())
    if (origin.isString() && !origin.toString().isEmpty()) info.origins.append(origin.toString());
  info.privateBrowsingAllowed = object.value(QStringLiteral("privateBrowsingAllowed")).toBool();
  info.canChangePrivateBrowsing = object.value(QStringLiteral("canChangePrivateBrowsing")).toBool();
  const QString autoUpdate = object.value(QStringLiteral("autoUpdate")).toString();
  if (autoUpdate == QLatin1String("on") || autoUpdate == QLatin1String("off")) info.autoUpdate = autoUpdate;
  info.tested = object.value(QStringLiteral("tested")).toBool();
  const QString support = object.value(QStringLiteral("support")).toString();
  if (support == QLatin1String("full") || support == QLatin1String("partial")) info.support = support;
  info.unsupported = strings(object.value(QStringLiteral("unsupported")));
  info.hasSidebar = object.value(QStringLiteral("hasSidebar")).toBool();
  return info;
}

ExtensionInstallRequest ExtensionInstallRequest::fromHostJson(const QJsonObject &object) {
  ExtensionInstallRequest request;
  request.requestId = object.value(QStringLiteral("requestId")).toString();
  request.kind = object.value(QStringLiteral("kind")).toString();
  request.tabId = object.value(QStringLiteral("tabId")).toString();
  request.id = object.value(QStringLiteral("id")).toString();
  request.name = object.value(QStringLiteral("name")).toString();
  if (request.name.isEmpty()) request.name = request.id;
  request.version = object.value(QStringLiteral("version")).toString();
  request.description = object.value(QStringLiteral("description")).toString();
  request.permissions = strings(object.value(QStringLiteral("permissions")));
  request.origins = strings(object.value(QStringLiteral("origins")));
  request.installedVersion = object.value(QStringLiteral("installedVersion")).toString();
  request.privateBrowsingAllowed = object.value(QStringLiteral("privateBrowsingAllowed")).toBool();
  request.tested = object.value(QStringLiteral("tested")).toBool();
  request.support = object.value(QStringLiteral("support")).toString();
  request.unsupported = strings(object.value(QStringLiteral("unsupported")));
  if (object.value(QStringLiteral("addonType")).toString() == QLatin1String("theme"))
    request.addonType = QStringLiteral("theme");
  return request;
}

ExtensionRegistry::ExtensionRegistry(QObject *parent) : QObject(parent) {}

ExtensionRegistry::~ExtensionRegistry() = default;

const ExtensionInfo *ExtensionRegistry::find(const QString &id) const {
  for (const ExtensionInfo &info : extensions_)
    if (info.id == id) return &info;
  return nullptr;
}

ExtensionInfo *ExtensionRegistry::findMutable(const QString &id) {
  for (ExtensionInfo &info : extensions_)
    if (info.id == id) return &info;
  return nullptr;
}

bool ExtensionRegistry::isEnabled(const QString &id) const {
  const ExtensionInfo *info = find(id);
  return info && info->enabled;
}

const ExtensionInfo *ExtensionRegistry::findByUrl(const QUrl &url) const {
  if (url.scheme() != QLatin1String("moz-extension") || url.host().isEmpty()) return nullptr;
  for (const ExtensionInfo &info : extensions_) {
    const QUrl base(info.baseUrl);
    if (!info.baseUrl.isEmpty() && base.host().compare(url.host(), Qt::CaseInsensitive) == 0) return &info;
  }
  return nullptr;
}

bool ExtensionRegistry::isPinned(const QString &id) const {
  return pinned_.contains(id);
}

void ExtensionRegistry::setPinned(const QString &id, bool pinned) {
  if (id.isEmpty() || pinned_.contains(id) == pinned) return;
  known_.insert(id);
  if (pinned) pinned_.insert(id);
  else pinned_.remove(id);
  savePins();
  if (ExtensionInfo *info = findMutable(id)) info->pinned = pinned;
  emit extensionUpdated(id);
  emit extensionsChanged();
}

QStringList ExtensionRegistry::pinnedIds() const {
  QStringList ids;
  for (const ExtensionInfo &info : extensions_)
    if (pinned_.contains(info.id)) ids.append(info.id);
  return ids;
}

void ExtensionRegistry::attachPinnedStore(const QString &iniPath) {
  if (iniPath.isEmpty()) return;
  store_ = std::make_unique<QSettings>(iniPath, QSettings::IniFormat);
  loadPins();
  recordNewExtensions();
  bool changed = false;
  for (ExtensionInfo &info : extensions_) {
    const bool pinned = pinned_.contains(info.id);
    if (info.pinned == pinned) continue;
    info.pinned = pinned;
    changed = true;
    emit extensionUpdated(info.id);
  }
  if (changed) emit extensionsChanged();
}

void ExtensionRegistry::loadPins() {
  if (!store_) return;
  store_->sync();
  // The store is the profile's record; ids seen before it was attached
  // (this session) are merged in by recordNewExtensions().
  const QStringList known = store_->value(kKnownKey).toStringList();
  const QStringList pinned = store_->value(kPinnedKey).toStringList();
  QSet<QString> sessionOnly = known_;
  known_ = QSet<QString>(known.cbegin(), known.cend());
  QSet<QString> storedPins(pinned.cbegin(), pinned.cend());
  for (const QString &id : sessionOnly) {
    if (known_.contains(id)) continue;
    // Seen this session before the store was attached: its in-memory pin.
    known_.insert(id);
    if (pinned_.contains(id)) storedPins.insert(id);
  }
  pinned_ = storedPins;
  savePins();
}

void ExtensionRegistry::recordNewExtensions() {
  bool changed = false;
  for (const ExtensionInfo &info : extensions_) {
    if (info.id.isEmpty() || known_.contains(info.id)) continue;
    known_.insert(info.id);
    pinned_.insert(info.id);  // a new extension is pinned, as in Chrome
    changed = true;
  }
  if (changed) savePins();
}

void ExtensionRegistry::savePins() {
  if (!store_) return;
  QStringList known(known_.cbegin(), known_.cend());
  QStringList pinned(pinned_.cbegin(), pinned_.cend());
  known.sort();
  pinned.sort();
  store_->setValue(kKnownKey, known);
  store_->setValue(kPinnedKey, pinned);
  store_->sync();
}

void ExtensionRegistry::updateFromHost(const QJsonArray &extensions) {
  QList<ExtensionInfo> next;
  next.reserve(extensions.size());
  for (const QJsonValue &value : extensions) {
    if (!value.isObject()) continue;
    ExtensionInfo info = ExtensionInfo::fromHostJson(value.toObject());
    if (info.id.isEmpty()) continue;
    bool duplicate = false;
    for (const ExtensionInfo &seen : next) duplicate = duplicate || seen.id == info.id;
    if (duplicate) continue;
    // An offer from a notice applies until the installed version reaches it.
    const QString offered = offeredUpdates_.value(info.id);
    if (!offered.isEmpty()) {
      if (reached(info.version, offered)) offeredUpdates_.remove(info.id);
      else if (info.updateAvailable.isEmpty()) info.updateAvailable = offered;
    }
    if (reached(info.version, info.updateAvailable)) info.updateAvailable.clear();
    next.append(std::move(info));
  }
  const QList<ExtensionInfo> previous = std::exchange(extensions_, std::move(next));
  recordNewExtensions();
  for (ExtensionInfo &info : extensions_) info.pinned = pinned_.contains(info.id);

  bool changed = previous.size() != extensions_.size();
  for (const ExtensionInfo &info : extensions_) {
    const ExtensionInfo *before = nullptr;
    for (const ExtensionInfo &old : previous)
      if (old.id == info.id) before = &old;
    if (before && sameState(*before, info)) continue;
    changed = true;
    emit extensionUpdated(info.id);
  }
  for (const ExtensionInfo &old : previous) {
    if (find(old.id)) continue;
    changed = true;
    emit extensionUpdated(old.id);
  }
  if (changed) emit extensionsChanged();
}

ThemeAddonInfo ThemeAddonInfo::fromHostJson(const QJsonObject &object) {
  ThemeAddonInfo info;
  info.id = object.value(QStringLiteral("id")).toString();
  info.name = object.value(QStringLiteral("name")).toString();
  info.version = object.value(QStringLiteral("version")).toString();
  info.description = object.value(QStringLiteral("description")).toString();
  info.active = object.value(QStringLiteral("active")).toBool();
  info.userDisabled = object.value(QStringLiteral("userDisabled")).toBool();
  info.signedVerified = object.value(QStringLiteral("signedVerified")).toBool();
  info.removable = object.value(QStringLiteral("removable")).toBool();
  info.hasImage = object.value(QStringLiteral("hasImage")).toBool();
  info.colorScheme = object.value(QStringLiteral("colorScheme")).toString();
  const QJsonObject colors = object.value(QStringLiteral("colors")).toObject();
  for (auto it = colors.begin(); it != colors.end(); ++it) info.colors.insert(it.key(), it.value().toString());
  return info;
}

const ThemeAddonInfo *ExtensionRegistry::activeTheme() const {
  for (const ThemeAddonInfo &theme : themes_)
    if (theme.active) return &theme;
  return nullptr;
}

void ExtensionRegistry::updateThemesFromHost(const QJsonArray &themes) {
  QList<ThemeAddonInfo> next;
  for (const QJsonValue &value : themes) {
    ThemeAddonInfo info = ThemeAddonInfo::fromHostJson(value.toObject());
    if (info.id.isEmpty()) continue;
    bool duplicate = false;
    for (const ThemeAddonInfo &seen : next) duplicate = duplicate || seen.id == info.id;
    // Gecko wears one theme at a time; a second "active" one is not believed.
    if (info.active)
      for (const ThemeAddonInfo &seen : next) info.active = info.active && !seen.active;
    if (!duplicate) next.append(std::move(info));
  }
  if (themesKnown_ && next == themes_) return;
  themes_ = std::move(next);
  themesKnown_ = true;
  emit themesChanged();
}

void ExtensionRegistry::applyUpdateNotice(const QString &id, const QString &state, const QString &currentVersion,
                                          const QString &availableVersion, const QString &error) {
  if (id.isEmpty()) return;
  if (state == QLatin1String("available") && !availableVersion.isEmpty()) {
    offeredUpdates_.insert(id, availableVersion);
  } else if (state == QLatin1String("installed")) {
    offeredUpdates_.remove(id);
  }
  if (ExtensionInfo *info = findMutable(id)) {
    const QString offered = offeredUpdates_.value(id);
    if (info->updateAvailable != offered) {
      info->updateAvailable = offered;
      emit extensionUpdated(id);
      emit extensionsChanged();
    }
  }
  emit updateNotice(id, state, currentVersion, availableVersion, error);
}

void ExtensionRegistry::applyInstallNotice(const QJsonObject &event) {
  const QString phase = event.value(QStringLiteral("phase")).toString();
  if (phase == QLatin1String("confirm")) {
    emit installRequested(ExtensionInstallRequest::fromHostJson(event));
    return;
  }
  const bool installed = phase == QLatin1String("installed");
  if (!installed && phase != QLatin1String("failed")) return;
  const QString id = event.value(QStringLiteral("id")).toString();
  // Installed by the user: a later removal starts over (pinned by default).
  emit installFinished(event.value(QStringLiteral("tabId")).toString(), id,
                       event.value(QStringLiteral("name")).toString(), event.value(QStringLiteral("version")).toString(),
                       installed, installed ? QString() : event.value(QStringLiteral("code")).toString());
}

void ExtensionRegistry::applySidebarNotice(const QString &windowId, const QString &extensionId, bool open,
                                           const QString &title) {
  if (extensionId.isEmpty()) return;
  // One sidebar per window: a newly opened one replaces the others there.
  if (open) {
    for (auto it = openSidebars_.begin(); it != openSidebars_.end();) {
      if (it.key().first == windowId && it.key().second != extensionId) it = openSidebars_.erase(it);
      else ++it;
    }
    openSidebars_.insert({windowId, extensionId}, title);
  } else {
    openSidebars_.remove({windowId, extensionId});
  }
  emit sidebarChanged(windowId, extensionId, open, title);
}

bool ExtensionRegistry::isSidebarOpen(const QString &windowId, const QString &extensionId) const {
  return openSidebars_.contains({windowId, extensionId});
}

void ExtensionRegistry::clear() {
  openSidebars_.clear();
  if (themesKnown_) {
    themes_.clear();
    themesKnown_ = false;
    emit themesChanged();
  }
  if (extensions_.isEmpty()) return;
  const QList<ExtensionInfo> previous = std::exchange(extensions_, {});
  for (const ExtensionInfo &info : previous) emit extensionUpdated(info.id);
  emit extensionsChanged();
}

void ExtensionRegistry::forget(const QString &id) {
  if (id.isEmpty()) return;
  offeredUpdates_.remove(id);
  const bool wasKnown = known_.remove(id);
  const bool wasPinned = pinned_.remove(id);
  if (wasKnown || wasPinned) savePins();
}

}  // namespace dalinira::engine
