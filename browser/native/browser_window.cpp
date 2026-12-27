#include "bookmarks/bookmark_visuals.h"
#include "core/simple_mode.h"
#include "notes/notes_panel.h"
#include "notes/notes_settings.h"
#include "notes/notes_store.h"
#include "bookmarks/bookmarks_library.h"
#include "bookmarks/bookmark_editor.h"
#include <QEventLoopLocker>
#include "core/proxy_policy.h"
#include <QDesktopServices>
#include <QDir>
#include <QDateTime>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QCompleter>
#include <QStandardItemModel>
#include <QAbstractItemView>
#include <QCursor>
#include <QToolTip>
#include <QGuiApplication>
#include <QRegion>
#include <QScreen>
#include "core/search_suggestion_service.h"
#include "core/suggestion_remove_delegate.h"
#include "newtab/new_tab_shortcuts.h"
#include "newtab/new_tab_suggest_command.h"
#include "core/search_engine_definition.h"
#include "core/default_browser_integration.h"
#include "core/startup_preferences.h"
#include "browser_window.h"
#include "passwords/lang_password_popup.h"
#include "webapp/web_app_panel_host.h"
#include "webapp/web_app_quick_launcher_settings.h"
#include "window/caption_button.h"
#include "browser_window_internal.h"
#include "engine/engine_backend.h"
#include "engine/engine_view.h"
#include "engine/gecko/gecko_backend.h"
#include "engine/x11_top_level_geometry.h"
#include "engine/gecko/gecko_session.h"
#include "engine/gecko/gecko_engine_view.h"
#include "tiling/tile_controller.h"
#include "engine/gecko/gecko_presentation_surface.h"
#include "tor/tor_jailed_gecko_host.h"
#include "tor/tor_new_tab_page.h"
#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
#include "engine/gecko/wayland/gecko_wayland_host_connection.h"
#include "engine/gecko/wayland/gecko_wayland_page_window.h"
#include "engine/gecko/wayland/gecko_wayland_subsurface_stacking.h"
#endif
#include "newtab/gecko_new_tab_controller.h"
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QImageReader>
#include <QBuffer>
#include <QProcess>
#include "i18n/i18n.h"
#include "i18n/language_manager.h"
#include "i18n/widget_i18n.h"
#include "onboarding/onboarding_view.h"
#include "onboarding/onboarding_manager.h"
#include "onboarding/browser_data_importer.h"
#include "onboarding/search_privacy_step.h"
#include "engine/engine_resolver.h"
#include "layout/browser_layout.h"
#include "layout/workspace_swipe.h"
#include "layout/theme_art.h"
#include "layout/theme_catalog.h"
#include "desktop_tabs/tab_appearance.h"
#include "layout/bookmark_bar_controller.h"
#include "layout/browser_layout_controller.h"
#include "layout/top_bar_auto_hide.h"
#include "layout/browser_side_panel_controller.h"
#include "layout/side_panel_icon_strip.h"
#include "layout/navigation_controls_controller.h"
#include "layout/browser_side_panel.h"
#include "layout/extensions_toolbar.h"
#include "settings/archive_page.h"
#include "settings/extensions_page.h"
#include "settings/workspace_dialogs.h"
#include "layout/toolbar_features.h"

using dalinira::i18n::LanguageManager;
using dalinira::i18n::I18n;

#include <QApplication>
#include <QHBoxLayout>
#include <QDialog>
#include <QDeadlineTimer>
#include <QFrame>
#include <QFutureWatcher>
#include <QtConcurrentRun>
#include <QLabel>
#include <QIcon>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QAction>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QMessageBox>
#include <QMouseEvent>
#include <QProgressBar>
#include <QResizeEvent>
#include <QStackedWidget>
#include <QStyle>
#include <QPainter>
#include <QPainterPath>
#include <QParallelAnimationGroup>
#include <QGraphicsOpacityEffect>
#include <QPropertyAnimation>
#include <QSettings>
#include <QScopedValueRollback>
#include <QToolButton>
#include <QToolBar>
#include <QUrl>
#include <QScopeGuard>
#include <QUrlQuery>
#include <QJsonObject>
#include <memory>
#include <QJsonArray>
#include <QJsonDocument>
#include <QWindow>
#include <atomic>
#include <algorithm>
#include <utility>

#include "desktop_tabs/tab_drag_controller.h"
#include "desktop_tabs/tab_hover_preview.h"
#include "desktop_tabs/tab_strip_widget.h"
#include "desktop_tabs/tab_window_registry.h"
#include "desktop_tabs/tab_search_popup.h"
#include "desktop_tabs/tab_group_model.h"
#include "desktop_tabs/tab_group_popup.h"
#include "desktop_tabs/tab_group_launcher_popup.h"
#include "desktop_tabs/tab_hover_card.h"
#include "desktop_tabs/tab_performance_manager.h"
#include "desktop_tabs/tab_throbber.h"
#include "core/browser_icons.h"
#include "core/omnibox_permission_chip.h"
#include "audio/microphone_level_probe.h"
#include "media/camera_preview_source.h"
#include "audio/microphone_effects_controller.h"
#include "audio/pipewire_microphone_bridge.h"
#include "core/web_app_installer.h"
#include "core/browser_ui_metrics.h"
#include "core/address_input_resolver.h"
#include "core/domain_normalizer.h"
#include "core/composite_navigation_candidate_provider.h"
#include "core/history_candidate_provider.h"
#include "core/bookmark_candidate_provider.h"
#include "core/frequent_sites_candidate_provider.h"
#include "core/adult_content_protection.h"
#include "core/engine_ui_profile.h"
#include "newtab/new_tab_html.h"
#include "newtab/new_tab_background_store.h"
#include "newtab/new_tab_scheme.h"
#include "core/site_protection_service.h"
#include "passwords/credential_vault_manager.h"
#include "pulse/song_finder_settings_page.h"
#include "downloads/download_desktop_actions.h"
#include "downloads/download_toolbar_ui.h"
#include "downloads/download_ui_model.h"
#include "downloads/general_download_manager.h"
#include "downloads/local_media_delivery.h"
#include "downloads/media_player_page.h"
#include "downloads/media_page_url_resolver.h"
#include "translate/translate_service.h"
#include "desktop_tabs/find_bar_widget.h"
#include "core/bookmark_bar_reorder.h"
#include <QShortcut>
#include <QCheckBox>
#include <QSignalBlocker>
#include <QtMath>
#include <cmath>
#include <QPrinter>
#include <QPrintDialog>
#include <QFileDialog>
#include <QPushButton>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <QVersionNumber>

namespace {
static std::atomic<uint64_t> s_tabIdSequence{1};

// Chrome/Firefox/Brave-style address bar: clicking anywhere in an unfocused
// field selects the entire URL on release (unless the user dragged a custom
// selection), while a subsequent click places the caret normally.
class OmniboxLineEdit final : public QLineEdit {
 public:
  using QLineEdit::QLineEdit;

 protected:
  void focusInEvent(QFocusEvent *event) override {
    QLineEdit::focusInEvent(event);
    const Qt::FocusReason reason = event->reason();
    if (reason == Qt::MouseFocusReason) {
      selectAllOnMouseRelease_ = !text().isEmpty();
    } else if (reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason ||
               reason == Qt::ShortcutFocusReason) {
      selectAllOnMouseRelease_ = false;
      if (!text().isEmpty()) selectAll();
    } else {
      selectAllOnMouseRelease_ = false;
    }
  }

  void focusOutEvent(QFocusEvent *event) override {
    selectAllOnMouseRelease_ = false;
    QLineEdit::focusOutEvent(event);
  }

  void mousePressEvent(QMouseEvent *event) override {
    if (event->button() != Qt::LeftButton) {
      selectAllOnMouseRelease_ = false;
    } else if (!hasFocus() && !text().isEmpty()) {
      selectAllOnMouseRelease_ = true;
    }
    QLineEdit::mousePressEvent(event);
  }

  void mouseReleaseEvent(QMouseEvent *event) override {
    QLineEdit::mouseReleaseEvent(event);
    if (selectAllOnMouseRelease_ && event->button() == Qt::LeftButton) {
      selectAllOnMouseRelease_ = false;
      if (!text().isEmpty() && !hasSelectedText()) selectAll();
    }
  }

  void mouseDoubleClickEvent(QMouseEvent *event) override {
    selectAllOnMouseRelease_ = false;
    QLineEdit::mouseDoubleClickEvent(event);
  }

  void keyPressEvent(QKeyEvent *event) override {
    selectAllOnMouseRelease_ = false;
    QLineEdit::keyPressEvent(event);
  }

 private:
  bool selectAllOnMouseRelease_ = false;
};

class TorTabPage final : public QStackedWidget {
 public:
  using QStackedWidget::QStackedWidget;

 protected:
  void resizeEvent(QResizeEvent *event) override {
    // Match the Tor host's default letterbox grid so its rendered content
    // covers the entire nested Wayland buffer. The surrounding margins
    // belong to Qt and stay outside the embedded web viewport.
    const QSize available = event->size();
    const int horizontal = available.width() - stepped(available.width(), 200);
    const int vertical = available.height() - stepped(available.height(), 100);
    setContentsMargins(horizontal / 2, vertical / 2,
                       horizontal - horizontal / 2, vertical - vertical / 2);
    QStackedWidget::resizeEvent(event);
  }

 private:
  static int stepped(int dimension, int middleStep) {
    if (dimension <= 50) return dimension;
    // Keep in step with DaliNiraLetterboxMath.sys.mjs. Tor uses its default grid.
    const int step = dimension <= 500 ? 50 : dimension <= 1600 ? middleStep : 200;
    return dimension - dimension % step;
  }
};

bool startDetachedBrowserQuietly(const QString &program,
                                 const QStringList &arguments) {
  QProcess process;
  process.setProgram(program);
  process.setArguments(arguments);
  process.setStandardOutputFile(QProcess::nullDevice());
  process.setStandardErrorFile(QProcess::nullDevice());
  return process.startDetached();
}

// NOTE: isNewTabUrl is defined inline in browser_window_internal.h


QString navigationUrlKey(const QUrl &url) {
  if (!url.isValid()) return {};
  return url.adjusted(QUrl::NormalizePathSegments | QUrl::RemoveFragment | QUrl::StripTrailingSlash)
      .toString(QUrl::FullyEncoded);
}

// A new window's place when nothing is restored: a regular desktop browser
// window, not an edge-to-edge one. About two thirds of the
// work area wide and four fifths high, within 1350x900 and above the minimum
// size, centered on the screen under the pointer (logical pixels, so HiDPI
// screens get the same proportions).
QRect defaultWindowGeometry() {
  QScreen *screen = QGuiApplication::screenAt(QCursor::pos());
  if (!screen) screen = QGuiApplication::primaryScreen();
  const QRect available = screen ? screen->availableGeometry() : QRect(0, 0, 1280, 800);
  const int width = qBound(qMin(640, available.width()), available.width() * 2 / 3,
                           qMin(1350, available.width()));
  const int height = qBound(qMin(420, available.height()), available.height() * 4 / 5,
                            qMin(900, available.height()));
  QRect geometry(0, 0, width, height);
  geometry.moveCenter(available.center());
  return geometry;
}

const QString kMainWindowGeometryKey = QStringLiteral("browser/mainWindowGeometry");

// The available areas of all screens, the primary screen first.
QList<QRect> allAvailableAreas() {
  QList<QRect> areas;
  if (QScreen *primary = QGuiApplication::primaryScreen()) areas.append(primary->availableGeometry());
  for (QScreen *screen : QGuiApplication::screens()) {
    if (screen != QGuiApplication::primaryScreen()) areas.append(screen->availableGeometry());
  }
  if (areas.isEmpty()) areas.append(QRect(0, 0, 1280, 800));
  return areas;
}

constexpr int kCascadeOffset = 24;

void updateWindowCornerMask(QWidget *window) {
  // The supported product transport is X11. Its native shape clips the
  // foreign page and chrome together, without a translucent backing store.
  // Other platforms leave the outer shape to their compositor.
  if (QGuiApplication::platformName() != QLatin1String("xcb")) return;
  if (window->isMaximized() || window->isFullScreen()) {
    window->clearMask();
  } else {
    QPainterPath outline;
    outline.addRoundedRect(QRectF(window->rect()), 10, 10);
    window->setMask(QRegion(outline.toFillPolygon().toPolygon()));
  }
}
}  // namespace

QRect windowGeometryFittingAreas(const QRect &geometry, const QList<QRect> &areas,
                                 const QSize &minimum) {
  if (areas.isEmpty() || !geometry.isValid()) return geometry;
  // A window entirely inside the union of the screens is never touched, even
  // when it or its title strip spans two monitors.
  QRegion outside(geometry);
  for (const QRect &area : areas) outside -= area;
  if (outside.isEmpty()) return geometry;
  // Otherwise: the screen it overlaps most (else the one under its centre,
  // else the first, the primary), shrunk only where too large, then moved the
  // least needed to fit.
  QRect target = areas.first();
  qint64 best = 0;
  for (const QRect &area : areas) {
    const QRect part = geometry.intersected(area);
    const qint64 size = part.isValid() ? qint64(part.width()) * part.height() : 0;
    if (size > best) { best = size; target = area; }
  }
  if (best == 0) {
    for (const QRect &area : areas) {
      if (area.contains(geometry.center())) { target = area; break; }
    }
  }
  // No usable area to fit into: never an empty window.
  if (target.isEmpty()) return geometry;
  const int width = qMax(qMin(minimum.width(), target.width()), qMin(geometry.width(), target.width()));
  const int height = qMax(qMin(minimum.height(), target.height()), qMin(geometry.height(), target.height()));
  const int x = qBound(target.left(), geometry.x(), target.right() - width + 1);
  const int y = qBound(target.top(), geometry.y(), target.bottom() - height + 1);
  return QRect(x, y, width, height);
}

Qt::Edges windowResizeEdges(const QSize &size, const QPoint &pos, Qt::WindowStates state) {
  if (state & (Qt::WindowMaximized | Qt::WindowFullScreen)) return {};
  Qt::Edges edges;
  const int margin = 6;
  if (pos.x() <= margin) edges |= Qt::LeftEdge;
  if (pos.x() >= size.width() - margin) edges |= Qt::RightEdge;
  if (pos.y() <= margin) edges |= Qt::TopEdge;
  if (pos.y() >= size.height() - margin) edges |= Qt::BottomEdge;
  return edges;
}

void BrowserWindow::addInspectAction(QMenu &menu) {
  // Developer tools exist only where the engine declares them; the Gecko host
  // has none (no remote debugging is exposed), so no "Inspect" item is added.
  Q_UNUSED(menu);
}

void BrowserWindow::showContentContextMenu(std::unique_ptr<QMenu> menu, const QPoint &globalPos) {
  auto *source = currentEngineView();
  if (!source) {
    menu->exec(globalPos);
    return;
  }

  // Gecko pages belong to another native client (the host) whose menu
  // requests keep arriving while a menu is open. A nested exec() per
  // request left older menus alive beneath the latest one. Keep one owned
  // popup instead, and let Qt's normal popup input handling dismiss it.
  closeActiveContentContextMenu();
  if (auto *popup = qobject_cast<QMenu *>(QApplication::activePopupWidget())) popup->close();
  if (auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(source); gecko && !isActiveTabTor())
    addExtensionMenuItems(*menu, gecko);
  QMenu *popup = menu.release();
  activeContentContextMenu_ = popup;
  popup->setObjectName(QStringLiteral("geckoContentContextMenu"));
  connect(popup, &QMenu::aboutToHide, popup, &QObject::deleteLater);
  connect(source, &dalinira::engine::EngineView::loadStarted, popup, &QMenu::close);
  connect(source, &dalinira::engine::EngineView::urlChanged, popup, &QMenu::close);
  connect(source, &dalinira::engine::EngineView::webProcessTerminated, popup, &QMenu::close);
  connect(source, &dalinira::engine::EngineView::contextMenuDismissRequested, popup, &QMenu::close);
  connect(source, &QObject::destroyed, popup, &QMenu::close);
  popup->popup(globalPos);
}

// The items extensions added (menus API), as Firefox shows them: after the
// browser's own items, one extension's single item directly (with its icon),
// several under a submenu named after the extension.
void BrowserWindow::addExtensionMenuItems(QMenu &menu, dalinira::engine::GeckoEngineView *gecko) {
  const QJsonObject extensionMenu = gecko->extensionMenu();
  const QJsonArray groups = extensionMenu.value(QStringLiteral("groups")).toArray();
  if (groups.isEmpty()) return;
  auto *backend = qobject_cast<dalinira::engine::GeckoBackend *>(
      dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
  const auto *registry = backend && backend->session() ? backend->session()->extensionRegistry() : nullptr;
  const QPointer<dalinira::engine::GeckoEngineView> target(gecko);
  std::function<void(QMenu *, const QJsonArray &)> addItems = [&](QMenu *into, const QJsonArray &items) {
    for (const QJsonValue &value : items) {
      const QJsonObject item = value.toObject();
      const QString type = item.value(QStringLiteral("type")).toString();
      if (type == QLatin1String("separator")) {
        into->addSeparator();
        continue;
      }
      // Ampersands are the extension's text, not mnemonics.
      QString title = item.value(QStringLiteral("title")).toString();
      title.replace(QLatin1Char('&'), QStringLiteral("&&"));
      const QJsonArray children = item.value(QStringLiteral("children")).toArray();
      if (!children.isEmpty()) {
        QMenu *submenu = into->addMenu(title);
        submenu->setEnabled(item.value(QStringLiteral("enabled")).toBool());
        addItems(submenu, children);
        continue;
      }
      QAction *action = into->addAction(title);
      action->setEnabled(item.value(QStringLiteral("enabled")).toBool());
      if (type == QLatin1String("checkbox") || type == QLatin1String("radio")) {
        action->setCheckable(true);
        action->setChecked(item.value(QStringLiteral("checked")).toBool());
      }
      const QString token = item.value(QStringLiteral("token")).toString();
      connect(action, &QAction::triggered, this, [target, token] {
        if (target) target->clickExtensionMenu(token);
      });
    }
  };
  menu.addSeparator();
  for (const QJsonValue &value : groups) {
    const QJsonObject group = value.toObject();
    const QString extensionId = group.value(QStringLiteral("extensionId")).toString();
    const auto *info = registry ? registry->find(extensionId) : nullptr;
    QIcon icon;
    if (info && !info->icon.isEmpty()) {
      QPixmap pixmap;
      if (pixmap.loadFromData(info->icon, "PNG")) icon = QIcon(pixmap);
    }
    const QJsonArray items = group.value(QStringLiteral("items")).toArray();
    const QJsonObject first = items.first().toObject();
    if (items.size() == 1 && first.value(QStringLiteral("type")).toString() != QLatin1String("separator")) {
      const int before = menu.actions().size();
      addItems(&menu, items);
      if (menu.actions().size() > before) menu.actions().constLast()->setIcon(icon);
      continue;
    }
    QString name = group.value(QStringLiteral("name")).toString();
    name.replace(QLatin1Char('&'), QStringLiteral("&&"));
    QMenu *submenu = menu.addMenu(icon, name);
    addItems(submenu, items);
  }
}

void BrowserWindow::scheduleProtectionReload() {
  // Policy changes reach Gecko synchronously from the settings signals (its
  // set_privacy_policy IPC), but the auto-reload signal fired before some of
  // them: a page reloaded under its old policy. Reload on the next turn,
  // once, for the page shown now: several signals of one change (the
  // shield's own request and the automatic one) collapse into one reload,
  // and a tab switched away from in between is left alone.
  if (protectionReloadPending_) return;
  protectionReloadPending_ = true;
  QPointer<dalinira::engine::EngineView> engineView = currentEngineView();
  QTimer::singleShot(0, this, [this, engineView] {
    protectionReloadPending_ = false;
    if (engineView && engineView == currentEngineView()) {
      engineView->reload();
    }
  });
}

void BrowserWindow::closeActiveContentContextMenu() {
  if (activeContentContextMenu_) activeContentContextMenu_->close();
}

void BrowserWindow::showLinkContextMenu(const QUrl &linkUrl, const QString &linkText, const QPoint &globalPos) {
  Q_UNUSED(linkText);
  auto ownedMenu = std::make_unique<QMenu>(this);
  QMenu &menu = *ownedMenu;
  menu.setStyleSheet(QStringLiteral(
      "QMenu { background-color: #1b232d; color: #e8eef5; border: 1px solid #3a4857; border-radius: 9px; padding: 6px 4px; font-size: 13px; }"
      "QMenu::item { min-height: 25px; padding: 4px 26px 4px 12px; border-radius: 6px; margin: 1px 3px; }"
      "QMenu::item:selected { background-color: #2b3947; color: #ffffff; }"
      "QMenu::item:disabled { color: #6f7b87; background-color: transparent; }"
      "QMenu::separator { height: 1px; background-color: #33404d; margin: 5px 8px; }"
      "QMenu::icon { padding-left: 6px; }"
  ));
  menu.setToolTipsVisible(true);  // why an engine-unsupported item is disabled

  // A link this menu opens goes through the same Adult Protection check as
  // the address bar (the host's page loads are checked on their own).
  QUrl openUrl = linkUrl;
  if (currentEngineView()) {
    const bool adultProtection = services_.profileService ? services_.profileService->isAdultContentProtectionEnabled() : true;
    if (adultProtection && dalinira::core::AdultContentProtectionService::instance().isBlocked(linkUrl))
      openUrl = QUrl(QStringLiteral("dalinira://blocked/adult"));
  }

  // 1. Bağlantıyı yeni sekmede aç
  QAction *openTabAct = menu.addAction(BrowserIcons::icon(BrowserIcon::NewTab), I18n::text(QStringLiteral("context.open_link_tab")));
  openTabAct->setObjectName(QStringLiteral("contextOpenLinkTabAction"));
  // A link opened from a container tab stays in its container (as a page's
  // own new tab does).
  const int sourceIndex = tabStrip() ? tabStrip()->currentIndex() : -1;
  const int sourceContainer = tabContainerId(sourceIndex);
  connect(openTabAct, &QAction::triggered, this, [this, openUrl, sourceContainer] {
    int nextSlot = tabStrip() ? tabStrip()->currentIndex() + 1 : -1;
    addNewTab(openUrl, nextSlot, false, QString{}, false, sourceContainer);
  });

  // 1a. Bağlantıyı bölünmüş sekmede aç: a new tile beside this page (only
  // where tiling is available; disabled while it cannot take another tile).
  if (tiles_ && tiles_->isAvailable()) {
    QAction *openSplitAct = menu.addAction(BrowserIcons::icon(BrowserIcon::Grid),
                                           I18n::text(QStringLiteral("context.open_link_split")));
    openSplitAct->setObjectName(QStringLiteral("contextOpenLinkSplitAction"));
    openSplitAct->setEnabled(canOpenInNewTile());
    connect(openSplitAct, &QAction::triggered, this, [this, openUrl, sourceContainer] {
      openUrlInNewTile(openUrl, sourceContainer);
    });
  }

  // 1b. Bağlantıyı kutuda aç
  if (containerMenusAvailable(sourceIndex)) {
    QMenu *containerSub = menu.addMenu(I18n::text(QStringLiteral("context.open_link_container")));
    containerSub->setObjectName(QStringLiteral("contextOpenLinkInContainerMenu"));
    containerSub->setStyleSheet(menu.styleSheet());
    addContainerChoices(containerSub, -1, [this, openUrl](int containerId) {
      int nextSlot = tabStrip() ? tabStrip()->currentIndex() + 1 : -1;
      addNewTab(openUrl, nextSlot, false, QString{}, false, containerId);
    });
  }

  // 2. Bağlantıyı yeni pencerede aç
  QAction *openWinAct = menu.addAction(BrowserIcons::icon(BrowserIcon::Window), I18n::text(QStringLiteral("context.open_link_window")));
  connect(openWinAct, &QAction::triggered, this, [this, openUrl] {
    auto *newWin = BrowserWindow::createWindow(services(), this);
    newWin->addNewTab(openUrl);
    newWin->show();
  });

  // 3. Bağlantıyı Gizli pencerede aç (only where the engine has private pages)
  if (currentEngineSupports(dalinira::engine::EngineCapability::PrivateProfile)) {
    QAction *incognitoAct = menu.addAction(BrowserIcons::icon(BrowserIcon::Incognito), I18n::text(QStringLiteral("context.open_link_incognito")));
    incognitoAct->setObjectName(QStringLiteral("contextOpenLinkIncognitoAction"));
    connect(incognitoAct, &QAction::triggered, this, [this, openUrl] {
      openIncognitoWindow(openUrl);
    });
  }

  menu.addSeparator();

  // 4. Bağlantıyı farklı kaydet...: the engine's own download path
  QAction *saveAct = menu.addAction(BrowserIcons::icon(BrowserIcon::Save), I18n::text(QStringLiteral("context.save_link_as")));
  saveAct->setObjectName(QStringLiteral("contextSaveLinkAction"));
  // Gecko's downloadUrl accepts only HTTP(S).
  const QString scheme = linkUrl.scheme();
  const bool supportedUrl = linkUrl.isValid() && !linkUrl.isEmpty() &&
      (scheme == QLatin1String("http") || scheme == QLatin1String("https"));
  enableForEngine(saveAct, dalinira::engine::EngineCapability::Downloads, supportedUrl);
  if (!supportedUrl && currentEngineSupports(dalinira::engine::EngineCapability::Downloads))
    saveAct->setToolTip(I18n::text(QStringLiteral("context.save_link_unavailable_url")));
  connect(saveAct, &QAction::triggered, this, [this, linkUrl] {
    if (auto *engineView = currentEngineView()) engineView->downloadUrl(linkUrl);
  });

  // 5. Bağlantı adresini kopyala
  QAction *copyAct = menu.addAction(BrowserIcons::icon(BrowserIcon::Clipboard), I18n::text(QStringLiteral("context.copy_link_address")));
  connect(copyAct, &QAction::triggered, [linkUrl] {
    QGuiApplication::clipboard()->setText(linkUrl.toString());
  });

  QAction *bookmarkLink = menu.addAction(BookmarkVisuals::icon(services_.profileService && services_.profileService->isBookmarked(linkUrl) ? BrowserIcon::BookmarkEdit : BrowserIcon::BookmarkAdd), I18n::text(QStringLiteral("library.edit_bookmark")));
  connect(bookmarkLink, &QAction::triggered, this, [this, linkUrl] { editBookmark(linkUrl, linkUrl.host()); });

  menu.addSeparator();

  // 7. İncele
  addInspectAction(menu);

  showContentContextMenu(std::move(ownedMenu), globalPos);
}

void BrowserWindow::showSelectionContextMenu(const QString &selectedText, const QPoint &globalPos) {
  auto ownedMenu = std::make_unique<QMenu>(this);
  QMenu &menu = *ownedMenu;
  menu.setStyleSheet(QStringLiteral(
      "QMenu { background-color: #1b232d; color: #e8eef5; border: 1px solid #3a4857; border-radius: 9px; padding: 6px 4px; font-size: 13px; }"
      "QMenu::item { min-height: 25px; padding: 4px 26px 4px 12px; border-radius: 6px; margin: 1px 3px; }"
      "QMenu::item:selected { background-color: #2b3947; color: #ffffff; }"
      "QMenu::item:disabled { color: #6f7b87; background-color: transparent; }"
      "QMenu::separator { height: 1px; background-color: #33404d; margin: 5px 8px; }"
      "QMenu::icon { padding-left: 6px; }"
  ));

  if (!selectedText.isEmpty()) {
    QAction *copyAct = menu.addAction(BrowserIcons::icon(BrowserIcon::Clipboard), I18n::text(QStringLiteral("context.copy")));
    copyAct->setShortcut(QKeySequence::Copy);
    connect(copyAct, &QAction::triggered, [selectedText] {
      QGuiApplication::clipboard()->setText(selectedText);
    });

    const QString engine = currentSearchEngine();
    const QString truncated = selectedText.length() > 24 ? selectedText.left(21) + QStringLiteral("...") : selectedText;
    QAction *searchAct = menu.addAction(BrowserIcons::icon(BrowserIcon::Search),
                                        I18n::text(QStringLiteral("context.search_for")).arg(engine, truncated));
    connect(searchAct, &QAction::triggered, this, [this, selectedText] {
      int nextSlot = tabStrip() ? tabStrip()->currentIndex() + 1 : -1;
      // From this page: its container, never the workspace default.
      const int source = tabStrip() ? tabContainerId(tabStrip()->currentIndex()) : 0;
      addNewTab(QUrl(QStringLiteral("dalinira://newtab/")), nextSlot, false, QString{}, true, source);
      navigateFromUserInput(selectedText);
    });

    menu.addSeparator();
  }

  addInspectAction(menu);

  showContentContextMenu(std::move(ownedMenu), globalPos);
}

void BrowserWindow::showEditableContextMenu(dalinira::engine::EngineView *view, int editFlags,
                                            const QPoint &globalPos) {
  if (!view || view != currentEngineView()) return;
  auto ownedMenu = std::make_unique<QMenu>(this);
  QMenu &menu = *ownedMenu;
  menu.setStyleSheet(QStringLiteral(
      "QMenu { background-color: #1b232d; color: #e8eef5; border: 1px solid #3a4857; border-radius: 9px; padding: 6px 4px; font-size: 13px; }"
      "QMenu::item { min-height: 25px; padding: 4px 26px 4px 12px; border-radius: 6px; margin: 1px 3px; }"
      "QMenu::item:selected { background-color: #2b3947; color: #ffffff; }"
      "QMenu::item:disabled { color: #6f7b87; background-color: transparent; }"
      "QMenu::separator { height: 1px; background-color: #33404d; margin: 5px 8px; }"
      "QMenu::icon { padding-left: 6px; }"
  ));
  const QPointer<dalinira::engine::EngineView> target(view);
  const auto add = [&menu, target](const QString &key, QKeySequence::StandardKey shortcut, bool enabled,
                                   const QString &command) {
    QAction *action = menu.addAction(I18n::text(key));
    action->setShortcut(shortcut);
    action->setShortcutContext(Qt::WidgetShortcut);  // a label only: the page owns the keys
    action->setEnabled(enabled);
    QObject::connect(action, &QAction::triggered, &menu, [target, command] {
      if (target) target->runContextMenuEdit(command);
    });
  };
  add(QStringLiteral("omnibox.context.undo"), QKeySequence::Undo, editFlags & dalinira::engine::EditCanUndo,
      QStringLiteral("undo"));
  menu.addSeparator();
  add(QStringLiteral("omnibox.context.cut"), QKeySequence::Cut, editFlags & dalinira::engine::EditCanCut,
      QStringLiteral("cut"));
  add(QStringLiteral("context.copy"), QKeySequence::Copy, editFlags & dalinira::engine::EditCanCopy,
      QStringLiteral("copy"));
  add(QStringLiteral("omnibox.context.paste"), QKeySequence::Paste,
      !QGuiApplication::clipboard()->text().isEmpty(), QStringLiteral("paste"));
  add(QStringLiteral("omnibox.context.delete"), QKeySequence::Delete, editFlags & dalinira::engine::EditCanDelete,
      QStringLiteral("delete"));
  menu.addSeparator();
  add(QStringLiteral("omnibox.context.select_all"), QKeySequence::SelectAll,
      editFlags & dalinira::engine::EditCanSelectAll, QStringLiteral("selectAll"));
  showContentContextMenu(std::move(ownedMenu), globalPos);
}

void BrowserWindow::showPageContextMenu(const QPoint &globalPos) {
  auto ownedMenu = std::make_unique<QMenu>(this);
  QMenu &menu = *ownedMenu;
  menu.setStyleSheet(QStringLiteral(
      "QMenu { background-color: #1b232d; color: #e8eef5; border: 1px solid #3a4857; border-radius: 9px; padding: 6px 4px; font-size: 13px; }"
      "QMenu::item { min-height: 25px; padding: 4px 26px 4px 12px; border-radius: 6px; margin: 1px 3px; }"
      "QMenu::item:selected { background-color: #2b3947; color: #ffffff; }"
      "QMenu::item:disabled { color: #6f7b87; background-color: transparent; }"
      "QMenu::separator { height: 1px; background-color: #33404d; margin: 5px 8px; }"
      "QMenu::icon { padding-left: 6px; }"
  ));

  bool canBack = false;
  bool canFwd = false;
  if (auto *ev = currentEngineView()) {
    canBack = ev->canGoBack();
    canFwd = ev->canGoForward();
  }

  QAction *backAct = menu.addAction(BrowserIcons::icon(BrowserIcon::ArrowLeft), I18n::text(QStringLiteral("context.back")));
  backAct->setEnabled(canBack);
  connect(backAct, &QAction::triggered, this, &BrowserWindow::onBackClicked);

  QAction *forwardAct = menu.addAction(I18n::text(QStringLiteral("context.forward")));
  forwardAct->setEnabled(canFwd);
  connect(forwardAct, &QAction::triggered, this, &BrowserWindow::onForwardClicked);

  QAction *reloadAct = menu.addAction(I18n::text(QStringLiteral("context.reload")));
  addShortcutHint(reloadAct, QStringLiteral("navigation.reload"));
  connect(reloadAct, &QAction::triggered, this, &BrowserWindow::onReloadOrStopClicked);

  menu.addSeparator();

  menu.setToolTipsVisible(true);  // why an engine-unsupported item is disabled

  QAction *savePageAct = menu.addAction(BrowserIcons::icon(BrowserIcon::Save), I18n::text(QStringLiteral("context.save_page_as")));
  savePageAct->setObjectName(QStringLiteral("contextSavePageAction"));
  addShortcutHint(savePageAct, QStringLiteral("page.save"));
  enableForEngine(savePageAct, savePageCapability(), true);
  connect(savePageAct, &QAction::triggered, this, &BrowserWindow::saveCurrentPage);

  QAction *printAct = menu.addAction(BrowserIcons::icon(BrowserIcon::Print), I18n::text(QStringLiteral("context.print")));
  printAct->setObjectName(QStringLiteral("contextPrintAction"));
  addShortcutHint(printAct, QStringLiteral("page.print"));
  enableForEngine(printAct, dalinira::engine::EngineCapability::Print, true);
  connect(printAct, &QAction::triggered, this, &BrowserWindow::printCurrentPage);

  QAction *captureAct = menu.addAction(I18n::text(QStringLiteral("context.capture_page")));
  connect(captureAct, &QAction::triggered, this, &BrowserWindow::captureVisiblePage);

  QAction *readerAct = menu.addAction(I18n::text(QStringLiteral("context.reader_mode")));
  const QUrl pageUrl = currentTabUrl();
  readerAct->setEnabled(pageUrl.scheme() == QLatin1String("http") || pageUrl.scheme() == QLatin1String("https"));
  connect(readerAct, &QAction::triggered, this, &BrowserWindow::showReaderMode);

  QAction *translateAct = menu.addAction(BrowserIcons::icon(BrowserIcon::Language),
      I18n::text(QStringLiteral("context.translate_page")));
  translateAct->setObjectName(QStringLiteral("contextTranslatePageAction"));
  enableForEngine(translateAct, dalinira::engine::EngineCapability::Translation,
                  pageUrl.scheme() == QLatin1String("http") || pageUrl.scheme() == QLatin1String("https"));
  connect(translateAct, &QAction::triggered, this, &BrowserWindow::showTranslatePopup);

  menu.addSeparator();

  QAction *viewSourceAct = menu.addAction(I18n::text(QStringLiteral("context.view_source")));
  addShortcutHint(viewSourceAct, QStringLiteral("page.view_source"));
  connect(viewSourceAct, &QAction::triggered, this, &BrowserWindow::viewCurrentPageSource);

  addInspectAction(menu);

  showContentContextMenu(std::move(ownedMenu), globalPos);
}

BrowserWindow::BrowserWindow(const BrowserServices &services, bool isCaptureShell, QWidget *parent)
    : QMainWindow(parent), services_(services), isCaptureShell_(isCaptureShell) {
  setObjectName(QStringLiteral("BrowserWindow"));
  setWindowFlag(Qt::FramelessWindowHint, true);
  setAttribute(Qt::WA_Hover, true);
  setMouseTracking(true);
  setMinimumSize(640, 420);
  setGeometry(defaultWindowGeometry());
  lastNormalSize_ = size();
  lastNormalGeometry_ = geometry();
  setProperty("daliniraRestoredSize", lastNormalSize_);

  currentWorkspaceEngine_ = dalinira::engine::EngineBackend::selectedEngineType();

  auto composite = std::make_unique<dalinira::core::CompositeNavigationCandidateProvider>(this);
  composite->addProvider(std::make_shared<dalinira::core::BookmarkCandidateProvider>(services_.profileService, services_.profileService, composite.get()));
  composite->addProvider(std::make_shared<dalinira::core::FrequentSitesCandidateProvider>(services_.profileService, services_.profileService, composite.get()));
  composite->addProvider(std::make_shared<dalinira::core::HistoryCandidateProvider>(services_.profileService, services_.profileService, composite.get()));
  composite->addProvider(std::make_shared<dalinira::core::BootstrapWellKnownSiteProvider>());
  candidateProvider_ = std::move(composite);

  setupUi();
  downloadUiModel_ = new DownloadUiModel(services_.profileService, services_.mediaDownload, this);
  downloadPopup_ = new DownloadPopup(downloadUiModel_, this);
  connect(downloadUiModel_, &DownloadUiModel::changed, this, [this] {
    updateDownloadToolbar();
    syncNewTabViews();
  });
  connect(downloadUiModel_, &DownloadUiModel::downloadStarted, this, [this](const QString &) {
    if (QApplication::activeWindow() == this || isActiveWindow()) showDownloadStartedAnimation();
  });
  connect(downloadUiModel_, &DownloadUiModel::downloadCompleted, this, [this](const QString &) {
    if (mediaDownload_) mediaDownload_->acknowledge(downloadAnimationsEnabled());
  });
  connect(downloadUiModel_, &DownloadUiModel::downloadFailed, this, [this](const QString &) {
    if (mediaDownload_) mediaDownload_->acknowledge(downloadAnimationsEnabled());
  });
  connect(downloadPopup_, &DownloadPopup::openDownloadsRequested, this,
          [this] { showMediaDownloads(); });
  connect(downloadPopup_, &DownloadPopup::openMediaDownloadRequested, this,
          [this](const QUrl &url) { showMediaDownloads(url, true); });
  connect(downloadPopup_, &DownloadPopup::openLocalMediaRequested, this,
          &BrowserWindow::openLocalMedia);
  updateDownloadToolbar();
  setupStyle();
  setupTabStripSignals();
  if (services_.tabManager && services_.tabManager->performanceManager()) {
    // Sleeping tabs look asleep in the strip.
    connect(services_.tabManager->performanceManager(), &dalinira::TabPerformanceManager::tabLifecycleStateChanged,
            this, [this](TabManager::TabId id, dalinira::TabLifecycleState) { syncTabSleepingIndicator(id); });
  }
  if (services_.profileService) {
    connect(services_.profileService, &BrowserProfileService::searchSuggestionsChanged, this, [this](bool) {
      syncNewTabViews();
      if (omnibox_->hasFocus()) updateOmniboxSuggestions(omnibox_->text());
    });
    connect(services_.profileService, &BrowserProfileService::searchEngineChanged, this, [this](const QString &) {
      services_.profileService->searchSuggestions()->cancel();
      syncNewTabViews();
      if (omnibox_->hasFocus()) updateOmniboxSuggestions(omnibox_->text());
    });
    connect(services_.profileService, &BrowserProfileService::downloadsChanged,
            this, &BrowserWindow::syncNewTabViews);
    connect(services_.profileService, &BrowserProfileService::downloadsChanged,
            this, &BrowserWindow::updateDownloadProtection);
  }

  connect(&TabThrobber::instance(), &TabThrobber::throbberTick, this, &BrowserWindow::onThrobberTick);

  // Register in global registry for tab drag & attach
  dalinira::desktop_tabs::TabWindowRegistry::instance().registerWindow(this, tabStrip_);

  if (services_.privateProfileOwner) {
    // Keep the shared private profile alive until this window's page children
    // have been destroyed, including when its tabs move to another window.
    auto *lifetime = new QObject(this);
    connect(lifetime, &QObject::destroyed, [owner = services_.privateProfileOwner] {});
  }
  if (isCaptureShell_) {
    setProperty("daliniraDragCaptureShell", true);
  }

  if (qApp) {
    qApp->installEventFilter(this);
  }
  if (auto *gecko = qobject_cast<dalinira::engine::GeckoBackend *>(
          dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko))) {
    connect(gecko, &dalinira::engine::GeckoBackend::mediaRaiseRequested, this,
            [this](QWidget *view) {
              if (!view) return;
              for (int i = 0; i < tabs_.size(); ++i) {
                if (tabs_[i].engineView == view) {
                  if (tabStrip_ && tabStrip_->currentIndex() != i) switchTab(i);
                  if (isMinimized()) showNormal();
                  raise();
                  activateWindow();
                  break;
                }
              }
            });
  }
}

BrowserWindow::~BrowserWindow() {
  if (auto *tor = torService()) tor->disconnect(this);
  if (torBackend_) {
    torBackend_->session()->disconnect(this);
    torBackend_->session()->forceStopHost(QStringLiteral("Tor window closed"));
  }
  if (hasOverrideCursor_) {
    QGuiApplication::restoreOverrideCursor();
    hasOverrideCursor_ = false;
  }
  if (qApp) {
    qApp->removeEventFilter(this);
  }
  // The load line's position filters watch widgets that outlive this body.
  if (bodyContainer_) bodyContainer_->removeEventFilter(this);
  if (centralWidget()) centralWidget()->removeEventFilter(this);
  progressBar_ = nullptr;
  if (hoverCard_) {
    hoverCard_->hideCard();
    delete hoverCard_;
    hoverCard_ = nullptr;
  }
  tabSessionGrants_.clear();
  dalinira::desktop_tabs::TabWindowRegistry::instance().unregisterWindow(this);
}

void BrowserWindow::setupUi() {
  using Metrics = dalinira::ui::BrowserChromeMetrics;

  auto *central = new QWidget(this);
  central->setObjectName(QStringLiteral("centralRoot"));
  central->setMouseTracking(true);
  themeBackdrop_ = new dalinira::theme::ThemeBackdrop(
      central, [this] { return headerRect(centralWidget(), false); }, [this] { return headerRect(centralWidget(), true); });
  auto *rootLayout = new QVBoxLayout(central);
  rootLayout->setContentsMargins(0, 0, 0, 0);
  rootLayout->setSpacing(0);

  // 1. Chrome Unified Titlebar / Top Bar
  topBar_ = new QWidget(central);
  topBar_->setObjectName(QStringLiteral("topBar"));
  topBar_->setFixedHeight(Metrics::topBarHeight);
  topBar_->setMouseTracking(true);
  auto *topLayout = new QHBoxLayout(topBar_);
  topLayout->setContentsMargins(Metrics::spacingMedium, 0, 0, 0);
  topLayout->setSpacing(Metrics::spacingSmall);

  // Tab Search Button (Chrome top-left)
  tabSearchBtn_ = new QToolButton(topBar_);
  tabSearchBtn_->setObjectName(QStringLiteral("tabSearchBtn"));
  // Vector icon rather than the "⌵" text glyph so it does not depend on font coverage.
  tabSearchBtn_->setIcon(BrowserIcons::tintedIcon(BrowserIcon::ChevronDown, QColor(0xc4, 0xc7, 0xc5),
                                                  QColor(0xfb, 0xfb, 0xfe), QColor(0x80, 0x84, 0x88)));
  tabSearchBtn_->setIconSize(QSize(16, 16));
  tabSearchBtn_->setToolTip(shortcutTooltip(QStringLiteral("toolbar.search_tabs"), QStringLiteral("tabs.search")));
  // 28 px wide, the bar's full height: the style sheet's margins place the
  // 28 px square level with the tab bodies, as Chrome.
  tabSearchBtn_->setFixedSize(28, Metrics::topBarHeight);
  connect(tabSearchBtn_, &QToolButton::clicked, this, &BrowserWindow::toggleTabSearchPopup);
  topLayout->addWidget(tabSearchBtn_, 0, Qt::AlignVCenter);

  // Every keyboard shortcut comes from KeyboardShortcutService: one QShortcut
  // per action, rebound in place when the user changes it in Settings.
  setupBrowserShortcuts();

  // Tab Strip (TabStripWidget)
  tabStrip_ = new dalinira::desktop_tabs::TabStripWidget(topBar_);
  tabStrip_->setObjectName(QStringLiteral("tabStrip"));
  tabStrip_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  groupModel_ = new dalinira::desktop_tabs::TabGroupModel(this);
  tabStrip_->setGroupModel(groupModel_);
  // The side panel shows groups as folders: any group change refreshes it.
  {
    using dalinira::desktop_tabs::TabGroupModel;
    const auto refresh = [this] { scheduleSidePanelTabs(); };
    connect(groupModel_, &TabGroupModel::groupAdded, this, refresh);
    connect(groupModel_, &TabGroupModel::groupUpdated, this, refresh);
    connect(groupModel_, &TabGroupModel::groupRemoved, this, refresh);
    connect(groupModel_, &TabGroupModel::tabGroupAssigned, this, refresh);
    connect(groupModel_, &TabGroupModel::tabGroupRemoved, this, refresh);
  }
  connect(tabStrip_, &dalinira::desktop_tabs::TabStripWidget::groupChipClicked,
          this, [this](const QUuid &groupId, const QPoint &globalPos) {
    showTabGroupPopup(groupId, globalPos);
  });
  topLayout->addWidget(tabStrip_, 1, Qt::AlignBottom);

  // Window Caption Controls (Chrome top-right: Minimize, Maximize, Close)
  auto *captionBox = new QWidget(topBar_);
  captionBox->setObjectName(QStringLiteral("captionBox"));
  captionBox->setFixedHeight(Metrics::topBarHeight);
  auto *captionLayout = new QHBoxLayout(captionBox);
  captionLayout->setContentsMargins(0, 0, 0, 0);
  captionLayout->setSpacing(0);

  using dalinira::window_chrome::CaptionButton;
  minBtn_ = new CaptionButton(CaptionButton::Kind::Minimize, captionBox);
  minBtn_->setObjectName(QStringLiteral("captionMinimize"));
  minBtn_->setToolTip(I18n::text(QStringLiteral("toolbar.minimize")));
  minBtn_->setAccessibleName(I18n::text(QStringLiteral("toolbar.minimize")));
  minBtn_->setFixedSize(Metrics::captionCellWidth, Metrics::topBarHeight);

  maxBtn_ = new CaptionButton(CaptionButton::Kind::Maximize, captionBox);
  maxBtn_->setObjectName(QStringLiteral("captionMaximize"));
  maxBtn_->setToolTip(I18n::text(QStringLiteral("toolbar.maximize")));
  maxBtn_->setAccessibleName(I18n::text(QStringLiteral("toolbar.maximize")));
  maxBtn_->setFixedSize(Metrics::captionCellWidth, Metrics::topBarHeight);

  closeBtn_ = new CaptionButton(CaptionButton::Kind::Close, captionBox);
  closeBtn_->setObjectName(QStringLiteral("captionClose"));
  closeBtn_->setToolTip(I18n::text(QStringLiteral("common.close")));
  closeBtn_->setAccessibleName(I18n::text(QStringLiteral("common.close")));
  closeBtn_->setFixedSize(Metrics::captionCellWidth, Metrics::topBarHeight);

  captionLayout->addWidget(minBtn_);
  captionLayout->addWidget(maxBtn_);
  captionLayout->addWidget(closeBtn_);
  topLayout->addWidget(captionBox, 0, Qt::AlignTop | Qt::AlignRight);

  rootLayout->addWidget(topBar_);

  // Connect Window Caption Buttons
  connect(minBtn_, &QAbstractButton::clicked, this, &BrowserWindow::onMinimizeClicked);
  connect(maxBtn_, &QAbstractButton::clicked, this, &BrowserWindow::onMaximizeRestoreClicked);
  connect(closeBtn_, &QAbstractButton::clicked, this, &BrowserWindow::onCloseWindowClicked);

  // 2. Navigation Bar
  navBar_ = new QWidget(central);
  navBar_->setObjectName(QStringLiteral("navBar"));
  navBar_->setFixedHeight(Metrics::navigationBarHeight);
  auto *navLayout = new QHBoxLayout(navBar_);
  navLayout->setContentsMargins(Metrics::spacingMedium, (Metrics::navigationBarHeight - Metrics::navigationButtonSize) / 2, Metrics::spacingMedium, (Metrics::navigationBarHeight - Metrics::navigationButtonSize) / 2);
  navLayout->setSpacing(Metrics::spacingSmall);

  const auto configureNavigationButton = [](QToolButton *button) {
    button->setFixedSize(Metrics::navigationButtonSize,
                         Metrics::navigationButtonSize);
    button->setIconSize(QSize(Metrics::navigationIconSize,
                              Metrics::navigationIconSize));
  };

  backBtn_ = new QToolButton(navBar_);
  backBtn_->setObjectName(QStringLiteral("backBtn"));
  backBtn_->setIcon(BrowserIcons::backIcon());
  backBtn_->setToolTip(shortcutTooltip(QStringLiteral("toolbar.back"), QStringLiteral("navigation.back")));
  backBtn_->setEnabled(false);
  configureNavigationButton(backBtn_);
  navLayout->addWidget(backBtn_);

  forwardBtn_ = new QToolButton(navBar_);
  forwardBtn_->setObjectName(QStringLiteral("forwardBtn"));
  forwardBtn_->setIcon(BrowserIcons::forwardIcon());
  forwardBtn_->setToolTip(shortcutTooltip(QStringLiteral("toolbar.forward"), QStringLiteral("navigation.forward")));
  forwardBtn_->setEnabled(false);
  configureNavigationButton(forwardBtn_);
  navLayout->addWidget(forwardBtn_);

  reloadBtn_ = new QToolButton(navBar_);
  reloadBtn_->setObjectName(QStringLiteral("reloadBtn"));
  reloadBtn_->setIcon(BrowserIcons::reloadIcon());
  reloadBtn_->setToolTip(shortcutTooltip(QStringLiteral("toolbar.reload"), QStringLiteral("navigation.reload")));
  configureNavigationButton(reloadBtn_);
  navLayout->addWidget(reloadBtn_);

  bookmarkBtn_ = new QToolButton(navBar_);
  bookmarkBtn_->setObjectName(QStringLiteral("bookmark-button"));
  bookmarkBtn_->setIcon(BrowserIcons::bookmarkIcon(false));
  bookmarkBtn_->setToolTip(I18n::text(QStringLiteral("toolbar.bookmark_add")));
  configureNavigationButton(bookmarkBtn_);
  bookmarkBtn_->setIconSize(QSize(24, 24));

  // Google Search / Omnibox
  omnibox_ = new OmniboxLineEdit(navBar_);
  omnibox_->setObjectName(QStringLiteral("omnibox"));
  omnibox_->setAccessibleName(I18n::text(QStringLiteral("shortcuts.action.navigation_focus_address")));
  omnibox_->setPlaceholderText(searchEnginePlaceholder(currentSearchEngine()));
  omnibox_->setClearButtonEnabled(true);
  omnibox_->setFixedHeight(Metrics::omniboxHeight);
  omnibox_->setMaximumWidth(1100);
  omnibox_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  // DaliNira's own address-bar menu (edit actions, paste and go/search, search
  // engines) instead of QLineEdit's standard one.
  omnibox_->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(omnibox_, &QWidget::customContextMenuRequested, this, &BrowserWindow::showOmniboxContextMenu);
  searchEngineAction_ = omnibox_->addAction(BrowserIcons::searchEngineIcon(currentSearchEngine()), QLineEdit::LeadingPosition);
  searchEngineAction_->setToolTip(I18n::text(QStringLiteral("toolbar.search_engine")).arg(currentSearchEngine()));
  connect(searchEngineAction_, &QAction::triggered, this, [this] {
    toggleSiteControlsBubble();
  });
  // Chrome-style chip over the leading icon: "Mikrofon kullanılsın mı?" /
  // "Mikrofon kullanılıyor" (docs/plans/2026-12-14-microphone-indicator-design.md).
  permissionChip_ = new OmniboxPermissionChip(omnibox_);
  connect(permissionChip_, &OmniboxPermissionChip::widthChanged, this, [this](int width) {
    if (!omnibox_) return;
    // The leading icon's slot is about 26 px; the text moves past a wider chip.
    omnibox_->setTextMargins(width > 0 ? std::max(0, width - 22) : 0, 0, 0, 0);
    permissionChip_->move(3, (omnibox_->height() - permissionChip_->height()) / 2);
  });
  connect(permissionChip_, &QToolButton::clicked, this, [this] {
    if (permissionChip_->mode() == OmniboxPermissionChip::Mode::Asking) updateGeckoPermissionPrompt();
    else toggleSiteControlsBubble();
  });
  translateAction_ = omnibox_->addAction(BrowserIcons::icon(BrowserIcon::Language), QLineEdit::TrailingPosition);
  translateAction_->setObjectName(QStringLiteral("translateAction"));
  translateAction_->setToolTip(I18n::text(QStringLiteral("toolbar.translate_page")));
  translateAction_->setVisible(false);
  connect(translateAction_, &QAction::triggered, this, [this] {
    if (translateBubble_ && translateBubble_->isVisible()) {
      dismissTranslateBubble();
    } else {
      showTranslatePopup();
    }
  });
  // An installable web app (web-app-v1): install the site as an app, as in
  // Chrome and Brave.
  installAppAction_ = omnibox_->addAction(BrowserIcons::icon(BrowserIcon::WebAppInstall), QLineEdit::TrailingPosition);
  installAppAction_->setObjectName(QStringLiteral("installAppAction"));
  installAppAction_->setVisible(false);
  connect(installAppAction_, &QAction::triggered, this, &BrowserWindow::showWebAppPopup);
  if (services_.profileService) {
    connect(services_.profileService, &BrowserProfileService::searchEngineChanged, this, [this](const QString &) {
      updateSearchEngineIcon();
    });
  }
  // Brave-style: the bookmark button and the address field sit centred in the
  // toolbar; the space beyond the field's maximum width is shared equally on
  // both sides. The spacers have no stretch of their own: below that maximum
  // the field takes all the room and the buttons keep their 4px spacing
  // (stretch 1 against the field's 10 opened a width-dependent gap).
  navLayout->addStretch(0);
  navLayout->addWidget(bookmarkBtn_);
  navLayout->addWidget(omnibox_, 10);
  navLayout->addStretch(0);

  // Feature buttons in Toolbar
  zoomButton_ = new QToolButton(navBar_);
  zoomButton_->setObjectName(QStringLiteral("zoomButton"));
  zoomButton_->setIcon(BrowserIcons::icon(BrowserIcon::Zoom));
  zoomButton_->setToolTip(I18n::text(QStringLiteral("toolbar.zoom")));
  configureNavigationButton(zoomButton_);
  zoomButton_->hide();
  navLayout->addWidget(zoomButton_);

  // Tab tiling: shown while a tile group is (its layouts + Döşemeyi kaldır).
  tileButton_ = new QToolButton(navBar_);
  tileButton_->setObjectName(QStringLiteral("toolbar-tile-button"));
  tileButton_->setIcon(BrowserIcons::icon(BrowserIcon::Cards));
  tileButton_->setToolTip(I18n::text(QStringLiteral("toolbar.tile")));
  tileButton_->setPopupMode(QToolButton::InstantPopup);
  tileButton_->setMenu(new QMenu(tileButton_));
  configureNavigationButton(tileButton_);
  tileButton_->hide();
  navLayout->addWidget(tileButton_);

  // Find in page has no toolbar button: it is not an extension. It opens
  // from Ctrl+F and the main menu ("Find in page…").

  auto *siteProtection = services_.profileService ? services_.profileService->siteProtection() : nullptr;

  createExtensionsToolbar(navLayout, configureNavigationButton);

  // Pulse (Song recognition) Button
  pulseButton_ = new PulseToolbarButton(services_.songRecognition, services_.songFinderSettings, navBar_);
  configureNavigationButton(pulseButton_);
  navLayout->addWidget(pulseButton_);

  // Unified Downloads entry point; media analysis remains opt-in/event-driven.
  mediaDownload_ = new DownloadToolbarButton(navBar_);
  mediaDownload_->setObjectName(QStringLiteral("mediaDownloadButton"));
  configureNavigationButton(mediaDownload_);
  navLayout->addWidget(mediaDownload_);

  // Password Manager Button
  passwordsBtn_ = new QToolButton(navBar_);
  passwordsBtn_->setObjectName(QStringLiteral("passwordsButton"));
  passwordsBtn_->setIcon(BrowserIcons::icon(BrowserIcon::LangPassword));
  passwordsBtn_->setToolTip(QStringLiteral("Lang Password"));
  configureNavigationButton(passwordsBtn_);
  navLayout->addWidget(passwordsBtn_);

  // Tor Network Button (OFF by default; zero Tor processes started until explicitly enabled)
  if (!services_.torService) {
    ownedTorService_ = new dalinira::tor::TorBrowserService(this);
  }
  if (auto *tor = torService()) {
    // Tor tabs run on their own private compositor inside this process, which
    // needs Qt on a native Wayland connection (never X11/XWayland).
    bool nativeWayland = false;
#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
    auto *wayland = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>() : nullptr;
    nativeWayland = QGuiApplication::platformName().startsWith(QLatin1String("wayland")) && wayland &&
                    wayland->display() != nullptr;
#endif
    if (!nativeWayland && QGuiApplication::platformName() != QLatin1String("offscreen")) {
      tor->setTorTabsUnavailableReason(I18n::text(QStringLiteral("tor.wayland_required")));
    }
  }
  torButton_ = new dalinira::tor::TorToolbarButton(torService(), navBar_);
  configureNavigationButton(torButton_);
  navLayout->addWidget(torButton_);
  connect(torButton_, &dalinira::tor::TorToolbarButton::newTorTabRequested, this, [this] {
    openTorTab();
  });
  if (auto *tor = torService()) {
    connect(tor, &dalinira::tor::TorBrowserService::stateChanged, this,
            [this](dalinira::tor::TorSessionState state) {
      if (state == dalinira::tor::TorSessionState::Disabled) {
        stopTorTabSession({});
        closeTorTabs();
      }
      updateTorTabVisuals();
    });
    connect(tor, &dalinira::tor::TorBrowserService::failClosedNotified, this,
            [this](const QString &reason) { stopTorTabSession(reason); });
    connect(tor, &dalinira::tor::TorBrowserService::newIdentityCompleted, this, [this] {
      stopTorTabSession({});
      if (closeTorTabs(true)) openTorTab();
    });
  }

  // The extensions (puzzle) button sits at the right end, before the menu,
  // as in Chrome; its panel also lists the features above.
  navLayout->addWidget(extensionsToolbar_->menuButton());
  extensionsToolbar_->refresh();

  // Main Menu (Hamburger) Button
  mainMenuBtn_ = new QToolButton(navBar_);
  mainMenuBtn_->setObjectName(QStringLiteral("mainMenuButton"));
  mainMenuBtn_->setText(QString::fromUtf8("☰"));
  mainMenuBtn_->setToolTip(I18n::text(QStringLiteral("toolbar.main_menu")));
  configureNavigationButton(mainMenuBtn_);
  navLayout->addWidget(mainMenuBtn_);
  // DaliNira's own feature buttons: shown or hidden in Settings > Features,
  // for every window at once.
  applyToolbarFeatureVisibility();
  connect(dalinira::layout::ToolbarFeatureNotifier::instance(),
          &dalinira::layout::ToolbarFeatureNotifier::visibilityChanged, this,
          [this] { applyToolbarFeatureVisibility(); });
  connectExtensionUpdateNotices();
  connectContainerRegistry();

  rootLayout->addWidget(navBar_);

  // Bookmark Bar (Under navigation bar)
  bookmarkBar_ = new QToolBar(central);
  bookmarkBar_->setObjectName(QStringLiteral("bookmark-bar"));
  bookmarkBar_->setMovable(false);
  bookmarkBar_->setIconSize(QSize(Metrics::bookmarkIconSize,
                                  Metrics::bookmarkIconSize));
  bookmarkBar_->setFixedHeight(Metrics::bookmarkBarHeight);
  bookmarkBar_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  if (bookmarkBar_->layout()) {
    bookmarkBar_->layout()->setContentsMargins(6, 0, 6, 0);
    bookmarkBar_->layout()->setSpacing(3);
  }
  bookmarkBar_->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(bookmarkBar_, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
    showBookmarkContextMenu(QUrl(), QString(), bookmarkBar_->mapToGlobal(pos));
  });
  // Bookmark order belongs to the library and never reorders New Tab shortcuts.
  bookmarkReorder_ = new BookmarkBarReorder(bookmarkBar_, [this](const QUrl &url, int toIndex) {
    if (services_.profileService) services_.profileService->moveBookmark(url, toIndex);
  }, this);
  rootLayout->addWidget(bookmarkBar_);

  renderBookmarks();
  bookmarkBar_->setVisible(false);
  updateBookmarkBarVisibility();

  // 3. Thin loading progress bar (Chrome blue accent)
  // The load indicator is a line over the bottom edge of the chrome, a child
  // of the root widget and not part of its layout: showing or hiding it never
  // moves the page area (a native child window that would have to relayout).
  progressBar_ = new QProgressBar(central);
  progressBar_->setObjectName(QStringLiteral("loadProgressBar"));
  progressBar_->setFixedHeight(Metrics::progressLineHeight);
  progressBar_->setTextVisible(false);
  progressBar_->setRange(0, 100);
  progressBar_->hide();

  // 3b. Tor Tab Visual Separation Banner (hidden for normal tabs; shown only on Tor tabs)
  torBanner_ = new dalinira::tor::TorTabBanner(torService(), central);
  torBanner_->hide();
  rootLayout->addWidget(torBanner_);

  // 4. Main Body Container (SidePanel & Page Content Stack)
  bodyContainer_ = new QWidget(central);
  bodyContainer_->setObjectName(QStringLiteral("bodyContainer"));
  bodyLayout_ = new QHBoxLayout(bodyContainer_);
  bodyLayout_->setContentsMargins(0, 0, 0, 0);
  bodyLayout_->setSpacing(0);

  sidePanel_ = new dalinira::layout::BrowserSidePanel(bodyContainer_);
  sidePanel_->hide();
  sidePanel_->setBookmarksEnabled(dalinira::layout::sidePanelBookmarksVisible());
  sidePanel_->setTranslucentEnabled(dalinira::layout::sidePanelTranslucentEnabled());
  sidePanel_->setWallpaperGlassEnabled(dalinira::layout::sidePanelWallpaperGlassEnabled());
  sidePanel_->setOpacityPercent(dalinira::layout::sidePanelOpacity());
  sidePanel_->setBlurPercent(dalinira::layout::sidePanelBlur());

  pageStack_ = new QStackedWidget(bodyContainer_);
  pageStack_->setObjectName(QStringLiteral("pageStack"));
  pageStack_->setStyleSheet(QStringLiteral("#pageStack { background-color: #07111f; }"));
  bodyLayout_->addWidget(pageStack_, 1);
  sidePanel_->setBackdropPageArea(pageStack_);
  sidePanel_->setLiveBackdropSource(liveGlassSource(dalinira::engine::EngineView::kSidePanelBackdropSlot));
  createTileController();

  rootLayout->addWidget(bodyContainer_, 1);
  bodyContainer_->installEventFilter(this);
  central->installEventFilter(this);

  layoutController_ = new dalinira::layout::BrowserLayoutController(
      this, bodyContainer_, bodyLayout_, sidePanel_, pageStack_, topBar_, tabStrip_, navBar_, this);
  if (currentWorkspaceEngine_ == dalinira::engine::EngineType::Gecko)
    layoutController_->setNativeOverlayHost(this);
  if (auto *strip = dynamic_cast<dalinira::layout::LiveGlassStrip *>(layoutController_->windowControlsStrip()))
    strip->glass()->setSource(liveGlassSource(dalinira::engine::EngineView::kWindowControlsBackdropSlot));
  const QPointer<BrowserProfileService> panelProfile(services_.profileService);
  sidePanelController_ = new dalinira::layout::BrowserSidePanelController(
      sidePanel_, layoutController_, [panelProfile] {
        return panelProfile && panelProfile->newTabBackgroundStore()
            ? panelProfile->newTabBackgroundStore()->managedImagePath() : QString();
      }, this);
  sidePanelController_->setGalleryPathProvider([panelProfile](const QString &imageId) {
    return panelProfile && panelProfile->newTabBackgroundStore()
        ? panelProfile->newTabBackgroundStore()->galleryImagePath(imageId) : QString();
  });
  // Icons while hidden: the strip beside the page (placed by the layout
  // controller), fed with the panel's own tabs.
  iconStrip_ = new dalinira::layout::SidePanelIconStrip(bodyContainer_);
  layoutController_->setIconStrip(iconStrip_);
  layoutController_->setIconStripEnabled(dalinira::layout::sidePanelIconStripEnabled());
  layoutController_->setCompactTopBarEnabled(dalinira::layout::compactTopBarEnabled());
  sidePanelController_->setIconStrip(iconStrip_);
  connect(iconStrip_, &dalinira::layout::SidePanelIconStrip::tabSelected, this, &BrowserWindow::switchTab);
  dalinira::layout::NavigationControlsController::Controls controls;
  controls.navigationBar = navBar_;
  controls.topBar = topBar_;
  controls.tabStrip = tabStrip_;
  controls.address = omnibox_;
  controls.back = backBtn_;
  controls.forward = forwardBtn_;
  controls.reload = reloadBtn_;
  controls.bookmark = bookmarkBtn_;
  controls.menu = mainMenuBtn_;
  controls.minimize = minBtn_;
  controls.maximize = maxBtn_;
  controls.close = closeBtn_;
  controls.captions = closeBtn_ ? closeBtn_->parentWidget() : nullptr;  // #captionBox
  navigationControls_ = new dalinira::layout::NavigationControlsController(controls, sidePanel_, layoutController_, this);
  applyLayoutMode(dalinira::layout::BrowserSidePanelController::initialLayoutMode());

  // The bookmarks bar keeps its row under the navigation bar, or floats over
  // the top of the page (auto-hide mode) without resizing it.
  bookmarkBarController_ = new dalinira::layout::BookmarkBarController(
      bookmarkBar_, rootLayout, navBar_, bodyContainer_, pageStack_, this);
  connect(bookmarkReorder_, &BookmarkBarReorder::dragActiveChanged, bookmarkBarController_,
          &dalinira::layout::BookmarkBarController::setDragActive);
  // A Gecko page is the host's foreign X11 window: as the window's other
  // overlays (keepOverlayAboveNativePage), the floating bar is a native child
  // of the window, stacked above it.
  if (currentWorkspaceEngine_ == dalinira::engine::EngineType::Gecko)
    bookmarkBarController_->setNativeOverlayHost(this);
  applyBookmarkBarPresentation();

  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::tabSelected, this, &BrowserWindow::switchTab);
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::tabCloseRequested, this, &BrowserWindow::closeTab);
  // The panel's pin toggle flips the shared auto-hide preference.
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::pinToggleRequested, this, [this] {
    if (layoutController_) applySidePanelAutoHideToAllWindows(layoutController_->isPinned());
  });
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::tabContextMenuRequested,
          this, &BrowserWindow::onTabContextMenuRequested);
  // Folders: a header click folds the group, its menu is the group's popup,
  // drops join or leave a group, and the pinned grid pins or unpins.
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::groupCollapseToggled, this, [this](const QUuid &id) {
    if (!groupModel_) return;
    if (auto group = groupModel_->group(id)) {
      group->collapsed = !group->collapsed;
      groupModel_->addOrUpdateGroup(*group);  // saved with the session, as the pins
    }
  });
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::groupContextMenuRequested, this,
          [this](const QUuid &id, QPoint global) { showTabGroupPopup(id, global); });
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::tabGroupDropRequested, this,
          [this](int index, const QUuid &id) {
    if (index < 0 || index >= tabs_.size()) return;
    if (id.isNull()) removeTabFromGroup(tabs_[index].id);
    else assignTabToGroup(tabs_[index].id, id);
  });
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::tabPinDropRequested, this, [this](int index, bool pinned) {
    if (index >= 0 && index < tabs_.size() && tabs_[index].isPinned != pinned) toggleTabPin(index);
  });
  // A side tab's hover card is the classic strip's card (same memory lines).
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::tabHovered, this, &BrowserWindow::onTabHovered);
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::tabHoverLeave, this, &BrowserWindow::onTabHoverLeave);
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::tabMoved, this, &BrowserWindow::moveTab);
  // In side-panel layouts, dragging a tab from the panel onto the page area
  // previews a split drop zone and tiles the tab there instead of detaching
  // it into a new window. Classic top-strip dragging keeps its detach flow.
  const auto isSidePanelMode = [this] {
    return layoutController_ && layoutController_->currentMode() != dalinira::layout::BrowserLayoutMode::Classic;
  };
  const auto sidePanelPageDropPoint = [this](const QPoint &globalPosition, QPoint *pagePos) -> bool {
    if (!pageStack_ || !pageStack_->isVisible()) return false;
    if (sidePanel_ && sidePanel_->isVisible() &&
        sidePanel_->rect().contains(sidePanel_->mapFromGlobal(globalPosition)))
      return false;
    const QPoint local = pageStack_->mapFromGlobal(globalPosition);
    if (!pageStack_->rect().contains(local)) return false;
    if (pagePos) *pagePos = local;
    return true;
  };
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::tabDragMoved,
          this, [this, isSidePanelMode, sidePanelPageDropPoint](int index, const QPoint &globalPosition) {
    if (!tiles_) return;
    QPoint pagePos;
    if (!isSidePanelMode() || index < 0 || index >= tabs_.size() ||
        !sidePanelPageDropPoint(globalPosition, &pagePos)) {
      tiles_->clearDropPreview();
      return;
    }
    tiles_->updateDropPreview(tabs_[index].id, pagePos);
  });
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::tabDragActiveChanged, this, [this](bool active) {
    if (!active && tiles_) tiles_->clearDropPreview();
  });
  sidePanel_->setPageDropHandler(
      [this, isSidePanelMode, sidePanelPageDropPoint](int index, const QPoint &globalPosition) {
    if (tiles_) tiles_->clearDropPreview();
    if (!isSidePanelMode()) return false;
    QPoint pagePos;
    if (tiles_ && index >= 0 && index < tabs_.size() && sidePanelPageDropPoint(globalPosition, &pagePos)) {
      const quint64 tabId = tabs_[index].id;
      QTimer::singleShot(0, this, [this, tabId, pagePos] {
        if (tiles_) tiles_->applyDrop(tabId, pagePos);
      });
    }
    return true;
  });
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::tabDetachRequested,
          this, [this](int index, const QPoint &globalPosition) {
    if (index < 0 || index >= tabs_.size() || !canMoveTabToAnotherWindow(tabs_[index].id)) return;

    QScreen *screen = QGuiApplication::screenAt(globalPosition);
    if (!screen) screen = QGuiApplication::primaryScreen();
    const QRect available = screen ? screen->availableGeometry()
                                   : QRect(0, 0, 1200, 800);
    const int minimumWidth = qMin(720, available.width());
    const int maximumWidth = qMin(1200, available.width());
    const int minimumHeight = qMin(520, available.height());
    const int maximumHeight = qMin(800, available.height());
    const QSize detachedSize(
        qBound(minimumWidth, available.width() * 3 / 5, maximumWidth),
        qBound(minimumHeight, available.height() * 3 / 5, maximumHeight));
    QPoint detachedPosition = globalPosition - QPoint(detachedSize.width() / 3, 28);
    detachedPosition.setX(qBound(available.left(), detachedPosition.x(),
                                 available.right() - detachedSize.width() + 1));
    detachedPosition.setY(qBound(available.top(), detachedPosition.y(),
                                 available.bottom() - detachedSize.height() + 1));

    auto *destination = createWindow(services_);
    destination->resize(detachedSize);
    destination->move(detachedPosition);

    destination->show();
    if (!transferSidePanelTabTo(tabs_[index].id, destination, 0)) {
      destination->close();  // deletes it (createWindow)
    } else {
      destination->raise();
    }
  });
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::tabTransferRequested,
          this, [this](dalinira::layout::BrowserSidePanel *sourcePanel,
                      int sourceIndex, int targetIndex) {
    auto *sourceWindow = sourcePanel
        ? qobject_cast<BrowserWindow *>(sourcePanel->window()) : nullptr;
    if (!sourceWindow || sourceIndex < 0 || sourceIndex >= sourceWindow->tabCount()) return;
    sourceWindow->transferSidePanelTabTo(
        sourceWindow->tabInfo(sourceIndex).id, this, targetIndex);
  });
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::newTabRequested, this, [this] {
    openConfiguredNewTab();
  });
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::newTabContextMenuRequested,
          this, &BrowserWindow::showNewTabButtonContextMenu);
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::bookmarksRequested, this, [this] {
    auto *menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("sidebarBookmarksMenu"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    populateBookmarkLocationsMenu(menu);
    menu->popup(QCursor::pos());
  });
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::bookmarkActivated, this,
          [this](const QUrl &url, Qt::KeyboardModifiers modifiers, bool middleButton) {
            openBookmarkUrl(url, linkTargetFor(modifiers, middleButton));
          });
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::quickAccessActivated, this, &BrowserWindow::activateQuickAccessSite);
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::quickAccessRemoveRequested, this, [this](const QUrl &url) {
    if (services_.profileService) services_.profileService->removeQuickAccess(url, currentEngineScope());
  });
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::quickAccessMenuAboutToShow, this,
          [this](const QUrl &url, QMenu *menu) { addSavedSiteWorkspacesMenu(menu, url); });
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::historyRequested, this, [this] {
    showSettings(SettingsPage::Category::History);
  });
  connect(sidePanel_, &dalinira::layout::BrowserSidePanel::settingsRequested, this, [this] {
    showSettings();
  });
  // After the side panel exists: its workspace row is wired here.
  connectWorkspaceRegistry();
  connectSimpleMode();

  setCentralWidget(central);

  // Connect navigation buttons
  connect(backBtn_, &QToolButton::clicked, this, &BrowserWindow::onBackClicked);
  connect(forwardBtn_, &QToolButton::clicked, this, &BrowserWindow::onForwardClicked);
  connect(reloadBtn_, &QToolButton::clicked, this, &BrowserWindow::onReloadOrStopClicked);
  if (homeBtn_) connect(homeBtn_, &QToolButton::clicked, this, &BrowserWindow::onHomeClicked);
  suggestionModel_ = new QStandardItemModel(this);
  suggestionCompleter_ = new QCompleter(suggestionModel_, this);
  suggestionCompleter_->setCompletionMode(QCompleter::UnfilteredPopupCompletion);
  suggestionCompleter_->setMaxVisibleItems(10);
  suggestionPopup_ = suggestionCompleter_->popup();
  omnibox_->setCompleter(suggestionCompleter_);
  suggestionPopup_->setObjectName(QStringLiteral("omnibox-suggestions"));
  suggestionPopup_->setStyleSheet(QStringLiteral(
      // The lower part of one card with the focused address field (as in
      // Brave): the field's focus border continues around it, no top edge.
      "#omnibox-suggestions { background:#2a2c32; color:#fbfbfe;"
      " border:2px solid #8ab4f8; border-top:none;"
      " border-bottom-left-radius:12px; border-bottom-right-radius:12px;"
      " padding:4px 0 6px; outline:none; }"
      "#omnibox-suggestions::item { min-height:28px; padding:3px 8px; }"
      "#omnibox-suggestions::item:selected { background:rgba(138, 180, 248, 0.16); color:#fbfbfe; }"));
  suggestionPopup_->setItemDelegate(new SuggestionRemoveDelegate(suggestionPopup_, [this](const QModelIndex &index) {
    if (!usesPersistentProfile() || !services_.profileService) return;
    const QString input = omnibox_->text();
    if (services_.profileService->removeSuggestion(index.data(Qt::UserRole + 2).toString(),
            index.data(Qt::DisplayRole).toString(), index.data(Qt::UserRole + 1).toUrl()))
      updateOmniboxSuggestions(input);
  }));
  connect(suggestionCompleter_, qOverload<const QModelIndex &>(&QCompleter::activated), this,
          [this](const QModelIndex &index) {
            activateSuggestion(index.data(Qt::UserRole + 1).toUrl(), index.data(Qt::DisplayRole).toString(),
                               index.data(Qt::UserRole + 2).toString());
          });
  connect(omnibox_, &QLineEdit::textEdited, this, &BrowserWindow::updateOmniboxSuggestions);
  connect(omnibox_, &QLineEdit::returnPressed, this, &BrowserWindow::onOmniboxReturnPressed);

  // Connect feature buttons
  if (siteProtection) {
    connect(siteProtection, &SiteProtectionService::autoReloadRequested, this, &BrowserWindow::scheduleProtectionReload);
    // A site's policy changed: only a shown page of that site (or a subdomain)
    // reloads, in whichever window shows it; unrelated pages keep their state.
    connect(siteProtection, &SiteProtectionService::siteAutoReloadRequested, this, [this](const QString &site) {
      QString host = currentTabUrl().host().toLower();
      if (host.endsWith(QLatin1Char('.'))) host.chop(1);
      const QString clean = site.toLower();
      if (!clean.isEmpty() && (host == clean || host.endsWith(QLatin1Char('.') + clean))) scheduleProtectionReload();
    });
  }

  connect(pulseButton_, &PulseToolbarButton::openFullPageRequested, this, &BrowserWindow::showSongFinder);
  connect(pulseButton_, &PulseToolbarButton::openSettingsRequested, this, &BrowserWindow::showSongFinderSettings);
  connect(pulseButton_, &PulseToolbarButton::openUrlRequested, this, [this](const QUrl &url) {
    addNewTab(url);
  });
  if (services_.songRecognition) {
    connect(services_.songRecognition, &SongRecognitionService::stateChanged, this,
            [this](SongRecognitionService::State state, const QString &) {
      if (state != SongRecognitionService::State::Listening) return;
      QWidget *active = qApp ? qApp->activeWindow() : nullptr;
      bool belongsToThisWindow = isActiveWindow();
      for (QWidget *widget = active; widget && !belongsToThisWindow; widget = widget->parentWidget()) {
        belongsToThisWindow = widget == this;
      }
      if (!belongsToThisWindow) return;
      if (webApp_) {
        services_.songRecognition->clearWebContextMetadata();
        return;
      }
      const int index = tabStrip_ ? tabStrip_->currentIndex() : -1;
      if (index < 0 || index >= tabs_.size() || !tabs_[index].engineView || tabs_[index].isInternal) {
        services_.songRecognition->clearWebContextMetadata();
        return;
      }
      QString cleanTitle = tabs_[index].title.trimmed();
      if (cleanTitle.endsWith(QStringLiteral(" - YouTube"), Qt::CaseInsensitive)) cleanTitle.chop(10);
      const QStringList parts = cleanTitle.split(QStringLiteral(" - "));
      if (parts.size() >= 2) {
        services_.songRecognition->setWebContextMetadata(
            parts.mid(1).join(QStringLiteral(" - ")).trimmed(), parts.first().trimmed());
      } else {
        services_.songRecognition->setWebContextMetadata(cleanTitle, QString());
      }
    });
  }

  connect(mediaDownload_, &QToolButton::clicked, this, [this] {
    if (!downloadPopup_) return;
    if (downloadPopup_->isVisible()) {
      downloadPopup_->hide();
    } else {
      const QUrl activeUrl = currentActiveWebUrl();
      const bool pageHasMedia = currentTabAudible();
      if (!activeUrl.isEmpty() && MediaPlatformRegistry::shouldAutoAnalyzeMedia(activeUrl, pageHasMedia)) {
        const QString pageTitle = currentTabTitle();
        // Resolve while the source page is still the active tab. The popup's
        // second click must only forward this captured permalink; it must not
        // depend on whichever tab happens to be active later.
        resolveActiveMediaPageUrl(activeUrl, [this, activeUrl, pageTitle](const QUrl &resolvedUrl) {
          if (!downloadPopup_ || !mediaDownload_) return;
          if (MediaPlatformRegistry::isGenericPlatformFeedUrl(resolvedUrl)) {
            downloadPopup_->setSuggestedMedia(QUrl{}, QString{});
          } else {
            const QString popupDetail = resolvedUrl != activeUrl
                ? resolvedUrl.toDisplayString(QUrl::RemoveScheme | QUrl::RemoveQuery
                                              | QUrl::RemoveFragment).left(160)
                : pageTitle;
            downloadPopup_->setSuggestedMedia(resolvedUrl, popupDetail);
          }
          downloadPopup_->showAnchored(toolbarFeatureAnchor(mediaDownload_), false);
        });
        return;
      } else {
        downloadPopup_->setSuggestedMedia(QUrl{}, QString{});
      }
      downloadPopup_->showAnchored(toolbarFeatureAnchor(mediaDownload_), false);
    }
  });

  connect(passwordsBtn_, &QToolButton::clicked, this, &BrowserWindow::toggleLangPasswordPopup);
  connect(bookmarkBtn_, &QToolButton::clicked, this, &BrowserWindow::toggleCurrentBookmark);
  connect(mainMenuBtn_, &QToolButton::clicked, this, &BrowserWindow::showMainMenu);
  if (services_.profileService) {
    connect(services_.profileService, &BrowserProfileService::bookmarksChanged, this, &BrowserWindow::renderBookmarks);
    connect(services_.profileService, &BrowserProfileService::quickAccessChanged, this, [this] {
      updateSidePanelTabs();
      syncNewTabViews();
    });
    connect(services_.profileService, &BrowserProfileService::historyChanged, this, &BrowserWindow::syncNewTabViews);
  }

  connect(zoomButton_, &QToolButton::clicked, this, &BrowserWindow::showZoomPopup);
}

void BrowserWindow::setupStyle() {
  using Metrics = dalinira::ui::BrowserChromeMetrics;
  // Style-sheet literals that mirror BrowserChromeMetrics tokens.
  const auto tokens = [](QString css) {
    return css.replace(QStringLiteral("%HOVER_RADIUS%"), QString::number(Metrics::hoverRadius))
        .replace(QStringLiteral("%PILL_RADIUS%"), QString::number(Metrics::radiusPill))
        .replace(QStringLiteral("%SP_ADDR_RADIUS%"), QString::number(Metrics::sidePanelAddressRadius))
        .replace(QStringLiteral("%BUTTON%"), QString::number(Metrics::navigationButtonSize));
  };
  setStyleSheet(tokens(QStringLiteral(
      "QMainWindow { background-color: #2a2c32; }"
      "#centralRoot, #topBarOverlay, #topBarOverlayContent { background-color: #2a2c32; }"
      "#topBar { background-color: #2a2c32; }"
      "#tabStrip { background-color: #2a2c32; }"
      "#pageStack { background-color: #07111f; }"
      "#tabSearchBtn {"
      "  color: #c4c7c5;"
      "  background: transparent;"
      "  border: none;"
      "  border-radius: %HOVER_RADIUS%px;"
      "  font-size: 13px;"
      "  font-weight: bold;"
      "}"
      "#tabSearchBtn:hover { background-color: rgba(255, 255, 255, 0.12); }"
      "#captionBox { background: transparent; }"
      "#windowControlsStrip { background-color: #090a0e; }"
      "#navBar {"
      "  background-color: #393b42;"
      "  border: none;"
      "}"
      "#bookmark-bar {"
      "  background-color: #393b42;"
      "  border: none;"
      "  border-bottom: 1px solid #2a2c32;"
      "  spacing: 3px;"
      "  padding: 0px 6px;"
      "  min-height: 34px;"
      "  max-height: 34px;"
      "}"
      "#bookmark-bar[floatingCard=\"true\"] {"
      "  border: 1px solid rgba(255, 255, 255, 0.10);"
      "  border-radius: 10px;"
      "}"
      "#bookmark-bar QToolButton {"
      "  color: #d8dce0;"
      "  background: transparent;"
      "  border: none;"
      "  border-radius: 4px;"
      "  padding: 2px 7px;"
      "  font-size: 12px;"
      "  font-weight: 500;"
      "  min-width: 20px;"
      "  max-width: 220px;"
      "  min-height: 22px;"
      "  max-height: 22px;"
      "  qproperty-toolButtonStyle: ToolButtonTextBesideIcon;"
      "}"
      "#bookmark-bar QToolButton:hover {"
      "  background-color: rgba(255, 255, 255, 0.12);"
      "  color: #ffffff;"
      "}"
      "#bookmark-bar #appsButton {"
      "  min-width: 28px;"
      "  max-width: 28px;"
      "  min-height: 22px;"
      "  max-height: 22px;"
      "  padding: 2px;"
      "  border-radius: 4px;"
      "  qproperty-toolButtonStyle: ToolButtonIconOnly;"
      "}"
      "#bookmark-bar #bookmarkItemButton {"
      "  padding-right: 3px;"
      "  border-top-right-radius: 0px;"
      "  border-bottom-right-radius: 0px;"
      "}"
      "#bookmark-bar #bookmarkRemoveButton {"
      "  color: #aeb7c2;"
      "  min-width: 20px; max-width: 20px;"
      "  min-height: 22px; max-height: 22px;"
      "  padding: 2px;"
      "  border-top-left-radius: 0px;"
      "  border-bottom-left-radius: 0px;"
      "  qproperty-toolButtonStyle: ToolButtonIconOnly;"
      "}"
      "#bookmark-bar #bookmarkRemoveButton:hover {"
      "  color: #ffffff;"
      "  background-color: rgba(220, 65, 65, 0.42);"
      "}"
      "#mediaDownloadButton[activeMedia=\"true\"] {"
      "  color: #4fc3f7;"
      "  background-color: rgba(79, 195, 247, 0.22);"
      "  border-radius: %HOVER_RADIUS%px;"
      "}"
      "#navBar > QToolButton, #topBar > QToolButton[compactToolbarButton=\"true\"], #extensionsToolbar > QToolButton, #tabSearchBtn {"
      "  color: #fbfbfe;"
      "  background: transparent;"
      "  border: none;"
      "  border-radius: %HOVER_RADIUS%px;"
      "  min-width: %BUTTON%px;"
      "  max-width: %BUTTON%px;"
      "  min-height: %BUTTON%px;"
      "  max-height: %BUTTON%px;"
      "  font-size: 18px;"
      "  font-weight: bold;"
      "}"
      "#navBar > QToolButton:hover, #topBar > QToolButton[compactToolbarButton=\"true\"]:hover, #extensionsToolbar > QToolButton:hover, #tabSearchBtn:hover {"
      "  background-color: rgba(255, 255, 255, 0.12);"
      "}"
      "#navBar > QToolButton:pressed, #topBar > QToolButton[compactToolbarButton=\"true\"]:pressed, #extensionsToolbar > QToolButton:pressed, #tabSearchBtn:pressed {"
      "  background-color: rgba(255, 255, 255, 0.18);"
      "}"
      "#navBar > QToolButton:checked, #topBar > QToolButton[compactToolbarButton=\"true\"]:checked, #extensionsToolbar > QToolButton:checked, #tabSearchBtn:checked {"
      "  background-color: rgba(138, 180, 248, 0.20);"
      "}"
      "#navBar > QToolButton:disabled, #topBar > QToolButton[compactToolbarButton=\"true\"]:disabled, #extensionsToolbar > QToolButton:disabled, #tabSearchBtn:disabled { color: #5b5b66; }"
      "#topBar > QToolButton[compactToolbarButton=\"true\"] {"
      "  min-width: 28px; max-width: 28px; min-height: 28px; max-height: 28px;"
      "  font-size: 16px;"
      "}"
      // As Chrome: the tab list button is a filled 28 px rounded square, level
      // with the tab bodies (6 px below the strip's top, 34 px high: margins
      // 9 + 3 around 28 in the 40 px bar; min/max-height is the box without margins).
      "#tabSearchBtn {"
      "  min-width: 28px; max-width: 28px; min-height: 28px; max-height: 28px;"
      "  margin-top: 9px; margin-bottom: 3px;"
      "  background-color: #393b42;"
      "  border-radius: 8px;"
      "  font-size: 14px;"
      "}"
      "#tabSearchBtn:hover { background-color: #45474f; }"
      "#tabSearchBtn:pressed { background-color: #50525a; }"
      "#omnibox {"
      "  background-color: #27292e;"
      "  color: #fbfbfe;"
      "  border: 1px solid #27292e;"
      "  border-top-left-radius: %PILL_RADIUS%px;"
      "  border-top-right-radius: %PILL_RADIUS%px;"
      "  border-bottom-left-radius: %PILL_RADIUS%px;"
      "  border-bottom-right-radius: %PILL_RADIUS%px;"
      "  padding: 0px 10px;"
      "  font-size: 13px;"
      "  selection-background-color: #8ab4f8;"
      "  selection-color: #1c1b22;"
      "}"
      "#omnibox:focus {"
      "  border: 2px solid #8ab4f8;"
      "  border-top-left-radius: %PILL_RADIUS%px;"
      "  border-top-right-radius: %PILL_RADIUS%px;"
      "  border-bottom-left-radius: %PILL_RADIUS%px;"
      "  border-bottom-right-radius: %PILL_RADIUS%px;"
      "  background-color: #202227;"
      "  padding: 0px 9px;"
      "}"
      "#omnibox[compactTopBar=\"true\"] {"
      "  background-color: #1f2126;"
      "  border: 1px solid rgba(255, 255, 255, 0.10);"
      "}"
      "#omnibox[sidePanel=\"true\"], #omnibox:focus[sidePanel=\"true\"] {"
      "  border-top-left-radius: %SP_ADDR_RADIUS%px;"
      "  border-top-right-radius: %SP_ADDR_RADIUS%px;"
      "  border-bottom-left-radius: %SP_ADDR_RADIUS%px;"
      "  border-bottom-right-radius: %SP_ADDR_RADIUS%px;"
      "}"
      // Suggestions open (as in Brave): the field is the top of one card with
      // its list. Rounded top, no bottom edge; the list carries the rest.
      "#omnibox[suggestionsOpen=\"true\"], #omnibox:focus[suggestionsOpen=\"true\"] {"
      "  border-bottom: none;"
      "  border-top-left-radius: 12px;"
      "  border-top-right-radius: 12px;"
      "  border-bottom-left-radius: 0px;"
      "  border-bottom-right-radius: 0px;"
      "  padding-bottom: 2px;"
      "}"
      "#omnibox QToolButton {"
      "  background: transparent;"
      "  border: none;"
      "  border-radius: 4px;"
      "  min-width: 16px;"
      "  max-width: 24px;"
      "  min-height: 16px;"
      "  max-height: 24px;"
      "  padding: 0px;"
      "  margin: 0px;"
      "}"
      "#omnibox QToolButton:hover {"
      "  background-color: rgba(255, 255, 255, 0.10);"
      "}"
      "#loadProgressBar {"
      "  border: none;"
      "  background: transparent;"
      "  height: 2px;"
      "}"
      "#loadProgressBar::chunk {"
      "  background-color: #8ab4f8;"
      "}"
  )));
  const bool isLight = dalinira::layout::applicationUsesLightTheme();
  const auto themePalette = dalinira::theme::resolveActiveTheme(isLight);
  if (isLight) {
    setStyleSheet(styleSheet() + tokens(QStringLiteral(
        "QMainWindow, #centralRoot, #topBarOverlay, #topBarOverlayContent, #topBar, #tabStrip { background-color:#eef2f7; }"
        "#windowControlsStrip { background-color:#f3f6fa; }"
        "#navBar, #bookmark-bar { background-color:#ffffff; color:#202a36; }"
        "#bookmark-bar { border-bottom:1px solid #d3dbe5; }"
        "#bookmark-bar[floatingCard=\"true\"] { border:1px solid #c7d1dc; border-radius:10px; }"
        "#bookmark-bar QToolButton,"
        "#navBar > QToolButton, #topBar > QToolButton[compactToolbarButton=\"true\"], #extensionsToolbar > QToolButton, #tabSearchBtn { color:#263442; }"
        "#tabSearchBtn { background-color:#ffffff; }"
        "#navBar > QToolButton:hover, #topBar > QToolButton[compactToolbarButton=\"true\"]:hover, #extensionsToolbar > QToolButton:hover,"
        "#tabSearchBtn:hover, #bookmark-bar QToolButton:hover { background-color:rgba(25,70,110,.10); color:#101820; }"
        "#navBar > QToolButton:pressed, #topBar > QToolButton[compactToolbarButton=\"true\"]:pressed, #extensionsToolbar > QToolButton:pressed, #tabSearchBtn:pressed { background-color:rgba(25,70,110,.16); }"
        "#navBar > QToolButton:checked, #topBar > QToolButton[compactToolbarButton=\"true\"]:checked, #extensionsToolbar > QToolButton:checked, #tabSearchBtn:checked { background-color:rgba(24,115,209,.16); }"
        "#omnibox { background:#f3f6fa; color:#17212b; border-color:#c1ccd8; selection-color:white; }"
        "#omnibox[compactTopBar=\"true\"] { background:#ffffff; border-color:#c1ccd8; }"
        "#omnibox:focus { background:#ffffff; border-color:#1873d1; }"
        "#omnibox QToolButton:hover { background-color:rgba(25,70,110,.12); }"
        "#pageStack { background:#ffffff; }")));
  }
  if (!themePalette.isDefault) {
    const QColor hoverFill = isLight
                                 ? QColor(themePalette.accent.red(), themePalette.accent.green(), themePalette.accent.blue(), 26)
                                 : QColor(themePalette.accent.red(), themePalette.accent.green(), themePalette.accent.blue(), 42);
    const QColor outline = QColor(themePalette.accent.red(), themePalette.accent.green(), themePalette.accent.blue(), isLight ? 115 : 135);
    dalinira::desktop_tabs::setThemeTabColors(
        themePalette.activeTabBg, outline, hoverFill, themePalette.text, themePalette.mutedText);
    const QString accentRgbaHover = QStringLiteral("rgba(%1,%2,%3,%4)")
                                        .arg(themePalette.accent.red())
                                        .arg(themePalette.accent.green())
                                        .arg(themePalette.accent.blue())
                                        .arg(isLight ? QStringLiteral("0.14") : QStringLiteral("0.22"));
    const QString accentRgbaChecked = QStringLiteral("rgba(%1,%2,%3,%4)")
                                          .arg(themePalette.accent.red())
                                          .arg(themePalette.accent.green())
                                          .arg(themePalette.accent.blue())
                                          .arg(isLight ? QStringLiteral("0.20") : QStringLiteral("0.30"));
    const auto firefox = dalinira::theme::activeFirefoxTheme();
    if (firefox && themeBackdrop_) {
      // The backdrop paints the header: frame color, the theme's images,
      // then the toolbar color (Firefox's own when the theme has none, a
      // little translucent so the images show).
      QColor toolbar = firefox->color("toolbar");
      if (!toolbar.isValid()) {
        toolbar = themePalette.toolbarBg;
        toolbar.setAlpha(140);
      }
      themeBackdrop_->setColors(true, themePalette.windowBg, toolbar);
      if (topBarBackdrop_) topBarBackdrop_->setColors(true, themePalette.windowBg, toolbar);
    } else if (themeBackdrop_) {
      themeBackdrop_->setColors(false, {}, {});
      if (topBarBackdrop_) topBarBackdrop_->setColors(false, {}, {});
    }
    setStyleSheet(styleSheet() + QStringLiteral(
        "QMainWindow, #centralRoot, #topBarOverlay, #topBarOverlayContent, #topBar, #tabStrip { background-color:%1; }"
        "#windowControlsStrip { background-color:%1; }"
        "#navBar, #bookmark-bar { background-color:%2; color:%5; }"
        "#bookmark-bar { border-bottom:1px solid %4; }"
        "#bookmark-bar QToolButton, #navBar > QToolButton, #topBar > QToolButton[compactToolbarButton=\"true\"], #extensionsToolbar > QToolButton, #tabSearchBtn { color:%5; }"
        "#tabSearchBtn { background-color:%2; }"
        "#navBar > QToolButton:hover, #topBar > QToolButton[compactToolbarButton=\"true\"]:hover, #extensionsToolbar > QToolButton:hover, #tabSearchBtn:hover, #bookmark-bar QToolButton:hover { background-color:%8; color:%5; }"
        "#navBar > QToolButton:checked, #topBar > QToolButton[compactToolbarButton=\"true\"]:checked, #extensionsToolbar > QToolButton:checked, #tabSearchBtn:checked { background-color:%9; }"
        "#omnibox { background-color:%3; color:%5; border-color:%4; selection-background-color:%6; }"
        "#omnibox:focus { background-color:%7; border-color:%6; }"
        "#loadProgressBar::chunk { background-color:%6; }")
        .arg(themePalette.windowBg.name(QColor::HexRgb),
             themePalette.toolbarBg.name(QColor::HexRgb),
             themePalette.omniboxBg.name(QColor::HexRgb),
             themePalette.omniboxBorder.name(QColor::HexRgb),
             themePalette.text.name(QColor::HexRgb),
             themePalette.accent.name(QColor::HexRgb),
             themePalette.omniboxFocusBg.name(QColor::HexRgb),
             accentRgbaHover,
             accentRgbaChecked));
    if (firefox && themeBackdrop_) {
      // Transparent header: the backdrop (behind them) shows through. A
      // floating bookmarks bar is a card of its own and stays opaque.
      setStyleSheet(styleSheet() + QStringLiteral(
          // (#windowControlsStrip floats over the page as a native window:
          // it keeps its opaque colour, as the floating bookmarks bar does.)
          "#centralRoot, #topBar, #tabStrip, #navBar, #bookmark-bar"
          " { background-color:transparent; }"
          "#bookmark-bar { border-bottom:none; }"
          "#bookmark-bar[floatingCard=\"true\"] { background-color:%1; border:1px solid %2; }")
          .arg(themePalette.toolbarBg.name(QColor::HexRgb), themePalette.border.name(QColor::HexRgb)));
    }
  } else {
    dalinira::desktop_tabs::clearThemeTabColors();
    if (themeBackdrop_) themeBackdrop_->setColors(false, {}, {});
    if (topBarBackdrop_) topBarBackdrop_->setColors(false, {}, {});
  }
  if (tabStrip_) tabStrip_->update();
  if (translateAction_) translateAction_->setIcon(BrowserIcons::icon(BrowserIcon::Language));
  if (sidePanel_) sidePanel_->refreshAppearance();
  if (iconStrip_) iconStrip_->refreshAppearance();
  if (findBar_) findBar_->refreshAppearance();
  if (tabSearchPopup_) tabSearchPopup_->refreshAppearance();
  if (tabGroupPopup_) tabGroupPopup_->refreshAppearance();
  if (tabGroupLauncherPopup_) tabGroupLauncherPopup_->refreshAppearance();
  if (hoverCard_) hoverCard_->refreshAppearance();
  if (siteControlsBubble_) siteControlsBubble_->refreshAppearance();
  if (permissionBubble_) permissionBubble_->refreshAppearance();
  if (mediaPermissionBubble_) mediaPermissionBubble_->refreshAppearance();
  if (bookmarksLibrary_) bookmarksLibrary_->refreshAppearance();
  // Panel colours and the extension buttons' letter icons follow the theme.
  if (extensionsToolbar_) extensionsToolbar_->retranslate();
  updateInstallAppAction();
  refreshWebAppPopupTheme();
}

void BrowserWindow::setupTabStripSignals() {
  connect(tabStrip_, &dalinira::desktop_tabs::TabStripWidget::newTabRequested, this, [this] {
    openConfiguredNewTab();
  });
  connect(tabStrip_, &dalinira::desktop_tabs::TabStripWidget::newTabContextMenuRequested,
          this, &BrowserWindow::showNewTabButtonContextMenu);

  connect(tabStrip_, &dalinira::desktop_tabs::TabStripWidget::tabCloseRequested, this, [this](int index) {
    closeTab(index);
  });

  connect(tabStrip_, &dalinira::desktop_tabs::TabStripWidget::currentChanged, this, [this](int index) {
    // A picker belongs to the tab it was opened on.
    switchTab(index);
  });

  connect(tabStrip_, &dalinira::desktop_tabs::TabStripWidget::tabMoved, this, [this](int from, int to) {
    moveTab(from, to);
  });

  connect(tabStrip_, &dalinira::desktop_tabs::TabStripWidget::tabHovered, this,
          &BrowserWindow::onTabHovered);

  connect(tabStrip_, &dalinira::desktop_tabs::TabStripWidget::tabHoverLeave, this,
          &BrowserWindow::onTabHoverLeave);

  connect(tabStrip_, &dalinira::desktop_tabs::TabStripWidget::dragInitiated, this,
          [this](int index, const QPoint &screenPosition, const QPoint &pressOffsetInTab, const QSize &) {
    if (hoverCard_) hoverCard_->hideCard();
    if (index < 0 || index >= tabs_.size()) return;
    const QPoint offsetInWindow = mapFromGlobal(screenPosition);
    dalinira::desktop_tabs::TabDragController::instance().handleMousePress(
        this, tabStrip_, index, screenPosition, pressOffsetInTab, offsetInWindow);
  });

  connect(tabStrip_, &dalinira::desktop_tabs::TabStripWidget::tabContextMenuRequested,
          this, &BrowserWindow::onTabContextMenuRequested);

  connect(&LanguageManager::instance(), &LanguageManager::languageChanged,
          this, &BrowserWindow::retranslateUi);
  retranslateUi();
}

namespace {
// Regenerates a New Tab in the current UI language.
void reloadNewTabDocument(dalinira::engine::EngineView *engineView) {
  if (engineView) engineView->reload();
}
}  // namespace

void BrowserWindow::retranslateUi() {
  updateWebAppTitleBar();
  // The application language is the authoritative target for both rendering
  // engines. A separate engine/profile preference must not make the two
  // browser modes offer different target languages.
  if (services_.profileService && services_.profileService->translateService()) {
    services_.profileService->translateService()->setDefaultTargetLanguage(
        LanguageManager::instance().activeLanguageCode());
  }
  for (auto &tab : tabs_) {
    if (isNewTabUrl(tab.url)) {
      tab.title = isIncognito()
          ? I18n::text(QStringLiteral("tab.new_private"))
          : I18n::text(QStringLiteral("tab.new"));
      const int index = findIndexByTabId(tab.id);
      if (index >= 0 && tabStrip_) tabStrip_->setTabTitle(index, tab.title);
      // The document is generated per request in the active language. A
      // background tab may be frozen by tab sleep, which drops a reload, and a
      // sleeping tab must not be woken just to relocalize it: reload the
      // visible New Tab now and the others when they are activated.
      if (index >= 0 && tabStrip_ && index == tabStrip_->currentIndex()) {
        reloadNewTabDocument(tab.engineView);
      } else {
        tab.pendingLanguageReload = true;
      }
    }
    if (!tab.translator) continue;
    tab.translator->reset();
    const QString scheme = tab.url.scheme().toLower();
    if (scheme == QLatin1String("http") || scheme == QLatin1String("https"))
      tab.translator->detectLanguage();
  }
  // Back, forward, reload and tab search tooltips name their current shortcut.
  refreshShortcutHints();
  if (zoomButton_) {
    zoomButton_->setToolTip(I18n::text(QStringLiteral("toolbar.zoom")));
    if (tileButton_) tileButton_->setToolTip(I18n::text(QStringLiteral("toolbar.tile")));
  }
  if (translateAction_) {
    translateAction_->setToolTip(I18n::text(QStringLiteral("toolbar.translate_page")));
  }
  updateInstallAppAction();
  if (passwordsBtn_) {
    passwordsBtn_->setToolTip(QStringLiteral("Lang Password"));
  }
  if (extensionsToolbar_) {
    extensionsToolbar_->retranslate();
    updateExtensionAction();
  }
  if (mainMenuBtn_) {
    mainMenuBtn_->setToolTip(I18n::text(QStringLiteral("toolbar.main_menu")));
  }
  if (omnibox_) {
    // Keep Omnibox / address bar / URL input strictly LeftToRight even in RTL languages
    omnibox_->setLayoutDirection(Qt::LeftToRight);
    omnibox_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  }
  // Internal pages (Settings, Downloads, Pulse settings, ...) carry catalog
  // titles; web page titles are left alone.
  for (int index = 0; index < tabs_.size(); ++index) {
    BrowserTabInfo &tab = tabs_[index];
    if (tab.isTor && I18n::isTranslationOf(QStringLiteral("tor.tab_title"), tab.title)) {
      const QString title = I18n::text(QStringLiteral("tor.tab_title"));
      if (title != tab.title) {
        tab.title = title;
        if (tabStrip_) tabStrip_->setTabTitle(index, title);
        if (tabStrip_ && index == tabStrip_->currentIndex()) {
          setWindowTitle(windowTitleForPage(title));
        }
      }
      continue;
    }
    if (!tab.isInternal) continue;
    const QString title = I18n::retranslated(tab.title);
    if (title == tab.title) continue;
    tab.title = title;
    if (tabStrip_) tabStrip_->setTabTitle(index, title);
  }
  // Bookmark-bar tooltips are composed ("%1 (folder)"); rebuild the bar.
  renderBookmarks();
  updateBookmarkButtonState();
  updateExtensionAction();
  updateOmniboxLeadingIcon();
  updateSidePanelTabs();
}

// The browser's JavaScript setting and the site's "block scripts" policy, for
// a web page's own scripts (Gecko: the host's privacy policy).
bool BrowserWindow::pageScriptsAllowed(const QUrl &url) const {
  if (!services_.profileService) return true;
  if (!services_.profileService->isJavascriptEnabled()) return false;
  SiteProtectionService *blocker = services_.profileService->siteProtection();
  return !blocker || blocker->allowsPageScripts(url);
}

QUrl BrowserWindow::httpsUpgradeResult(const QList<QUrl> &urls, bool ok) {
  auto *blocker = services_.profileService ? services_.profileService->siteProtection() : nullptr;
  if (!blocker) return {};
  for (const QUrl &url : urls) {
    if (ok) {
      blocker->noteHttpsLoadSucceeded(url);
      continue;
    }
    const QUrl fallback = blocker->httpsUpgradeFallback(url);
    if (fallback.isValid()) return fallback;
  }
  return {};
}

int BrowserWindow::openConfiguredNewTab(int insertIndex, bool activate) {
  if (isActiveTabTor()) return addTorTab(QUrl(), {}, activate);
  return addNewTab(dalinira::startup::resolveNewTabUrl(QSettings(), isIncognito()), insertIndex,
                   false, QString{}, activate);
}

bool BrowserWindow::canOpenInNewTile(const dalinira::engine::EngineView *source) const {
  if (!tiles_ || !tiles_->isAvailable()) return false;
  const int current = tabStrip_ ? tabStrip_->currentIndex() : -1;
  const int index = source ? indexOfEngineView(source) : current;
  if (index < 0 || index >= tabs_.size() || tabs_[index].isInternal || tabs_[index].isTor) return false;
  // The new tile joins the source's group (the shown one for the current
  // tab) or pairs with the source tab.
  const auto group = index == current ? tiles_->shownGroup() : tiles_->groupOf(tabs_[index].id);
  if (!group) return true;
  const auto *tileGroup = tiles_->group(*group);
  return tileGroup && tileGroup->tabIds.size() < dalinira::tiling::kMaxTiles;
}

bool BrowserWindow::openUrlInNewTile(const QUrl &url, int containerId) {
  if (!canOpenInNewTile()) return false;
  // Created in the background: openInTile tiles it with the current tab and
  // then activates it.
  const int created = addNewTab(url, -1, false, {}, false, containerId);
  if (created < 0 || created >= tabs_.size()) return false;
  return tiles_->openInTile(tabs_[created].id);
}

bool BrowserWindow::openNewTiledTab() {
  return openUrlInNewTile(dalinira::startup::resolveNewTabUrl(QSettings(), isIncognito()));
}

namespace {
dalinira::engine::ContainerRegistry *geckoContainerRegistryForWorkspaces();
}  // namespace

int BrowserWindow::addNewTab(const QUrl &url, int insertIndex, bool initiallyPinned,
                             const QString &initialTitle, bool activate, int containerId) {
  if (containerId == kWorkspaceDefaultContainer) containerId = workspaceDefaultContainer();
  return addPageTab(url, insertIndex, initiallyPinned, initialTitle, activate, nullptr, containerId);
}

dalinira::core::WorkspaceRegistry *BrowserWindow::workspaceRegistry() const {
  return services_.profileService ? services_.profileService->workspaces() : nullptr;
}

bool BrowserWindow::workspacesActive() const {
  const auto *registry = workspaceRegistry();
  return registry && registry->enabled() && !isIncognito() && !webApp_;
}

QUuid BrowserWindow::activeWorkspace() const {
  return workspacesActive() ? workspaceRegistry()->resolve(activeWorkspace_) : QUuid();
}

QUuid BrowserWindow::tabWorkspace(int index) const {
  if (!workspacesActive() || index < 0 || index >= tabs_.size()) return {};
  return workspaceRegistry()->resolve(tabs_[index].workspaceId);
}

bool BrowserWindow::tabVisibleInWorkspace(int index) const {
  return !workspacesActive() || tabWorkspace(index) == activeWorkspace();
}

int BrowserWindow::workspaceDefaultContainer() const { return workspaceDefaultContainer(activeWorkspace()); }

int BrowserWindow::workspaceDefaultContainer(const QUuid &workspaceId) const {
  if (!workspacesActive()) return 0;
  const auto workspace = workspaceRegistry()->find(workspaceRegistry()->resolve(workspaceId));
  const int id = workspace ? workspace->defaultContainer : 0;
  // A container deleted since counts as none; before the host sent its list
  // (startup), the stored id is trusted.
  const auto *containers = id > 0 ? geckoContainerRegistryForWorkspaces() : nullptr;
  if (id <= 0 || !containers || !containers->loaded()) return std::max(id, 0);
  return containers->find(id) ? id : 0;
}

int BrowserWindow::nextVisibleTab(int from, int step) const {
  const int count = tabs_.size();
  if (count == 0) return -1;
  if (from < 0 || from >= count) from = step > 0 ? count - 1 : 0;
  for (int n = 1; n <= count; ++n) {
    const int i = ((from + n * step) % count + count) % count;
    if (tabVisibleInWorkspace(i)) return i;
  }
  return -1;
}

void BrowserWindow::applyWorkspaceVisibility() {
  if (tabStrip_)
    for (int i = 0; i < tabs_.size(); ++i) tabStrip_->setTabHidden(i, !tabVisibleInWorkspace(i));
  updateSidePanelTabs();
  refreshWorkspaceUi();
}

bool BrowserWindow::moveTabToWorkspace(uint64_t tabId, const QUuid &target, bool reopenInTargetContainer) {
  const int index = findIndexByTabId(tabId);
  auto *registry = workspaceRegistry();
  if (index < 0 || !workspacesActive() || !registry->find(target) || tabWorkspace(index) == target) return false;
  if (reopenInTargetContainer) {
    // Spec rule 1: the same page anew in the target's container; this tab stays.
    const int opened = addNewTab(tabReopenUrl(index), -1, false, QString{}, false, workspaceDefaultContainer(target));
    if (opened < 0 || opened >= tabs_.size()) return false;
    tabs_[opened].workspaceId = target;
    applyWorkspaceVisibility();
    return true;
  }
  removeTabFromGroup(tabId);  // a folder keeps one workspace
  const int moved = findIndexByTabId(tabId);
  if (moved < 0) return false;
  const QUuid source = tabWorkspace(moved);
  const bool siteThere = targetShowsSavedSite(moved, target);
  // Re-tag first: changing the site's list refreshes the grid, which must
  // find the owner already in the target.
  tabs_[moved].workspaceId = target;
  carrySavedSite(moved, source, target, siteThere);
  lastActiveTabByWorkspace_.insert(target, tabId);
  applyWorkspaceVisibility();
  replaceHiddenCurrentTab();
  return true;
}

bool BrowserWindow::targetShowsSavedSite(int index, const QUuid &target) const {
  if (index < 0 || index >= tabs_.size() || tabs_[index].quickAccessUrl.isEmpty() || !services_.profileService)
    return false;
  for (const auto &item : services_.profileService->quickAccessItems(currentEngineScope()))
    if (item.url == tabs_[index].quickAccessUrl) return savedSiteShownIn(item, target);
  return false;
}

void BrowserWindow::carrySavedSite(int index, const QUuid &source, const QUuid &target, bool targetShowsSite) {
  if (index < 0 || index >= tabs_.size() || tabs_[index].quickAccessUrl.isEmpty() || !services_.profileService) return;
  if (targetShowsSite) {
    // The target has its own owner for the site: this tab arrives as an
    // ordinary one and the source keeps the site.
    tabs_[index].quickAccessUrl = QUrl{};
    return;
  }
  // The site swaps the source workspace for the target in its list.
  const QUrl site = tabs_[index].quickAccessUrl;
  services_.profileService->setQuickAccessShownIn(site, target, true, currentEngineScope());
  services_.profileService->setQuickAccessShownIn(site, source, false, currentEngineScope());
}

bool BrowserWindow::moveGroupToWorkspace(const QUuid &groupId, const QUuid &target, bool reopenInTargetContainer) {
  auto *registry = workspaceRegistry();
  if (!groupModel_ || !workspacesActive() || !registry->find(target)) return false;
  const auto group = groupModel_->group(groupId);
  if (!group) return false;
  QList<uint64_t> members;
  for (const auto &tab : tabs_)
    if (tab.groupId == groupId) members.append(tab.id);
  if (members.isEmpty() || groupWorkspace(groupId) == target) return false;
  if (reopenInTargetContainer) {
    // Spec rule 8: the same pages anew in the target's container, in a new
    // folder with the same name and color; the original folder stays.
    const int container = workspaceDefaultContainer(target);
    const QUuid copy = groupModel_->createGroup(group->name, group->color);
    for (const uint64_t id : members) {
      const int index = findIndexByTabId(id);
      if (index < 0) continue;
      const int opened = addNewTab(tabReopenUrl(index), -1, false, QString{}, false, container);
      if (opened < 0 || opened >= tabs_.size()) continue;
      tabs_[opened].workspaceId = target;
      assignTabToGroup(tabs_[opened].id, copy);
    }
    applyWorkspaceVisibility();
    return true;
  }
  // Every tab moves as it is; the folder (name, color, order) goes along.
  for (const uint64_t id : members) {
    const int index = findIndexByTabId(id);
    if (index < 0) continue;
    const QUuid source = tabWorkspace(index);
    const bool siteThere = targetShowsSavedSite(index, target);
    tabs_[index].workspaceId = target;
    carrySavedSite(index, source, target, siteThere);
  }
  lastActiveTabByWorkspace_.insert(target, members.last());
  applyWorkspaceVisibility();
  replaceHiddenCurrentTab();
  return true;
}

bool BrowserWindow::containerDeleted(int containerId) const {
  // Known only once the engine has sent its list.
  const auto *containers = containerId > 0 ? geckoContainerRegistryForWorkspaces() : nullptr;
  return containers && containers->loaded() && !containers->find(containerId);
}

QString BrowserWindow::containerDisplayName(int containerId) const {
  if (containerId <= 0) return I18n::text(QStringLiteral("containers.none"));
  const auto *containers = geckoContainerRegistryForWorkspaces();
  const auto container = containers ? containers->find(containerId) : std::nullopt;
  if (container) return container->name;
  // Missing from a loaded list = deleted (counts as none); before the list
  // is in, the stored id is kept and shown by number.
  if (containers && containers->loaded()) return I18n::text(QStringLiteral("containers.none"));
  return I18n::text(QStringLiteral("containers.unknown")).arg(containerId);
}

void BrowserWindow::moveGroupToWorkspaceInteractively(const QUuid &groupId, const QUuid &target) {
  auto *registry = workspaceRegistry();
  const auto workspace = registry ? registry->find(target) : std::nullopt;
  if (!workspace || !groupModel_ || !groupModel_->hasGroup(groupId)) return;
  const int to = workspaceDefaultContainer(target);
  bool otherContainer = false;
  for (int i = 0; i < tabs_.size(); ++i)
    if (tabs_[i].groupId == groupId && tabContainerId(i) != to) otherContainer = true;
  if (!otherContainer) {
    moveGroupToWorkspace(groupId, target, false);
    return;
  }
  const QString toName = containerDisplayName(to);
  QMessageBox box(QMessageBox::Question, I18n::text(QStringLiteral("workspaces.move_title")),
                  I18n::text(QStringLiteral("workspaces.move_group_question")).arg(workspace->name, toName),
                  QMessageBox::NoButton, this);
  box.setObjectName(QStringLiteral("workspaceMoveContainerConfirm"));
  box.setTextFormat(Qt::PlainText);
  QAbstractButton *keep = box.addButton(I18n::text(QStringLiteral("workspaces.move_keep")), QMessageBox::AcceptRole);
  keep->setObjectName(QStringLiteral("workspaceMoveKeepButton"));
  QAbstractButton *reopen =
      box.addButton(I18n::text(QStringLiteral("workspaces.move_reopen")).arg(toName), QMessageBox::ActionRole);
  reopen->setObjectName(QStringLiteral("workspaceMoveReopenButton"));
  box.setDefaultButton(box.addButton(QMessageBox::Cancel));
  box.exec();
  if (box.clickedButton() == keep) moveGroupToWorkspace(groupId, target, false);
  else if (box.clickedButton() == reopen) moveGroupToWorkspace(groupId, target, true);
}

void BrowserWindow::showGroupMoveToWorkspaceMenu(const QUuid &groupId, const QPoint &globalPos) {
  auto *registry = workspaceRegistry();
  if (!workspacesActive() || !groupModel_ || !groupModel_->hasGroup(groupId)) return;
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("groupMoveToWorkspaceMenu"));
  const QUuid current = groupWorkspace(groupId);
  for (const auto &workspace : registry->workspaces()) {
    if (workspace.id == current) continue;
    QAction *move = menu.addAction(dalinira::core::WorkspaceRegistry::displayIcon(workspace) + QStringLiteral("  ") +
                                   workspace.name);
    move->setData(workspace.id);
  }
  if (menu.isEmpty()) return;
  QAction *chosen = menu.exec(globalPos.isNull() ? QCursor::pos() : globalPos);
  if (chosen) moveGroupToWorkspaceInteractively(groupId, chosen->data().toUuid());
}

void BrowserWindow::moveTabToWorkspaceInteractively(uint64_t tabId, const QUuid &target) {
  const int index = findIndexByTabId(tabId);
  auto *registry = workspaceRegistry();
  const auto workspace = registry ? registry->find(target) : std::nullopt;
  if (index < 0 || !workspace) return;
  const int from = tabContainerId(index);
  const int to = workspaceDefaultContainer(target);
  if (from == to) {
    moveTabToWorkspace(tabId, target, false);
    return;
  }
  const auto containerName = [this](int id) { return containerDisplayName(id); };
  QMessageBox box(QMessageBox::Question, I18n::text(QStringLiteral("workspaces.move_title")),
                  I18n::text(QStringLiteral("workspaces.move_question"))
                      .arg(containerName(from), workspace->name, containerName(to)),
                  QMessageBox::NoButton, this);
  box.setObjectName(QStringLiteral("workspaceMoveContainerConfirm"));
  box.setTextFormat(Qt::PlainText);
  QAbstractButton *keep = box.addButton(I18n::text(QStringLiteral("workspaces.move_keep")), QMessageBox::AcceptRole);
  keep->setObjectName(QStringLiteral("workspaceMoveKeepButton"));
  QAbstractButton *reopen =
      box.addButton(I18n::text(QStringLiteral("workspaces.move_reopen")).arg(containerName(to)), QMessageBox::ActionRole);
  reopen->setObjectName(QStringLiteral("workspaceMoveReopenButton"));
  box.setDefaultButton(box.addButton(QMessageBox::Cancel));
  box.exec();
  if (box.clickedButton() == keep) moveTabToWorkspace(tabId, target, false);
  else if (box.clickedButton() == reopen) moveTabToWorkspace(tabId, target, true);
}

void BrowserWindow::replaceHiddenCurrentTab() {
  const int current = tabStrip_ ? tabStrip_->currentIndex() : -1;
  if (current < 0 || tabVisibleInWorkspace(current)) return;
  // The current tab went to another workspace: the next shown one here, else
  // a New Tab (selecting the hidden tab would switch workspaces).
  const int next = nextVisibleTab(current, 1);
  if (next >= 0) switchTab(next);
  else openConfiguredNewTab();
}

QUuid BrowserWindow::groupWorkspace(const QUuid &groupId) const {
  const auto *registry = workspaceRegistry();
  if (!registry || groupId.isNull()) return {};
  for (const auto &tab : tabs_)
    if (tab.groupId == groupId) return registry->resolve(tab.workspaceId);
  return {};
}

void BrowserWindow::updateWorkspaceSwipe() {
  if (!workspaceSwipe_) return;
  const auto *registry = workspaceRegistry();
  workspaceSwipe_->setActive(workspacesActive() && registry->swipeSwitch() && registry->workspaces().size() > 1);
}

void BrowserWindow::refreshWorkspaceUi() {
  const bool active = workspacesActive();
  const auto *registry = workspaceRegistry();
  const QUuid current = activeWorkspace();
  updateWorkspaceShortcuts();
  updateWorkspaceSwipe();
  if (sidePanel_) {
    QList<dalinira::layout::SidePanelWorkspaceInfo> row;
    if (active)
      for (const auto &workspace : registry->workspaces())
        row.append({workspace.id, dalinira::core::WorkspaceRegistry::displayIcon(workspace), workspace.name,
                    dalinira::engine::ContainerRegistry::colorCode(workspace.color), workspace.id == current});
    sidePanel_->setWorkspaces(row);
  }
  if (!workspaceButton_) return;
  const bool classic = currentLayoutMode() == dalinira::layout::BrowserLayoutMode::Classic;
  workspaceButton_->setVisible(active && classic);
  if (!active) return;
  QMenu *menu = workspaceButton_->menu();
  menu->clear();
  for (const auto &workspace : registry->workspaces()) {
    QAction *action = menu->addAction(
        dalinira::core::WorkspaceRegistry::displayIcon(workspace) + QLatin1Char(' ') + workspace.name);
    action->setCheckable(true);
    action->setChecked(workspace.id == current);
    action->setData(workspace.id);
    const QUuid id = workspace.id;
    connect(action, &QAction::triggered, this, [this, id] { switchWorkspace(id); });
  }
  menu->addSeparator();
  connect(menu->addAction(I18n::text(QStringLiteral("workspaces.new"))), &QAction::triggered, this,
          [this] { createWorkspaceInteractively(); });
  if (const auto workspace = registry->find(current))
    workspaceButton_->setText(dalinira::core::WorkspaceRegistry::displayIcon(*workspace) + QLatin1Char(' ') +
                              workspace->name);
}

void BrowserWindow::handleWorkspaceRemoved(const QUuid &id, const QUuid &fallback) {
  // Its tabs move to the fallback workspace; none closes.
  for (auto &tab : tabs_)
    if (tab.workspaceId == id) tab.workspaceId = fallback;
  if (lastActiveTabByWorkspace_.contains(id)) lastActiveTabByWorkspace_.remove(id);
  // Its New Tab shortcuts: a list it alone held goes to the fallback (the
  // first workspace). Every window runs this; the second finds nothing.
  dalinira::newtab::shortcuts::dropStoredWorkspace(id, fallback);
  syncNewTabViews();
  if (activeWorkspace_ == id) {
    activeWorkspace_ = fallback;
    applyWorkspaceVisibility();
    const int current = tabStrip_ ? tabStrip_->currentIndex() : -1;
    if (current >= 0 && tabVisibleInWorkspace(current)) switchTab(current);
    else if (const int shown = nextVisibleTab(-1, 1); shown >= 0) switchTab(shown);
    return;
  }
  applyWorkspaceVisibility();
}

void BrowserWindow::createWorkspaceInteractively() {
  auto *registry = workspaceRegistry();
  if (!registry || !workspacesActive()) return;
  if (const auto created = dalinira::settings_ui::addWorkspaceInteractively(this, registry, geckoContainerRegistryForWorkspaces()))
    switchWorkspace(created->id);
}

void BrowserWindow::showWorkspaceMenu(const QUuid &id, const QPoint &globalPos) {
  auto *registry = workspaceRegistry();
  if (!registry || !workspacesActive()) return;
  const auto workspace = registry->find(id);
  if (!workspace) return;
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("workspaceMenu"));
  QAction *rename = menu.addAction(I18n::text(QStringLiteral("workspaces.rename")));
  rename->setObjectName(QStringLiteral("workspaceRenameAction"));
  connect(rename, &QAction::triggered, this, [this, id] {
    dalinira::settings_ui::editWorkspaceInteractively(this, workspaceRegistry(), id, geckoContainerRegistryForWorkspaces());
  });
  // The default container for new tabs in this workspace.
  QMenu *containers = menu.addMenu(I18n::text(QStringLiteral("workspaces.default_container")));
  containers->setObjectName(QStringLiteral("workspaceContainerMenu"));
  QList<std::pair<int, QString>> choices{{0, I18n::text(QStringLiteral("containers.none"))}};
  if (const auto *containerRegistry = geckoContainerRegistryForWorkspaces())
    for (const auto &container : containerRegistry->containers()) choices.append({container.id, container.name});
  // A stored container the engine has not listed (yet) stays chosen, by number.
  const auto *listed = geckoContainerRegistryForWorkspaces();
  if ((!listed || !listed->loaded()) &&
      std::none_of(choices.begin(), choices.end(), [&](const auto &c) { return c.first == workspace->defaultContainer; }))
    choices.append({workspace->defaultContainer, containerDisplayName(workspace->defaultContainer)});
  for (const auto &[containerId, name] : choices) {
    QAction *choice = containers->addAction(name);
    choice->setCheckable(true);
    choice->setChecked(workspace->defaultContainer == containerId);
    choice->setData(containerId);
    connect(choice, &QAction::triggered, this, [this, id, containerId = containerId] {
      auto *registry = workspaceRegistry();
      auto changed = registry ? registry->find(id) : std::nullopt;
      if (!changed) return;
      changed->defaultContainer = containerId;
      registry->update(*changed);
    });
  }
  menu.addSeparator();
  QAction *remove = menu.addAction(I18n::text(QStringLiteral("workspaces.delete")));
  remove->setObjectName(QStringLiteral("workspaceDeleteAction"));
  remove->setEnabled(registry->workspaces().size() > 1);
  connect(remove, &QAction::triggered, this, [this, id] {
    int count = 0;
    for (QWidget *widget : QApplication::topLevelWidgets())
      if (auto *window = qobject_cast<BrowserWindow *>(widget))
        for (int i = 0; i < window->tabCount(); ++i)
          if (window->tabWorkspace(i) == id) ++count;
    dalinira::settings_ui::deleteWorkspaceInteractively(this, workspaceRegistry(), id, count,
                                                        QStringLiteral("workspaceDeleteConfirm"));
  });
  QAction *edit = menu.addAction(I18n::text(QStringLiteral("workspaces.edit_in_settings")));
  edit->setObjectName(QStringLiteral("workspaceEditSettingsAction"));
  connect(edit, &QAction::triggered, this, [this] { showSettings(SettingsPage::Category::Containers); });
  menu.exec(globalPos);
}

void BrowserWindow::switchWorkspace(const QUuid &id) {
  if (!workspacesActive()) return;
  const QUuid target = workspaceRegistry()->resolve(id);
  const QUuid current = activeWorkspace();
  if (target == current) return;
  const int currentIndex = tabStrip_ ? tabStrip_->currentIndex() : -1;
  if (currentIndex >= 0 && currentIndex < tabs_.size() && tabVisibleInWorkspace(currentIndex))
    lastActiveTabByWorkspace_.insert(current, tabs_[currentIndex].id);
  activeWorkspace_ = target;
  applyWorkspaceVisibility();
  syncNewTabViews();  // the New Tab shows this workspace's shortcuts
  // Only the remembered tab loads; the others keep sleeping or waiting.
  int pick = findIndexByTabId(lastActiveTabByWorkspace_.value(target, 0));
  if (pick >= 0 && !tabVisibleInWorkspace(pick)) pick = -1;
  for (int i = 0; pick < 0 && i < tabs_.size(); ++i)
    if (tabVisibleInWorkspace(i)) pick = i;
  if (pick >= 0) switchTab(pick);
  else openConfiguredNewTab();
}

void BrowserWindow::connectWorkspaceRegistry() {
  auto *registry = workspaceRegistry();
  if (!registry) return;
  connect(registry, &dalinira::core::WorkspaceRegistry::enabledChanged, this, [this](bool on) {
    // Off: every tab is shown; assignments are kept for the next time. On: the
    // first workspace; after simple mode the workspace of the current tab, so
    // the page on screen stays.
    const bool afterSimpleMode = on && workspacesOffBySimpleMode_;
    workspacesOffBySimpleMode_ = !on && dalinira::core::SimpleMode::enabled();
    const int current = tabStrip_ ? tabStrip_->currentIndex() : -1;
    activeWorkspace_ =
        afterSimpleMode && current >= 0 && current < tabs_.size() ? tabs_[current].workspaceId : QUuid();
    lastActiveTabByWorkspace_.clear();
    applyWorkspaceVisibility();
    syncNewTabViews();
  });
  connect(registry, &dalinira::core::WorkspaceRegistry::changed, this, [this] { applyWorkspaceVisibility(); });
  connect(registry, &dalinira::core::WorkspaceRegistry::removed, this, &BrowserWindow::handleWorkspaceRemoved);
  // The panel's row and the classic button.
  if (sidePanel_) {
    using dalinira::layout::BrowserSidePanel;
    connect(sidePanel_, &BrowserSidePanel::workspaceActivated, this, &BrowserWindow::switchWorkspace);
    connect(sidePanel_, &BrowserSidePanel::workspaceContextMenuRequested, this, &BrowserWindow::showWorkspaceMenu);
    connect(sidePanel_, &BrowserSidePanel::newWorkspaceRequested, this, &BrowserWindow::createWorkspaceInteractively);
    workspaceSwipe_ = new dalinira::layout::WorkspaceSwipe(sidePanel_, [this](int step) {
      triggerBrowserAction(step > 0 ? QStringLiteral("workspaces.next") : QStringLiteral("workspaces.previous"));
    }, this);
    connect(registry, &dalinira::core::WorkspaceRegistry::swipeSwitchChanged, this, &BrowserWindow::updateWorkspaceSwipe);
  }
  if (tabStrip_ && topBar_) {
    if (auto *topLayout = qobject_cast<QHBoxLayout *>(topBar_->layout())) {
      workspaceButton_ = new QToolButton(topBar_);
      workspaceButton_->setObjectName(QStringLiteral("workspaceButton"));
      workspaceButton_->setPopupMode(QToolButton::InstantPopup);
      workspaceButton_->setToolButtonStyle(Qt::ToolButtonTextOnly);
      workspaceButton_->setMenu(new QMenu(workspaceButton_));
      workspaceButton_->setCursor(Qt::PointingHandCursor);
      workspaceButton_->hide();
      topLayout->insertWidget(topLayout->indexOf(tabStrip_), workspaceButton_, 0, Qt::AlignVCenter);
    }
  }
  refreshWorkspaceUi();
}

int BrowserWindow::tabContainerId(int index) const {
  if (index < 0 || index >= tabs_.size()) return 0;
  const BrowserTabInfo &info = tabs_[index];
  if (info.isTor || !info.engineView) return 0;
  return info.engineView->containerId();
}

namespace {
dalinira::engine::GeckoSession *geckoSessionForContainers() {
  auto *backend = qobject_cast<dalinira::engine::GeckoBackend *>(
      dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
  return backend ? backend->session() : nullptr;
}
dalinira::engine::ContainerRegistry *geckoContainerRegistry() {
  auto *session = geckoSessionForContainers();
  return session ? session->containerRegistry() : nullptr;
}
dalinira::engine::ContainerRegistry *geckoContainerRegistryForWorkspaces() { return geckoContainerRegistry(); }
}  // namespace

// Tab tiling: the window's tabs as the tile controller sees them. Only
// regular Gecko tabs tile (a Tor tab lives in another engine session).
void BrowserWindow::createTileController() {
  using dalinira::engine::GeckoEngineView;
  const auto geckoView = [this](quint64 tabId) -> GeckoEngineView * {
    const int index = findIndexByTabId(tabId);
    if (index < 0 || tabs_[index].isTor) return nullptr;
    return qobject_cast<GeckoEngineView *>(tabs_[index].engineView.data());
  };
  dalinira::tiling::TileController::Host host;
  host.session = [] { return geckoSessionForContainers(); };
  host.windowId = [this, geckoView] {
    const int index = tabStrip_ ? tabStrip_->currentIndex() : -1;
    auto *view = index >= 0 && index < tabs_.size() ? geckoView(tabs_[index].id) : nullptr;
    return view ? view->hostWindowId() : QString();
  };
  host.hostTabId = [geckoView](quint64 tabId) {
    auto *view = geckoView(tabId);
    return view ? view->hostTabId() : QString();
  };
  host.currentTab = [this]() -> quint64 {
    const int index = tabStrip_ ? tabStrip_->currentIndex() : -1;
    return index >= 0 && index < tabs_.size() ? tabs_[index].id : 0;
  };
  host.activateTab = [this](quint64 tabId) {
    const int index = findIndexByTabId(tabId);
    if (index >= 0) switchTab(index);
  };
  host.pageArea = [this]() -> QWidget * { return pageStack_; };
  host.allowed = [this] { return !isIncognito() && !isWebAppWindow(); };
  // Settings and the like (internal pages) and Tor tabs never take a tile; a
  // restored tab whose page is not loaded yet still does.
  host.tileable = [this](quint64 tabId) {
    const int index = findIndexByTabId(tabId);
    return index >= 0 && !tabs_[index].isInternal && !tabs_[index].isTor;
  };
  tiles_ = new dalinira::tiling::TileController(std::move(host), this);
  connect(tiles_, &dalinira::tiling::TileController::activeTileChanged, this, [this] { updateFindBarPosition(); });
  // Every tile of a group is in use while it is in the group, not only the
  // active one; a tab that leaves it was used until now.
  connect(tiles_, &dalinira::tiling::TileController::groupsChanged, this, [this, tiled = QSet<QUuid>()]() mutable {
    if (!services_.tabManager) return;
    const QSet<QUuid> before = std::exchange(tiled, {});
    for (const auto &group : tiles_->groups())
      for (const quint64 id : group.tabIds)
        if (const int index = findIndexByTabId(id); index >= 0) tiled.insert(tabs_[index].uuid);
    for (const QUuid &tab : before + tiled)
      if (services_.tabManager->record(tab)) services_.tabManager->usage().markUsed(tab);
  });
  connect(tiles_, &dalinira::tiling::TileController::groupsChanged, this, [this] {
    syncTilingChrome();
    // Tiling started or ended for the current tab: a lone New Tab holds the
    // panel again, a tiled one releases it. Queued: a closing tab leaves its
    // group before the window has picked its next current tab.
    QTimer::singleShot(0, this, [this] { updateSidePanelAutoHide(); });
    // New Tab pages show "Open link in split tab" only while it can tile.
    for (auto *nt : findChildren<GeckoNewTabController *>()) nt->scheduleRefresh();
  });
  connect(tiles_, &dalinira::tiling::TileController::activeTileChanged, this, [this] {
    syncTilingChrome();
    // Every tile of the shown group shows its page: a restored tile waiting
    // to load loads now.
    if (const auto shown = tiles_->shownGroup())
      if (const auto *group = tiles_->group(*shown))
        for (quint64 id : group->tabIds) loadDeferredTab(findIndexByTabId(id));
  });
}

void BrowserWindow::closeTabsInContainer(int id) {
  if (id <= 0) return;
  // Forced: no leave-page prompt, and not remembered for reopening (the
  // container and its data are going away).
  // Disposing of a Gecko widget keeps its host document, so each one is
  // closed at the host too, as discarded (no beforeunload check).
  auto *session = geckoSessionForContainers();
  for (int i = tabs_.size() - 1; i >= 0; --i) {
    if (tabContainerId(i) != id) continue;
    if (auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(tabs_[i].engineView.data()); gecko && session)
      if (auto *hostView = session->view(gecko->hostTabId()))
        hostView->close(true, hostView->documentId());
    closeTabNow(i, false, true);
  }
  // A window that held only this container's tabs stays, with a New Tab.
  if (tabs_.isEmpty()) addNewTab();
}

// Settings' delete: the container's tabs close in every window, its
// reopen-closed entries are forgotten, then the host deletes it with its
// cookies and site data. The host refuses while a tab still uses it, so a
// refusal waits for the closed tabs to leave the host and retries once.
void BrowserWindow::deleteContainerEverywhere(int id, QPointer<BrowserProfileService> profile,
                                              std::function<void(bool)> done) {
  for (QWidget *widget : QApplication::topLevelWidgets())
    if (auto *window = qobject_cast<BrowserWindow *>(widget)) window->closeTabsInContainer(id);
  if (profile) profile->forgetClosedTabsInContainer(id);
  auto *session = geckoSessionForContainers();
  auto *request = session ? session->removeContainer(id) : nullptr;
  if (!request) {
    if (done) done(false);
    return;
  }
  const QPointer<dalinira::engine::GeckoSession> guarded(session);
  QObject::connect(request, &dalinira::engine::GeckoRequest::finished, request,
                   [guarded, id, done](const QString &status, const QJsonObject &reply) {
    if (status == QLatin1String("completed")) {
      if (done) done(true);
      return;
    }
    if (reply.value(QStringLiteral("code")).toString() != QLatin1String("container-in-use") || !guarded) {
      if (done) done(false);
      return;
    }
    QTimer::singleShot(750, guarded, [guarded, id, done] {
      auto *retry = guarded ? guarded->removeContainer(id) : nullptr;
      if (!retry) {
        if (done) done(false);
        return;
      }
      QObject::connect(retry, &dalinira::engine::GeckoRequest::finished, retry,
                       [done](const QString &again, const QJsonObject &) {
        if (done) done(again == QLatin1String("completed"));
      });
    });
  });
}

std::optional<dalinira::engine::ContainerInfo> BrowserWindow::tabContainer(int index) const {
  const int id = tabContainerId(index);
  const auto *registry = id > 0 ? geckoContainerRegistry() : nullptr;
  return registry ? registry->find(id) : std::nullopt;
}

void BrowserWindow::applyContainerMark(int index) {
  if (!tabStrip_ || index < 0 || index >= tabs_.size()) return;
  const auto container = tabContainer(index);
  tabStrip_->setTabContainerColor(
      index, container ? dalinira::engine::ContainerRegistry::colorCode(container->color) : QColor());
}

void BrowserWindow::refreshContainerMarks() {
  for (int i = 0; i < tabs_.size(); ++i) applyContainerMark(i);
  updateSidePanelTabs();
}

bool BrowserWindow::containerMenusAvailable(int index) const {
  if (index < 0 || index >= tabs_.size() || isIncognito() || isWebAppWindow()) return false;
  const BrowserTabInfo &tab = tabs_[index];
  if (tab.isTor || tab.isInternal || !qobject_cast<dalinira::engine::GeckoEngineView *>(tab.engineView.data()))
    return false;
  auto *backend = qobject_cast<dalinira::engine::GeckoBackend *>(
      dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
  auto *session = backend ? backend->session() : nullptr;
  return session && session->supportsContainers() && !session->containerRegistry()->containers().isEmpty();
}

// "No container" first, then every container but `exceptId`, each with its
// color; `open` gets the chosen id (0: none).
void BrowserWindow::addContainerChoices(QMenu *menu, int exceptId, const std::function<void(int)> &open) {
  const auto *registry = geckoContainerRegistry();
  if (!registry) return;
  const auto add = [&](int id, const QString &name, const QColor &color) {
    QPixmap dot(12, 12);
    dot.fill(Qt::transparent);
    if (color.isValid()) {
      QPainter painter(&dot);
      painter.setRenderHint(QPainter::Antialiasing);
      painter.setPen(Qt::NoPen);
      painter.setBrush(color);
      painter.drawEllipse(QRectF(1, 1, 10, 10));
    }
    QAction *action = menu->addAction(QIcon(dot), QString(name).replace(QLatin1Char('&'), QStringLiteral("&&")));
    action->setData(id);
    connect(action, &QAction::triggered, this, [open, id] { open(id); });
  };
  if (exceptId != 0) add(0, I18n::text(QStringLiteral("containers.none")), QColor());
  for (const auto &container : registry->containers())
    if (container.id != exceptId)
      add(container.id, container.name, dalinira::engine::ContainerRegistry::colorCode(container.color));
}

// The container list is shared by every window (one Gecko session): a
// rename, recolor or delete shows on every open tab at once.
void BrowserWindow::connectContainerRegistry() {
  if (auto *registry = geckoContainerRegistry())
    connect(registry, &dalinira::engine::ContainerRegistry::changed, this, &BrowserWindow::refreshContainerMarks);
}

int BrowserWindow::duplicateTab(int index) {
  if (index < 0 || index >= tabs_.size()) return -1;
  return addNewTab(tabReopenUrl(index), index + 1, false, QString{}, true, tabContainerId(index));
}

int BrowserWindow::addPageTab(const QUrl &url, int insertIndex, bool initiallyPinned,
                             const QString &initialTitle, bool activate,
                             const dalinira::core::InstalledWebApp *app, int containerId) {
  // Only registered platforms can enter a Web App window through Quick Access.
  // Other new tabs belong to a normal browser window.
  // A page-opened tab is first adopted here (the engine created it in this
  // window), then moved on.
  if (webApp_ && !app && !adoptingEnginePopup_) {
    openInBrowserWindow(url);
    return -1;
  }
  // The window's first tab is always the selected one.
  if (tabs_.isEmpty()) activate = true;
  QUrl targetUrl = url;
  if (targetUrl.isEmpty()) {
    targetUrl = QUrl(QStringLiteral("dalinira://newtab/"));
  }

  // Handle internal scheme navigations directly
  const QString scheme = targetUrl.scheme().toLower();
  const QString host = targetUrl.host().toLower();
  if (scheme == QLatin1String("dalinira") && host != QLatin1String("newtab")) {
    QScopedValueRollback<bool> keepNewTabs(suppressNewTabReuse_, true);
    if (host == QLatin1String("welcome") || host == QLatin1String("onboarding")) { showOnboarding(); return tabStrip_ ? tabStrip_->currentIndex() : 0; }
    if (host == QLatin1String("settings")) { showSettings(); return tabStrip_->currentIndex(); }
    if (host == QLatin1String("extensions") || host == QLatin1String("addons")) { showExtensions(); return tabStrip_->currentIndex(); }
    if (host == QLatin1String("archive")) { showArchive(); return tabStrip_->currentIndex(); }
    if (host == QLatin1String("lang-password") || host == QLatin1String("passwords")) { showPasswords(); return tabStrip_->currentIndex(); }
    if (host == QLatin1String("audio-effects")) { showAudioEffects(); return tabStrip_->currentIndex(); }
    if (host == QLatin1String("eq-presets")) { showEqPresetBrowser(); return tabStrip_->currentIndex(); }
    if (host == QLatin1String("blocker")) { showSettings(SettingsPage::Category::Privacy); return tabStrip_->currentIndex(); }
    if (host == QLatin1String("downloads")) { showMediaDownloads(); return tabStrip_->currentIndex(); }
    if (host == QLatin1String("listen") || host == QLatin1String("pulse")) { showSongFinder(); return tabStrip_->currentIndex(); }
    if (host == QLatin1String("listen-settings")) { showSongFinderSettings(); return tabStrip_->currentIndex(); }
  }

  if (dalinira::engine::EngineBackend::instance()) {
    QUrl loadUrl = targetUrl;
    if (loadUrl.isEmpty()) {
      loadUrl = QUrl(QStringLiteral("dalinira://newtab/"));
    }

    auto *backend = dalinira::engine::EngineBackend::instance();
    auto *engineView = isIncognito()
        ? backend->createEphemeralView(pageStack_)
        : backend->createView(pageStack_);
    // An engine without private pages (Gecko) refuses a private view.
    if (!engineView) return -1;
    // Before the event loop runs: the host tab is created with it.
    if (containerId > 0 && !isIncognito()) engineView->setContainerId(containerId);
    const uint64_t tabId = s_tabIdSequence.fetch_add(1);
    BrowserTabInfo info;
    info.id = tabId;
    info.title = initialTitle.trimmed().isEmpty()
        ? (isIncognito()
               ? I18n::text(QStringLiteral("tab.new_private"))
               : (loadUrl == QUrl(QStringLiteral("about:blank"))
                      ? I18n::text(QStringLiteral("settings.home.blank_page"))
                      : I18n::text(QStringLiteral("newtab.title"))))
        : initialTitle.trimmed();
    // A site is named by its address until the page gives its title: a
    // background tab called "New Tab" looks like an extra New Tab.
    if (initialTitle.trimmed().isEmpty() && !loadUrl.host().isEmpty() &&
        (loadUrl.scheme() == QLatin1String("https") || loadUrl.scheme() == QLatin1String("http"))) {
      const QString host = loadUrl.host();
      info.title = host.startsWith(QLatin1String("www.")) ? host.mid(4) : host;
    }
    info.url = loadUrl;
    info.content = engineView;
    info.engineView = engineView;
    if (app) {
      info.webApp = *app;
      const dalinira::core::WebAppInstaller installer(
          services_.profileService ? services_.profileService->profilePath()
                                   : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation), {}, {});
      const QImage image = installer.installedIcon(*app);
      info.webAppIcon = image.isNull() ? BrowserIcons::appIcon() : QIcon(QPixmap::fromImage(image));
    }
    info.isInternal = LocalMediaDelivery::ownsPlayerUrl(targetUrl);
    if (info.isInternal) {
      info.internalId = QStringLiteral("local-media-player");
      engineView->setProperty("dalinira-trusted-local-media", true);
      engineView->setProperty("dalinira-local-media-url", targetUrl);
    }
    info.isPinned = initiallyPinned;
    info.icon = isIncognito() ? BrowserIcons::incognitoIcon() : BrowserIcons::appIcon();
    // Session restore: a background web page waits, unloaded, for its first
    // selection; its tab shows the saved title and the site's known icon.
    const bool deferLoad = deferRestoredLoad_ && !adoptingEnginePopup_ && !info.isInternal && !app &&
        (loadUrl.scheme() == QLatin1String("http") || loadUrl.scheme() == QLatin1String("https"));
    if (deferLoad) {
      info.deferredUrl = loadUrl;
      QIcon known = services_.profileService ? cachedNewTabFavicon(services_.profileService, loadUrl) : QIcon();
      if (known.isNull()) known = platformPresetFavicon(loadUrl);
      if (!known.isNull()) info.icon = known;
    }
    info.uuid = services_.tabManager
        ? services_.tabManager->registerEngineTab(engineView, this, false, info.title, loadUrl)
        : QUuid::createUuid();
    if (deferLoad)
      if (auto *performance = services_.tabManager ? services_.tabManager->performanceManager() : nullptr)
        performance->setTabWaitingToLoad(info.uuid, true);

    wireEngineViewSignals(engineView, tabId);

    const int index = (insertIndex >= 0 && insertIndex <= tabs_.size())
        ? insertIndex : tabs_.size();

    info.workspaceId = activeWorkspace();  // null when off: the first workspace
    tabs_.insert(index, info);
    pageStack_->insertWidget(index, engineView);
    tabStrip_->insertTab(index, tabId, info.title, info.icon, info.isPinned);
    applyContainerMark(index);
    if (info.isPinned && services_.tabManager && services_.tabManager->performanceManager())
      services_.tabManager->performanceManager()->setTabPinned(info.uuid, true);

    if (services_.profileService && services_.profileService->siteProtection()) {
      const quint64 siteProtectionTabId = reinterpret_cast<quintptr>(engineView);
      services_.profileService->siteProtection()->registerTab(siteProtectionTabId, loadUrl);
    }

    // DaliNira's audio effects engine (the host's fixed audio actor).
    if (services_.audioEffects) services_.audioEffects->registerEngineView(engineView, loadUrl);

    if (activate) {
      switchTab(index);
    } else {
      // A background tab: its native surface stays hidden and unfocused (a
      // Gecko host tab is created unselected), the current tab keeps the page.
      engineView->setEngineActive(false);
      syncBackgroundTabInsertion();
    }
    // The tab is the selected stack page before it loads. A page-opened tab
    // is loaded by the engine itself, from its opener. Fresh Gecko tabs already
    // start on about:blank, so blank tabs stay clean without a host load_url.
    const bool skipBlankGeckoLoad =
        loadUrl == QUrl(QStringLiteral("about:blank")) &&
        qobject_cast<dalinira::engine::GeckoEngineView *>(engineView) != nullptr;
    if (!adoptingEnginePopup_ && !skipBlankGeckoLoad && !tabs_[index].deferredUrl.isValid()) engineView->load(loadUrl);
    if (!isNewTabUrl(loadUrl)) {
      if (services_.profileService && !services_.profileService->isSoundAllowed()) {
        engineView->setAudioMuted(true);
      }
      QSettings zoomSettings;
      int defaultZoomPct = zoomSettings.value(QStringLiteral("appearance/defaultZoomPercent"), 0).toInt();
      if (defaultZoomPct < 25 || defaultZoomPct > 500) {
        const QString legacy = zoomSettings.value(QStringLiteral("appearance/defaultZoom")).toString();
        const QRegularExpression digits(QStringLiteral("(\\d{2,3})"));
        const auto match = digits.match(legacy);
        defaultZoomPct = match.hasMatch() ? std::clamp(match.captured(1).toInt(), 25, 500) : 100;
      }
      if (defaultZoomPct != 100) engineView->setZoomFactor(static_cast<qreal>(defaultZoomPct) / 100.0);
    }
    if (isNewTabUrl(loadUrl) && qobject_cast<dalinira::engine::GeckoEngineView *>(engineView)) {
      // DNG-NEWTAB-DIAG: the new view once pending layout (a side panel
      // docking beside New Tab) has run; the view logs its document later.
      const QPointer<dalinira::engine::EngineView> guarded(engineView);
      QTimer::singleShot(0, this, [this, guarded] {
        static int lines = 0;
        if (!guarded || !pageStack_ || ++lines > 40) return;
        qWarning().noquote().nospace()
            << "DNG-NEWTAB-DIAG created current=" << (pageStack_->currentWidget() == guarded.data())
            << " visible=" << guarded->isVisible() << " view=" << guarded->width() << 'x' << guarded->height()
            << '+' << guarded->x() << '+' << guarded->y() << " page=" << pageStack_->width() << 'x'
            << pageStack_->height() << " pageNative=" << (pageStack_->internalWinId() != 0) << " panel="
            << (layoutController_ ? dalinira::layout::sidePanelStateName(layoutController_->sidePanelState())
                                  : QStringLiteral("none"));
      });
    }
    return index;
  }
  // No engine backend (a test window without one): no web page.
  return -1;
}

// After a tab was inserted without selecting it: the tab strip and the page
// stack already keep their selection, the side panel follows the new list.
void BrowserWindow::syncBackgroundTabInsertion() {
  if (sidePanel_ && tabStrip_) sidePanel_->setActiveTab(tabStrip_->currentIndex());
  updateSidePanelTabs();
  // A hidden top bar shows the new tab for a moment.
  if (topBarAutoHide_) topBarAutoHide_->glance(dalinira::layout::TopBarAutoHideController::kTabGlanceMs);
}

// The connections and callbacks that tie an engine page to the window
// holding it. Made when the tab is created and again when it moves to
// another window (adoptTab).
void BrowserWindow::wireEngineViewSignals(dalinira::engine::EngineView *engineView, uint64_t tabId) {
  // A native page (the Gecko host's surface) reports pointer moves itself: the
  // side panel's edge reveal follows them, event-driven.
  connect(engineView, &dalinira::engine::EngineView::pagePointerMoved, this, [this, engineView](const QPoint &globalPos) {
    if (engineView->window() != this) return;
    if (layoutController_) {
      layoutController_->updatePanelForPointer(globalPos);
      layoutController_->updateWindowControlsForPointer(globalPos);
    }
    if (bookmarkBarController_) bookmarkBarController_->updateForPointer(globalPos);
    if (topBarAutoHide_) topBarAutoHide_->updateForPointer(globalPos);
  });

  connect(engineView, &dalinira::engine::EngineView::iconChanged, this, [this, tabId, engineView](const QIcon &icon) {
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0 && tabs_[idx].engineView == engineView && !tabs_[idx].deferredUrl.isValid()) {
      applyTabFavicon(idx, engineView, icon, true);
      syncNewTabViews();
    }
  });

  connect(engineView, &dalinira::engine::EngineView::urlChanged, this, [this, tabId, engineView](const QUrl &u) {
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0 && tabs_[idx].engineView == engineView && !tabs_[idx].deferredUrl.isValid()) {
      const QUrl previousUrl = tabs_[idx].url;
      if (u.isValid() && !u.isEmpty() && u.toString() != QLatin1String("about:blank")) {
        tabs_[idx].url = u;
      }
      const bool urlActuallyChanged = (tabs_[idx].url != previousUrl);
      if (services_.profileService && services_.profileService->siteProtection()) {
        services_.profileService->siteProtection()->updateTabUrl(reinterpret_cast<quintptr>(engineView), tabs_[idx].url);
      }
      if (services_.profileService && !isIncognito() && !tabs_[idx].isInternal) {
        bool isTyped = false;
        const QString scheme = u.scheme().toLower();
        if (scheme == QLatin1String("http") || scheme == QLatin1String("https")) {
          isTyped = !tabs_[idx].expectedTypedUrl.isEmpty()
              && navigationUrlKey(tabs_[idx].expectedTypedUrl) == navigationUrlKey(u);
          tabs_[idx].expectedTypedUrl = QUrl{};
        }
        services_.profileService->recordHistory(u, u.host(), isTyped,
                                                dalinira::engine::engineKey(engineView->engineType()));
      }
      if (services_.tabManager) services_.tabManager->updateUrl(tabs_[idx].uuid, tabs_[idx].url);
      if (isNewTabUrl(tabs_[idx].url) || tabs_[idx].url.scheme() == QLatin1String("moz-extension"))
        applyTabFavicon(idx, engineView, QIcon(), false);
      if (tabStrip_ && tabStrip_->currentIndex() == idx) {
        if (urlActuallyChanged) dismissWebAppPopup();
        if (u.isValid() && !u.isEmpty() && !isNewTabUrl(u) && u.scheme() != QLatin1String("dalinira")) {
          lastActiveWebUrl_ = u;
        }
        updateOmniboxForCurrentTab();
        updateTranslateActionVisibility();
        updateOmniboxLeadingIcon();
        refreshSiteControlsBubble();
        updateBookmarkButtonState();
        updateNavButtons();
        updateBookmarkBarVisibility();
        updateExtensionAction();
      }
      // A #fragment jump stays in the same document: keep a translated page
      // translated (as Chrome does) instead of resetting it.
      const bool fragmentOnly = urlActuallyChanged && previousUrl.isValid() &&
          previousUrl.adjusted(QUrl::RemoveFragment) == tabs_[idx].url.adjusted(QUrl::RemoveFragment);
      auto *translator = tabs_[idx].translator.data();
      if (fragmentOnly && translator && translator->state() == PageTranslator::State::Translated) {
        translator->handleSpaNavigation(tabs_[idx].url);
      } else if (urlActuallyChanged) {
        if (tabStrip_ && tabStrip_->currentIndex() == idx) dismissTranslateBubble();
        tabs_[idx].translationOffered = false;
        if (translator) translator->reset();
      }
    }
  });

  connect(engineView, &dalinira::engine::EngineView::navigationStateChanged, this, [this, tabId, engineView] {
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0 && tabs_[idx].engineView == engineView && tabStrip_ && tabStrip_->currentIndex() == idx) updateNavButtons();
  });

  connect(engineView, &dalinira::engine::EngineView::audibleChanged, this, [this, tabId, engineView](bool audible) {
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0 && tabs_[idx].engineView == engineView) {
      if (tabStrip_) tabStrip_->setTabAudible(idx, audible);
      if (tabStrip_ && tabStrip_->currentIndex() == idx) {
        updateNavButtons();
      }
    }
  });

  connect(engineView, &dalinira::engine::EngineView::titleChanged, this, [this, tabId, engineView](const QString &t) {
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0 && tabs_[idx].engineView == engineView && !tabs_[idx].deferredUrl.isValid()) {
      QString displayTitle = t.trimmed();
      if (displayTitle.isEmpty()) {
        if (tabs_[idx].internalId == QLatin1String("local-media-player") && !tabs_[idx].title.isEmpty()) {
          displayTitle = tabs_[idx].title;
        } else {
          displayTitle = isIncognito() ? I18n::text(QStringLiteral("tab.new_private")) : I18n::text(QStringLiteral("newtab.title"));
        }
      }
      tabs_[idx].title = displayTitle;
      if (services_.profileService && !isIncognito() && !isNewTabUrl(tabs_[idx].url)) {
        services_.profileService->updateHistoryTitle(tabs_[idx].url, displayTitle);
      }
      if (tabStrip_) tabStrip_->setTabTitle(idx, displayTitle);
      if (services_.tabManager) services_.tabManager->updateTitle(tabs_[idx].uuid, displayTitle);
      updateSidePanelTabs();
      if (tabStrip_ && tabStrip_->currentIndex() == idx) {
        setWindowTitle(windowTitleForPage(displayTitle));
        updateWebAppTitleBar();
      }
    }
  });

  connect(engineView, &dalinira::engine::EngineView::loadStarted, this, [this, tabId, engineView]() {
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0 && tabs_[idx].engineView == engineView && !tabs_[idx].deferredUrl.isValid()) {
      tabs_[idx].isLoading = true;
      // loadStarted can precede urlChanged when leaving New Tab. The old
      // URL must not suppress animation for the navigation starting now.
      if (!tabs_[idx].isInternal) {
        TabThrobber::instance().startLoading(engineView, this);
        if (tabStrip_) tabStrip_->setTabLoading(idx, true);
      }
      if (tabStrip_ && tabStrip_->currentIndex() == idx) {
        dismissWebAppPopup();
        updateInstallAppAction();
        updateReloadStopButton(true);
        updateOmniboxLeadingIcon();
        updateBookmarkBarVisibility();
      }
    }
  });

  connect(engineView, &dalinira::engine::EngineView::loadProgress, this, [this, tabId](int progress) {
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0 && tabStrip_ && tabStrip_->currentIndex() == idx) {
      const bool loading = (progress < 100);
      if (progressBar_) {
        if (loading) {
          progressBar_->setValue(progress);
          progressBar_->show();
        } else {
          progressBar_->hide();
        }
      }
      updateReloadStopButton(loading);
    }
  });

  connect(engineView, &dalinira::engine::EngineView::loadFinished, this, [this, tabId, engineView](bool ok) {
    // A restored tab waiting unloaded: its blank engine page says nothing.
    if (const int waiting = findIndexByTabId(tabId);
        waiting >= 0 && tabs_[waiting].engineView == engineView && tabs_[waiting].deferredUrl.isValid()) return;
    const QUrl httpFallback = httpsUpgradeResult({engineView->url()}, ok);
    if (httpFallback.isValid()) {
      const QPointer<dalinira::engine::EngineView> guarded(engineView);
      QMetaObject::invokeMethod(this, [guarded, httpFallback] { if (guarded) guarded->load(httpFallback); },
                                Qt::QueuedConnection);
    }
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0 && tabs_[idx].engineView == engineView) {
      tabs_[idx].isLoading = false;
      const QIcon cachedLoadIcon = TabThrobber::instance().cachedFavicon(engineView);
      TabThrobber::instance().finishLoading(engineView, ok);
      if (tabStrip_) {
        tabStrip_->setTabLoading(idx, false);
      }
      applyTabFavicon(idx, engineView, !cachedLoadIcon.isNull() ? cachedLoadIcon : engineView->icon(), false);
      if (tabStrip_ && tabStrip_->currentIndex() == idx) {
        if (progressBar_) progressBar_->hide();
        updateReloadStopButton(false);
        updateOmniboxLeadingIcon();
        updateNavButtons();
        updateExtensionAction();
        updateTranslateActionVisibility();
      }
      if (ok && isNewTabUrl(tabs_[idx].url)) syncNewTabViews();
      if (ok && !tabs_[idx].isInternal && !isNewTabUrl(tabs_[idx].url)) {
        const QString scheme = tabs_[idx].url.scheme().toLower();
        if ((scheme == QLatin1String("http") || scheme == QLatin1String("https")) &&
            services_.profileService && services_.profileService->translateService() &&
            services_.profileService->translateService()->isEnabled()) {
          if (auto *translator = getOrCreatePageTranslator(idx)) {
            translator->detectLanguage();
            // Single bounded retry if Gecko is still settling documentId / dynamic SPA text.
            const QUrl settledUrl = tabs_[idx].url;
            QTimer::singleShot(450, this, [this, tabId, settledUrl] {
              const int curIdx = findIndexByTabId(tabId);
              if (curIdx < 0 || tabs_[curIdx].url != settledUrl || tabs_[curIdx].translationOffered) return;
              auto *tr = tabs_[curIdx].translator.data();
              if (tr && tr->state() == PageTranslator::State::Idle) {
                tr->detectLanguage();
              }
            });
          }
        }
      }
    }
  });

  connect(engineView, &dalinira::engine::EngineView::newWindowRequested, this, [this](const QUrl &u) {
    if (u.isValid() && !u.isEmpty()) {
      addNewTab(u);
    }
  });

  connect(engineView, &dalinira::engine::EngineView::linkContextMenuRequested,
          this, &BrowserWindow::showLinkContextMenu);
  connect(engineView, &dalinira::engine::EngineView::selectionContextMenuRequested,
          this, &BrowserWindow::showSelectionContextMenu);
  connect(engineView, &dalinira::engine::EngineView::pageContextMenuRequested,
          this, &BrowserWindow::showPageContextMenu);
  connect(engineView, &dalinira::engine::EngineView::webAppChanged, this, [this, engineView] {
    if (engineView != currentEngineView()) return;
    dismissWebAppPopup();
    updateInstallAppAction();
  });
  connect(engineView, &dalinira::engine::EngineView::editableContextMenuRequested, this,
          [this, engineView](int editFlags, const QPoint &globalPos) {
    showEditableContextMenu(engineView, editFlags, globalPos);
  });

  if (auto *geckoView = qobject_cast<dalinira::engine::GeckoEngineView *>(engineView)) {
    connect(geckoView, &dalinira::engine::GeckoEngineView::loginSubmitted, this,
            [this, tabId, geckoView](const QString &, const QString &origin,
                                     const QString &username, const QString &password) {
      if (langPasswordInlineKey_) langPasswordInlineKey_->dismiss();
      if (isIncognito() || !services_.profileService) return;
      auto *vault = services_.profileService->credentialVault();
      // Requirement 1: Never save or prompt when no password vault exists.
      if (!vault || !vault->exists()) return;
      const int idx = findIndexByTabId(tabId);
      if (idx < 0 || idx >= tabs_.size() || tabs_[idx].isTor || tabs_[idx].isInternal ||
          tabs_[idx].engineView != geckoView || geckoView->isPrivateBrowsing()) {
        return;
      }
      if (!tabStrip_ || tabStrip_->currentIndex() != idx) return;
      const QUrl originUrl(origin);
      const QIcon siteIcon = resolveSiteIconForOrigin(idx, originUrl);
      if (!siteIcon.isNull()) {
        cacheNewTabFavicon(services_.profileService, originUrl, siteIcon);
      }
      // If vault is unlocked and an identical credential is already saved, skip prompting.
      if (!vault->isLocked()) {
        for (const CredentialMetadata &meta : vault->forOrigin(originUrl)) {
          if (meta.username.compare(username.trimmed(), Qt::CaseInsensitive) == 0 &&
              vault->hasSensitiveAuthorization(meta.vaultId)) {
            CredentialSecret existing;
            const bool revealed = vault->reveal(meta.id, &existing);
            const bool identical = revealed && existing.password == password;
            existing.wipe();
            if (identical) return;
          }
        }
      }
      if (auto *popup = ensureLangPasswordPopup()) {
        popup->showSavePrompt(toolbarFeatureAnchor(passwordsBtn_), origin, username, password, siteIcon);
        if (siteIcon.isNull() && QGuiApplication::platformName() != QLatin1String("offscreen")) {
          fetchFaviconFromNetwork(originUrl, [this, origin](const QIcon &fetched) {
            if (!fetched.isNull() && langPasswordPopup_ && langPasswordPopup_->isVisible()) {
              langPasswordPopup_->updateSiteIcon(origin, fetched);
            }
          });
        }
      }
    });

    connect(geckoView, &dalinira::engine::GeckoEngineView::loginFormDetected, this,
            [this, tabId, geckoView](const QString &documentId, const QString &origin) {
      if (isIncognito() || !services_.profileService) return;
      const int idx = findIndexByTabId(tabId);
      if (idx < 0 || idx >= tabs_.size() || tabs_[idx].isTor || tabs_[idx].isInternal ||
          tabs_[idx].engineView != geckoView || geckoView->isPrivateBrowsing()) {
        return;
      }
      // Requirements 4 & 5: Record that this document has a login form, but
      // NEVER auto-open the password popup on page load.
      tabs_[idx].loginFormDocumentId = documentId;
      tabs_[idx].loginFormOrigin = origin;
    });

    connect(geckoView, &dalinira::engine::GeckoEngineView::loginFieldFocusChanged, this,
            [this, tabId, geckoView](const QString &documentId, const QString &origin,
                                     bool focused, const QPoint &globalAnchorPos, int fieldHeight) {
      if (!focused) {
        if (langPasswordInlineKey_ && !langPasswordInlineKey_->underMouse()) {
          langPasswordInlineKey_->dismiss();
        }
        return;
      }
      if (isIncognito() || !services_.profileService ||
          !services_.profileService->isPasswordAutofillEnabled()) {
        if (langPasswordInlineKey_) langPasswordInlineKey_->dismiss();
        return;
      }
      auto *vault = services_.profileService->credentialVault();
      const int idx = findIndexByTabId(tabId);
      if (idx < 0 || idx >= tabs_.size() || tabs_[idx].isTor || tabs_[idx].isInternal ||
          tabs_[idx].engineView != geckoView || geckoView->isPrivateBrowsing()) {
        if (langPasswordInlineKey_) langPasswordInlineKey_->dismiss();
        return;
      }
      tabs_[idx].loginFormDocumentId = documentId;
      tabs_[idx].loginFormOrigin = origin;
      if (!tabStrip_ || tabStrip_->currentIndex() != idx) return;
      // Requirements 3 & 7: Show the inline DaliNira key ONLY when the vault
      // exists AND actually has saved credentials for this origin.
      if (!vault || !vault->exists() || !vault->hasSavedOriginForUi(QUrl(origin))) {
        if (langPasswordInlineKey_) langPasswordInlineKey_->dismiss();
        return;
      }
      if (langPasswordPopup_ && langPasswordPopup_->isVisible() &&
          langPasswordPopup_->mode() == LangPasswordPopup::Mode::SavePrompt) {
        return;
      }
      if (QGuiApplication::platformName() == QLatin1String("offscreen")) return;
      if (auto *key = ensureLangPasswordInlineKey()) {
        key->showAtInput(globalAnchorPos, fieldHeight, origin, vault->isLocked());
      }
    });
  }

  connect(engineView, &dalinira::engine::EngineView::webProcessTerminated, this, [this, tabId, engineView](int reason) {
    qWarning() << "WebProcess terminated in tab" << tabId << "reason" << reason;
    const int idx = findIndexByTabId(tabId);
    if (idx >= 0 && tabs_[idx].engineView == engineView) {
      tabs_[idx].title = I18n::text(QStringLiteral("tab.process_terminated"));
      if (tabStrip_) tabStrip_->setTabTitle(idx, tabs_[idx].title);
      // A dead page never finishes loading; clear the loading UI so the tab
      // shows Reload instead of an endless Stop/throbber.
      tabs_[idx].isLoading = false;
      TabThrobber::instance().finishLoading(engineView, false);
      if (tabStrip_) tabStrip_->setTabLoading(idx, false);
      applyTabFavicon(idx, engineView, engineView->icon(), false);
      updateSidePanelTabs();
      if (tabStrip_ && tabStrip_->currentIndex() == idx) {
        if (progressBar_) progressBar_->hide();
        updateReloadStopButton(false);
      }
    }
  });

  connect(engineView, &dalinira::engine::EngineView::findResultFound, this, [this](int active, int total) {
    if (findBar_) {
      findBar_->setMatchCount(active, total);
    }
  });

  connect(engineView, &dalinira::engine::EngineView::fullScreenRequested, this, [this, engineView](bool on) {
    // Only the selected tab may take the window fullscreen.
    if (!on || currentEngineView() == engineView) setPageFullScreen(on, engineView);
  });

  connect(engineView, &dalinira::engine::EngineView::printRequested, this,
          [this, engineView] { onPagePrintRequested(engineView); });
  connect(engineView, &dalinira::engine::EngineView::pdfSaveRequested, this,
          [this](const QString &exportedFile, const QString &suggestedName) {
            if (services_.profileService) services_.profileService->saveExportedFile(exportedFile, suggestedName);
            else QFile::remove(exportedFile);
          });

  connect(engineView, &dalinira::engine::EngineView::windowCloseRequested, this, [this, tabId] {
    closeTabForWindowClose(tabId);
  });

  connect(engineView, &dalinira::engine::EngineView::internalNavigationRequested,
          this, [this, engineView](const QUrl &internalUrl) {
    handleEngineInternalNavigation(engineView, internalUrl);
  });

  if (auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(engineView)) {
    connect(gecko, &dalinira::engine::GeckoEngineView::extensionActionChanged, this, [this, gecko] {
      if (gecko == currentEngineView()) updateExtensionAction();
    });
    // A private page's download goes to this private window's own profile,
    // never to the normal profile's download history.
    connect(gecko, &dalinira::engine::GeckoEngineView::privateDownloadRequested, this,
            [this](const dalinira::engine::EngineDownloadContext &context) {
      if (isIncognito() && context.isPrivate && services_.profileService && services_.profileService->isPrivate())
        services_.profileService->handleDownloadContext(context);
    });
    // One New Tab controller per view; a moved view's follows its window.
    if (auto *controller = gecko->findChild<GeckoNewTabController *>(QString(), Qt::FindDirectChildrenOnly))
      controller->setWindow(this);
    else
      new GeckoNewTabController(gecko, this, services_.profileService);
    // Adopt a tab already created by Gecko into this window.
    connect(gecko, &dalinira::engine::GeckoEngineView::contentTabOpened, this,
            [this, tabId](const QString &hostTabId, bool activate, bool) {
      auto *backend = qobject_cast<dalinira::engine::GeckoBackend *>(
          dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
      if (!backend) return;
      const bool leavesApp = webApp_ && !tabs_.isEmpty();
      BrowserWindow *owner = this;
      // A single host display needs no Gecko tab move. Adopt the existing
      // tab directly so the opener and its WindowProxy stay intact.
      if (leavesApp && !backend->session()->supportsMultiWindow()) {
        owner = findBrowserWindow(services_.profileService);
        if (!owner && s_browserWindowOpener) owner = s_browserWindowOpener({});
        if (!owner) return;
      }
      backend->adoptHostTab(hostTabId);
      // In a web app window the new tab stays in the background and moves
      // on to a normal browser window.
      const bool needsTransfer = leavesApp && owner == this;
      int insertSlot = -1;
      // A tab opened by another workspace's (hidden) tab joins that
      // workspace in the background: the active workspace stays.
      const int openerIndex = owner == this ? findIndexByTabId(tabId) : -1;
      const bool openerHidden = openerIndex >= 0 && !tabVisibleInWorkspace(openerIndex);
      if (openerHidden) activate = false;
      if (owner == this && !activate && !needsTransfer) {
        if (openerIndex >= 0) insertSlot = openerIndex + 1;
      }
      int index = -1;
      {
        QScopedValueRollback<bool> adopting(owner->adoptingEnginePopup_, true);
        // The adopted host tab already has its opener's container: 0 sets none.
        index = owner->addNewTab(QUrl(QStringLiteral("about:blank")), insertSlot, false, {}, activate && !needsTransfer, 0);
      }
      if (const int opener = findIndexByTabId(tabId); owner == this && index >= 0 && opener >= 0) {
        tabs_[index].workspaceId = tabs_[opener].workspaceId;
        if (openerHidden) applyWorkspaceVisibility();
      }
      backend->adoptHostTab({});
      if (needsTransfer && index >= 0 && index < tabs_.size()) {
        const uint64_t adoptedId = tabs_[index].id;
        QTimer::singleShot(0, this, [this, adoptedId] { moveTabToBrowserWindow(adoptedId); });
      } else if (owner != this && activate && index >= 0) {
        owner->raise();
        owner->activateWindow();
      }
    });
    auto *protection = services_.profileService ? services_.profileService->siteProtection() : nullptr;
    if (protection) {
      auto *backend = qobject_cast<dalinira::engine::GeckoBackend *>(
          dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
      if (backend) backend->bindPrivacyControls(protection);
    }
    connect(gecko, &dalinira::engine::GeckoEngineView::networkRequested, this,
            [this, gecko = QPointer<dalinira::engine::GeckoEngineView>(gecko), tabId,
             protection = QPointer<SiteProtectionService>(protection)](const QJsonObject &request) {
      if (!gecko || gecko->window() != this) return;
      const QString id = request.value(QStringLiteral("networkId")).toString();
      const QString destination = request.value(QStringLiteral("destination")).toString();
      const QString method = request.value(QStringLiteral("method")).toString();
      const QUrl url(request.value(QStringLiteral("url")).toString());
      if ((destination == QLatin1String("document") || destination == QLatin1String("iframe")) &&
          (!services_.profileService || services_.profileService->isAdultContentProtectionEnabled()) &&
          dalinira::core::AdultContentProtectionService::instance().isBlocked(url)) {
        gecko->answerNetwork(id, QStringLiteral("block"));
        return;
      }
      const auto decision = protection ? protection->decideRequest(url,
          QUrl(request.value(QStringLiteral("firstPartyUrl")).toString()), destination,
          method) : SiteProtectionService::NavigationDecision{};
      if (decision.block || !decision.redirect.userInfo().isEmpty()) {
        gecko->answerNetwork(id, QStringLiteral("block"));
        return;
      }
      const bool checkAppDocument = webApp_ && destination == QLatin1String("document");
      const int index = checkAppDocument ? findIndexByTabId(tabId) : -1;
      if (checkAppDocument && (index < 0 || tabs_[index].engineView != gecko)) {
        gecko->answerNetwork(id, QStringLiteral("block"));
        return;
      }
      if (index >= 0 && tabs_[index].webApp) {
        using Installer = dalinira::core::WebAppInstaller;
        const auto action = Installer::navigationAction(*tabs_[index].webApp, url, destination, method,
                                                        request.value(QStringLiteral("userNavigation")).toBool());
        if (action != Installer::NavigationAction::Allow) {
          auto *reply = gecko->answerNetwork(id, QStringLiteral("block"));
          if (reply && action == Installer::NavigationAction::OpenInBrowser) {
            // Only a live, cancelled navigation may open a tab. The target
            // enters the normal browser's request and protection pipeline.
            const QPointer<dalinira::engine::GeckoEngineView> source(gecko);
            connect(reply, &dalinira::engine::GeckoRequest::finished, this,
                    [this, source, url](const QString &status, const QJsonObject &) {
              if (status == QLatin1String("completed") && source && isVisible() &&
                  !property("daliniraTabClosing").toBool() && currentEngineView() == source)
                openInBrowserWindow(url);
            });
          }
          return;
        }
      }
      if (!decision.redirect.isEmpty()) {
        gecko->answerNetwork(id, QStringLiteral("redirect"), decision.redirect.toString(QUrl::FullyEncoded));
      } else {
        gecko->answerNetwork(id, QStringLiteral("allow"));
      }
    });
    connect(gecko, &dalinira::engine::GeckoEngineView::permissionRequested, this,
            [this, tabId, gecko](const QString &permissionId, const QString &kind, const QUrl &origin,
                                 const QStringList &cameras, const QStringList &microphones) {
      handleGeckoPermissionRequest(tabId, gecko, permissionId, kind, origin, cameras, microphones);
    });
    connect(gecko, &dalinira::engine::GeckoEngineView::permissionCancelled, this,
            &BrowserWindow::cancelGeckoPermissionRequest);
    connect(gecko, &dalinira::engine::GeckoEngineView::mediaCaptureChanged, this,
            [this, tabId, gecko](bool camera, bool microphone) {
      const int index = findIndexByTabId(tabId);
      if (index >= 0 && tabs_[index].engineView == gecko) setTabActiveMedia(index, camera, microphone);
    });
    connect(gecko, &dalinira::engine::GeckoEngineView::drmEventReported, this,
            [this, tabId, gecko](const QUrl &origin, const QString &keySystem, const QString &status) {
      handleGeckoDrmEvent(tabId, gecko, origin, keySystem, status);
    });
    if (webApp_) {
      const auto mediaChanged = [this, tabId] {
        const int index = findIndexByTabId(tabId);
        if (index < 0 || !tabs_[index].webApp) return;
        if (const auto *active = activeWebAppTab()) updateWebAppMediaFocus(*active);
      };
      connect(gecko, &dalinira::engine::EngineView::audibleChanged, this, mediaChanged);
      connect(gecko, &dalinira::engine::GeckoEngineView::mediaPlayingChanged, this, mediaChanged);
    }
  }
}

int BrowserWindow::addInternalTab(QWidget *page, const QString &title, const QIcon &icon,
                                  const QString &internalId, int insertIndex) {
  if (!page) return -1;

  const uint64_t tabId = s_tabIdSequence.fetch_add(1);
  BrowserTabInfo info;
  info.id = tabId;
  info.title = title;
  info.icon = icon.isNull() ? BrowserIcons::appIcon() : icon;
  info.content = page;
  info.isInternal = true;
  info.internalId = internalId;
  info.workspaceId = activeWorkspace();
  info.uuid = services_.tabManager
      ? services_.tabManager->registerInternalTab(page, this, title, internalId, {true, true, false, false})
      : QUuid::createUuid();

  const int index = (insertIndex >= 0 && insertIndex <= tabs_.size())
      ? insertIndex : tabs_.size();

  tabs_.insert(index, info);
  pageStack_->insertWidget(index, page);
  tabStrip_->insertTab(index, tabId, title, info.icon);

  switchTab(index);
  return index;
}

int BrowserWindow::reusableNewTabIndex() const {
  if (suppressNewTabReuse_ || !tabStrip_) return -1;
  const int index = tabStrip_->currentIndex();
  if (index < 0 || index >= tabs_.size()) return -1;
  const BrowserTabInfo &info = tabs_[index];
  if (info.isInternal || info.isPinned || info.isTransferProxy || info.transferPending || info.isLoading)
    return -1;
  // A tiled New Tab stays in its tile: Settings and the like open beside it.
  if (tiles_ && tiles_->groupOf(info.id)) return -1;
  QUrl url = info.url;
  bool hasHistory = false;
  if (auto *engineView = info.engineView.data()) {
    if (!engineView->url().isEmpty()) url = engineView->url();
    hasHistory = engineView->canGoBack() || engineView->canGoForward();
  } else {
    return -1;
  }
  return isNewTabUrl(url) && !hasHistory ? index : -1;
}

int BrowserWindow::openInternalTab(QWidget *page, const QString &title, const QIcon &icon,
                                   const QString &internalId) {
  const int newTabIndex = reusableNewTabIndex();
  if (newTabIndex < 0) return addInternalTab(page, title, icon, internalId);

  // Insert right after the New Tab, then close it: the page ends up in its
  // place and stays the current tab (closing selects the tab at its index).
  const uint64_t newTabId = tabs_[newTabIndex].id;
  const std::optional<QUuid> groupId = tabs_[newTabIndex].groupId;
  const int pageIndex = addInternalTab(page, title, icon, internalId, newTabIndex + 1);
  if (pageIndex < 0) return pageIndex;
  const uint64_t pageTabId = tabs_[pageIndex].id;
  if (groupId.has_value() && groupModel_ && groupModel_->hasGroup(*groupId)) {
    tabs_[pageIndex].groupId = *groupId;
    groupModel_->setTabGroup(pageTabId, *groupId);
  }
  const int staleIndex = findIndexByTabId(newTabId);
  if (staleIndex >= 0) closeTabNow(staleIndex, false);
  const int finalIndex = findIndexByTabId(pageTabId);
  if (finalIndex >= 0 && tabStrip_ && tabStrip_->currentIndex() != finalIndex) switchTab(finalIndex);
  return finalIndex;
}

void BrowserWindow::closeTab(int index) {
  requestTabClose(index, false);
}

void BrowserWindow::requestTabClose(int index, bool closeWindowAfter, bool keepShownTab) {
  // A drag's stand-in goes with its drag (or its live tab's arrival).
  if (index >= 0 && index < tabs_.size() && tabs_[index].isTransferProxy) return;
  if (index < 0 || index >= tabs_.size()) return;
  if (activeContentContextMenu_ && index == tabStrip_->currentIndex()) activeContentContextMenu_->close();
  dalinira::engine::EngineView *engineView = tabs_[index].engineView.data();
  if (!engineView) {
    closeTabNow(index, true, closeWindowAfter, keepShownTab);
    if (closeWindowAfter) QTimer::singleShot(0, this, &BrowserWindow::close);
    return;
  }
  // A page without unsaved changes allows it at once, inside requestClose();
  // one with unsaved changes answers after the user confirmed.
  const uint64_t tabId = tabs_[index].id;
  engineView->requestClose([window = QPointer<BrowserWindow>(this), tabId, closeWindowAfter,
                            keepShownTab](bool allowed) {
    if (!allowed || !window) return;
    const int current = window->findIndexByTabId(tabId);
    if (current >= 0) {
      window->closeTabNow(current, true, closeWindowAfter, keepShownTab);
      if (closeWindowAfter) QTimer::singleShot(0, window.data(), &BrowserWindow::close);
    }
  });
}

void BrowserWindow::closeTabNow(int index, bool rememberClosed, bool keepWindowOpen, bool keepShownTab) {
  if (translateBubble_ && translateBubble_->isVisible()) {
    translateBubble_->close();
  }
  dismissSiteControlsBubble();
  if (hoverCard_) hoverCard_->hideCard();
  if (tabStrip_) tabStrip_->cancelHover();
  if (index < 0 || index >= tabs_.size()) return;

  const auto *activePlatform = activeWebAppTab();
  const uint64_t activePlatformId = activePlatform ? activePlatform->id : 0;
  if (activePlatformId == tabs_[index].id && webAppPanel_) webAppPanel_->closePanel();
  const int closedContainer = tabContainerId(index);  // reopened in the same container
  const int shownIndex = tabStrip_->currentIndex();
  const uint64_t shownId = keepShownTab && shownIndex >= 0 && shownIndex < tabs_.size() && shownIndex != index
      ? tabs_[shownIndex].id : 0;
  BrowserTabInfo info = tabs_.takeAt(index);
  if (tiles_) tiles_->tabLeft(info.id);
  // The page that holds element fullscreen is going away: give the window
  // back (browser F11 fullscreen has no owner and is kept).
  if (pageFullScreenOwner_ && pageFullScreenOwner_ == info.engineView.data())
    setPageFullScreen(false);
  clearTabSessionPermissions(info.id);
  if (info.groupId.has_value() && groupModel_) {
    const QUuid gid = *info.groupId;
    groupModel_->removeTabFromGroup(info.id);
    if (groupModel_->groupTabCount(gid) == 0) {
      groupModel_->removeGroup(gid);
    }
  }
  // (A player's address ends with its tab, and its title names a file.)
  if (rememberClosed && !webApp_ && !info.isTor && info.internalId != QLatin1String("local-media-player") && services_.profileService && !info.url.isEmpty() && info.url.isValid()) {
    services_.profileService->rememberClosedTab(info.url, info.title, closedContainer);
  }
  if (services_.tabManager && !info.uuid.isNull()) {
    services_.tabManager->remove(info.uuid);
  }

  int previousIndex = activePlatformId ? findIndexByTabId(activePlatformId) : -1;
  if (previousIndex >= 0 && !tabVisibleInWorkspace(previousIndex)) previousIndex = -1;
  int newIndex = !tabs_.isEmpty()
      ? (previousIndex >= 0 ? previousIndex : std::min(index, static_cast<int>(tabs_.size()) - 1))
      : -1;
  if (const int shown = shownId ? findIndexByTabId(shownId) : -1; shown >= 0) newIndex = shown;
  // The next tab comes from the active workspace: the one after, else before.
  // Its last tab closed while others remain: a New Tab opens there.
  bool workspaceEmptied = false;
  if (newIndex >= 0 && !tabVisibleInWorkspace(newIndex)) {
    const int after = nextVisibleTab(index - 1, 1);
    newIndex = after >= index ? after : nextVisibleTab(index, -1);
    workspaceEmptied = newIndex < 0;
  }
  if (info.content) {
    if (info.engineView) {
      if (services_.profileService && services_.profileService->siteProtection()) {
        const quint64 siteProtectionTabId = reinterpret_cast<quintptr>(info.engineView.data());
        services_.profileService->siteProtection()->unregisterTab(siteProtectionTabId);
      }
      if (services_.audioEffects) services_.audioEffects->unregisterEngineView(info.engineView.data());
      info.engineView->stop();
      info.engineView->setEngineActive(false);
      info.engineView->disconnect(this);
    }
    if (info.internalId == QLatin1String("song-finder")
        && services_.songRecognition && services_.songRecognition->isListening()) {
      services_.songRecognition->stopListening();
    }
    // Move the shared native surface off the closing active page before Qt
    // hides it, matching switchTab(). Otherwise QStackedWidget::removeWidget()
    // hides the container while it is still parented to the closing tab.
    if (pageStack_->currentWidget() == info.content && newIndex >= 0 && tabs_[newIndex].engineView) {
      tabs_[newIndex].engineView->setEngineActive(true);
    }
    pageStack_->removeWidget(info.content);
    info.content->deleteLater();
  }
  tabStrip_->removeTab(index);

  if (tabs_.isEmpty()) {
    if (!keepWindowOpen) close();
  } else if (workspaceEmptied) {
    openConfiguredNewTab();
  } else {
    switchTab(newIndex);
  }
}

void BrowserWindow::switchTab(int index) {
  if (isSwitchingTab_) return;
  dismissWebAppPopup();
  if (activeContentContextMenu_) activeContentContextMenu_->close();
  if (translateBubble_ && translateBubble_->isVisible()) {
    translateBubble_->close();
  }
  dismissSiteControlsBubble();
  if (suggestionCompleter_ && suggestionCompleter_->popup()) suggestionCompleter_->popup()->hide();
  if (hoverCard_) hoverCard_->hideCard();
  if (index < 0 || index >= tabs_.size()) return;
  // Another workspace's tab (tab search, a pinned tile, an open-tab
  // redirect): its workspace becomes active, with this tab selected.
  if (!tabVisibleInWorkspace(index)) {
    lastActiveTabByWorkspace_.insert(tabWorkspace(index), tabs_[index].id);
    switchWorkspace(tabWorkspace(index));
    return;
  }
  // The page the user is leaving, for its hover card preview.
  if (tabStrip_ && tabStrip_->currentIndex() != index) captureTabHoverPreview(tabStrip_->currentIndex());

  QScopedValueRollback<bool> switchingGuard(isSwitchingTab_, true);

  if (webApp_ && pageStack_->currentWidget() != tabs_[index].content) {
    ++webAppDownloadRequest_;
    if (webAppDownloadsPage_) webAppDownloadsPage_->setSourceUrl({}, false);
  }
  tabStrip_->setCurrentIndex(index);
  // A restored tab that has waited unloaded loads on its first selection.
  if (!restoringSession_ && tabs_[index].deferredUrl.isValid()) loadDeferredTab(index);
  auto &info = tabs_[index];
  if (info.webApp) updateWebAppMediaFocus(info);

  // Move the shared native surface off the outgoing page before Qt hides it.
  // Otherwise QStackedWidget can unmap the foreign window with its old parent.
  for (int i = 0; i < tabs_.size(); ++i) {
    if (tabs_[i].engineView) tabs_[i].engineView->setEngineActive(i == index);
  }

  if (info.content) {
    pageStack_->setCurrentWidget(info.content);
    if (info.engineView) {
      info.engineView->setEngineActive(true);
      if (!info.isTor && info.url.isValid() && !info.url.isEmpty() && !isNewTabUrl(info.url) && info.url.scheme() != QLatin1String("dalinira")) {
        lastActiveWebUrl_ = info.url;
      }
      if (services_.songRecognition && webApp_ && isActiveWindow())
        services_.songRecognition->clearWebContextMetadata();
      if (services_.songRecognition && !webApp_ &&
          (!info.isTor && (!torService() ||
           torService()->guardQtService(info.isTor, dalinira::tor::TorQtService::SongRecognition)))) {
        QString cleanTitle = info.title.trimmed();
        if (cleanTitle.endsWith(QStringLiteral(" - YouTube"), Qt::CaseInsensitive)) cleanTitle.chop(10);
        const QStringList parts = cleanTitle.split(QStringLiteral(" - "));
        if (parts.size() >= 2) {
          services_.songRecognition->setWebContextMetadata(parts.mid(1).join(QStringLiteral(" - ")).trimmed(), parts.first().trimmed());
        } else {
          services_.songRecognition->setWebContextMetadata(cleanTitle, QString());
        }
      }
      updateOmniboxForCurrentTab(true);
      updateNavButtons();
      updateReloadStopButton(info.engineView->isLoading());
      setWindowTitle(windowTitleForPage(info.title));
      if (webApp_) {
        if (const auto *active = activeWebAppTab()) {
          lastActiveWebAppId_ = active->webApp->id;
          dalinira::webapp::WebAppQuickLauncherSettings::instance().setLastActiveAppId(lastActiveWebAppId_);
        }
        applyWebAppTaskbarIdentity();
      }
      updateWebAppTitleBar();
      applyWebAppQuickLauncherBehavior();
      info.engineView->setFocus();
      if (!info.isTor && services_.audioEffects) services_.audioEffects->applyToEngineView(info.engineView.data());
    } else {
      info.content->show();
      info.content->raise();
      info.content->update();
      info.content->setFocus(Qt::OtherFocusReason);
      updateReloadStopButton(false);
      omnibox_->setText(info.isTor ? QString() : QStringLiteral("dalinira://") + info.internalId);
      backBtn_->setEnabled(false);
      forwardBtn_->setEnabled(false);
    }
    updateExtensionAction();
  }

  updateOmniboxLeadingIcon();
  if (tiles_) tiles_->tabActivated(info.id);

  updateGeckoPermissionPrompt();

  updateBookmarkBarVisibility();

  dismissTranslateBubble();
  if (langPasswordInlineKey_) langPasswordInlineKey_->dismiss();
  if (langPasswordPopup_ && langPasswordPopup_->isVisible() &&
      langPasswordPopup_->mode() == LangPasswordPopup::Mode::QuickAutofill) {
    langPasswordPopup_->dismiss();
  }
  updateTranslateActionVisibility();
  if (!info.isTor && info.translator && info.translator->state() == PageTranslator::State::Detected && !info.translationOffered &&
      services_.profileService && services_.profileService->translateService() &&
      services_.profileService->translateService()->isEnabled()) {
    const QString offerKey = info.url.host().toLower() + QLatin1Char('|') +
        info.translator->sourceLanguage().toLower();
    if (!dismissedTranslationOffers_.contains(offerKey)) {
      info.translationOffered = true;
      dismissedTranslationOffers_.insert(offerKey);
      showTranslatePopup();
    }
  }

  if (services_.tabManager && !info.uuid.isNull()) {
    services_.tabManager->activate(info.uuid);
  }
  if (info.pendingLanguageReload) {
    // After activation has unfrozen the page (see retranslateUi).
    info.pendingLanguageReload = false;
    const QPointer<dalinira::engine::EngineView> engineView = info.engineView;
    QTimer::singleShot(0, this, [engineView] { reloadNewTabDocument(engineView); });
  }
  pageStack_->update();
  if (sidePanel_) sidePanel_->setActiveTab(index);
  updateSidePanelTabs();
  updateTorTabVisuals();
}

void BrowserWindow::moveTab(int fromIndex, int toIndex) {
  if (isMovingTab_) return;
  if (hoverCard_) hoverCard_->hideCard();
  if (fromIndex < 0 || fromIndex >= tabs_.size() ||
      toIndex < 0 || toIndex >= tabs_.size() || fromIndex == toIndex) {
    return;
  }

  isMovingTab_ = true;

  QWidget *movedContent = tabs_[fromIndex].content.data();
  tabs_.move(fromIndex, toIndex);

  // Keep the stack order identical to the tab model. Several internal-page
  // lookup paths intentionally translate a content widget back to a tab index.
  if (movedContent && pageStack_->indexOf(movedContent) >= 0) {
    pageStack_->removeWidget(movedContent);
    pageStack_->insertWidget(toIndex, movedContent);
  }

  if (tabStrip_ && fromIndex < tabStrip_->count() && toIndex < tabStrip_->count()) {
    if (tabStrip_->tabId(toIndex) != tabs_[toIndex].id) {
      tabStrip_->moveTab(fromIndex, toIndex);
    }
  }

  syncTabManagerOrder();

  isMovingTab_ = false;
  switchTab(toIndex);
}

void BrowserWindow::syncTabManagerOrder() {
  if (!services_.tabManager) return;
  QVector<TabManager::TabId> orderedIds;
  orderedIds.reserve(tabs_.size());
  for (const auto &tab : std::as_const(tabs_))
    if (!tab.isTransferProxy) orderedIds.push_back(tab.uuid);
  services_.tabManager->reorder(this, orderedIds);
}

bool BrowserWindow::transferSidePanelTabTo(uint64_t tabId,
                                           BrowserWindow *destination,
                                           int targetIndex) {
  // Vertical (side panel) tabs move like any tab: the Gecko host moves the
  // live page (tab-move-v1) to the destination's display.
  if (!destination || destination == this ||
      destination->services_.profileService != services_.profileService || !canMoveTabToAnotherWindow(tabId)) {
    return false;
  }
  return transferTabTo(tabId, destination, targetIndex);
}

bool BrowserWindow::canMoveTabToAnotherWindow(uint64_t tabId) const {
  const int index = findIndexByTabId(tabId);
  // Tor tabs remain isolated within their originating window/Tor session.
  if (index >= 0 && (tabs_[index].isTor || tabs_[index].webApp)) return false;
  // A drag's stand-in moves only with its drag (dragGeckoTransfer).
  if (index >= 0 && tabs_[index].isTransferProxy) return false;
  if (index < 0 || !tabs_[index].engineView ||
      tabs_[index].engineView->engineType() != dalinira::engine::EngineType::Gecko)
    return true;
  auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(tabs_[index].engineView.data());
  return gecko && gecko->canTransfer();
}

namespace {
// M3-B8 Phase 1e: the Gecko tab a drag gesture carries. The gesture moves a
// stand-in (proxy) through detached and target windows as it moves any tab;
// the live tab stays in its window until the drop, then moves once, confirmed
// by the Gecko host (BrowserWindow::startGeckoTransfer). One drag at a time.
struct GeckoDragTransfer {
  QPointer<BrowserWindow> source;   // the live tab's window
  uint64_t tabId = 0;               // the live tab
  QPointer<BrowserWindow> proxyWindow;
  uint64_t proxyId = 0;             // its stand-in there (0: none, the tab is home)
  bool sourceHidden = false;        // the source was the dragged window (its only tab)
};
std::optional<GeckoDragTransfer> s_geckoDrag;
}  // namespace

bool BrowserWindow::canDragTabToAnotherWindow(uint64_t tabId) const {
  const int index = findIndexByTabId(tabId);
  if (index < 0) return true;
  if (tabs_[index].isTor || tabs_[index].webApp) return false;
  // The stand-in of the drag in progress, before its drop.
  if (tabs_[index].isTransferProxy)
    return s_geckoDrag && s_geckoDrag->proxyId == tabId && s_geckoDrag->proxyWindow == this && !tabs_[index].transferPending;
  // A Gecko tab: carried by a stand-in, moved once on the drop.
  if (auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(tabs_[index].engineView.data()))
    return gecko->canTransfer() && pendingTransfers_ == 0 && (!s_geckoDrag || s_geckoDrag->tabId == tabId);
  return canMoveTabToAnotherWindow(tabId);
}

bool BrowserWindow::transferTabTo(uint64_t tabId, BrowserWindow *destination, int targetIndex) {
  if (!destination || destination == this || destination->webApp_ ||
      destination->services_.profileService != services_.profileService) return false;
  if (webApp_) {
    const int index = findIndexByTabId(tabId);
    if (index < 0 || tabs_[index].webApp) return false;
  }
  // During a drag gesture a Gecko tab (or its stand-in) never moves at once.
  if (dalinira::desktop_tabs::TabDragController::instance().session().isActive()) {
    int index = findIndexByTabId(tabId);
    // The gesture keeps naming the live tab while detached; in the window
    // holding its stand-in, that is the stand-in (never the current-tab
    // fallback below).
    if (index < 0 && s_geckoDrag && s_geckoDrag->tabId == tabId && s_geckoDrag->proxyWindow == this)
      index = findIndexByTabId(s_geckoDrag->proxyId);
    if (index >= 0 && (tabs_[index].isTransferProxy ||
                       (tabs_[index].engineView &&
                        tabs_[index].engineView->engineType() == dalinira::engine::EngineType::Gecko)))
      return dragGeckoTransfer(index, destination, targetIndex);
  }
  if (!canMoveTabToAnotherWindow(tabId)) return false;

  int sourceIndex = findIndexByTabId(tabId);
  if (sourceIndex < 0) {
    const auto &session = dalinira::desktop_tabs::TabDragController::instance().session();
    if (session.isActive() && session.sourceWindow() == this) {
      sourceIndex = session.sourceTabIndex();
    }
  }
  if (sourceIndex < 0 && tabStrip_) {
    sourceIndex = tabStrip_->currentIndex();
  }
  if (sourceIndex < 0 || sourceIndex >= tabs_.size()) return false;

  // Validate the resolved tab too: a stale drag ID can use the controller or
  // current-index fallback above. A Gecko tab moves only by its own ID, never
  // during a drag gesture (a drag needs the move at once), and only after the
  // host confirmed it.
  if (tabs_[sourceIndex].engineView &&
      tabs_[sourceIndex].engineView->engineType() == dalinira::engine::EngineType::Gecko) {
    if (tabs_[sourceIndex].id != tabId) return false;
    return startGeckoTransfer(sourceIndex, destination, targetIndex);
  }
  return moveTabTo(sourceIndex, destination, targetIndex);
}

bool BrowserWindow::startGeckoTransfer(int sourceIndex, BrowserWindow *destination, int targetIndex, uint64_t proxyId) {
  auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(tabs_[sourceIndex].engineView.data());
  if (!gecko || !gecko->canTransfer()) return false;
  const uint64_t tabId = tabs_[sourceIndex].id;
  // Both windows wait for it: neither closes before the move settled.
  ++pendingTransfers_;
  ++destination->pendingTransfers_;
  const QPointer<BrowserWindow> source(this), target(destination);
  const QPointer<dalinira::engine::GeckoEngineView> view(gecko);
  const auto completed = [source, target, view, tabId, targetIndex, proxyId](bool moved, const QString &code) {
    const auto settle = [source, target] {
      if (source) source->endTabTransfer();
      if (target) target->endTabTransfer();
    };
    const int index = source ? source->findIndexByTabId(tabId) : -1;
    if (moved && source && target && view && index >= 0 && source->tabs_[index].engineView == view) {
      // The drop's stand-in gives its place to the live tab.
      int at = targetIndex;
      if (proxyId) {
        const int proxy = target->findIndexByTabId(proxyId);
        if (proxy >= 0) {
          target->takeTransferProxy(proxy);
          at = proxy;
        }
      }
      source->moveTabTo(index, target, at);
      // An emptied former drag shell would only hide (moveTabTo); with Gecko
      // it would keep its display window open: it closes (guarded) instead.
      if (source->tabs_.isEmpty() && source->isCaptureShell_) source->close();
      settle();
      return;
    }
    if (proxyId && target) target->dropTransferProxy(proxyId);
    // The dragged window of a moving only tab comes back with it.
    if (!moved && source && !source->isVisible() && !source->tabs_.isEmpty()) {
      source->show();
      source->raise();
    }
    if (moved && view && source && index >= 0 && source->tabs_[index].engineView == view) {
      // The destination window went away meanwhile: the page goes back to
      // the window that still shows it (never left in a display nobody shows).
      qWarning() << "Gecko tab moved to a window that is gone; moving it back";
      view->moveToWindow(source, [](bool back, const QString &why) {
        if (!back) qWarning() << "the Gecko tab could not move back:" << why;
      });
    } else if (!moved) {
      qWarning() << "Gecko tab move refused:" << code;
      // A window opened only for this tab (detach) does not stay empty.
      if (target && target->tabs_.isEmpty() && !target->isCaptureShell_) target->close();
    }
    settle();
  };
  const auto uuid = tabs_[sourceIndex].uuid;
  const QPointer<dalinira::TabPerformanceManager> performance = services_.tabManager ? services_.tabManager->performanceManager() : nullptr;
  if (performance && (performance->isTabDiscarded(uuid) || performance->isTabFrozen(uuid) || performance->canWakeNow(uuid))) {
    // The native move preserves a live document. Let the shared memory saver
    // own Wake (including its metadata/statistics), then bind the move to the
    // restored document after loading. Do not send the discarded identity.
    auto *waiting = new QTimer(this);
    waiting->setInterval(50);
    const auto preparing = std::make_shared<bool>(true);
    const auto stopWaiting = [waiting, preparing] {
      if (!*preparing) return false;
      *preparing = false;
      waiting->stop();
      waiting->deleteLater();
      return true;
    };
    const auto fail = [stopWaiting, completed](const QString &code) {
      if (stopWaiting()) completed(false, code);
    };
    connect(this, &QObject::destroyed, waiting, [fail] { fail(QStringLiteral("source-gone")); });
    connect(destination, &QObject::destroyed, waiting, [fail] { fail(QStringLiteral("destination-gone")); });
    connect(performance.data(), &dalinira::TabPerformanceManager::tabLifecycleTransitionFailed, waiting,
            [uuid, fail](auto id, dalinira::TabLifecycleState state) {
      if (id == uuid && state == dalinira::TabLifecycleState::Active) fail(QStringLiteral("restore-refused"));
    });
    const auto started = dalinira::TabPerformanceManager::currentMonotonicMs();
    connect(waiting, &QTimer::timeout, waiting, [source, target, view, performance, uuid, tabId, started, stopWaiting, fail, completed] {
      const int index = source ? source->findIndexByTabId(tabId) : -1;
      if (!source || !target || !view || !performance || index < 0 || source->tabs_[index].engineView != view || source->tabs_[index].uuid != uuid) {
        fail(QStringLiteral("source-gone")); return;
      }
      if (dalinira::TabPerformanceManager::currentMonotonicMs() - started >= 10000) {
        fail(QStringLiteral("restore-timeout")); return;
      }
      if (performance->isTabDiscarded(uuid) || performance->isTabFrozen(uuid) ||
          view->lifecycleState() != dalinira::TabLifecycleState::Active || view->isLoading()) return;
      if (stopWaiting()) view->moveToWindow(target, completed);
    });
    if (performance->canWakeNow(uuid) && !performance->wakeTab(uuid)) {
      fail(QStringLiteral("restore-refused"));
    } else if (*preparing) {
      waiting->start();
    }
  } else {
    gecko->moveToWindow(destination, completed);
  }
  return true;
}

bool BrowserWindow::dragGeckoTransfer(int index, BrowserWindow *destination, int targetIndex) {
  const BrowserTabInfo tab = tabs_[index];
  if (tab.isTransferProxy) {
    // The stand-in moves on with the gesture.
    if (!s_geckoDrag || s_geckoDrag->proxyId != tab.id || s_geckoDrag->proxyWindow != this || tab.transferPending) return false;
    BrowserWindow *source = s_geckoDrag->source;
    if (!source) return false;
    takeTransferProxy(index);
    s_geckoDrag->proxyWindow = nullptr;
    s_geckoDrag->proxyId = 0;
    if (destination == source) {
      // Home again: the live tab never left; it takes the gesture's position.
      const int live = source->findIndexByTabId(s_geckoDrag->tabId);
      if (live < 0) return false;
      const int at = std::clamp(targetIndex, 0, static_cast<int>(source->tabs_.size()) - 1);
      if (at != live) source->moveTab(live, at);
      source->switchTab(source->findIndexByTabId(s_geckoDrag->tabId));
      if (s_geckoDrag->sourceHidden) {
        s_geckoDrag->sourceHidden = false;
        source->show();
      }
      return true;
    }
    s_geckoDrag->proxyWindow = destination;
    s_geckoDrag->proxyId = destination->insertTransferProxy(tab, targetIndex);
    return true;
  }
  // The live tab, in its window: a stand-in goes instead.
  auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(tab.engineView.data());
  if (!gecko || !gecko->canTransfer() || pendingTransfers_ > 0) return false;
  if (s_geckoDrag && (s_geckoDrag->tabId != tab.id || s_geckoDrag->source != this || s_geckoDrag->proxyId)) return false;
  if (!s_geckoDrag) s_geckoDrag = GeckoDragTransfer{this, tab.id, nullptr, 0, false};
  s_geckoDrag->proxyWindow = destination;
  s_geckoDrag->proxyId = destination->insertTransferProxy(tab, targetIndex);
  // The gesture was dragging this window itself (its only tab): it steps
  // aside while the stand-in is elsewhere, and comes back if the tab does.
  const auto &session = dalinira::desktop_tabs::TabDragController::instance().session();
  if (session.isMovingLastTab() && session.currentWindow() == this && isVisible()) {
    s_geckoDrag->sourceHidden = true;
    hide();
  }
  return true;
}

uint64_t BrowserWindow::insertTransferProxy(const BrowserTabInfo &from, int index) {
  BrowserTabInfo proxy;
  proxy.id = s_tabIdSequence.fetch_add(1);
  proxy.title = from.title;
  proxy.url = from.url;
  proxy.icon = from.icon.isNull() ? BrowserIcons::appIcon() : from.icon;
  proxy.isPinned = from.isPinned;
  proxy.isInternal = true;
  proxy.internalId = QStringLiteral("gecko-transfer-proxy");
  proxy.isTransferProxy = true;
  // An empty page area, as a Gecko page before it is shown.
  auto *page = new QWidget(pageStack_);
  page->setAutoFillBackground(true);
  QPalette palette = page->palette();
  palette.setColor(QPalette::Window, QColor(18, 24, 32));
  page->setPalette(palette);
  proxy.content = page;
  const int at = std::clamp(index, 0, static_cast<int>(tabs_.size()));
  tabs_.insert(at, proxy);
  pageStack_->insertWidget(at, page);
  tabStrip_->insertTab(at, proxy.id, proxy.title, proxy.icon, proxy.isPinned);
  updateSidePanelTabs();
  switchTab(at);
  return proxy.id;
}

BrowserTabInfo BrowserWindow::takeTransferProxy(int index) {
  BrowserTabInfo proxy = tabs_.takeAt(index);
  if (tiles_) tiles_->tabLeft(proxy.id);
  if (proxy.content) {
    pageStack_->removeWidget(proxy.content);
    proxy.content->deleteLater();
  }
  tabStrip_->removeTab(index);
  updateSidePanelTabs();
  if (!tabs_.isEmpty()) switchTab(std::clamp(index, 0, static_cast<int>(tabs_.size()) - 1));
  return proxy;
}

void BrowserWindow::dropTransferProxy(uint64_t proxyId) {
  const int index = findIndexByTabId(proxyId);
  if (index < 0 || !tabs_[index].isTransferProxy) return;
  takeTransferProxy(index);
  if (tabs_.isEmpty()) close();
}

// The gesture ended. Cancelled: it already brought the stand-in home (the
// controller's transfer back); anything left of it goes. Dropped in another
// window: the live tab's one move starts; its stand-in waits there for it.
void BrowserWindow::finishGeckoDrag(bool completed) {
  if (!s_geckoDrag) return;
  const GeckoDragTransfer drag = *s_geckoDrag;
  s_geckoDrag.reset();
  BrowserWindow *source = drag.source;
  BrowserWindow *target = drag.proxyWindow;
  const int proxy = target && drag.proxyId ? target->findIndexByTabId(drag.proxyId) : -1;
  const auto restore = [&] {
    if (proxy >= 0 && target) target->dropTransferProxy(drag.proxyId);
    if (source && drag.sourceHidden) {
      source->show();
      source->raise();
    }
  };
  if (!completed || !source || !target || proxy < 0) {
    restore();
    return;
  }
  const int live = source->findIndexByTabId(drag.tabId);
  target->tabs_[proxy].transferPending = true;
  if (live < 0 || !source->startGeckoTransfer(live, target, proxy, drag.proxyId)) {
    target->tabs_[proxy].transferPending = false;
    restore();
  }
}

void BrowserWindow::installTabDragDelegates() {
  auto &dragController = dalinira::desktop_tabs::TabDragController::instance();

  dragController.setDetachedWindowFactory(
      [](QWidget *originWin, uint64_t tabId) -> QWidget * {
        auto *origin = dynamic_cast<BrowserWindow *>(originWin);
        // No window for a tab that cannot move: the drag stays in the strip.
        if (!origin || !origin->canDragTabToAnotherWindow(tabId)) return nullptr;
        auto *captureShell = new BrowserWindow(origin->services(), /*isCaptureShell=*/true);
        return captureShell;
      });

  dragController.setDetachTransferDelegate(
      [](QWidget *destWin, QWidget *originWin, uint64_t tabId, int targetIndex) -> bool {
        auto *origin = dynamic_cast<BrowserWindow *>(originWin);
        auto *dest   = dynamic_cast<BrowserWindow *>(destWin);
        if (!origin || !dest) return false;
        return origin->transferTabTo(tabId, dest, targetIndex);
      });

  dragController.setTabTransferDelegate(
      [](QWidget *fromWin, QWidget *toWin, uint64_t tabId, int targetIndex) -> bool {
        auto *source = dynamic_cast<BrowserWindow *>(fromWin);
        auto *dest   = dynamic_cast<BrowserWindow *>(toWin);
        if (!source || !dest) return false;
        return source->transferTabTo(tabId, dest, targetIndex);
      });

  dragController.setTabMoveDelegate(
      [](QWidget *win, int fromIndex, int toIndex) {
        auto *bw = dynamic_cast<BrowserWindow *>(win);
        if (!bw) return;
        bw->moveTab(fromIndex, toIndex);
      });

  // A Gecko tab's drag ends with its one live move (or none).
  static bool finishConnected = false;
  if (!finishConnected) {
    finishConnected = true;
    QObject::connect(&dragController, &dalinira::desktop_tabs::TabDragController::dragFinished, qApp,
                     [](dalinira::desktop_tabs::EndDragReason reason) {
      finishGeckoDrag(reason == dalinira::desktop_tabs::EndDragReason::Completed);
    });
  }
}

void BrowserWindow::endTabTransfer() {
  if (pendingTransfers_ > 0) --pendingTransfers_;
  if (!pendingTransfers_ && closeAfterTransfers_) {
    closeAfterTransfers_ = false;
    QTimer::singleShot(0, this, [window = QPointer<BrowserWindow>(this)] { if (window) window->close(); });
  }
}

bool BrowserWindow::moveTabTo(int sourceIndex, BrowserWindow *destination, int targetIndex) {
  if (!destination || sourceIndex < 0 || sourceIndex >= tabs_.size()) return false;
  if (tabs_[sourceIndex].isTor) return false;
  const auto *activePlatform = activeWebAppTab();
  const uint64_t activePlatformId = activePlatform ? activePlatform->id : 0;
  if (auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(tabs_[sourceIndex].engineView.data())) {
    const uint64_t movingId = tabs_[sourceIndex].id;
    // Disconnect the window-owned policy and UI handlers below. The
    // destination wires them again in this same turn.
    if (auto *controller = gecko->findChild<GeckoNewTabController *>(QString(), Qt::FindDirectChildrenOnly))
      controller->setWindow(destination);
    // The host refuses a move while a permission request waits; nothing of
    // this tab may stay in this window's queue either.
    geckoPermissionQueue_.removeIf([movingId](const GeckoPermissionRequest &r) { return r.tabId == movingId; });
    if (activeGeckoPermission_ && activeGeckoPermission_->tabId == movingId) {
      activeGeckoPermission_.reset();
      hidePermissionPrompts();
    }
    // Visit permissions belong to the tab, whichever window shows it.
    for (auto it = tabSessionGrants_.begin(); it != tabSessionGrants_.end();) {
      if (it->tabId == movingId) {
        destination->tabSessionGrants_.insert(*it);
        it = tabSessionGrants_.erase(it);
      } else {
        ++it;
      }
    }
  }

  BrowserTabInfo info = tabs_.takeAt(sourceIndex);
  if (tiles_) tiles_->tabLeft(info.id);
  if (info.groupId.has_value() && groupModel_) {
    const QUuid oldGid = *info.groupId;
    groupModel_->removeTabFromGroup(info.id);
    if (groupModel_->groupTabCount(oldGid) == 0) {
      groupModel_->removeGroup(oldGid);
    }
    info.groupId = std::nullopt; // Single detached tab leaves old group
  }
  if (info.content) {
    info.content->disconnect(this);
    pageStack_->removeWidget(info.content);
  }
  tabStrip_->removeTab(sourceIndex);

  // The destination window owns the tab from now on (sleep policy, active
  // tab, internal-page lookups are per window).
  if (services_.tabManager && !info.uuid.isNull())
    services_.tabManager->transfer(info.uuid, destination, false);
  destination->adoptTab(info, targetIndex);

  if (tabs_.isEmpty()) {
    if (!isCaptureShell_) {
      close();
    } else {
      hide();
    }
  } else {
    const int previousIndex = activePlatformId ? findIndexByTabId(activePlatformId) : -1;
    const int newIdx = previousIndex >= 0 ? previousIndex
        : std::clamp(sourceIndex, 0, static_cast<int>(tabs_.size()) - 1);
    switchTab(newIdx);
  }

  return true;
}

void BrowserWindow::adoptTab(BrowserTabInfo info, int targetIndex) {
  const int idx = (targetIndex >= 0 && targetIndex <= tabs_.size())
      ? targetIndex : tabs_.size();

  if (info.icon.isNull()) {
    info.icon = BrowserIcons::appIcon();
  }
  // A tab moved in joins this window's active workspace.
  info.workspaceId = activeWorkspace();

  tabs_.insert(idx, info);
  if (info.content) {
    info.content->setParent(pageStack_);
    pageStack_->insertWidget(idx, info.content);
    if (info.engineView) wireEngineViewSignals(info.engineView.data(), info.id);
  }

  tabStrip_->insertTab(idx, info.id, info.title, info.icon, info.isPinned);
  applyContainerMark(idx);
  if (info.isTor) tabStrip_->setTabTor(idx, true);
  syncTabManagerOrder();
  if (info.groupId.has_value() && groupModel_ && groupModel_->hasGroup(*info.groupId)) {
    groupModel_->setTabGroup(info.id, *info.groupId);
  }
  switchTab(idx);
  if (!isVisible()) show();
  raise();
}

int BrowserWindow::indexOfEngineView(const dalinira::engine::EngineView *view) const {
  for (int i = 0; i < tabs_.size(); ++i) {
    if (view && tabs_[i].engineView == view) return i;
  }
  return -1;
}

int BrowserWindow::findIndexByTabId(uint64_t tabId) const {
  for (int i = 0; i < tabs_.size(); ++i) {
    if (tabs_[i].id == tabId) return i;
  }
  return -1;
}

uint64_t BrowserWindow::findTabIdByIndex(int index) const {
  if (index >= 0 && index < tabs_.size()) {
    return tabs_[index].id;
  }
  return 0;
}

dalinira::layout::LiveGlass::Source BrowserWindow::liveGlassSource(int slot) const {
  return [stack = QPointer<QStackedWidget>(pageStack_), slot](const QRect &globalRect,
                                                             QRect *sampleGlobal) -> QImage {
    if (sampleGlobal) *sampleGlobal = QRect();
    if (!stack) return {};
    QImage best;
    for (auto *view : stack->findChildren<dalinira::engine::EngineView *>()) {
      QRect local;
      if (view->isVisible() && !globalRect.isEmpty())
        local = QRect(view->mapFromGlobal(globalRect.topLeft()), globalRect.size()).intersected(view->rect());
      view->setBackdropSampleRect(slot, local);
      if (local.isEmpty() || !best.isNull()) continue;
      QRect shown;
      const QImage sample = view->backdropSample(slot, &shown);
      if (sample.isNull() || shown.isEmpty()) continue;
      best = sample;
      if (sampleGlobal) *sampleGlobal = QRect(view->mapToGlobal(shown.topLeft()), shown.size());
    }
    return best;
  };
}

dalinira::engine::EngineView *BrowserWindow::currentEngineView() const {
  const int idx = tabStrip_ ? tabStrip_->currentIndex() : -1;
  if (idx >= 0 && idx < tabs_.size() && tabs_[idx].engineView) {
    return tabs_[idx].engineView.data();
  }
  return nullptr;
}

bool BrowserWindow::currentEngineSupports(dalinira::engine::EngineCapability capability) const {
  using dalinira::engine::EngineBackend;
  using dalinira::engine::EngineType;
  if (isActiveTabTor()) {
    return currentEngineView() && (capability == dalinira::engine::EngineCapability::Navigation ||
                                    capability == dalinira::engine::EngineCapability::History ||
                                    capability == dalinira::engine::EngineCapability::Popups);
  }
  const dalinira::engine::EngineView *engineView = currentEngineView();
  // Without a tab, this window's workspace engine.
  const EngineType type = engineView ? engineView->engineType() : currentWorkspaceEngine_;
  EngineBackend *backend = EngineBackend::backendForType(type);
  if (!backend) {
    EngineBackend *selected = EngineBackend::instance();
    if (selected && selected->engineType() == type) backend = selected;
  }
  // No engine backend (a test window without one): nothing is supported.
  return backend && backend->supportsCapability(capability);
}

void BrowserWindow::enableForEngine(QAction *action, dalinira::engine::EngineCapability capability,
                                    bool enabled) const {
  if (!action) return;
  if (currentEngineSupports(capability)) {
    action->setEnabled(enabled);
    return;
  }
  action->setEnabled(false);
  action->setToolTip(I18n::text(QStringLiteral("common.unavailable_engine")));
}

dalinira::engine::EngineCapability BrowserWindow::savePageCapability() const {
  using dalinira::engine::EngineCapability;
  return currentEngineSupports(EngineCapability::PageSave) ? EngineCapability::PageSave : EngineCapability::PrintToPdf;
}

QUrl BrowserWindow::currentTabUrl() const {
  if (auto *ev = currentEngineView()) return ev->url();
  const int idx = tabStrip_ ? tabStrip_->currentIndex() : -1;
  if (idx >= 0 && idx < tabs_.size()) return tabs_[idx].url;
  return QUrl{};
}

QString BrowserWindow::currentTabTitle() const {
  if (auto *ev = currentEngineView()) return ev->title();
  const int idx = tabStrip_ ? tabStrip_->currentIndex() : -1;
  if (idx >= 0 && idx < tabs_.size()) return tabs_[idx].title;
  return QString{};
}

bool BrowserWindow::currentTabAudible() const {
  if (auto *ev = currentEngineView()) return ev->isAudible();
  return false;
}

QUrl BrowserWindow::currentActiveWebUrl() const {
  if (isActiveTabTor()) return {};
  const QUrl tabUrl = currentTabUrl();
  if (webApp_) {
    return activeWebAppTab() && (tabUrl.scheme() == QLatin1String("https") || tabUrl.scheme() == QLatin1String("http"))
        ? tabUrl : QUrl();
  }
  if (!tabUrl.isEmpty() && !isNewTabUrl(tabUrl) && tabUrl.scheme() != QLatin1String("dalinira")) {
    return tabUrl;
  }
  return lastActiveWebUrl_;
}

// A page closed its own window (window.close() in a popup). The engine only
// allows it for windows a script opened. The last tab closes the window.
void BrowserWindow::closeTabForWindowClose(uint64_t tabId) {
  const int idx = findIndexByTabId(tabId);
  if (idx < 0) return;
  if (tabs_.size() > 1) closeTab(idx);
  else close();
}

void BrowserWindow::onEngineFaviconLoaded(const QUrl &pageUrl, const QIcon &icon) {
  if (services_.profileService && !icon.isNull()) {
    cacheNewTabFavicon(services_.profileService, pageUrl, icon);
    syncNewTabViews();
    updateBookmarkIconsForUrl(pageUrl, icon);
    if (langPasswordPopup_ && langPasswordPopup_->isVisible()) {
      const QString origin = CredentialVaultManager::canonicalHttpsOrigin(pageUrl);
      if (!origin.isEmpty()) langPasswordPopup_->updateSiteIcon(origin, icon);
    }
  }
}

void BrowserWindow::syncNewTabViews() {
  if (!services_.profileService) return;
  const auto makeTopSitesScript = [&](const QString &engine) {
    return newTabTopSitesUpdateScript(collectNewTabFrequentSites(services_.profileService, 6, engine),
                                      collectNewTabBookmarks(services_.profileService, 6, engine));
  };
  // An engine view's New Tab shows its own engine's workspace data, by engine
  // key, made when one of its pages needs it.
  QHash<QString, QString> engineViewTopSitesScripts;
  const QString downloadCountScript = newTabDownloadCountScript(totalDownloadCount());
  const bool showDownloads = storedNewTabCardSettings().showDownloads;
  const QString cardSettingsScript = newTabCardSettingsUpdateScript(showDownloads);

  const auto makeAppearanceScript = [&](const QString &engine) {
    QJsonArray customShortcuts;
    for (const auto &value : dalinira::newtab::shortcuts::load()) {
      auto entry = value.toObject();
      requestNewTabShortcutFavicon(services_.profileService, QUrl(entry.value(QStringLiteral("url")).toString()), this, [this] { syncNewTabViews(); });
      entry.insert(QStringLiteral("icon"), newTabFaviconUrl(services_.profileService, QUrl(entry.value(QStringLiteral("url")).toString())));
      customShortcuts.append(entry);
    }
    QJsonObject appearanceConfig{
        {QStringLiteral("topSitesSource"), dalinira::newtab::shortcuts::source()},
        {QStringLiteral("customShortcuts"), customShortcuts},
        {QStringLiteral("visible"), dalinira::ui_profile::getVisualValue(QStringLiteral("browser/showFrequentSites"), true).toBool()},
        {QStringLiteral("panelOpacity"), dalinira::ui_profile::getVisualValue(QStringLiteral("browser/frequentSitesPanelOpacity"), 72).toInt()},
        {QStringLiteral("iconOpacity"), dalinira::ui_profile::getVisualValue(QStringLiteral("browser/frequentSitesIconOpacity"), 82).toInt()},
        {QStringLiteral("hiddenSites"), QJsonArray::fromStringList(services_.profileService->hiddenFrequentSites(engine))},
        {QStringLiteral("showDownloadsCard"), showDownloads},
    };
    if (!dalinira::ui_profile::getVisualValue(QStringLiteral("browser/topSitesSource")).isValid())
      appearanceConfig.remove(QStringLiteral("topSitesSource"));
    // The drawer's own settings (theme, dim, clock, search box), kept by DaliNira.
    const QJsonObject drawer = storedNewTabVisualSettings();
    for (auto it = drawer.begin(); it != drawer.end(); ++it) appearanceConfig.insert(it.key(), it.value());
    if (dalinira::ui_profile::getVisualValue(
            QStringLiteral("browser/backgroundPreferenceSet"), false).toBool()) {
      appearanceConfig.insert(QStringLiteral("backgroundVisible"), dalinira::ui_profile::getVisualValue(
          QStringLiteral("browser/backgroundVisible"), false).toBool());
      appearanceConfig.insert(QStringLiteral("backgroundSource"), dalinira::ui_profile::getVisualValue(
          QStringLiteral("browser/backgroundSource"), QStringLiteral("builtin")).toString());
    }
    const QString appearanceJson = QString::fromUtf8(QJsonDocument(appearanceConfig).toJson(QJsonDocument::Compact));
    return QStringLiteral(
        "window.daliniraFrequentSiteConfig=%1;"
        "if(typeof window.applyFrequentConfig==='function')window.applyFrequentConfig();").arg(appearanceJson);
  };
  QHash<QString, QString> engineViewAppearanceScripts;

  auto *backgroundStore = services_.profileService->newTabBackgroundStore();
  const bool backgroundAvailable = backgroundStore && backgroundStore->hasValidManagedImage();
  const QFileInfo backgroundInfo(backgroundStore ? backgroundStore->managedImagePath() : QString{});
  const quint64 backgroundRevision = backgroundAvailable
      ? static_cast<quint64>(backgroundInfo.lastModified().toMSecsSinceEpoch())
          ^ static_cast<quint64>(backgroundInfo.size())
      : 0;
  const QString backgroundScript = newTabBackgroundStateUpdateScript(backgroundAvailable, backgroundRevision);

  for (const BrowserTabInfo &tab : std::as_const(tabs_)) {
    if (tab.engineView && isNewTabUrl(tab.engineView->url())) {
      if (auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(tab.engineView)) {
        if (auto *controller = gecko->findChild<GeckoNewTabController *>(QString(), Qt::FindDirectChildrenOnly))
          controller->refreshNow();
        continue;
      }
      const QString engine = dalinira::engine::engineKey(tab.engineView->engineType());
      if (!engineViewTopSitesScripts.contains(engine)) {
        engineViewTopSitesScripts.insert(engine, makeTopSitesScript(engine));
        engineViewAppearanceScripts.insert(engine, makeAppearanceScript(engine));
      }
      tab.engineView->runJavaScript(engineViewTopSitesScripts.value(engine));
      tab.engineView->runJavaScript(downloadCountScript);
      tab.engineView->runJavaScript(cardSettingsScript);
      tab.engineView->runJavaScript(engineViewAppearanceScripts.value(engine));
      tab.engineView->runJavaScript(backgroundScript);
      const bool enabled = services_.profileService->searchSuggestions()->isEnabled() && !isIncognito();
      tab.engineView->runJavaScript(QStringLiteral(
          "if(window.daliniraSuggestionConsent)window.daliniraSuggestionConsent(%1,%2);")
          .arg(enabled ? QStringLiteral("true") : QStringLiteral("false"),
               isIncognito() ? QStringLiteral("false") : QStringLiteral("true")));
    }
  }
  scheduleSidePanelBackdrop();
}

void BrowserWindow::handleFrequentSitesCommand(const QString &op, const QUrl &url, const QString &engine, const QString &name, const QString &original) {
  if (!services_.profileService || isIncognito()) return;
  if (op == QLatin1String("add-shortcut")) {
    if (!dalinira::newtab::shortcuts::add(name, url.toString())) return;
    syncNewTabViews();
  } else if (op == QLatin1String("edit-shortcut")) {
    if (!dalinira::newtab::shortcuts::edit(original, name, url.toString())) return;
    syncNewTabViews();
  } else if (op == QLatin1String("remove-shortcut")) {
    dalinira::newtab::shortcuts::remove(url);
    syncNewTabViews();
  } else if (op == QLatin1String("set-source")) {
    if (!QStringList{QStringLiteral("frequent"), QStringLiteral("bookmarks"), QStringLiteral("custom")}.contains(name)) return;
    dalinira::ui_profile::setVisualValue(QStringLiteral("browser/topSitesSource"), name);
    syncNewTabViews();
  } else if (op == QLatin1String("set-visible")) {
    if (name != QLatin1String("1") && name != QLatin1String("0")) return;
    dalinira::ui_profile::setVisualValue(QStringLiteral("browser/showFrequentSites"), name == QLatin1String("1"));
    syncNewTabViews();
  } else if (op == QLatin1String("hide")) {
    services_.profileService->hideFrequentSite(url, engine);
    syncNewTabViews();
  } else if (op == QLatin1String("restore")) {
    services_.profileService->restoreHiddenFrequentSites(engine);
    syncNewTabViews();
  } else if (op == QLatin1String("remove-bookmark") || op == QLatin1String("remove-quick-access")) {
    services_.profileService->removeQuickAccess(url, engine);
    syncNewTabViews();
  }
}

void BrowserWindow::handleEngineInternalNavigation(dalinira::engine::EngineView *sourceView,
                                                   const QUrl &url) {
  if (!sourceView || url.scheme() != QLatin1String("dalinira")) return;

  const QString host = url.host().toLower();
  if (host == QLatin1String("audio-effects")) { showAudioEffects(); return; }
  if (host == QLatin1String("eq-presets")) { showEqPresetBrowser(); return; }
  if (host == QLatin1String("downloads")) { showMediaDownloads(); return; }
  if (host == QLatin1String("settings")) { showSettings(); return; }
  if (host == QLatin1String("extensions") || host == QLatin1String("addons")) { showExtensions(); return; }
  if (host == QLatin1String("archive")) { showArchive(); return; }
  if (host == QLatin1String("lang-password") || host == QLatin1String("passwords")) { showPasswords(); return; }
  if (host == QLatin1String("blocker")) { showSettings(SettingsPage::Category::Privacy); return; }

  if (currentEngineView() != sourceView || !isNewTabUrl(sourceView->url())) return;

  const QUrlQuery query(url);
  if (host == QLatin1String("search-engine")) {
    const QString engine = query.queryItemValue(QStringLiteral("engine"));
    if (QStringList{QStringLiteral("Google"), QStringLiteral("DuckDuckGo"),
                    QStringLiteral("Startpage"), QStringLiteral("Mojeek")}.contains(engine))
      setSearchEngine(engine);
    return;
  }
  if (host == QLatin1String("card-settings")) {
    const bool downloads = query.queryItemValue(QStringLiteral("downloads")) == QLatin1String("1");
    storeNewTabCardSettings({downloads});
    syncNewTabViews();
    return;
  }
  if (host == QLatin1String("newtab-settings")) {
    if (storeNewTabVisualSetting(query.queryItemValue(QStringLiteral("key")), query.queryItemValue(QStringLiteral("value"))))
      syncNewTabViews();
    return;
  }
  if (host == QLatin1String("suggest")) {
    handleEngineSuggestCommand(sourceView, url);
    return;
  }
  if (host == QLatin1String("frequent-sites")) {
    const QString op = query.queryItemValue(QStringLiteral("op"));
    const QString targetUrlStr = query.queryItemValue(QStringLiteral("url"), QUrl::FullyDecoded);
    handleFrequentSitesCommand(op, QUrl(targetUrlStr), dalinira::engine::engineKey(sourceView->engineType()),
        query.queryItemValue(QStringLiteral("name"), QUrl::FullyDecoded),
        query.queryItemValue(QStringLiteral("original"), QUrl::FullyDecoded));
    return;
  }
  if (host == QLatin1String("background-preference")) {
    const QString source = query.queryItemValue(QStringLiteral("source"));
    static const QStringList allowedSources{
        QStringLiteral("builtin"), QStringLiteral("custom"), QStringLiteral("solid-indigo"),
        QStringLiteral("solid-magenta"), QStringLiteral("solid-teal"), QStringLiteral("solid-ember"),
        QStringLiteral("gradient-violet"), QStringLiteral("gradient-aurora"),
        QStringLiteral("gradient-ocean"), QStringLiteral("gradient-sunset")};
    if (!allowedSources.contains(source)) return;
    dalinira::ui_profile::setVisualValue(QStringLiteral("browser/backgroundSource"), source);
    dalinira::ui_profile::setVisualValue(QStringLiteral("browser/backgroundVisible"),
                                         query.queryItemValue(QStringLiteral("visible")) == QLatin1String("1"));
    dalinira::ui_profile::setVisualValue(QStringLiteral("browser/backgroundPreferenceSet"), true);
    if (query.hasQueryItem(QStringLiteral("theme")))  // a chosen background shows with Flow
      storeNewTabVisualSetting(QStringLiteral("theme"), query.queryItemValue(QStringLiteral("theme")));
    syncNewTabViews();
    return;
  }
  if (host == QLatin1String("newtab-background")) {
    const QString command = query.queryItemValue(QStringLiteral("op"));
    if (command == QLatin1String("pick") || command == QLatin1String("remove"))
      handleEngineNewTabBackgroundCommand(sourceView, command);
  }
}

void BrowserWindow::handleEngineNewTabBackgroundCommand(dalinira::engine::EngineView *sourceView,
                                                        const QString &command) {
  if (!sourceView || currentEngineView() != sourceView || !isNewTabUrl(sourceView->url()) ||
      isIncognito() || !services_.profileService) return;
  auto *store = services_.profileService->newTabBackgroundStore();
  if (!store) return;

  bool ok = false;
  bool selectCustom = false;
  QString message;
  if (command == QLatin1String("pick")) {
    const QString selectedPath = QFileDialog::getOpenFileName(
        this, I18n::text(QStringLiteral("newtab.choose_background")),
        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
        I18n::text(QStringLiteral("newtab.image_filter")));
    if (selectedPath.isEmpty()) {
      sourceView->runJavaScript(QStringLiteral(
          "if(window.daliniraBackgroundCancelled)window.daliniraBackgroundCancelled();"));
      return;
    }
    const auto result = store->importImage(selectedPath);
    ok = result.ok();
    selectCustom = ok;
    message = ok ? I18n::text(QStringLiteral("newtab.background_applied")) : result.message;
  } else if (command == QLatin1String("remove")) {
    ok = store->removeManagedImage();
    message = ok ? I18n::text(QStringLiteral("newtab.background_removed")) : I18n::text(QStringLiteral("newtab.background_remove_failed"));
  } else {
    return;
  }

  const bool available = store->hasValidManagedImage();
  const QFileInfo info(store->managedImagePath());
  const quint64 revision = available
      ? static_cast<quint64>(info.lastModified().toMSecsSinceEpoch()) ^ static_cast<quint64>(info.size())
      : 0;
  const QString resultScript = newTabBackgroundResultScript(ok, message, available, revision, selectCustom);

  if (ok) {
    dalinira::ui_profile::setVisualValue(QStringLiteral("browser/backgroundSource"),
                                         selectCustom ? QStringLiteral("custom") : QStringLiteral("builtin"));
    dalinira::ui_profile::setVisualValue(QStringLiteral("browser/backgroundVisible"), true);
    dalinira::ui_profile::setVisualValue(QStringLiteral("browser/backgroundPreferenceSet"), true);
    if (selectCustom) storeNewTabVisualSetting(QStringLiteral("theme"), QStringLiteral("flow"));  // the image shows with Flow
  }

  for (const BrowserTabInfo &tab : std::as_const(tabs_)) {
    if (!tab.engineView || !isNewTabUrl(tab.engineView->url())) continue;
    // The result changes the background with a new revision, so the page can
    // paint the imported image immediately (no reload, which races the page's
    // own persistence).
    tab.engineView->runJavaScript(resultScript);
  }
}

void BrowserWindow::onOmniboxReturnPressed() {
  if (suggestionActivated_) return;
  const auto index = suggestionCompleter_->popup()->currentIndex();
  if (suggestionCompleter_->popup()->isVisible() && index.isValid()) {
    activateSuggestion(index.data(Qt::UserRole + 1).toUrl(), index.data(Qt::DisplayRole).toString(),
                       index.data(Qt::UserRole + 2).toString());
    return;
  }
  navigateFromUserInput(omnibox_->text());
}

void BrowserWindow::showOmniboxContextMenu(const QPoint &pos) {
  if (!omnibox_ || isActiveTabTor()) return;
  const QPoint globalPos = omnibox_->mapToGlobal(pos);
  // The right-button press has just given the keyboard back from the page to
  // Qt (GeckoPresentationSurface::returnKeyboardToQt, an X11 focus change).
  // Open the menu once that has been handled, so the handover cannot end the
  // popup's grab the moment it opens.
  // As in other browsers, the menu replaces the suggestion list: two popups
  // competing for the pointer left the menu unreachable or closed it at once.
  omniboxMenuOpen_ = true;
  if (suggestionPopup_ && suggestionPopup_->isVisible()) suggestionPopup_->hide();
  QTimer::singleShot(0, this, [this, globalPos] {
    if (!omnibox_ || !omnibox_->isVisible()) {
      omniboxMenuOpen_ = false;
      return;
    }
    if (suggestionPopup_ && suggestionPopup_->isVisible()) suggestionPopup_->hide();
    QLineEdit *edit = omnibox_;
    const bool editable = !edit->isReadOnly() && edit->isEnabled();
    const bool hasSelection = edit->hasSelectedText();
    const QString clipboard = QGuiApplication::clipboard()->text().simplified();

    auto *menu = new QMenu(edit);
    menu->setObjectName(QStringLiteral("omniboxContextMenu"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const auto addEdit = [menu](const QString &key, QKeySequence::StandardKey shortcut, bool enabled,
                                auto &&slot) {
      QAction *action = menu->addAction(I18n::text(key));
      action->setShortcut(shortcut);
      action->setShortcutContext(Qt::WidgetShortcut);  // a label only: the line edit owns the keys
      action->setEnabled(enabled);
      QObject::connect(action, &QAction::triggered, menu, std::forward<decltype(slot)>(slot));
      return action;
    };
    addEdit(QStringLiteral("omnibox.context.undo"), QKeySequence::Undo, editable && edit->isUndoAvailable(),
            [edit] { edit->undo(); });
    menu->addSeparator();
    addEdit(QStringLiteral("omnibox.context.cut"), QKeySequence::Cut, editable && hasSelection,
            [edit] { edit->cut(); });
    addEdit(QStringLiteral("context.copy"), QKeySequence::Copy, hasSelection, [edit] { edit->copy(); });
    addEdit(QStringLiteral("omnibox.context.paste"), QKeySequence::Paste, editable && !clipboard.isEmpty(),
            [edit] { edit->paste(); });
    if (editable && !clipboard.isEmpty()) {
      const QString engine = currentSearchEngine();
      const auto resolution = dalinira::core::AddressInputResolver::resolve(
          clipboard, engine, QLocale::system(), candidateProvider_.get());
      const bool search = resolution.classification == dalinira::core::AddressInputClassification::Search;
      QString label;
      if (search) {
        QString shown = clipboard;
        if (shown.size() > 40) shown = shown.left(39) + QChar(0x2026);
        label = I18n::text(QStringLiteral("omnibox.context.paste_and_search")).arg(shown);
      } else {
        label = I18n::text(QStringLiteral("omnibox.context.paste_and_go"));
      }
      QAction *pasteGo = menu->addAction(label);
      connect(pasteGo, &QAction::triggered, this, [this, clipboard] {
        if (!omnibox_) return;
        omnibox_->setText(clipboard);
        navigateFromUserInput(clipboard);
      });
    }
    addEdit(QStringLiteral("omnibox.context.delete"), QKeySequence::Delete, editable && hasSelection,
            [edit] { edit->del(); });
    menu->addSeparator();
    addEdit(QStringLiteral("omnibox.context.select_all"), QKeySequence::SelectAll, !edit->text().isEmpty(),
            [edit] { edit->selectAll(); });
    menu->addSeparator();
    QAction *engines = menu->addAction(I18n::text(QStringLiteral("omnibox.context.manage_search_engines")));
    connect(engines, &QAction::triggered, this, [this] { showSettings(SettingsPage::Category::Search); });
    connect(menu, &QMenu::aboutToHide, this, [this] { omniboxMenuOpen_ = false; });
    menu->popup(globalPos);
  });
}

void BrowserWindow::navigateFromUserInput(const QString &rawInput, const QString &searchEngine) {
  const QString input = rawInput.trimmed();
  if (input.isEmpty()) return;
  // The edit is committed: let the resulting navigation update the omnibox.
  if (omnibox_) omnibox_->setModified(false);
  if (isActiveTabTor()) {
    // Tor tabs search DuckDuckGo by default; the normal engine preference is untouched.
    const QString engine = searchEngine.isEmpty() ? QStringLiteral("DuckDuckGo") : searchEngine;
    const auto resolution = dalinira::core::AddressInputResolver::resolve(input, engine, QLocale::system());
    navigateCurrentTab(resolution.url);
    return;
  }

  // Prevent recursion or loop if dalinira://navigate is passed
  if (input.startsWith(QStringLiteral("dalinira://navigate"), Qt::CaseInsensitive)) {
    return;
  }

  // Check for internal dalinira:// schemes
  if (input.startsWith(QStringLiteral("dalinira://"), Qt::CaseInsensitive)) {
    const QUrl internalUrl(input);
    const QString host = internalUrl.host().toLower();
    if (host == QLatin1String("welcome") || host == QLatin1String("onboarding")) { showOnboarding(); return; }
    if (host == QLatin1String("settings")) { showSettings(); return; }
    if (host == QLatin1String("extensions") || host == QLatin1String("addons")) { showExtensions(); return; }
    if (host == QLatin1String("archive")) { showArchive(); return; }
    if (host == QLatin1String("lang-password") || host == QLatin1String("passwords")) { showPasswords(); return; }
    if (host == QLatin1String("audio-effects")) { showAudioEffects(); return; }
    if (host == QLatin1String("eq-presets")) { showEqPresetBrowser(); return; }
    if (host == QLatin1String("blocker")) { showSettings(SettingsPage::Category::Privacy); return; }
    if (host == QLatin1String("downloads")) { showMediaDownloads(); return; }
    // (Typed only: neither a page's link nor a command line opens it.)
    if (host == QLatin1String("media-player")) { showMediaPlayer(); return; }
    if (host == QLatin1String("listen") || host == QLatin1String("pulse")) { showSongFinder(); return; }
    if (host == QLatin1String("listen-settings")) { showSongFinderSettings(); return; }
    if (host == QLatin1String("newtab") || host == QLatin1String("incognito")) {
      const QUrl newTabUrl(isIncognito() ? QStringLiteral("dalinira://incognito/") : QStringLiteral("dalinira://newtab/"));
      const int active = tabStrip_ ? tabStrip_->currentIndex() : -1;
      if (active >= 0 && active < tabs_.size() && tabs_[active].internalId == QLatin1String("local-media-player")) {
        addNewTab(newTabUrl); return;
      }
      addNewTab(newTabUrl);
      return;
    }
  }

  const QString engine = searchEngine.isEmpty() ? currentSearchEngine() : searchEngine;
  auto resolution = dalinira::core::AddressInputResolver::resolve(
      input, engine, QLocale::system(), candidateProvider_.get());
  if (resolution.classification == dalinira::core::AddressInputClassification::Search
      && services_.profileService) {
    const QUrl customUrl = services_.profileService->searchUrlForEngine(
        engine, resolution.searchQuery.isEmpty() ? input : resolution.searchQuery);
    if (customUrl.isValid()) resolution.url = customUrl;
  }
  QUrl url = resolution.url;
  if (!url.isValid() || url.isEmpty()) return;

  const bool adultProtection = services_.profileService
      ? services_.profileService->isAdultContentProtectionEnabled() : true;
  if (adultProtection && dalinira::core::AdultContentProtectionService::instance().isBlocked(url)) {
    url = QUrl(QStringLiteral("dalinira://blocked/adult"));
  }

  if (resolution.classification == dalinira::core::AddressInputClassification::Search &&
      usesPersistentProfile() && !isActiveTabTor()) {
    services_.profileService->recordSearch(resolution.searchQuery.isEmpty() ? input : resolution.searchQuery);
  }

  navigateCurrentTab(url, resolution.classification != dalinira::core::AddressInputClassification::Search);
}

void BrowserWindow::navigateCurrentTab(const QUrl &url, bool typed) {
  if (!url.isValid() || url.isEmpty()) return;
  if (omnibox_) omnibox_->setModified(false);
  const int activeIdx = tabStrip_ ? tabStrip_->currentIndex() : -1;
  if (activeIdx >= 0 && activeIdx < tabs_.size() && tabs_[activeIdx].isTor) {
    // Fail-closed: navigation from a Tor tab MUST NEVER open a normal Gecko tab
    // or fall back to direct host internet.
    auto *tor = torService();
    if (!tor || !tor->canOpenTorTab()) {
      updateTorTabVisuals();
      return;
    }
    if (auto *view = currentEngineView();
        view && (url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https"))) {
      view->load(url);
    }
    return;
  }
  if (url.scheme() == QLatin1String("dalinira")) {
    const QString host = url.host().toLower();
    if (host == QLatin1String("lang-password") || host == QLatin1String("passwords")) {
      showPasswords();
      return;
    }
    if (host == QLatin1String("blocker")) {
      showSettings(SettingsPage::Category::Privacy);
      return;
    }
  }
  const int idx = tabStrip_ ? tabStrip_->currentIndex() : -1;
  if (idx >= 0 && idx < tabs_.size() && tabs_[idx].internalId == QLatin1String("local-media-player")) {
    // Navigation out of the native player gets a normal tab and origin.
    const int destination = addNewTab(url);
    if (typed && destination >= 0 && destination < tabs_.size() && !tabs_[destination].isInternal)
      tabs_[destination].expectedTypedUrl = url;
    return;
  }
  const auto markCurrentTab = [&] {
    tabs_[idx].expectedTypedUrl = typed ? url : QUrl{};
    tabs_[idx].url = url;
    updateBookmarkBarVisibility();
  };
  if (auto *ev = currentEngineView()) {
    if (idx >= 0 && idx < tabs_.size() && tabs_[idx].engineView == ev) markCurrentTab();
    if (layoutController_) layoutController_->releaseKeyboardReveal();
    if (topBarAutoHide_) topBarAutoHide_->releaseKeyboard();
    ev->setFocus(Qt::OtherFocusReason);
    ev->load(url);
    return;
  }
  // The current tab is an internal Qt page (Settings, ...) that cannot show web content.
  const int newIdx = addNewTab(url);
  if (newIdx >= 0 && newIdx < tabs_.size() && !tabs_[newIdx].isInternal)
    tabs_[newIdx].expectedTypedUrl = typed ? url : QUrl{};
}

BrowserWindow::LinkTarget BrowserWindow::linkTargetFor(Qt::KeyboardModifiers modifiers, bool middleButton) {
  const bool shift = modifiers & Qt::ShiftModifier;
  if (middleButton || (modifiers & (Qt::ControlModifier | Qt::MetaModifier)))
    return shift ? LinkTarget::ForegroundTab : LinkTarget::BackgroundTab;
  return shift ? LinkTarget::NewWindow : LinkTarget::CurrentTab;
}

void BrowserWindow::openBookmarkUrl(const QUrl &url, LinkTarget target) {
  if (!url.isValid() || url.isEmpty()) return;
  if (target == LinkTarget::CurrentTab) {
    navigateCurrentTab(url);
    return;
  }
  // From a Tor tab a bookmark only opens in another Tor tab, never in a
  // window or tab outside Tor.
  if (isActiveTabTor()) {
    addTorTab(url, {}, target != LinkTarget::BackgroundTab);
    return;
  }
  if (target == LinkTarget::NewWindow) {
    // The same session as this window (a private one stays in its own).
    auto *window = createWindow(services_, this);
    window->addNewTab(url);
    window->show();
    return;
  }
  addNewTab(url, -1, false, QString{}, target == LinkTarget::ForegroundTab);
}

void BrowserWindow::activateSearchSuggestion(const QString &query) {
  const QString text = query.simplified().left(256);
  if (text.isEmpty()) return;
  const QString engine = currentSearchEngine();
  // A search suggestion is already the final query: build the engine's search
  // URL exactly once. Never re-resolve it as typed input (e.g. "github" must
  // search, not open a well-known site).
  const QUrl url = services_.profileService
      ? services_.profileService->searchUrlForEngine(engine, text)
      : dalinira::core::AddressInputResolver::searchUrlForEngine(engine, text);
  if (!url.isValid()) return;
  if (usesPersistentProfile() && !isActiveTabTor()) services_.profileService->recordSearch(text);
  navigateCurrentTab(url);
}

void BrowserWindow::onBackClicked() {
  // An open web app panel goes back first, then the page's history.
  if (webAppPanelBack()) return;
  if (auto *ev = currentEngineView()) ev->back();
}

void BrowserWindow::onForwardClicked() {
  if (auto *ev = currentEngineView()) ev->forward();
}

void BrowserWindow::onReloadOrStopClicked() {
  if (auto *ev = currentEngineView()) {
    if (ev->isLoading()) {
      ev->stop();
    } else {
      ev->reload();
    }
  }
}

void BrowserWindow::onHomeClicked() {
  const QUrl homeUrl = isIncognito()
      ? QUrl(QStringLiteral("dalinira://incognito/"))
      : dalinira::startup::resolveNewWindowUrl(QSettings(), false);
  const int active = tabStrip_ ? tabStrip_->currentIndex() : -1;
  if (active >= 0 && active < tabs_.size() && tabs_[active].isTor) {
    updateTorTabVisuals();
    return;
  }
  if (active >= 0 && active < tabs_.size() && tabs_[active].internalId == QLatin1String("local-media-player")) {
    addNewTab(homeUrl); return;
  }
  if (auto *ev = currentEngineView()) {
    const int idx = tabStrip_ ? tabStrip_->currentIndex() : -1;
    if (idx >= 0 && idx < tabs_.size() && tabs_[idx].engineView == ev) {
      tabs_[idx].url = homeUrl;
      updateBookmarkBarVisibility();
    }
    if (homeUrl == QUrl(QStringLiteral("about:blank")) &&
        qobject_cast<dalinira::engine::GeckoEngineView *>(ev) != nullptr) {
      addNewTab(homeUrl);
      return;
    }
    ev->load(homeUrl);
    return;
  }
  addNewTab(homeUrl);
}

void BrowserWindow::updateNavButtons() {
  updateWebAppTitleBar();
  if (auto *ev = currentEngineView()) {
    backBtn_->setEnabled(ev->canGoBack());
    forwardBtn_->setEnabled(ev->canGoForward());
    const bool isMedia = MediaDownloadService::isSupportedMediaUrl(ev->url()) &&
                         !isNewTabUrl(ev->url()) &&
                         ev->url().scheme() != QLatin1String("dalinira");
    if (mediaDownload_) {
      mediaDownload_->setEnabled(true);
      mediaDownload_->setProperty("activeMedia", isMedia);
      mediaDownload_->style()->unpolish(mediaDownload_);
      mediaDownload_->style()->polish(mediaDownload_);
      updateDownloadToolbar();
    }
    updateBookmarkButtonState();
    updateExtensionAction();
    return;
  }
  {
    backBtn_->setEnabled(false);
    forwardBtn_->setEnabled(false);
    if (mediaDownload_) {
      mediaDownload_->setEnabled(true);
      mediaDownload_->setProperty("activeMedia", false);
      mediaDownload_->style()->unpolish(mediaDownload_);
      mediaDownload_->style()->polish(mediaDownload_);
      updateDownloadToolbar();
    }
  }
  updateBookmarkButtonState();
  updateExtensionAction();
}

bool BrowserWindow::isCurrentTabLoading() const {
  if (auto *ev = currentEngineView()) return ev->isLoading();
  return false;
}

void BrowserWindow::updateReloadStopButton(bool isLoading) {
  // Load state of the active tab: leaving New Tab collapses an auto-hiding
  // panel as soon as the active URL leaves New Tab.
  updateSidePanelAutoHide();
  if (!reloadBtn_) return;
  if (isLoading) {
    reloadBtn_->setIcon(BrowserIcons::stopIcon());
    reloadBtn_->setToolTip(shortcutTooltip(QStringLiteral("toolbar.stop"), QStringLiteral("navigation.stop")));
  } else {
    reloadBtn_->setIcon(BrowserIcons::reloadIcon());
    reloadBtn_->setToolTip(shortcutTooltip(QStringLiteral("toolbar.reload"), QStringLiteral("navigation.reload")));
  }
}

void BrowserWindow::updateOmniboxForCurrentTab(bool force) {
  updateNotesPanel();
  if (!force && omnibox_->hasFocus() && omnibox_->isModified()) return;
  const int idx = tabStrip_ ? tabStrip_->currentIndex() : -1;
  if (idx >= 0 && idx < tabs_.size() && tabs_[idx].internalId == QLatin1String("local-media-player")) {
    omnibox_->setText(QStringLiteral("dalinira://local-media-player"));
    return;
  }
  if (auto *ev = currentEngineView()) {
    const QString urlStr = ev->url().toString();
    const QString nextText = (!urlStr.isEmpty() && urlStr != QLatin1String("about:blank") && !isNewTabUrl(ev->url()))
                                 ? urlStr
                                 : QString();
    if (omnibox_->text() != nextText) {
      if (nextText.isEmpty()) omnibox_->clear();
      else omnibox_->setText(nextText);
    }
  }
  if (navigationInSidePanel() && !omnibox_->hasFocus()) omnibox_->setCursorPosition(0);
}

// -----------------------------------------------------------------
// Feature Page Navigations
// -----------------------------------------------------------------
void BrowserWindow::updateDownloadToolbar() {
  if (!mediaDownload_ || !downloadUiModel_) return;
  mediaDownload_->setModelState(downloadUiModel_->activeCount(),
                                downloadUiModel_->aggregateProgress(),
                                downloadUiModel_->hasPaused(),
                                downloadUiModel_->hasErrors());
}

bool BrowserWindow::downloadAnimationsEnabled() const {
  const QSettings settings;
  if (settings.value(QStringLiteral("ui/reduceMotion"), false).toBool()) return false;
  return settings.value(QStringLiteral("ui/animationsEnabled"), true).toBool();
}

void BrowserWindow::showDownloadStartedAnimation() {
  if (!mediaDownload_ || !downloadPopup_) return;
  const auto finishAcknowledgement = [this] {
    if (!mediaDownload_ || !downloadPopup_) return;
    const bool wasAlreadyOpen = downloadPopup_->isVisible();
    const QUrl activeUrl = currentActiveWebUrl();
    const bool pageHasMedia = currentTabAudible();
    if (!activeUrl.isEmpty() && MediaPlatformRegistry::shouldAutoAnalyzeMedia(activeUrl, pageHasMedia)) {
      downloadPopup_->setSuggestedMedia(activeUrl, currentTabTitle());
    } else {
      downloadPopup_->setSuggestedMedia(QUrl{}, QString{});
    }
    mediaDownload_->acknowledge(downloadAnimationsEnabled());
    downloadPopup_->showAnchored(toolbarFeatureAnchor(mediaDownload_), !wasAlreadyOpen);
  };
  if (!downloadAnimationsEnabled() || !pageStack_) {
    finishAcknowledgement();
    return;
  }

  auto *ghost = new QLabel(this);
  ghost->setAttribute(Qt::WA_TransparentForMouseEvents);
  ghost->setAlignment(Qt::AlignCenter);
  ghost->setPixmap(BrowserIcons::icon(BrowserIcon::Download).pixmap(20, 20));
  ghost->setStyleSheet(QStringLiteral(
      "background:rgba(31,45,58,225);border:1px solid #4fc3f7;border-radius:10px;"));
  ghost->resize(38, 38);
  const QPoint source = pageStack_->mapTo(this, pageStack_->rect().center()) - QPoint(19, 19);
  const QPoint target = mediaDownload_->mapTo(this, mediaDownload_->rect().center()) - QPoint(8, 8);
  ghost->setGeometry(QRect(source, QSize(38, 38)));
  ghost->show();
  ghost->raise();

  auto *opacity = new QGraphicsOpacityEffect(ghost);
  ghost->setGraphicsEffect(opacity);
  auto *group = new QParallelAnimationGroup(ghost);
  auto *geometry = new QPropertyAnimation(ghost, "geometry", group);
  geometry->setDuration(430);
  geometry->setStartValue(ghost->geometry());
  geometry->setEndValue(QRect(target, QSize(16, 16)));
  geometry->setEasingCurve(QEasingCurve::InOutCubic);
  auto *fade = new QPropertyAnimation(opacity, "opacity", group);
  fade->setDuration(430);
  fade->setStartValue(0.92);
  fade->setKeyValueAt(0.68, 0.82);
  fade->setEndValue(0.0);
  connect(group, &QParallelAnimationGroup::finished, this, [ghost, finishAcknowledgement] {
    ghost->deleteLater();
    finishAcknowledgement();
  });
  group->start();
}

void BrowserWindow::showOnboarding() {
  if (services_.tabManager) {
    const auto existingId = services_.tabManager->findInternal(this, QStringLiteral("onboarding"));
    if (!existingId.isNull()) {
      const auto *record = services_.tabManager->record(existingId);
      if (record && record->content) {
        const int idx = pageStack_->indexOf(record->content);
        if (idx >= 0) {
          switchTab(idx);
          return;
        }
      }
    }
  }

  class ProfileDataReceiverAdapter final : public QObject, public dalinira::onboarding::IBrowserDataReceiver {
   public:
    explicit ProfileDataReceiverAdapter(BrowserProfileService *svc, QObject *parent = nullptr)
        : QObject(parent), svc_(svc) {}

    bool addBookmark(const QUrl &url, const QString &title, const QString &folder) override {
      return svc_ ? svc_->addBookmark(url, title, folder) : false;
    }

    void createBookmarkFolder(const QString &folder) override {
      if (svc_) svc_->createBookmarkFolder(folder);
    }

    void recordHistory(const QUrl &url, const QString &title, bool isReload = false) override {
      if (svc_) svc_->recordHistory(url, title, isReload);
    }

   private:
    BrowserProfileService *svc_ = nullptr;
  };

  class ProfileSearchPrivacyAdapter final
      : public QObject,
        public dalinira::onboarding::ISearchPrivacyPreferences {
   public:
    explicit ProfileSearchPrivacyAdapter(BrowserProfileService *service, QObject *parent = nullptr)
        : QObject(parent), service_(service) {}

    QString searchEngine() const override {
      return service_ ? service_->searchEngine() : QStringLiteral("DuckDuckGo");
    }
    void setSearchEngine(const QString &engine) override {
      if (service_) service_->setSearchEngine(engine);
    }
    bool blockerEnabled() const override {
      return service_ && service_->siteProtection()
          ? service_->siteProtection()->settings()->protectionEnabled() : true;
    }
    void setBlockerEnabled(bool enabled) override {
      if (service_ && service_->siteProtection())
        service_->siteProtection()->settings()->setProtectionEnabled(enabled);
    }

   private:
    BrowserProfileService *service_ = nullptr;
  };

  auto *receiver = new ProfileDataReceiverAdapter(services_.profileService, this);
  auto *searchPrivacy = new ProfileSearchPrivacyAdapter(services_.profileService, this);
  auto *defaultBrowser = new dalinira::core::SystemDefaultBrowserIntegration(this);
  auto *onboardingView = new dalinira::onboarding::OnboardingView(
      receiver, searchPrivacy, this, defaultBrowser);
  connect(onboardingView, &dalinira::onboarding::OnboardingView::finished, this, [this] {
    finishOnboarding();
  });
  // The theme picked in the layout step restyles the browser chrome at once,
  // as the same choice in Settings does.
  connect(&dalinira::onboarding::OnboardingManager::instance(),
          &dalinira::onboarding::OnboardingManager::themeSelectionChanged,
          onboardingView, &BrowserWindow::applyAppearanceToAllWindows);

  addInternalTab(onboardingView,
                 I18n::text(QStringLiteral("onboarding.tab_title")),
                 BrowserIcons::appIcon(),
                 QStringLiteral("onboarding"));
}

QRect BrowserWindow::headerRect(const QWidget *root, bool toolbarsOnly) const {
  if (!root) return {};
  QRect rect;
  const auto add = [&](const QWidget *widget) {
    if (!widget || !widget->isVisible() || !root->isAncestorOf(widget)) return;
    if (widget == bookmarkBar_ && widget->property("floatingCard").toBool()) return;
    rect |= QRect(widget->mapTo(root, QPoint(0, 0)), widget->size());
  };
  if (!toolbarsOnly) add(topBar_);
  add(navBar_);
  add(bookmarkBar_);
  return rect;
}

void BrowserWindow::syncFirefoxThemeArt(const dalinira::engine::ExtensionRegistry *registry) {
  auto &art = dalinira::theme::ThemeArt::instance();
  const auto *active = registry ? registry->activeTheme() : nullptr;
  if (!active || !active->hasImage) {
    art.clear();
    return;
  }
  const QString key = active->id + QLatin1Char('|') + active->version;
  if (art.key() == key || art.pendingKey() == key) return;
  auto *backend = qobject_cast<dalinira::engine::GeckoBackend *>(
      dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
  auto *session = backend ? backend->session() : nullptr;
  const QString directory = session ? session->themeImageDirectory() : QString();
  auto *request = directory.isEmpty() ? nullptr : session->exportThemeImages(active->id);
  if (!request) return;
  art.setPendingKey(key);
  QObject::connect(request, &dalinira::engine::GeckoRequest::finished, &art,
                   [key, directory](const QString &status, const QJsonObject &result) {
    auto &art = dalinira::theme::ThemeArt::instance();
    const QJsonObject data = result.value(QStringLiteral("data")).toObject();
    if (status != QLatin1String("completed")) {
      // Failed (host busy, restarting): the next report of the theme asks again.
      if (art.pendingKey() == key) art.setPendingKey({});
      return;
    }
    // Read (and remove) the files even when the theme changed meanwhile.
    auto layers = dalinira::theme::loadThemeArt(directory, data.value(QStringLiteral("images")).toArray());
    if (art.pendingKey() != key) return;
    art.setLayers(key, std::move(layers));
  });
}

void BrowserWindow::syncFirefoxThemeFromRegistry(const dalinira::engine::ExtensionRegistry *registry) {
  // Unknown (no host yet, or it went away): the stored theme stays.
  if (!registry || !registry->themesKnown()) return;
  syncFirefoxThemeArt(registry);
  bool changed = false;
  if (const auto *active = registry->activeTheme()) {
    changed = dalinira::theme::setActiveFirefoxTheme(
        dalinira::theme::FirefoxTheme{active->id, active->name, active->colorScheme, active->colors});
  } else {
    changed = dalinira::theme::clearActiveFirefoxTheme();
  }
  if (!changed) return;
  dalinira::theme::syncFirefoxThemeAppearance();
  applyAppearanceToAllWindows(dalinira::layout::appearanceThemeToString(dalinira::layout::currentAppearanceTheme()));
}

void BrowserWindow::takeOffFirefoxTheme() {
  const auto firefox = dalinira::theme::activeFirefoxTheme();
  if (!firefox) return;
  auto *backend = qobject_cast<dalinira::engine::GeckoBackend *>(
      dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
  if (auto *session = backend ? backend->session() : nullptr) session->manageExtension(firefox->id, QStringLiteral("disable"));
  dalinira::theme::clearActiveFirefoxTheme();
  dalinira::theme::syncFirefoxThemeAppearance();
}

void BrowserWindow::applyAppearanceToAllWindows(const QString &themeString) {
  const bool wasLight = dalinira::layout::applicationUsesLightTheme();
  const auto theme = dalinira::layout::appearanceThemeFromString(themeString);
  dalinira::layout::applyApplicationTheme(qobject_cast<QApplication *>(qApp), theme);
  dalinira::theme::applyActiveThemeToApplicationPalette(qobject_cast<QApplication *>(qApp));
  const bool isLight = dalinira::layout::applicationUsesLightTheme();
  // Tab strips take their colors from the theme when they paint.
  dalinira::desktop_tabs::TabWindowRegistry::instance().reloadTabAppearances();
  for (QWidget *widget : QApplication::topLevelWidgets()) {
    if (auto *window = qobject_cast<BrowserWindow *>(widget)) {
      window->setupStyle();
      window->scheduleSidePanelBackdrop();
      const auto settingsPages = window->findChildren<SettingsPage *>();
      for (SettingsPage *page : settingsPages) {
        page->refreshAppearance();
        page->refreshPreferences();
      }
      const auto langPasswordPages = window->findChildren<LangPasswordPage *>();
      for (LangPasswordPage *page : langPasswordPages) {
        page->refreshAppearance();
      }
      for (ExtensionsPage *page : window->findChildren<ExtensionsPage *>()) page->refreshAppearance();
      for (auto *page : window->findChildren<dalinira::ArchivePage *>()) page->refreshAppearance();
      const auto newTabControllers = window->findChildren<GeckoNewTabController *>();
      for (GeckoNewTabController *controller : newTabControllers) {
        if (controller) controller->refreshNow();
      }
      if (wasLight != isLight) {
        for (auto &tab : window->tabs_) {
          if (!isNewTabUrl(tab.url)) continue;
          if (qobject_cast<dalinira::engine::GeckoEngineView *>(tab.engineView)) continue;
          const int index = window->findIndexByTabId(tab.id);
          if (index >= 0 && window->tabStrip_ && index == window->tabStrip_->currentIndex()) {
            reloadNewTabDocument(tab.engineView);
          } else {
            tab.pendingLanguageReload = true;
          }
        }
      }
    }
  }
}

void BrowserWindow::finishOnboarding() {
  int onboardingIndex = -1;
  for (int i = 0; i < tabs_.size(); ++i) {
    if (tabs_[i].isInternal && tabs_[i].internalId == QLatin1String("onboarding")) {
      onboardingIndex = i;
      break;
    }
  }

  const QString preferredLayout = dalinira::onboarding::OnboardingManager::instance().selectedLayout();
  const auto layoutMode = dalinira::layout::layoutModeFromString(preferredLayout, dalinira::layout::BrowserLayoutMode::Classic);
  dalinira::layout::setPersistedLayoutMode(layoutMode);
  applyLayoutMode(layoutMode);

  addNewTab(QUrl(QStringLiteral("dalinira://newtab/")));

  if (onboardingIndex >= 0 && onboardingIndex < tabs_.size()) {
    closeTab(onboardingIndex);
  }
}

void BrowserWindow::applyLayoutMode(dalinira::layout::BrowserLayoutMode mode) {
  // A web app window keeps its own title bar whatever the browser's layout.
  if (webApp_) return;
  if (tabSearchBtn_) tabSearchBtn_->setVisible(mode == dalinira::layout::BrowserLayoutMode::Classic);
  if (!sidePanelController_) return;
  if (layoutController_) layoutController_->setCompactTopBarEnabled(dalinira::layout::compactTopBarEnabled());
  sidePanelController_->applyLayoutMode(mode, dalinira::onboarding::OnboardingManager::animationsEnabled());
  placeNavigationControls(mode != dalinira::layout::BrowserLayoutMode::Classic);
  updateSidePanelTabs();
  refreshWorkspaceUi();
  updateBookmarkBarVisibility();
  updateBookmarkButtonState();
  for (auto *page : findChildren<SettingsPage *>()) {
    page->syncLayoutSelection();
    page->syncBookmarkBarControls();
  }
}

dalinira::layout::BrowserLayoutMode BrowserWindow::currentLayoutMode() const {
  return layoutController_ ? layoutController_->currentMode() : dalinira::layout::BrowserLayoutMode::Classic;
}

void BrowserWindow::updateSidePanelAutoHide() {
  if (!sidePanelController_) return;
  const int index = tabStrip_ ? tabStrip_->currentIndex() : -1;
  dalinira::layout::BrowserSidePanelController::PageState page;
  if (index >= 0 && index < tabs_.size()) {
    page.tabId = tabs_[index].id;
    page.view = tabs_[index].engineView;
    // A tiled New Tab is one pane among others: picking it (a click in the
    // pane, the panel, a new tile) holds nothing, so the panel neither docks
    // (relaying out every tile) nor glides away when another pane is picked.
    // Only the edge and the panel's own commands show it, as on a website.
    page.newTab = isCurrentTabNewTab() && !(tiles_ && tiles_->groupOf(tabs_[index].id));
    page.loading = isCurrentTabLoading();
  }
  sidePanelController_->setActivePage(page);
}

void BrowserWindow::scheduleSidePanelBackdrop() {
  if (sidePanelController_) sidePanelController_->refreshBackdrop();
}

void BrowserWindow::scheduleSidePanelTabs() {
  if (sidePanelTabsQueued_) return;
  sidePanelTabsQueued_ = true;
  QTimer::singleShot(0, this, [this] {
    sidePanelTabsQueued_ = false;
    updateSidePanelTabs();
  });
}

void BrowserWindow::applySidePanelBookmarksToAllWindows(bool visible) {
  dalinira::layout::setSidePanelBookmarksVisible(visible);
  for (QWidget *widget : QApplication::topLevelWidgets())
    if (auto *window = qobject_cast<BrowserWindow *>(widget); window && window->sidePanel_)
      window->sidePanel_->setBookmarksEnabled(visible);
}

void BrowserWindow::applySidePanelIconStripToAllWindows(bool enabled) {
  dalinira::layout::setSidePanelIconStripEnabled(enabled);
  for (QWidget *widget : QApplication::topLevelWidgets())
    if (auto *window = qobject_cast<BrowserWindow *>(widget); window && window->layoutController_)
      window->layoutController_->setIconStripEnabled(enabled);
}

void BrowserWindow::refreshTabStyleInAllWindows() {
  dalinira::desktop_tabs::TabWindowRegistry::instance().reloadTabAppearances();
  for (QWidget *widget : QApplication::topLevelWidgets()) {
    auto *window = qobject_cast<BrowserWindow *>(widget);
    if (!window) continue;
    if (window->sidePanel_) window->sidePanel_->refreshAppearance();
    if (window->iconStrip_) window->iconStrip_->refreshAppearance();
  }
}

void BrowserWindow::applySidePanelTranslucencyToAllWindows(bool enabled) {
  dalinira::layout::setSidePanelTranslucentEnabled(enabled);
  if (!enabled) dalinira::layout::setSidePanelWallpaperGlassEnabled(false);
  for (QWidget *widget : QApplication::topLevelWidgets()) {
    auto *window = qobject_cast<BrowserWindow *>(widget);
    if (!window) continue;
    if (window->sidePanel_) {
      window->sidePanel_->setTranslucentEnabled(enabled);
      if (!enabled) window->sidePanel_->setWallpaperGlassEnabled(false);
    }
    window->scheduleSidePanelBackdrop();
    for (auto *page : window->findChildren<SettingsPage *>()) page->syncLayoutSelection();
    for (auto *nt : window->findChildren<GeckoNewTabController *>()) nt->scheduleRefresh();
  }
}

void BrowserWindow::applySidePanelWallpaperGlassToAllWindows(bool enabled) {
  dalinira::layout::setSidePanelWallpaperGlassEnabled(enabled);
  if (enabled && !dalinira::layout::sidePanelTranslucentEnabled()) {
    dalinira::layout::setSidePanelTranslucentEnabled(true);
  }
  for (QWidget *widget : QApplication::topLevelWidgets()) {
    auto *window = qobject_cast<BrowserWindow *>(widget);
    if (!window) continue;
    if (window->sidePanel_) {
      if (enabled) window->sidePanel_->setTranslucentEnabled(true);
      window->sidePanel_->setWallpaperGlassEnabled(enabled);
    }
    window->scheduleSidePanelBackdrop();
    for (auto *page : window->findChildren<SettingsPage *>()) page->syncLayoutSelection();
    for (auto *nt : window->findChildren<GeckoNewTabController *>()) nt->scheduleRefresh();
  }
}

void BrowserWindow::applySidePanelOpacityToAllWindows(int percent) {
  dalinira::layout::setSidePanelOpacity(percent);
  for (QWidget *widget : QApplication::topLevelWidgets()) {
    auto *window = qobject_cast<BrowserWindow *>(widget);
    if (!window) continue;
    if (window->sidePanel_) window->sidePanel_->setOpacityPercent(percent);
    for (auto *page : window->findChildren<SettingsPage *>()) page->syncLayoutSelection();
    for (auto *nt : window->findChildren<GeckoNewTabController *>()) nt->scheduleRefresh();
  }
}

void BrowserWindow::applySidePanelBlurToAllWindows(int percent) {
  dalinira::layout::setSidePanelBlur(percent);
  for (QWidget *widget : QApplication::topLevelWidgets()) {
    auto *window = qobject_cast<BrowserWindow *>(widget);
    if (!window) continue;
    if (window->sidePanel_) window->sidePanel_->setBlurPercent(percent);
    for (auto *page : window->findChildren<SettingsPage *>()) page->syncLayoutSelection();
    for (auto *nt : window->findChildren<GeckoNewTabController *>()) nt->scheduleRefresh();
  }
}

void BrowserWindow::applyCompactTopBarToAllWindows(bool enabled) {
  dalinira::layout::setCompactTopBarEnabled(enabled);
  for (QWidget *widget : QApplication::topLevelWidgets()) {
    auto *window = qobject_cast<BrowserWindow *>(widget);
    if (!window || !window->layoutController_ || window->webApp_) continue;
    window->layoutController_->setCompactTopBarEnabled(enabled);
    if (window->currentLayoutMode() == dalinira::layout::BrowserLayoutMode::Classic) {
      window->placeNavigationControls(false);
      window->updateBookmarkBarVisibility();
    }
    for (auto *page : window->findChildren<SettingsPage *>()) page->syncLayoutSelection();
  }
}

void BrowserWindow::applyTopBarAutoHideToAllWindows(bool enabled) {
  dalinira::layout::setTopBarAutoHideEnabled(enabled);
  for (QWidget *widget : QApplication::topLevelWidgets()) {
    auto *window = qobject_cast<BrowserWindow *>(widget);
    if (!window) continue;
    window->updateBookmarkBarVisibility();
    for (auto *page : window->findChildren<SettingsPage *>()) page->syncLayoutSelection();
  }
}

bool BrowserWindow::activePageHidesTopBar() const {
  const auto isWebsite = [this](const BrowserTabInfo &tab) {
    if (tab.isInternal && !tab.isTransferProxy) return false;
    return !tab.url.isEmpty() && !isNewTabUrl(tab.url) && tab.url.scheme() != QLatin1String("dalinira") &&
           tab.url.scheme() != QLatin1String("about");
  };
  const int index = tabStrip_ ? tabStrip_->currentIndex() : -1;
  if (index < 0 || index >= tabs_.size()) return false;
  const auto group = tiles_ ? tiles_->groupOf(tabs_[index].id) : std::nullopt;
  const auto *tiled = group ? tiles_->group(*group) : nullptr;
  if (!tiled) return isWebsite(tabs_[index]);
  // Split view: one answer for the whole set, so that picking another pane
  // never relays every pane out.
  return std::any_of(tabs_.cbegin(), tabs_.cend(), [&](const BrowserTabInfo &tab) {
    return tiled->tabIds.contains(tab.id) && isWebsite(tab);
  });
}

bool BrowserWindow::topBarHeldOpen() const {
  const auto open = [](const QWidget *widget) { return widget && widget->isVisible(); };
  if (open(suggestionPopup_) || open(findBar_) || open(siteControlsBubble_) || open(translateBubble_) ||
      open(downloadPopup_) || open(langPasswordPopup_) || open(webAppPopup_) || open(activePermissionPrompt()))
    return true;
  if (dalinira::desktop_tabs::TabDragController::instance().isActive()) return true;
  if (bookmarkBarController_ && (bookmarkBarController_->keyboardSessionActive() ||
      bookmarkBarController_->presentation() == dalinira::layout::BookmarkBarPresentation::FloatingRevealed))
    return true;
  const auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(currentEngineView());
  return gecko && gecko->isExtensionPopupOpen();
}

void BrowserWindow::revealTopBar() {
  if (topBarAutoHide_) topBarAutoHide_->reveal(false);
}

void BrowserWindow::createTopBarAutoHide() {
  using dalinira::layout::TopBarState;
  auto *rootLayout = centralWidget() ? qobject_cast<QBoxLayout *>(centralWidget()->layout()) : nullptr;
  if (!rootLayout || !topBar_ || !navBar_) return;
  topBarAutoHide_ = new dalinira::layout::TopBarAutoHideController(this, rootLayout, {topBar_, navBar_}, this);
  topBarAutoHide_->setNativeOverlay(currentWorkspaceEngine_ == dalinira::engine::EngineType::Gecko);
  topBarAutoHide_->setHoldProbe([this] { return topBarHeldOpen(); });
  connect(topBarAutoHide_, &dalinira::layout::TopBarAutoHideController::attachedChanged, this, [this, rootLayout](bool attached) {
    QWidget *content = topBarAutoHide_->content();
    if (attached && !topBarBackdrop_) {
      topBarBackdrop_ = new dalinira::theme::ThemeBackdrop(
          content, [this, content] { return headerRect(content, false); },
          [this, content] { return headerRect(content, true); });
      setupStyle();
    }
    if (bookmarkBarController_)
      bookmarkBarController_->setDock(attached ? topBarAutoHide_->contentLayout() : rootLayout,
                                      attached ? content : centralWidget());
    // The load line follows the bar's lower edge.
    if (progressBar_) {
      const bool hidden = progressBar_->isHidden();
      progressBar_->setParent(attached ? content : centralWidget());
      progressBar_->setVisible(!hidden);
    }
  });
  const auto placeFloatingBookmarks = [this] {
    if (bookmarkBarController_)
      bookmarkBarController_->setTopOverlay(topBarAutoHide_->isOverlaying() ? topBarAutoHide_->barHeight() : 0,
                                            topBarAutoHide_->state() == TopBarState::Revealed);
  };
  connect(topBarAutoHide_, &dalinira::layout::TopBarAutoHideController::settled, this, [this, placeFloatingBookmarks] {
    placeLoadProgressLine();
    placeFloatingBookmarks();
    // What is anchored to the address bar follows it, and stays on top.
    updatePermissionBubblePosition();
    updateSiteControlsBubblePosition();
    repositionTranslateBubble();
    if (findBar_ && findBar_->isVisible()) {
      updateFindBarPosition();
      findBar_->raise();
    }
  });
  connect(topBarAutoHide_, &dalinira::layout::TopBarAutoHideController::stateChanged, this, placeFloatingBookmarks);
  // A dragged tab may be dropped on any window's tab strip.
  connect(&dalinira::desktop_tabs::TabDragController::instance(),
          &dalinira::desktop_tabs::TabDragController::dragStarted, topBarAutoHide_, [this] { topBarAutoHide_->reveal(); });
}

void BrowserWindow::updateTopBarAutoHide() {
  const bool wanted = !webApp_ && currentLayoutMode() == dalinira::layout::BrowserLayoutMode::Classic &&
                      dalinira::layout::topBarAutoHideEnabled();
  if (!wanted && (!topBarAutoHide_ || !topBarAutoHide_->isAttached())) return;
  if (!topBarAutoHide_) createTopBarAutoHide();
  if (!topBarAutoHide_) return;
  topBarAutoHide_->update(wanted, activePageHidesTopBar(), isWebFullScreen_);
  // Another tab, or another site in it: the user sees where they are.
  const int index = tabStrip_ ? tabStrip_->currentIndex() : -1;
  const quint64 tabId = index >= 0 && index < tabs_.size() ? tabs_[index].id : 0;
  const QUrl url = tabId ? tabs_[index].url : QUrl();
  const QString site = url.scheme() + QLatin1String("://") + url.authority(QUrl::FullyEncoded);
  if (tabId != topBarTabId_) topBarAutoHide_->glance(dalinira::layout::TopBarAutoHideController::kTabGlanceMs);
  else if (site != topBarSite_) topBarAutoHide_->glance(dalinira::layout::TopBarAutoHideController::kAddressGlanceMs);
  topBarTabId_ = tabId;
  topBarSite_ = site;
}

void BrowserWindow::placeLoadProgressLine() {
  // The load line sits on the last rows of the chrome directly above the
  // page area; with no chrome above (full screen) it is parked off-screen.
  if (!progressBar_ || !bodyContainer_ || !centralWidget()) return;
  const int line = dalinira::ui::BrowserChromeMetrics::progressLineHeight;
  const bool overlay = topBarAutoHide_ && topBarAutoHide_->isAttached();
  const int bottom = overlay ? topBarAutoHide_->barHeight() : bodyContainer_->y();
  progressBar_->setGeometry(0, bottom >= line ? bottom - line : -line, centralWidget()->width(), line);
  progressBar_->raise();
}

void BrowserWindow::applySidePanelAutoHideToAllWindows(bool enabled) {
  dalinira::layout::setSidePanelAutoHideEnabled(enabled);
  for (QWidget *widget : QApplication::topLevelWidgets()) {
    auto *window = qobject_cast<BrowserWindow *>(widget);
    if (!window || !window->layoutController_) continue;
    if (window->currentLayoutMode() != dalinira::layout::BrowserLayoutMode::Classic) {
      const auto docked = dalinira::layout::BrowserSidePanelController::preferredDockedMode();
      window->applyLayoutMode(enabled ? dalinira::layout::BrowserLayoutMode::FloatingSidebar : docked);
    }
    for (auto *page : window->findChildren<SettingsPage *>()) page->syncLayoutSelection();
  }
}

// Side-panel layouts keep the navigation controls in the panel's top bar (as
// Zen's sidebar top buttons), so they never show twice; the classic layout
// puts them back in the toolbar. The widgets themselves move: their state
// (enabled, reload/stop, add-site) and connections stay as they are.
void BrowserWindow::placeNavigationControls(bool inSidePanel) {
  if (!navigationControls_) return;
  using Placement = dalinira::layout::NavigationControlsController::Placement;
  if (inSidePanel) {
    navigationControls_->setPlacement(Placement::SidePanel, isWebFullScreen_);
  } else {
    const bool compact = !webApp_ && dalinira::layout::compactTopBarEnabled();
    navigationControls_->setPlacement(compact ? Placement::CompactTopBar : Placement::ClassicToolbar, isWebFullScreen_);
  }
}

bool BrowserWindow::navigationInSidePanel() const {
  return navigationControls_ && navigationControls_->inSidePanel();
}

bool BrowserWindow::isCompactTopBarActive() const {
  return navigationControls_ && navigationControls_->inCompactTopBar();
}

void BrowserWindow::updateSidePanelTabs() {
  if (!sidePanelController_) return;
  const auto shortcuts = refreshSidePanelQuickAccess();
  QVector<dalinira::layout::BrowserSidePanelController::TabState> rows;
  rows.reserve(tabs_.size());
  for (int i = 0; i < tabs_.size(); ++i) {
    const auto &tab = tabs_[i];
    dalinira::layout::SidePanelTabInfo info{tab.id, tab.title, tab.icon, tab.isLoading, isTabSleeping(i)};
    info.pinned = tab.isPinned;
    // Another workspace's tab keeps its row (row indices stay tab indices),
    // hidden.
    if (!tabVisibleInWorkspace(i)) info.hidden = info.workspaceHidden = true;
    if (const auto container = tabContainer(i)) {
      info.containerColor = dalinira::engine::ContainerRegistry::colorCode(container->color);
      info.containerName = container->name;
    }
    if (groupModel_)
      if (const auto group = groupModel_->groupIdForTab(tab.id)) info.groupId = *group;
    rows.push_back({info, tab.engineView, tab.quickAccessUrl});
  }
  // Groups are the panel's folders; their state is the tab strip's own.
  QVector<dalinira::layout::SidePanelGroupInfo> groups;
  if (groupModel_)
    for (const auto &group : groupModel_->allGroups()) groups.push_back({group.id, group.name, group.color, group.collapsed});
  sidePanelController_->setTabs(rows, tabStrip_ ? tabStrip_->currentIndex() : -1, shortcuts, groups);
}

void BrowserWindow::showSettings(SettingsPage::Category category) {
  // A web app window: the same Settings page in its panel, over the page.
  if (webApp_) {
    showWebAppPanelPage(QStringLiteral("settings"), {}, false, static_cast<int>(category));
    return;
  }
  if (category == SettingsPage::Category::Bookmarks) { showBookmarksLibrary(); return; }
  if (category == SettingsPage::Category::Extensions) { showExtensions(); return; }
  if (services_.tabManager) {
    const auto existingId = services_.tabManager->findInternal(this, QStringLiteral("settings"));
    if (!existingId.isNull()) {
      const auto *record = services_.tabManager->record(existingId);
      if (record && record->content) {
        const int idx = pageStack_->indexOf(record->content);
        if (idx >= 0) {
          if (auto *page = qobject_cast<SettingsPage *>(record->content.data())) {
            page->refreshPreferences();
            page->setCategory(category);
          }
          switchTab(idx);
          QTimer::singleShot(0, record->content, [content = record->content] {
            if (content && content->isVisible()) {
              content->window()->activateWindow();
              content->setFocus(Qt::OtherFocusReason);
            }
          });
          return;
        }
      }
    }
  }

  auto *page = createSettingsPage(category);
  openInternalTab(page, I18n::text(QStringLiteral("menu.settings")), BrowserIcons::icon(BrowserIcon::Settings), QStringLiteral("settings"));
  // Menu-triggered creation happens before the popup relinquishes focus.
  QTimer::singleShot(0, page, [page] {
    if (page->isVisible()) {
      page->window()->activateWindow();
      page->setFocus(Qt::OtherFocusReason);
    }
  });
}

// One Settings page (hooks and signals) for a browser tab or a web app
// window's panel.
SettingsPage *BrowserWindow::createSettingsPage(SettingsPage::Category category) {
  SettingsPage::Hooks hooks;
  if (services_.profileService && !isIncognito()) {
    hooks.openWebApp = [this](const QString &id) {
      using dalinira::core::WebAppInstaller;
      const auto app = WebAppInstaller(services_.profileService->profilePath(), {}, {}).find(id);
      return app && openWebAppWindow(services_, *app);
    };
  }
  if (!isIncognito() && !isWebAppWindow()) {
    hooks.tabArchiver = [this] { return services_.tabArchiver; };
    hooks.containerRegistry = [] { return geckoContainerRegistry(); };
    hooks.addContainer = [](const QString &name, const QString &color) {
      if (auto *session = geckoSessionForContainers()) session->createContainer(name, color, QStringLiteral("circle"));
    };
    hooks.updateContainer = [](int id, const QString &name, const QString &color, const QString &icon) {
      if (auto *session = geckoSessionForContainers()) session->updateContainer(id, name, color, icon);
    };
    hooks.containerTabCount = [](int id) {
      int count = 0;
      for (QWidget *widget : QApplication::topLevelWidgets())
        if (auto *window = qobject_cast<BrowserWindow *>(widget))
          for (int i = 0; i < window->tabCount(); ++i) count += window->tabContainerId(i) == id ? 1 : 0;
      return count;
    };
    hooks.deleteContainer = [profile = QPointer<BrowserProfileService>(services_.profileService)](
                                int id, std::function<void(bool)> done) {
      deleteContainerEverywhere(id, profile, std::move(done));
    };
    hooks.workspaceRegistry = [profile = QPointer<BrowserProfileService>(services_.profileService)] {
      return profile ? profile->workspaces() : nullptr;
    };
    hooks.workspaceTabCount = [](const QUuid &id) {
      int count = 0;
      for (QWidget *widget : QApplication::topLevelWidgets())
        if (auto *window = qobject_cast<BrowserWindow *>(widget))
          for (int i = 0; i < window->tabCount(); ++i) count += window->tabWorkspace(i) == id ? 1 : 0;
      return count;
    };
  }
  hooks.searchEngine = [this] { return currentSearchEngine(); };
  hooks.setSearchEngine = [this](const QString &engine) { setSearchEngine(engine); };
  hooks.syncNewTabs = [] {
    // Settings changed the New Tab customisation (background, theme, cards):
    // no outdated New Tab picture is shown while a new New Tab page paints.
    // (syncNewTabViews itself also runs for history/bookmark/favicon updates,
    // which must not drop the picture.)
#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
    dalinira::engine::wayland::GeckoWaylandPageWindow::invalidateNewTabTemplates();
#endif
    dalinira::engine::GeckoEngineView::invalidateNewTabSnapshot();
    for (QWidget *w : QApplication::topLevelWidgets()) {
      if (auto *bw = qobject_cast<BrowserWindow *>(w)) bw->syncNewTabViews();
    }
  };
  hooks.openNewTabCustomizer = [this] {
    for (int i = 0; i < tabs_.size(); ++i) {
      if (isNewTabUrl(tabs_[i].url)) {
        switchTab(i);
        return;
      }
    }
    addNewTab(QUrl(QStringLiteral("dalinira://newtab/")));
  };
  hooks.refreshBookmarks = [this] { renderBookmarks(); };
  hooks.refreshBookmarkBarVisibility = &BrowserWindow::applyBookmarkBarModeToAllWindows;
  hooks.refreshTabStyle = &BrowserWindow::refreshTabStyleInAllWindows;
  hooks.layoutMode = [this] { return dalinira::layout::layoutModeToString(currentLayoutMode()); };
  hooks.setLayoutMode = [this](const QString &modeStr) {
    applyLayoutMode(dalinira::layout::layoutModeFromString(modeStr));
  };
  hooks.setTheme = &BrowserWindow::applyAppearanceToAllWindows;
  hooks.setSidePanelAutoHide = &BrowserWindow::applySidePanelAutoHideToAllWindows;
  hooks.setSidePanelBookmarks = &BrowserWindow::applySidePanelBookmarksToAllWindows;
  hooks.setSidePanelIconStrip = &BrowserWindow::applySidePanelIconStripToAllWindows;
  hooks.setSidePanelTranslucent = &BrowserWindow::applySidePanelTranslucencyToAllWindows;
  hooks.setSidePanelOpacity = &BrowserWindow::applySidePanelOpacityToAllWindows;
  hooks.setSidePanelBlur = &BrowserWindow::applySidePanelBlurToAllWindows;
  hooks.setCompactTopBar = &BrowserWindow::applyCompactTopBarToAllWindows;
  hooks.setTopBarAutoHide = &BrowserWindow::applyTopBarAutoHideToAllWindows;
  hooks.reopenOnboarding = [this] {
    dalinira::onboarding::OnboardingManager::instance().reopenOnboarding();
    saveSessionNow();
    QSettings settings;
    if (!isMinimized()) {
      saveWindowGeometry(settings);
    }

    // Setup runs as its own application phase. The replacement process waits
    // for this process to release the browser profile and the Gecko host
    // before it creates the standalone onboarding window.
    const QString program = QCoreApplication::applicationFilePath();
    const QStringList arguments{
        QStringLiteral("--onboarding"),
        QStringLiteral("--wait-for-pid"),
        QString::number(QCoreApplication::applicationPid())};
    if (startDetachedBrowserQuietly(program, arguments)) {
      qApp->quit();
      return;
    }

    qWarning() << "Could not restart DaliNira for standalone onboarding";
    QMessageBox::warning(this, I18n::text(QStringLiteral("onboarding.tab_title")),
                         I18n::text(QStringLiteral("onboarding.restart_failed")));
  };
  hooks.performanceManager = [this] { return services_.tabManager ? services_.tabManager->performanceManager() : nullptr; };
  // Settings › Features: the profile's audio effects (a private window's
  // temporary controller is not the user's setting).
  if (!isIncognito()) {
    hooks.audioEffects = [this] { return services_.audioEffects; };
    hooks.openAudioEffects = [this] { showAudioEffects(); };
  }

  auto *page = new SettingsPage(services_.profileService, std::move(hooks));
  page->setFocusProxy(page->findChild<QLineEdit *>(QStringLiteral("settings-search")));
  page->setCategory(category);
  connect(page, &SettingsPage::navigateRequested, this, [this](const QUrl &url) {
    addNewTab(url);
  });
  connect(page, &SettingsPage::emailRequested, this,
          [](const QUrl &url) { QDesktopServices::openUrl(url); });
  connect(page, &SettingsPage::webAppsChanged, this, [this] { refreshWebAppActionsForProfile(); });
  return page;
}

// The extensions manager (dalinira://extensions): one tab per window, like
// Settings; `id` opens that extension's details.
void BrowserWindow::showExtensions(const QString &id) {
  if (webApp_) {
    showSettings(SettingsPage::Category::Extensions);
    return;
  }
  if (services_.tabManager) {
    const auto existingId = services_.tabManager->findInternal(this, QStringLiteral("extensions"));
    if (!existingId.isNull()) {
      const auto *record = services_.tabManager->record(existingId);
      if (record && record->content) {
        const int idx = pageStack_->indexOf(record->content);
        if (idx >= 0) {
          if (auto *page = qobject_cast<ExtensionsPage *>(record->content.data())) {
            page->refresh();
            if (id.isEmpty()) page->showList();
            else page->showDetails(id);
          }
          switchTab(idx);
          return;
        }
      }
    }
  }
  auto *page = createExtensionsPage();
  if (!id.isEmpty()) page->showDetails(id);
  openInternalTab(page, I18n::text(QStringLiteral("extensions.toolbar.title")),
                  BrowserIcons::icon(BrowserIcon::Extensions), QStringLiteral("extensions"));
  if (auto *gecko = qobject_cast<dalinira::engine::GeckoBackend *>(
          dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
      gecko && gecko->session())
    gecko->session()->listExtensions();
}

void BrowserWindow::showArchive() {
  if (!services_.tabArchiver || !services_.tabManager || !archiveWindows(services_.profileService).contains(this)) return;
  const auto existing = services_.tabManager->findInternal(this, QStringLiteral("archive"));
  if (const auto *record = existing.isNull() ? nullptr : services_.tabManager->record(existing); record && record->content) {
    if (const int index = pageStack_->indexOf(record->content); index >= 0) {
      switchTab(index);
      return;
    }
  }
  // The page can be dragged to another window: always the one it is in now.
  const auto page = std::make_shared<QPointer<dalinira::ArchivePage>>();
  const auto host = [page] { return *page ? qobject_cast<BrowserWindow *>((*page)->window()) : nullptr; };
  dalinira::ArchivePage::Hooks hooks;
  hooks.icon = [host](const QUrl &url) {
    const auto *window = host();
    const QIcon known = window ? cachedNewTabFavicon(window->services_.profileService, url) : QIcon();
    return known.isNull() ? platformPresetFavicon(url) : known;
  };
  hooks.container = [host](int id) {
    const auto *window = host();
    return window ? dalinira::ArchivePage::Container{window->containerDisplayName(id), window->containerDeleted(id)}
                  : dalinira::ArchivePage::Container{};
  };
  hooks.workspace = [host](const QUuid &id) {
    const auto *window = host();
    if (!window || !window->workspacesActive()) return QString();
    const auto *registry = window->workspaceRegistry();
    const auto workspace = registry->find(registry->resolve(id));
    return workspace ? workspace->name : QString();
  };
  hooks.reopen = [host](const QSet<QUuid> &entries, bool show) {
    auto *window = host();
    return window ? window->reopenArchivedTabs(entries, show) : dalinira::ReopenedTabs{};
  };
  *page = new dalinira::ArchivePage(services_.tabArchiver, hooks);
  openInternalTab(*page, I18n::text(QStringLiteral("settings.tab_archive.card")), BrowserIcons::icon(BrowserIcon::Clock),
                  QStringLiteral("archive"));
}

ExtensionsPage *BrowserWindow::createExtensionsPage() {
  const auto session = [] {
    auto *gecko = qobject_cast<dalinira::engine::GeckoBackend *>(
        dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
    return QPointer<dalinira::engine::GeckoSession>(gecko ? gecko->session() : nullptr);
  };
  // The host's answer to one request, for the page: an error code, or data.
  const auto answer = [this](dalinira::engine::GeckoRequest *request, const QString &stagingError,
                             ExtensionsPage::HostCallback done) {
    if (!request) {
      done(stagingError.isEmpty() ? QStringLiteral("session-not-ready") : stagingError, {});
      return;
    }
    connect(request, &dalinira::engine::GeckoRequest::finished, this,
            [done](const QString &status, const QJsonObject &result) {
      if (status == QLatin1String("completed")) done({}, result.value(QStringLiteral("data")).toObject());
      else done(result.value(QStringLiteral("code")).toString(QStringLiteral("command-failed")), {});
    });
  };
  ExtensionsPage::Hooks hooks;
  hooks.readOnly = isIncognito();
  hooks.extensions = [session] {
    const auto current = session();
    return current ? current->extensionRegistry()->extensions() : QList<dalinira::engine::ExtensionInfo>{};
  };
  hooks.refresh = [session] {
    if (const auto current = session()) current->listExtensions();
  };
  hooks.manage = [this](const QString &id, const QString &operation) { manageExtension(id, operation); };
  hooks.checkUpdate = [this, session](const QString &id) {
    const auto current = session();
    auto *request = current && !id.isEmpty() ? current->manageExtension(id, QStringLiteral("check_update")) : nullptr;
    if (!request) return;
    connect(request, &dalinira::engine::GeckoRequest::finished, this,
            [this](const QString &status, const QJsonObject &result) {
      const QJsonObject data = result.value(QStringLiteral("data")).toObject();
      if (status != QLatin1String("completed") || !data.value(QStringLiteral("error")).toString().isEmpty()) {
        QMessageBox::information(this, I18n::text(QStringLiteral("settings.category.extensions")),
                                 I18n::text(QStringLiteral("settings.extensions.update_check_failed")));
      } else if (data.value(QStringLiteral("availableVersion")).toString().isEmpty()) {
        QMessageBox::information(this, I18n::text(QStringLiteral("settings.category.extensions")),
                                 I18n::text(QStringLiteral("settings.extensions.update_up_to_date")));
      }
    });
  };
  hooks.installUpdate = [session](const QString &id) {
    if (const auto current = session(); current && !id.isEmpty()) current->installExtensionUpdate(id);
  };
  if (!isIncognito()) {
    hooks.prepareInstall = [session, answer](const QString &path, ExtensionsPage::HostCallback done) {
      const auto current = session();
      QString error;
      answer(current ? current->prepareExtensionInstall(path, &error) : nullptr, error, std::move(done));
    };
    hooks.commitInstall = [session, answer](const QString &installId, bool accept, bool allowPrivate,
                                            ExtensionsPage::HostCallback done) {
      const auto current = session();
      answer(current ? current->commitExtensionInstall(installId, accept, allowPrivate) : nullptr, {},
             std::move(done));
    };
    // "Find more extensions": addons.mozilla.org in a new (Gecko) tab; its
    // "Add to Firefox" asks in DaliNira's install dialog (installRequested).
    hooks.openAmo = [this](const QUrl &url) {
      if (url.scheme() == QLatin1String("https") &&
          (url.host() == QLatin1String("addons.mozilla.org") || url == ExtensionsPage::supportUrl()))
        addNewTab(url);
    };
    // "Check for updates" (the tools menu): every extension the policy
    // allows, then one answer.
    hooks.checkAllUpdates = [this, session] {
      const auto current = session();
      if (!current) return;
      QStringList ids;
      for (const auto &info : current->extensionRegistry()->extensions())
        if (info.policyAllowed) ids.append(info.id);
      if (ids.isEmpty()) {
        QMessageBox::information(this, I18n::text(QStringLiteral("extensions.page.title")),
                                 I18n::text(QStringLiteral("extensions.page.updates_none_found")));
        return;
      }
      struct Tally {
        int pending = 0;
        int failed = 0;
        QStringList available;
      };
      auto tally = std::make_shared<Tally>();
      tally->pending = int(ids.size());
      const QPointer<BrowserWindow> self(this);
      const auto finish = [self, tally] {
        if (--tally->pending > 0 || !self) return;
        QString text;
        if (!tally->available.isEmpty())
          text = I18n::text(QStringLiteral("extensions.page.updates_found")).arg(tally->available.join(QStringLiteral(", ")));
        else if (tally->failed > 0)
          text = I18n::text(QStringLiteral("settings.extensions.update_check_failed"));
        else
          text = I18n::text(QStringLiteral("extensions.page.updates_none_found"));
        QMessageBox::information(self, I18n::text(QStringLiteral("extensions.page.title")), text);
      };
      for (const QString &id : ids) {
        auto *request = current->manageExtension(id, QStringLiteral("check_update"));
        if (!request) {
          ++tally->failed;
          finish();
          continue;
        }
        const QString name = current->extensionRegistry()->find(id) ? current->extensionRegistry()->find(id)->name : id;
        connect(request, &dalinira::engine::GeckoRequest::finished, this,
                [tally, finish, name](const QString &status, const QJsonObject &result) {
          const QJsonObject data = result.value(QStringLiteral("data")).toObject();
          if (status != QLatin1String("completed") || !data.value(QStringLiteral("error")).toString().isEmpty())
            ++tally->failed;
          else if (!data.value(QStringLiteral("availableVersion")).toString().isEmpty())
            tally->available.append(name);
          finish();
        });
      }
    };
    hooks.autoUpdate = [] { return dalinira::engine::GeckoBackend::extensionAutoUpdate(); };
    hooks.setAutoUpdate = [](bool enabled) {
      dalinira::engine::GeckoBackend::setExtensionAutoUpdate(enabled);
      if (auto *gecko = qobject_cast<dalinira::engine::GeckoBackend *>(
              dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko)))
        gecko->applyExtensionPolicy();
    };
  }
  hooks.applyTheme = [this](const QString &themeId) {
    if (!dalinira::theme::isValidThemeId(themeId) || !dalinira::theme::setActiveThemeId(themeId)) return;
    // A DaliNira theme replaces a worn Firefox theme.
    if (!isIncognito()) takeOffFirefoxTheme();
    applyAppearanceToAllWindows(dalinira::layout::appearanceThemeToString(dalinira::layout::currentAppearanceTheme()));
  };
  hooks.firefoxThemes = [session] {
    const auto current = session();
    return current ? current->extensionRegistry()->themes() : QList<dalinira::engine::ThemeAddonInfo>{};
  };
  hooks.setAppearanceMode = [](const QString &mode) {
    const auto theme = dalinira::layout::appearanceThemeFromString(mode);
    if (dalinira::layout::appearanceThemeToString(theme) != mode) return;
    dalinira::layout::setPersistedAppearanceTheme(theme);
    applyAppearanceToAllWindows(mode);
  };
  hooks.openSettings = [this](const QString &section) {
    showSettings(section == QLatin1String("appearance") ? SettingsPage::Category::Appearance
                                                        : SettingsPage::Category::Startup);
  };
  return new ExtensionsPage(std::move(hooks));
}

dalinira::tor::TorBrowserService *BrowserWindow::torService() const {
  return services_.torService ? services_.torService : ownedTorService_;
}

bool BrowserWindow::isActiveTabTor() const {
  const int idx = tabStrip_ ? tabStrip_->currentIndex() : -1;
  return idx >= 0 && idx < tabs_.size() && tabs_[idx].isTor;
}

void BrowserWindow::updateTorTabVisuals() {
  updateNotesPanel();
  if (!torBanner_) return;
  const bool activeTor = isActiveTabTor();
  if (omnibox_) omnibox_->setAcceptDrops(!activeTor);
  torBanner_->setVisible(activeTor);
  if (activeTor) torBanner_->refreshState();
}

int BrowserWindow::openTorTab(const QUrl &url) {
  return addTorTab(url, {}, true);
}

// Without the toolbar button: a Tor tab where Tor is connected, else the
// button's popup (which connects) under the main menu.
void BrowserWindow::openTorFromMenu() {
  auto *tor = torService();
  if (!tor) return;
  if (tor->canOpenTorTab()) openTorTab();
  else if (torButton_ && mainMenuBtn_) torButton_->openPopupUnder(mainMenuBtn_);
}

// What simple mode changes in this window beyond the features themselves
// (they announce their own change).
void BrowserWindow::connectSimpleMode() {
  dalinira::core::SimpleMode::watch(this, {}, [this] {
    if (dalinira::core::SimpleMode::enabled()) {
      dismissTranslateBubble();
      if (hoverCard_) hoverCard_->hideCard();
    }
    updateTranslateActionVisibility();
    updateInstallAppAction();
    syncNewTabViews();
  });
  connect(&dalinira::notes::NotesSettings::instance(), &dalinira::notes::NotesSettings::enabledChanged, this,
          [this](bool on) {
    if (!on && notesPanel_) toggleNotesPanel();
  });
}

void BrowserWindow::toggleNotesPanel() {
  if (notesPanel_) {
    delete notesPanel_.data();  // writes what is not saved yet
    if (privateNotes_ && privateNotes_->isEmpty()) privateNotes_.reset();
    if (torNotes_ && torNotes_->isEmpty()) torNotes_.reset();
    if (auto *view = currentEngineView()) view->setFocus(Qt::OtherFocusReason);
    return;
  }
  if (webApp_ || !bodyLayout_ || !dalinira::notes::NotesSettings::instance().enabled()) return;
  auto *panel = new dalinira::notes::NotesPanel(bodyContainer_);
  notesPanel_ = panel;
  // Queued: the panel is deleted by it.
  connect(panel, &dalinira::notes::NotesPanel::closeRequested, this, [this] { if (notesPanel_) toggleNotesPanel(); },
          Qt::QueuedConnection);
  // Beside the page on its right, in every layout; a docked right side
  // panel or icon strip stays at the window's edge.
  bodyLayout_->insertWidget(bodyLayout_->indexOf(pageStack_) + 1, panel);
  updateNotesPanel();
  if (panel->store() && dalinira::notes::NotesStore::siteKey(currentTabUrl()).isEmpty())
    panel->setSection(dalinira::notes::NotesPanel::Section::General);
  if (panel->isVisible()) panel->focusFirst();
}

// The notes that belong to the tab on screen. A private window and a Tor
// tab have notes of their own, in memory; the saved ones never show there.
void BrowserWindow::updateNotesPanel() {
  if (!notesPanel_) return;
  using dalinira::notes::NotesPanel;
  using dalinira::notes::NotesStore;
  notesPanel_->setVisible(!isWebFullScreen_);
  QUrl page = currentTabUrl();
  // The document that is there, not an address still on its way.
  if (auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(currentEngineView());
      gecko && gecko->documentUrl().isValid() && !gecko->documentUrl().isEmpty())
    page = gecko->documentUrl();
  if (isActiveTabTor()) {
    if (!torNotes_) torNotes_ = std::make_shared<NotesStore>(QString());
    notesPanel_->setContext(torNotes_, NotesPanel::Privacy::TorTab, NotesStore::siteKey(page));
  } else if (isIncognito() || !services_.profileService || services_.profileService->isPrivate()) {
    if (!privateNotes_) privateNotes_ = std::make_shared<NotesStore>(QString());
    notesPanel_->setContext(privateNotes_, NotesPanel::Privacy::PrivateWindow, NotesStore::siteKey(page));
  } else {
    const QString file = QDir(services_.profileService->profilePath()).filePath(QStringLiteral("notes.json"));
    notesPanel_->setContext(NotesStore::shared(file), NotesPanel::Privacy::Kept, NotesStore::siteKey(page));
  }
}

dalinira::engine::GeckoBackend *BrowserWindow::ensureTorBackend(QString *error) {
  using namespace dalinira::engine;
  if (torBackend_) return torBackend_;
#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
  auto *tor = torService();
  const QString runtimeRoot = QDir(tor->ephemeralRootDirectory()).filePath(QStringLiteral("identities"));
  const QString displayRoot = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
  GeckoBackend::Config config;
  QStringList problems;
  const auto runtime = GeckoRuntime::validate(config.runtime, &problems);
  if (!runtime.isValid()) {
    *error = problems.join(QStringLiteral("\n"));
    return nullptr;
  }
  config.display = GeckoHostProcess::Display::SoftwareWaylandPrototype;
  config.nativeDisplay = wayland::GeckoWaylandHostConnection::createTorJailedSoftware(displayRoot, runtime.executable);
  config.isolated = true;

  auto backend = std::make_unique<GeckoBackend>(config, this);
  GeckoSession::Config sessionConfig;
  sessionConfig.runtime = config.runtime;
  sessionConfig.runtimeRoot = runtimeRoot;
  sessionConfig.display = config.display;
  sessionConfig.nativeDisplay = config.nativeDisplay;
  sessionConfig.multiWindow = true;
  sessionConfig.standardFontsRoot = config.standardFontsRoot;

  dalinira::tor::TorJailedGeckoHost::SessionOptions options;
  if (tor->offlinePageFixture()) {
    options.profile.httpsOnlyMode = false;
    options.profile.remoteSettingsPolicy = dalinira::tor::TorRemoteSettingsPolicy::LocalDumpOnly;
  }
  if (services_.profileService) options.forbiddenNormalDirectories << services_.profileService->profilePath();
  if (auto *normal = qobject_cast<GeckoBackend *>(EngineBackend::instance()))
    options.forbiddenNormalDirectories << normal->dataDirectory();

  if (!dalinira::tor::TorJailedGeckoHost::startSession(*tor->controller(), *backend->session(),
                                                    sessionConfig, options, error)) {
    return nullptr;
  }
  const QPointer<GeckoBackend> thisBackend(backend.get());
  connect(backend->session(), &GeckoSession::disconnected, this, [this, thisBackend](const QString &reason) {
    if (thisBackend && torBackend_ == thisBackend &&
        thisBackend->session()->state() == GeckoSession::State::Disconnected) {
      stopTorTabSession(reason);
    }
  }, Qt::QueuedConnection);
  torBackend_ = backend.release();
  return torBackend_;
#else
  *error = I18n::text(QStringLiteral("tor.wayland_required"));
  return nullptr;
#endif
}

int BrowserWindow::addTorTab(const QUrl &url, const QString &hostTabId, bool activate) {
  auto *tor = torService();
  if (!tor || !tor->canOpenTorTab() || webApp_) return -1;
  if (!url.isEmpty() && (!url.isValid() ||
      (url.scheme() != QLatin1String("http") && url.scheme() != QLatin1String("https")))) return -1;

  QString error;
  auto *backend = ensureTorBackend(&error);
  auto *page = new TorTabPage(pageStack_);
  page->setObjectName(QStringLiteral("torIsolatedTabSurface"));
  page->setProperty("dalinira-tor-tab", true);
  auto *card = new QLabel(page);
  card->setObjectName(QStringLiteral("torFailClosedCard"));
  card->setTextFormat(Qt::PlainText);
  card->setWordWrap(true);
  card->setAlignment(Qt::AlignCenter);
  card->setMargin(32);
  page->addWidget(card);

  BrowserTabInfo info;
  info.id = s_tabIdSequence.fetch_add(1);
  info.title = I18n::text(QStringLiteral("tor.tab_title"));
  info.icon = BrowserIcons::appIcon();
  info.content = page;
  info.isTor = true;
  info.workspaceId = activeWorkspace();
  dalinira::engine::GeckoEngineView *view = nullptr;
  if (backend) {
    if (!hostTabId.isEmpty()) backend->adoptHostTab(hostTabId);
    view = qobject_cast<dalinira::engine::GeckoEngineView *>(backend->createView(page));
    view->setAcceptDrops(false);
    page->addWidget(view);
    page->setCurrentWidget(view);
    info.engineView = view;
    wireTorViewSignals(view, info.id);
    if (url.isEmpty() && hostTabId.isEmpty()) {
      // Empty Tor tab: local landing page (no network, no normal-profile data).
      // Its input is navigated only by this tab's isolated Tor Gecko view.
      auto *landing = new dalinira::tor::TorNewTabPage(tor, page);
      page->addWidget(landing);
      page->setCurrentWidget(landing);
      const QPointer<dalinira::engine::GeckoEngineView> torView(view);
      const QPointer<QStackedWidget> torPage(page);
      const auto showView = [torView, torPage] {
        if (torView && torPage && torPage->indexOf(torView) >= 0) torPage->setCurrentWidget(torView);
      };
      connect(view, &dalinira::engine::EngineView::urlChanged, landing, [showView](const QUrl &loaded) {
        if (loaded.isValid() && !loaded.isEmpty() && loaded != QUrl(QStringLiteral("about:blank"))) showView();
      });
      connect(view, &dalinira::engine::EngineView::loadStarted, landing, showView);
      connect(landing, &dalinira::tor::TorNewTabPage::searchSubmitted, this,
              [this, torView, showView](const QString &input) {
        auto *service = torService();
        if (!torView || !service || !service->canOpenTorTab()) {
          updateTorTabVisuals();
          return;
        }
        const auto resolution = dalinira::core::AddressInputResolver::resolve(
            input, QStringLiteral("DuckDuckGo"), QLocale::system());
        const QUrl target = resolution.url;
        if (!target.isValid() ||
            (target.scheme() != QLatin1String("http") && target.scheme() != QLatin1String("https"))) {
          return;
        }
        showView();
        torView->load(target);
        torView->setFocus(Qt::OtherFocusReason);
      });
    }
  } else {
    card->setText(I18n::text(QStringLiteral("tor.tab_open_failed")).arg(error));
  }

  const int index = tabs_.size();
  tabs_.append(info);
  pageStack_->addWidget(page);
  tabStrip_->insertTab(index, info.id, info.title, info.icon);
  tabStrip_->setTabTor(index, true);
  if (activate || index == 0) switchTab(index);
  else syncBackgroundTabInsertion();
  if (view && !url.isEmpty()) view->load(url);
  if (auto *landing = page->findChild<dalinira::tor::TorNewTabPage *>(); landing && activate) {
    QTimer::singleShot(0, landing->searchField(), [field = QPointer<QLineEdit>(landing->searchField())] {
      if (field && field->isVisible()) field->setFocus(Qt::OtherFocusReason);
    });
  }
  return index;
}

dalinira::engine::GeckoBackend *BrowserWindow::torGeckoBackend() const {
  return torBackend_;
}

void BrowserWindow::wireTorViewSignals(dalinira::engine::GeckoEngineView *view, uint64_t tabId) {
  using dalinira::engine::EngineView;
  const auto isCurrent = [this, view] { return currentEngineView() == view; };
  connect(view, &EngineView::urlChanged, this, [this, tabId, isCurrent](const QUrl &url) {
    const int index = findIndexByTabId(tabId);
    if (index < 0) return;
    tabs_[index].url = url;
    if (isCurrent()) updateOmniboxForCurrentTab();
  });
  connect(view, &EngineView::titleChanged, this, [this, tabId, isCurrent](const QString &title) {
    const int index = findIndexByTabId(tabId);
    if (index < 0) return;
    tabs_[index].title = title.isEmpty() ? I18n::text(QStringLiteral("tor.tab_title")) : title;
    tabStrip_->setTabTitle(index, tabs_[index].title);
    if (isCurrent()) setWindowTitle(windowTitleForPage(tabs_[index].title));
  });
  connect(view, &EngineView::navigationStateChanged, this, [this, isCurrent] {
    if (isCurrent()) updateNavButtons();
  });
  const auto setLoading = [this, tabId, isCurrent](bool loading) {
    const int index = findIndexByTabId(tabId);
    if (index < 0) return;
    tabs_[index].isLoading = loading;
    tabStrip_->setTabLoading(index, loading);
    if (isCurrent()) {
      updateReloadStopButton(loading);
      if (!loading) progressBar_->hide();
    }
  };
  connect(view, &EngineView::loadStarted, this, [setLoading] { setLoading(true); });
  connect(view, &EngineView::loadFinished, this, [setLoading](bool) { setLoading(false); });
  connect(view, &EngineView::loadProgress, this, [this, isCurrent](int progress) {
    if (!isCurrent()) return;
    progressBar_->setValue(progress);
    progressBar_->setVisible(progress < 100);
  });
  connect(view, &EngineView::newWindowRequested, this, [this](const QUrl &url) {
    if (!url.isEmpty()) openTorTab(url);
  });
  connect(view, &EngineView::windowCloseRequested, this, [this, tabId] {
    closeTabForWindowClose(tabId);
  });
  connect(view, &dalinira::engine::GeckoEngineView::contentTabOpened, this,
          [this](const QString &hostTabId, bool activate, bool) { addTorTab({}, hostTabId, activate); });
  connect(view, &EngineView::linkContextMenuRequested, this,
          [this, view, isCurrent](const QUrl &url, const QString &, const QPoint &globalPos) {
    if (!isCurrent() || (url.scheme() != QLatin1String("http") && url.scheme() != QLatin1String("https"))) return;
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    connect(view, &EngineView::contextMenuDismissRequested, menu, &QMenu::close);
    connect(view, &QObject::destroyed, menu, &QMenu::close);
    connect(menu->addAction(I18n::text(QStringLiteral("tor.context_open_link"))), &QAction::triggered,
            view, [this, url, isCurrent] { if (isCurrent()) openTorTab(url); });
    activeContentContextMenu_ = menu;
    menu->popup(globalPos);
  });
}

void BrowserWindow::stopTorTabSession(const QString &reason) {
  auto *backend = torBackend_.data();
  torBackend_.clear();
  torNotes_.reset();  // gone with the Tor session
  if (backend) {
    backend->session()->disconnect(this);
    if (backend->session()->state() != dalinira::engine::GeckoSession::State::Stopped)
      backend->session()->forceStopHost(reason);
    backend->deleteLater();
  }
  if (!reason.isEmpty()) {
    for (int i = 0; i < tabs_.size(); ++i) {
      auto &tab = tabs_[i];
      if (!tab.isTor) continue;
      auto *page = qobject_cast<QStackedWidget *>(tab.content.data());
      auto *card = page->findChild<QLabel *>(QStringLiteral("torFailClosedCard"));
      if (tab.engineView) {
        tab.engineView->disconnect(this);
        tab.engineView->setEngineActive(false);
        tab.engineView->deleteLater();
        tab.engineView.clear();
      }
      tab.isLoading = false;
      tabStrip_->setTabLoading(i, false);
      card->setText(I18n::text(QStringLiteral("tor.session_stopped_safely")).arg(reason));
      page->setCurrentWidget(card);
    }
    if (isActiveTabTor()) {
      progressBar_->hide();
      updateNavButtons();
      updateReloadStopButton(false);
    }
  }
  updateTorTabVisuals();
}

bool BrowserWindow::closeTorTabs(bool keepWindowOpen) {
  bool closed = false;
  for (int i = tabs_.size() - 1; i >= 0; --i) {
    if (!tabs_[i].isTor) continue;
    closeTabNow(i, false, keepWindowOpen);
    closed = true;
  }
  return closed;
}

LangPasswordPopup *BrowserWindow::ensureLangPasswordPopup() {
  if (!services_.profileService || !services_.profileService->credentialVault()) return nullptr;
  if (!langPasswordPopup_) {
    langPasswordPopup_ = new LangPasswordPopup(services_.profileService->credentialVault(), this);
    connect(langPasswordPopup_, &LangPasswordPopup::fillRecordRequested,
            this, &BrowserWindow::fillCurrentPageFromVaultRecord);
    connect(langPasswordPopup_, &LangPasswordPopup::unlockAndFillRequested,
            this, &BrowserWindow::fillCurrentPageFromVault);
    connect(langPasswordPopup_, &LangPasswordPopup::openManagerRequested,
            this, &BrowserWindow::showPasswords);
    connect(langPasswordPopup_, &LangPasswordPopup::createVaultRequested,
            this, &BrowserWindow::showPasswords);
    connect(langPasswordPopup_, &LangPasswordPopup::credentialSaved, this,
            [this](const QString &origin, const QIcon &siteIcon) {
      if (!services_.profileService) return;
      const QUrl originUrl(origin);
      if (!siteIcon.isNull()) {
        cacheNewTabFavicon(services_.profileService, originUrl, siteIcon);
      } else if (cachedNewTabFavicon(services_.profileService, originUrl).isNull() &&
                 QGuiApplication::platformName() != QLatin1String("offscreen")) {
        fetchFaviconFromNetwork(originUrl, {});
      }
    });
  }
  return langPasswordPopup_;
}

LangPasswordInlineKey *BrowserWindow::ensureLangPasswordInlineKey() {
  if (!langPasswordInlineKey_) {
    langPasswordInlineKey_ = new LangPasswordInlineKey(this);
    connect(langPasswordInlineKey_, &LangPasswordInlineKey::triggered,
            this, &BrowserWindow::triggerInlineKeyAutofill);
  }
  return langPasswordInlineKey_;
}

bool BrowserWindow::tabHasActiveLoginForm(int tabIndex, const QString &origin) const {
  if (tabIndex < 0 || tabIndex >= tabs_.size() || origin.isEmpty()) return false;
  const auto &tab = tabs_.at(tabIndex);
  if (!tab.engineView || tab.isInternal || tab.isTor || tab.loginFormDocumentId.isEmpty()) return false;
  return tab.loginFormDocumentId == tab.engineView->documentId() &&
         tab.loginFormOrigin.compare(origin, Qt::CaseInsensitive) == 0;
}

void BrowserWindow::triggerInlineKeyAutofill() {
  if (isIncognito() || isActiveTabTor() || !services_.profileService) return;
  auto *vault = services_.profileService->credentialVault();
  if (!vault || !vault->exists()) return;
  const int tabIndex = tabStrip_ ? tabStrip_->currentIndex() : -1;
  if (tabIndex < 0 || tabIndex >= tabs_.size()) return;
  const QUrl pageUrl = tabActionUrl(tabIndex);
  const QString origin = CredentialVaultManager::canonicalHttpsOrigin(pageUrl);
  if (origin.isEmpty() || !vault->hasSavedOriginForUi(QUrl(origin))) return;

  // Logins readable right now (unlocked vaults only).
  const QVector<CredentialMetadata> matches = vault->forOrigin(pageUrl);
  if (matches.size() == 1) {
    // Single saved login: fill directly (re-authenticating first when the
    // authorization window has expired), without opening the popup.
    fillCurrentPageFromVaultRecord(matches.first().id);
    return;
  }
  if (matches.size() > 1) {
    if (auto *popup = ensureLangPasswordPopup()) {
      const QUrl originUrl(origin);
      const QIcon siteIcon = resolveSiteIconForOrigin(tabIndex, originUrl);
      popup->showQuickAutofill(toolbarFeatureAnchor(passwordsBtn_), pageUrl, siteIcon,
                               tabHasActiveLoginForm(tabIndex, origin), true);
    }
    return;
  }
  // Requirement 7: the login sits in a locked vault (its origin hint matched):
  // unlock and fill directly without opening the popup.
  fillCurrentPageFromVault();
}

QIcon BrowserWindow::resolveSiteIconForOrigin(int tabIndex, const QUrl &originUrl) const {
  if (tabIndex >= 0 && tabIndex < tabs_.size()) {
    const auto &tab = tabs_.at(tabIndex);
    // Only use a real favicon delivered by the page itself, never a placeholder.
    if (tab.pageIconReported && !tab.icon.isNull()) return tab.icon;
    if (tab.engineView && !tab.engineView->icon().isNull()) return tab.engineView->icon();
  }
  const QString host = originUrl.host();
  if (!host.isEmpty()) {
    for (const auto &tab : tabs_) {
      if (!tab.pageIconReported || tab.isInternal || tab.icon.isNull()) continue;
      if (tab.url.host().compare(host, Qt::CaseInsensitive) == 0) return tab.icon;
    }
  }
  if (services_.profileService) {
    const QIcon cached = cachedNewTabFavicon(services_.profileService, originUrl);
    if (!cached.isNull()) return cached;
  }
  return {};
}

void BrowserWindow::toggleLangPasswordPopup() {
  if (auto *tor = torService(); tor && !tor->guardQtService(isActiveTabTor(), dalinira::tor::TorQtService::LangPasswordVault)) {
    return;
  }
  if (langPasswordPopup_ && langPasswordPopup_->isVisible()) {
    langPasswordPopup_->dismiss();
    return;
  }
  if (isIncognito() || !services_.profileService || !services_.profileService->credentialVault()) {
    showPasswords();
    return;
  }
  auto *vault = services_.profileService->credentialVault();
  // If user has no vault yet, open Lang Password setup directly.
  if (!vault->exists()) {
    showPasswords();
    return;
  }
  const int tabIndex = tabStrip_ ? tabStrip_->currentIndex() : -1;
  if (tabIndex < 0 || tabIndex >= tabs_.size() || tabs_.at(tabIndex).isInternal || tabs_.at(tabIndex).isTor) {
    showPasswords();
    return;
  }
  const QUrl pageUrl = tabActionUrl(tabIndex);
  const QString origin = CredentialVaultManager::canonicalHttpsOrigin(pageUrl);
  if (origin.isEmpty()) {
    showPasswords();
    return;
  }
  if (langPasswordInlineKey_) langPasswordInlineKey_->dismiss();
  if (auto *popup = ensureLangPasswordPopup()) {
    const QUrl originUrl(origin);
    const QIcon siteIcon = resolveSiteIconForOrigin(tabIndex, originUrl);
    const bool hasSaved = vault->hasSavedOriginForUi(originUrl);
    const bool hasLoginForm = tabHasActiveLoginForm(tabIndex, origin);
    popup->showQuickAutofill(toolbarFeatureAnchor(passwordsBtn_), pageUrl, siteIcon, hasLoginForm, hasSaved);
    if (siteIcon.isNull() && QGuiApplication::platformName() != QLatin1String("offscreen")) {
      fetchFaviconFromNetwork(originUrl, [this, origin](const QIcon &fetched) {
        if (!fetched.isNull() && langPasswordPopup_ && langPasswordPopup_->isVisible()) {
          langPasswordPopup_->updateSiteIcon(origin, fetched);
        }
      });
    }
  }
}

void BrowserWindow::showPasswords() {
  if (auto *tor = torService(); tor && !tor->guardQtService(isActiveTabTor(), dalinira::tor::TorQtService::LangPasswordVault)) {
    return;
  }
  showLangPassword(LangPasswordPage::Section::Vault);
}

void BrowserWindow::showLangPassword(LangPasswordPage::Section section) {
  if (auto *tor = torService(); tor && !tor->guardQtService(isActiveTabTor(), dalinira::tor::TorQtService::LangPasswordVault)) {
    return;
  }
  if (services_.tabManager) {
    const auto existingId = services_.tabManager->findInternal(this, QStringLiteral("lang-password"));
    if (!existingId.isNull()) {
      const auto *record = services_.tabManager->record(existingId);
      if (record && record->content) {
        const int idx = pageStack_->indexOf(record->content);
        if (idx >= 0) {
          if (auto *page = qobject_cast<LangPasswordPage *>(record->content.data()))
            page->selectSection(section);
          switchTab(idx);
          return;
        }
      }
    }
  }
  if (!services_.profileService || !services_.profileService->credentialVault()) return;
  auto *page = new LangPasswordPage(services_.profileService);
  page->selectSection(section);
  // Site icons from live open tabs, DaliNira's favicon cache, or direct
  // cookie-free /favicon.ico fetch (always preferring the real site icon).
  page->vaultPage()->setFaviconLookup(
      [this, profile = QPointer<BrowserProfileService>(services_.profileService),
       owner = QPointer<LangPasswordPage>(page)](
          const QUrl &url, PasswordManagerPage::FaviconResultCallback callback) {
        if (!profile) return;
        const QString host = url.host();
        if (!host.isEmpty()) {
          for (const auto &tab : tabs_) {
            if (!tab.pageIconReported || tab.isInternal || tab.icon.isNull()) continue;
            if (tab.url.host().compare(host, Qt::CaseInsensitive) == 0) {
              cacheNewTabFavicon(profile, url, tab.icon);
              callback(tab.icon, url);
              return;
            }
          }
        }
        const QIcon cached = cachedNewTabFavicon(profile, url);
        if (!cached.isNull()) {
          callback(cached, url);
          return;
        }
        if (owner && QGuiApplication::platformName() != QLatin1String("offscreen")) {
          fetchFaviconFromNetwork(url, [owner, url, callback](const QIcon &fetched) {
            if (owner && !fetched.isNull()) callback(fetched, url);
          });
        }
      });
  openInternalTab(page, QStringLiteral("Lang Password"), BrowserIcons::icon(BrowserIcon::LangPassword), QStringLiteral("lang-password"));
}

void BrowserWindow::showAudioEffects() {
  // A web app window: in its panel, over the playing page.
  if (webApp_) { showWebAppPanelPage(QStringLiteral("sound_effects")); return; }
  if (services_.tabManager) {
    const auto existingId = services_.tabManager->findInternal(this, QStringLiteral("audio-effects"));
    if (!existingId.isNull()) {
      const auto *record = services_.tabManager->record(existingId);
      if (record && record->content) {
        const int idx = pageStack_->indexOf(record->content);
        if (idx >= 0) { switchTab(idx); return; }
      }
    }
  }
  auto *page = new AudioEffectsPage(services_.audioEffects);
  page->setSiteIconProvider([window = QPointer<BrowserWindow>(this)](const QUrl &url) {
    return window ? window->bookmarkFavicon(url) : QIcon();
  });
  connect(page, &AudioEffectsPage::eqPresetBrowserRequested, this, &BrowserWindow::showEqPresetBrowser);
  openInternalTab(page, I18n::text(QStringLiteral("menu.audio_effects")), QIcon(QStringLiteral(":/side-widget-icons/sound-effects.svg")), QStringLiteral("audio-effects"));
}

void BrowserWindow::showEqPresetBrowser() {
  if (webApp_) { showWebAppPanelPage(QStringLiteral("eq_presets")); return; }
  if (services_.tabManager) {
    const auto existingId = services_.tabManager->findInternal(this, QStringLiteral("eq-presets"));
    if (!existingId.isNull()) {
      const auto *record = services_.tabManager->record(existingId);
      if (record && record->content) {
        const int idx = pageStack_->indexOf(record->content);
        if (idx >= 0) { switchTab(idx); return; }
      }
    }
  }
  auto *page = new EqPresetPage(services_.audioEffects);
  connect(page, &EqPresetPage::backRequested, this, [this, page] {
    showAudioEffects();
    if (auto *effects = qobject_cast<AudioEffectsPage *>(pageStack_->currentWidget())) effects->showModule("eq32");
    const int index = pageStack_->indexOf(page);
    if (index >= 0) closeTab(index);
  }, Qt::QueuedConnection);
  openInternalTab(page, I18n::text(QStringLiteral("menu.eq_presets")), QIcon(QStringLiteral(":/side-widget-icons/eq-presets.svg")), QStringLiteral("eq-presets"));
}

void BrowserWindow::showSongFinder() {
  if (auto *tor = torService(); tor && !tor->guardQtService(isActiveTabTor(), dalinira::tor::TorQtService::SongRecognition)) {
    return;
  }
  if (webApp_) { showWebAppPanelPage(QStringLiteral("song_recognition")); return; }
  if (services_.tabManager) {
    const auto existingId = services_.tabManager->findInternal(this, QStringLiteral("song-finder"));
    if (!existingId.isNull()) {
      const auto *record = services_.tabManager->record(existingId);
      if (record && record->content) {
        const int idx = pageStack_->indexOf(record->content);
        if (idx >= 0) { switchTab(idx); return; }
      }
    }
  }
  auto *page = new SongFinderPage(services_.songRecognition);
  connect(page, &SongFinderPage::openPreferencesRequested, this, &BrowserWindow::showSongFinderSettings);
  connect(page, &SongFinderPage::openUrlRequested, this, [this](const QUrl &url) { addNewTab(url); });
  openInternalTab(page, QStringLiteral("DaliNira Pulse"), QIcon(QStringLiteral(":/side-widget-icons/pulse.svg")), QStringLiteral("song-finder"));
}

void BrowserWindow::showSongFinderSettings() {
  if (webApp_) { showWebAppPanelPage(QStringLiteral("song_recognition_settings")); return; }
  if (services_.tabManager) {
    const auto existingId = services_.tabManager->findInternal(this, QStringLiteral("song-finder-settings"));
    if (!existingId.isNull()) {
      const auto *record = services_.tabManager->record(existingId);
      if (record && record->content) {
        const int idx = pageStack_->indexOf(record->content);
        if (idx >= 0) { switchTab(idx); return; }
      }
    }
  }
  auto *page = new SongFinderSettingsPage(services_.songFinderSettings);
  connect(page, &SongFinderSettingsPage::closeTabRequested, this, [this] { showSongFinder(); });
  openInternalTab(page, I18n::text(QStringLiteral("pulse.settings_tab_title")), BrowserIcons::icon(BrowserIcon::Settings), QStringLiteral("song-finder-settings"));
}

void BrowserWindow::showMediaDownloads(const QUrl &sourceUrl, bool analyzeImmediately) {
  if (auto *tor = torService(); tor && !tor->guardQtService(isActiveTabTor(), dalinira::tor::TorQtService::MediaDownloadService)) {
    return;
  }
  if (!services_.mediaDownload) return;

  QUrl targetUrl = sourceUrl;
  bool shouldAnalyze = analyzeImmediately;

  if (targetUrl.isEmpty()) {
    const QUrl activeUrl = currentActiveWebUrl();
    const bool pageHasMedia = currentTabAudible();
    if (!activeUrl.isEmpty() && MediaPlatformRegistry::shouldAutoAnalyzeMedia(activeUrl, pageHasMedia)
        && !MediaPlatformRegistry::isGenericPlatformFeedUrl(activeUrl)) {
      targetUrl = activeUrl;
      shouldAnalyze = true;
    }
  } else {
    shouldAnalyze = analyzeImmediately || (MediaPlatformRegistry::shouldAutoAnalyzeMedia(targetUrl, false)
                                           && !MediaPlatformRegistry::isGenericPlatformFeedUrl(targetUrl));
    if (!shouldAnalyze && !MediaPlatformRegistry::shouldAutoAnalyzeMedia(targetUrl, false)) {
      targetUrl.clear();
    }
  }

  if (webApp_) {
    // The app's page keeps playing under the panel. Its permalink (a feed
    // or shelf page names the playing video only in the page) when known.
    const QUrl activeUrl = currentActiveWebUrl();
    const quint64 request = ++webAppDownloadRequest_;
    if (sourceUrl.isEmpty() && targetUrl == activeUrl && !activeUrl.isEmpty()) {
      QPointer<BrowserWindow> guard(this);
      const QPointer<dalinira::engine::EngineView> source(currentEngineView());
      resolveActiveMediaPageUrl(activeUrl, [guard, source, activeUrl, request, shouldAnalyze](const QUrl &resolved) {
        if (!guard || !source || guard->webAppDownloadRequest_ != request ||
            guard->currentEngineView() != source || source->url() != activeUrl || guard->isFullScreen()) return;
        const bool generic = MediaPlatformRegistry::isGenericPlatformFeedUrl(resolved);
        guard->showWebAppPanelPage(QStringLiteral("downloads"), generic ? QUrl() : resolved, shouldAnalyze && !generic);
      });
      return;
    }
    showWebAppPanelPage(QStringLiteral("downloads"), targetUrl, shouldAnalyze);
    return;
  }

  if (services_.tabManager) {
    const auto existingId = services_.tabManager->findInternal(this, QStringLiteral("downloads"));
    if (!existingId.isNull()) {
      const auto *record = services_.tabManager->record(existingId);
      if (record && record->content) {
        const int idx = pageStack_->indexOf(record->content);
        if (idx >= 0) {
          if (auto *page = qobject_cast<MediaDownloadPage *>(record->content.data())) {
            if (!targetUrl.isEmpty()) {
              page->setSourceUrl(targetUrl, shouldAnalyze);
            }
          }
          switchTab(idx);
          return;
        }
      }
    }
  }
  auto *page = new MediaDownloadPage(services_.mediaDownload, services_.profileService);
  connect(page, &MediaDownloadPage::internalMediaOpenRequested,
          this, &BrowserWindow::openLocalMedia);
  if (!targetUrl.isEmpty()) {
    page->setSourceUrl(targetUrl, shouldAnalyze);
  }
  openInternalTab(page, I18n::text(QStringLiteral("newtab.downloads")), BrowserIcons::icon(BrowserIcon::Download), QStringLiteral("downloads"));
}

void BrowserWindow::resolveActiveMediaPageUrl(
    const QUrl &fallbackUrl, std::function<void(const QUrl &)> callback) {
  if (!callback) return;
  QPointer<BrowserWindow> guard(this);
  if (auto *sourceEngineView = currentEngineView()) {
    if (fallbackUrl.isEmpty() || sourceEngineView->url() != fallbackUrl) {
      callback(fallbackUrl);
      return;
    }
    QPointer<dalinira::engine::EngineView> guardedEngineView(sourceEngineView);
    sourceEngineView->runJavaScript(
        MediaPageUrlResolver::extractionScript(),
        [guard, guardedEngineView, fallbackUrl, callback = std::move(callback)](const QVariant &result) {
          if (!guard) return;
          const QUrl resolved = MediaPageUrlResolver::validatedResult(result, fallbackUrl);
          QUrl logUrl(resolved);
          logUrl.setQuery(QString{});
          logUrl.setFragment(QString{});
          qInfo().noquote() << "[MediaDownload] Çözülen aktif medya URL'si:"
                            << logUrl.toString(QUrl::FullyEncoded);
          Q_UNUSED(guardedEngineView);
          callback(resolved);
        });
    return;
  }
  callback(fallbackUrl);
}

void BrowserWindow::showMediaPlayer() {
  if (webApp_) return;
  const QString id = QStringLiteral("media-player");
  if (services_.tabManager) {
    const auto existingId = services_.tabManager->findInternal(this, id);
    const auto *record = existingId.isNull() ? nullptr : services_.tabManager->record(existingId);
    const int idx = record && record->content ? pageStack_->indexOf(record->content) : -1;
    if (idx >= 0) { switchTab(idx); return; }
  }
  auto *page = new MediaPlayerPage(services_.mediaDownload, services_.profileService, isIncognito());
  // The page may have moved to another window with its tab.
  connect(page, &MediaPlayerPage::openRequested, page, [page](const LocalMediaOpenRequest &request) {
    auto *owner = qobject_cast<BrowserWindow *>(page->window());
    if (!owner) return;
    // One song at a time: the next file takes the place of the last one
    // opened from here.
    static constexpr char kFromPage[] = "dalinira-media-player-tab";
    uint64_t previous = 0;
    for (const BrowserTabInfo &tab : std::as_const(owner->tabs_))
      if (tab.engineView && tab.engineView->property(kFromPage).toBool()) previous = tab.id;
    const int opened = owner->openLocalMedia(request);
    if (opened < 0) return;
    owner->tabs_[opened].engineView->setProperty(kFromPage, true);
    if (previous) owner->closeTab(owner->findIndexByTabId(previous));
  });
  openInternalTab(page, I18n::text(QStringLiteral("menu.media_player")), BrowserIcons::icon(BrowserIcon::Play), id);
}

int BrowserWindow::openLocalMedia(const LocalMediaOpenRequest &request) {
  if (!LocalMediaRouting::isSafeDownloadedFile(request.path, request.allowedRoot)
      || request.playerKind == LocalMediaPlayerKind::External) {
    return -1;
  }
  const QString canonicalPath = QFileInfo(request.path).canonicalFilePath();
  const QString id = QStringLiteral("local-media-player");
  const bool audio = request.playerKind == LocalMediaPlayerKind::Audio;
  const QString title = request.title.trimmed().isEmpty()
      ? QFileInfo(canonicalPath).completeBaseName() : request.title;
  const QIcon icon = BrowserIcons::icon(audio ? BrowserIcon::Music : BrowserIcon::Video);

  auto *delivery = new LocalMediaDelivery(this);
  if (!delivery->open(request, true)) {
    delete delivery;
    QMessageBox::warning(this, title, I18n::text(QStringLiteral("media_player.unsupported_codec")));
    return -1;
  }
  const QUrl playerUrl = delivery->playerUrl();
  const int index = addNewTab(playerUrl, -1, false, title.left(80));
  if (index < 0 || index >= tabs_.size()) { delete delivery; return -1; }
  auto &tab = tabs_[index];
  QObject *content = tab.engineView.data();
  if (!content) { delete delivery; return -1; }
  delivery->setParent(content);  // the capability is revoked when its tab closes
  const QPointer<QWidget> playerWidget(qobject_cast<QWidget *>(content));
  const QPointer<QObject> playerContent(content);
  delivery->audioEffectsRequested = [playerWidget] {
    if (auto *owner = playerWidget ? qobject_cast<BrowserWindow *>(playerWidget->window()) : nullptr)
      owner->showAudioEffects();
  };
  delivery->fullscreenRequested = [playerWidget](int mode) {
    if (!playerWidget) return false;
    auto *owner = qobject_cast<BrowserWindow *>(playerWidget->window());
    if (!owner) return false;
    const bool selected = owner->currentEngineView() == playerWidget.data();
    if (mode == 1 && selected) owner->setPageFullScreen(true, playerWidget);
    if (mode == 0 && owner->pageFullScreenOwner_ == playerWidget) owner->setPageFullScreen(false);
    return selected && owner->isFullScreen() && owner->pageFullScreenOwner_ == playerWidget;
  };
  delivery->audioReady = [playerContent, playerWidget] {
    if (!playerContent) return false;
    auto *owner = playerWidget ? qobject_cast<BrowserWindow *>(playerWidget->window()) : nullptr;
    if (!owner) return false;
    auto *audioEffects = owner->services_.audioEffects;
    auto *view = qobject_cast<dalinira::engine::EngineView *>(playerContent.data());
    return !audioEffects || !view || audioEffects->localPlaybackReady(view);
  };
  tab.isInternal = true;
  tab.internalId = id;
  tab.title = title.left(80);
  tab.icon = icon;
  tabStrip_->setTabIcon(index, icon);
  tabStrip_->setTabTitle(index, tab.title);
  content->setProperty("dalinira-trusted-local-media", true);
  if (services_.audioEffects) {
    if (tab.engineView) {
      services_.audioEffects->registerEngineView(tab.engineView, playerUrl);
      services_.audioEffects->applyToEngineView(tab.engineView);
    }
  }
  if (services_.tabManager) {
    services_.tabManager->updateTitle(tab.uuid, tab.title);
    services_.tabManager->updateIcon(tab.uuid, icon);
  }
  updateOmniboxForCurrentTab();
  return index;
}

PageTranslator *BrowserWindow::getOrCreatePageTranslator(int tabIndex) {
  if (tabIndex < 0 || tabIndex >= tabs_.size()) return nullptr;
  auto &info = tabs_[tabIndex];
  if (info.isInternal || !info.engineView) return nullptr;
  if (!services_.profileService || !services_.profileService->translateService()) return nullptr;

  if (!info.translator) {
    info.translator = new PageTranslator(info.engineView.data(), services_.profileService->translateService(), info.engineView.data());

    connect(info.translator, &PageTranslator::languageDetected, this, [this, tabId = info.id](const QString &sourceLang, const QString &targetLang) {
      Q_UNUSED(targetLang);
      const int idx = findIndexByTabId(tabId);
      if (idx < 0) return;

      const QString offerKey = tabs_[idx].url.host().toLower() + QLatin1Char('|') + sourceLang.toLower();
      if (idx == tabStrip_->currentIndex()) {
        updateTranslateActionVisibility();
        if (!tabs_[idx].translationOffered && !dismissedTranslationOffers_.contains(offerKey)) {
          tabs_[idx].translationOffered = true;
          dismissedTranslationOffers_.insert(offerKey);
          showTranslatePopup();
        }
      }
    });

    connect(info.translator, &PageTranslator::stateChanged, this, [this, tabId = info.id](PageTranslator::State) {
      const int idx = findIndexByTabId(tabId);
      if (idx < 0) return;
      if (idx == tabStrip_->currentIndex()) {
        updateTranslateActionVisibility();
      }
    });
  }

  return info.translator.data();
}

void BrowserWindow::dismissTranslateBubble() {
  if (translateBubble_ && translateBubble_->isVisible()) {
    translateBubble_->hide();
  }
}

bool BrowserWindow::isInsideTranslateBubble(QWidget *target, const QPoint &globalPos) const {
  if (!translateBubble_ || !translateBubble_->isVisible()) return false;
  if (target) {
    if (target == translateBubble_ || translateBubble_->isAncestorOf(target)) return true;
    for (QMenu *menu : translateBubble_->findChildren<QMenu *>()) {
      if (menu && (target == menu || menu->isAncestorOf(target))) return true;
    }
  }
  const QRect bubbleRect(translateBubble_->mapToGlobal(QPoint(0, 0)), translateBubble_->size());
  if (bubbleRect.contains(globalPos)) return true;
  for (QMenu *menu : translateBubble_->findChildren<QMenu *>()) {
    if (menu && menu->isVisible()) {
      const QRect menuRect(menu->mapToGlobal(QPoint(0, 0)), menu->size());
      if (menuRect.contains(globalPos)) return true;
    }
  }
  return false;
}

void BrowserWindow::updateTranslateActionVisibility() {
  updateInstallAppAction();
  if (!translateAction_) return;
  const int idx = tabStrip_ ? tabStrip_->currentIndex() : -1;
  if (idx < 0 || idx >= tabs_.size()) {
    translateAction_->setVisible(false);
    return;
  }
  const auto &info = tabs_[idx];
  const QUrl url = info.engineView && info.engineView->url().isValid() && !info.engineView->url().isEmpty()
      ? info.engineView->url() : info.url;
  const QString scheme = url.scheme().toLower();
  const bool isWebPage = !info.isInternal && !isNewTabUrl(url)
      && (scheme == QLatin1String("http") || scheme == QLatin1String("https"));
  const bool translateEnabled = !services_.profileService || !services_.profileService->translateService()
      || services_.profileService->translateService()->isEnabled();
  const bool supported = currentEngineSupports(dalinira::engine::EngineCapability::Translation);
  translateAction_->setVisible(isWebPage && translateEnabled && supported);
}

void BrowserWindow::updateInstallAppAction() {
  if (!installAppAction_) return;
  auto *view = currentEngineView();
  if (!view || isActiveTabTor() || !services_.profileService || isIncognito() || webApp_ ||
      dalinira::core::SimpleMode::enabled() || tabs_[tabStrip_->currentIndex()].isLoading) {
    installAppAction_->setVisible(false);
    return;
  }
  using dalinira::core::WebAppInstaller;
  const WebAppInstaller installer(services_.profileService->profilePath(), {}, {});
  const auto manifest = view->webApp();
  const auto app = installer.appForPage(view->url(), manifest);
  const bool show = app || WebAppInstaller::canInstallForPage(view->url(), manifest);
  installAppAction_->setVisible(show);
  if (!show) return;
  const auto theme = dalinira::theme::resolveActiveTheme(dalinira::layout::applicationUsesLightTheme());
  installAppAction_->setIcon(BrowserIcons::tintedIcon(app ? BrowserIcon::WebAppOpen : BrowserIcon::WebAppInstall,
                                                    theme.text, theme.text, theme.mutedText));
  const QString label = I18n::text(app ? QStringLiteral("webapp.open_action") : QStringLiteral("webapp.install_action"));
  installAppAction_->setText(label);
  installAppAction_->setToolTip(label);
}

void BrowserWindow::refreshWebAppActionsForProfile(QDialog *keep) {
  for (auto *widget : QApplication::topLevelWidgets()) {
    auto *window = qobject_cast<BrowserWindow *>(widget);
    if (!window || window->services_.profileService != services_.profileService) continue;
    const bool wasVisible = window->installAppAction_ && window->installAppAction_->isVisible();
    const QString oldLabel = window->installAppAction_ ? window->installAppAction_->text() : QString();
    window->updateInstallAppAction();
    if (window->webAppPopup_ && window->webAppPopup_ != keep &&
        (!keep || wasVisible != window->installAppAction_->isVisible() || oldLabel != window->installAppAction_->text()))
      window->dismissWebAppPopup();
  }
  if (services_.profileService)
    emit dalinira::webapp::WebAppQuickLauncherSettings::instance().installedAppsChanged(
        services_.profileService->profilePath());
}

QWidget *BrowserWindow::webAppActionAnchor() const {
  for (auto *button : omnibox_->findChildren<QToolButton *>())
    if (button->defaultAction() == installAppAction_ && button->isVisible()) return button;
  return omnibox_;
}

void BrowserWindow::dismissWebAppPopup() {
  const auto popup = webAppPopup_;
  webAppPopup_.clear();
  if (popup) popup->close();
}

void BrowserWindow::repositionWebAppPopup() {
  if (!webAppPopup_) return;
  QWidget *anchor = webAppActionAnchor();
  const QRect rect(anchor->mapToGlobal(QPoint()), anchor->size());
  const auto *screen = QGuiApplication::screenAt(rect.center());
  const QRect area = (screen ? screen : anchor->screen())->availableGeometry();
  auto *popup = webAppPopup_.data();
  popup->setFixedWidth(qMin(360, area.width()));
  popup->adjustSize();
  constexpr int gap = 5;
  const int below = rect.bottom() + 1 + gap;
  const int top = below + popup->height() <= area.bottom() + 1 ? below : rect.top() - gap - popup->height();
  const int left = popup->isRightToLeft() ? rect.left() : rect.right() + 1 - popup->width();
  popup->move(qBound(area.left(), left, qMax(area.left(), area.right() + 1 - popup->width())),
              qBound(area.top(), top, qMax(area.top(), area.bottom() + 1 - popup->height())));
}

void BrowserWindow::refreshWebAppPopupTheme() {
  if (!webAppPopup_) return;
  const auto theme = dalinira::theme::resolveActiveTheme(dalinira::layout::applicationUsesLightTheme());
  const auto color = [](const QColor &value) { return value.name(QColor::HexRgb); };
  webAppPopup_->setStyleSheet(QStringLiteral(
      "QFrame#webAppCard { background:%1; border:1px solid %2; border-radius:10px; }"
      "QLabel { color:%3; background:transparent; }"
      "QLabel#webAppHost, QLabel#webAppHint { color:%4; }"
      "QPushButton { padding:5px 10px; border:1px solid %2; border-radius:6px; color:%3; background:%1; }"
      "QPushButton:hover { background:%5; }"
      "QPushButton:pressed { background:%2; }"
      "QPushButton#webAppConfirm { background:%6; color:%7; border-color:%6; }"
      "QPushButton#webAppConfirm:hover { background:%8; }"
      "QPushButton#webAppConfirm:pressed { background:%9; }"
      "QPushButton:focus, QPushButton#webAppConfirm:focus { border-color:%9; }"
      "QPushButton:disabled, QPushButton#webAppConfirm:disabled { background:%1; color:%4; border-color:%2; }"
      "QProgressBar { background:%5; border:1px solid %2; border-radius:4px; min-height:8px; max-height:8px; }"
      "QProgressBar::chunk { background:%6; border-radius:3px; }"
      "QLabel#webAppSuccessGlyph { color:%7; background:%6; border-radius:10px; font-weight:bold; }")
      .arg(color(theme.cardBg), color(theme.border), color(theme.text), color(theme.mutedText),
           color(theme.accentSoftBg), color(theme.accent), color(theme.accentFg),
           color(theme.accentHover), color(theme.accentFocus)));
  if (auto *glyph = webAppPopup_->findChild<QLabel *>(QStringLiteral("webAppGlyph")))
    glyph->setPixmap(installAppAction_->icon().pixmap(20, 20));
}

void BrowserWindow::showWebAppPopup() {
  if (auto *tor = torService(); tor && !tor->guardQtService(isActiveTabTor(), dalinira::tor::TorQtService::WebAppInstaller)) {
    return;
  }
  if (webAppPopup_ && webAppPopup_->isVisible()) {
    dismissWebAppPopup();
    return;
  }
  auto *view = currentEngineView();
  if (!installAppAction_->isVisible() || !view || !services_.profileService || isIncognito() || webApp_) return;
  using dalinira::core::WebAppInstaller;
  using dalinira::i18n::bindText;
  const WebAppInstaller installer(services_.profileService->profilePath(),
                                 WebAppInstaller::defaultApplicationsDirectory(), WebAppInstaller::defaultExecutable());
  const QUrl url = view->url();
  const auto manifest = view->webApp();
  const auto app = installer.appForPage(url, manifest);
  if (!app && !WebAppInstaller::canInstallForPage(url, manifest)) return;

  auto *popup = new QDialog(this, Qt::Popup | Qt::FramelessWindowHint);
  webAppPopup_ = popup;
  popup->setObjectName(QStringLiteral("webAppPopup"));
  popup->setAttribute(Qt::WA_DeleteOnClose);
  popup->setAttribute(Qt::WA_TranslucentBackground);
  const QString titleKey = app ? QStringLiteral("webapp.open_title") : QStringLiteral("webapp.install_title");
  auto *outer = new QVBoxLayout(popup);
  outer->setContentsMargins(0, 0, 0, 0);
  auto *card = new QFrame(popup);
  card->setObjectName(QStringLiteral("webAppCard"));
  outer->addWidget(card);
  auto *layout = new QVBoxLayout(card);
  layout->setContentsMargins(16, 14, 16, 14);
  layout->setSpacing(10);
  const auto label = [card](const QString &value, const QString &id, bool bold = false) {
    auto *text = new QLabel(card);
    text->setObjectName(id);
    text->setTextFormat(Qt::PlainText);
    text->setText(value);
    text->setWordWrap(true);
    text->setAlignment(Qt::AlignLeading | Qt::AlignVCenter);
    QFont font = text->font();
    font.setBold(bold);
    text->setFont(font);
    return text;
  };
  auto *header = new QHBoxLayout;
  auto *glyph = new QLabel(card);
  glyph->setObjectName(QStringLiteral("webAppGlyph"));
  auto *successGlyph = new QLabel(QStringLiteral("✓"), card);
  successGlyph->setObjectName(QStringLiteral("webAppSuccessGlyph"));
  successGlyph->setFixedSize(20, 20);
  successGlyph->setAlignment(Qt::AlignCenter);
  successGlyph->hide();
  header->addWidget(glyph);
  header->addWidget(successGlyph);
  auto *heading = label({}, QStringLiteral("webAppTitle"), true);
  header->addWidget(heading, 1);
  layout->addLayout(header);
  auto *hint = label({}, QStringLiteral("webAppHint"));
  bindText(hint, QStringLiteral("webapp.install_description"));
  layout->addWidget(hint);
  hint->setVisible(!app);

  const int index = tabStrip_->currentIndex();
  const QIcon favicon = index >= 0 && index < tabs_.size() ? tabs_[index].icon : QIcon();
  const QImage savedIcon = app ? installer.installedIcon(*app) : QImage();
  const QIcon preview = savedIcon.isNull()
      ? (favicon.isNull() ? BrowserIcons::icon(BrowserIcon::Window) : favicon)
      : QIcon(QPixmap::fromImage(savedIcon));
  const QString name = app ? app->name : manifest.name;
  auto *appRow = new QHBoxLayout;
  auto *icon = new QLabel(card);
  icon->setPixmap(preview.pixmap(QSize(32, 32), popup->devicePixelRatioF()));
  appRow->addWidget(icon);
  auto *appText = new QVBoxLayout;
  appText->setSpacing(3);
  auto *appName = label(name, QStringLiteral("webAppName"), true);
  auto *host = label((app ? app->startUrl : manifest.startUrl).host(), QStringLiteral("webAppHost"));
  appName->setProperty(dalinira::i18n::kSkipRetranslationProperty, true);
  host->setProperty(dalinira::i18n::kSkipRetranslationProperty, true);
  host->setLayoutDirection(Qt::LeftToRight);
  appText->addWidget(appName);
  appText->addWidget(host);
  host->setVisible(!app);
  appRow->addLayout(appText, 1);
  layout->addLayout(appRow);
  auto *feedback = label({}, QStringLiteral("webAppFeedback"));
  feedback->setProperty(dalinira::i18n::kSkipRetranslationProperty, true);
  feedback->hide();
  layout->addWidget(feedback);
  auto *progress = new QProgressBar(card);
  progress->setObjectName(QStringLiteral("webAppInstallProgress"));
  progress->setRange(0, 0);
  progress->setTextVisible(false);
  dalinira::i18n::bindAccessibleName(progress, QStringLiteral("webapp.installing"));
  layout->addWidget(progress);
  progress->hide();

  auto *buttons = new QHBoxLayout;
  layout->addLayout(buttons);
  const auto button = [&](const QString &key, const QString &id) {
    auto *widget = new QPushButton(card);
    bindText(widget, key);
    widget->setObjectName(id);
    widget->setAutoDefault(false);
    buttons->addWidget(widget);
    return widget;
  };
  QPushButton *learn = nullptr;
  if (!app) {
    learn = button(QStringLiteral("webapp.learn_more"), QStringLiteral("webAppLearnMore"));
    dalinira::i18n::bindToolTip(learn, QStringLiteral("webapp.manage.description"));
    connect(learn, &QPushButton::clicked, this, [this] {
      dismissWebAppPopup();
      showSettings(SettingsPage::Category::WebApps);
    });
  }
  buttons->addStretch();
  QPushButton *cancel = nullptr;
  if (!app) {
    cancel = button(QStringLiteral("common.cancel"), QStringLiteral("webAppCancel"));
    connect(cancel, &QPushButton::clicked, popup, &QDialog::reject);
  }
  auto *confirm = button(app ? QStringLiteral("webapp.manage.open") : QStringLiteral("webapp.install"),
                         QStringLiteral("webAppConfirm"));
  const auto translateFeedback = [feedback, name] {
    const QString key = feedback->property("webAppMessageKey").toString();
    QString message = I18n::text(key);
    if (message.contains(QStringLiteral("%1"))) {
      const QString displayName = LanguageManager::instance().activeLanguage().isRtl()
          ? QChar(0x2068) + name + QChar(0x2069) : name;
      message = message.arg(displayName);
    }
    feedback->setText(message);
  };
  const auto report = [this, feedback, translateFeedback](const QString &key) {
    feedback->setProperty("webAppMessageKey", key);
    translateFeedback();
    feedback->show();
    repositionWebAppPopup();
  };
  const QPointer<BrowserWindow> self(this);
  const QPointer<QDialog> panel(popup);
  const QPointer<dalinira::engine::EngineView> source(view);
  const QString document = view->documentId();
  const uint64_t tabId = tabs_[index].id;
  const auto current = [self, panel, source, url, manifest, document] {
    return self && panel && panel->isVisible() && self->webAppPopup_ == panel &&
        source && self->currentEngineView() == source && source->url() == url &&
        source->documentId() == document && source->webApp() == manifest;
  };
  const auto titleForPanel = [popup, heading](const QString &key) {
    bindText(heading, key);
    popup->setWindowTitle(dalinira::i18n::bindComposed(popup, "window_title", key));
    dalinira::i18n::bindAccessibleName(popup, key);
  };
  const auto retranslatePanel = [this, popup, host, translateFeedback] {
    const bool rtl = LanguageManager::instance().activeLanguage().isRtl();
    popup->setLayoutDirection(rtl ? Qt::RightToLeft : Qt::LeftToRight);
    host->setAlignment((rtl ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    dalinira::i18n::retranslateWidgetTree(popup);
    translateFeedback();
    repositionWebAppPopup();
  };
  titleForPanel(titleKey);
  connect(&LanguageManager::instance(), &LanguageManager::languageChanged, popup, retranslatePanel);
  auto installedApp = std::make_shared<std::optional<dalinira::core::InstalledWebApp>>();
  connect(confirm, &QPushButton::clicked, popup, [=, this] {
    if (!current() || !confirm->isEnabled()) return;
    if (*installedApp) {
      const auto record = installer.find((*installedApp)->id);
      if (record) reopenTabInWebApp(*record, tabId, url);
      else {
        dismissWebAppPopup();
        updateInstallAppAction();
      }
      return;
    }
    if (app) {
      const auto installed = installer.appForPage(url, manifest);
      if (!installed || installed->id != app->id) {
        report(QStringLiteral("webapp.manage.open_failed"));
        return;
      }
      // Same as "Open" right after installing: the page moves into the app
      // window and this tab closes (a New Tab replaces a last tab). Outside
      // the app's scope the app opens at its start URL and the tab stays.
      if (WebAppInstaller::navigationAction(*installed, url, QStringLiteral("document"), QStringLiteral("GET"),
                                            true) == WebAppInstaller::NavigationAction::Allow) {
        reopenTabInWebApp(*installed, tabId, url);
        return;
      }
      if (openWebAppWindow(services_, *installed))
        dismissWebAppPopup();
      else
        report(QStringLiteral("webapp.manage.open_failed"));
      return;
    }
    confirm->setEnabled(false);
    bindText(confirm, QStringLiteral("webapp.install"));
    learn->hide();
    hint->hide();
    titleForPanel(QStringLiteral("webapp.installing"));
    progress->show();
    report(QStringLiteral("webapp.preparing_icon"));
    source->requestWebAppIcon([=](const QImage &fetched) {
      if (!current()) return;
      QImage image = fetched;
      if (image.isNull() && !favicon.isNull()) image = favicon.pixmap(128, 128).toImage();
      bindText(cancel, QStringLiteral("common.close"));
      report(QStringLiteral("webapp.saving_installation"));
      using Result = std::pair<std::optional<dalinira::core::InstalledWebApp>, QImage>;
      const QPointer<BrowserProfileService> profile(self->services_.profileService);
      auto *job = new QFutureWatcher<Result>(qApp);
      connect(job, &QFutureWatcher<Result>::finished, qApp, [=] {
        const auto [record, verifiedIcon] = job->result();
        job->deleteLater();
        if (record && self) self->refreshWebAppActionsForProfile(self->webAppPopup_);
        if (record && !self && profile) {
          for (auto *widget : QApplication::topLevelWidgets()) {
            auto *window = qobject_cast<BrowserWindow *>(widget);
            if (window && window->services_.profileService == profile) {
              window->refreshWebAppActionsForProfile();
              break;
            }
          }
        }
        if (!current()) return;
        progress->hide();
        if (!record) {
          learn->show();
          hint->show();
          titleForPanel(titleKey);
          bindText(cancel, QStringLiteral("common.cancel"));
          bindText(confirm, QStringLiteral("common.retry"));
          confirm->setEnabled(true);
          report(QStringLiteral("webapp.install_failed"));
          return;
        }
        *installedApp = record;
        titleForPanel(QStringLiteral("webapp.install_success"));
        glyph->hide();
        successGlyph->show();
        appName->setText(record->name);
        host->setText(record->startUrl.host());
        icon->setPixmap(QIcon(QPixmap::fromImage(verifiedIcon)).pixmap(QSize(32, 32), panel->devicePixelRatioF()));
        feedback->hide();
        bindText(cancel, QStringLiteral("common.close"));
        cancel->setFocus(Qt::PopupFocusReason);
        bindText(confirm, QStringLiteral("webapp.open_tab_in_app"));
        confirm->setEnabled(WebAppInstaller::navigationAction(*record, url, QStringLiteral("document"),
                                                               QStringLiteral("GET"), true) ==
                            WebAppInstaller::NavigationAction::Allow);
        if (!confirm->isEnabled()) report(QStringLiteral("webapp.tab_out_of_scope"));
        self->repositionWebAppPopup();
      });
      // After the validated icon arrives, the local write completes even if
      // the initiating popup closes. Worker code owns no browser/UI objects.
      job->setFuture(QtConcurrent::run([installer, url, manifest, image] {
        QString error;
        const auto record = installer.installForPage(url, manifest, image, &error);
        if (!record) qWarning().noquote() << "Web app install failed:" << error;
        return Result{record, record ? installer.installedIcon(*record) : QImage()};
      }));
    });
  });
  refreshWebAppPopupTheme();
  retranslatePanel();
  popup->show();
  (cancel ? cancel : confirm)->setFocus(Qt::PopupFocusReason);
}

void BrowserWindow::reopenTabInWebApp(const dalinira::core::InstalledWebApp &app, uint64_t tabId, const QUrl &url) {
  using dalinira::core::WebAppInstaller;
  using dalinira::engine::GeckoEngineView;
  const int index = findIndexByTabId(tabId);
  auto *source = index < 0 ? nullptr : qobject_cast<GeckoEngineView *>(tabs_[index].engineView.data());
  if (!source || source != currentEngineView() || source->url() != url || source->documentId().isEmpty() ||
      WebAppInstaller::navigationAction(app, url, QStringLiteral("document"), QStringLiteral("GET"), true) !=
          WebAppInstaller::NavigationAction::Allow) return;

  const auto notify = [owner = QPointer<BrowserWindow>(this)](const QString &key) {
    if (!owner || !owner->isVisible()) return;
    auto *anchor = owner->webAppActionAnchor();
    QToolTip::showText(anchor->mapToGlobal(anchor->rect().bottomLeft()), I18n::text(key), anchor);
  };
  const QString document = source->documentId();
  dismissWebAppPopup();
  bool created = false;
  QPointer<BrowserWindow> target = openWebAppWindow(services_, app, url, &created);
  auto *destination = target ? qobject_cast<GeckoEngineView *>(target->currentEngineView()) : nullptr;
  if (!destination) {
    notify(QStringLiteral("webapp.reopen_failed"));
    return;
  }
  if (!created) {
    // Preserve the existing window's document and any unsaved work.
    notify(QStringLiteral("webapp.existing_window"));
    return;
  }
  const QPointer<GeckoEngineView> opened(destination);
  const auto settle = [owner = QPointer<BrowserWindow>(this), target, tabId, url, document, notify, opened,
                       original = QPointer<GeckoEngineView>(source)](bool loaded) {
    if (!owner || !owner->isVisible()) return;
    if (!loaded || !target || !target->isVisible() || !opened || target->currentEngineView() != opened ||
        opened->url() != url || opened->documentId().isEmpty() || opened->isCrashed()) {
      notify(QStringLiteral("webapp.reopen_failed"));
      return;
    }
    if (!original || original != owner->currentEngineView() || original->url() != url ||
        original->documentId() != document) return;
    original->requestCloseForDocument(document, [owner, tabId, original, notify](bool allowed) {
      if (!owner) return;
      if (!allowed) {
        notify(QStringLiteral("webapp.source_kept"));
        return;
      }
      int at = owner->findIndexByTabId(tabId);
      if (at < 0 || owner->tabs_[at].engineView != original) return;
      if (owner->tabs_.size() == 1 && owner->addNewTab(QUrl(QStringLiteral("dalinira://newtab/"))) < 0)
        return;
      const uint64_t selected = owner->findTabIdByIndex(owner->tabStrip_->currentIndex());
      at = owner->findIndexByTabId(tabId);
      if (at >= 0) owner->closeTabNow(at, false);
      const int selectedIndex = owner->findIndexByTabId(selected);
      if (selectedIndex >= 0 && selectedIndex != owner->tabStrip_->currentIndex()) owner->switchTab(selectedIndex);
    });
  };
  auto *verification = new QTimer(this);
  verification->setInterval(50);
  const auto finish = [verification, settle](bool success) {
    if (!verification->isActive()) return;
    verification->stop();
    verification->deleteLater();
    settle(success);
  };
  auto loadResult = std::make_shared<std::optional<bool>>();
  connect(destination, &dalinira::engine::EngineView::loadFinished, verification,
          [loadResult](bool ok) { *loadResult = ok; });
  connect(destination, &QObject::destroyed, verification, [finish] { finish(false); });
  connect(verification, &QTimer::timeout, this,
          [opened, target, url, loadResult, finish, deadline = QDeadlineTimer(15000)] {
    if (deadline.hasExpired() || !opened || !target || !target->isVisible()) {
      finish(false);
      return;
    }
    auto *backend = qobject_cast<dalinira::engine::GeckoBackend *>(
        dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
    if (!backend || !backend->session()->hostIsRunning()) {
      finish(false);
      return;
    }
    if (loadResult->has_value() && !loadResult->value()) {
      finish(false);
      return;
    }
    const auto *hostView = backend->session()->view(opened->hostTabId());
    if (!hostView || hostView->documentId().isEmpty()) return;
    // Gecko's STATE_STOP updates state.progress immediately while settleThenSendStop
    // may hold loadFinished/loading for up to 8 s on media-heavy apps like YouTube.
    // Confirm the loaded document directly once STATE_STOP reports ok, while keeping
    // the full loadResult fallback for hosts whose state omits progress.
    const auto state = hostView->snapshot();
    const auto progress = state.value(QStringLiteral("progress")).toObject();
    const bool progressStopped = !progress.isEmpty() && progress.value(QStringLiteral("phase")) == QLatin1String("stop");
    if (progressStopped) {
      if (!progress.value(QStringLiteral("ok")).toBool()) {
        finish(false);
        return;
      }
    } else if (!loadResult->has_value() || hostView->isLoading() || !progress.isEmpty()) {
      return;
    }
    const QUrl loaded(state.value(QStringLiteral("documentURI")).toString(), QUrl::StrictMode);
    if (loaded.isEmpty() || loaded == QUrl(QStringLiteral("about:blank"))) return;
    if (loaded != url) {
      finish(false);
      return;
    }
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
      // The isolated in-process window fixture has no native page surface.
      finish(true);
      return;
    }
    auto *surface = backend->surfaceFor(opened);
    if (surface->isPageShown(opened)) finish(true);
    else if (surface->presentationFailed()) finish(false);
  });
  verification->start();
}

void BrowserWindow::showTranslatePopup() {
  if (auto *tor = torService(); tor && !tor->guardQtService(isActiveTabTor(), dalinira::tor::TorQtService::TranslationService)) {
    return;
  }
  auto *engineView = currentEngineView();
  QUrl targetUrl = engineView ? engineView->url() : QUrl{};
  const int currentTabIndex = tabStrip_ ? tabStrip_->currentIndex() : -1;
  if ((targetUrl.isEmpty() || !targetUrl.isValid())
      && currentTabIndex >= 0 && currentTabIndex < tabs_.size()) {
    targetUrl = tabs_[currentTabIndex].url;
  }
  if (!engineView || currentTabIndex < 0 || currentTabIndex >= tabs_.size()) return;
  if (tabs_[currentTabIndex].isInternal || isNewTabUrl(targetUrl)) return;
  const QString scheme = targetUrl.scheme().toLower();
  if (scheme != QLatin1String("http") && scheme != QLatin1String("https")) return;
  // No bubble whose Translate button could not work on this engine.
  if (!currentEngineSupports(dalinira::engine::EngineCapability::Translation)) return;

  if (!translateBubble_) {
    translateBubble_ = new TranslateBubblePopup(this);
    connect(translateBubble_, &TranslateBubblePopup::openSettingsRequested, this, [this] {
      showSettings(SettingsPage::Category::Languages);
    });
  }

  auto *translator = getOrCreatePageTranslator(currentTabIndex);
  if (!translator) return;

  pageTranslator_ = translator;
  translateBubble_->setTranslator(translator);

  if (translator->sourceLanguage().isEmpty() && translator->state() == PageTranslator::State::Idle) {
    translator->detectLanguage();
  }

  translateBubble_->showAtAnchor(translateBubbleAnchorPos());
}

QPoint BrowserWindow::translateBubbleAnchorPos() const {
  QWidget *anchor = (omnibox_ && omnibox_->isVisible() && translateAction_ && translateAction_->isVisible())
      ? static_cast<QWidget *>(omnibox_) : static_cast<QWidget *>(mainMenuBtn_);
  const int popupWidth = translateBubble_ && translateBubble_->width() > 0 ? translateBubble_->width() : 290;
  return anchor
      ? anchor->mapToGlobal(QPoint(anchor->width() - popupWidth, anchor->height() + 4))
      : QCursor::pos();
}

// The bubble is an override-redirect overlay, so the window manager does not
// move it with the window; follow the anchor ourselves.
void BrowserWindow::repositionTranslateBubble() {
  if (!translateBubble_ || !translateBubble_->isVisible()) return;
  if (isMinimized() || !isVisible()) {
    dismissTranslateBubble();
    return;
  }
  translateBubble_->showAtAnchor(translateBubbleAnchorPos());
}

void BrowserWindow::showZoomPopup() {
  if (auto *ev = currentEngineView()) {
    setCurrentZoom(ev->zoomFactor() == 1.0 ? 1.25 : 1.0);
  }
}

void BrowserWindow::changeCurrentZoom(qreal delta) {
  if (auto *ev = currentEngineView()) {
    setCurrentZoom(ev->zoomFactor() + delta);
  }
}

void BrowserWindow::setCurrentZoom(qreal factor) {
  const qreal clamped = std::clamp(factor, 0.25, 5.0);
  if (auto *ev = currentEngineView()) {
    ev->setZoomFactor(clamped);
    if (clamped != 1.0) zoomButton_->show();
    else zoomButton_->hide();
  }
}

void BrowserWindow::saveSessionNow() {
  if (services_.sessionStore && services_.tabManager) {
    services_.sessionStore->save(*services_.tabManager, this, currentEngineScope());
  }
}

QString BrowserWindow::currentEngineScope() const {
  return dalinira::engine::engineKey(currentWorkspaceEngine_);
}

void BrowserWindow::restoreSession(const QVector<SavedTab> &savedTabs) {
  uint64_t activeTabId = 0;
  // Only the tab the user was on loads; every other web tab waits, unloaded,
  // until it is selected (the "never sleep" list is about not putting a
  // loaded page to sleep, so it does not load tabs at startup either).
  QScopedValueRollback<bool> restoring(restoringSession_, true);
  // Tab tiling: each saved group's tabs, by slot (restored once all exist).
  struct RestoredTile { int slot; uint64_t tabId; bool active; };
  QHash<QUuid, QVector<RestoredTile>> tileMembers;
  QHash<QUuid, const SavedTab *> tileFirst;
  QHash<QUuid, dalinira::SavedTabUsage> usage;
  // TabLayoutModel reserves the first N slots for pinned-tab geometry. Restore
  // pinned tabs first (stable within each class), and insert each item with its
  // final presentation state so a normal tab is never placed in a pinned slot.
  for (const bool restorePinned : {true, false}) {
    for (const auto &tab : savedTabs) {
      if (tab.pinned != restorePinned) continue;
      int idx = -1;
      {
        QScopedValueRollback<bool> defer(deferRestoredLoad_, !tab.active);
        idx = addNewTab(tab.url, -1, tab.pinned, tab.title, true, tab.containerId);
      }
      if (idx >= 0 && idx < tabs_.size()) tabs_[idx].quickAccessUrl = tab.quickAccessUrl;
      if (idx >= 0 && idx < tabs_.size() && tab.usage) usage.insert(tabs_[idx].uuid, *tab.usage);
      // Its saved workspace; one that no longer exists is the first.
      if (idx >= 0 && idx < tabs_.size()) {
        const auto *registry = workspaceRegistry();
        tabs_[idx].workspaceId = registry && registry->find(tab.workspaceId) ? tab.workspaceId : QUuid();
      }
      if (idx >= 0 && idx < tabs_.size() && tab.active) activeTabId = tabs_[idx].id;
      if (idx >= 0 && idx < tabs_.size() && !tab.tileGroupId.isNull() && tab.tileSlot >= 0) {
        tileMembers[tab.tileGroupId].append({tab.tileSlot, tabs_[idx].id, tab.tileActive});
        if (!tileFirst.contains(tab.tileGroupId)) tileFirst.insert(tab.tileGroupId, &tab);
      }
      if (idx >= 0 && idx < tabs_.size() && tab.groupId.has_value() && !tab.groupId->isNull()) {
        tabs_[idx].groupId = *tab.groupId;
        if (groupModel_) {
          if (!groupModel_->hasGroup(*tab.groupId)) {
            groupModel_->addOrUpdateGroup(
                {*tab.groupId, tab.groupName, tab.groupColor, tab.groupCollapsed, tab.groupParentId});
          }
          groupModel_->setTabGroup(tabs_[idx].id, *tab.groupId);
        }
      }
    }
  }
  if (tabs_.isEmpty()) {
    ensureInitialTab();
  }
  // Groups with fewer than 2 surviving tabs are dropped (restoreGroup).
  if (tiles_) {
    for (auto it = tileMembers.begin(); it != tileMembers.end(); ++it) {
      auto members = it.value();
      std::stable_sort(members.begin(), members.end(),
                       [](const RestoredTile &x, const RestoredTile &y) { return x.slot < y.slot; });
      const SavedTab *first = tileFirst.value(it.key());
      dalinira::tiling::TileGroup group;
      group.id = it.key();
      group.layout = dalinira::tiling::layoutFromName(first->tileLayout).value_or(dalinira::tiling::TileLayout::Columns);
      group.ratios = first->tileRatios;
      for (const auto &member : members) {
        group.tabIds.append(member.tabId);
        if (member.active) group.activeTabId = member.tabId;
      }
      tiles_->restoreGroup(group);
    }
  }
  if (tabStrip_) {
    tabStrip_->update();
  }
  restoringSession_ = false;
  // Selecting the tab loads it if it is waiting (no active tab was saved).
  const int activeIndex = findIndexByTabId(activeTabId);
  // The window opens on the saved active tab's workspace.
  if (workspacesActive()) {
    if (activeIndex >= 0) activeWorkspace_ = tabWorkspace(activeIndex);
    applyWorkspaceVisibility();
  }
  if (activeIndex >= 0) {
    switchTab(activeIndex);
  } else if (!tabs_.isEmpty()) {
    switchTab(0);
  }
  if (tabStrip_ && tabStrip_->currentIndex() >= 0) loadDeferredTab(tabStrip_->currentIndex());
  // Last: adding and selecting the tabs above marked them as just used.
  if (services_.tabManager) {
    for (auto it = usage.cbegin(); it != usage.cend(); ++it) {
      const auto *record = services_.tabManager->record(it.key());
      if (record && !record->active) services_.tabManager->usage().restore(it.key(), it.value());
    }
  }
  for (const auto &tab : std::as_const(tabs_))
    if (tab.deferredUrl.isValid()) syncTabSleepingIndicator(tab.uuid);
  updateBookmarkBarVisibility();
}

void BrowserWindow::loadDeferredTab(int index) {
  if (index < 0 || index >= tabs_.size()) return;
  auto &info = tabs_[index];
  if (!info.deferredUrl.isValid() || !info.engineView) return;
  const QUrl url = info.deferredUrl;
  const QUuid uuid = info.uuid;
  info.deferredUrl = QUrl();
  if (auto *performance = services_.tabManager ? services_.tabManager->performanceManager() : nullptr)
    performance->setTabWaitingToLoad(uuid, false);
  info.engineView->load(url);
  syncTabSleepingIndicator(uuid);
}

void BrowserWindow::ensureInitialTab() {
  if (tabs_.isEmpty()) {
    addNewTab(dalinira::startup::resolveNewWindowUrl(QSettings(), isIncognito()));
  }
}

void BrowserWindow::openStartupUrl(const QUrl &url) {
  addNewTab(url);
}

// -----------------------------------------------------------------
// Window events, Edge Resizing & Window Caption Controls
// -----------------------------------------------------------------
void BrowserWindow::closeEvent(QCloseEvent *event) {
  dismissTranslateBubble();
  dismissWebAppPopup();
  // A Gecko tab moving out of or into this window settles first; the window
  // then closes as asked (its own guarded close still applies).
  if (pendingTransfers_ > 0) {
    event->ignore();
    closeAfterTransfers_ = true;
    return;
  }
  if (auto *gecko = qobject_cast<dalinira::engine::GeckoBackend *>(
          dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko))) {
    // The last window showing Gecko shuts the host down; any other closes its
    // own display window. Both are guarded: unsaved pages need the user's
    // confirmation, and a refusal keeps the window.
    using Closure = dalinira::engine::GeckoBackend::WindowClosure;
    Closure closure = gecko->closureFor(this);
    if (webApp_ && closure == Closure::Shutdown && !gecko->session()->supportsMultiWindow() &&
        findBrowserWindow(services_.profileService)) {
      // A legacy shared display belongs to the normal browser as well.
      // Close the app's views using beforeunload, without shutting down the
      // normal browser's shared display.
      if (!tabs_.isEmpty()) {
        event->ignore();
        requestTabClose(0, true);
        return;
      }
      closure = Closure::None;
    }
    if (closure != Closure::None) {
      event->ignore();
      const auto closeIfAllowed = [window = QPointer<BrowserWindow>(this)](bool allowed) {
        if (allowed && window) window->close();
      };
      if (closure == Closure::Shutdown) gecko->requestShutdown(this, closeIfAllowed);
      else gecko->requestWindowClose(this, closeIfAllowed);
      return;
    }
    gecko->releaseHostWindow(this);
  }
  if (hoverCard_) hoverCard_->hideCard();
  if (services_.songRecognition && services_.songRecognition->isListening()) {
    const bool ownsOpenPulsePage = std::any_of(tabs_.cbegin(), tabs_.cend(), [](const BrowserTabInfo &tab) {
      return tab.isInternal && tab.internalId == QLatin1String("song-finder");
    });
    if (ownsOpenPulsePage) services_.songRecognition->stopListening();
  }
  saveSessionNow();
  if (!isCaptureShell_ && !isMinimized()) {
    QSettings settings;
    // A web app window keeps its own size; the browser window's stays.
    if (webApp_) {
      settings.setValue(webAppGeometryKey(), saveGeometry());
    } else saveWindowGeometry(settings);
  }
  if (webApp_) {
    const auto *active = activeWebAppTab();
    const QString closingAppId = active ? active->webApp->id : lastActiveWebAppId_;
    if (!closingAppId.isEmpty()) {
      dalinira::webapp::WebAppQuickLauncherSettings::instance().setLastActiveAppId(closingAppId);
    }
    if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
      BrowserWindow *otherWebApp = nullptr;
      for (QWidget *w : QApplication::topLevelWidgets()) {
        auto *bw = qobject_cast<BrowserWindow *>(w);
        if (bw && bw != this && bw->isWebAppWindow() && bw->isVisible()) {
          otherWebApp = bw;
          break;
        }
      }
      if (!otherWebApp) {
        const QString dataDir = services_.profileService
                                    ? services_.profileService->profilePath()
                                    : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        const dalinira::core::WebAppInstaller installer(
            dataDir, dalinira::core::WebAppInstaller::defaultApplicationsDirectory(),
            dalinira::core::WebAppInstaller::defaultExecutable());
        // Reset cached hub state so next launch re-applies its live platform icon.
        qApp->setProperty("daliniraHubActiveAppId", QString());
        if (installer.installedApps().isEmpty()) {
          installer.removeHubLauncher();
        } else {
          installer.ensureHubLauncher();
        }
      }
    }
  }
  dalinira::desktop_tabs::TabWindowRegistry::instance().unregisterWindow(this);
  QMainWindow::closeEvent(event);
  if (event->isAccepted() && services_.profileService) {
    auto *blocker = services_.profileService->siteProtection();
    for (const auto &tab : std::as_const(tabs_)) {
      if (tab.engineView) blocker->unregisterTab(reinterpret_cast<quintptr>(tab.engineView.data()));
    }
  }
  if (event->isAccepted() &&
      dalinira::desktop_tabs::TabWindowRegistry::instance().registeredWindows().isEmpty()) {
    // Foreign QWindows (the embedded Gecko surface) may remain in Qt's
    // top-level window list until their owner is deleted. Do not let them keep
    // the application event loop alive after the final browser window closes.
    QTimer::singleShot(0, qApp, &QCoreApplication::quit);
  }
}

void BrowserWindow::keyPressEvent(QKeyEvent *event) {
  if (event->key() == Qt::Key_Escape && isWebFullScreen_) {
    if (auto *engineView = currentEngineView()) engineView->exitFullScreen();
    setPageFullScreen(false);
    event->accept();
    return;
  }
  if (event->key() == Qt::Key_Escape && progressBar_ && progressBar_->isVisible()) {
    if (auto *engineView = currentEngineView()) engineView->stop();
    event->accept();
    return;
  }
  QMainWindow::keyPressEvent(event);
}

void BrowserWindow::onMinimizeClicked() {
  showMinimized();
}

void BrowserWindow::onMaximizeRestoreClicked() {
  if (isMaximized()) {
    showNormal();
  } else {
    showMaximized();
  }
}

void BrowserWindow::onCloseWindowClicked() {
  close();
}

void BrowserWindow::changeEvent(QEvent *event) {
  if (event->type() == QEvent::WindowStateChange) {
    if (!reMaximizeAfterFullScreenUntil_.hasExpired() &&
        !(windowState() & (Qt::WindowFullScreen | Qt::WindowMaximized | Qt::WindowMinimized))) {
      reMaximizeAfterFullScreenUntil_ = QDeadlineTimer();
      QTimer::singleShot(0, this, [this] {
        if (!isWebFullScreen_ && !(windowState() & (Qt::WindowFullScreen | Qt::WindowMinimized))) showMaximized();
      });
    }
    updateWindowCornerMask(this);
    if (maxBtn_) {
      using dalinira::window_chrome::CaptionButton;
      const bool maximized = isMaximized();
      maxBtn_->setKind(maximized ? CaptionButton::Kind::Restore : CaptionButton::Kind::Maximize);
      const QString label = maximized ? I18n::text(QStringLiteral("common.restore"))
                                      : I18n::text(QStringLiteral("toolbar.maximize"));
      maxBtn_->setAccessibleName(label);
      maxBtn_->setToolTip(label);
    }
    if (isMaximized() || isFullScreen()) {
      if (hasOverrideCursor_) {
        QGuiApplication::restoreOverrideCursor();
        hasOverrideCursor_ = false;
      }
      if (resizing_) {
        resizing_ = false;
        resizeEdges_ = {};
        releaseMouse();
      }
    }
    if (hoverCard_) hoverCard_->hideCard();
    dismissSiteControlsBubble();
    if (isMinimized()) dismissTranslateBubble();
    if (webAppQuickLauncher_) applyWebAppQuickLauncherBehavior();
  } else if (event->type() == QEvent::ActivationChange && !isActiveWindow()) {
    if (hasOverrideCursor_) {
      QGuiApplication::restoreOverrideCursor();
      hasOverrideCursor_ = false;
    }
    if (resizing_) {
      resizing_ = false;
      resizeEdges_ = {};
      releaseMouse();
    }
    if (manualMoving_) {
      manualMoving_ = false;
      releaseMouse();
    }
    if (hoverCard_) hoverCard_->hideCard();
    dismissSiteControlsBubble();
  }
  QMainWindow::changeEvent(event);
}

void BrowserWindow::hideEvent(QHideEvent *event) {
  dismissTranslateBubble();
  QMainWindow::hideEvent(event);
}

void BrowserWindow::showEvent(QShowEvent *event) {
  if (webApp_ && !event->spontaneous()) {
    winId();
    applyWebAppTaskbarIdentity();
  }
  QMainWindow::showEvent(event);
  updateBookmarkBarVisibility();
}

bool BrowserWindow::event(QEvent *event) {
  if (event->type() == QEvent::WinIdChange && webApp_ && internalWinId()) applyWebAppTaskbarIdentity();
  return QMainWindow::event(event);
}

void BrowserWindow::applyWebAppTaskbarIdentity() {
  const auto *tab = activeWebAppTab();
  const auto &app = tab ? *tab->webApp : *webApp_;
  const QIcon &icon = tab ? tab->webAppIcon : webAppLaunchIcon_;
  // Bind all web app windows to the unified Quick Access hub desktop entry
  // (`dalinira-webapp-hub.desktop`) so pinning stays anchored to one entry.
  // While running, both the live window icon and the hub desktop entry show
  // the active platform (YouTube, GitHub, ...); on close, closeEvent() reverts
  // the hub desktop entry back to the Quick Access icon.
  const QString id = dalinira::core::WebAppInstaller::hubDesktopId();
  if (id.isEmpty()) return;
  if (windowTitle() != app.name) setWindowTitle(app.name);
  if (!icon.isNull()) {
    if (windowIcon().cacheKey() != icon.cacheKey()) setWindowIcon(icon);
    if (QWindow *wh = windowHandle()) wh->setIcon(icon);
  }
  if (QGuiApplication::platformName() != QLatin1String("offscreen") &&
      qApp->property("daliniraHubActiveAppId").toString() != app.id) {
    const QString dataDir = services_.profileService
                                ? services_.profileService->profilePath()
                                : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    const dalinira::core::WebAppInstaller installer(
        dataDir, dalinira::core::WebAppInstaller::defaultApplicationsDirectory(),
        dalinira::core::WebAppInstaller::defaultExecutable());
    if (installer.setHubActiveApp(app)) {
      qApp->setProperty("daliniraHubActiveAppId", app.id);
    }
  }
  if (!internalWinId()) return;
#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
  if (QGuiApplication::platformName() == QLatin1String("wayland")) {
    dalinira::engine::wayland::setTopLevelAppId(windowHandle(), id);
    if (!icon.isNull()) dalinira::engine::wayland::setTopLevelIcon(windowHandle(), icon);
    return;
  }
#endif
  dalinira::engine::setTopLevelWindowClass(this, id.toLatin1());
}

void BrowserWindow::resizeEvent(QResizeEvent *event) {
  if (hoverCard_) hoverCard_->hideCard();
  QMainWindow::resizeEvent(event);
  if (webAppPopup_) QTimer::singleShot(0, this, [this] { repositionWebAppPopup(); });
  updateWindowCornerMask(this);
  updatePermissionBubblePosition();
  updateSiteControlsBubblePosition();
  repositionTranslateBubble();
  updateFindBarPosition();
  if (downloadPopup_ && downloadPopup_->isVisible()) downloadPopup_->reposition(mediaDownload_);
  if (!isMaximized() && !isFullScreen() && !(windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen))) {
    lastNormalSize_ = size();
    lastNormalGeometry_ = geometry();
    setProperty("daliniraRestoredSize", lastNormalSize_);
  } else if (isMaximized()) {
    const QRect norm = normalGeometry();
    if (norm.isValid() && norm.width() >= 600 && norm.height() >= 400) {
      lastNormalSize_ = norm.size();
      lastNormalGeometry_ = norm;
      setProperty("daliniraRestoredSize", lastNormalSize_);
    }
  }
}

void BrowserWindow::moveEvent(QMoveEvent *event) {
  if (hoverCard_) hoverCard_->hideCard();
  QMainWindow::moveEvent(event);
  repositionWebAppPopup();
  updatePermissionBubblePosition();
  updateSiteControlsBubblePosition();
  repositionTranslateBubble();
  if (downloadPopup_ && downloadPopup_->isVisible()) downloadPopup_->reposition(mediaDownload_);
  if (!isMaximized() && !isFullScreen() && !(windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen))) {
    lastNormalGeometry_ = geometry();
    lastNormalSize_ = size();
    setProperty("daliniraRestoredSize", lastNormalSize_);
  }
}

QSize BrowserWindow::restoredSize() const {
  if (lastNormalSize_.isValid() && lastNormalSize_.width() >= 600 && lastNormalSize_.height() >= 400) {
    return lastNormalSize_;
  }
  const QRect norm = normalGeometry();
  if (norm.isValid() && norm.width() >= 600 && norm.height() >= 400) {
    return norm.size();
  }
  return QSize(1200, 800);
}

QRect BrowserWindow::restoredGeometry() const {
  if (lastNormalGeometry_.isValid() && lastNormalGeometry_.width() >= 600 && lastNormalGeometry_.height() >= 400) {
    return lastNormalGeometry_;
  }
  const QRect norm = normalGeometry();
  if (norm.isValid() && norm.width() >= 600 && norm.height() >= 400) {
    return norm;
  }
  return QRect(100, 100, 1200, 800);
}

Qt::Edges BrowserWindow::calculateEdges(const QPoint &pos) const {
  return windowResizeEdges(size(), pos, windowState());
}

void BrowserWindow::updateCursorShape(const QPoint &pos) {
  if (isMaximized() || isFullScreen() ||
      property("daliniraDragCaptureShell").toBool() ||
      dalinira::desktop_tabs::TabDragController::instance().isActive()) {
    if (hasOverrideCursor_) {
      QGuiApplication::restoreOverrideCursor();
      hasOverrideCursor_ = false;
    }
    unsetCursor();
    return;
  }
  const Qt::Edges edges = calculateEdges(pos);
  if (edges != 0) {
    Qt::CursorShape shape = Qt::ArrowCursor;
    if ((edges & Qt::LeftEdge && edges & Qt::TopEdge) ||
        (edges & Qt::RightEdge && edges & Qt::BottomEdge)) {
      shape = Qt::SizeFDiagCursor;
    } else if ((edges & Qt::RightEdge && edges & Qt::TopEdge) ||
               (edges & Qt::LeftEdge && edges & Qt::BottomEdge)) {
      shape = Qt::SizeBDiagCursor;
    } else if (edges & (Qt::LeftEdge | Qt::RightEdge)) {
      shape = Qt::SizeHorCursor;
    } else if (edges & (Qt::TopEdge | Qt::BottomEdge)) {
      shape = Qt::SizeVerCursor;
    }
    if (!hasOverrideCursor_) {
      QGuiApplication::setOverrideCursor(shape);
      hasOverrideCursor_ = true;
      currentOverrideShape_ = shape;
    } else if (currentOverrideShape_ != shape) {
      QGuiApplication::changeOverrideCursor(shape);
      currentOverrideShape_ = shape;
    }
  } else {
    if (hasOverrideCursor_) {
      QGuiApplication::restoreOverrideCursor();
      hasOverrideCursor_ = false;
    }
    unsetCursor();
  }
}

void BrowserWindow::handleManualResize(const QPoint &globalPos) {
  if (!resizing_ || resizeEdges_ == 0) return;
  const QPoint diff = globalPos - resizeStartPos_;
  QRect newGeo = resizeStartGeometry_;
  const QSize minSz = minimumSizeHint().expandedTo(minimumSize());
  const int minW = std::max(640, minSz.width());
  const int minH = std::max(420, minSz.height());

  if (resizeEdges_ & Qt::LeftEdge) {
    const int newWidth = std::max(minW, resizeStartGeometry_.width() - diff.x());
    newGeo.setLeft(resizeStartGeometry_.right() - newWidth + 1);
  }
  if (resizeEdges_ & Qt::RightEdge) {
    const int newWidth = std::max(minW, resizeStartGeometry_.width() + diff.x());
    newGeo.setWidth(newWidth);
  }
  if (resizeEdges_ & Qt::TopEdge) {
    const int newHeight = std::max(minH, resizeStartGeometry_.height() - diff.y());
    newGeo.setTop(resizeStartGeometry_.bottom() - newHeight + 1);
  }
  if (resizeEdges_ & Qt::BottomEdge) {
    const int newHeight = std::max(minH, resizeStartGeometry_.height() + diff.y());
    newGeo.setHeight(newHeight);
  }

  // Through the X server first (top level before the embedded page); see
  // x11_top_level_geometry.h. Elsewhere this is setGeometry().
  dalinira::engine::setTopLevelGeometry(this, newGeo);
}

void BrowserWindow::mouseDoubleClickEvent(QMouseEvent *event) {
  // Empty space in the header row maximizes or restores, as in the tab strip's
  // own empty area (both layout modes).
  if (event->button() == Qt::LeftButton && isTitleDragPoint(event->position().toPoint())) {
    titleMovePending_ = false;
    onMaximizeRestoreClicked();
    event->accept();
    return;
  }
  QMainWindow::mouseDoubleClickEvent(event);
}

int BrowserWindow::titleDragZoneHeight() const {
  if (topBarAutoHide_ && topBarAutoHide_->state() == dalinira::layout::TopBarState::Collapsed) return 0;
  return topBar_ && !topBar_->isHidden() ? topBar_->height() : 0;
}

bool BrowserWindow::isTitleDragPoint(const QPoint &windowPos) const {
  if (isFullScreen()) return false;
  if (const int strip = titleDragZoneHeight(); strip > 0) return windowPos.y() <= strip;
  // Side-panel layouts (Zen's compact mode): the window controls strip while
  // revealed from the top edge, and the panel's header row.
  if (QWidget *controls = layoutController_ ? layoutController_->windowControlsStrip() : nullptr;
      controls && controls->isVisible() && QRect(controls->mapTo(this, QPoint(0, 0)), controls->size()).contains(windowPos))
    return true;
  if (!sidePanel_ || !sidePanel_->isVisible()) return false;
  const QRect area = sidePanel_->windowDragArea();
  return !area.isEmpty() && QRect(sidePanel_->mapTo(this, area.topLeft()), area.size()).contains(windowPos);
}

void BrowserWindow::mousePressEvent(QMouseEvent *event) {
  if (event->button() == Qt::LeftButton) {
    const QPoint pos = event->position().toPoint();
    const Qt::Edges edges = calculateEdges(pos);
    if (edges != 0) {
      bool started = false;
      if (windowHandle()) {
        started = windowHandle()->startSystemResize(edges);
      }
      if (!started) {
        resizing_ = true;
        resizeEdges_ = edges;
        resizeStartPos_ = event->globalPosition().toPoint();
        resizeStartGeometry_ = geometry();
        grabMouse();
      }
      event->accept();
      return;
    }
    // Empty space in the title area (controls take their own presses). A
    // click is not a drag: the move starts once the pointer really moves.
    if (isTitleDragPoint(pos)) {
      titleMovePending_ = true;
      titleMovePressPos_ = event->globalPosition().toPoint();
      event->accept();
      return;
    }
  }
  QMainWindow::mousePressEvent(event);
}

void BrowserWindow::mouseMoveEvent(QMouseEvent *event) {
  if (titleMovePending_) {
    const QPoint globalPos = event->globalPosition().toPoint();
    if (!(event->buttons() & Qt::LeftButton)) {
      titleMovePending_ = false;
    } else if ((globalPos - titleMovePressPos_).manhattanLength() >= QApplication::startDragDistance()) {
      titleMovePending_ = false;
      // The window manager moves the window (X11 _NET_WM_MOVERESIZE, Wayland
      // xdg_toplevel.move): KWin and others then snap, tile, maximize at the
      // top edge and restore a dragged maximized window, as for any window.
      if (dalinira::layout::startWindowMove(this)) {
        event->accept();
        return;
      }
      // Fallback for a window manager without a native move.
      if (!isMaximized()) {
        manualMoving_ = true;
        manualMoveOffset_ = titleMovePressPos_ - this->pos();
        grabMouse();
      }
    }
    event->accept();
    return;
  }
  if (manualMoving_) {
    if (event->buttons() & Qt::LeftButton) {
      move(event->globalPosition().toPoint() - manualMoveOffset_);
      event->accept();
      return;
    }
    manualMoving_ = false;
    releaseMouse();
  }
  if (resizing_) {
    handleManualResize(event->globalPosition().toPoint());
    event->accept();
    return;
  }
  if (!property("daliniraDragCaptureShell").toBool() &&
      !dalinira::desktop_tabs::TabDragController::instance().isActive()) {
    updateCursorShape(event->position().toPoint());
  } else {
    if (hasOverrideCursor_) {
      QGuiApplication::restoreOverrideCursor();
      hasOverrideCursor_ = false;
    }
    unsetCursor();
  }
  QMainWindow::mouseMoveEvent(event);
}

void BrowserWindow::mouseReleaseEvent(QMouseEvent *event) {
  titleMovePending_ = false;
  if (manualMoving_) {
    manualMoving_ = false;
    releaseMouse();
    event->accept();
    return;
  }
  if (resizing_) {
    resizing_ = false;
    resizeEdges_ = {};
    releaseMouse();
    event->accept();
    return;
  }
  if (hasOverrideCursor_) {
    QGuiApplication::restoreOverrideCursor();
    hasOverrideCursor_ = false;
  }
  unsetCursor();
  QMainWindow::mouseReleaseEvent(event);
}

QIcon BrowserWindow::tabIconForRecord(const BrowserTabInfo &info) const {
  if (info.isInternal && !info.icon.isNull()) {
    return info.icon;
  }
  const bool isNewTab = isNewTabUrl(info.url) || info.url.isEmpty();
  if (isNewTab) {
    return BrowserIcons::appIcon();
  }
  if (!info.icon.isNull()) {
    return info.icon;
  }
  return BrowserIcons::appIcon();
}

QUrl BrowserWindow::tabActionUrl(int index) const {
  if (index < 0 || index >= tabs_.size()) return {};
  if (tabs_[index].deferredUrl.isValid()) return tabs_[index].deferredUrl;  // restored, not loaded yet
  if (auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(tabs_[index].engineView.data()))
    return gecko->documentUrl();
  return tabs_[index].url;
}

QUrl BrowserWindow::tabReopenUrl(int index) const {
  const QUrl document = tabActionUrl(index);
  if (!document.isEmpty() || index < 0 || index >= tabs_.size()) return document;
  const auto *view = tabs_[index].engineView.data();
  return view ? view->url() : document;
}

void BrowserWindow::updateBookmarkButtonState() {
  if (!bookmarkBtn_) return;
  bookmarkBtn_->setEnabled(!isActiveTabTor());
  if (isActiveTabTor()) return;
  QUrl url = (tabStrip_->currentIndex() >= 0 && tabStrip_->currentIndex() < tabs_.size() ? tabs_[tabStrip_->currentIndex()].url : QUrl{});
  // A pending address-bar intent is not the live Gecko document. A refused
  // or delayed navigation must not bookmark that uncommitted target.
  if (auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(currentEngineView())) url = gecko->documentUrl();
  const bool bookmarked = services_.profileService && !isNewTabUrl(url) && services_.profileService->isBookmarked(url);
  // The toolbar follows the application theme (BookmarkVisuals::icon is the
  // fixed dark-popup palette, washed out on the light toolbar).
  bookmarkBtn_->setIcon(BrowserIcons::icon(bookmarked ? BrowserIcon::BookmarkEdit : BrowserIcon::BookmarkAdd));
  bookmarkBtn_->setToolTip(bookmarked
      ? I18n::text(QStringLiteral("library.edit_bookmark"))
      : I18n::text(QStringLiteral("toolbar.bookmark_add")));
}

// Extension update notices from the Gecko host, for any extension. A new
// version is never installed silently (an AMO update once left every page
// load hanging): the active window offers it once per version under the
// extension button, and "Later" is remembered for that extension and version.
// Offers Gecko already installed by itself are dropped by ExtensionRegistry.
void BrowserWindow::connectExtensionUpdateNotices() {
  auto *backend = qobject_cast<dalinira::engine::GeckoBackend *>(
      dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
  auto *session = backend ? backend->session() : nullptr;
  if (!session) return;
  const QPointer<dalinira::engine::GeckoSession> guarded(session);
  auto *registry = session->extensionRegistry();
  {
    // One-time move of the former per-extension "Later" key to the generic one.
    QSettings settings;
    const QString legacyKey = QStringLiteral("extensions/uBlockOrigin/updateLater");
    if (settings.contains(legacyKey)) {
      settings.setValue(QStringLiteral("extensions/updateLater/uBlock0@raymondhill.net"), settings.value(legacyKey));
      settings.remove(legacyKey);
    }
  }
  // The Firefox theme Gecko wears is DaliNira's chrome theme (every window;
  // the sync does nothing when it did not change).
  connect(registry, &dalinira::engine::ExtensionRegistry::themesChanged, this, [this, registry] {
    syncFirefoxThemeFromRegistry(registry);
    for (auto *page : findChildren<ExtensionsPage *>()) page->refresh();
  });
  syncFirefoxThemeFromRegistry(registry);
  connect(registry, &dalinira::engine::ExtensionRegistry::extensionsChanged, this, [this] {
    for (auto *page : findChildren<ExtensionsPage *>()) page->refresh();
    // Pins, names and icons may have changed: the button and extension tabs.
    updateExtensionAction();
    for (int i = 0; i < tabs_.size(); ++i)
      if (tabs_[i].url.scheme() == QLatin1String("moz-extension"))
        applyTabFavicon(i, tabs_[i].engineView.data(), QIcon(), false);
  });
  connect(session, &dalinira::engine::GeckoSession::eventReceived, this, [this](const QJsonObject &event) {
    if (event.value(QStringLiteral("type")).toString() == QLatin1String("focus")
        && event.value(QStringLiteral("active")).toBool()) {
      dismissTranslateBubble();
      dismissSiteControlsBubble();
    }
  });
  connect(registry, &dalinira::engine::ExtensionRegistry::updateNotice, this,
          [this, guarded](const QString &id, const QString &state, const QString &current, const QString &available,
                          const QString &error) {
    for (auto *page : findChildren<ExtensionsPage *>()) page->refresh();
    // One window answers: the active one, else the first visible browser window.
    QWidget *active = QApplication::activeWindow();
    if (qobject_cast<BrowserWindow *>(active) ? active != this : !isVisible()) return;
    if (!qobject_cast<BrowserWindow *>(active)) {
      for (QWidget *widget : QApplication::topLevelWidgets())
        if (qobject_cast<BrowserWindow *>(widget) && widget->isVisible()) {
          if (widget != this) return;
          break;
        }
    }
    // Under the extension's button, else the extensions button, else the menu.
    QWidget *anchor = extensionsToolbar_ ? extensionsToolbar_->anchorFor(id) : nullptr;
    if (!anchor) anchor = mainMenuBtn_;
    const auto *info = guarded ? guarded->extensionRegistry()->find(id) : nullptr;
    const QString name = info ? info->name : id;
    const QPoint below = anchor ? anchor->mapToGlobal(QPoint(0, anchor->height())) : QCursor::pos();
    if (state == QLatin1String("available")) {
      static QHash<QString, QString> shownFor;
      const QString dismissedKey = QStringLiteral("extensions/updateLater/") + id;
      if (available.isEmpty() || shownFor.value(id) == available ||
          QSettings().value(dismissedKey).toString() == available) return;
      shownFor.insert(id, available);
      auto *menu = new QMenu(this);
      menu->setAttribute(Qt::WA_DeleteOnClose);
      QAction *title = menu->addAction(I18n::text(QStringLiteral("extensions.update.available"))
                                           .arg(name, available, current));
      title->setEnabled(false);
      menu->addSeparator();
      connect(menu->addAction(I18n::text(QStringLiteral("extensions.update.install_now"))), &QAction::triggered, this,
              [guarded, id] { if (guarded) guarded->installExtensionUpdate(id); });
      connect(menu->addAction(I18n::text(QStringLiteral("extensions.update.later"))), &QAction::triggered, this,
              [dismissedKey, available] { QSettings().setValue(dismissedKey, available); });
      menu->popup(below);
    } else if (state == QLatin1String("installed")) {
      QToolTip::showText(below, I18n::text(QStringLiteral("extensions.update.installed")).arg(name, current), anchor);
    } else if (state == QLatin1String("failed")) {
      QToolTip::showText(below, I18n::text(QStringLiteral("extensions.update.failed")).arg(name, error), anchor);
    }
  });
  // Installs from addons.mozilla.org (and an extension's optional or an
  // update's new permissions): the window of the asking tab answers in
  // DaliNira's install dialog; no answer within the host's time limit is a
  // refusal there.
  connect(registry, &dalinira::engine::ExtensionRegistry::installRequested, this,
          [this, guarded](const dalinira::engine::ExtensionInstallRequest &request) {
    if (!answersExtensionNotice(request.tabId)) return;
    showExtensionInstallRequest(guarded, request);
  });
  connect(registry, &dalinira::engine::ExtensionRegistry::installFinished, this,
          [this](const QString &tabId, const QString &id, const QString &name, const QString &version,
                 bool installed, const QString &code) {
    for (auto *page : findChildren<ExtensionsPage *>()) page->refresh();
    if (!answersExtensionNotice(tabId)) return;
    const QString shown = name.isEmpty() ? id : name;
    if (installed) {
      QWidget *anchor = extensionsToolbar_ ? extensionsToolbar_->anchorFor(id) : nullptr;
      if (!anchor && extensionsToolbar_) anchor = extensionsToolbar_->menuButton();
      if (!anchor) anchor = mainMenuBtn_;
      const QPoint below = anchor ? anchor->mapToGlobal(QPoint(0, anchor->height())) : QCursor::pos();
      QToolTip::showText(below, I18n::text(QStringLiteral("extensions.install.done_version")).arg(shown, version), anchor);
      return;
    }
    QMessageBox::warning(this, I18n::text(QStringLiteral("extensions.install.error_title")),
                         ExtensionsPage::installErrorText(code, shown, shown, id));
  });
}

// The window that answers a host notice about tab `tabId`: the window showing
// that tab, else (no tab, or a tab of no window) the active browser window,
// else the first visible one.
bool BrowserWindow::answersExtensionNotice(const QString &tabId) const {
  if (!tabId.isEmpty()) {
    for (QWidget *widget : QApplication::topLevelWidgets()) {
      auto *window = qobject_cast<BrowserWindow *>(widget);
      if (!window) continue;
      for (const auto &tab : window->tabs_) {
        auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(tab.engineView.data());
        if (gecko && gecko->hostTabId() == tabId) return window == this;
      }
    }
  }
  QWidget *active = QApplication::activeWindow();
  if (qobject_cast<BrowserWindow *>(active)) return active == this;
  for (QWidget *widget : QApplication::topLevelWidgets())
    if (qobject_cast<BrowserWindow *>(widget) && widget->isVisible()) return widget == this;
  return false;
}

void BrowserWindow::showExtensionInstallRequest(QPointer<dalinira::engine::GeckoSession> session,
                                                const dalinira::engine::ExtensionInstallRequest &request) {
  if (!session || request.requestId.isEmpty()) return;
  // A private window never changes the profile's extensions (the host also
  // refuses installs from private tabs).
  if (isIncognito()) {
    session->answerExtensionInstall(request.requestId, false, false);
    return;
  }
  // Not modal to the whole application: the page and other windows go on;
  // closing the dialog is Cancel.
  QDialog *dialog = ExtensionsPage::createInstallDialog(this, ExtensionsPage::promptFor(request));
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::WindowModal);
  const QString requestId = request.requestId;
  const QString kind = request.kind;
  const QString name = request.name;
  const QString id = request.id;
  connect(dialog, &QDialog::finished, this, [this, session, dialog, requestId, kind, name, id](int result) {
    if (!session) return;
    const bool accept = result == QDialog::Accepted;
    auto *reply = session->answerExtensionInstall(requestId, accept, ExtensionsPage::allowsPrivate(dialog));
    if (!reply || !accept) return;
    connect(reply, &dalinira::engine::GeckoRequest::finished, this,
            [this, kind, name, id](const QString &status, const QJsonObject &result) {
      if (status == QLatin1String("completed")) return;
      // Refused when the user answered (policy changed, prompt expired):
      // say so, the page's button would otherwise wait for nothing.
      const QString code = result.value(QStringLiteral("code")).toString();
      if (kind == QLatin1String("amo"))
        QMessageBox::warning(this, I18n::text(QStringLiteral("extensions.install.error_title")),
                             ExtensionsPage::installErrorText(code, name, name, id));
    });
  });
  dialog->open();
}

void BrowserWindow::createExtensionsToolbar(QLayout *navLayout,
                                            const std::function<void(QToolButton *)> &configureButton) {
  auto *backend = qobject_cast<dalinira::engine::GeckoBackend *>(
      dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
  auto *registry = backend && backend->session() ? backend->session()->extensionRegistry() : nullptr;
  dalinira::layout::ExtensionsToolbar::Hooks hooks;
  hooks.clickAction = [this](const QString &id) {
    if (auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(currentEngineView()))
      // An auto-hiding top bar lies over the page: the popup opens under it.
      gecko->clickExtensionAction(id, topBarAutoHide_ && topBarAutoHide_->isOverlaying() ? topBarAutoHide_->barHeight() : 0);
  };
  hooks.openOptions = [this](const QString &id) { manageExtension(id, QStringLiteral("open_options")); };
  hooks.setEnabled = [this](const QString &id, bool enabled) {
    manageExtension(id, enabled ? QStringLiteral("enable") : QStringLiteral("disable"));
  };
  hooks.remove = [this](const QString &id) { manageExtension(id, QStringLiteral("uninstall")); };
  // Stage 2 gives each extension a page of its own; until then both open
  // Settings > Extensions.
  hooks.manage = [this](const QString &id) { showExtensions(id); };
  // An extension's sidebar, in this window's Gecko display window.
  hooks.sidebarOpen = [this, registry](const QString &id) {
    auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(currentEngineView());
    return registry && gecko && registry->isSidebarOpen(gecko->hostWindowId(), id);
  };
  hooks.setSidebarOpen = [this, backend](const QString &id, bool open) {
    auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(currentEngineView());
    if (!gecko || isActiveTabTor() || !backend || !backend->session() || gecko->hostTabId().isEmpty()) return;
    backend->session()->setExtensionSidebar(gecko->hostTabId(), id, open);
  };
  hooks.configureButton = configureButton;
  // DaliNira's own features under the extensions: pin = show the button.
  hooks.features = [this] {
    using dalinira::layout::ExtensionsToolbar;
    namespace feature = dalinira::layout::ToolbarFeature;
    const auto iconOf = [](QToolButton *button, BrowserIcon fallback) {
      return button && !button->icon().isNull() ? button->icon() : BrowserIcons::icon(fallback);
    };
    return QList<ExtensionsToolbar::Feature>{
        {QString::fromLatin1(feature::kSongFinder), I18n::text(QStringLiteral("settings.features.pulse_title")),
         iconOf(pulseButton_, BrowserIcon::Pulse)},
        {QString::fromLatin1(feature::kDownloads), I18n::text(QStringLiteral("settings.features.downloads_title")),
         iconOf(mediaDownload_, BrowserIcon::Download)},
        {QString::fromLatin1(feature::kPasswords), I18n::text(QStringLiteral("settings.features.passwords_title")),
         iconOf(passwordsBtn_, BrowserIcon::LangPassword)},
        {QString::fromLatin1(feature::kTor), I18n::text(QStringLiteral("settings.features.tor_title")),
         iconOf(torButton_, BrowserIcon::Privacy)}};
  };
  hooks.activateFeature = [this](const QString &key) {
    namespace feature = dalinira::layout::ToolbarFeature;
    // A shown button opens its own popup under it; a hidden one opens what
    // does not need it (Pulse page, a Tor tab) or anchors under the menu.
    if (key == QLatin1String(feature::kSongFinder)) {
      if (pulseButton_ && !pulseButton_->isHidden()) pulseButton_->click();
      else showSongFinder();
    } else if (key == QLatin1String(feature::kDownloads)) {
      if (mediaDownload_) mediaDownload_->click();
    } else if (key == QLatin1String(feature::kPasswords)) {
      toggleLangPasswordPopup();
    } else if (key == QLatin1String(feature::kTor)) {
      if (torButton_ && !torButton_->isHidden()) torButton_->click();
      else openTorFromMenu();
    }
  };
  extensionsToolbar_ = new dalinira::layout::ExtensionsToolbar(registry, std::move(hooks), navBar_);
  navLayout->addWidget(extensionsToolbar_);
  connect(extensionsToolbar_, &dalinira::layout::ExtensionsToolbar::actionIconSeen, this,
          [this](const QString &id, const QImage &image) {
    // An extension's first action icon is its tab icon when its own icon is
    // not known; later per-site variants (e.g. a grey "off" icon) only change
    // the toolbar button.
    if (image.isNull() || extensionTabIcons_.contains(id)) return;
    extensionTabIcons_.insert(id, QIcon(QPixmap::fromImage(image)));
    // Extension pages already open (a restored dashboard) get the icon now.
    for (int i = 0; i < tabs_.size(); ++i)
      if (tabs_[i].url.scheme() == QLatin1String("moz-extension"))
        applyTabFavicon(i, tabs_[i].engineView.data(), QIcon(), false);
  });
}

void BrowserWindow::manageExtension(const QString &id, const QString &operation) {
  if (id.isEmpty()) return;
  // A private window never changes the profile's extensions.
  if (isIncognito() && operation != QLatin1String("open_options")) return;
  auto *backend = qobject_cast<dalinira::engine::GeckoBackend *>(
      dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
  auto *session = backend ? backend->session() : nullptr;
  if (!session) return;
  const auto *info = session->extensionRegistry()->find(id);
  QString name = info ? info->name : id;
  for (const auto &theme : session->extensionRegistry()->themes())
    if (theme.id == id) name = theme.name;
  auto *request = session->manageExtension(id, operation);
  if (!request) return;
  connect(request, &dalinira::engine::GeckoRequest::finished, this, [this, name](const QString &status) {
    if (status != QLatin1String("completed")) {
      QMessageBox::warning(this, I18n::text(QStringLiteral("settings.category.extensions")),
                           I18n::text(QStringLiteral("extensions.manage_failed")).arg(name));
    }
    // A refused change: the switches show the extension's real state again.
    for (auto *page : findChildren<ExtensionsPage *>()) page->refresh();
  });
}

void BrowserWindow::updateExtensionAction() {
  if (!extensionsToolbar_) return;
  auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(currentEngineView());
  if (isActiveTabTor()) {
    // Tor tabs run without any extension (fail closed).
    extensionsToolbar_->setPageState({}, false, I18n::text(QStringLiteral("extensions.toolbar.inactive_tor")));
  } else if (gecko) {
    extensionsToolbar_->setPageState(gecko->extensionActions(), true, {});
  } else {
    // DaliNira's own pages (settings, Lang Password, ...): the buttons stay
    // where they were, like Firefox does, without the page's badge.
    extensionsToolbar_->setPageState({}, false, I18n::text(QStringLiteral("extensions.toolbar.inactive_internal")));
  }
}

void BrowserWindow::applyToolbarFeatureVisibility() {
  using namespace dalinira::layout;
  const auto apply = [](QWidget *button, const char *key) {
    if (button) button->setVisible(isToolbarFeatureVisible(QString::fromLatin1(key)));
  };
  apply(pulseButton_, ToolbarFeature::kSongFinder);
  apply(mediaDownload_, ToolbarFeature::kDownloads);
  apply(passwordsBtn_, ToolbarFeature::kPasswords);
  apply(torButton_, ToolbarFeature::kTor);
}

QWidget *BrowserWindow::toolbarFeatureAnchor(QWidget *button) const {
  if (button && !button->isHidden()) return button;
  return mainMenuBtn_;
}

void BrowserWindow::toggleCurrentBookmark() {
  if (isActiveTabTor() || !services_.profileService) return;
  QUrl url = (tabStrip_->currentIndex() >= 0 && tabStrip_->currentIndex() < tabs_.size() ? tabs_[tabStrip_->currentIndex()].url : QUrl{});
  // A pending address-bar intent is not the live Gecko document. A refused
  // or delayed navigation must not bookmark that uncommitted target.
  if (auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(currentEngineView())) url = gecko->documentUrl();
  if (!url.isValid() || isNewTabUrl(url)) return;

  const int curIdx = tabStrip_ ? tabStrip_->currentIndex() : -1;
  QIcon currentIcon;
  if (curIdx >= 0 && curIdx < tabs_.size() && !tabs_[curIdx].icon.isNull()) {
    currentIcon = tabs_[curIdx].icon;
  } else if (currentEngineView() && !currentEngineView()->icon().isNull()) {
    currentIcon = currentEngineView()->icon();
  }
  if (!currentIcon.isNull()) {
    cacheNewTabFavicon(services_.profileService, url, currentIcon);
  }

  editBookmark(url, curIdx >= 0 && curIdx < tabs_.size() ? tabs_[curIdx].title : url.host());
}

void BrowserWindow::showBookmarksLibrary() {
  if (!services_.profileService) return;
  if (!bookmarksLibrary_) {
    bookmarksLibrary_ = new BookmarksLibrary(services_.profileService, this, services_.mediaDownload);
    connect(bookmarksLibrary_, &BookmarksLibrary::faviconRequested, this, [this](const QUrl &url) {
      QPointer<BookmarksLibrary> library = bookmarksLibrary_;
      requestBookmarkFavicon(url, [library, url](const QIcon &icon) { if (library && !icon.isNull()) library->updateFavicon(url, icon); });
    });
    connect(bookmarksLibrary_, &BookmarksLibrary::openUrlRequested, this, [this](const QUrl &url) { openBookmarkUrl(url, true); });
  }
  bookmarksLibrary_->show(); bookmarksLibrary_->raise(); bookmarksLibrary_->activateWindow();
}

void BrowserWindow::editBookmark(const QUrl &url, const QString &title) {
  if (services_.profileService) openBookmarkEditor(services_.profileService, url, title, QStringLiteral("toolbar"), this);
}

// The sidebar lists the saved bookmarks itself (Toolbar, Menu, Other with their
// folders); it does not depend on the bookmarks bar being visible.
void BrowserWindow::refreshSidePanelBookmarks() {
  if (!sidePanel_ || !services_.profileService) return;
  using dalinira::layout::SidePanelBookmarkNode;
  const auto folders = services_.profileService->bookmarkFolders();
  const auto items = services_.profileService->bookmarkItems();
  std::function<SidePanelBookmarkNode(const QString &)> build = [&](const QString &folder) {
    SidePanelBookmarkNode node;
    node.folder = folder;
    node.title = folder.contains('/') ? folder.section('/', -1) : BrowserProfileService::bookmarkFolderLabel(folder);
    node.icon = BookmarkVisuals::folderIcon(folder.section('/', 0, 0));
    if (folder.contains('/')) node.icon = BookmarkVisuals::icon(BrowserIcon::Folder);
    for (const auto &path : folders)
      if (path.startsWith(folder + '/') && path.count('/') == folder.count('/') + 1) node.children.push_back(build(path));
    for (const auto &item : items) {
      if (item.folder != folder) continue;
      SidePanelBookmarkNode page;
      page.title = item.title.isEmpty() ? item.url.toDisplayString() : item.title;
      page.url = item.url;
      page.icon = BookmarkVisuals::favicon(services_.profileService, item.url);
      node.children.push_back(page);
      QPointer<dalinira::layout::BrowserSidePanel> guard(sidePanel_);
      requestBookmarkFavicon(item.url, [guard, url = item.url](const QIcon &icon) {
        if (guard && !icon.isNull()) guard->setBookmarkIcon(url, icon);
      });
    }
    return node;
  };
  QVector<SidePanelBookmarkNode> roots;
  for (const auto &root : BrowserProfileService::bookmarkRoots()) {
    auto node = build(root);
    // Keep empty Menu/Other out of the way; the Toolbar root is always shown once any bookmark exists.
    if (!node.children.isEmpty()) roots.push_back(node);
  }
  sidePanel_->setBookmarks(roots);
}

void BrowserWindow::renderBookmarks() {
  using Metrics = dalinira::ui::BrowserChromeMetrics;
  if (!bookmarkBar_ || !services_.profileService) return;
  updateSidePanelTabs();
  refreshSidePanelBookmarks();
  updateBookmarkButtonState();
  if (bookmarkReorder_) bookmarkReorder_->clearItems();
  // QToolBar::clear() only detaches the widget actions: every previous button
  // would stay alive, hidden and parentless, until the window closes. Delete
  // them, deferred: a rebuild can run from a click handler of one of them
  // (the shortcut remove button).
  const QList<QAction *> previousActions = bookmarkBar_->actions();
  bookmarkBar_->clear();
  for (QAction *action : previousActions)
    if (action->parent() == bookmarkBar_) action->deleteLater();

  // 1. Far-left Tab Group button ("Yeni sekme grubu oluştur")
  appsBtn_ = new QToolButton(bookmarkBar_);
  appsBtn_->setObjectName(QStringLiteral("appsButton"));
  appsBtn_->setIcon(BrowserIcons::icon(BrowserIcon::Grid));
  appsBtn_->setToolTip(I18n::text(QStringLiteral("toolbar.new_tab_group")));
  appsBtn_->setFixedSize(28, Metrics::bookmarkButtonHeight);
  appsBtn_->setIconSize(QSize(Metrics::bookmarkIconSize,
                              Metrics::bookmarkIconSize));
  appsBtn_->setAutoRaise(true);
  const bool showTabGroups = QSettings().value(QStringLiteral("browser/showTabGroupsOnBookmarkBar"), true).toBool();
  appsBtn_->setVisible(showTabGroups);
  appsBtn_->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(appsBtn_, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
    showBookmarkContextMenu(QUrl(), QString(), appsBtn_->mapToGlobal(pos));
  });
  connect(appsBtn_, &QToolButton::clicked, this, &BrowserWindow::toggleTabGroupLauncher);
  bookmarkBar_->addWidget(appsBtn_);

  const auto folders = services_.profileService->bookmarkFolders();
  for (const auto &folder : folders) {
    if (!folder.startsWith(QStringLiteral("toolbar/")) || folder.count('/') != 1) continue;
    auto *button = new QToolButton(bookmarkBar_);
    button->setObjectName(QStringLiteral("bookmarkFolderButton"));
    button->setText(folder.section('/', -1));
    button->setIcon(BookmarkVisuals::icon(BrowserIcon::Folder));
    button->setProperty("bookmarkFolder", folder);
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(button);
    populateBookmarkFolderMenu(menu, folder);
    button->setMenu(menu);
    bookmarkBar_->addWidget(button);
  }
  for (const auto &bookmark : services_.profileService->bookmarkItems()) {
    if (bookmark.folder != QLatin1String("toolbar")) continue;
    auto *button = new QToolButton(bookmarkBar_);
    button->setObjectName(QStringLiteral("bookmarkItemButton"));
    button->setText(bookmark.title);
    button->setToolTip(bookmark.url.toDisplayString());
    button->setIcon(BookmarkVisuals::favicon(services_.profileService, bookmark.url));
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setProperty("dalinira-bookmark-url", bookmark.url);
    button->installEventFilter(this);
    button->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(button, &QWidget::customContextMenuRequested, this, [this, button, bookmark](const QPoint &pos) {
      showBookmarkContextMenu(bookmark.url, bookmark.title, button->mapToGlobal(pos));
    });
    connect(button, &QToolButton::clicked, this, [this, url = bookmark.url] {
      openBookmarkUrl(url, linkTargetFor(QGuiApplication::keyboardModifiers()));
    });
    bookmarkBar_->addWidget(button);
    if (bookmarkReorder_) bookmarkReorder_->addItem(button, button, bookmark.url);
    QPointer<QToolButton> guard(button);
    requestBookmarkFavicon(bookmark.url, [guard](const QIcon &icon) { if (guard && !icon.isNull()) guard->setIcon(icon); });
  }
}

void BrowserWindow::populateBookmarkFolderMenu(QMenu *menu, const QString &folder) {
  BookmarkVisuals::menu(menu);
  if (!services_.profileService) return;
  const auto folders = services_.profileService->bookmarkFolders();
  for (const auto &path : folders) {
    if (!path.startsWith(folder + '/') || path.count('/') != folder.count('/') + 1) continue;
    auto *child = menu->addMenu(BookmarkVisuals::icon(BrowserIcon::Folder), path.section('/', -1));
    child->setProperty("bookmarkFolder", path);
    populateBookmarkFolderMenu(child, path);
  }
  for (const auto &item : services_.profileService->bookmarkItems()) {
    if (item.folder != folder) continue;
    auto *action = menu->addAction(BookmarkVisuals::favicon(services_.profileService, item.url), item.title);
    action->setProperty("dalinira-bookmark-url", item.url);
    action->setToolTip(item.url.toDisplayString());
    connect(action, &QAction::triggered, this, [this, url = item.url] {
      openBookmarkUrl(url, linkTargetFor(QGuiApplication::keyboardModifiers()));
    });
    QPointer<QAction> guard(action);
    requestBookmarkFavicon(item.url, [guard](const QIcon &icon) { if (guard && !icon.isNull()) guard->setIcon(icon); });
  }
  menu->addSeparator();
  const auto descendants = services_.profileService->bookmarkItems();
  const bool hasPages = std::any_of(descendants.begin(), descendants.end(), [&](const auto &item) { return item.folder == folder || item.folder.startsWith(folder + '/'); });
  if (hasPages) connect(menu->addAction(BookmarkVisuals::icon(BrowserIcon::NewTab), I18n::text(QStringLiteral("bookmark.open_all_new_tabs"))), &QAction::triggered, this, [this, folder] {
    for (const auto &item : services_.profileService->bookmarkItems())
      if (item.folder == folder || item.folder.startsWith(folder + '/')) addNewTab(item.url);
  });
  connect(menu->addAction(BookmarkVisuals::icon(BrowserIcon::BookmarkAdd), I18n::text(QStringLiteral("library.new_bookmark"))), &QAction::triggered, this, [this, folder] {
    openBookmarkEditor(services_.profileService, {}, {}, folder, this);
  });
  connect(menu->addAction(BookmarkVisuals::icon(BrowserIcon::BookmarksLibrary), I18n::text(QStringLiteral("library.title"))), &QAction::triggered, this, [this, folder] {
    showBookmarksLibrary(); bookmarksLibrary_->selectSection(QStringLiteral("folder:") + folder);
  });

}

void BrowserWindow::populateBookmarkLocationsMenu(QMenu *menu) {
  BookmarkVisuals::menu(menu);
  for (const auto &root : BrowserProfileService::bookmarkRoots()) {
    auto *child = menu->addMenu(BookmarkVisuals::folderIcon(root), BrowserProfileService::bookmarkFolderLabel(root));
    child->setProperty("bookmarkFolder", root);
    populateBookmarkFolderMenu(child, root);
  }
  menu->addSeparator();
  auto *recent = menu->addMenu(BookmarkVisuals::icon(BrowserIcon::Clock), I18n::text(QStringLiteral("library.recent")));
  auto items = services_.profileService ? services_.profileService->bookmarkItems() : QList<BrowserProfileService::BookmarkItem>{};
  std::stable_sort(items.begin(), items.end(), [](const auto &a, const auto &b) { return a.dateAdded > b.dateAdded; });
  for (int i = 0; i < qMin(10, int(items.size())); ++i) {
    const auto item = items[i];
    auto *action = recent->addAction(BookmarkVisuals::favicon(services_.profileService, item.url), item.title);
    action->setProperty("dalinira-bookmark-url", item.url);
    connect(action, &QAction::triggered, this, [this, url = item.url] { openBookmarkUrl(url, false); });
  }
  connect(recent->addAction(BookmarkVisuals::icon(BrowserIcon::BookmarksLibrary), I18n::text(QStringLiteral("library.title"))), &QAction::triggered, this, [this] {
    showBookmarksLibrary(); if (bookmarksLibrary_) bookmarksLibrary_->selectSection(QStringLiteral("recent"));
  });
  auto *library = menu->addAction(BookmarkVisuals::icon(BrowserIcon::BookmarksLibrary), I18n::text(QStringLiteral("menu.bookmarks_manager")));
  addShortcutHint(library, QStringLiteral("bookmarks.manager"));
  connect(library, &QAction::triggered, this, &BrowserWindow::showBookmarksLibrary);
}

QIcon BrowserWindow::bookmarkFavicon(const QUrl &url) const {
  if (services_.profileService) {
    const QIcon cached = cachedNewTabFavicon(services_.profileService, url);
    if (!cached.isNull()) return cached;
  }
  for (const auto &tab : tabs_) {
    // Borrow only a favicon the tab's own page delivered. Any other tab icon
    // is a placeholder (the DaliNira icon a tab opens with, the generic site
    // tile, an internal page's icon) and must never become a site's favicon.
    if (!tab.pageIconReported || tab.isInternal) continue;
    if (!tab.icon.isNull() && !tab.url.isEmpty()) {
      if (tab.url.host().compare(url.host(), Qt::CaseInsensitive) == 0 ||
          dalinira::core::frequent_sites::frequentSiteKey(tab.url) == dalinira::core::frequent_sites::frequentSiteKey(url)) {
        if (services_.profileService) {
          cacheNewTabFavicon(services_.profileService, url, tab.icon);
        }
        return tab.icon;
      }
    }
  }
  return platformIconForBookmark(url, services_.profileService);
}

void BrowserWindow::updateBookmarkIconsForUrl(const QUrl &url, const QIcon &icon) {
  if (bookmarksLibrary_) bookmarksLibrary_->updateFavicon(url, icon);
  if (sidePanel_) sidePanel_->setBookmarkIcon(url, icon);
  if (!bookmarkBar_ || icon.isNull() || !url.isValid()) return;
  const QString targetHost = url.host().toLower();
  QString cleanTarget = targetHost;
  if (cleanTarget.startsWith(QLatin1String("www."))) cleanTarget = cleanTarget.mid(4);

  const auto buttons = bookmarkBar_->findChildren<QToolButton*>();
  for (QToolButton *btn : buttons) {
    const QVariant var = btn->property("dalinira-bookmark-url");
    if (!var.isValid()) continue;
    const QUrl bmUrl = var.toUrl();
    const QString bmHost = bmUrl.host().toLower();
    QString cleanBm = bmHost;
    if (cleanBm.startsWith(QLatin1String("www."))) cleanBm = cleanBm.mid(4);
    if (cleanTarget == cleanBm || targetHost == bmHost) {
      btn->setIcon(icon);
    }
  }

  const auto actions = bookmarkBar_->findChildren<QAction*>();
  for (QAction *act : actions) {
    const QVariant var = act->property("dalinira-bookmark-url");
    if (!var.isValid()) continue;
    const QUrl bmUrl = var.toUrl();
    const QString bmHost = bmUrl.host().toLower();
    QString cleanBm = bmHost;
    if (cleanBm.startsWith(QLatin1String("www."))) cleanBm = cleanBm.mid(4);
    if (cleanTarget == cleanBm || targetHost == bmHost) {
      act->setIcon(icon);
    }
  }
}

void BrowserWindow::requestBookmarkFavicon(const QUrl &url, std::function<void(const QIcon &)> callback) {
  if (!url.isValid() || isNewTabUrl(url)) return;

  if (services_.profileService) {
    const QIcon cached = cachedNewTabFavicon(services_.profileService, url);
    if (!cached.isNull()) {
      if (callback) callback(cached);
      return;
    }
  }

  for (const auto &tab : tabs_) {
    if (!tab.icon.isNull() && !tab.url.isEmpty() &&
        (tab.url.host().compare(url.host(), Qt::CaseInsensitive) == 0 ||
         dalinira::core::frequent_sites::frequentSiteKey(tab.url) == dalinira::core::frequent_sites::frequentSiteKey(url))) {
      if (services_.profileService) {
        cacheNewTabFavicon(services_.profileService, url, tab.icon);
      }
      if (callback) callback(tab.icon);
      return;
    }
  }

  fetchFaviconFromNetwork(url, callback);
}

void BrowserWindow::fetchFaviconFromNetwork(const QUrl &url, std::function<void(const QIcon &)> callback) {
  if (!url.isValid() || (url.scheme() != QLatin1String("http") && url.scheme() != QLatin1String("https"))) return;
  const QString host = url.host().toLower();
  if (host.isEmpty()) return;

  auto attempts = property("dalinira-bookmark-favicon-attempts").toMap();
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  if (attempts.contains(host) && now - attempts.value(host).toLongLong() < 60000) return;
  attempts.insert(host, now);
  setProperty("dalinira-bookmark-favicon-attempts", attempts);

  QUrl target;
  target.setScheme(url.scheme().isEmpty() ? QStringLiteral("https") : url.scheme());
  target.setHost(host);
  target.setPort(url.port());
  target.setPath(QStringLiteral("/favicon.ico"));

  auto *network = new QNetworkAccessManager(this);
  dalinira::network::applyProxyPolicy(network);
  QNetworkRequest request(target);
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
  request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
  request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
  request.setTransferTimeout(5000);

  auto *reply = network->get(request);
  constexpr qint64 maxBytes = 2 * 1024 * 1024;
  connect(reply, &QNetworkReply::readyRead, reply, [reply] {
    if (reply->bytesAvailable() > maxBytes) reply->abort();
  });
  connect(reply, &QNetworkReply::finished, this, [this, reply, network, url, callback = std::move(callback)] {
    if (reply->error() == QNetworkReply::NoError && reply->bytesAvailable() <= maxBytes) {
      const QByteArray bytes = reply->readAll();
      QImage image;
      if (!image.loadFromData(bytes)) {
        QBuffer buffer;
        QByteArray copy = bytes;
        buffer.setData(copy);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer);
        image = reader.read();
      }
      if (!image.isNull() && image.width() <= 1024 && image.height() <= 1024) {
        const QIcon icon(QPixmap::fromImage(image));
        if (services_.profileService) {
          cacheNewTabFavicon(services_.profileService, url, icon);
        }
        if (callback) callback(icon);
        updateBookmarkIconsForUrl(url, icon);
      }
    }
    reply->deleteLater();
    network->deleteLater();
  });
}

bool BrowserWindow::isCurrentTabNewTab() const {
  if (tabs_.isEmpty()) return false;
  const int idx = tabStrip_ ? tabStrip_->currentIndex() : -1;
  if (idx < 0 || idx >= tabs_.size()) return false;
  const auto &info = tabs_[idx];
  if (info.isInternal && !info.isTransferProxy) return false;

  // If the target or pending tab URL is set and is NOT a new tab URL, it cannot be a new tab.
  if (!info.url.isEmpty() && !isNewTabUrl(info.url)) {
    return false;
  }

  return isNewTabUrl(info.url);
}

void BrowserWindow::updateBookmarkBarVisibility() {
  // Called whenever the active tab may have become (or left) the New Tab page.
  updateSidePanelAutoHide();
  applyBookmarkBarPresentation();
}

void BrowserWindow::applyBookmarkBarPresentation() {
  if (!bookmarkBarController_) return;
  // Classic defaults to New Tab only; side layouts default to hidden.
  // An explicit preference takes precedence in every layout. New Tab only
  // is shown ONLY while the active tab is the
  // DaliNira New Tab page, hidden on every website, search results page,
  // internal non-New-Tab page and local page. Fullscreen never shows it.
  // A web app window never shows the bookmarks bar.
  const auto mode = webApp_ ? dalinira::layout::BookmarkBarMode::Never
                            : dalinira::layout::currentBookmarkBarMode(currentLayoutMode());
  bookmarkBarController_->update(mode, isCurrentTabNewTab(), isWebFullScreen_);
  updateTopBarAutoHide();
}

void BrowserWindow::applyBookmarkBarModeToAllWindows() {
  const auto options = dalinira::layout::currentFloatingBookmarkBarOptions();
  for (QWidget *widget : QApplication::topLevelWidgets()) {
    auto *window = qobject_cast<BrowserWindow *>(widget);
    if (!window) continue;
    if (window->bookmarkBarController_) window->bookmarkBarController_->setFloatingOptions(options);
    window->applyBookmarkBarPresentation();
    // Open Settings pages show the same choice (the bookmarks shortcut too).
    const auto settingsPages = window->findChildren<SettingsPage *>();
    for (SettingsPage *page : settingsPages) page->syncBookmarkBarControls();
  }
}

bool BrowserWindow::focusBookmarkBar() {
  revealTopBar();
  return bookmarkBarController_ && bookmarkBarController_->focusFromKeyboard();
}

void BrowserWindow::toggleBookmarkBar() {
  using dalinira::layout::BookmarkBarMode;
  // Hide, then bring back the mode it was hidden from (New Tab only after a
  // restart): one preference, no second stored value.
  static BookmarkBarMode lastShownMode = BookmarkBarMode::NewTabOnly;
  const BookmarkBarMode current = dalinira::layout::currentBookmarkBarMode(currentLayoutMode());
  if (current != BookmarkBarMode::Never) lastShownMode = current;
  dalinira::layout::setPersistedBookmarkBarMode(current == BookmarkBarMode::Never ? lastShownMode : BookmarkBarMode::Never);
  applyBookmarkBarModeToAllWindows();
}


// Menus extracted to browser_window_menus.cpp


QString BrowserWindow::currentSearchEngine() const {
  if (services_.profileService) {
    return services_.profileService->searchEngine();
  }
  return QSettings().value(QStringLiteral("browser/searchEngine"), QStringLiteral("DuckDuckGo")).toString();
}

void BrowserWindow::setSearchEngine(const QString &engine) {
  if (services_.profileService) {
    services_.profileService->setSearchEngine(engine);
    updateSearchEngineIcon();
  } else {
    QSettings().setValue(QStringLiteral("browser/searchEngine"), engine);
    updateSearchEngineIcon();
  }
}

void BrowserWindow::updateSearchEngineIcon() {
  const QString engine = currentSearchEngine();
  if (omnibox_) omnibox_->setPlaceholderText(searchEnginePlaceholder(engine));
  updateOmniboxLeadingIcon();
}

namespace {
// The address bar's site button describes web pages and local files.
bool showsSiteControls(const BrowserTabInfo &tab) {
  const QString scheme = tab.url.scheme();
  return !tab.isInternal && !isNewTabUrl(tab.url) && !tab.url.isEmpty() &&
         (scheme == QLatin1String("http") || scheme == QLatin1String("https") || scheme == QLatin1String("file"));
}

SiteControlsBubble::SiteDataSupport siteDataSupportFor(const BrowserTabInfo &tab, bool incognito) {
  using Support = SiteControlsBubble::SiteDataSupport;
  if (tab.url.scheme() != QLatin1String("http") && tab.url.scheme() != QLatin1String("https")) return Support::Unavailable;
  // The Gecko host clears a site's cookies and stored data (clear_site_data,
  // the "Forget on close" path) in the normal profile only.
  if (!tab.engineView || incognito) return Support::Unavailable;
  auto *gecko = qobject_cast<dalinira::engine::GeckoBackend *>(
      dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
  return gecko && gecko->session() && gecko->session()->supportsPrivacyControls() ? Support::ClearOnly
                                                                                   : Support::Unavailable;
}
}  // namespace

QIcon BrowserWindow::searchEngineIconFor(const QString &engineName) {
  if (services_.profileService) {
    for (const auto &custom : services_.profileService->customSearchEngines()) {
      if (custom.name == engineName) {
        const QUrl origin = searchEngineOriginUrl(custom.urlTemplate);
        if (origin.isValid()) {
          const QIcon cached = cachedNewTabFavicon(services_.profileService, origin);
          if (!cached.isNull()) return cached;
          const QIcon preset = platformPresetFavicon(origin);
          if (!preset.isNull()) return preset;
          if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
            requestSearchEngineFavicon(services_.profileService, origin, this, [this] {
              updateSearchEngineIcon();
            });
          }
        }
        return BrowserIcons::icon(BrowserIcon::Search);
      }
    }
  }
  return BrowserIcons::searchEngineIcon(engineName);
}

void BrowserWindow::updatePermissionChip() {
  if (!permissionChip_) return;
  using Mode = OmniboxPermissionChip::Mode;
  const int idx = tabStrip_ ? tabStrip_->currentIndex() : -1;
  const bool valid = idx >= 0 && idx < tabs_.size() && showsSiteControls(tabs_.at(idx));
  using Type = SitePermission::PermissionType;
  const QColor ink(0x0b, 0x1f, 0x3a);
  // Camera C1: the chip names what the site asks for or uses — the
  // microphone, the camera, or both.
  const auto chipIcon = [&](bool camera, bool microphone) {
    if (camera && microphone) return BrowserIcons::combinedMediaCaptureIcon(ink);
    return BrowserIcons::tintedIcon(camera ? BrowserIcon::Camera : BrowserIcon::Microphone, ink, ink, ink);
  };
  const auto chipText = [](bool camera, bool microphone, bool asking) {
    if (camera && microphone)
      return I18n::text(asking ? QStringLiteral("permission.chip_asking_camera_microphone")
                               : QStringLiteral("permission.chip_in_use_camera_microphone"));
    if (camera)
      return I18n::text(asking ? QStringLiteral("permission.chip_asking_camera")
                               : QStringLiteral("permission.chip_in_use_camera"));
    return I18n::text(asking ? QStringLiteral("permission.chip_asking") : QStringLiteral("permission.chip_in_use"));
  };
  const Type askingType = valid && activeGeckoPermission_ && activeGeckoPermission_->tabId == tabs_.at(idx).id
                              ? activeGeckoPermission_->type
                              : Type::Unsupported;
  const bool askingCamera = askingType == Type::MediaVideoCapture || askingType == Type::MediaAudioVideoCapture;
  const bool askingMicrophone = askingType == Type::MediaAudioCapture || askingType == Type::MediaAudioVideoCapture;
  const bool camera = valid && tabs_.at(idx).activeCamera;
  const bool microphone = valid && tabs_.at(idx).activeMicrophone;
  if (askingCamera || askingMicrophone) {
    permissionChip_->setMode(Mode::Asking, chipIcon(askingCamera, askingMicrophone),
                             chipText(askingCamera, askingMicrophone, true));
  } else if (camera || microphone) {
    permissionChip_->setMode(Mode::InUse, chipIcon(camera, microphone), chipText(camera, microphone, false));
  } else {
    permissionChip_->setMode(Mode::Hidden, chipIcon(false, true), QString());
  }
}

void BrowserWindow::updateOmniboxLeadingIcon() {
  updatePermissionChip();
  if (!searchEngineAction_ || !omnibox_) return;
  const auto searchIcon = [this](const QString &engineName) { return searchEngineIconFor(engineName); };
  const int idx = tabStrip_ ? tabStrip_->currentIndex() : -1;
  if (idx < 0 || idx >= tabs_.size()) {
    const QString engineName = currentSearchEngine();
    searchEngineAction_->setIcon(searchIcon(engineName));
    searchEngineAction_->setToolTip(I18n::text(QStringLiteral("toolbar.search_engine")).arg(engineName));
    return;
  }

  const auto &tab = tabs_.at(idx);
  if (!showsSiteControls(tab)) {
    const QString engineName = currentSearchEngine();
    searchEngineAction_->setIcon(searchIcon(engineName));
    searchEngineAction_->setToolTip(I18n::text(QStringLiteral("toolbar.search_engine")).arg(engineName));
    return;
  }

  const QString host = tab.url.host().isEmpty() ? tab.url.toString() : tab.url.host();

  if (tab.activeCamera && tab.activeMicrophone) {
    searchEngineAction_->setIcon(BrowserIcons::combinedMediaCaptureIcon());
    searchEngineAction_->setToolTip(I18n::text(QStringLiteral("toolbar.camera_mic_in_use")).arg(host));
  } else if (tab.activeCamera) {
    searchEngineAction_->setIcon(BrowserIcons::icon(BrowserIcon::Camera));
    searchEngineAction_->setToolTip(I18n::text(QStringLiteral("toolbar.camera_in_use")).arg(host));
  } else if (tab.activeMicrophone) {
    const QColor red(0xe5, 0x48, 0x4d);
    searchEngineAction_->setIcon(BrowserIcons::tintedIcon(BrowserIcon::Microphone, red, red, red));
    searchEngineAction_->setToolTip(I18n::text(QStringLiteral("toolbar.mic_in_use")).arg(host));
  } else if (tab.url.scheme() == QLatin1String("http")) {
    searchEngineAction_->setIcon(BrowserIcons::icon(BrowserIcon::InsecureContent));
    searchEngineAction_->setToolTip(I18n::text(QStringLiteral("toolbar.insecure_connection")).arg(host));
  } else {
    searchEngineAction_->setIcon(BrowserIcons::icon(BrowserIcon::Tune));
    searchEngineAction_->setToolTip(I18n::text(QStringLiteral("toolbar.site_info")).arg(host));
  }
}

void BrowserWindow::toggleSiteControlsBubble() {
  if (isActiveTabTor()) return;
  const int idx = tabStrip_ ? tabStrip_->currentIndex() : -1;
  if (idx < 0 || idx >= tabs_.size()) return;
  const auto &tab = tabs_.at(idx);
  if (!showsSiteControls(tab)) {
    showSettings(SettingsPage::Category::Search);
    return;
  }

  if (siteControlsBubble_ && siteControlsBubble_->isVisible()) {
    dismissSiteControlsBubble();
    return;
  }

  if (!siteControlsBubble_) {
    siteControlsBubble_ = new SiteControlsBubble(this);
    siteControlsBubble_->setProfileService(services_.profileService);
    connect(siteControlsBubble_, &SiteControlsBubble::permissionsResetRequested, this,
            &BrowserWindow::clearAllTabSessionPermissionsForOrigin);
    connect(siteControlsBubble_, &SiteControlsBubble::permissionRuleChanged, this,
            [this](const QString &key, const QString &origin, int choice) {
      if (choice != 0) {
        const int cIdx = tabStrip_ ? tabStrip_->currentIndex() : -1;
        if (cIdx != -1) {
          tabSessionGrants_.remove(TabSessionPermissionKey{tabs_[cIdx].id, origin, key});
        }
      }
    });
    connect(siteControlsBubble_, &SiteControlsBubble::permissionGrantRevoked, this,
            [this](const QString &key, const QString &origin) {
      const int cIdx = tabStrip_ ? tabStrip_->currentIndex() : -1;
      if (cIdx < 0 || cIdx >= tabs_.size()) return;
      tabSessionGrants_.remove(TabSessionPermissionKey{tabs_[cIdx].id, origin, key});
      // As in Chrome, the page loses the microphone or the camera at once.
      // Gecko's stop ends the tab's camera and microphone together.
      const bool capturing = (key == QLatin1String("microphone") && tabs_[cIdx].activeMicrophone) ||
                             (key == QLatin1String("camera") && tabs_[cIdx].activeCamera);
      if (capturing && BrowserProfileService::canonicalOrigin(tabs_[cIdx].url) == origin) {
        if (auto *gecko = qobject_cast<dalinira::engine::GeckoEngineView *>(tabs_[cIdx].engineView))
          gecko->stopMediaCapture();
      }
    });
    connect(siteControlsBubble_, &SiteControlsBubble::permissionVisitGrantRequested, this,
            [this](const QString &key, const QString &origin) {
      const int cIdx = tabStrip_ ? tabStrip_->currentIndex() : -1;
      if (cIdx >= 0 && cIdx < tabs_.size() && BrowserProfileService::canonicalOrigin(tabs_[cIdx].url) == origin)
        grantTabSessionPermission(tabs_[cIdx].id, origin, key);
    });
    connect(siteControlsBubble_, &SiteControlsBubble::manageMicrophoneRequested, this, [this] {
      dismissSiteControlsBubble();
      showSettings(SettingsPage::Category::Content);
      for (auto *page : findChildren<SettingsPage *>())
        if (pageStack_ && pageStack_->currentWidget() == page) page->openSitePermission(QStringLiteral("microphone"));
    });
    connect(siteControlsBubble_, &SiteControlsBubble::manageCameraRequested, this, [this] {
      dismissSiteControlsBubble();
      showSettings(SettingsPage::Category::Content);
      for (auto *page : findChildren<SettingsPage *>())
        if (pageStack_ && pageStack_->currentWidget() == page) page->openSitePermission(QStringLiteral("camera"));
    });
    // The Mikrofon page's meter: what sites hear, after DaliNira's effects.
    siteControlsBubble_->setMicrophoneLevelProvider([this] {
      auto *microphone = services_.audioEffects ? services_.audioEffects->microphoneEffects() : nullptr;
      auto *bridge = microphone ? microphone->bridge() : nullptr;
      if (!bridge) return NAN;
      const auto levels = bridge->levels();
      return levels.live ? levels.outputDb : NAN;
    });
    connect(siteControlsBubble_, &SiteControlsBubble::siteDataClearRequested, this, [this](const QString &host) {
      // Offered (ClearOnly) for a Gecko page of a normal window only.
      const int cIdx = tabStrip_ ? tabStrip_->currentIndex() : -1;
      if (cIdx < 0 || cIdx >= tabs_.size() || !showsSiteControls(tabs_[cIdx]) ||
          siteDataSupportFor(tabs_[cIdx], isIncognito()) != SiteControlsBubble::SiteDataSupport::ClearOnly ||
          tabs_[cIdx].url.host().toLower() != host)
        return;
      if (auto *backend = dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko))
        backend->clearSiteData(host);
    });
  }

  const QString canon = BrowserProfileService::canonicalOrigin(tab.url);
  const uint64_t currentId = tab.id;
  siteControlsBubble_->setPermissionsSupported(currentEngineSupports(dalinira::engine::EngineCapability::Permissions) &&
      (tab.url.scheme() == QLatin1String("http") || tab.url.scheme() == QLatin1String("https")));
  // Gecko answers microphone and camera requests from these rules
  // (handleGeckoPermissionRequest); Tor never offers either.
  const bool captureRulesSupported = !tab.isTor && BrowserProfileService::isPermissibleWebOrigin(tab.url);
  siteControlsBubble_->setMicrophoneRulesSupported(captureRulesSupported);
  siteControlsBubble_->setCameraRulesSupported(captureRulesSupported);
  siteControlsBubble_->setSiteDataSupport(siteDataSupportFor(tab, isIncognito()));
  siteControlsBubble_->updateForTab(
      tab.id, tab.url, tab.url.scheme() == QLatin1String("https"),
      tab.activeCamera, tab.activeMicrophone,
      [this, currentId, canon](const QString &permKey) {
        return hasTabSessionPermission(currentId, canon, permKey);
      });

  siteControlsBubble_->show();
  updateSiteControlsBubblePosition();
  // A Gecko page is a native window: a plain child widget would be painted
  // under it.
  keepOverlayAboveNativePage(siteControlsBubble_);
  siteControlsBubble_->setFocus();
}

void BrowserWindow::refreshSiteControlsBubble() {
  if (!siteControlsBubble_ || !siteControlsBubble_->isVisible()) return;
  const int idx = tabStrip_ ? tabStrip_->currentIndex() : -1;
  if (idx < 0 || idx >= tabs_.size() || !showsSiteControls(tabs_[idx])) {
    dismissSiteControlsBubble();
    return;
  }
  const auto &t = tabs_[idx];
  siteControlsBubble_->setPermissionsSupported(currentEngineSupports(dalinira::engine::EngineCapability::Permissions) &&
      (t.url.scheme() == QLatin1String("http") || t.url.scheme() == QLatin1String("https")));
  siteControlsBubble_->setMicrophoneRulesSupported(!t.isTor && BrowserProfileService::isPermissibleWebOrigin(t.url));
  siteControlsBubble_->setSiteDataSupport(siteDataSupportFor(t, isIncognito()));
  // The same page: keep the subpage the user is on.
  if (siteControlsBubble_->currentUrl() == t.url && siteControlsBubble_->hasActiveCam() == t.activeCamera &&
      siteControlsBubble_->hasActiveMic() == t.activeMicrophone)
    return;
  const QString canon = BrowserProfileService::canonicalOrigin(t.url);
  siteControlsBubble_->updateForTab(
      t.id, t.url, t.url.scheme() == QLatin1String("https"),
      t.activeCamera, t.activeMicrophone,
      [this, id = t.id, canon](const QString &k) {
        return hasTabSessionPermission(id, canon, k);
      });
  updateSiteControlsBubblePosition();
}

void BrowserWindow::dismissSiteControlsBubble() {
  if (siteControlsBubble_ && siteControlsBubble_->isVisible()) {
    siteControlsBubble_->hide();
  }
}

bool BrowserWindow::isInsideSiteControls(QWidget *target, const QPoint &globalPos) const {
  if (!siteControlsBubble_ || !siteControlsBubble_->isVisible()) return false;

  if (target) {
    if (target == siteControlsBubble_ || siteControlsBubble_->isAncestorOf(target)) {
      return true;
    }
    const auto combos = siteControlsBubble_->findChildren<QComboBox *>();
    for (auto *combo : combos) {
      if (!combo) continue;
      QWidget *v = combo->view();
      if (v && (target == v || v->isAncestorOf(target))) {
        return true;
      }
      QWidget *w = v ? v->window() : nullptr;
      if (w && (target == w || w->isAncestorOf(target))) {
        return true;
      }
    }
  }

  const QRect bubbleGlobalRect(siteControlsBubble_->mapToGlobal(QPoint(0, 0)), siteControlsBubble_->size());
  if (bubbleGlobalRect.contains(globalPos)) {
    return true;
  }

  const auto combos = siteControlsBubble_->findChildren<QComboBox *>();
  for (auto *combo : combos) {
    if (!combo) continue;
    QWidget *v = combo->view();
    if (v && v->isVisible()) {
      const QRect vRect(v->mapToGlobal(QPoint(0, 0)), v->size());
      if (vRect.contains(globalPos)) {
        return true;
      }
      QWidget *w = v->window();
      if (w && w->isVisible()) {
        const QRect wRect(w->mapToGlobal(QPoint(0, 0)), w->size());
        if (wRect.contains(globalPos)) {
          return true;
        }
      }
    }
  }

  return false;
}

bool BrowserWindow::eventFilter(QObject *watched, QEvent *event) {
  if (watched == omnibox_ && isActiveTabTor() &&
      (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
    auto *key = static_cast<QKeyEvent *>(event);
    if (key->matches(QKeySequence::Copy) || key->matches(QKeySequence::Cut) || key->matches(QKeySequence::Paste)) {
      event->accept();
      return true;
    }
  }
  if (progressBar_ && bodyContainer_ && centralWidget() && (watched == bodyContainer_ || watched == centralWidget()) &&
      (event->type() == QEvent::Move || event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
    placeLoadProgressLine();
  }
  if (watched == activeContentContextMenu_ && event->type() == QEvent::MouseButtonPress && event->spontaneous()) {
    auto *mouse = static_cast<QMouseEvent *>(event);
    if (mouse->button() == Qt::RightButton && !activeContentContextMenu_->rect().contains(mouse->position().toPoint())) {
      if (auto *source = qobject_cast<dalinira::engine::GeckoEngineView *>(currentEngineView())) {
        source->requestContextMenu(source->mapFromGlobal(mouse->globalPosition().toPoint()),
                                   mouse->modifiers().testFlag(Qt::ShiftModifier));
      }
    }
  }
  // The address field joins its suggestion list while the list is shown.
  // Before the re-entrancy guard below: the list is often hidden from inside
  // this filter, and a skipped Hide left the field's bottom edge open.
  if (omnibox_ && watched == suggestionPopup_ &&
      (event->type() == QEvent::Show || event->type() == QEvent::Hide)) {
    const bool open = event->type() == QEvent::Show;
    if (omnibox_->property("suggestionsOpen").toBool() != open) {
      omnibox_->setProperty("suggestionsOpen", open);
      omnibox_->style()->unpolish(omnibox_);
      omnibox_->style()->polish(omnibox_);
    }
  }
  static thread_local bool inEventFilter = false;
  if (inEventFilter) return false;
  struct FilterGuard {
    bool &flag;
    FilterGuard(bool &f) : flag(f) { flag = true; }
    ~FilterGuard() { flag = false; }
  } filterGuard(inEventFilter);

  if (navigationInSidePanel() && event->type() == QEvent::Show) {
    auto *popup = qobject_cast<QWidget *>(watched);
    // Toolbar panels used to open to the left of buttons near the right
    // window edge. Their same widgets must also fit beside a left sidebar.
    if (popup && popup->windowType() == Qt::Popup &&
        (popup->parentWidget() == this || isAncestorOf(popup)) && popup->screen()) {
      const QRect available = popup->screen()->availableGeometry();
      const QPoint position(std::clamp(popup->x(), available.left(), std::max(available.left(), available.right() - popup->width() + 1)),
                            std::clamp(popup->y(), available.top(), std::max(available.top(), available.bottom() - popup->height() + 1)));
      popup->move(position);
    }
  }

  if (event->type() == QEvent::MouseButtonRelease &&
      static_cast<QMouseEvent *>(event)->button() == Qt::MiddleButton) {
    const QUrl bookmarkUrl = watched->property("dalinira-bookmark-url").toUrl();
    if (bookmarkUrl.isValid()) {
      openBookmarkUrl(bookmarkUrl, linkTargetFor(static_cast<QMouseEvent *>(event)->modifiers(), true));
      return true;
    }
  }

  // A focused empty address bar lists suggestions, except when the focus came
  // from a right-click (its menu opens instead) or returned from a popup such
  // as that menu.
  if (watched == omnibox_ && event->type() == QEvent::FocusIn && omnibox_->text().trimmed().isEmpty() &&
      !omniboxMenuOpen_ && !(QGuiApplication::mouseButtons() & Qt::RightButton) &&
      static_cast<QFocusEvent *>(event)->reason() != Qt::PopupFocusReason) {
    QTimer::singleShot(0, this, [this] {
      if (omnibox_ && omnibox_->hasFocus() && omnibox_->text().trimmed().isEmpty() && !omniboxMenuOpen_) {
        updateOmniboxSuggestions(QString{});
      }
    });
  }

  if (watched == omnibox_ && event->type() == QEvent::FocusOut) {
    QTimer::singleShot(150, this, [this] {
      if (!omnibox_) return;
      if (suggestionPopup_ && suggestionPopup_->isVisible()) {
        if (!omnibox_->hasFocus() && !suggestionPopup_->hasFocus()) {
          suggestionPopup_->hide();
        }
      }
    });
  }

  if (event->type() == QEvent::KeyPress) {
    auto *keyEvent = static_cast<QKeyEvent *>(event);
    if (keyEvent->key() == Qt::Key_Escape) {
      if (translateBubble_ && translateBubble_->isVisible()) {
        dismissTranslateBubble();
        return true;
      }
      if (suggestionPopup_ && suggestionPopup_->isVisible()) {
        suggestionPopup_->hide();
        return true;
      }
    }
  }

  if (suggestionPopup_ && suggestionPopup_->isVisible()) {
    if (event->type() == QEvent::MouseButtonPress) {
      auto *mouseEvent = static_cast<QMouseEvent *>(event);
      const QPoint globalPos = mouseEvent->globalPosition().toPoint();
      auto *widget = qobject_cast<QWidget *>(watched);

      bool isOmniOrPopup = false;
      if (widget == omnibox_ || widget == suggestionPopup_ || suggestionPopup_->isAncestorOf(widget)) {
        isOmniOrPopup = true;
      } else {
        if (omnibox_) {
          const QRect omniRect(omnibox_->mapToGlobal(QPoint(0, 0)), omnibox_->size());
          if (omniRect.contains(globalPos)) isOmniOrPopup = true;
        }
        if (suggestionPopup_) {
          const QRect popupRect(suggestionPopup_->mapToGlobal(QPoint(0, 0)), suggestionPopup_->size());
          if (popupRect.contains(globalPos)) isOmniOrPopup = true;
        }
      }

      if (!isOmniOrPopup) {
        suggestionPopup_->hide();
      }
    } else if (event->type() == QEvent::WindowDeactivate) {
      suggestionPopup_->hide();
    }
  }

  if (siteControlsBubble_ && siteControlsBubble_->isVisible()) {
    if (event->type() == QEvent::MouseButtonPress) {
      auto *mouseEvent = static_cast<QMouseEvent *>(event);
      const QPoint globalPos = mouseEvent->globalPosition().toPoint();
      auto *widget = qobject_cast<QWidget *>(watched);

      // If the click is on the omnibox leading action (toggle button), let toggleSiteControlsBubble handle it
      if (searchEngineAction_ && omnibox_) {
        const QPoint omniGlobal = omnibox_->mapToGlobal(QPoint(0, 0));
        const QRect leadingActionRect(omniGlobal.x(), omniGlobal.y(), 42, omnibox_->height());
        if (leadingActionRect.contains(globalPos)) {
          return false;
        }
      }

      if (!isInsideSiteControls(widget, globalPos)) {
        dismissSiteControlsBubble();
        // Do not consume the event; allow it to reach the target widget (e.g. tabs, page, toolbar)
        return false;
      }
    } else if (event->type() == QEvent::WindowDeactivate) {
      if (watched == this) {
        dismissSiteControlsBubble();
      }
    }
  }

  if (translateBubble_ && translateBubble_->isVisible()) {
    if (event->type() == QEvent::MouseButtonPress) {
      auto *mouseEvent = static_cast<QMouseEvent *>(event);
      const QPoint globalPos = mouseEvent->globalPosition().toPoint();
      auto *widget = qobject_cast<QWidget *>(watched);

      // Let clicks on the trailing translate icon in the omnibox toggle cleanly.
      if (translateAction_ && translateAction_->isVisible() && omnibox_) {
        const QPoint omniGlobal = omnibox_->mapToGlobal(QPoint(0, 0));
        const QRect trailingActionRect(omniGlobal.x() + omnibox_->width() - 36, omniGlobal.y(), 36, omnibox_->height());
        if (trailingActionRect.contains(globalPos)) {
          return false;
        }
      }

      if (!isInsideTranslateBubble(widget, globalPos)) {
        dismissTranslateBubble();
        return false;
      }
    } else if (event->type() == QEvent::WindowDeactivate) {
      if (watched == this) {
        // Opening one of the bubble's own menus deactivates the window too.
        bool menuOpen = QApplication::activePopupWidget() != nullptr;
        for (QMenu *menu : translateBubble_->findChildren<QMenu *>()) {
          if (menu && menu->isVisible()) { menuOpen = true; break; }
        }
        if (!menuOpen) dismissTranslateBubble();
      }
    }
  }


  if (watched == this && event->type() == QEvent::WindowDeactivate) {
    if (hasOverrideCursor_) {
      QGuiApplication::restoreOverrideCursor();
      hasOverrideCursor_ = false;
    }
    if (resizing_) {
      resizing_ = false;
      resizeEdges_ = {};
      releaseMouse();
    }
  }

  if (!property("daliniraDragCaptureShell").toBool() &&
      !dalinira::desktop_tabs::TabDragController::instance().isActive() &&
      !isMaximized() && !isFullScreen() && !(windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen))) {
    auto *widget = qobject_cast<QWidget *>(watched);
    const bool isQuickLauncherOverlay =
        widget && widget->objectName().startsWith(QLatin1String("webAppQuickLauncher"));
    if (isQuickLauncherOverlay && !resizing_) {
      if (hasOverrideCursor_) {
        QGuiApplication::restoreOverrideCursor();
        hasOverrideCursor_ = false;
      }
    } else if (widget && (widget == this || this->isAncestorOf(widget)) && (!widget->isWindow() || widget == this)) {
      if (event->type() == QEvent::MouseMove) {
        auto *mouseEvent = static_cast<QMouseEvent *>(event);
        const QPoint globalPos = mouseEvent->globalPosition().toPoint();
        if (resizing_) {
          handleManualResize(globalPos);
          return true;
        }
        const QPoint localPos = widget == this
                                    ? mouseEvent->position().toPoint()
                                    : widget->mapTo(this, mouseEvent->position().toPoint());
        if (rect().contains(localPos)) {
          updateCursorShape(localPos);
        } else if (hasOverrideCursor_) {
          QGuiApplication::restoreOverrideCursor();
          hasOverrideCursor_ = false;
        }
      } else if (event->type() == QEvent::MouseButtonPress) {
        auto *mouseEvent = static_cast<QMouseEvent *>(event);
        if (mouseEvent->button() == Qt::LeftButton) {
          const QPoint globalPos = mouseEvent->globalPosition().toPoint();
          const QPoint localPos = widget == this
                                      ? mouseEvent->position().toPoint()
                                      : widget->mapTo(this, mouseEvent->position().toPoint());
          if (rect().contains(localPos)) {
            const Qt::Edges edges = calculateEdges(localPos);
            if (edges != 0) {
              bool started = false;
              if (windowHandle()) {
                started = windowHandle()->startSystemResize(edges);
              }
              if (!started) {
                resizing_ = true;
                resizeEdges_ = edges;
                resizeStartPos_ = globalPos;
                resizeStartGeometry_ = geometry();
                grabMouse();
              }
              return true;
            }
          }
        }
      } else if (event->type() == QEvent::MouseButtonRelease) {
        if (resizing_) {
          resizing_ = false;
          resizeEdges_ = {};
          releaseMouse();
          if (hasOverrideCursor_) {
            QGuiApplication::restoreOverrideCursor();
            hasOverrideCursor_ = false;
          }
          return true;
        }
      } else if (event->type() == QEvent::Leave) {
        if (watched == this && hasOverrideCursor_ && !resizing_) {
          QGuiApplication::restoreOverrideCursor();
          hasOverrideCursor_ = false;
        }
      }
    }
  }

  return QMainWindow::eventFilter(watched, event);
}

// ============================================================================
// INVARIANT (Credential Save Bubble Lifetime & Isolation):
// - Once a valid credential save decision is pending, post-login navigation or
//   redirects MUST NOT dismiss the bubble before explicit user resolution
//   (Save / Not Now / close button).
// - Switching tabs hides and re-shows the bubble appropriately based on the active view.
// - Verified origin remains bound to the candidate throughout decision lifetime.
// - Tab destruction safely cleans pending decision without leaks.
// ============================================================================
void BrowserWindow::updateSiteControlsBubblePosition() {
  if (!siteControlsBubble_ || !omnibox_) return;
  QPoint omniLocal = omnibox_->mapTo(this, QPoint(4, omnibox_->height() + 4));
  if (omniLocal.x() + siteControlsBubble_->width() > width() - 10) {
    omniLocal.setX(std::max(10, width() - 10 - siteControlsBubble_->width()));
  }
  if (omniLocal.x() < 10) omniLocal.setX(10);
  siteControlsBubble_->move(omniLocal);
  if (siteControlsBubble_->isVisible()) keepOverlayAboveNativePage(siteControlsBubble_);
  else siteControlsBubble_->raise();
}

void BrowserWindow::toggleTabSearchPopup() {
  if (tabSearchPopup_ && tabSearchPopup_->isVisible()) {
    tabSearchPopup_->close();
    return;
  }
  if (!tabSearchPopup_) {
    tabSearchPopup_ = new dalinira::desktop_tabs::TabSearchPopup(this);
    refreshShortcutHints();
  }
  tabSearchPopup_->showBelow(tabSearchBtn_);
}

void BrowserWindow::toggleTabGroupLauncher() {
  if (tabGroupLauncherPopup_ && tabGroupLauncherPopup_->isVisible()) {
    tabGroupLauncherPopup_->close();
    return;
  }
  if (!tabGroupLauncherPopup_) {
    tabGroupLauncherPopup_ = new dalinira::desktop_tabs::TabGroupLauncherPopup(this);
    connect(tabGroupLauncherPopup_, &dalinira::desktop_tabs::TabGroupLauncherPopup::createGroupRequested,
            this, &BrowserWindow::createNewTabGroupWithNewTab);
  }
  tabGroupLauncherPopup_->showBelow(appsBtn_);
}

void BrowserWindow::createNewTabGroupWithNewTab() {
  if (!groupModel_) return;

  // 1. Create a brand new normal DaliNira tab at the end of tabs using existing creation path
  const int newIdx = addNewTab(QUrl(QStringLiteral("dalinira://newtab/")), -1);
  if (newIdx < 0 || newIdx >= tabs_.size()) return;

  // 2. Generate a new stable Group UID
  const QColor defaultColor = dalinira::desktop_tabs::tabGroupColorPalette().value(0, QColor("#757b82"));
  const QUuid groupId = groupModel_->createGroup(QString(), defaultColor);

  // 3. Associate NEW Tab UID -> Group UID
  auto &newTab = tabs_[newIdx];
  newTab.groupId = groupId;
  groupModel_->setTabGroup(newTab.id, groupId);

  // 4. Update tab strip rendering
  tabStrip_->update();

  // 5. Open TabGroupPopup anchored below the group chip / new tab header
  // Anchored below the chip / tab, clamped into the visible tab area.
  QPoint targetPos = tabStrip_->groupAnchorGlobalPoint(groupId);
  if (targetPos.isNull()) targetPos = tabStrip_->tabAnchorGlobalPoint(newIdx);

  showTabGroupPopup(groupId, targetPos);
}

void BrowserWindow::createGroupFromExistingTab(uint64_t tabId) {
  if (!groupModel_ || tabId == 0) return;
  const int idx = findIndexByTabId(tabId);
  if (idx < 0 || idx >= tabs_.size()) return;

  auto &tab = tabs_[idx];
  QUuid groupId;
  if (tab.groupId.has_value() && groupModel_->hasGroup(*tab.groupId)) {
    groupId = *tab.groupId;
  } else {
    const QColor defaultColor = dalinira::desktop_tabs::tabGroupColorPalette().value(0, QColor("#757b82"));
    groupId = groupModel_->createGroup(QString(), defaultColor);
    assignTabToGroup(tabId, groupId);  // may unpin and move the tab
  }

  QPoint targetPos = tabStrip_->groupAnchorGlobalPoint(groupId);
  if (targetPos.isNull()) targetPos = tabStrip_->tabAnchorGlobalPoint(findIndexByTabId(tabId));

  showTabGroupPopup(groupId, targetPos);
}

void BrowserWindow::showTabGroupPopup(const QUuid &groupId, const QPoint &globalPos) {
  if (!groupModel_ || groupId.isNull()) return;
  if (!tabGroupPopup_) {
    tabGroupPopup_ = new dalinira::desktop_tabs::TabGroupPopup(groupModel_, this);
    connect(tabGroupPopup_, &dalinira::desktop_tabs::TabGroupPopup::newTabInGroupRequested,
            this, &BrowserWindow::addTabToGroup);
    connect(tabGroupPopup_, &dalinira::desktop_tabs::TabGroupPopup::moveGroupToNewWindowRequested,
            this, &BrowserWindow::moveGroupToNewWindow);
    connect(tabGroupPopup_, &dalinira::desktop_tabs::TabGroupPopup::moveGroupToWorkspaceRequested,
            this, &BrowserWindow::showGroupMoveToWorkspaceMenu);
    connect(tabGroupPopup_, &dalinira::desktop_tabs::TabGroupPopup::closeGroupRequested,
            this, &BrowserWindow::closeTabGroup);
    connect(tabGroupPopup_, &dalinira::desktop_tabs::TabGroupPopup::ungroupRequested,
            this, &BrowserWindow::ungroupTabs);
    connect(tabGroupPopup_, &dalinira::desktop_tabs::TabGroupPopup::deleteGroupRequested,
            this, &BrowserWindow::deleteTabGroup);
  }

  QPoint targetPos = globalPos;
  if (targetPos.isNull()) {
    targetPos = tabStrip_->groupAnchorGlobalPoint(groupId);
    if (targetPos.isNull()) {
      const int idx = tabStrip_->currentIndex();
      targetPos = tabStrip_->tabAnchorGlobalPoint(idx >= 0 ? idx : 0);
    }
  }

  tabGroupPopup_->setWorkspaceMoveAvailable(workspacesActive() && workspaceRegistry()->workspaces().size() > 1);
  tabGroupPopup_->showForGroup(groupId, targetPos);
}

void BrowserWindow::addTabToGroup(const QUuid &groupId) {
  if (!groupModel_ || groupId.isNull()) return;

  int lastGroupIdx = -1;
  for (int i = 0; i < tabs_.size(); ++i) {
    if (tabs_[i].groupId == groupId) {
      lastGroupIdx = i;
    }
  }

  const int insertIdx = (lastGroupIdx >= 0) ? lastGroupIdx + 1 : tabs_.size();
  const int newIdx = addNewTab(QUrl(QStringLiteral("dalinira://newtab/")), insertIdx);
  if (newIdx >= 0 && newIdx < tabs_.size()) {
    tabs_[newIdx].groupId = groupId;
    groupModel_->setTabGroup(tabs_[newIdx].id, groupId);
    tabStrip_->update();
  }
}

void BrowserWindow::assignTabToGroup(uint64_t tabId, const QUuid &groupId) {
  if (!groupModel_ || groupId.isNull() || !groupModel_->hasGroup(groupId)) return;
  int index = findIndexByTabId(tabId);
  if (index < 0) return;
  if (tabs_[index].isPinned) {
    toggleTabPin(index);
    index = findIndexByTabId(tabId);
    if (index < 0) return;
  }
  int last = -1;
  for (int i = 0; i < tabs_.size(); ++i)
    if (i != index && tabs_[i].groupId == groupId) last = i;
  // A folder's tabs share one workspace: joining it means joining its workspace.
  const QUuid folderWorkspace =
      workspacesActive() && tabs_[index].groupId != groupId ? groupWorkspace(groupId) : QUuid();
  tabs_[index].groupId = groupId;
  groupModel_->setTabGroup(tabId, groupId);
  if (last >= 0) {
    // The final index right after the group's last tab, once this tab has
    // left its own place.
    const int target = index > last ? last + 1 : last;
    if (target != index) tabStrip_->moveTab(index, target);
  }
  // Only after the move: moving selects the tab, and a tab of another
  // workspace would switch the window there.
  index = findIndexByTabId(tabId);
  if (index >= 0 && !folderWorkspace.isNull() && tabWorkspace(index) != folderWorkspace)
    tabs_[index].workspaceId = folderWorkspace;
  tabStrip_->update();
  if (!folderWorkspace.isNull()) {
    applyWorkspaceVisibility();
    replaceHiddenCurrentTab();
  } else {
    updateSidePanelTabs();
  }
}

void BrowserWindow::removeTabFromGroup(uint64_t tabId) {
  if (!groupModel_) return;
  const int index = findIndexByTabId(tabId);
  if (index < 0 || !tabs_[index].groupId.has_value()) return;
  const QUuid groupId = *tabs_[index].groupId;
  groupModel_->removeTabFromGroup(tabId);
  tabs_[index].groupId = std::nullopt;
  if (groupModel_->groupTabCount(groupId) == 0) groupModel_->removeGroup(groupId);
  tabStrip_->update();
  updateSidePanelTabs();
}

void BrowserWindow::moveGroupToNewWindow(const QUuid &groupId) {
  if (!groupModel_ || groupId.isNull()) return;
  const auto optGroup = groupModel_->group(groupId);
  if (!optGroup.has_value()) return;

  const QList<uint64_t> memberTabIds = groupModel_->tabsInGroup(groupId);
  if (memberTabIds.isEmpty()) return;

  const dalinira::desktop_tabs::TabGroup groupToMove = *optGroup;

  auto *newWindow = createWindow(services_, this);
  newWindow->groupModel()->addOrUpdateGroup(groupToMove);

  for (uint64_t tid : memberTabIds) {
    const int idx = findIndexByTabId(tid);
    if (idx < 0 || idx >= tabs_.size()) continue;

    BrowserTabInfo info = tabs_.takeAt(idx);
    if (tiles_) tiles_->tabLeft(info.id);
    if (info.content) {
      info.content->disconnect(this);
      pageStack_->removeWidget(info.content);
    }
    tabStrip_->removeTab(idx);
    groupModel_->removeTabFromGroup(info.id);

    info.groupId = groupId;
    newWindow->adoptTab(info, -1);
    newWindow->groupModel()->setTabGroup(info.id, groupId);
  }

  groupModel_->removeGroup(groupId);

  if (tabs_.isEmpty()) {
    if (!isCaptureShell_) {
      close();
    } else {
      hide();
    }
  } else {
    const int current = std::clamp(tabStrip_->currentIndex(), 0, static_cast<int>(tabs_.size()) - 1);
    switchTab(current);
  }

  newWindow->show();
  newWindow->raise();
}

void BrowserWindow::closeTabGroup(const QUuid &groupId) {
  if (!groupModel_ || groupId.isNull()) return;
  const QList<uint64_t> memberTabIds = groupModel_->tabsInGroup(groupId);
  // Only this workspace's tabs: the group stays for its tabs in another one.
  bool keepGroup = false;
  for (uint64_t tid : memberTabIds) {
    const int idx = findIndexByTabId(tid);
    if (idx < 0) continue;
    if (!tabVisibleInWorkspace(idx)) {
      keepGroup = true;
      continue;
    }
    closeTab(idx);
  }
  if (!keepGroup) groupModel_->removeGroup(groupId);
  tabStrip_->update();
}

void BrowserWindow::ungroupTabs(const QUuid &groupId) {
  if (!groupModel_ || groupId.isNull()) return;
  for (auto &tab : tabs_) {
    if (tab.groupId == groupId) {
      tab.groupId = std::nullopt;
    }
  }
  groupModel_->removeGroup(groupId);
  tabStrip_->update();
}

void BrowserWindow::deleteTabGroup(const QUuid &groupId) {
  closeTabGroup(groupId);
}

std::optional<dalinira::desktop_tabs::TabGroup> BrowserWindow::groupForTab(uint64_t tabId) const {
  if (!groupModel_) return std::nullopt;
  const auto optGid = groupModel_->groupIdForTab(tabId);
  if (!optGid.has_value() || optGid->isNull()) return std::nullopt;
  return groupModel_->group(*optGid);
}

void BrowserWindow::onTabHovered(int index, const QPoint &globalPos, const QRect &globalTabRect) {
  Q_UNUSED(globalPos);
  if (index < 0 || index >= tabs_.size()) {
    if (hoverCard_) hoverCard_->hideCard();
    return;
  }
  // A drag, or an open popup menu (the tab's context menu): no card on top.
  if (dalinira::desktop_tabs::TabDragController::instance().isActive() || QApplication::activePopupWidget()) {
    if (hoverCard_) hoverCard_->hideCard();
    return;
  }

  const auto &info = tabs_[index];
  if (!hoverCard_) {
    hoverCard_ = new TabHoverCard(this);
  }

  // One card for both engines: it renders the shared resource model.
  const QUuid tabUuid = info.uuid;
  using dalinira::desktop_tabs::TabHoverPreview;
  const bool isActive = tabStrip_ && tabStrip_->currentIndex() == index;
  const bool showPreview = TabHoverPreview::showFor(isActive, info.isInternal, info.isTor);
  if (!TabHoverPreview::enabled()) tabs_[index].hoverPreview = QImage();  // switched off: free it
  // An image of another address (the tab navigated since) is never shown.
  const bool current = info.hoverPreviewUrl == info.url;
  hoverCardTab_ = tabUuid;
  hoverCard_->setPreviewImage(showPreview && current ? info.hoverPreview : QImage());
  hoverCard_->showForTab(info.title, info.url, tabIconForRecord(info), globalTabRect,
                         [this, tabUuid] {
                           dalinira::TabResourceSnapshot snapshot =
                               services_.tabManager ? services_.tabManager->resourceSnapshot(tabUuid)
                                                    : dalinira::TabResourceSnapshot{};
                           // A restored tab not loaded yet holds no page: it reads as asleep.
                           for (const auto &tab : std::as_const(tabs_)) {
                             if (tab.uuid != tabUuid || !tab.deferredUrl.isValid()) continue;
                             snapshot = dalinira::TabResourceSnapshot{};
                             snapshot.activity = dalinira::TabActivity::Sleeping;
                             snapshot.memory = dalinira::TabMemoryAttribution::Released;
                             snapshot.tabMemoryBytes = 0;
                             break;
                           }
                           return snapshot;
                         },
                         info.isInternal);
  // A fresh picture of an awake background page (a playing video moves on,
  // a page navigates by itself); the card swaps it in when it arrives.
  if (showPreview && (!current || tabs_[index].hoverPreviewTaken.isValid() == false ||
                      tabs_[index].hoverPreviewTaken.elapsed() > TabHoverPreview::kRefreshAfterMs))
    captureTabHoverPreview(index);
}

void BrowserWindow::captureTabHoverPreview(int index) {
  using dalinira::desktop_tabs::TabHoverPreview;
  if (index < 0 || index >= tabs_.size()) return;
  auto &info = tabs_[index];
  if (info.deferredUrl.isValid()) return;  // nothing loaded to picture
  if (!TabHoverPreview::enabled() || !TabHoverPreview::capturable(info.isInternal, info.isTor) || !info.engineView) {
    if (!TabHoverPreview::enabled()) {
      info.hoverPreview = QImage();
      info.hoverPreviewUrl = QUrl();
    }
    return;
  }
  // A sleeping page draws nothing (or would have to be woken): keep the
  // image it had when it fell asleep.
  auto *perf = services_.tabManager ? services_.tabManager->performanceManager() : nullptr;
  if (perf && (perf->isTabFrozen(info.uuid) || perf->isTabDiscarded(info.uuid))) return;
  const QUuid uuid = info.uuid;
  const QUrl url = info.url;
  info.hoverPreviewTaken.start();  // also spaces out requests while one is on its way
  // The card's image width in device pixels: sharp, and no larger.
  info.engineView->requestThumbnail(qRound(TabHoverPreview::kCardImageWidth * qMax<qreal>(1.0, devicePixelRatioF())),
                                    [self = QPointer<BrowserWindow>(this), uuid, url](const QImage &image) {
    if (!self || image.isNull() || !dalinira::desktop_tabs::TabHoverPreview::enabled()) return;
    for (int i = 0; i < self->tabs_.size(); ++i) {
      if (self->tabs_[i].uuid != uuid) continue;
      auto &tab = self->tabs_[i];
      tab.hoverPreview = image;
      tab.hoverPreviewUrl = url;
      const bool active = self->tabStrip_ && self->tabStrip_->currentIndex() == i;
      if (self->hoverCard_ && self->hoverCard_->isVisible() && self->hoverCardTab_ == uuid && !active &&
          tab.url == url)
        self->hoverCard_->setPreviewImage(image);
      return;
    }
  });
}

void BrowserWindow::onTabHoverLeave() {
  if (hoverCard_) {
    hoverCard_->hideCard();
  }
}

void BrowserWindow::onThrobberTick() {
  if (!tabStrip_) return;
  auto &throbber = TabThrobber::instance();
  const int activeIndex = tabStrip_->currentIndex();
  const qreal dpr = devicePixelRatioF();
  const QPalette pal = palette();

  for (int i = 0; i < tabs_.size(); ++i) {
    const QObject *viewObj = tabs_[i].engineView.data();
    if (!viewObj) continue;

    if (throbber.isThrobberVisible(viewObj)) {
      const bool isActive = (i == activeIndex);
      // As Chrome: a known page's favicon stays in the middle, the ring spins
      // around it. This load's own favicon first; else the tab's icon only if
      // it is that site's real favicon (a same-site reload), never the
      // previous site's icon.
      QIcon centerIcon = throbber.cachedFavicon(viewObj);
      if (centerIcon.isNull() && tabs_[i].pageIconReported &&
          tabs_[i].faviconHost == tabs_[i].url.host().toLower())
        centerIcon = tabs_[i].icon;
      const QIcon throbberIcon =
          TabThrobber::renderThrobberIcon(throbber.frameStep(), pal, isActive, dpr, 16, centerIcon);
      tabStrip_->setTabIcon(i, throbberIcon);
      if (sidePanel_) sidePanel_->setTabIcon(i, throbberIcon);
      if (iconStrip_) iconStrip_->setTabIcon(i, throbberIcon);
    } else {
      tabStrip_->setTabIcon(i, tabs_[i].icon);
      if (sidePanel_) sidePanel_->setTabIcon(i, tabs_[i].icon);
      if (iconStrip_) iconStrip_->setTabIcon(i, tabs_[i].icon);
    }
  }
}

QJsonArray BrowserWindow::searchRows(const QString &query, const QStringList &remote) const {
  QJsonArray rows;
  if (query.size() > 256) return rows;
  const QString cleanQuery = query.trimmed();
  QSet<QString> seen;
  auto append = [&](const QString &text, const QUrl &url, const QString &type) {
    if (rows.size() >= 12 || !url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty() ||
        (url.scheme() != QLatin1String("https") && url.scheme() != QLatin1String("http"))) return;
    const QString key = url.toString(QUrl::FullyEncoded);
    if (seen.contains(key)) {
      // Preserve the history identity when it duplicates the typed action.
      for (int i = 0; i < rows.size(); ++i) {
        auto existing = rows[i].toObject();
        const bool savedSearch = type == QLatin1String("search-history") && existing.value("type") == QLatin1String("search");
        const bool visitedSite = (type == QLatin1String("history") || type == QLatin1String("frequent")) &&
                                 existing.value("type") == QLatin1String("site");
        if (existing.value("url") == key && (savedSearch || visitedSite)) {
          existing.insert("type", type);
          existing.insert("removable", true);
          rows[i] = existing;
          break;
        }
      }
      return;
    }
    seen.insert(key);
    QJsonObject row{{"text",text.left(256)},{"url",key},{"type",type},
                    {"removable", usesPersistentProfile() && (type == QLatin1String("history") ||
                        type == QLatin1String("frequent") || type == QLatin1String("search-history"))}};
    if (type != QLatin1String("remote") && type != QLatin1String("search") &&
        type != QLatin1String("search-history"))
      row.insert(QStringLiteral("icon"), newTabFaviconUrl(services_.profileService, url));
    rows.append(row);
  };
  const auto search = [&](const QString &text, const QString &type) {
    const QUrl url = services_.profileService
        ? services_.profileService->searchUrlForEngine(currentSearchEngine(), text)
        : dalinira::core::AddressInputResolver::searchUrlForEngine(currentSearchEngine(), text);
    append(text, url, type);
  };
  if (!cleanQuery.isEmpty()) {
    const auto resolution = dalinira::core::AddressInputResolver::resolve(
        cleanQuery, currentSearchEngine(), QLocale::system(), candidateProvider_.get());
    if (resolution.classification != dalinira::core::AddressInputClassification::Search &&
        resolution.url.isValid() && (resolution.url.scheme() == QLatin1String("https") || resolution.url.scheme() == QLatin1String("http"))) {
      append(cleanQuery, resolution.url, QStringLiteral("site"));
    }
  }
  if (!cleanQuery.isEmpty()) search(cleanQuery, QStringLiteral("search"));
  // Local data is available only to its owning regular profile.
  if (usesPersistentProfile()) {
    for (const QString &savedQuery : services_.profileService->recentSearches(cleanQuery, 8)) {
      search(savedQuery, QStringLiteral("search-history"));
    }
    for (const auto &tab : tabs_) {
      if (!cleanQuery.isEmpty() && (tab.title.contains(cleanQuery, Qt::CaseInsensitive) || tab.url.host().contains(cleanQuery, Qt::CaseInsensitive)))
        append(tab.title.isEmpty() ? tab.url.host() : tab.title, tab.url, QStringLiteral("tab"));
      if (rows.size() >= 3) break;
    }
    for (const auto &url : services_.profileService->bookmarks()) {
      if (!cleanQuery.isEmpty() && url.host().contains(cleanQuery, Qt::CaseInsensitive)) append(url.host(), url, QStringLiteral("bookmark"));
      if (rows.size() >= 4) break;
    }
    for (const auto &site : services_.profileService->frequentSites(30)) {
      if (!cleanQuery.isEmpty() && (site.title.contains(cleanQuery, Qt::CaseInsensitive) || site.url.host().contains(cleanQuery, Qt::CaseInsensitive)))
        append(site.title.isEmpty() ? site.url.host() : site.title, site.url, QStringLiteral("frequent"));
      if (rows.size() >= 5) break;
    }
    for (const auto &entry : services_.profileService->recentHistory()) {
      if (!cleanQuery.isEmpty() && (entry.title.contains(cleanQuery, Qt::CaseInsensitive) || entry.url.host().contains(cleanQuery, Qt::CaseInsensitive)))
        append(entry.title.isEmpty() ? entry.url.host() : entry.title, entry.url, QStringLiteral("history"));
      if (rows.size() >= 6) break;
    }
  }
  if (!cleanQuery.isEmpty()) for (const auto &text : remote) search(text, QStringLiteral("remote"));
  return rows;
}

void BrowserWindow::applyTabFavicon(int idx, const QObject *throbberKey, const QIcon &pageIcon, bool engineReported) {
  if (idx < 0 || idx >= tabs_.size()) return;
  BrowserTabInfo &tab = tabs_[idx];
  const QString scheme = tab.url.scheme().toLower();
  const bool internalPage = tab.isInternal || tab.url.isEmpty() || isNewTabUrl(tab.url) ||
                            scheme == QLatin1String("dalinira") || scheme == QLatin1String("about");
  const QString host = tab.url.host().toLower();
  // `pageIconReported` says that `tab.icon` is the current page's own favicon.
  // Every branch below that sets another icon (or the engine's "no favicon"
  // answer) clears it; the branch that keeps the tab's icon unchanged keeps it.
  const bool keepsPageIcon = !internalPage && scheme != QLatin1String("moz-extension") && pageIcon.isNull() &&
                             scheme != QLatin1String("file") && tab.internalId != QLatin1String("local-media-player") &&
                             !engineReported && !tab.icon.isNull() && tab.faviconHost == host;
  if (!keepsPageIcon) tab.pageIconReported = false;
  if (tab.internalId == QLatin1String("local-media-player")) {
    if (tab.icon.isNull()) {
      const LocalMediaPlayerKind kind = LocalMediaRouting::classify(tab.url.toLocalFile(), QString{});
      tab.icon = BrowserIcons::icon(kind == LocalMediaPlayerKind::Audio ? BrowserIcon::Music : BrowserIcon::Video);
    }
    tab.faviconHost.clear();
  } else if (internalPage) {
    if (tab.internalId == QLatin1String("lang-password")) tab.icon = BrowserIcons::icon(BrowserIcon::LangPassword);
    else if (!tab.isInternal) tab.icon = isIncognito() ? BrowserIcons::incognitoIcon() : BrowserIcons::appIcon();
    tab.faviconHost.clear();
  } else if (scheme == QLatin1String("moz-extension")) {
    // An extension's pages (a dashboard, a logger) show that extension's
    // icon, never DaliNira's: its first toolbar action icon, else its own
    // icon from the registry. The host reports favicons for web documents only.
    auto *gecko = qobject_cast<dalinira::engine::GeckoBackend *>(
        dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
    const auto *extension = gecko && gecko->session() ? gecko->session()->extensionRegistry()->findByUrl(tab.url) : nullptr;
    QIcon extensionIcon = extension ? extensionTabIcons_.value(extension->id) : QIcon();
    if (extensionIcon.isNull() && extension && !extension->icon.isEmpty()) {
      QImage image;
      if (image.loadFromData(extension->icon, "PNG") && image.width() <= 128 && image.height() <= 128)
        extensionIcon = QIcon(QPixmap::fromImage(image));
    }
    if (!extensionIcon.isNull()) tab.icon = extensionIcon;
    else if (tab.icon.isNull()) tab.icon = platformIconForBookmark(tab.url);
    tab.faviconHost.clear();
  } else if (!pageIcon.isNull()) {
    tab.icon = pageIcon;
    tab.faviconHost = host;
    tab.pageIconReported = true;
    cacheNewTabFavicon(services_.profileService, tab.url, pageIcon);
    TabThrobber::instance().cacheFavicon(throbberKey, pageIcon);
    updateBookmarkIconsForUrl(tab.url, pageIcon);
    if (langPasswordPopup_ && langPasswordPopup_->isVisible()) {
      const QString origin = CredentialVaultManager::canonicalHttpsOrigin(tab.url);
      if (!origin.isEmpty()) langPasswordPopup_->updateSiteIcon(origin, pageIcon);
    }
  } else if (scheme == QLatin1String("file")) {
    const LocalMediaPlayerKind kind = LocalMediaRouting::classify(tab.url.toLocalFile(), QString{});
    if (kind == LocalMediaPlayerKind::Audio) {
      tab.icon = BrowserIcons::icon(BrowserIcon::Music);
    } else if (kind == LocalMediaPlayerKind::Video) {
      tab.icon = BrowserIcons::icon(BrowserIcon::Video);
    } else {
      tab.icon = platformIconForBookmark(tab.url, services_.profileService);
    }
    tab.faviconHost.clear();
  } else if (engineReported || tab.icon.isNull() || tab.faviconHost != host) {
    if (engineReported) TabThrobber::instance().cacheFavicon(throbberKey, QIcon());
    // Keep a real favicon across reloads of the same site; never show the
    // previous site's favicon or the DaliNira icon for a web page. When the
    // engine reports that this page has no favicon, show the generic site
    // icon rather than another page's icon cached for the same origin.
    tab.icon = engineReported ? platformIconForBookmark(tab.url) : bookmarkFavicon(tab.url);
    // Remember the engine's "no favicon" answer so the load-finished refresh
    // for the same host keeps the generic icon instead of the cached one.
    tab.faviconHost = engineReported ? host : QString();
  }
  if (tabStrip_ && !TabThrobber::instance().isLoading(throbberKey)) tabStrip_->setTabIcon(idx, tab.icon);
  if (services_.tabManager && !tab.uuid.isNull()) services_.tabManager->updateIcon(tab.uuid, tab.icon);
  updateSidePanelTabs();
}

void BrowserWindow::activateSuggestion(const QUrl &url, const QString &text, const QString &type) {
  if (suggestionActivated_ || !url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty() ||
      (url.scheme() != QLatin1String("https") && url.scheme() != QLatin1String("http"))) return;
  suggestionActivated_ = true;
  QTimer::singleShot(0, this, [this] { suggestionActivated_ = false; });
  suggestionCompleter_->popup()->hide();
  if (type == QLatin1String("search") || type == QLatin1String("remote") ||
      type == QLatin1String("search-history")) {
    activateSearchSuggestion(text);
    return;
  }
  // Site/tab/bookmark/history rows already carry their destination URL.
  navigateCurrentTab(url, type == QLatin1String("site"));
}

void BrowserWindow::updateOmniboxSuggestions(const QString &query) {
  if ((torService() && !torService()->guardQtService(isActiveTabTor(), dalinira::tor::TorQtService::SearchSuggestions)) ||
      !services_.profileService || !services_.profileService->searchSuggestions() ||
      !services_.profileService->searchSuggestions()->isEnabled()) {
    if (suggestionModel_) suggestionModel_->clear();
    if (suggestionCompleter_ && suggestionCompleter_->popup()) suggestionCompleter_->popup()->hide();
    return;
  }
  const QPointer<BrowserWindow> guard(this);
  const QString engine = currentSearchEngine();
  auto render = [guard, query, engine](const QStringList &remote) {
    if (!guard || !guard->omnibox_->hasFocus() || guard->omnibox_->text() != query || guard->currentSearchEngine() != engine) return;
    guard->suggestionModel_->clear();
    for (const auto &value : guard->searchRows(query, remote)) {
      const auto row = value.toObject();
      const QString type = row.value("type").toString();
      const bool history = SuggestionRemoveDelegate::usesHistoryIcon(type);
      const QIcon icon = history ? BrowserIcons::icon(BrowserIcon::History)
          : (type == QLatin1String("search") || type == QLatin1String("remote"))
              ? guard->searchEngineIconFor(engine)
              : BrowserIcons::icon(type == QLatin1String("bookmark") ? BrowserIcon::Bookmark : BrowserIcon::Window);
      auto *item = new QStandardItem(icon, row.value("text").toString());
      item->setData(QUrl(row.value("url").toString()), Qt::UserRole + 1);
      item->setData(row.value("type").toString(), Qt::UserRole + 2);
      item->setData(row.value("removable").toBool(), SuggestionRemoveDelegate::RemovableRole);
      guard->suggestionModel_->appendRow(item);
      if (!history && type != QLatin1String("remote") && type != QLatin1String("search")) {
        const QString key = row.value("url").toString();
        if (const auto *cached = guard->suggestionIconCache_.object(key)) {
          if (!cached->isNull()) item->setIcon(*cached);
        } else if (guard->services_.profileService) {
          // DaliNira's own favicon cache (New Tab, bookmarks, visited tabs).
          const QIcon icon = cachedNewTabFavicon(guard->services_.profileService, QUrl(key));
          guard->suggestionIconCache_.insert(key, new QIcon(icon));
          if (!icon.isNull()) item->setIcon(icon);
        }
      }
    }
    if (guard->suggestionModel_->rowCount())
      guard->suggestionCompleter_->complete(QRect(0, 0, guard->omnibox_->width(), guard->omnibox_->height()));
    else guard->suggestionCompleter_->popup()->hide();
  };
  render({});
  if (services_.profileService) services_.profileService->searchSuggestions()->request(
      this, query, engine, !usesPersistentProfile(), render);
}

void BrowserWindow::requestEngineNewTabSuggestions(dalinira::engine::EngineView *view,
                                                   const QString &query, int requestId) {
  if (!view || !services_.profileService || currentEngineView() != view || !isNewTabUrl(view->url())) return;
  const QPointer<dalinira::engine::EngineView> target(view);
  const QPointer<BrowserWindow> guard(this);
  NewTabSuggestionTarget suggestionTarget;
  suggestionTarget.owner = view;
  suggestionTarget.privateMode = isIncognito() || services_.profileService->isPrivate();
  suggestionTarget.isCurrent = [guard, target] {
    return guard && target && guard->currentEngineView() == target && isNewTabUrl(target->url());
  };
  suggestionTarget.runScript = [target](const QString &script) {
    if (target) target->runJavaScript(script);
  };
  deliverNewTabSuggestions(suggestionTarget, query, requestId);
}

void BrowserWindow::requestEngineNewTabSuggestions(dalinira::engine::EngineView *view, const QString &query,
                                                   int requestId, NewTabSuggestionDelivery deliver) {
  if (!view || !deliver || !services_.profileService || currentEngineView() != view || !isNewTabUrl(view->url())) return;
  const QPointer<dalinira::engine::EngineView> target(view);
  const QPointer<BrowserWindow> guard(this);
  NewTabSuggestionTarget suggestionTarget;
  suggestionTarget.owner = view;
  suggestionTarget.privateMode = isIncognito() || services_.profileService->isPrivate();
  suggestionTarget.isCurrent = [guard, target] {
    return guard && target && guard->currentEngineView() == target && isNewTabUrl(target->url());
  };
  suggestionTarget.deliver = std::move(deliver);
  deliverNewTabSuggestions(suggestionTarget, query, requestId);
}

void BrowserWindow::deliverNewTabSuggestions(const NewTabSuggestionTarget &target,
                                             const QString &query, int requestId) {
  if ((torService() && !torService()->guardQtService(isActiveTabTor(), dalinira::tor::TorQtService::SearchSuggestions)) ||
      !target.owner || !services_.profileService || !services_.profileService->searchSuggestions() ||
      !services_.profileService->searchSuggestions()->isEnabled() ||
      query.trimmed().isEmpty()) return;
  const QPointer<QObject> owner(target.owner);
  const QPointer<BrowserWindow> guard(this);
  const QString engine = currentSearchEngine();
  owner->setProperty("dalinira-suggest-id", requestId);
  auto render = [guard,owner,target,engine,query,requestId](const QStringList &remote) {
    if (!guard || !owner || !target.isCurrent() || owner->property("dalinira-suggest-id").toInt()!=requestId ||
        guard->currentSearchEngine()!=engine) return;
    const QJsonArray rows = guard->searchRows(query, remote);
    bool hasSuggestions = false;
    for (const auto &val : rows) {
      const auto obj = val.toObject();
      const QString type = obj.value(QStringLiteral("type")).toString();
      if (type != QLatin1String("search") || obj.value(QStringLiteral("text")).toString().trimmed() != query.trimmed()) {
        hasSuggestions = true;
        break;
      }
    }
    if (target.deliver) {
      target.deliver(requestId, query, hasSuggestions ? rows : QJsonArray{});
      return;
    }
    const QString json = QString::fromUtf8(QJsonDocument(QJsonArray{requestId,query,hasSuggestions ? rows : QJsonArray{}}).toJson(QJsonDocument::Compact));
    target.runScript(QStringLiteral("if(window.daliniraShowSuggestions)window.daliniraShowSuggestions(...%1);").arg(json));
  };
  const QJsonArray localRows = searchRows(query, {});
  bool hasLocal = false;
  for (const auto &val : localRows) {
    if (val.toObject().value(QStringLiteral("type")).toString() != QLatin1String("search")) {
      hasLocal = true;
      break;
    }
  }
  if (hasLocal) {
    render({});
  }
  services_.profileService->searchSuggestions()->request(owner, query, engine, target.privateMode, render);
}

void BrowserWindow::handleEngineSuggestCommand(dalinira::engine::EngineView *sourceView, const QUrl &url) {
  auto *service = services_.profileService;
  if (!service) return;
  const auto command = NewTabSuggestCommand::parse(url);
  const bool privateWindow = isIncognito() || service->isPrivate();
  using Op = NewTabSuggestCommand::Op;
  if (command.op == Op::Consent && !privateWindow) {
    service->setSearchSuggestionsEnabled(command.enabled);
  } else if (command.op == Op::Query) {
    requestEngineNewTabSuggestions(sourceView, command.text, command.id);
  } else if (command.op == Op::Activate) {
    const QPointer<BrowserWindow> guard(this);
    const QPointer<dalinira::engine::EngineView> view(sourceView);
    const QString text = command.text;
    QMetaObject::invokeMethod(this, [guard, view, text] {
      if (guard && view && guard->currentEngineView() == view && isNewTabUrl(view->url()))
        guard->activateSearchSuggestion(text);
    }, Qt::QueuedConnection);
  } else if ((command.op == Op::DeleteHistory || command.op == Op::DeleteSuggestion) && !privateWindow) {
    if (service->removeSuggestion(command.op == Op::DeleteHistory ? QStringLiteral("search-history") : command.type,
                                  command.text, command.url))
      requestEngineNewTabSuggestions(sourceView, command.input, command.id);
  }
}

void BrowserWindow::keepOverlayAboveNativePage(QWidget *overlay) {
  if (!overlay) return;
  const bool nativePage = (pageStack_ && pageStack_->internalWinId()) ||
                          currentWorkspaceEngine_ == dalinira::engine::EngineType::Gecko;
  if (nativePage) {
    overlay->setProperty("daliniraNativeOverlay", true);
    if (!overlay->internalWinId()) overlay->winId();
  }
  overlay->raise();
}

void BrowserWindow::updatePermissionBubblePosition() {
  QWidget *prompt = activePermissionPrompt();
  if (!prompt || !prompt->isVisible() || !omnibox_) return;
  revealTopBar();  // the site that asks is always in view
  QPoint omniLocal = omnibox_->mapTo(this, QPoint(12, omnibox_->height() + 4));
  if (navigationInSidePanel())
    omniLocal.setX(std::clamp(omniLocal.x(), 10, std::max(10, width() - prompt->width() - 10)));
  prompt->move(omniLocal);
  prompt->raise();
}

namespace {
bool isMediaPermission(SitePermission::PermissionType type) {
  using Type = SitePermission::PermissionType;
  return type == Type::MediaAudioCapture || type == Type::MediaVideoCapture || type == Type::MediaAudioVideoCapture;
}
}  // namespace

// The prompt the active Gecko request uses: the media prompt for a camera or
// microphone request (Camera C2), the permission prompt otherwise.
QWidget *BrowserWindow::activePermissionPrompt() const {
  if (activeGeckoPermission_ && !activeGeckoPermission_->drmActivationPrompt &&
      isMediaPermission(activeGeckoPermission_->type))
    return mediaPermissionBubble_;
  return permissionBubble_;
}

void BrowserWindow::hidePermissionPrompts() {
  disconnect(geckoPermissionChoice_);
  disconnect(mediaPermissionDecided_);
  disconnect(mediaPermissionDismissed_);
  if (permissionBubble_) permissionBubble_->hide();
  if (mediaPermissionBubble_) {
    mediaPermissionBubble_->stopDevices();  // the camera and microphone are let go first
    mediaPermissionBubble_->hide();
  }
}

void BrowserWindow::setMediaPromptSourcesForTesting(CameraFrameSource *frames, MicrophoneLevelSource *levels) {
  mediaPromptFrames_ = frames;
  mediaPromptLevels_ = levels;
  if (mediaPermissionBubble_) mediaPermissionBubble_->setSources(frames, levels);
}

QString BrowserWindow::rememberedMediaDevice(const QString &kind, const QStringList &offered) const {
  if (!services_.profileService) return {};
  const QString name = services_.profileService->lastMediaDevice(kind);
  return offered.contains(name) ? name : QString();
}

MediaPromptRequest BrowserWindow::mediaPromptRequestFor(const GeckoPermissionRequest &request) const {
  MediaPromptRequest media;
  media.origin = request.origin;
  media.camera = request.type != SitePermission::PermissionType::MediaAudioCapture;
  media.microphone = request.type != SitePermission::PermissionType::MediaVideoCapture;
  media.cameras = request.cameras;
  media.microphones = request.microphones;
  media.preferredCamera = rememberedMediaDevice(QStringLiteral("camera"), media.cameras);
  media.preferredMicrophone = rememberedMediaDevice(QStringLiteral("microphone"), media.microphones);
  // A private window keeps nothing: "until I close the site" only.
  media.allowPersistent = !(request.view && request.view->isPrivateBrowsing());
  return media;
}

bool BrowserWindow::hasTabSessionPermission(uint64_t tabId, const QString &canonicalOrigin, const QString &permissionKey) const {
  return tabSessionGrants_.contains(TabSessionPermissionKey{tabId, canonicalOrigin, permissionKey});
}

// A visit grant ("allow this visit") lives in tabSessionGrants_ only: the
// Gecko host asks DaliNira for every request (handleGeckoPermissionRequest),
// so removing a grant is all that revokes it.
void BrowserWindow::clearTabSessionPermissions(uint64_t tabId) {
  for (auto it = tabSessionGrants_.begin(); it != tabSessionGrants_.end();) {
    if (it->tabId == tabId) it = tabSessionGrants_.erase(it);
    else ++it;
  }
}

void BrowserWindow::clearTabSessionPermissionsForOrigin(uint64_t tabId, const QString &canonicalOrigin) {
  // The tab left `canonicalOrigin`: its grants for other origins end.
  for (auto it = tabSessionGrants_.begin(); it != tabSessionGrants_.end();) {
    if (it->tabId == tabId && it->canonicalOrigin != canonicalOrigin) it = tabSessionGrants_.erase(it);
    else ++it;
  }
}

void BrowserWindow::grantTabSessionPermission(uint64_t tabId, const QString &canonicalOrigin, const QString &permissionKey) {
  tabSessionGrants_.insert(TabSessionPermissionKey{tabId, canonicalOrigin, permissionKey});
}

void BrowserWindow::clearAllTabSessionPermissionsForOrigin(const QString &canonicalOrigin) {
  for (auto it = tabSessionGrants_.begin(); it != tabSessionGrants_.end();) {
    if (it->canonicalOrigin == canonicalOrigin) {
      it = tabSessionGrants_.erase(it);
    } else {
      ++it;
    }
  }
  if (services_.profileService) {
    emit services_.profileService->permissionsPolicyChanged();
  }
}
void BrowserWindow::setTabActiveMediaForTesting(int tabIndex, bool camera, bool mic) {
  setTabActiveMedia(tabIndex, camera, mic);
}
// The tab's camera/microphone indicator (address bar icon, site controls).
void BrowserWindow::setTabActiveMedia(int tabIndex, bool camera, bool mic) {
  if (tabIndex >= 0 && tabIndex < tabs_.size()) {
    tabs_[tabIndex].activeCamera = camera;
    tabs_[tabIndex].activeMicrophone = mic;
    if (tabStrip_) tabStrip_->setTabRecording(tabIndex, mic || camera);
    updateOmniboxLeadingIcon();
    if (siteControlsBubble_ && siteControlsBubble_->isVisible()) {
      const auto &t = tabs_[tabIndex];
      const QString cOrig = BrowserProfileService::canonicalOrigin(t.url);
      const uint64_t tId = t.id;
      siteControlsBubble_->updateForTab(
          t.id, t.url, t.url.scheme() == QLatin1String("https"),
          t.activeCamera, t.activeMicrophone,
          [this, tId, cOrig](const QString &permKey) {
            return hasTabSessionPermission(tId, cOrig, permKey);
          });
    }
  }
}

namespace {
// Camera C1: the profile and session keys one Gecko permission answer
// stands for. A camera+microphone answer is kept as both the camera and the
// microphone key (never "cameraMicrophone"), so the site controls' Kamera
// and Mikrofon rows show it and a later single request reuses it.
QStringList permissionKeysFor(SitePermission::PermissionType type) {
  if (type == SitePermission::PermissionType::MediaAudioVideoCapture)
    return {QStringLiteral("camera"), QStringLiteral("microphone")};
  const QString key = BrowserProfileService::permissionKeyFromType(type);
  return key.isEmpty() ? QStringList{} : QStringList{key};
}
}  // namespace

void BrowserWindow::handleGeckoPermissionRequest(uint64_t tabId, dalinira::engine::GeckoEngineView *view,
                                                 const QString &permissionId, const QString &kind, const QUrl &origin,
                                                 const QStringList &cameras, const QStringList &microphones) {
  using Type = SitePermission::PermissionType;
  const Type type = kind == QLatin1String("geolocation") ? Type::Geolocation
                    : kind == QLatin1String("notifications") ? Type::Notifications
                    : kind == QLatin1String("protected-content") ? Type::ProtectedContent
                    : kind == QLatin1String("microphone") ? Type::MediaAudioCapture
                    : kind == QLatin1String("camera") ? Type::MediaVideoCapture
                    : kind == QLatin1String("camera-microphone") ? Type::MediaAudioVideoCapture
                    : Type::Unsupported;
  const int index = findIndexByTabId(tabId);
  if (!view) return;
  if (type == Type::Unsupported || index < 0 || tabs_[index].engineView != view ||
      tabs_[index].isTor || !BrowserProfileService::isPermissibleWebOrigin(origin)) {
    view->answerPermission(permissionId, false);
    return;
  }
  const QString canon = BrowserProfileService::canonicalOrigin(origin);
  const QStringList keys = permissionKeysFor(type);
  // Camera C2: an answer without a prompt uses the devices the user last
  // allowed with, when this request offers them.
  const QString camera = rememberedMediaDevice(QStringLiteral("camera"), cameras);
  const QString microphone = rememberedMediaDevice(QStringLiteral("microphone"), microphones);
  // This tab's session grant (every key of a combined request), then the
  // profile's rules.
  if (!keys.isEmpty() && std::all_of(keys.cbegin(), keys.cend(), [&](const QString &key) {
        return hasTabSessionPermission(tabId, canon, key);
      })) {
    view->answerPermission(permissionId, true, false, camera, microphone);
    return;
  }
  if (services_.profileService) {
    const auto policy = services_.profileService->evaluatePermissionPolicy(origin, type);
    if (policy != BrowserProfileService::OriginPolicyResult::Prompt) {
      const bool allow = policy == BrowserProfileService::OriginPolicyResult::Allow;
      view->answerPermission(permissionId, allow, true, allow ? camera : QString(), allow ? microphone : QString());
      return;
    }
  }
  GeckoPermissionRequest request{tabId, view, permissionId, type, origin, canon, false};
  request.cameras = cameras;
  request.microphones = microphones;
  geckoPermissionQueue_.append(request);
  updateGeckoPermissionPrompt();
}

void BrowserWindow::handleGeckoDrmEvent(uint64_t tabId, dalinira::engine::GeckoEngineView *view,
                                        const QUrl &origin, const QString &keySystem, const QString &status) {
  const int index = findIndexByTabId(tabId);
  if (!view || index < 0 || tabs_[index].engineView != view || tabs_[index].isTor) {
    return;
  }
  if (!BrowserProfileService::isPermissibleWebOrigin(origin)) {
    return;
  }
  const QString canon = BrowserProfileService::canonicalOrigin(origin);
  const QString key = BrowserProfileService::permissionKeyFromType(SitePermission::PermissionType::ProtectedContent);
  if (status == QLatin1String("api-disabled") || status == QLatin1String("cdm-disabled")) {
    if (services_.profileService) {
      const auto policy =
          services_.profileService->evaluatePermissionPolicy(origin, SitePermission::PermissionType::ProtectedContent);
      if (policy == BrowserProfileService::OriginPolicyResult::Deny) {
        return;  // Respect previously blocked sites without re-prompting.
      }
    }
    const auto duplicate = [&](const GeckoPermissionRequest &r) {
      return r.tabId == tabId && r.canonicalOrigin == canon &&
             r.type == SitePermission::PermissionType::ProtectedContent;
    };
    if ((activeGeckoPermission_ && duplicate(*activeGeckoPermission_)) ||
        std::any_of(geckoPermissionQueue_.begin(), geckoPermissionQueue_.end(), duplicate)) {
      return;
    }
    geckoPermissionQueue_.append({tabId, view, QString(), SitePermission::PermissionType::ProtectedContent,
                                  origin, canon, true});
    updateGeckoPermissionPrompt();
    return;
  }
  if (status == QLatin1String("cdm-not-installed")) {
    const bool siteAllowed = hasTabSessionPermission(tabId, canon, key) ||
        (services_.profileService &&
         services_.profileService->evaluatePermissionPolicy(origin, SitePermission::PermissionType::ProtectedContent) ==
             BrowserProfileService::OriginPolicyResult::Allow);
    if (siteAllowed && services_.profileService && services_.profileService->isProtectedContentEnabled()) {
      auto *gecko = qobject_cast<dalinira::engine::GeckoBackend *>(
          dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
      if (gecko && gecko->supportsDrm() &&
          gecko->lastDrmStatus().value(QStringLiteral("state")).toString() != QLatin1String("installing")) {
        const QPointer<dalinira::engine::GeckoEngineView> viewGuard(view);
        gecko->installWidevine([viewGuard](bool ok, const QJsonObject &, const QString &) {
          if (ok && viewGuard) viewGuard->reload();
        });
      }
    }
    return;
  }
  if (status == QLatin1String("gmp-crashed") || status == QLatin1String("cdm-not-supported")) {
    qWarning().noquote() << "DaliNira DRM event:" << status << "for" << keySystem << "on" << canon;
  }
}

void BrowserWindow::cancelGeckoPermissionRequest(const QString &permissionId) {
  if (activeGeckoPermission_ && activeGeckoPermission_->permissionId == permissionId) {
    activeGeckoPermission_.reset();
    hidePermissionPrompts();
  }
  geckoPermissionQueue_.removeIf([&](const GeckoPermissionRequest &r) { return r.permissionId == permissionId; });
  updateGeckoPermissionPrompt();
}

void BrowserWindow::updateGeckoPermissionPrompt() {
  // Every queue change comes through here: keep the sleep protection current.
  const auto protectPending = qScopeGuard([this] {
    updatePermissionProtection();
    updatePermissionChip();
  });
  const int current = tabStrip_ ? tabStrip_->currentIndex() : -1;
  const uint64_t currentTabId = current >= 0 && current < tabs_.size() ? tabs_[current].id : 0;
  if (activeGeckoPermission_) {
    QWidget *prompt = activePermissionPrompt();
    if (!prompt) return;
    if (activeGeckoPermission_->tabId == currentTabId) {
      // Shown again for its tab: a media prompt starts afresh (its devices
      // were let go when it hid).
      if (prompt == mediaPermissionBubble_ && prompt->isHidden())
        mediaPermissionBubble_->setup(mediaPromptRequestFor(*activeGeckoPermission_));
      prompt->show();
      updatePermissionBubblePosition();
      keepOverlayAboveNativePage(prompt);
    } else {
      if (prompt == mediaPermissionBubble_) mediaPermissionBubble_->stopDevices();
      prompt->hide();
    }
    return;
  }
  // Requests of a closed tab or a disposed view need no answer here: the
  // view denies its open requests when it goes away.
  geckoPermissionQueue_.removeIf([this](const GeckoPermissionRequest &r) {
    const int index = findIndexByTabId(r.tabId);
    return !r.view || index < 0 || tabs_[index].engineView != r.view;
  });
  const auto next = std::find_if(geckoPermissionQueue_.begin(), geckoPermissionQueue_.end(),
                                 [&](const GeckoPermissionRequest &r) { return r.tabId == currentTabId; });
  if (next == geckoPermissionQueue_.end()) return;  // shown once its tab is selected
  activeGeckoPermission_ = *next;
  geckoPermissionQueue_.erase(next);
  // Camera C2: a camera or microphone request gets the media prompt.
  if (!activeGeckoPermission_->drmActivationPrompt && isMediaPermission(activeGeckoPermission_->type)) {
    if (!mediaPermissionBubble_) {
      mediaPermissionBubble_ = new MediaPermissionPromptBubble(this);
      mediaPermissionBubble_->hide();
    }
    if (!mediaPromptFrames_) mediaPromptFrames_ = new V4l2CameraPreviewSource(this);
    if (!mediaPromptLevels_) mediaPromptLevels_ = new PipeWireMicrophoneLevelProbe(this);
    mediaPermissionBubble_->setSources(mediaPromptFrames_, mediaPromptLevels_);
    disconnect(mediaPermissionDecided_);
    disconnect(mediaPermissionDismissed_);
    mediaPermissionDecided_ = connect(mediaPermissionBubble_, &MediaPermissionPromptBubble::decided, this,
                                      [this](const MediaPromptResult &result) { resolveGeckoMediaPermission(false, result); });
    mediaPermissionDismissed_ = connect(mediaPermissionBubble_, &MediaPermissionPromptBubble::dismissed, this,
                                        [this] { resolveGeckoMediaPermission(true, {}); });
    mediaPermissionBubble_->setup(mediaPromptRequestFor(*activeGeckoPermission_));
    mediaPermissionBubble_->show();
    updatePermissionBubblePosition();
    keepOverlayAboveNativePage(mediaPermissionBubble_);
    return;
  }
  if (!permissionBubble_) permissionBubble_ = new SitePermissionPromptBubble(this);
  disconnect(geckoPermissionChoice_);
  geckoPermissionChoice_ = connect(permissionBubble_, &SitePermissionPromptBubble::choiceMade, this,
                                   &BrowserWindow::resolveGeckoPermissionRequest);
  const bool allowPersistent =
      !(activeGeckoPermission_->view && activeGeckoPermission_->view->isPrivateBrowsing());
  permissionBubble_->setupPrompt(activeGeckoPermission_->origin, activeGeckoPermission_->type, allowPersistent);
  permissionBubble_->show();
  updatePermissionBubblePosition();
  keepOverlayAboveNativePage(permissionBubble_);
}

void BrowserWindow::resolveGeckoPermissionRequest(SitePermissionChoice choice) {
  if (!activeGeckoPermission_) return;
  const GeckoPermissionRequest request = *activeGeckoPermission_;
  activeGeckoPermission_.reset();
  hidePermissionPrompts();
  // A stale UI choice must not persist a profile rule or a visit grant for
  // a replacement document, even before the host's cancellation arrives.
  if (!request.view || (!request.drmActivationPrompt && !request.view->hasCurrentPermission(request.permissionId))) {
    updateGeckoPermissionPrompt();
    return;
  }
  const bool isPrivate = request.view->isPrivateBrowsing();
  const QStringList keys = permissionKeysFor(request.type);
  const bool grant = choice == SitePermissionChoice::AllowThisVisit || choice == SitePermissionChoice::AlwaysAllow;
  const bool persistRule = !isPrivate && (choice == SitePermissionChoice::AlwaysAllow || choice == SitePermissionChoice::Block);
  const bool remember = persistRule;
  if (choice == SitePermissionChoice::AllowThisVisit || (isPrivate && grant)) {
    for (const QString &key : keys)
      tabSessionGrants_.insert(TabSessionPermissionKey{request.tabId, request.canonicalOrigin, key});
  } else if (persistRule && services_.profileService && !keys.isEmpty()) {
    for (const QString &key : keys) services_.profileService->addSitePermissionRule(key, request.canonicalOrigin, grant);
    const int tabIdx = findIndexByTabId(request.tabId);
    if (tabIdx >= 0 && !tabs_[tabIdx].icon.isNull()) {
      cacheNewTabFavicon(services_.profileService, request.origin, tabs_[tabIdx].icon);
    }
  }
  if (request.drmActivationPrompt) {
    if (grant && services_.profileService) {
      services_.profileService->setProtectedContentEnabled(true);
      auto *gecko = qobject_cast<dalinira::engine::GeckoBackend *>(
          dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
      const QPointer<dalinira::engine::GeckoEngineView> viewGuard(request.view);
      if (gecko && gecko->supportsDrm()) {
        const QJsonObject st = gecko->lastDrmStatus();
        if (st.value(QStringLiteral("installed")).toBool() && st.value(QStringLiteral("valid")).toBool()) {
          if (viewGuard) viewGuard->reload();
        } else {
          gecko->installWidevine([viewGuard](bool ok, const QJsonObject &, const QString &) {
            if (ok && viewGuard) viewGuard->reload();
          });
        }
      } else if (viewGuard) {
        viewGuard->reload();
      }
    }
    const auto sameDrm = [&](const GeckoPermissionRequest &r) {
      return r.tabId == request.tabId && r.canonicalOrigin == request.canonicalOrigin && r.type == request.type;
    };
    geckoPermissionQueue_.removeIf(sameDrm);
    if (siteControlsBubble_ && siteControlsBubble_->isVisible()) siteControlsBubble_->refreshPermissions();
    updateGeckoPermissionPrompt();
    return;
  }
  // The same question of the same tab and origin, asked again meanwhile,
  // gets the same answer. The host grants only to the asking document.
  const auto same = [&](const GeckoPermissionRequest &r) {
    return r.tabId == request.tabId && r.canonicalOrigin == request.canonicalOrigin && r.type == request.type;
  };
  if (request.view) request.view->answerPermission(request.permissionId, grant, remember);
  for (const GeckoPermissionRequest &r : std::as_const(geckoPermissionQueue_)) {
    if (same(r) && !r.drmActivationPrompt && r.view) r.view->answerPermission(r.permissionId, grant, remember);
  }
  geckoPermissionQueue_.removeIf(same);
  if (siteControlsBubble_ && siteControlsBubble_->isVisible()) siteControlsBubble_->refreshPermissions();
  updateGeckoPermissionPrompt();
}

// Camera C2: the media prompt's answer.
//   allow + "Siteyi kapatana kadar"  -> this tab's visit grant (no rule)
//   allow + 24 saat / 1 hafta        -> allow rule ending then
//   allow + "Her zaman"              -> allow rule without end
//   block + "Siteyi kapatana kadar"  -> denied, nothing kept
//   block + a duration               -> block rule, timed the same way
//   dismissed (✕, Esc)               -> denied, nothing kept
// A private window keeps nothing. Every key of a combined request gets the
// same rule (C1). The chosen devices go to the host and are remembered.
void BrowserWindow::resolveGeckoMediaPermission(bool dismissed, const MediaPromptResult &result) {
  if (!activeGeckoPermission_) return;
  const GeckoPermissionRequest request = *activeGeckoPermission_;
  activeGeckoPermission_.reset();
  hidePermissionPrompts();
  if (!request.view || !request.view->hasCurrentPermission(request.permissionId)) {
    updateGeckoPermissionPrompt();
    return;
  }
  const bool isPrivate = request.view->isPrivateBrowsing();
  const QStringList keys = permissionKeysFor(request.type);
  const bool grant = !dismissed && result.allow;
  const RememberDuration duration = isPrivate || dismissed ? RememberDuration::UntilClosed : result.remember;
  const bool persist = duration != RememberDuration::UntilClosed && services_.profileService && !keys.isEmpty();
  if (persist) {
    const qint64 now = services_.profileService->permissionClockSecs();
    const qint64 expiry = duration == RememberDuration::Day    ? now + 86400
                          : duration == RememberDuration::Week ? now + 604800
                                                               : 0;
    for (const QString &key : keys)
      services_.profileService->addSitePermissionRule(key, request.canonicalOrigin, grant, expiry);
    const int tabIdx = findIndexByTabId(request.tabId);
    if (tabIdx >= 0 && !tabs_[tabIdx].icon.isNull())
      cacheNewTabFavicon(services_.profileService, request.origin, tabs_[tabIdx].icon);
  } else if (grant) {
    for (const QString &key : keys)
      tabSessionGrants_.insert(TabSessionPermissionKey{request.tabId, request.canonicalOrigin, key});
  }
  const QString camera = grant ? result.camera : QString();
  const QString microphone = grant ? result.microphone : QString();
  if (grant && !isPrivate && services_.profileService) {
    if (!camera.isEmpty()) services_.profileService->setLastMediaDevice(QStringLiteral("camera"), camera);
    if (!microphone.isEmpty()) services_.profileService->setLastMediaDevice(QStringLiteral("microphone"), microphone);
  }
  // The same question of the same tab and origin, asked again meanwhile,
  // gets the same answer.
  const auto same = [&](const GeckoPermissionRequest &r) {
    return r.tabId == request.tabId && r.canonicalOrigin == request.canonicalOrigin && r.type == request.type;
  };
  request.view->answerPermission(request.permissionId, grant, persist, camera, microphone);
  for (const GeckoPermissionRequest &r : std::as_const(geckoPermissionQueue_)) {
    if (same(r) && !r.drmActivationPrompt && r.view)
      r.view->answerPermission(r.permissionId, grant, persist, r.cameras.contains(camera) ? camera : QString(),
                               r.microphones.contains(microphone) ? microphone : QString());
  }
  geckoPermissionQueue_.removeIf(same);
  if (siteControlsBubble_ && siteControlsBubble_->isVisible()) siteControlsBubble_->refreshPermissions();
  updateGeckoPermissionPrompt();
}

BrowserWindow *BrowserWindow::createWindow(const BrowserServices &services,
                                           const BrowserWindow *origin) {
  auto *window = new BrowserWindow(services);
  window->setAttribute(Qt::WA_DeleteOnClose);
  window->placeRelativeTo(origin);
  return window;
}

void BrowserWindow::placeRelativeTo(const BrowserWindow *origin) {
  if (!origin) return;
  const bool originMaximized = origin->windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen);
  const QRect base = originMaximized ? origin->restoredGeometry() : origin->geometry();
  const QRect target = windowGeometryFittingAreas(
      QRect(base.topLeft() + QPoint(kCascadeOffset, kCascadeOffset), base.size()),
      allAvailableAreas(), minimumSize());
  setGeometry(target);
  lastNormalSize_ = target.size();
  lastNormalGeometry_ = target;
  setProperty("daliniraRestoredSize", lastNormalSize_);
  if (origin->windowState() & Qt::WindowMaximized) setWindowState(windowState() | Qt::WindowMaximized);
}

void BrowserWindow::restoreSavedWindowGeometry(QSettings &settings, const QString &key) {
  const QByteArray saved = settings.value(key.isEmpty() ? kMainWindowGeometryKey : key).toByteArray();
  if (saved.isEmpty() || !restoreGeometry(saved)) return;
  const Qt::WindowStates state = windowState();
  const bool special = state & (Qt::WindowMaximized | Qt::WindowFullScreen);
  const QRect normal = special ? normalGeometry() : geometry();
  if (!normal.isValid()) return;
  const QRect target = windowGeometryFittingAreas(normal, allAvailableAreas(), minimumSize());
  if (target != normal) {
    setWindowState(state & ~(Qt::WindowMaximized | Qt::WindowFullScreen));
    setGeometry(target);
    setWindowState(state);
  }
  lastNormalSize_ = target.size();
  lastNormalGeometry_ = target;
  setProperty("daliniraRestoredSize", lastNormalSize_);
}

void BrowserWindow::saveWindowGeometry(QSettings &settings) const {
  if (isMinimized()) return;
  settings.setValue(kMainWindowGeometryKey, saveGeometry());
  settings.sync();
}

BrowserWindow *BrowserWindow::openNewWindow(const QUrl &url) {
  // The experimental Gecko engine shows several windows only with a host of
  // multi-window-v1; otherwise a new tab instead.
  if (currentWorkspaceEngine_ == dalinira::engine::EngineType::Gecko) {
    auto *gecko = qobject_cast<dalinira::engine::GeckoBackend *>(
        dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
    const bool multiWindow = gecko && gecko->session()->supportsMultiWindow();
    if (!multiWindow) {
      addNewTab(url);
      return this;
    }
  }
  auto *window = createWindow(services_, this);
  if (url.isValid() && !url.isEmpty()) {
    window->addNewTab(url);
  } else {
    window->ensureInitialTab();
  }
  window->show();
  return window;
}

BrowserWindow *BrowserWindow::openIncognitoWindow(const QUrl &url) {
  // The host must negotiate real private browsing before a private window
  // can be created. Its ephemeral views enforce that capability again.
  auto *backend = dalinira::engine::EngineBackend::backendForType(currentWorkspaceEngine_);
  if (!backend || !backend->supportsCapability(dalinira::engine::EngineCapability::PrivateProfile)) {
    QMessageBox::information(this, I18n::text(QStringLiteral("window.incognito_title")),
                             I18n::text(QStringLiteral("common.unavailable_engine")));
    return nullptr;
  }
  auto incognitoServices = services_;
  const auto directory = std::make_shared<QTemporaryDir>();
  if (!directory->isValid()) return nullptr;
  auto privateOwner = std::shared_ptr<BrowserProfileService>(
      new BrowserProfileService(directory->path(), services_.policy, nullptr, true),
      [directory](BrowserProfileService *service) { delete service; });
  auto *privateService = privateOwner.get();
  if (services_.profileService) {
    privateService->setAdultContentProtectionEnabled(services_.profileService->isAdultContentProtectionEnabled());
    privateService->setDownloadSettingsSource(services_.profileService);
  }
  incognitoServices.privateProfileOwner = privateOwner;
  incognitoServices.profileService = privateService;
  incognitoServices.sessionStore = nullptr;
  incognitoServices.audioEffects = new WebAudioEffectsController(privateService, false);
  incognitoServices.songFinderSettings = new SongFinderSettings(privateService, false);
  incognitoServices.songRecognition = new SongRecognitionService(
      incognitoServices.songFinderSettings, privateService, false);
  const QString privateMediaHistory = QDir(directory->path()).filePath(
      QStringLiteral("media-download-history.json"));
  const QString downloadDirectory = services_.mediaDownload
      ? services_.mediaDownload->defaultDownloadDirectory()
      : QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
  incognitoServices.mediaDownload = new MediaDownloadService(
      downloadDirectory, privateService, {}, {}, privateMediaHistory);
  auto *window = new BrowserWindow(incognitoServices);
  window->placeRelativeTo(this);

  window->setAttribute(Qt::WA_DeleteOnClose);
  window->setWindowTitle(I18n::text(QStringLiteral("window.incognito_title")));
  if (url.isValid() && !url.isEmpty()) {
    window->addNewTab(url);
  } else {
    window->ensureInitialTab();
  }
  window->show();
  return window;
}

// --- Installed web app windows (web-app-v1) ---------------------------------

BrowserWindow::BrowserWindowOpener BrowserWindow::s_browserWindowOpener;

namespace {

// The app title bar's page title, shortened with "…" to the room it has.
class ElidedTitleLabel : public QLabel {
 public:
  using QLabel::QLabel;
  void setFullText(const QString &text) {
    if (text == fullText_) return;
    fullText_ = text;
    setToolTip(text);
    refresh();
  }

 protected:
  void resizeEvent(QResizeEvent *event) override {
    QLabel::resizeEvent(event);
    refresh();
  }

 private:
  void refresh() { setText(fontMetrics().elidedText(fullText_, Qt::ElideRight, qMax(0, width()))); }
  QString fullText_;
};

void bringToFront(QWidget *window) {
  if (!window) return;
  if (window->isMinimized()) window->showNormal();
  window->raise();
  window->activateWindow();
}

}  // namespace

void BrowserWindow::setBrowserWindowOpener(BrowserWindowOpener opener) {
  s_browserWindowOpener = std::move(opener);
}

BrowserWindow *BrowserWindow::findBrowserWindow(const BrowserProfileService *profile) {
  const auto usable = [profile](BrowserWindow *window) {
    return window && window->isVisible() && !window->isWebAppWindow() && !window->isIncognito() &&
           !window->isCaptureShell_ && !window->property("daliniraTabClosing").toBool() &&
           (!profile || window->services_.profileService == profile);
  };
  if (auto *active = qobject_cast<BrowserWindow *>(QApplication::activeWindow()); usable(active)) return active;
  for (QWidget *widget : QApplication::topLevelWidgets()) {
    if (auto *window = qobject_cast<BrowserWindow *>(widget); usable(window)) return window;
  }
  return nullptr;
}

void BrowserWindow::openInBrowserWindow(const QUrl &url) {
  const QUrl target = url.isEmpty() ? QUrl(QStringLiteral("dalinira://newtab/")) : url;
  BrowserWindow *window = findBrowserWindow(services_.profileService);
  if (window) {
    window->addNewTab(target);
  } else if (s_browserWindowOpener) {
    window = s_browserWindowOpener({target});
  } else {
    BrowserServices browserServices = services_;
    window = createWindow(browserServices, nullptr);
    window->addNewTab(target);
    window->show();
  }
  bringToFront(window);
}

void BrowserWindow::moveTabToBrowserWindow(uint64_t tabId) {
  const int index = findIndexByTabId(tabId);
  if (index < 0 || tabs_[index].webApp) return;
  BrowserWindow *window = findBrowserWindow(services_.profileService);
  if (!window && s_browserWindowOpener) window = s_browserWindowOpener({});
  if (!window) return;
  if (!transferTabTo(tabId, window, -1)) {
    qWarning() << "web app window: a page-opened tab could not move to a browser window";
    return;
  }
  bringToFront(window);
}

BrowserWindow *BrowserWindow::openWebAppWindow(const BrowserServices &services,
                                               const dalinira::core::InstalledWebApp &app,
                                               const QUrl &page, bool *created) {
  if (created) *created = false;
  // An installed app runs in the normal profile only.
  if (services.privateProfileOwner || (services.profileService && services.profileService->isPrivate())) return nullptr;
  using Installer = dalinira::core::WebAppInstaller;
  if (!page.isEmpty() && Installer::navigationAction(app, page, QStringLiteral("document"), QStringLiteral("GET"), true) !=
      Installer::NavigationAction::Allow) return nullptr;
  BrowserWindow *existingHub = nullptr;
  for (QWidget *widget : QApplication::topLevelWidgets()) {
    auto *window = qobject_cast<BrowserWindow *>(widget);
    if (window && window->services_.profileService == services.profileService &&
        window->webApp_ && window->isVisible() &&
        !window->property("daliniraTabClosing").toBool()) {
      existingHub = window;
      if (window->webApp_->id == app.id) break;
    }
  }
  if (existingHub) {
    bool alreadyHasPlatform = false;
    for (const auto &tab : existingHub->tabs_) {
      if (tab.webApp && tab.webApp->id == app.id && tab.engineView) {
        alreadyHasPlatform = true;
        break;
      }
    }
    const auto *active = existingHub->activeWebAppTab();
    if (!active || active->webApp->id != app.id || (!page.isEmpty() && !alreadyHasPlatform)) {
      existingHub->activateWebAppPlatform(app, page);
    }
    if (created && !alreadyHasPlatform) *created = true;
    bringToFront(existingHub);
    return existingHub;
  }
  BrowserServices appServices = services;
  appServices.sessionStore = nullptr;  // never part of the browser's saved session
  auto *window = new BrowserWindow(appServices);
  window->setAttribute(Qt::WA_DeleteOnClose);
  window->enterWebAppMode(app);
  if (!window->activateWebAppPlatform(app, page)) {
    window->close();
    return nullptr;
  }
  window->show();
  bringToFront(window);
  if (created) *created = true;
  return window;
}

QString BrowserWindow::webAppGeometryKey() const {
  return webApp_ ? QStringLiteral("webApps/%1/windowGeometry").arg(webApp_->id) : QString();
}

QString BrowserWindow::windowTitleForPage(const QString &pageTitle) const {
  if (!webApp_) return pageTitle + QStringLiteral(" — DaliNira Browser");
  const auto *tab = activeWebAppTab();
  return tab ? tab->webApp->name : webApp_->name;
}

void BrowserWindow::enterWebAppMode(const dalinira::core::InstalledWebApp &app) {
  if (webApp_) return;
  webApp_ = app;
  setProperty(dalinira::i18n::kSkipRetranslationProperty, true);
  setProperty("daliniraWebAppWindow", true);
  // The classic arrangement for this window only (the browser's layout
  // choice stays as it is): no side panel, the caption buttons in the top bar.
  if (layoutController_) {
    layoutController_->setCompactTopBarEnabled(false);
    layoutController_->setLayoutMode(dalinira::layout::BrowserLayoutMode::Classic, false);
  }
  placeNavigationControls(false);
  if (sidePanel_) sidePanel_->hide();
  // No tabs, address bar or bookmarks bar. Zero-sized as well as hidden:
  // fullscreen and layout code show these rows again.
  for (QWidget *widget : {static_cast<QWidget *>(tabSearchBtn_), static_cast<QWidget *>(tabStrip_)}) {
    if (!widget) continue;
    widget->hide();
    widget->setFixedWidth(0);
  }
  if (navBar_) {
    navBar_->hide();
    navBar_->setFixedHeight(0);
    navBar_->setEnabled(false);
  }
  applyBookmarkBarPresentation();
  setupWebAppTitleBar();
  restrictBrowserActionsForWebApp();
  setupWebAppQuickLauncher();

  // The app's name and icon for the window (and its unified Quick Access taskbar entry).
  const QString dataDir = services_.profileService
                              ? services_.profileService->profilePath()
                              : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
  const dalinira::core::WebAppInstaller installer(dataDir, QString(), QString());
  lastActiveWebAppId_ = app.id;
  dalinira::webapp::WebAppQuickLauncherSettings::instance().setLastActiveAppId(app.id);
  const QImage storedIcon = installer.installedIcon(app);
  webAppLaunchIcon_ = storedIcon.isNull() ? BrowserIcons::appIcon() : QIcon(QPixmap::fromImage(storedIcon));
  applyWebAppTaskbarIdentity();
  QSettings settings;
  restoreSavedWindowGeometry(settings, webAppGeometryKey());
  updateWebAppTitleBar();
}

void BrowserWindow::setupWebAppTitleBar() {
  auto *topLayout = topBar_ ? qobject_cast<QHBoxLayout *>(topBar_->layout()) : nullptr;
  if (!topLayout || webAppTitleBox_) return;
  using Metrics = dalinira::ui::BrowserChromeMetrics;
  webAppTitleBox_ = new QWidget(topBar_);
  webAppTitleBox_->setObjectName(QStringLiteral("webAppTitleBox"));
  auto *layout = new QHBoxLayout(webAppTitleBox_);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(Metrics::spacingSmall);

  const auto titleButton = [this](const QString &name) {
    auto *button = new QToolButton(webAppTitleBox_);
    button->setObjectName(name);
    button->setAutoRaise(true);
    button->setFixedSize(Metrics::tabSearchButtonSize, Metrics::tabSearchButtonSize);
    button->setIconSize(QSize(Metrics::navigationIconSize, Metrics::navigationIconSize));
    return button;
  };
  webAppBackBtn_ = titleButton(QStringLiteral("webAppBack"));
  webAppBackBtn_->setIcon(BrowserIcons::backIcon());
  webAppBackBtn_->setEnabled(false);
  connect(webAppBackBtn_, &QToolButton::clicked, this, &BrowserWindow::onBackClicked);
  webAppReloadBtn_ = titleButton(QStringLiteral("webAppReload"));
  webAppReloadBtn_->setIcon(BrowserIcons::reloadIcon());
  connect(webAppReloadBtn_, &QToolButton::clicked, this, [this] {
    if (auto *view = currentEngineView()) view->reload();
  });

  // Icon, title and (outside the app's scope) the page's site: presses pass
  // through to the window, which moves it or maximizes on a double click.
  webAppIconLabel_ = new QLabel(webAppTitleBox_);
  webAppIconLabel_->setObjectName(QStringLiteral("webAppIcon"));
  webAppIconLabel_->setFixedSize(16, 16);
  webAppIconLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
  webAppTitleLabel_ = new ElidedTitleLabel(webAppTitleBox_);
  webAppTitleLabel_->setObjectName(QStringLiteral("webAppTitle"));
  webAppTitleLabel_->setProperty(dalinira::i18n::kSkipRetranslationProperty, true);
  webAppTitleLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  webAppTitleLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
  webAppOriginLabel_ = new QLabel(webAppTitleBox_);
  webAppOriginLabel_->setProperty(dalinira::i18n::kSkipRetranslationProperty, true);
  webAppOriginLabel_->setObjectName(QStringLiteral("webAppOrigin"));
  webAppOriginLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
  webAppOriginLabel_->setEnabled(false);  // the dimmed text of secondary information
  webAppOriginLabel_->hide();

  webAppMenuBtn_ = titleButton(QStringLiteral("webAppMenu"));
  webAppMenuBtn_->setText(QString::fromUtf8("⋮"));
  connect(webAppMenuBtn_, &QToolButton::clicked, this, &BrowserWindow::showWebAppMenu);

  layout->addWidget(webAppBackBtn_, 0, Qt::AlignVCenter);
  layout->addWidget(webAppReloadBtn_, 0, Qt::AlignVCenter);
  layout->addSpacing(Metrics::spacingSmall);
  layout->addWidget(webAppIconLabel_, 0, Qt::AlignVCenter);
  layout->addWidget(webAppTitleLabel_, 1, Qt::AlignVCenter);
  layout->addWidget(webAppOriginLabel_, 0, Qt::AlignVCenter);
  layout->addWidget(webAppMenuBtn_, 0, Qt::AlignVCenter);
  // In the tab strip's place, before the caption buttons.
  topLayout->insertWidget(topLayout->indexOf(tabStrip_) + 1, webAppTitleBox_, 1);
}

void BrowserWindow::restrictBrowserActionsForWebApp() {
  // The app's own page: navigation, find, zoom, print, fullscreen, close.
  static const QStringList kLocal = {
      QStringLiteral("navigation.back"), QStringLiteral("navigation.forward"),
      QStringLiteral("navigation.reload"), QStringLiteral("navigation.stop"),
      QStringLiteral("tabs.close"), QStringLiteral("window.close"), QStringLiteral("window.fullscreen"),
      QStringLiteral("page.save"), QStringLiteral("page.print"),
      QStringLiteral("find.open"), QStringLiteral("find.next"), QStringLiteral("find.previous"),
      QStringLiteral("zoom.in"), QStringLiteral("zoom.out"), QStringLiteral("zoom.reset"),
      // Sound effects: the app window's own panel, over its playing page.
      QStringLiteral("dalinira.audio_effects"),
      // Settings: the same page in the app window's panel.
      QStringLiteral("settings.open")};
  // The browser's own pages and new tabs: in a normal browser window.
  static const QHash<QString, QString> kInBrowser = {
      {QStringLiteral("tabs.new"), QStringLiteral("tabs.new")},
      {QStringLiteral("window.new"), QStringLiteral("tabs.new")},
      {QStringLiteral("history.open"), QStringLiteral("history.open")},
      {QStringLiteral("downloads.open"), QStringLiteral("downloads.open")},
      {QStringLiteral("bookmarks.manager"), QStringLiteral("bookmarks.manager")},
      {QStringLiteral("dalinira.passwords"), QStringLiteral("dalinira.passwords")}};
  const auto browserWindow = [this]() -> BrowserWindow * {
    BrowserWindow *window = findBrowserWindow(services_.profileService);
    if (!window && s_browserWindowOpener) window = s_browserWindowOpener({});
    return window;
  };
  for (auto it = browserActions_.begin(); it != browserActions_.end();) {
    const QString id = it.key();
    if (kLocal.contains(id)) {
      ++it;
    } else if (kInBrowser.contains(id)) {
      it.value() = [browserWindow, action = kInBrowser.value(id)] {
        if (BrowserWindow *window = browserWindow()) {
          window->triggerBrowserAction(action);
          bringToFront(window);
        }
      };
      ++it;
    } else if (id == QLatin1String("window.new_incognito")) {
      it.value() = [browserWindow] {
        if (BrowserWindow *window = browserWindow()) window->openIncognitoWindow();
      };
      ++it;
    } else if (id == QLatin1String("navigation.home")) {
      it.value() = [this] {
        if (const auto *tab = activeWebAppTab(); tab && tab->engineView)
          tab->engineView->load(tab->webApp->startUrl);
      };
      ++it;
    } else {
      // Tabs, the address bar, bookmarks and the side panel: none here.
      it = browserActions_.erase(it);
    }
  }
}

void BrowserWindow::updateWebAppTitleBar() {
  if (!webApp_ || !webAppTitleBox_) return;
  auto *view = currentEngineView();
  const int index = tabStrip_ ? tabStrip_->currentIndex() : -1;
  const auto *tab = activeWebAppTab();
  const QString pageTitle = index >= 0 && index < tabs_.size() ? tabs_[index].title.trimmed() : QString();
  static_cast<ElidedTitleLabel *>(webAppTitleLabel_)->setFullText(
      pageTitle.isEmpty() ? (tab ? tab->webApp->name : webApp_->name) : pageTitle);
  webAppIconLabel_->setPixmap((tab ? tab->webAppIcon : windowIcon()).pixmap(QSize(16, 16), devicePixelRatioF()));
  // A page outside the app (a sign-in page, a followed link) shows its site.
  const QUrl url = view ? view->url() : QUrl();
  const bool outside = url.isValid() && !url.host().isEmpty() &&
                       !dalinira::core::WebAppInstaller::isInScope(tab ? *tab->webApp : *webApp_, url);
  const QString site = url.scheme() == QLatin1String("https")
      ? url.host()
      : url.toDisplayString(QUrl::RemoveUserInfo | QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment);
  webAppOriginLabel_->setText(outside ? site : QString());
  webAppOriginLabel_->setVisible(outside);
  const bool panelOpen = webAppPanel_ && webAppPanel_->isOpen();
  webAppBackBtn_->setEnabled(panelOpen || (view && view->canGoBack()));
  webAppReloadBtn_->setEnabled(view != nullptr);
  webAppBackBtn_->setToolTip(shortcutTooltip(QStringLiteral("toolbar.back"), QStringLiteral("navigation.back")));
  webAppReloadBtn_->setToolTip(shortcutTooltip(QStringLiteral("toolbar.reload"), QStringLiteral("navigation.reload")));
  webAppMenuBtn_->setToolTip(I18n::text(QStringLiteral("webapp.window.menu")));
  webAppMenuBtn_->setAccessibleName(I18n::text(QStringLiteral("webapp.window.menu")));
}

void BrowserWindow::showWebAppMenu() {
  if (!webApp_ || !webAppMenuBtn_) return;
  QPointer<dalinira::engine::EngineView> view = currentEngineView();
  const QUrl pageUrl = view ? view->url() : QUrl();
  const bool hasPage = pageUrl.isValid() && !pageUrl.isEmpty();

  QMenu menu(this);
  menu.setObjectName(QStringLiteral("webAppMenu"));
  QAction *back = menu.addAction(I18n::text(QStringLiteral("toolbar.back")));
  back->setEnabled(view && view->canGoBack());
  addShortcutHint(back, QStringLiteral("navigation.back"));
  QAction *forward = menu.addAction(I18n::text(QStringLiteral("toolbar.forward")));
  forward->setEnabled(view && view->canGoForward());
  addShortcutHint(forward, QStringLiteral("navigation.forward"));
  QAction *reload = menu.addAction(I18n::text(QStringLiteral("toolbar.reload")));
  reload->setEnabled(view != nullptr);
  addShortcutHint(reload, QStringLiteral("navigation.reload"));
  menu.addSeparator();
  QAction *copyAddress = menu.addAction(I18n::text(QStringLiteral("webapp.window.copy_address")));
  copyAddress->setEnabled(hasPage);
  QAction *openInBrowser = menu.addAction(I18n::text(QStringLiteral("webapp.window.open_in_browser")));
  openInBrowser->setEnabled(hasPage);
  QAction *startingApp = nullptr;
  if (const auto *tab = activeWebAppTab(); tab && tab->webApp->id != webApp_->id && services_.profileService) {
    const dalinira::core::WebAppInstaller installer(services_.profileService->profilePath(), {}, {});
    if (const auto app = installer.find(webApp_->id)) {
      menu.addSeparator();
      startingApp = menu.addAction(webAppLaunchIcon_, app->name);
    }
  }

  const QAction *chosen = menu.exec(webAppMenuBtn_->mapToGlobal(QPoint(0, webAppMenuBtn_->height())));
  if (!chosen) return;
  if (chosen == startingApp) {
    const dalinira::core::WebAppInstaller installer(services_.profileService->profilePath(), {}, {});
    if (const auto app = installer.find(webApp_->id)) activateWebAppPlatform(*app);
  } else if (chosen == back) {
    onBackClicked();
  } else if (chosen == forward) {
    onForwardClicked();
  } else if (chosen == reload) {
    if (view) view->reload();
  } else if (chosen == copyAddress) {
    QGuiApplication::clipboard()->setText(pageUrl.toString(QUrl::FullyEncoded));
  } else if (chosen == openInBrowser) {
    // The page continues in a browser tab; the app window closes (guarded:
    // a page with unsaved input still asks first).
    openInBrowserWindow(pageUrl);
    close();
  }
}

void BrowserWindow::toggleTabPin(int index) {
  if (index < 0 || index >= tabs_.size()) return;
  const bool willBePinned = !tabs_[index].isPinned;
  // A pinned tab is never in a group (as in Chrome).
  if (willBePinned && tabs_[index].groupId.has_value()) removeTabFromGroup(tabs_[index].id);
  tabs_[index].isPinned = willBePinned;
  tabStrip_->setTabPinned(index, willBePinned);
  // Pinned tabs never sleep automatically (they can still be slept manually).
  if (services_.tabManager && services_.tabManager->performanceManager())
    services_.tabManager->performanceManager()->setTabPinned(tabs_[index].uuid, willBePinned);

  if (willBePinned) {
    int targetSlot = 0;
    for (int i = 0; i < tabs_.size(); ++i) {
      if (i != index && tabs_[i].isPinned) {
        targetSlot++;
      }
    }
    if (index != targetSlot) {
      tabStrip_->moveTab(index, targetSlot);
      switchTab(targetSlot);
    }
  } else {
    int firstUnpinnedSlot = 0;
    for (int i = 0; i < tabs_.size(); ++i) {
      if (i != index && tabs_[i].isPinned) {
        firstUnpinnedSlot++;
      }
    }
    if (index != firstUnpinnedSlot) {
      tabStrip_->moveTab(index, firstUnpinnedSlot);
      switchTab(firstUnpinnedSlot);
    }
  }
  scheduleSidePanelTabs();  // the pinned grid changes even when the tab stays put
}

void BrowserWindow::closeOtherTabs(int index) {
  if (index < 0 || index >= tabs_.size()) return;
  const uint64_t keepId = tabs_[index].id;
  for (int i = tabs_.size() - 1; i >= 0; --i) {
    if (tabs_[i].id != keepId && !tabs_[i].isPinned && tabVisibleInWorkspace(i)) {
      closeTab(i);
    }
  }
}

void BrowserWindow::closeTabsToRight(int index) {
  if (index < 0 || index >= tabs_.size()) return;
  for (int i = tabs_.size() - 1; i > index; --i) {
    if (!tabs_[i].isPinned && tabVisibleInWorkspace(i)) {
      closeTab(i);
    }
  }
}

QList<uint64_t> BrowserWindow::duplicateTabIds() const {
  const int current = tabStrip_ ? tabStrip_->currentIndex() : -1;
  // Tabs that stay anyway: the current one, pinned ones and split view ones.
  const auto stays = [&](int i) {
    return i == current || tabs_[i].isPinned || (tiles_ && tiles_->savedGroupOf(tabs_[i].id));
  };
  using Page = std::pair<QUrl, int>;  // address and container (-1: the Tor session)
  QSet<Page> kept;
  QList<uint64_t> duplicates;
  for (const bool staying : {true, false}) {
    for (int i = 0; i < tabs_.size(); ++i) {
      const BrowserTabInfo &tab = tabs_[i];
      if (stays(i) != staying || tab.isTransferProxy || tab.transferPending || !tabVisibleInWorkspace(i)) continue;
      const QUrl url = tabReopenUrl(i);
      if (url.isEmpty()) continue;  // Settings and other native pages
      const Page page(url, tab.isTor ? -1 : tabContainerId(i));
      if (!staying && kept.contains(page)) duplicates.append(tab.id);
      else kept.insert(page);
    }
  }
  return duplicates;
}

void BrowserWindow::closeDuplicateTabs() {
  // By id: every closed tab shifts the indexes. As closeTab(), but the shown
  // tab stays: selecting a closed tab's neighbour would wake it.
  const QList<uint64_t> duplicates = duplicateTabIds();
  for (const uint64_t id : duplicates) requestTabClose(findIndexByTabId(id), false, true);
}


// Context menus extracted to browser_window_menus.cpp


void BrowserWindow::restoreLastClosedTab() {
  if (isIncognito() || !services_.profileService) return;
  const auto closed = services_.profileService->takeMostRecentClosedTab();
  if (!closed.has_value()) return;
  addNewTab(closed->url, -1, false, QString{}, true, closed->containerId);
}


// Page actions (FindBar, Print, PDF, Capture, Reader Mode, Fullscreen) extracted to browser_window_page_actions.cpp

// -----------------------------------------------------------------
// Tab sleeping (shared memory saver, both engines)
// -----------------------------------------------------------------
int BrowserWindow::totalDownloadCount() const {
  const int unified = downloadUiModel_ ? static_cast<int>(downloadUiModel_->items().size()) : 0;
  const int profileCount = services_.profileService ? services_.profileService->recentDownloadCount() : 0;
  return qMax(unified, profileCount);
}

int BrowserWindow::sleepingTabCount() const {
  if (!services_.tabManager) return 0;
  auto *perf = services_.tabManager->performanceManager();
  if (!perf) return 0;
  int count = 0;
  for (int i = 0; i < tabs_.size(); ++i) {
    if (!perf->hasMetadata(tabs_[i].uuid)) continue;
    const auto state = perf->metadata(tabs_[i].uuid).lifecycleState;
    if (state == dalinira::TabLifecycleState::Discarded || state == dalinira::TabLifecycleState::Frozen) {
      ++count;
    }
  }
  return count;
}

bool BrowserWindow::isTabSleeping(int index) const {
  if (index < 0 || index >= tabs_.size()) return false;
  if (tabs_[index].deferredUrl.isValid()) return true;  // restored, not loaded yet
  if (!services_.tabManager) return false;
  auto *perf = services_.tabManager->performanceManager();
  return perf && perf->hasMetadata(tabs_[index].uuid) &&
         perf->metadata(tabs_[index].uuid).lifecycleState == dalinira::TabLifecycleState::Discarded;
}

bool BrowserWindow::wakeTabAt(int index) {
  if (index >= 0 && index < tabs_.size() && tabs_[index].deferredUrl.isValid()) {
    loadDeferredTab(index);
    return true;
  }
  if (index < 0 || index >= tabs_.size() || !services_.tabManager) return false;
  auto *perf = services_.tabManager->performanceManager();
  return perf && perf->wakeTab(tabs_[index].uuid);
}

dalinira::TabResourceSnapshot BrowserWindow::tabResourceSnapshot(int index) const {
  if (index < 0 || index >= tabs_.size() || !services_.tabManager) return {};
  return services_.tabManager->resourceSnapshot(tabs_[index].uuid);
}

bool BrowserWindow::sleepTabAt(int index) {
  if (index < 0 || index >= tabs_.size() || !services_.tabManager) return false;
  auto *perf = services_.tabManager->performanceManager();
  return perf && perf->sleepTab(tabs_[index].uuid);
}

int BrowserWindow::sleepOtherTabs(int index) {
  if (index < 0 || index >= tabs_.size() || !services_.tabManager) return 0;
  auto *perf = services_.tabManager->performanceManager();
  return perf ? perf->sleepOtherTabs(this, tabs_[index].uuid) : 0;
}

void BrowserWindow::setNeverSleepSite(int index, bool neverSleep) {
  if (index < 0 || index >= tabs_.size() || !services_.tabManager) return;
  auto *perf = services_.tabManager->performanceManager();
  const QString site = dalinira::TabPerformanceManager::normalizeSitePattern(tabs_[index].url.host());
  if (!perf || site.isEmpty()) return;
  QStringList list = perf->siteAllowlist();
  if (neverSleep && !list.contains(site)) list.append(site);
  if (!neverSleep) list.removeAll(site);
  perf->setSiteAllowlist(list);
}

void BrowserWindow::showSleepingTabsManager() {
  showSettings(SettingsPage::Category::Performance);
}

void BrowserWindow::updatePermissionProtection() {
  if (!services_.tabManager || !services_.tabManager->performanceManager()) return;
  auto *perf = services_.tabManager->performanceManager();
  for (const BrowserTabInfo &tab : std::as_const(tabs_)) {
    // A tab whose page waits for a permission answer does not sleep.
    bool pending = activeGeckoPermission_ && activeGeckoPermission_->tabId == tab.id;
    for (const GeckoPermissionRequest &request : std::as_const(geckoPermissionQueue_))
      pending = pending || request.tabId == tab.id;
    if (!tab.uuid.isNull()) perf->setPermissionPromptActive(tab.uuid, pending);
  }
}

void BrowserWindow::updateDownloadProtection() {
  auto *perf = services_.tabManager ? services_.tabManager->performanceManager() : nullptr;
  if (!perf || !services_.profileService || !services_.profileService->downloadManager()) return;
  const auto views = services_.profileService->downloadManager()->downloadingViews();
  for (const BrowserTabInfo &tab : std::as_const(tabs_)) {
    if (tab.uuid.isNull()) continue;
    const bool active = tab.engineView && views.contains(tab.engineView.data());
    if (active != perf->protectedReasons(tab.uuid).testFlag(dalinira::ProtectedReason::BrowserDownload))
      perf->setBrowserDownloadActive(tab.uuid, active);
  }
}

void BrowserWindow::syncTabSleepingIndicator(const QUuid &uuid) {
  bool matched = false;
  for (int i = 0; i < tabs_.size(); ++i) {
    if (tabs_[i].uuid == uuid) {
      if (tabStrip_) tabStrip_->setTabSleeping(i, isTabSleeping(i));
      if (layoutController_ && layoutController_->currentMode() != dalinira::layout::BrowserLayoutMode::Classic)
        updateSidePanelTabs();
      matched = true;
      break;
    }
  }
  if (matched) {
    for (QWidget *w : QApplication::topLevelWidgets()) {
      if (auto *bw = qobject_cast<BrowserWindow *>(w)) bw->syncNewTabViews();
    }
  }
}
