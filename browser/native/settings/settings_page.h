#pragma once

#include <QHash>
#include <QStringList>
#include <QUrl>
#include <QWidget>

#include "browser_icons.h"
#include "core/swap_safety.h"

#include <functional>
#include <vector>

class BrowserProfileService;
class WebAudioEffectsController;
class QComboBox;
class QFrame;
class QLineEdit;
class QLabel;
class QListWidget;
class QShowEvent;
class QStackedWidget;
class QUuid;
class PrivacyDetailSubpage;
class SitePermissionDetailSubpage;

namespace dalinira {
class TabArchiver;
class TabPerformanceManager;
namespace core {
class WorkspaceRegistry;
}
namespace engine {
class ContainerRegistry;
}
}

// Trusted native browser chrome. It is never loaded into a web renderer and
// intentionally exposes no QObject or settings bridge to web content.
class SettingsPage final : public QWidget {
  Q_OBJECT
 public:
  enum class Category {
    Startup,
    Appearance,
    Performance,
    Content,
    Privacy,
    Search,
    Passwords,
    Bookmarks,
    History,
    Downloads,
    Languages,
    Extensions,
    Accessibility,
    Shortcuts,
    System,
    Reset,
    Listening,
    About,
    WebApps,
    Features,
    Containers
  };

  struct Hooks {
    std::function<QString()> searchEngine;
    std::function<void(const QString &)> setSearchEngine;
    std::function<void()> syncNewTabs;
    std::function<void()> openNewTabCustomizer;
    std::function<void()> refreshBookmarks;
    std::function<void()> refreshBookmarkBarVisibility;
    std::function<void()> refreshTabStyle;
    std::function<QString()> layoutMode;
    std::function<void(const QString &)> setLayoutMode;
    std::function<void(const QString &)> setTheme;
    std::function<void(bool)> setSidePanelAutoHide;
    std::function<void(bool)> setSidePanelBookmarks;
    std::function<void(bool)> setSidePanelIconStrip;
    std::function<void(bool)> setSidePanelTranslucent;
    std::function<void(int)> setSidePanelOpacity;
    std::function<void(int)> setSidePanelBlur;
    std::function<void(bool)> setCompactTopBar;
    std::function<void(bool)> setTopBarAutoHide;
    std::function<void()> reopenOnboarding;
    std::function<dalinira::TabPerformanceManager *()> performanceManager;
    // Whether sleeping tabs can be compressed here (tests inject the answer).
    // Unset: this computer's swap.
    std::function<dalinira::SwapSafety()> swapSafety;
    std::function<bool(const QString &id)> openWebApp;
    // Decides the Privacy & Security page's "Restore defaults" confirmation
    // (tests inject the answer instead of a modal dialog). Unset: DaliNira's
    // standard confirmation dialog, with Cancel as the default button.
    std::function<bool(QWidget *parent, const QString &title, const QString &text)> confirmPrivacyReset;
    // Containers (Gecko). containerRegistry unset or null: unavailable.
    // Each change reaches the host; the list follows the registry.
    std::function<dalinira::engine::ContainerRegistry *()> containerRegistry;
    std::function<void(const QString &name, const QString &color)> addContainer;
    std::function<void(int id, const QString &name, const QString &color, const QString &icon)> updateContainer;
    // Open tabs in the container, in every window.
    std::function<int(int id)> containerTabCount;
    // Closes the container's tabs everywhere, then deletes it with its data;
    // done(false) when the host refused.
    std::function<void(int id, std::function<void(bool deleted)> done)> deleteContainer;
    // Workspaces (the profile's registry); unset or null: no workspaces card.
    std::function<dalinira::core::WorkspaceRegistry *()> workspaceRegistry;
    // Open tabs in the workspace, in every window (the delete confirmation).
    std::function<int(const QUuid &id)> workspaceTabCount;
    // Settings › Features: the web audio effects (and its microphone
    // effects); unset or null: no audio rows. openAudioEffects opens the
    // Audio Effects page.
    std::function<WebAudioEffectsController *()> audioEffects;
    std::function<void()> openAudioEffects;
    // The profile's tab archive; unset or null: no archive settings.
    std::function<dalinira::TabArchiver *()> tabArchiver;
  };

