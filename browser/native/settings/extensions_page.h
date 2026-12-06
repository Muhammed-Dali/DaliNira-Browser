#pragma once

#include "engine/gecko/extension_registry.h"

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QWidget>

#include <functional>
#include <optional>

class QAction;
class QDialog;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;
class QToolButton;
class QVBoxLayout;

// DaliNira's extensions manager (dalinira://extensions), laid out like
// Firefox's about:addons: a sidebar (DaliNira's icon and "Add-ons" at the
// top; Recommendations, Extensions, Themes; DaliNira Settings and Add-ons
// Support at the bottom), "Find more add-ons" (addons.mozilla.org) above
// the content, and the views: the installed extensions in Enabled and
// Disabled sections (icon, name, version, description, on/off, a ⋯ menu)
// under "Manage your extensions" and its tools menu (check for updates,
// install from file, update automatically, reset to automatic updates,
// extension shortcuts), the recommended extensions (DaliNira's tested list,
// a local list: no personalised AMO recommendations), the details of one
// (permissions, site access, signature, version, automatic updates, private
// windows) and Themes (DaliNira's own appearance settings).
//
// It is a native page with the Settings style sheet (settings-page), as the
// browser's other own pages are; Settings > Extensions points here. Every
// action goes through Hooks (BrowserWindow: the Gecko session), so the page
// holds no engine code and tests can drive it.
class ExtensionsPage : public QWidget {
  Q_OBJECT

 public:
  // A file install the host prepared (GeckoSession::prepareExtensionInstall
  // with status "ready"): what the confirmation shows.
  struct PreparedInstall {
    QString installId;
    QString id;
    QString name;
    QString version;
    QString description;
    QString installedVersion;  // the version already installed; empty if none
    QStringList permissions;
    QStringList origins;
    bool privateBrowsingAllowed = false;
    // DaliNira's support of it (DaliNiraExtensionPolicy).
    bool tested = false;
    QString support = QStringLiteral("unknown");
    QStringList unsupported;
    bool theme = false;  // a Firefox theme (colors and images, no code)
    // The host's answer, checked (bounded strings, a 32-hex install id).
    static std::optional<PreparedInstall> fromHostJson(const QJsonObject &data);
  };
  struct InstallAnswer {
    bool accepted = false;
    bool allowPrivate = false;
  };
  // What an install confirmation shows. kind: file (an .xpi the user
  // chose), amo ("Add to Firefox" on addons.mozilla.org), update (an
  // update's new permissions) or optional (permissions a running extension
  // asks for).
  struct InstallPrompt {
    QString kind = QStringLiteral("file");
    QString name;
    QString version;
    QString installedVersion;
    QStringList permissions;
    QStringList origins;
    bool privateBrowsingAllowed = false;
    bool tested = false;
    QString support = QStringLiteral("unknown");
    QStringList unsupported;
    // A Firefox theme: no permissions and no private-window choice; the
    // dialog says what DaliNira shows of it.
    bool theme = false;
  };
  static InstallPrompt promptFor(const PreparedInstall &install);
  static InstallPrompt promptFor(const dalinira::engine::ExtensionInstallRequest &request);
  // Firefox's "Add X?" prompt, not yet shown: accepted is Add (Allow,
  // Update); its "extensions-install-private" check box, when there is one,
  // is the private-window answer (allowsPrivate).
  static QDialog *createInstallDialog(QWidget *parent, const InstallPrompt &prompt);
  static bool allowsPrivate(QDialog *dialog);
  // "This extension is not fully supported in DaliNira" and the missing
  // APIs, for a partly supported one; empty otherwise.
  static QString supportWarning(const InstallPrompt &prompt);
  // addons.mozilla.org's extension search for `query` (its extensions home
  // when empty), in the UI language when AMO has it.
  static QUrl amoSearchUrl(const QString &query, const QString &language);
  // An extension's page on addons.mozilla.org (slug: [a-z0-9-]+), where
  // "Add to Firefox" installs it.
  static QUrl amoAddonUrl(const QString &slug, const QString &language);
  // Mozilla's help page on finding and installing add-ons.
  static QUrl supportUrl();
  // addons.mozilla.org's home page ("Explore extensions").
  static QUrl amoHomeUrl(const QString &language);
  // addons.mozilla.org's themes ("Find Firefox themes").
  static QUrl amoThemesUrl(const QString &language);
  // A recommended extension: one DaliNira tested (DaliNiraExtensionPolicy).
  struct Recommendation {
    QString id;
    QString slug;  // its addons.mozilla.org page
    QString name;
    QString author;
    QString descriptionKey;
    // addons.mozilla.org's figures when the list was made (kStatsDate): the
    // average rating (0-5), how many rated, average daily users. Built in,
    // like the icons: the page asks Mozilla for nothing.
    double rating = 0;
    int ratingCount = 0;
    int users = 0;
  };
  static constexpr const char *kStatsDate = "2026-12-06";
  static const QList<Recommendation> &recommendations();
  // Its icon (addons.mozilla.org's, built in: ":/extension-icons/<slug>.png");
  // empty if the build has none.
  static QByteArray recommendationIcon(const Recommendation &recommendation);
  // error: empty when the host answered (data is its answer), else a code
  // (file-unreadable, file-too-large, session-not-ready, a host error code).
  using HostCallback = std::function<void(const QString &error, const QJsonObject &data)>;

