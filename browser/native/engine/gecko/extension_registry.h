#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <memory>
#include <utility>

class QSettings;

namespace dalinira::engine {

// One WebExtension as the Gecko host reports it (extensions-list). Every
// extension, bundled or not, is described the same way.
struct ExtensionInfo {
  QString id;
  QString name;
  QString description;
  QString version;
  QByteArray icon;           // PNG bytes of the extension's own icon; may be empty
  bool enabled = false;      // running (Gecko's isActive)
  bool userDisabled = false; // switched off by the user
  bool pinned = false;       // shown in the toolbar (per profile, ExtensionRegistry)
  QString popupUrl;          // moz-extension:// popup of its toolbar action; may be empty
  QString optionsUrl;        // moz-extension:// options page; may be empty
  QString baseUrl;           // moz-extension://<uuid>/ while it runs; empty otherwise
  QStringList permissions;      // API permissions (tabs, storage, ...)
  QStringList origins;          // site access: host permissions (<all_urls>, *://*.example.com/*)
  bool privateBrowsingAllowed = false;    // runs in private windows
  bool canChangePrivateBrowsing = false;  // the user may change that
  QString autoUpdate = QStringLiteral("default");  // default, on or off (Gecko's applyBackgroundUpdates)
  bool signedVerified = false;  // Mozilla signature verified by Gecko
  int signedState = -1;
  bool policyAllowed = false;   // on DaliNira's allow list
  bool canToggle = false;
  bool removable = false;
  QString updateAvailable;      // offered version, empty when none
  // DaliNira's support of it (DaliNiraExtensionPolicy): tested by DaliNira;
  // support full, partial (APIs DaliNira lacks: unsupported) or unknown.
  bool tested = false;
  QString support = QStringLiteral("unknown");
  QStringList unsupported;
  bool hasSidebar = false;      // a sidebar panel (sidebar_action), while it runs

  bool hasOptions() const { return !optionsUrl.isEmpty(); }
  // An entry of the host's extensions-list event (already validated by
  // GeckoIpcServer). Pinned state is not part of it.
  static ExtensionInfo fromHostJson(const QJsonObject &object);
};

// One Firefox theme the user installed, as the host reports it
// (extensions-list "themes"): its colors only, never its images.
struct ThemeAddonInfo {
  QString id;
  QString name;
  QString version;
  QString description;
  bool active = false;          // the theme Gecko wears (one at a time)
  bool userDisabled = false;
  bool signedVerified = false;
  bool removable = false;
  bool hasImage = false;        // it has images DaliNira does not show
  QString colorScheme;          // "", light or dark (theme.properties.color_scheme)
  QHash<QString, QString> colors;  // Firefox theme.colors key -> "#rrggbb"

  // An entry of the host's "themes" (already validated by GeckoIpcServer).
  static ThemeAddonInfo fromHostJson(const QJsonObject &object);
  bool operator==(const ThemeAddonInfo &) const = default;
};

// Each extension's action on a tab, as the toolbar shows it: its toolbar
// action (browserAction/action, extension-action events without kind or with
// kind "browser") and, for an extension with no visible toolbar action, its
// address-bar action (pageAction, kind "page"), as Chrome shows every
// extension's action in the toolbar. A page action keeps "kind": "page".
inline QHash<QString, QJsonObject> mergeExtensionActions(const QHash<QString, QJsonObject> &browserActions,
                                                         const QHash<QString, QJsonObject> &pageActions) {
  QHash<QString, QJsonObject> merged = browserActions;
  for (auto it = pageActions.cbegin(); it != pageActions.cend(); ++it) {
    const QJsonObject browser = browserActions.value(it.key());
    if (browser.value(QStringLiteral("visible")).toBool()) continue;
    if (!it.value().value(QStringLiteral("visible")).toBool() && browserActions.contains(it.key())) continue;
    merged.insert(it.key(), it.value());
  }
  return merged;
}
// A host extension-action event, stored by the toolbar's rule above.
inline void storeExtensionAction(QHash<QString, QJsonObject> &browserActions, QHash<QString, QJsonObject> &pageActions,
                                 const QJsonObject &event) {
  const QString extensionId = event.value(QStringLiteral("extensionId")).toString();
  if (event.value(QStringLiteral("kind")) == QLatin1String("page")) pageActions.insert(extensionId, event);
  else browserActions.insert(extensionId, event);
}

// A host request for the user's consent (extension-install "confirm"):
// an install from addons.mozilla.org (kind amo), optional permissions a
// running extension asks for (optional) or an update's new permissions
// (update). Answered with GeckoSession::answerExtensionInstall(requestId).
struct ExtensionInstallRequest {
  QString requestId;
  QString kind;
  QString tabId;
  QString id;
  QString name;
  QString version;
  QString description;
  QStringList permissions;
  QStringList origins;
  QString installedVersion;
  bool privateBrowsingAllowed = false;
  bool tested = false;
  QString support;
  QStringList unsupported;
  QString addonType = QStringLiteral("extension");  // extension or theme

