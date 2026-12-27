#include "bookmarks/bookmark_visuals.h"
#include "core/simple_mode.h"
#include "notes/notes_panel.h"
#include "notes/notes_settings.h"
#include "translate/translate_service.h"
#include "tor/tor_ui_widgets.h"
#include "bookmarks/bookmarks_library.h"
#include "bookmarks/bookmark_editor.h"
#include "browser_window.h"
#include "desktop_tabs/tab_performance_manager.h"
#include "browser_window_internal.h"
#include "core/browser_icons.h"
#include "core/browser_profile_service.h"
#include "desktop_tabs/tab_strip_widget.h"
#include "desktop_tabs/tab_group_model.h"
#include "passwords/credential_vault.h"
#include "passwords/credential_vault_manager.h"
#include "engine/engine_view.h"
#include "engine/gecko/gecko_engine_view.h"
#include "engine/gecko/gecko_backend.h"
#include "engine/gecko/gecko_session.h"
#include "i18n/i18n.h"
#include "layout/bookmark_bar_controller.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QGuiApplication>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QSettings>
#include <QToolButton>
#include <QHBoxLayout>
#include <QLabel>
#include <QWidgetAction>
#include "desktop_tabs/tab_hover_card.h"
#include "engine/gecko/container_registry.h"
#include "tiling/tile_controller.h"

using dalinira::i18n::I18n;

namespace {
// "Show bookmarks bar" is checked where the bar is available: on New Tab in
// the default mode (as before), on every page when always shown or floating.
bool bookmarkBarShownHere(bool newTabActive, dalinira::layout::BrowserLayoutMode layout) {
  using dalinira::layout::BookmarkBarMode;
  switch (dalinira::layout::currentBookmarkBarMode(layout)) {
    case BookmarkBarMode::AlwaysShow:
    case BookmarkBarMode::AutoHideFloating: return true;
    case BookmarkBarMode::NewTabOnly: return newTabActive;
    case BookmarkBarMode::Never: return false;
  }
  return false;
}
}  // namespace