  SettingsPage(BrowserProfileService *profileService, Hooks hooks, QWidget *parent = nullptr);
  void setCategory(Category category);
  // The category the sidebar shows.
  Category currentCategory() const;
  // Settings › Features: every feature row, and the switches of those
  // features on their own pages, show the stored value again (run when a
  // category is shown and after a Features row changes).
  void syncFeatureSwitches();
  // Content › one permission's site list (site controls "Yönet").
  void openSitePermission(const QString &key);
  QString openedSitePermission() const { return openedSitePermission_; }
  // Privacy › one detail page (e.g. "thirdPartyCookies").
  void openPrivacyDetail(const QString &key);
  void refreshPreferences();
  void refreshAppearance();
  void syncLayoutSelection();
  // Shows the stored bookmarks bar preference (changed in another window,
  // in the other section, or by the bookmarks bar shortcut).
  void syncBookmarkBarControls();

 signals:
  void navigateRequested(const QUrl &url);
  // A mailto: draft for the user's own mail client, never a tab navigation.
  void emailRequested(const QUrl &url);
  void appearanceResetRequested();
  void webAppsChanged();

 protected:
  void showEvent(QShowEvent *event) override;

 private:
  QString selectedLayoutId() const;
  QWidget *createStartupSection();
  QWidget *createAppearanceSection();
  QWidget *createPerformanceSection();
  // Null without a tab archive (private and web app windows).
  QWidget *createTabArchiveCard(QWidget *parent);
  QWidget *createContentSection();
  QWidget *createPrivacySection();
  QWidget *createSearchSection();
  QWidget *createPasswordsSection();
  QWidget *createDownloadsSection();
  QWidget *createBookmarksSection();
  QWidget *createHistorySection();
  QWidget *createLanguagesSection();
  QWidget *createExtensionsSection();
  // DaliNira's own tools (not WebExtensions) and their toolbar buttons.
  QWidget *createFeaturesSection();
  QFrame *createFeatureSwitchesCard(QWidget *parent);
  QWidget *createWebAppsSection();
  QWidget *createContainersSection();
  // Web app windows' quick-access button: shown or not, items and their order.
  QWidget *createWebAppQuickLauncherCard(QWidget *parent);
  QWidget *createShortcutsSection();
  QWidget *createSystemSection();
  QWidget *createResetSection();
  QWidget *createListeningSection();
  QWidget *createAboutSection();
  void addCategory(Category category, BrowserIcon icon, const QString &name, const QString &keywords, std::function<QWidget *()> factory);
  void addSidebarSeparator();
  void ensureSection(int index);
  void selectCategory(int index);
  void applyFilter(const QString &query);
  void retranslateUi();

  BrowserProfileService *profileService_ = nullptr;
  Hooks hooks_;
  QListWidget *sidebar_ = nullptr;
  QStackedWidget *content_ = nullptr;
  QLineEdit *search_ = nullptr;
  QLabel *title_ = nullptr;
  QComboBox *uiLangCombo_ = nullptr;
  QStackedWidget *contentStack_ = nullptr;
  SitePermissionDetailSubpage *contentSubpage_ = nullptr;
  QString openedSitePermission_;
  std::function<void(const QString &)> openSitePermissionHook_;
  std::function<void(const QString &)> openPrivacyDetailHook_;
  std::function<void()> updateContentSubtitles_;
  QStackedWidget *privacyStack_ = nullptr;
  PrivacyDetailSubpage *privacySubpage_ = nullptr;
  std::function<void()> updatePrivacySubtitles_;
  std::function<void()> refreshPrivacy_;
  std::function<void()> refreshPasswords_;
  std::function<void()> refreshHistory_;
  std::function<void()> refreshBookmarks_;
  std::function<void()> refreshWebApps_;
  // Features rows: re-read each from its feature (set by the Features page).
  std::vector<std::function<void()>> featureRowSyncs_;
  std::function<void()> refreshContainers_;
  std::function<void()> refreshStartup_;
  std::function<void()> refreshDefaultBrowser_;
  // Lists built from composed/runtime strings; re-run after a language switch.
  std::vector<std::function<void()>> languageRefreshers_;
  // Appearance and Bookmarks both show the bookmarks bar preference.
  std::vector<std::function<void()>> bookmarkBarSyncers_;
  QHash<int, std::function<QWidget *()>> sectionFactories_;
  QHash<Category, int> categoryIndexes_;
  QHash<int, QString> searchKeywords_;
  QHash<int, int> contentSidebarRows_;
};