  bool isTheme() const { return addonType == QLatin1String("theme"); }
  static ExtensionInstallRequest fromHostJson(const QJsonObject &object);
};

// The extensions of one Gecko session: one generic model for the browser
// (toolbar, menus, settings), fed by GeckoSession from host events.
//
// Pinned state is kept per profile in an INI file (attachPinnedStore, the
// profile's browser-preferences.ini): "extensions/pinned" lists the pinned
// ids and "extensions/known" every id seen. An extension seen for the first
// time is pinned (as in Chrome); one the user unpinned stays unpinned.
// Without a store (tests, a Tor session) pins live in memory only.
class ExtensionRegistry : public QObject {
  Q_OBJECT

 public:
  explicit ExtensionRegistry(QObject *parent = nullptr);
  ~ExtensionRegistry() override;

  QList<ExtensionInfo> extensions() const { return extensions_; }
  // The extension with this id, or nullptr.
  const ExtensionInfo *find(const QString &id) const;
  bool contains(const QString &id) const { return find(id) != nullptr; }
  bool isEnabled(const QString &id) const;
  // The running extension whose moz-extension:// page `url` is, or nullptr.
  const ExtensionInfo *findByUrl(const QUrl &url) const;

  bool isPinned(const QString &id) const;
  void setPinned(const QString &id, bool pinned);
  // Ids of the installed, pinned extensions, in the host's order.
  QStringList pinnedIds() const;

  // The profile's settings file. Pins load from it at once; new extensions
  // already listed are recorded.
  void attachPinnedStore(const QString &iniPath);
  bool hasPinnedStore() const { return static_cast<bool>(store_); }

  // GeckoSession: the host's inventory replaced the previous one.
  void updateFromHost(const QJsonArray &extensions);

  // Firefox themes the host reported (extensions-list "themes"); none known
  // before the first report or after clear().
  QList<ThemeAddonInfo> themes() const { return themes_; }
  bool themesKnown() const { return themesKnown_; }
  // The theme Gecko wears, or nullptr.
  const ThemeAddonInfo *activeTheme() const;
  // GeckoSession: the host's theme list replaced the previous one.
  void updateThemesFromHost(const QJsonArray &themes);
  // GeckoSession: a host update notice (state: available, installing,
  // installed or failed).
  void applyUpdateNotice(const QString &id, const QString &state, const QString &currentVersion,
                         const QString &availableVersion, const QString &error);
  // GeckoSession: the host session ended; its inventory is unknown until the
  // next one reports. Pins are kept.
  void clear();
  // GeckoSession: the user removed this extension. A later install of it is
  // a new extension again (pinned by default).
  void forget(const QString &id);
  // GeckoSession: an extension-install event (already validated).
  void applyInstallNotice(const QJsonObject &event);
  // GeckoSession: an extension-sidebar event: whether that extension's
  // sidebar is open in display window windowId (the window of the event's
  // tab; empty for the single window of a host without multi-window-v1).
  void applySidebarNotice(const QString &windowId, const QString &extensionId, bool open, const QString &title);
  // Whether the extension's sidebar was last reported open in that window.
  bool isSidebarOpen(const QString &windowId, const QString &extensionId) const;

 signals:
  // The inventory changed (an extension was added, removed or changed).
  void extensionsChanged();
  // The Firefox themes changed (installed, removed, switched on or off), or
  // became unknown (clear()).
  void themesChanged();
  // One extension's state changed (enabled, version, pin, update offer, ...).
  void extensionUpdated(const QString &id);
  // A host update notice for one extension.
  void updateNotice(const QString &id, const QString &state, const QString &currentVersion,
                    const QString &availableVersion, const QString &error);
  // The host asks for the user's consent (extension-install "confirm").
  void installRequested(const dalinira::engine::ExtensionInstallRequest &request);
  // A web install ended: installed, or failed with a code (unavailable,
  // private-window, origin-not-allowed, not-allowed, unsupported, unsigned,
  // busy, corrupt, incompatible, fullscreen or failed). tabId may be empty.
  void installFinished(const QString &tabId, const QString &id, const QString &name, const QString &version,
                       bool installed, const QString &code);
  // An extension's sidebar opened or closed.
  void sidebarChanged(const QString &windowId, const QString &extensionId, bool open, const QString &title);

 private:
  void loadPins();
  void recordNewExtensions();
  void savePins();
  ExtensionInfo *findMutable(const QString &id);

  QList<ExtensionInfo> extensions_;
  QList<ThemeAddonInfo> themes_;
  bool themesKnown_ = false;
  QSet<QString> pinned_;
  QSet<QString> known_;
  // Offered updates from notices, kept until the installed version reaches
  // them (Gecko may install an update by itself, without an "installed"
  // notice).
  QHash<QString, QString> offeredUpdates_;
  // Open sidebars: (window id, extension id) -> title.
  QHash<std::pair<QString, QString>, QString> openSidebars_;
  std::unique_ptr<QSettings> store_;
};

}  // namespace dalinira::engine