void BrowserWindow::showMainMenu() {
  QMenu menu(this);
  menu.setStyleSheet(QStringLiteral("QMenu{background:#1b232d;color:#e8eef5;border:1px solid #3a4857;border-radius:9px;padding:6px;} QMenu::item{min-height:25px;padding:5px 30px 5px 30px;border-radius:6px;} QMenu::item:selected{background:#2b3947;} QMenu::item:disabled{color:#6f7b87;} QMenu::separator{height:1px;background:#33404d;margin:6px 8px;} QMenu::icon{padding-left:7px;}"));
  menu.setToolTipsVisible(true);  // why an engine-unsupported item is disabled

  QAction *newTab = menu.addAction(BrowserIcons::icon(BrowserIcon::NewTab), I18n::text(QStringLiteral("menu.new_tab")));
  addShortcutHint(newTab, QStringLiteral("tabs.new"));
  QAction *newWindow = menu.addAction(BrowserIcons::icon(BrowserIcon::Window), I18n::text(QStringLiteral("menu.new_window")));
  newWindow->setObjectName(QStringLiteral("newWindowAction"));
  addShortcutHint(newWindow, QStringLiteral("window.new"));
  QAction *incognito = menu.addAction(BrowserIcons::icon(BrowserIcon::Incognito), I18n::text(QStringLiteral("menu.new_incognito_window")));
  incognito->setObjectName(QStringLiteral("newIncognitoWindowAction"));
  addShortcutHint(incognito, QStringLiteral("window.new_incognito"));
  incognito->setToolTip(shortcutTooltip(QStringLiteral("menu.new_incognito_tooltip"), QStringLiteral("window.new_incognito")));

  const bool simple = dalinira::core::SimpleMode::enabled();
  // Simple mode hides the toolbar's Tor button: Tor is reached from here.
  if (simple && torButton_) {
    QAction *torTab = menu.addAction(torButton_->icon(), I18n::text(QStringLiteral("tor.context_new_tab")));
    torTab->setObjectName(QStringLiteral("newTorTabAction"));
    // After the menu closed: its closing would take the popup with it.
    connect(torTab, &QAction::triggered, this, [this] { QTimer::singleShot(0, this, &BrowserWindow::openTorFromMenu); });
  }

  menu.addSeparator();
  QAction *passwords = menu.addAction(BrowserIcons::icon(BrowserIcon::LangPassword), QStringLiteral("Lang Password"));
  QAction *fillPassword = menu.addAction(BrowserIcons::icon(BrowserIcon::Password), I18n::text(QStringLiteral("menu.fill_password")));
  fillPassword->setObjectName(QStringLiteral("fillPasswordAction"));
  const int currentTabIndex = tabStrip_ ? tabStrip_->currentIndex() : -1;
  const QUrl actionUrl = currentTabIndex >= 0 ? tabActionUrl(currentTabIndex) : QUrl{};
  const bool canFillPassword = !isActiveTabTor() && !isIncognito() && currentEngineView() != nullptr &&
      !currentEngineView()->isPrivateBrowsing() && !currentEngineView()->isLoading() &&
      !currentEngineView()->documentId().isEmpty() &&
      !CredentialVault::canonicalHttpsOrigin(actionUrl).isEmpty() &&
      CredentialVault::canonicalHttpsOrigin(currentEngineView()->url()) ==
          CredentialVault::canonicalHttpsOrigin(actionUrl) &&
      services_.profileService && services_.profileService->isPasswordAutofillEnabled() &&
      services_.profileService->credentialVault() &&
      services_.profileService->credentialVault()->hasMatchingCredential(actionUrl);
  enableForEngine(fillPassword, dalinira::engine::EngineCapability::PasswordAutofill, canFillPassword);
  QAction *history = menu.addAction(BrowserIcons::icon(BrowserIcon::History), I18n::text(QStringLiteral("menu.history")));
  addShortcutHint(history, QStringLiteral("history.open"));
  if (services_.tabArchiver && archiveWindows(services_.profileService).contains(this)) {
    QAction *archive = menu.addAction(BrowserIcons::icon(BrowserIcon::Clock), I18n::text(QStringLiteral("settings.tab_archive.card")));
    archive->setObjectName(QStringLiteral("archivePageAction"));
    connect(archive, &QAction::triggered, this, &BrowserWindow::showArchive);
  }

  QMenu *bookmarksMenu = menu.addMenu(BrowserIcons::icon(BrowserIcon::Bookmark), I18n::text(QStringLiteral("menu.bookmarks")));
  QUrl bookmarkPage = currentTabUrl();
  if (auto *view = qobject_cast<dalinira::engine::GeckoEngineView *>(currentEngineView())) bookmarkPage = view->documentUrl();
  const bool savedPage = services_.profileService && services_.profileService->isBookmarked(bookmarkPage);
  connect(bookmarksMenu->addAction(BookmarkVisuals::icon(savedPage ? BrowserIcon::BookmarkEdit : BrowserIcon::BookmarkAdd), I18n::text(QStringLiteral("library.edit_bookmark"))), &QAction::triggered, this, &BrowserWindow::toggleCurrentBookmark);
  populateBookmarkLocationsMenu(bookmarksMenu);
  bookmarksMenu->addSeparator();
  QAction *toggleBar = bookmarksMenu->addAction(BookmarkVisuals::icon(BrowserIcon::BookmarksToolbar), I18n::text(QStringLiteral("menu.bookmarks_bar")));
  addShortcutHint(toggleBar, QStringLiteral("bookmarks.toggle_bar"));
  toggleBar->setCheckable(true);
  toggleBar->setChecked(bookmarkBarShownHere(isCurrentTabNewTab(), currentLayoutMode()));
  connect(toggleBar, &QAction::triggered, this, &BrowserWindow::toggleBookmarkBar);

  bookmarksMenu->addSeparator();
  QAction *importBookmarksAct = bookmarksMenu->addAction(BookmarkVisuals::icon(BrowserIcon::BookmarksImport), I18n::text(QStringLiteral("menu.import_bookmarks")));
  connect(importBookmarksAct, &QAction::triggered, this, [this] {
    if (!services_.profileService) return;
    const QString filePath = QFileDialog::getOpenFileName(this,
        I18n::text(QStringLiteral("bookmarks.import_title")),
        QDir::homePath(),
        I18n::text(QStringLiteral("settings.bookmarks.html_filter")));
    if (filePath.isEmpty()) return;
    showBookmarksLibrary();
    bookmarksLibrary_->importFromFile(filePath);
  });

  QAction *exportBookmarksAct = bookmarksMenu->addAction(BookmarkVisuals::icon(BrowserIcon::BookmarksExport), I18n::text(QStringLiteral("menu.export_bookmarks")));
  connect(exportBookmarksAct, &QAction::triggered, this, [this] {
    if (!services_.profileService) return;
    const QString filePath = QFileDialog::getSaveFileName(this,
        I18n::text(QStringLiteral("bookmarks.export_title")),
        QDir::homePath() + QStringLiteral("/bookmarks.html"),
        I18n::text(QStringLiteral("settings.bookmarks.html_filter")));
    if (filePath.isEmpty()) return;
    showBookmarksLibrary();
    bookmarksLibrary_->exportToFile(filePath);
  });

  QAction *downloads = menu.addAction(BrowserIcons::icon(BrowserIcon::Download), I18n::text(QStringLiteral("menu.downloads")));
  addShortcutHint(downloads, QStringLiteral("downloads.open"));

  menu.addSeparator();
  QMenu *zoom = menu.addMenu(BrowserIcons::icon(BrowserIcon::Zoom), I18n::text(QStringLiteral("menu.zoom")));
  QAction *zoomOut = zoom->addAction(QStringLiteral("−"));
  const qreal curZoom = currentEngineView() ? currentEngineView()->zoomFactor() : 1.0;
  QAction *zoomReset = zoom->addAction(QStringLiteral("%%%1").arg(qRound(curZoom * 100.0)));
  QAction *zoomIn = zoom->addAction(QStringLiteral("+"));
  const bool hasWebContent = currentEngineView() != nullptr;
  zoomOut->setEnabled(hasWebContent);
  zoomReset->setEnabled(hasWebContent);
  zoomIn->setEnabled(hasWebContent);
  addShortcutHint(zoomOut, QStringLiteral("zoom.out"));
  addShortcutHint(zoomReset, QStringLiteral("zoom.reset"));
  addShortcutHint(zoomIn, QStringLiteral("zoom.in"));

  menu.addSeparator();
  QAction *print = menu.addAction(BrowserIcons::icon(BrowserIcon::Print), I18n::text(QStringLiteral("menu.print")));
  print->setObjectName(QStringLiteral("printPageAction"));
  addShortcutHint(print, QStringLiteral("page.print"));
  enableForEngine(print, dalinira::engine::EngineCapability::Print, hasWebContent);
  connect(print, &QAction::triggered, this, &BrowserWindow::printCurrentPage);

  QAction *printPdf = menu.addAction(BrowserIcons::icon(BrowserIcon::Pdf), I18n::text(QStringLiteral("menu.print_pdf")));
  printPdf->setObjectName(QStringLiteral("printPdfAction"));
  enableForEngine(printPdf, dalinira::engine::EngineCapability::PrintToPdf, hasWebContent);
  connect(printPdf, &QAction::triggered, this, &BrowserWindow::printCurrentPageToPdf);

  QAction *find = menu.addAction(BrowserIcons::icon(BrowserIcon::Search), I18n::text(QStringLiteral("menu.find_in_page")));
  addShortcutHint(find, QStringLiteral("find.open"));
  find->setEnabled(hasWebContent);
  connect(find, &QAction::triggered, this, &BrowserWindow::showFindBar);

  QAction *translate = menu.addAction(BrowserIcons::icon(BrowserIcon::Language),
      I18n::text(QStringLiteral("menu.translate_page")));
  translate->setObjectName(QStringLiteral("translatePageAction"));
  QUrl currentUrl = currentEngineView() ? currentEngineView()->url() : QUrl{};
  if ((currentUrl.isEmpty() || !currentUrl.isValid())
      && currentTabIndex >= 0 && currentTabIndex < tabs_.size()) {
    currentUrl = tabs_[currentTabIndex].url;
  }
  enableForEngine(translate, dalinira::engine::EngineCapability::Translation, hasWebContent
      && (currentUrl.scheme() == QLatin1String("http") || currentUrl.scheme() == QLatin1String("https")));
  connect(translate, &QAction::triggered, this, &BrowserWindow::showTranslatePopup);

  QAction *save = menu.addAction(BrowserIcons::icon(BrowserIcon::Save), I18n::text(QStringLiteral("context.save_page_as")));
  save->setObjectName(QStringLiteral("savePageAction"));
  addShortcutHint(save, QStringLiteral("page.save"));
  enableForEngine(save, savePageCapability(), hasWebContent);
  connect(save, &QAction::triggered, this, &BrowserWindow::saveCurrentPage);

  QMenu *tools = menu.addMenu(BrowserIcons::icon(BrowserIcon::Tools), I18n::text(QStringLiteral("menu.other_tools")));
  QAction *reader = tools->addAction(I18n::text(QStringLiteral("menu.reader_mode")));
  reader->setEnabled(!isActiveTabTor() && hasWebContent && currentUrl.scheme().startsWith(QLatin1String("http")));
  connect(reader, &QAction::triggered, this, &BrowserWindow::showReaderMode);
  QAction *capture = tools->addAction(I18n::text(QStringLiteral("menu.capture_page")));
  capture->setEnabled(!isActiveTabTor() && hasWebContent);
  connect(capture, &QAction::triggered, this, &BrowserWindow::captureVisiblePage);

  QAction *extensionsSettings = tools->addAction(I18n::text(QStringLiteral("settings.category.extensions")));
  connect(extensionsSettings, &QAction::triggered, this, [this] {
    showSettings(SettingsPage::Category::Extensions);
  });

  auto *gecko = qobject_cast<dalinira::engine::GeckoBackend *>(
      dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
  const QPointer<dalinira::engine::GeckoSession> session(gecko ? gecko->session() : nullptr);
  // One submenu per installed, signed, allowed extension: on/off and remove.
  const QList<dalinira::engine::ExtensionInfo> extensions =
      !isIncognito() && session ? session->extensionRegistry()->extensions() : QList<dalinira::engine::ExtensionInfo>{};
  for (const dalinira::engine::ExtensionInfo &extension : extensions) {
    if (!extension.policyAllowed || !extension.signedVerified) continue;
    const QString id = extension.id;
    const QString title = extension.name;
    auto *submenu = tools->addMenu(title);
    const auto manage = [this, session, id, title](const QString &operation) {
      if (!session || !session->extensionRegistry()->contains(id)) return;
      auto *request = session->manageExtension(id, operation);
      if (!request) return;
      connect(request, &dalinira::engine::GeckoRequest::finished, this, [this, title](const QString &status) {
        if (status != QLatin1String("completed"))
          QMessageBox::warning(this, title, I18n::text(QStringLiteral("extensions.manage_failed")).arg(title));
      });
    };
    const bool disabled = extension.userDisabled;
    auto *toggle = submenu->addAction(I18n::text(QStringLiteral("extensions.enabled")));
    toggle->setCheckable(true);
    toggle->setChecked(!disabled);
    toggle->setEnabled(extension.canToggle);
    connect(toggle, &QAction::triggered, this, [manage, disabled] {
      manage(disabled ? QStringLiteral("enable") : QStringLiteral("disable"));
    });
    auto *remove = submenu->addAction(I18n::text(QStringLiteral("common.remove")));
    remove->setEnabled(extension.removable);
    connect(remove, &QAction::triggered, this, [this, manage, title] {
      if (QMessageBox::question(this, title, I18n::text(QStringLiteral("settings.extensions.remove_confirm")).arg(title),
                                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes)
        manage(QStringLiteral("uninstall"));
    });
  }

  menu.addSeparator();
  QAction *help = menu.addAction(BrowserIcons::icon(BrowserIcon::Help), I18n::text(QStringLiteral("menu.help"))); help->setEnabled(false);
  QAction *mediaPlayerAction = menu.addAction(BrowserIcons::icon(BrowserIcon::Play), I18n::text(QStringLiteral("menu.media_player")));
  mediaPlayerAction->setObjectName(QStringLiteral("mediaPlayerAction"));
  if (dalinira::notes::NotesSettings::instance().enabled() && !webApp_) {
    QAction *notes = menu.addAction(BrowserIcons::icon(BrowserIcon::Pencil), I18n::text(QStringLiteral("menu.notes")));
    notes->setObjectName(QStringLiteral("notesAction"));
    notes->setCheckable(true);
    notes->setChecked(notesPanel_ != nullptr);
    addShortcutHint(notes, QStringLiteral("dalinira.notes"));
    connect(notes, &QAction::triggered, this, &BrowserWindow::toggleNotesPanel);
  }
  QAction *audioEffectsAction = menu.addAction(QIcon(QStringLiteral(":/side-widget-icons/sound-effects.svg")), I18n::text(QStringLiteral("menu.audio_effects")));
  QAction *eqPresetsAction = menu.addAction(QIcon(QStringLiteral(":/side-widget-icons/eq-presets.svg")), I18n::text(QStringLiteral("menu.eq_presets")));
  if (services_.profileService && !isIncognito() && !simple) {
    QAction *webApps = menu.addAction(BrowserIcons::icon(BrowserIcon::Grid), I18n::text(QStringLiteral("webapp.manage.title")));
    connect(webApps, &QAction::triggered, this, [this] { showSettings(SettingsPage::Category::WebApps); });
  }
  QAction *settings = menu.addAction(BrowserIcons::icon(BrowserIcon::Settings), I18n::text(QStringLiteral("menu.settings")));
  QAction *quit = menu.addAction(BrowserIcons::icon(BrowserIcon::Exit), I18n::text(QStringLiteral("menu.exit")));

  connect(newTab, &QAction::triggered, this, [this] { openConfiguredNewTab(); });
  connect(newWindow, &QAction::triggered, this, [this] {
    openNewWindow();
  });
  connect(incognito, &QAction::triggered, this, [this] {
    openIncognitoWindow();
  });
  connect(passwords, &QAction::triggered, this, &BrowserWindow::showPasswords);
  connect(fillPassword, &QAction::triggered, this, &BrowserWindow::fillCurrentPageFromVault);
  connect(history, &QAction::triggered, this, [this] { showSettings(SettingsPage::Category::History); });
  connect(downloads, &QAction::triggered, this, [this] { showDownloadsMenu(); });
  connect(zoomOut, &QAction::triggered, this, [this] { changeCurrentZoom(-0.1); });
  connect(zoomReset, &QAction::triggered, this, [this] { setCurrentZoom(1.0); });
  connect(zoomIn, &QAction::triggered, this, [this] { changeCurrentZoom(0.1); });
  connect(mediaPlayerAction, &QAction::triggered, this, &BrowserWindow::showMediaPlayer);
  connect(audioEffectsAction, &QAction::triggered, this, &BrowserWindow::showAudioEffects);
  connect(eqPresetsAction, &QAction::triggered, this, &BrowserWindow::showEqPresetBrowser);
  addShortcutHint(passwords, QStringLiteral("dalinira.passwords"));
  addShortcutHint(mediaPlayerAction, QStringLiteral("dalinira.media_player"));
  addShortcutHint(audioEffectsAction, QStringLiteral("dalinira.audio_effects"));
  addShortcutHint(settings, QStringLiteral("settings.open"));
  connect(settings, &QAction::triggered, this, [this] { showSettings(); });
  connect(quit, &QAction::triggered, qApp, &QCoreApplication::quit);

  if (simple) {
    // The basic rows only; an extra the user turned on keeps its row.
    for (QAction *extra : {fillPassword, printPdf, save, tools->menuAction(), help, mediaPlayerAction, eqPresetsAction})
      extra->setVisible(false);
    const auto *translation = services_.profileService ? services_.profileService->translateService() : nullptr;
    translate->setVisible(translation && translation->isEnabled());
    audioEffectsAction->setVisible(services_.audioEffects && services_.audioEffects->enabled());
  }

  const QPoint execPos = mainMenuBtn_ ? mainMenuBtn_->mapToGlobal(QPoint(0, mainMenuBtn_->height())) : QCursor::pos();
  menu.exec(execPos);
}

void BrowserWindow::showHistoryMenu() {
  if (!services_.profileService) return;
  QMenu menu(this);
  menu.setStyleSheet(QStringLiteral("QMenu{background:#1b232d;color:#e8eef5;border:1px solid #3a4857;border-radius:9px;padding:6px;} QMenu::item{min-height:25px;padding:5px 30px 5px 30px;border-radius:6px;} QMenu::item:disabled{color:#6f7b87;}"));

  QAction *openAllHistory = menu.addAction(BrowserIcons::icon(BrowserIcon::History),
      I18n::text(QStringLiteral("menu.show_full_history")) + shortcutMenuHint(QStringLiteral("history.open")));
  connect(openAllHistory, &QAction::triggered, this, [this] {
    showSettings(SettingsPage::Category::History);
  });
  menu.addSeparator();

  if (!isIncognito() && services_.profileService->hasClosedTabs()) {
    QAction *restoreTab = menu.addAction(BrowserIcons::icon(BrowserIcon::History),
        I18n::text(QStringLiteral("menu.reopen_closed_tab")) + shortcutMenuHint(QStringLiteral("tabs.reopen_closed")));
    connect(restoreTab, &QAction::triggered, this, &BrowserWindow::restoreLastClosedTab);
    menu.addSeparator();
  }

  const auto entries = services_.profileService->recentHistory();
  if (entries.isEmpty()) {
    QAction *empty = menu.addAction(I18n::text(QStringLiteral("menu.history_empty")));
    empty->setEnabled(false);
  } else {
    for (const auto &entry : entries.mid(0, std::min<qsizetype>(30, entries.size()))) {
      const QString label = entry.title.isEmpty() ? entry.url.host() : entry.title;
      QMenu *itemMenu = menu.addMenu(label.left(90));
      itemMenu->setStyleSheet(menu.styleSheet());
      QAction *openAct = itemMenu->addAction(I18n::text(QStringLiteral("menu.open")));
      openAct->setToolTip(QStringLiteral("%1\n%2").arg(entry.url.toDisplayString(), entry.visitedAt.toLocalTime().toString(QStringLiteral("dd.MM.yyyy HH:mm"))));
      connect(openAct, &QAction::triggered, this, [this, url = entry.url] {
        navigateCurrentTab(url);
      });
      QAction *openNewTabAct = itemMenu->addAction(I18n::text(QStringLiteral("menu.open_in_new_tab")));
      connect(openNewTabAct, &QAction::triggered, this, [this, url = entry.url] {
        addNewTab(url);
      });
      if (tiles_ && tiles_->isAvailable()) {
        QAction *openSplitAct = itemMenu->addAction(BrowserIcons::icon(BrowserIcon::Grid),
                                                    I18n::text(QStringLiteral("context.open_link_split")));
        openSplitAct->setEnabled(canOpenInNewTile());
        connect(openSplitAct, &QAction::triggered, this, [this, url = entry.url] { openUrlInNewTile(url); });
      }
      QAction *deleteAct = itemMenu->addAction(BrowserIcons::icon(BrowserIcon::Close), I18n::text(QStringLiteral("menu.delete_from_history")));
      connect(deleteAct, &QAction::triggered, this, [this, url = entry.url, visitedAt = entry.visitedAt] {
        if (services_.profileService) {
          services_.profileService->removeHistoryEntry(url, visitedAt);
        }
      });
    }
    menu.addSeparator();
    QAction *clear = menu.addAction(I18n::text(QStringLiteral("menu.clear_history")));
    connect(clear, &QAction::triggered, this, [this] {
      if (services_.profileService) services_.profileService->clearHistory();
    });
  }
  menu.exec(QCursor::pos());
}

void BrowserWindow::showDownloadsMenu() {
  showMediaDownloads();
}

// Yan yana / Alt alta / Izgara (grid with 3 or more tabs), the group's
// layout checked.
void BrowserWindow::addTileLayoutActions(QMenu *menu, const QUuid &groupId) {
  using dalinira::tiling::TileLayout;
  const auto *group = tiles_ ? tiles_->group(groupId) : nullptr;
  if (!menu || !group) return;
  const std::pair<TileLayout, const char *> layouts[] = {
      {TileLayout::Columns, "tile.layout.columns"}, {TileLayout::Rows, "tile.layout.rows"}, {TileLayout::Grid, "tile.layout.grid"}};
  for (const auto &[layout, key] : layouts) {
    if (layout == TileLayout::Grid && group->tabIds.size() < 3) continue;
    QAction *action = menu->addAction(I18n::text(QString::fromLatin1(key)));
    action->setCheckable(true);
    action->setChecked(group->layout == layout);
    connect(action, &QAction::triggered, this, [this, groupId, layout] { tiles_->setLayout(groupId, layout); });
  }
}

void BrowserWindow::showNewTabButtonContextMenu(const QPoint &globalPos) {
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("newTabButtonContextMenu"));
  QAction *newTab = menu.addAction(BrowserIcons::icon(BrowserIcon::NewTab),
                                   I18n::text(QStringLiteral("menu.new_tab")));
  addShortcutHint(newTab, QStringLiteral("tabs.new"));
  connect(newTab, &QAction::triggered, this, [this] { openConfiguredNewTab(); });
  if (tiles_ && tiles_->isAvailable()) {
    QAction *newTiled = menu.addAction(BrowserIcons::icon(BrowserIcon::Grid),
                                       I18n::text(QStringLiteral("tab.context.new_tiled_tab")));
    addShortcutHint(newTiled, QStringLiteral("tile.new_tab"));
    newTiled->setEnabled(canOpenInNewTile());
    connect(newTiled, &QAction::triggered, this, [this] { openNewTiledTab(); });
  }
  menu.exec(globalPos);
}

// The window's tab strip and toolbar follow its tile groups.
void BrowserWindow::syncTilingChrome() {
  if (!tiles_) return;
  // By the strip's own ids: a leaving tab may be out of tabs_ but not yet out of the strip.
  for (int i = 0; tabStrip_ && i < tabStrip_->count(); ++i)
    tabStrip_->setTabTileGroup(i, tiles_->groupOf(tabStrip_->tabId(i)).value_or(QUuid()));
  if (!tileButton_) return;
  const auto shown = tiles_->shownGroup();
  tileButton_->setVisible(shown.has_value());
  // How many tabs are tiled, in a badge at the button's lower right corner.
  const auto *shownGroup = shown ? tiles_->group(*shown) : nullptr;
  const int count = shownGroup ? int(shownGroup->tabIds.size()) : 0;
  tileButton_->setProperty("tileCount", count);
  auto *badge = tileButton_->findChild<QLabel *>(QStringLiteral("toolbar-tile-count"));
  if (!badge) {
    badge = new QLabel(tileButton_);
    badge->setObjectName(QStringLiteral("toolbar-tile-count"));
    badge->setAlignment(Qt::AlignCenter);
    badge->setAttribute(Qt::WA_TransparentForMouseEvents);
    QFont font = badge->font();
    font.setPixelSize(9);
    font.setBold(true);
    badge->setFont(font);
    badge->setFixedSize(12, 12);
  }
  const QPalette palette = tileButton_->palette();
  badge->setStyleSheet(QStringLiteral("QLabel#toolbar-tile-count { background: %1; color: %2; border-radius: 6px; }")
                           .arg(palette.color(QPalette::Highlight).name(), palette.color(QPalette::HighlightedText).name()));
  badge->setText(QString::number(count));
  badge->move(tileButton_->width() - badge->width() - 1, tileButton_->height() - badge->height() - 1);
  badge->setVisible(count > 0);
  badge->raise();
  QMenu *menu = tileButton_->menu();
  // Not clear(): this runs from one of these actions' triggered signal.
  for (QAction *action : menu->actions()) {
    menu->removeAction(action);
    action->deleteLater();
  }
  if (!shown) return;
  addTileLayoutActions(menu, *shown);
  menu->addSeparator();
  const QUuid groupId = *shown;
  connect(menu->addAction(I18n::text(QStringLiteral("tab.context.untile"))), &QAction::triggered, this,
          [this, groupId] { tiles_->untile(groupId); });
}

void BrowserWindow::onTabContextMenuRequested(int index, const QPoint &globalPos) {
  closeActiveContentContextMenu();  // one context menu at a time
  if (hoverCard_) hoverCard_->hideCard();  // the card would sit over the menu
  if (index < 0 || index >= tabs_.size()) return;
  const auto &tab = tabs_[index];
  const uint64_t tabId = tab.id;

  QMenu menu(this);
  if (tab.isTor) {
    connect(menu.addAction(I18n::text(QStringLiteral("tor.context_new_tab"))), &QAction::triggered, this,
            [this] { openTorTab(); });
    connect(menu.addAction(I18n::text(QStringLiteral("tab.context.reload"))), &QAction::triggered, this,
            [this, tabId] {
      const int current = findIndexByTabId(tabId);
      if (current >= 0 && tabs_[current].engineView) tabs_[current].engineView->reload();
    });
    connect(menu.addAction(I18n::text(QStringLiteral("tab.context.close"))), &QAction::triggered, this,
            [this, tabId] { closeTab(findIndexByTabId(tabId)); });
    menu.exec(globalPos);
    return;
  }
  menu.setStyleSheet(QStringLiteral(
      "QMenu { background-color: #1b232d; color: #e8eef5; border: 1px solid #3a4857; border-radius: 9px; padding: 6px 4px; font-size: 13px; }"
      "QMenu::item { min-height: 25px; padding: 4px 26px 4px 12px; border-radius: 6px; margin: 1px 3px; }"
      "QMenu::item:selected { background-color: #2b3947; color: #ffffff; }"
      "QMenu::item:disabled { color: #6f7b87; background-color: transparent; }"
      "QMenu::separator { height: 1px; background-color: #33404d; margin: 5px 8px; }"
      "QMenu::icon { padding-left: 6px; }"
  ));

  // 0. A container tab's menu starts with its container: dot and name.
  if (containerMenusAvailable(index)) {
    if (const auto container = tabContainer(index)) {
      auto *header = new QWidget(&menu);
      auto *row = new QHBoxLayout(header);
      row->setContentsMargins(14, 5, 14, 5);
      row->setSpacing(8);
      auto *dot = new QLabel(header);
      dot->setFixedSize(10, 10);
      dot->setStyleSheet(QStringLiteral("background-color: %1; border-radius: 5px;")
                             .arg(dalinira::engine::ContainerRegistry::colorCode(container->color).name()));
      auto *label = new QLabel(container->name, header);
      label->setObjectName(QStringLiteral("tabContainerHeaderLabel"));
      label->setTextFormat(Qt::PlainText);
      label->setStyleSheet(QStringLiteral("color: #e8eef5; font-weight: 600;"));
      row->addWidget(dot);
      row->addWidget(label, 1);
      auto *headerAction = new QWidgetAction(&menu);
      headerAction->setObjectName(QStringLiteral("tabContainerHeader"));
      headerAction->setDefaultWidget(header);
      headerAction->setEnabled(false);  // a label, not a command
      menu.addAction(headerAction);
      menu.addSeparator();
    }
  }

  // 1. Sağa yeni sekme
  QAction *newTabRight = menu.addAction(BrowserIcons::icon(BrowserIcon::NewTab), I18n::text(QStringLiteral("tab.context.new_tab_right")));
  connect(newTabRight, &QAction::triggered, this, [this, index] {
    openConfiguredNewTab(index + 1);
  });

  // 2. Döşe / Döşemeyi kaldır + Düzen (tab tiling)
  if (tiles_ && tiles_->isAvailable()) {
    using dalinira::tiling::TileLayout;
    if (const auto group = tiles_->groupOf(tabId)) {
      const QUuid groupId = *group;
      QAction *untile = menu.addAction(BrowserIcons::icon(BrowserIcon::Cards), I18n::text(QStringLiteral("tab.context.untile")));
      connect(untile, &QAction::triggered, this, [this, groupId] { tiles_->untile(groupId); });
      QMenu *layouts = menu.addMenu(BrowserIcons::icon(BrowserIcon::Grid), I18n::text(QStringLiteral("tab.context.tile_layout")));
      addTileLayoutActions(layouts, groupId);
    } else {
      QVector<quint64> request = tabStrip_ ? tabStrip_->selectedTabIds() : QVector<quint64>{};
      // A group is shown and nothing is selected: the clicked tab joins it
      // (as Vivaldi and Zen), it is never split into a new pair.
      const auto shown = tiles_->shownGroup();
      if (request.size() < 2 && shown) {
        const QUuid groupId = *shown;
        QAction *add = menu.addAction(BrowserIcons::icon(BrowserIcon::Cards), I18n::text(QStringLiteral("tab.context.tile")));
        const auto *group = tiles_->group(groupId);
        add->setEnabled(group && group->tabIds.size() < dalinira::tiling::kMaxTiles);
        connect(add, &QAction::triggered, this, [this, groupId, tabId] { tiles_->addToGroup(groupId, tabId); });
        request.clear();
      } else if (request.size() < 2) {
        const int current = tabStrip_ ? tabStrip_->currentIndex() : -1;
        const quint64 currentId = current >= 0 && current < tabs_.size() ? tabs_[current].id : 0;
        request = currentId && currentId != tabId ? QVector<quint64>{currentId, tabId} : QVector<quint64>{};
      }
      if (!request.isEmpty() || !shown || (tabStrip_ && tabStrip_->selectedTabIds().size() >= 2)) {
        QAction *tile = menu.addAction(BrowserIcons::icon(BrowserIcon::Cards), I18n::text(QStringLiteral("tab.context.tile")));
        tile->setEnabled(request.size() >= 2 && request.size() <= dalinira::tiling::kMaxTiles);
        connect(tile, &QAction::triggered, this, [this, request] {
          const auto layout = request.size() >= 3 ? dalinira::tiling::TileLayout::Grid
                                                  : dalinira::tiling::TileLayout::Columns;
          if (tiles_->tile(request, layout) && tabStrip_) tabStrip_->clearSelection();
        });
      }
    }
  }

  // 3. Sekmeyi yeni gruba ekle / Sekmeyi gruptan çıkar / Gruplar alt menüsü
  if (tab.groupId.has_value() && groupModel_ && groupModel_->hasGroup(*tab.groupId)) {
    QAction *ungroup = menu.addAction(BrowserIcons::icon(BrowserIcon::Grid), I18n::text(QStringLiteral("tab.context.ungroup")));
    connect(ungroup, &QAction::triggered, this, [this, tabId] { removeTabFromGroup(tabId); });
  } else {
    // This workspace's folders only (every folder while workspaces are off).
    QList<dalinira::desktop_tabs::TabGroup> groups;
    if (groupModel_)
      for (const auto &group : groupModel_->allGroups())
        if (!workspacesActive() || groupWorkspace(group.id) == activeWorkspace()) groups.append(group);
    if (groups.isEmpty()) {
      QAction *newGroup = menu.addAction(BrowserIcons::icon(BrowserIcon::Grid), I18n::text(QStringLiteral("tab.context.add_to_new_group")));
      connect(newGroup, &QAction::triggered, this, [this, tabId] {
        createGroupFromExistingTab(tabId);
      });
    } else {
      QMenu *groupSub = menu.addMenu(BrowserIcons::icon(BrowserIcon::Grid), I18n::text(QStringLiteral("tab.context.add_to_group")));
      groupSub->setStyleSheet(menu.styleSheet());
      QAction *createGroupAct = groupSub->addAction(I18n::text(QStringLiteral("tab.context.new_group")));
      connect(createGroupAct, &QAction::triggered, this, [this, tabId] {
        createGroupFromExistingTab(tabId);
      });
      groupSub->addSeparator();
      for (const auto &g : groups) {
        QString title = g.name.trimmed().isEmpty() ? I18n::text(QStringLiteral("tabgroup.unnamed")) : g.name;
        QAction *gAct = groupSub->addAction(title);
        const QUuid gid = g.id;
        connect(gAct, &QAction::triggered, this, [this, tabId, gid] { assignTabToGroup(tabId, gid); });
      }
    }
  }

  // 4. Sekmeyi yeni pencereye taşı
  QAction *moveWindow = menu.addAction(BrowserIcons::icon(BrowserIcon::Window), I18n::text(QStringLiteral("tab.context.move_to_new_window")));
  moveWindow->setEnabled(tabs_.size() > 1 && canMoveTabToAnotherWindow(tabId));
  connect(moveWindow, &QAction::triggered, this, [this, tabId] {
    auto *newWin = createWindow(services_, this);
    newWin->show();
    transferTabTo(tabId, newWin, 0);
  });

  menu.addSeparator();

  // 5. Yeniden Yükle
  QAction *reloadAct = menu.addAction(I18n::text(QStringLiteral("tab.context.reload")));
  addShortcutHint(reloadAct, QStringLiteral("navigation.reload"));
  connect(reloadAct, &QAction::triggered, this, [this, tabId] {
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0 && tabs_[idx].deferredUrl.isValid()) {
      loadDeferredTab(idx);  // a restored tab not loaded yet: load its page, not the blank one
    } else if (idx >= 0 && tabs_[idx].engineView) {
      tabs_[idx].engineView->reload();
    }
  });

  // 6. Yinele
  QAction *duplicateAct = menu.addAction(I18n::text(QStringLiteral("tab.context.duplicate")));
  connect(duplicateAct, &QAction::triggered, this, [this, tabId] {
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0) duplicateTab(idx);
  });

  // 6b. Başka kutuda aç: the same page next to the tab, in another container.
  if (containerMenusAvailable(index)) {
    QMenu *containerSub = menu.addMenu(I18n::text(QStringLiteral("tab.context.open_in_container")));
    containerSub->setObjectName(QStringLiteral("tabOpenInContainerMenu"));
    containerSub->setStyleSheet(menu.styleSheet());
    addContainerChoices(containerSub, tabContainerId(index), [this, tabId](int containerId) {
      const int idx = findIndexByTabId(tabId);
      if (idx >= 0) addNewTab(tabReopenUrl(idx), idx + 1, false, QString{}, true, containerId);
    });
  }

  // 6c. Alana taşı: every other workspace; a different container asks first.
  if (workspacesActive() && workspaceRegistry()->workspaces().size() > 1) {
    QMenu *workspaceSub = menu.addMenu(I18n::text(QStringLiteral("tab.context.move_to_workspace")));
    workspaceSub->setObjectName(QStringLiteral("tabMoveToWorkspaceMenu"));
    workspaceSub->setStyleSheet(menu.styleSheet());
    const QUuid current = tabWorkspace(index);
    for (const auto &workspace : workspaceRegistry()->workspaces()) {
      if (workspace.id == current) continue;
      QAction *move = workspaceSub->addAction(
          dalinira::core::WorkspaceRegistry::displayIcon(workspace) + QStringLiteral("  ") + workspace.name);
      move->setData(workspace.id);
      const QUuid target = workspace.id;
      connect(move, &QAction::triggered, this, [this, tabId, target] { moveTabToWorkspaceInteractively(tabId, target); });
    }
  }
  // 6d. The side panel's grid: save the page there, or take it out.
  if (navigationInSidePanel() && canSaveTabToGrid(index)) {
    QAction *save = menu.addAction(I18n::text(QStringLiteral("tab.context.save_to_grid")));
    save->setObjectName(QStringLiteral("tabSaveToGridAction"));
    connect(save, &QAction::triggered, this, [this, tabId] { saveTabToGrid(tabId); });
  } else if (!tab.quickAccessUrl.isEmpty()) {
    QAction *remove = menu.addAction(I18n::text(QStringLiteral("tab.context.remove_from_grid")));
    remove->setObjectName(QStringLiteral("tabRemoveFromGridAction"));
    connect(remove, &QAction::triggered, this, [this, tabId] { removeTabFromGrid(tabId); });
  }
  // 6e. A saved site's tab: which workspaces' grids show the site.
  addSavedSiteWorkspacesMenu(&menu, tab.quickAccessUrl);

  // 7. Sabitle / Sabitlemeyi kaldır
  const bool isPinned = tab.isPinned;
  QAction *pinAct = menu.addAction(isPinned
      ? I18n::text(QStringLiteral("tab.context.unpin"))
      : I18n::text(QStringLiteral("tab.context.pin")));
  connect(pinAct, &QAction::triggered, this, [this, tabId] {
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0) {
      toggleTabPin(idx);
    }
  });

  // 8. Sitenin sesini kapat / Sitenin sesini aç
  const bool isMuted = tab.engineView && tab.engineView->isAudioMuted();
  QAction *muteAct = menu.addAction(BrowserIcons::icon(BrowserIcon::Audio),
                                    isMuted
                                        ? I18n::text(QStringLiteral("tab.context.unmute"))
                                        : I18n::text(QStringLiteral("tab.context.mute")));
  // An engine page that cannot be muted gets no dead item.
  muteAct->setEnabled(!tab.engineView || tab.engineView->supportsAudioMute());
  connect(muteAct, &QAction::triggered, this, [this, tabId, isMuted] {
    const int idx = findIndexByTabId(tabId);
    if (idx < 0) return;
    const bool newMuted = !isMuted;
    if (auto *engineView = tabs_[idx].engineView.data()) {
      engineView->setAudioMuted(newMuted);
      tabStrip_->setTabAudible(idx, !newMuted && engineView->isAudible());
    }
  });

  // 8b. Uyku / Bellek: the shared tab sleeping actions.
  QMenu *sleepMenu = menu.addMenu(BrowserIcons::icon(BrowserIcon::Performance),
                                  I18n::text(QStringLiteral("tab.context.sleep_menu")));
  sleepMenu->setStyleSheet(menu.styleSheet());
  populateTabSleepMenu(sleepMenu, index);

  menu.addSeparator();

  const bool bookmarked = services_.profileService && services_.profileService->isBookmarked(tab.url);
  QAction *bookmarkAct = menu.addAction(BookmarkVisuals::icon(bookmarked ? BrowserIcon::BookmarkEdit : BrowserIcon::BookmarkAdd),
      I18n::text(QStringLiteral("library.edit_bookmark")));
  bookmarkAct->setObjectName(QStringLiteral("tabBookmarkAction"));
  bookmarkAct->setEnabled(tab.url.scheme() == QLatin1String("http") || tab.url.scheme() == QLatin1String("https"));
  connect(bookmarkAct, &QAction::triggered, this, [this, tabId] {
    const int idx = findIndexByTabId(tabId);
    if (idx < 0) return;
    editBookmark(tabActionUrl(idx), tabs_[idx].title);
  });

  // 10. Cihazıma gönder
  QAction *sendDeviceAct = menu.addAction(I18n::text(QStringLiteral("tab.context.send_to_device")));
  sendDeviceAct->setEnabled(false);

  menu.addSeparator();

  // 11. Sekmeleri dikey olarak göster
  QAction *verticalTabsAct = menu.addAction(I18n::text(QStringLiteral("tab.context.vertical_tabs")));
  verticalTabsAct->setEnabled(false);

  menu.addSeparator();

  // 12. Kapat
  QAction *closeAct = menu.addAction(BrowserIcons::icon(BrowserIcon::Close),
      I18n::text(QStringLiteral("tab.context.close")) + shortcutMenuHint(QStringLiteral("tabs.close")));
  connect(closeAct, &QAction::triggered, this, [this, tabId] {
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0) {
      closeTab(idx);
    }
  });

  // Kapatılan sekmeyi yeniden aç
  QAction *reopenClosedAct = menu.addAction(BrowserIcons::icon(BrowserIcon::History),
      I18n::text(QStringLiteral("tab.context.reopen_closed")) + shortcutMenuHint(QStringLiteral("tabs.reopen_closed")));
  reopenClosedAct->setEnabled(!isIncognito() && services_.profileService && services_.profileService->hasClosedTabs());
  connect(reopenClosedAct, &QAction::triggered, this, &BrowserWindow::restoreLastClosedTab);

  // 13. Diğer sekmeleri kapat
  QAction *closeOthersAct = menu.addAction(I18n::text(QStringLiteral("tab.context.close_others")));
  closeOthersAct->setEnabled(tabs_.size() > 1);
  connect(closeOthersAct, &QAction::triggered, this, [this, tabId] {
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0) {
      closeOtherTabs(idx);
    }
  });

  // 13b. Yinelenen sekmeleri kapat (N): the whole workspace's, not only this tab's.
  const int duplicateCount = duplicateTabIds().size();
  QAction *closeDuplicatesAct = menu.addAction(
      duplicateCount > 0 ? I18n::text(QStringLiteral("tab.context.close_duplicates_count")).arg(duplicateCount)
                         : I18n::text(QStringLiteral("tab.context.close_duplicates")));
  closeDuplicatesAct->setObjectName(QStringLiteral("tabCloseDuplicatesAction"));
  closeDuplicatesAct->setEnabled(duplicateCount > 0);
  connect(closeDuplicatesAct, &QAction::triggered, this, &BrowserWindow::closeDuplicateTabs);

  // 14. Sağdaki sekmeleri kapat
  QAction *closeRightAct = menu.addAction(I18n::text(QStringLiteral("tab.context.close_right")));
  closeRightAct->setEnabled(index < tabs_.size() - 1);
  connect(closeRightAct, &QAction::triggered, this, [this, tabId] {
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0) {
      closeTabsToRight(idx);
    }
  });

  menu.exec(globalPos);
}