  struct Hooks {
    std::function<QList<dalinira::engine::ExtensionInfo>()> extensions;
    // Ask the host for its inventory again (the page refreshes on the
    // registry's change).
    std::function<void()> refresh;
    // GeckoSession::manageExtension operations (enable, disable, uninstall,
    // open_options, allow_private, deny_private, auto_update_*).
    std::function<void(const QString &id, const QString &operation)> manage;
    std::function<void(const QString &id)> checkUpdate;
    std::function<void(const QString &id)> installUpdate;
    std::function<void(const QString &path, HostCallback done)> prepareInstall;
    std::function<void(const QString &installId, bool accept, bool allowPrivate, HostCallback done)> commitInstall;
    // A private window shows the extensions but changes nothing.
    bool readOnly = false;
    // Dialogs; tests answer them instead. Unset: the standard dialogs.
    std::function<QString(QWidget *parent)> chooseFile;
    std::function<InstallAnswer(QWidget *parent, const PreparedInstall &install)> confirmInstall;
    std::function<bool(QWidget *parent, const QString &title, const QString &text)> confirm;
    std::function<void(QWidget *parent, const QString &title, const QString &text, bool error)> notify;
    // "Find more extensions": opens that addons.mozilla.org page (or
    // supportUrl()) in a new Gecko tab.
    std::function<void(const QUrl &url)> openAmo;
    // "Check for updates" for every extension: one answer for all.
    std::function<void()> checkAllUpdates;
    // "Update add-ons automatically" (GeckoBackend::extensionAutoUpdate).
    std::function<bool()> autoUpdate;
    std::function<void(bool enabled)> setAutoUpdate;
    // DaliNira's Settings: "appearance" for Themes, empty for the first page.
    std::function<void(const QString &section)> openSettings;
    // Themes: DaliNira's own (theme_catalog) and the light / dark / system
    // appearance, applied to every window.
    std::function<void(const QString &themeId)> applyTheme;
    std::function<void(const QString &mode)> setAppearanceMode;
    // Firefox themes installed in the profile (the registry's); switched on,
    // off and removed through manage (enable, disable, uninstall).
    std::function<QList<dalinira::engine::ThemeAddonInfo>()> firefoxThemes;
  };

  explicit ExtensionsPage(Hooks hooks, QWidget *parent = nullptr);

  // Rebuilds the list (and the open details view) from Hooks::extensions.
  void refresh();
  void showList();
  void showRecommendations();
  void showThemes();
  // The details of one extension; the list when it is not installed.
  void showDetails(const QString &id);
  // The extension whose details are shown; empty on the list.
  QString detailsId() const { return detailsId_; }
  // "Install from file (.xpi)": choose, prepare, confirm, install.
  void installFromFile();
  void refreshAppearance();

  // Human-readable texts, as Firefox words them; empty for a permission the
  // install confirmation does not list (storage, alarms, ...).
  static QString permissionDescription(const QString &permission);
  // What the extension's host permissions give it, one line each.
  static QStringList siteAccessDescriptions(const QStringList &origins);
  // The message for a prepare status or an error code (file: the file name).
  static QString installErrorText(const QString &statusOrCode, const QString &file, const QString &name,
                                  const QString &id);

 signals:
  // A file install finished (installed: the add-on id; empty: cancelled or
  // failed).
  void fileInstallFinished(const QString &id);

 private:
  void retranslate();
  void searchAmo();
  void rebuildList();
  void rebuildDetails();
  void finishPrepare(const QString &file, const QString &error, const QJsonObject &data);
  void showMessage(const QString &text, bool error);
  bool askConfirm(const QString &title, const QString &text);
  void removeExtension(const QString &id, const QString &name);
  QWidget *extensionRow(const dalinira::engine::ExtensionInfo &info, QWidget *parent);
  QWidget *policyCard(QWidget *parent);
  QWidget *recommendationsCard(QWidget *parent, const QList<dalinira::engine::ExtensionInfo> &installed);
  QWidget *recommendationCard(const Recommendation &recommendation, QWidget *parent);
  QWidget *explorePromo(QWidget *parent);
  QWidget *themeCard(const QString &themeId, bool large, QWidget *parent);
  QWidget *firefoxThemeCard(const dalinira::engine::ThemeAddonInfo &theme, bool large, QWidget *parent);
  QList<dalinira::engine::ThemeAddonInfo> firefoxThemes() const;
  void rebuildRecommendations();
  void rebuildThemes();
  void selectCategory(const QString &category);
  void updateToolsMenu();

  Hooks hooks_;
  QLabel *brandIcon_ = nullptr;
  QLabel *title_ = nullptr;
  QListWidget *sidebar_ = nullptr;
  QPushButton *settingsLink_ = nullptr;
  QPushButton *supportLink_ = nullptr;
  QLabel *findMoreLabel_ = nullptr;
  QStackedWidget *views_ = nullptr;   // list, details, recommendations, themes
  QLabel *listHeading_ = nullptr;
  QLabel *listDescription_ = nullptr;
  QToolButton *toolsButton_ = nullptr;
  QAction *checkAllAction_ = nullptr;
  QAction *installAction_ = nullptr;
  QAction *autoUpdateAction_ = nullptr;
  QAction *resetAutoUpdateAction_ = nullptr;
  QAction *shortcutsAction_ = nullptr;
  QWidget *listHost_ = nullptr;
  QVBoxLayout *listLayout_ = nullptr;
  QWidget *detailsHost_ = nullptr;
  QVBoxLayout *detailsLayout_ = nullptr;
  QLabel *recommendationsHeading_ = nullptr;
  QWidget *recommendationsHost_ = nullptr;
  QVBoxLayout *recommendationsLayout_ = nullptr;
  QLabel *themesHeading_ = nullptr;
  QWidget *themesHost_ = nullptr;
  QVBoxLayout *themesLayout_ = nullptr;
  bool themesShowAll_ = false;
  QLineEdit *amoSearch_ = nullptr;
  QPushButton *amoSearchButton_ = nullptr;
  QString detailsId_;
  bool installing_ = false;
};