// Bookmark actions never mutate New Tab shortcuts.
void BrowserWindow::showBookmarkContextMenu(const QUrl &url, const QString &title, const QPoint &globalPos) {
  closeActiveContentContextMenu();
  QMenu menu(this); BookmarkVisuals::menu(&menu);
  if (url.isValid() && !url.isEmpty()) {
    connect(menu.addAction(BookmarkVisuals::icon(BrowserIcon::NewTab), I18n::text(QStringLiteral("bookmark.open_tab"))), &QAction::triggered, this, [this, url] { addNewTab(url); });
    if (tiles_ && tiles_->isAvailable()) {
      QAction *openSplit = menu.addAction(BookmarkVisuals::icon(BrowserIcon::Grid), I18n::text(QStringLiteral("context.open_link_split")));
      openSplit->setObjectName(QStringLiteral("bookmarkOpenSplitAction"));
      openSplit->setEnabled(canOpenInNewTile());
      connect(openSplit, &QAction::triggered, this, [this, url] { openUrlInNewTile(url); });
    }
    connect(menu.addAction(BookmarkVisuals::icon(BrowserIcon::Window), I18n::text(QStringLiteral("bookmark.open_window"))), &QAction::triggered, this, [this, url] {
      auto *window = new BrowserWindow(services_); window->placeRelativeTo(this); window->addNewTab(url); window->show();
    });
    connect(menu.addAction(BookmarkVisuals::icon(BrowserIcon::Incognito), I18n::text(QStringLiteral("bookmark.open_incognito"))), &QAction::triggered, this, [this, url] { openIncognitoWindow(url); });
    connect(menu.addAction(BookmarkVisuals::icon(services_.profileService && services_.profileService->isBookmarked(url) ? BrowserIcon::BookmarkEdit : BrowserIcon::BookmarkAdd), I18n::text(QStringLiteral("library.edit_bookmark"))), &QAction::triggered, this, [this, url, title] { editBookmark(url, title); });
    connect(menu.addAction(BookmarkVisuals::icon(BrowserIcon::Clipboard), I18n::text(QStringLiteral("bookmark.copy"))), &QAction::triggered, this, [url] { QGuiApplication::clipboard()->setText(url.toString()); });
    connect(menu.addAction(BookmarkVisuals::icon(BrowserIcon::Trash), I18n::text(QStringLiteral("bookmark.delete"))), &QAction::triggered, this, [this, url] { if (services_.profileService) services_.profileService->removeBookmark(url); });
    menu.addSeparator();
  }
  connect(menu.addAction(BookmarkVisuals::icon(BrowserIcon::BookmarkAdd), I18n::text(QStringLiteral("library.new_bookmark"))), &QAction::triggered, this, [this] { editBookmark(QUrl{}); });
  connect(menu.addAction(BookmarkVisuals::icon(BrowserIcon::Folder), I18n::text(QStringLiteral("library.new_folder"))), &QAction::triggered, this, [this] {
    if (!services_.profileService) return;
    bool ok = false;
    const auto name = QInputDialog::getText(this, I18n::text(QStringLiteral("library.new_folder")), I18n::text(QStringLiteral("library.name")), QLineEdit::Normal, {}, &ok).trimmed();
    if (ok && !name.isEmpty() && !name.contains('/')) services_.profileService->createBookmarkFolder(QStringLiteral("toolbar/") + name);
  });
  auto *visibility = menu.addMenu(BookmarkVisuals::icon(BrowserIcon::BookmarksToolbar), I18n::text(QStringLiteral("menu.bookmarks_bar")));
  BookmarkVisuals::menu(visibility);
  using namespace dalinira::layout;
  for (auto mode : {BookmarkBarMode::AlwaysShow, BookmarkBarMode::NewTabOnly, BookmarkBarMode::AutoHideFloating, BookmarkBarMode::Never}) {
    QString key;
    switch (mode) {
      case BookmarkBarMode::AlwaysShow: key = QStringLiteral("settings.appearance.bookmarks_bar_always"); break;
      case BookmarkBarMode::NewTabOnly: key = QStringLiteral("settings.appearance.bookmarks_bar_new_tab"); break;
      case BookmarkBarMode::AutoHideFloating: key = QStringLiteral("settings.appearance.bookmarks_bar_floating"); break;
      case BookmarkBarMode::Never: key = QStringLiteral("settings.appearance.bookmarks_bar_never"); break;
    }
    auto *action = visibility->addAction(I18n::text(key)); action->setCheckable(true); action->setChecked(currentBookmarkBarMode(currentLayoutMode()) == mode);
    connect(action, &QAction::triggered, this, [mode] { setPersistedBookmarkBarMode(mode); applyBookmarkBarModeToAllWindows(); });
  }
  menu.exec(globalPos);
}

void BrowserWindow::populateTabSleepMenu(QMenu *sleepMenu, int index) {
  if (!sleepMenu || index < 0 || index >= tabs_.size()) return;
  const BrowserTabInfo &tab = tabs_[index];
  const uint64_t tabId = tab.id;
  auto *perf = services_.tabManager ? services_.tabManager->performanceManager() : nullptr;

  // Sleep and Wake follow the tab's real lifecycle state: exactly one of them
  // is available (neither on a tab that may not sleep, e.g. the current one).
  QAction *sleepAct = sleepMenu->addAction(I18n::text(QStringLiteral("tab.context.sleep_tab")));
  sleepAct->setObjectName(QStringLiteral("tab-sleep"));
  sleepAct->setEnabled(perf && perf->canSleepNow(tab.uuid));
  connect(sleepAct, &QAction::triggered, this, [this, tabId] {
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0) sleepTabAt(idx);
  });
  QAction *wakeAct = sleepMenu->addAction(I18n::text(QStringLiteral("tab.context.wake_tab")));
  wakeAct->setObjectName(QStringLiteral("tab-wake"));
  wakeAct->setEnabled(perf && perf->canWakeNow(tab.uuid));
  connect(wakeAct, &QAction::triggered, this, [this, tabId] {
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0) wakeTabAt(idx);
  });

  const QString site = dalinira::TabPerformanceManager::normalizeSitePattern(tab.url.host());
  const bool webSite = !tab.isInternal && dalinira::TabPerformanceManager::isSupportedWebScheme(tab.url);
  QAction *neverAct = sleepMenu->addAction(I18n::text(QStringLiteral("tab.context.never_sleep_site")));
  neverAct->setObjectName(QStringLiteral("tab-never-sleep-site"));
  neverAct->setCheckable(true);
  neverAct->setChecked(perf && webSite && perf->siteAllowlist().contains(site));
  neverAct->setEnabled(perf && webSite && !site.isEmpty());
  connect(neverAct, &QAction::toggled, this, [this, tabId](bool checked) {
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0) setNeverSleepSite(idx, checked);
  });
  QAction *sleepOthersAct = sleepMenu->addAction(I18n::text(QStringLiteral("tab.context.sleep_other_tabs")));
  sleepOthersAct->setObjectName(QStringLiteral("tab-sleep-others"));
  sleepOthersAct->setEnabled(perf && tabs_.size() > 1);
  connect(sleepOthersAct, &QAction::triggered, this, [this, tabId] {
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0) sleepOtherTabs(idx);
  });
  sleepMenu->addSeparator();
  const int sleepingCount = perf ? perf->sleepingTabs().size() : 0;
  QAction *manageAct = sleepMenu->addAction(
      sleepingCount > 0
          ? I18n::text(QStringLiteral("tab.context.manage_sleeping_count")).arg(sleepingCount)
          : I18n::text(QStringLiteral("tab.context.manage_sleeping")));
  manageAct->setObjectName(QStringLiteral("tab-manage-sleeping"));
  connect(manageAct, &QAction::triggered, this, &BrowserWindow::showSleepingTabsManager);
}
