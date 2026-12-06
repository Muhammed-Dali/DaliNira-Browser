// The toolbar's WebExtension area (ExtensionsToolbar), DaliNira's own
// feature buttons (Settings > Features) and the extensions manager
// (ExtensionsPage), without a web engine: pinned buttons and their
// persistence, the puzzle panel, the per-extension menu, inactive pages,
// feature hiding, the manager's list, details and install from file.

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QComboBox>
#include <QImage>
#include <QImageReader>
#include <QCheckBox>
#include <QDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRegularExpression>
#include <QUrl>
#include <QDir>
#include <QFrame>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLayout>
#include <QFile>
#include <QMenu>
#include <QPainter>
#include <QSettings>
#include <QTemporaryDir>
#include <QToolButton>

#include <cstdlib>
#include <iostream>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>

#include "browser_profile_service.h"
#include "engine/gecko/extension_registry.h"
#include "engine/gecko/gecko_backend.h"
#include "i18n/i18n.h"
#include "i18n/language_manager.h"
#include "layout/browser_layout.h"
#include "layout/theme_art.h"
#include "layout/theme_catalog.h"
#include "settings/extensions_page.h"
#include "layout/extensions_toolbar.h"
#include "layout/toolbar_features.h"
#include "settings_page.h"

#define CHECK(condition)                                                                    \
  do {                                                                                      \
    if (!(condition)) {                                                                     \
      std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #condition << std::endl; \
      std::_Exit(1);                                                                        \
    }                                                                                       \
  } while (false)

using dalinira::engine::ExtensionInstallRequest;
using dalinira::engine::ExtensionRegistry;
using dalinira::engine::GeckoBackend;
using dalinira::layout::ExtensionsToolbar;

namespace {

const QString kUbo = QStringLiteral("uBlock0@raymondhill.net");
const QString kOther = QStringLiteral("other@example.org");

QJsonObject hostExtension(const QString &id, const QString &name, bool enabled = true, bool options = true) {
  const QString base = QStringLiteral("moz-extension://") + QString::number(qHash(id), 16) + QLatin1Char('/');
  return {{"id", id}, {"name", name}, {"version", "1.0"}, {"enabled", enabled}, {"active", enabled},
          {"userDisabled", !enabled}, {"signed", true}, {"signedVerified", true}, {"policyAllowed", true},
          {"canToggle", true}, {"removable", true}, {"icon", "iVBORw0KGgo="},
          {"popupUrl", enabled ? base + "popup.html" : QString()},
          {"optionsUrl", options ? base + "options.html" : QString()}, {"baseUrl", enabled ? base : QString()}};
}

QJsonObject action(const QString &id, const QString &badge, bool enabled = true) {
  return {{"type", "extension-action"}, {"tabId", "tab-1"}, {"extensionId", id}, {"visible", true},
          {"enabled", enabled}, {"title", id + " title"}, {"badge", badge},
          {"foreground", QJsonArray{255, 255, 255, 255}}, {"background", QJsonArray{180, 0, 0, 255}}};
}

struct Calls {
  QStringList clicked, options, removed, managed;
  QList<QPair<QString, bool>> enabled;
  bool confirmAnswer = false;
  int confirms = 0;
};

ExtensionsToolbar::Hooks hooksFor(Calls &calls) {
  ExtensionsToolbar::Hooks hooks;
  hooks.clickAction = [&calls](const QString &id) { calls.clicked.append(id); };
  hooks.openOptions = [&calls](const QString &id) { calls.options.append(id); };
  hooks.setEnabled = [&calls](const QString &id, bool on) { calls.enabled.append({id, on}); };
  hooks.remove = [&calls](const QString &id) { calls.removed.append(id); };
  hooks.manage = [&calls](const QString &id) { calls.managed.append(id); };
  hooks.confirm = [&calls](QWidget *, const QString &, const QString &) {
    ++calls.confirms;
    return calls.confirmAnswer;
  };
  hooks.configureButton = [](QToolButton *button) {
    button->setFixedSize(28, 28);
    button->setIconSize(QSize(16, 16));
  };
  return hooks;
}

QAction *menuAction(QMenu *menu, const QString &objectName) {
  for (QAction *action : menu->actions())
    if (action->objectName() == objectName) return action;
  return nullptr;
}

QWidget *panelRow(ExtensionsToolbar &toolbar, const QString &id) {
  for (auto *row : toolbar.panel()->findChildren<QWidget *>(QStringLiteral("extensionsPanelRow")))
    if (row->property("extensionId").toString() == id && !row->isHidden()) return row;
  return nullptr;
}

void checkPinnedButtonsAndPersistence(const QString &ini) {
  Calls calls;
  {
    ExtensionRegistry registry;
    registry.attachPinnedStore(ini);
    ExtensionsToolbar toolbar(&registry, hooksFor(calls));
    toolbar.show();
    // No extension: no puzzle button, no extension buttons.
    CHECK(!toolbar.menuButton()->isVisibleTo(&toolbar));
    CHECK(toolbar.shownIds().isEmpty());
    registry.updateFromHost({hostExtension(kUbo, "uBlock Origin"), hostExtension(kOther, "Other")});
    // New extensions are pinned: both show, then the puzzle button.
    CHECK(toolbar.menuButton()->isVisibleTo(&toolbar));
    CHECK(toolbar.shownIds() == QStringList({kUbo, kOther}));
    QToolButton *ubo = toolbar.actionButton(kUbo);
    CHECK(ubo && ubo->objectName() == QLatin1String("extensionActionButton"));
    CHECK(ubo->property("extensionId").toString() == kUbo);
    // Unpinned: hidden from the toolbar, still in the panel.
    registry.setPinned(kOther, false);
    QApplication::processEvents();
    CHECK(toolbar.shownIds() == QStringList{kUbo});
    CHECK(!toolbar.actionButton(kOther));
    toolbar.showPanel();
    CHECK(toolbar.panel()->isVisible() && panelRow(toolbar, kOther));
    toolbar.panel()->hide();
  }
  {
    // Next start: the same profile keeps the choice.
    ExtensionRegistry registry;
    registry.updateFromHost({hostExtension(kUbo, "uBlock Origin"), hostExtension(kOther, "Other")});
    registry.attachPinnedStore(ini);
    ExtensionsToolbar toolbar(&registry, hooksFor(calls));
    toolbar.show();
    CHECK(toolbar.shownIds() == QStringList{kUbo});
    // A disabled extension has no toolbar button, even pinned.
    registry.updateFromHost({hostExtension(kUbo, "uBlock Origin", false), hostExtension(kOther, "Other")});
    CHECK(toolbar.shownIds().isEmpty() && toolbar.menuButton()->isVisibleTo(&toolbar));
    // Every extension removed: the puzzle button goes too.
    registry.updateFromHost({});
    CHECK(!toolbar.menuButton()->isVisibleTo(&toolbar));
  }
  std::cout << "PASS pinned extension buttons, unpin hides, pins survive a restart" << std::endl;
}

void checkPanel() {
  Calls calls;
  ExtensionRegistry registry;
  registry.updateFromHost({hostExtension(kUbo, "uBlock Origin"), hostExtension(kOther, "Other", false)});
  registry.setPinned(kOther, false);
  ExtensionsToolbar toolbar(&registry, hooksFor(calls));
  toolbar.show();
  toolbar.setPageState({{kUbo, action(kUbo, "7")}}, true, {});

  // The puzzle button opens the panel: title, note, one row per extension,
  // the manage link.
  toolbar.menuButton()->click();
  QFrame *panel = toolbar.panel();
  CHECK(panel->isVisible());
  auto *title = panel->findChild<QLabel *>(QStringLiteral("extensionsPanelTitle"));
  auto *note = panel->findChild<QLabel *>(QStringLiteral("extensionsPanelNote"));
  CHECK(title && !title->text().isEmpty() && note && !note->text().isEmpty());
  QWidget *uboRow = panelRow(toolbar, kUbo);
  QWidget *otherRow = panelRow(toolbar, kOther);
  CHECK(uboRow && otherRow);
  auto *uboPin = uboRow->findChild<QToolButton *>(QStringLiteral("extensionsPanelPin"));
  auto *otherPin = otherRow->findChild<QToolButton *>(QStringLiteral("extensionsPanelPin"));
  CHECK(uboPin && uboPin->isChecked() && otherPin && !otherPin->isChecked());
  // A disabled extension is listed, but cannot run.
  auto *otherOpen = otherRow->findChild<QToolButton *>(QStringLiteral("extensionsPanelOpen"));
  CHECK(otherOpen && !otherOpen->isEnabled() && otherOpen->text().contains(QStringLiteral("Other")));

  // Pin from the panel: the registry and the toolbar follow.
  registry.updateFromHost({hostExtension(kUbo, "uBlock Origin"), hostExtension(kOther, "Other")});
  QApplication::processEvents();
  otherRow = panelRow(toolbar, kOther);
  otherPin = otherRow->findChild<QToolButton *>(QStringLiteral("extensionsPanelPin"));
  otherPin->click();
  QApplication::processEvents();
  CHECK(registry.isPinned(kOther) && toolbar.shownIds() == QStringList({kUbo, kOther}));
  // ... and unpin.
  uboRow = panelRow(toolbar, kUbo);
  uboRow->findChild<QToolButton *>(QStringLiteral("extensionsPanelPin"))->click();
  QApplication::processEvents();
  CHECK(!registry.isPinned(kUbo) && toolbar.shownIds() == QStringList{kOther});

  // The row runs the extension's action (popup) like its toolbar button.
  uboRow = panelRow(toolbar, kUbo);
  uboRow->findChild<QToolButton *>(QStringLiteral("extensionsPanelOpen"))->click();
  CHECK(calls.clicked == QStringList{kUbo} && !panel->isVisible());

  // "Manage extensions" opens the extensions settings.
  toolbar.showPanel();
  panel->findChild<QToolButton *>(QStringLiteral("extensionsPanelManage"))->click();
  CHECK(calls.managed == QStringList{QString()} && !panel->isVisible());
  std::cout << "PASS extensions panel: rows, pin/unpin, run, manage" << std::endl;
}

void checkMenu() {
  Calls calls;
  ExtensionRegistry registry;
  registry.updateFromHost({hostExtension(kUbo, "uBlock Origin"), hostExtension(kOther, "Other", true, false)});
  ExtensionsToolbar toolbar(&registry, hooksFor(calls));

  std::unique_ptr<QMenu> menu(toolbar.createExtensionMenu(kUbo, nullptr));
  CHECK(menu);
  QAction *title = menuAction(menu.get(), "extensionMenuTitle");
  CHECK(title && title->text() == QLatin1String("uBlock Origin") && !title->isEnabled());
  QAction *options = menuAction(menu.get(), "extensionMenuOptions");
  QAction *toggle = menuAction(menu.get(), "extensionMenuToggle");
  QAction *remove = menuAction(menu.get(), "extensionMenuRemove");
  QAction *manage = menuAction(menu.get(), "extensionMenuManage");
  QAction *pin = menuAction(menu.get(), "extensionMenuPin");
  CHECK(options && toggle && remove && manage && pin);
  CHECK(toggle->isEnabled() && remove->isEnabled());
  options->trigger();
  CHECK(calls.options == QStringList{kUbo});
  toggle->trigger();
  CHECK(calls.enabled.size() == 1 && calls.enabled.first() == qMakePair(kUbo, false));
  // Removal needs the user's confirmation.
  calls.confirmAnswer = false;
  remove->trigger();
  CHECK(calls.confirms == 1 && calls.removed.isEmpty());
  calls.confirmAnswer = true;
  remove->trigger();
  CHECK(calls.confirms == 2 && calls.removed == QStringList{kUbo});
  manage->trigger();
  CHECK(calls.managed == QStringList{kUbo});
  pin->trigger();
  CHECK(!registry.isPinned(kUbo));

  // No options page: no Options entry. Disabled: "Enable".
  std::unique_ptr<QMenu> other(toolbar.createExtensionMenu(kOther, nullptr));
  CHECK(!menuAction(other.get(), "extensionMenuOptions"));
  registry.updateFromHost({hostExtension(kUbo, "uBlock Origin", false)});
  std::unique_ptr<QMenu> disabled(toolbar.createExtensionMenu(kUbo, nullptr));
  menuAction(disabled.get(), "extensionMenuToggle")->trigger();
  CHECK(calls.enabled.last() == qMakePair(kUbo, true));
  CHECK(!menuAction(disabled.get(), "extensionMenuOptions"));
  // Unknown extension: no menu.
  CHECK(!toolbar.createExtensionMenu(QStringLiteral("gone@example.org"), nullptr));
  std::cout << "PASS extension menu: options, enable/disable, confirmed remove, manage, pin" << std::endl;
}

void checkPageStates() {
  Calls calls;
  ExtensionRegistry registry;
  registry.updateFromHost({hostExtension(kUbo, "uBlock Origin")});
  ExtensionsToolbar toolbar(&registry, hooksFor(calls));
  toolbar.show();

  // A Gecko page: badge and title from its action; a click runs it.
  toolbar.setPageState({{kUbo, action(kUbo, "12")}}, true, {});
  QToolButton *button = toolbar.actionButton(kUbo);
  CHECK(button && button->property("badge").toString() == QLatin1String("12"));
  CHECK(!button->property("inactive").toBool() && button->toolTip().contains(kUbo + " title"));
  button->click();
  CHECK(calls.clicked == QStringList{kUbo});

  // A page extensions do not run in: inactive, the reason in the tooltip, no
  // badge, and a click never runs the action.
  const QString reason = QStringLiteral("Extensions don't run here.");
  toolbar.setPageState({}, false, reason);
  button = toolbar.actionButton(kUbo);
  CHECK(button && button->property("inactive").toBool() && !toolbar.pageAvailable());
  CHECK(button->toolTip().contains(reason) && button->property("badge").toString().isEmpty());
  button->click();
  CHECK(calls.clicked == QStringList{kUbo});
  for (auto *menu : toolbar.findChildren<QMenu *>(QStringLiteral("extensionMenu"))) menu->close();
  QApplication::processEvents();

  // Back on a web page whose action is disabled there: its menu, not the popup.
  toolbar.setPageState({{kUbo, action(kUbo, "", false)}}, true, {});
  toolbar.actionButton(kUbo)->click();
  CHECK(calls.clicked == QStringList{kUbo});
  for (auto *menu : toolbar.findChildren<QMenu *>(QStringLiteral("extensionMenu"))) menu->close();

  // Anchors for notices: the extension's button, else the puzzle button.
  CHECK(toolbar.anchorFor(kUbo) == toolbar.actionButton(kUbo));
  registry.setPinned(kUbo, false);
  CHECK(toolbar.anchorFor(kUbo) == toolbar.menuButton());
  std::cout << "PASS page states: badge, inactive pages with a reason, notice anchors" << std::endl;
}

// DaliNira's own features are listed under the extensions; their pins are
// the toolbar switches. The puzzle button shows even without extensions.
void checkFeaturesInPanel() {
  using namespace dalinira::layout;
  Calls calls;
  QStringList activated;
  ExtensionRegistry registry;
  ExtensionsToolbar::Hooks hooks = hooksFor(calls);
  hooks.features = [] {
    return QList<ExtensionsToolbar::Feature>{{QStringLiteral("pulse"), QStringLiteral("Pulse"), QIcon()},
                                             {QStringLiteral("tor"), QStringLiteral("Tor"), QIcon()}};
  };
  hooks.activateFeature = [&activated](const QString &key) { activated.append(key); };
  ExtensionsToolbar toolbar(&registry, std::move(hooks));
  toolbar.show();
  toolbar.refresh();
  CHECK(toolbar.menuButton()->isVisibleTo(&toolbar));
  // The puzzle button is placed by the window, not in the extension buttons' row.
  CHECK(toolbar.layout()->indexOf(toolbar.menuButton()) < 0);
  toolbar.showPanel();
  QFrame *panel = toolbar.panel();
  auto *empty = panel->findChild<QLabel *>(QStringLiteral("extensionsPanelEmpty"));
  CHECK(empty && empty->isVisible());
  const auto featureRow = [&](const QString &key) -> QWidget * {
    for (auto *row : panel->findChildren<QWidget *>(QStringLiteral("extensionsPanelFeatureRow")))
      if (row->property("featureKey").toString() == key && !row->isHidden()) return row;
    return nullptr;
  };
  QWidget *torRow = featureRow(QStringLiteral("tor"));
  CHECK(featureRow(QStringLiteral("pulse")) && torRow);
  auto *torPin = torRow->findChild<QToolButton *>(QStringLiteral("extensionsPanelFeaturePin"));
  CHECK(torPin && torPin->isChecked());
  // Unpin: the feature's toolbar button is hidden (persisted switch).
  torPin->click();
  QApplication::processEvents();
  CHECK(!isToolbarFeatureVisible(QStringLiteral("tor")));
  torRow = featureRow(QStringLiteral("tor"));
  CHECK(torRow && !torRow->findChild<QToolButton *>(QStringLiteral("extensionsPanelFeaturePin"))->isChecked());
  // Pin again.
  torRow->findChild<QToolButton *>(QStringLiteral("extensionsPanelFeaturePin"))->click();
  QApplication::processEvents();
  CHECK(isToolbarFeatureVisible(QStringLiteral("tor")));
  // The row opens the feature.
  featureRow(QStringLiteral("pulse"))->findChild<QToolButton *>(QStringLiteral("extensionsPanelFeatureOpen"))->click();
  CHECK(activated == QStringList{QStringLiteral("pulse")} && !panel->isVisible());
  // An extension arrives: the empty note goes.
  registry.updateFromHost({hostExtension(kUbo, "uBlock Origin")});
  toolbar.showPanel();
  CHECK(!empty->isVisible() && panelRow(toolbar, kUbo));
  toolbar.panel()->hide();
  std::cout << "PASS features in the extensions panel: pin/unpin their toolbar buttons, open them" << std::endl;
}

// Settings > Extensions points to the extensions manager; no second list.
void checkSettingsRedirect(BrowserProfileService *profileService) {
  SettingsPage page(profileService, SettingsPage::Hooks{});
  page.resize(960, 700);
  page.show();
  page.setCategory(SettingsPage::Category::Extensions);
  QApplication::processEvents();
  auto *open = page.findChild<QPushButton *>(QStringLiteral("settings-extensions-open-manager"));
  CHECK(open && open->isVisible());
  CHECK(!page.findChild<QWidget *>(QStringLiteral("settings-extensions-list")));
  QList<QUrl> requested;
  QObject::connect(&page, &SettingsPage::navigateRequested, [&requested](const QUrl &url) { requested.append(url); });
  open->click();
  CHECK(requested == QList<QUrl>{QUrl(QStringLiteral("dalinira://extensions"))});
  std::cout << "PASS Settings > Extensions points to dalinira://extensions" << std::endl;
}

QByteArray redPng() {
  QImage image(16, 16, QImage::Format_ARGB32);
  image.fill(QColor(200, 0, 0));
  QByteArray png;
  QBuffer buffer(&png);
  buffer.open(QIODevice::WriteOnly);
  CHECK(image.save(&buffer, "PNG"));
  return png;
}

QFrame *pageRow(ExtensionsPage &page, const QString &id) {
  for (auto *row : page.findChildren<QFrame *>(QStringLiteral("settings-row")))
    if (row->property("extensionId").toString() == id && row->isVisibleTo(&page)) return row;
  return nullptr;
}

QAction *rowAction(QFrame *row, const char *name) {
  auto *more = row ? row->findChild<QToolButton *>(QStringLiteral("settings-more-btn")) : nullptr;
  return more && more->menu() ? more->menu()->findChild<QAction *>(QString::fromLatin1(name)) : nullptr;
}

bool shownText(QWidget *root, const QString &text) {
  for (auto *label : root->findChildren<QLabel *>())
    if (label->isVisibleTo(root) && label->text().contains(text)) return true;
  return false;
}

// The extensions manager: list, ⋯ menu, details (permissions, site access,
// signature, version, updates, private windows).
void checkExtensionsPage() {
  ExtensionRegistry registry;
  QJsonObject ubo = hostExtension(kUbo, "uBlock Origin");
  ubo.insert("icon", QString::fromLatin1(redPng().toBase64()));
  ubo.insert("description", "An efficient blocker.");
  ubo.insert("version", "1.76.4");
  ubo.insert("permissions", QJsonArray{"tabs", "storage"});
  ubo.insert("origins", QJsonArray{"<all_urls>"});
  ubo.insert("privateBrowsingAllowed", true);
  ubo.insert("canChangePrivateBrowsing", true);
  ubo.insert("autoUpdate", "on");
  QJsonObject other = hostExtension(kOther, "Other", false, false);
  other.insert("canToggle", false);
  other.insert("removable", false);
  other.insert("origins", QJsonArray{"*://*.example.com/*"});
  registry.updateFromHost({ubo, other});
  CHECK(registry.find(kUbo)->origins == QStringList{QStringLiteral("<all_urls>")});
  CHECK(registry.find(kUbo)->permissions == QStringList({QStringLiteral("tabs"), QStringLiteral("storage")}));
  CHECK(registry.find(kUbo)->privateBrowsingAllowed && registry.find(kUbo)->autoUpdate == QLatin1String("on"));

  QList<QPair<QString, QString>> managed;
  QStringList checked;
  bool confirmAnswer = false;
  ExtensionsPage::Hooks hooks;
  hooks.extensions = [&registry] { return registry.extensions(); };
  hooks.manage = [&managed](const QString &id, const QString &operation) { managed.append({id, operation}); };
  hooks.checkUpdate = [&checked](const QString &id) { checked.append(id); };
  hooks.confirm = [&confirmAnswer](QWidget *, const QString &, const QString &) { return confirmAnswer; };
  hooks.prepareInstall = [](const QString &, ExtensionsPage::HostCallback) {};
  ExtensionsPage page(std::move(hooks));
  page.resize(1000, 800);
  page.show();
  QApplication::processEvents();

  // One row each: own icon, name, version; the disabled one says so.
  QFrame *row = pageRow(page, kUbo);
  CHECK(row && pageRow(page, kOther));
  auto *icon = row->findChild<QLabel *>(QStringLiteral("extensions-page-icon"));
  CHECK(icon);
  const QImage shown = icon->pixmap().toImage();
  CHECK(!shown.isNull() && shown.pixelColor(shown.width() / 2, shown.height() / 2) == QColor(200, 0, 0));
  CHECK(shownText(row, QStringLiteral("uBlock Origin")) && shownText(row, QStringLiteral("1.76.4")) &&
        shownText(row, QStringLiteral("An efficient blocker.")));
  CHECK(shownText(pageRow(page, kOther), I18n::text(QStringLiteral("settings.extensions.status_disabled"))));

  // On/off switch.
  auto *toggle = row->findChild<QCheckBox *>(QStringLiteral("extensions-page-toggle"));
  CHECK(toggle && toggle->isChecked() && toggle->isEnabled());
  toggle->click();
  CHECK(managed.last() == qMakePair(kUbo, QStringLiteral("disable")));
  CHECK(!pageRow(page, kOther)->findChild<QCheckBox *>(QStringLiteral("extensions-page-toggle"))->isEnabled());

  // ⋯ menu: options, details, check for updates, remove (after confirming).
  QAction *options = rowAction(row, "extensions-page-menu-options");
  QAction *remove = rowAction(row, "extensions-page-menu-remove");
  QAction *check = rowAction(row, "extensions-page-menu-check-update");
  QAction *details = rowAction(row, "extensions-page-menu-details");
  CHECK(options && remove && check && details && options->isEnabled() && remove->isEnabled());
  CHECK(!rowAction(pageRow(page, kOther), "extensions-page-menu-options")->isEnabled());
  CHECK(!rowAction(pageRow(page, kOther), "extensions-page-menu-remove")->isEnabled());
  options->trigger();
  CHECK(managed.last() == qMakePair(kUbo, QStringLiteral("open_options")));
  check->trigger();
  CHECK(checked == QStringList{kUbo});
  const qsizetype before = managed.size();
  confirmAnswer = false;
  remove->trigger();
  CHECK(managed.size() == before);
  confirmAnswer = true;
  remove->trigger();
  CHECK(managed.last() == qMakePair(kUbo, QStringLiteral("uninstall")));

  // Details.
  details->trigger();
  QApplication::processEvents();
  CHECK(page.detailsId() == kUbo);
  auto *detailsHost = page.findChild<QWidget *>(QStringLiteral("extensions-page-details"));
  CHECK(detailsHost && detailsHost->isVisible());
  CHECK(shownText(detailsHost, QStringLiteral("1.76.4")) && shownText(detailsHost, kUbo));
  CHECK(shownText(detailsHost, I18n::text(QStringLiteral("extensions.details.signature_ok"))));
  CHECK(shownText(detailsHost, I18n::text(QStringLiteral("extensions.details.policy_ok"))));
  CHECK(shownText(detailsHost, I18n::text(QStringLiteral("extensions.permission.tabs"))));
  CHECK(shownText(detailsHost, QStringLiteral("storage")));  // listed by its own name
  CHECK(shownText(detailsHost, I18n::text(QStringLiteral("extensions.site_access.all"))));
  auto *privateToggle = detailsHost->findChild<QCheckBox *>(QStringLiteral("extensions-details-private"));
  CHECK(privateToggle && privateToggle->isChecked() && privateToggle->isEnabled());
  privateToggle->click();
  CHECK(managed.last() == qMakePair(kUbo, QStringLiteral("deny_private")));
  auto *updates = detailsHost->findChild<QComboBox *>(QStringLiteral("extensions-details-auto-update"));
  CHECK(updates && updates->currentData().toString() == QLatin1String("on"));
  emit updates->activated(updates->findData(QStringLiteral("off")));
  CHECK(managed.last() == qMakePair(kUbo, QStringLiteral("auto_update_off")));
  auto *detailsRemove = detailsHost->findChild<QPushButton *>(QStringLiteral("extensions-details-remove"));
  CHECK(detailsRemove && detailsRemove->isEnabled());

  // The other extension: no site-wide access, no private-window switch.
  page.showDetails(kOther);
  QApplication::processEvents();
  detailsHost = page.findChild<QWidget *>(QStringLiteral("extensions-page-details"));
  CHECK(page.detailsId() == kOther);
  CHECK(shownText(detailsHost, I18n::text(QStringLiteral("extensions.site_access.site")).arg(QStringLiteral("*.example.com"))));
  CHECK(shownText(detailsHost, I18n::text(QStringLiteral("extensions.details.permissions_none"))));
  CHECK(detailsHost->findChildren<QCheckBox *>(QStringLiteral("extensions-details-private")).size() == 1);
  CHECK(!detailsHost->findChild<QCheckBox *>(QStringLiteral("extensions-details-private"))->isEnabled());
  CHECK(!detailsHost->findChild<QPushButton *>(QStringLiteral("extensions-details-remove"))->isEnabled());

  // Removed while its details are open: back to the list.
  registry.updateFromHost({ubo});
  page.refresh();
  QApplication::processEvents();
  CHECK(page.detailsId().isEmpty() && pageRow(page, kUbo) && !pageRow(page, kOther));
  // Unknown id: the list.
  page.showDetails(QStringLiteral("missing@example.org"));
  CHECK(page.detailsId().isEmpty());

  // A private window: everything shown, nothing changes.
  ExtensionsPage::Hooks readOnlyHooks;
  readOnlyHooks.extensions = [&registry] { return registry.extensions(); };
  readOnlyHooks.manage = [&managed](const QString &id, const QString &operation) { managed.append({id, operation}); };
  readOnlyHooks.readOnly = true;
  ExtensionsPage readOnly(std::move(readOnlyHooks));
  readOnly.show();
  QApplication::processEvents();
  CHECK(!pageRow(readOnly, kUbo)->findChild<QCheckBox *>(QStringLiteral("extensions-page-toggle"))->isEnabled());
  CHECK(!rowAction(pageRow(readOnly, kUbo), "extensions-page-menu-remove")->isEnabled());
  auto *readOnlyInstall = readOnly.findChild<QAction *>(QStringLiteral("extensions-tools-install-file"));
  CHECK(readOnlyInstall && !readOnlyInstall->isEnabled());
  for (auto *button : readOnly.findChildren<QPushButton *>())
    if (!button->property("extensionsRecommendedAdd").toString().isEmpty()) CHECK(!button->isEnabled());
  std::cout << "PASS extensions manager: list, menu, details, permissions, site access, updates, private windows" << std::endl;
}

// The about:addons layout: DaliNira's icon and "Add-ons" at the top of the
// sidebar, Recommendations / Extensions / Themes, the Settings and Support
// links, Enabled and Disabled sections, the tools menu, the recommended
// (tested, not installed) extensions and Themes.
void checkExtensionsPageLayout() {
  ExtensionRegistry registry;
  QJsonObject ubo = hostExtension(kUbo, "uBlock Origin");
  ubo.insert("autoUpdate", "on");
  QJsonObject other = hostExtension(kOther, "Other", false, false);
  registry.updateFromHost({ubo, other});
  QList<QPair<QString, QString>> managed;
  QList<QUrl> opened;
  QStringList settingsOpened;
  int checkAll = 0;
  bool autoUpdate = true;
  QList<bool> autoUpdateSet;
  ExtensionsPage::Hooks hooks;
  hooks.extensions = [&registry] { return registry.extensions(); };
  hooks.manage = [&managed](const QString &id, const QString &operation) { managed.append({id, operation}); };
  hooks.openAmo = [&opened](const QUrl &url) { opened.append(url); };
  hooks.checkAllUpdates = [&checkAll] { ++checkAll; };
  hooks.autoUpdate = [&autoUpdate] { return autoUpdate; };
  hooks.setAutoUpdate = [&autoUpdate, &autoUpdateSet](bool enabled) {
    autoUpdate = enabled;
    autoUpdateSet.append(enabled);
  };
  hooks.openSettings = [&settingsOpened](const QString &section) { settingsOpened.append(section); };
  QStringList themesApplied;
  QStringList modesSet;
  hooks.applyTheme = [&themesApplied](const QString &id) { themesApplied.append(id); };
  hooks.setAppearanceMode = [&modesSet](const QString &mode) { modesSet.append(mode); };
  hooks.prepareInstall = [](const QString &, ExtensionsPage::HostCallback) {};
  ExtensionsPage page(std::move(hooks));
  page.resize(1100, 800);
  page.show();
  QApplication::processEvents();

  // The sidebar: the icon and "Add-ons", three categories (Extensions
  // selected), the two links.
  auto *brandIcon = page.findChild<QLabel *>(QStringLiteral("extensions-page-brand-icon"));
  CHECK(brandIcon && brandIcon->isVisibleTo(&page));
  CHECK(shownText(&page, I18n::text(QStringLiteral("extensions.page.nav_title"))));
  auto *sidebar = page.findChild<QListWidget *>(QStringLiteral("settings-sidebar"));
  CHECK(sidebar && sidebar->count() == 3);
  CHECK(sidebar->item(0)->data(Qt::UserRole).toString() == QLatin1String("recommendations") &&
        sidebar->item(1)->data(Qt::UserRole).toString() == QLatin1String("extensions") &&
        sidebar->item(2)->data(Qt::UserRole).toString() == QLatin1String("themes"));
  CHECK(sidebar->currentRow() == 1);
  QPushButton *settingsLink = nullptr;
  QPushButton *supportLink = nullptr;
  for (auto *button : page.findChildren<QPushButton *>()) {
    if (button->property("extensionsSettingsLink").toBool()) settingsLink = button;
    if (button->property("extensionsSupportLink").toBool()) supportLink = button;
  }
  CHECK(settingsLink && supportLink && settingsLink->isEnabled() && supportLink->isEnabled());
  settingsLink->click();
  CHECK(settingsOpened == QStringList{QString()});
  supportLink->click();
  CHECK(opened.size() == 1 && opened.last() == ExtensionsPage::supportUrl());

  // "Manage your extensions": Enabled holds uBO, Disabled the other one.
  CHECK(shownText(&page, I18n::text(QStringLiteral("extensions.page.heading"))));
  QFrame *enabledCard = nullptr;
  QFrame *disabledCard = nullptr;
  QWidget *recommendedCard = nullptr;
  for (auto *card : page.findChildren<QFrame *>(QStringLiteral("settings-card"))) {
    if (!card->isVisibleTo(&page)) continue;
    if (card->property("extensionsSection").toString() == QLatin1String("enabled")) enabledCard = card;
    if (card->property("extensionsSection").toString() == QLatin1String("disabled")) disabledCard = card;
  }
  for (auto *section : page.findChildren<QWidget *>())
    if (section->isVisibleTo(&page) && section->property("extensionsRecommendedCard").toBool()) recommendedCard = section;
  CHECK(enabledCard && disabledCard && recommendedCard);
  const auto rowIn = [](QFrame *card, const QString &id) {
    for (auto *row : card->findChildren<QFrame *>(QStringLiteral("settings-row")))
      if (row->property("extensionId").toString() == id) return true;
    return false;
  };
  CHECK(rowIn(enabledCard, kUbo) && !rowIn(enabledCard, kOther));
  CHECK(rowIn(disabledCard, kOther) && !rowIn(disabledCard, kUbo));

  // Recommended: the tested extensions not installed (uBO is), each with
  // "Add to DaliNira" opening its addons.mozilla.org page.
  QStringList recommendedIds;
  for (auto *row : recommendedCard->findChildren<QFrame *>(QStringLiteral("settings-card")))
    if (!row->property("recommendedId").toString().isEmpty()) recommendedIds.append(row->property("recommendedId").toString());
  CHECK(recommendedIds.size() == ExtensionsPage::recommendations().size() - 1 && !recommendedIds.contains(kUbo) &&
        recommendedIds.contains(QStringLiteral("addon@darkreader.org")));
  for (const auto &recommendation : ExtensionsPage::recommendations()) {
    CHECK(!I18n::text(recommendation.descriptionKey).isEmpty() &&
          I18n::text(recommendation.descriptionKey) != recommendation.descriptionKey);
    // Its own icon, built in (never fetched).
    QImage icon;
    CHECK(icon.loadFromData(ExtensionsPage::recommendationIcon(recommendation), "PNG") && icon.width() == 64);
    CHECK(!recommendation.author.isEmpty());
  }
  {
    // The row shows that icon, not the generic puzzle piece.
    QLabel *darkIcon = nullptr;
    QFrame *darkCard = nullptr;
    for (auto *row : recommendedCard->findChildren<QFrame *>(QStringLiteral("settings-card")))
      if (row->property("recommendedId").toString() == QLatin1String("addon@darkreader.org")) darkCard = row;
    if (darkCard) darkIcon = darkCard->findChild<QLabel *>(QStringLiteral("extensions-page-icon"));
    // Name and author link to its addons.mozilla.org page; its rating and
    // users as addons.mozilla.org showed them.
    QLabel *name = nullptr;
    QLabel *author = nullptr;
    QLabel *users = nullptr;
    for (auto *label : darkCard ? darkCard->findChildren<QLabel *>() : QList<QLabel *>{}) {
      if (label->property("extensionsRecommendedName").toBool()) name = label;
      if (label->property("extensionsRecommendedAuthor").toBool()) author = label;
      if (label->property("extensionsRecommendedUsers").toInt() > 0) users = label;
    }
    CHECK(name && author && users && name->text().contains(QStringLiteral("<a ")) &&
          author->text().contains(QStringLiteral("Dark Reader Ltd")) && author->text().contains(QStringLiteral("<a ")));
    CHECK(users->property("extensionsRecommendedUsers").toInt() == ExtensionsPage::recommendations().at(2).users);
    auto *stars = darkCard->findChild<QWidget *>(QStringLiteral("extensions-rating"));
    CHECK(stars && qAbs(stars->property("rating").toDouble() - ExtensionsPage::recommendations().at(2).rating) < 0.001 &&
          !stars->toolTip().isEmpty());
    const qsizetype before = opened.size();
    QMetaObject::invokeMethod(name, "linkActivated", Q_ARG(QString, QStringLiteral("amo")));
    QMetaObject::invokeMethod(author, "linkActivated", Q_ARG(QString, QStringLiteral("amo")));
    CHECK(opened.size() == before + 2 && opened.last().path().endsWith(QStringLiteral("/firefox/addon/darkreader/")) &&
          opened.at(before) == opened.last());
    opened.remove(before, 2);
    for (const auto &recommendation : ExtensionsPage::recommendations())
      CHECK(recommendation.rating > 0 && recommendation.rating <= 5 && recommendation.ratingCount > 0 && recommendation.users > 0);
    // Same size, same scaling as the page: the same picture.
    QPixmap own;
    own.loadFromData(ExtensionsPage::recommendationIcon(ExtensionsPage::recommendations().at(2)), "PNG");
    const QImage shownIcon = darkIcon ? darkIcon->pixmap().toImage() : QImage();
    const QImage expected = own.scaled(shownIcon.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation).toImage();
    CHECK(!shownIcon.isNull() && shownIcon.convertToFormat(QImage::Format_ARGB32) ==
                                     expected.convertToFormat(QImage::Format_ARGB32));
  }
  QPushButton *addDarkReader = nullptr;
  for (auto *button : recommendedCard->findChildren<QPushButton *>())
    if (button->property("extensionsRecommendedAdd").toString() == QLatin1String("darkreader")) addDarkReader = button;
  CHECK(addDarkReader && addDarkReader->isEnabled());
  addDarkReader->click();
  CHECK(opened.size() == 2 && opened.last().host() == QLatin1String("addons.mozilla.org") &&
        opened.last().path().endsWith(QStringLiteral("/firefox/addon/darkreader/")));
  // "Explore extensions" at the bottom: addons.mozilla.org's home page.
  {
    QPushButton *explore = nullptr;
    for (auto *button : page.findChildren<QPushButton *>())
      if (button->property("extensionsExplore").toBool() && button->isVisibleTo(&page)) explore = button;
    CHECK(explore && explore->isEnabled());
    explore->click();
    CHECK(opened.last() == ExtensionsPage::amoHomeUrl(dalinira::i18n::LanguageManager::instance().activeLanguageCode()));
    opened.removeLast();
    CHECK(ExtensionsPage::amoHomeUrl(QStringLiteral("tr")) == QUrl(QStringLiteral("https://addons.mozilla.org/tr/firefox/")));
  }
  CHECK(ExtensionsPage::amoAddonUrl(QStringLiteral("darkreader"), QStringLiteral("tr")) ==
        QUrl(QStringLiteral("https://addons.mozilla.org/tr/firefox/addon/darkreader/")));
  // Not a slug: AMO's extensions home, never a path of its own.
  CHECK(ExtensionsPage::amoAddonUrl(QStringLiteral("../x?y"), QStringLiteral("en")) ==
        QUrl(QStringLiteral("https://addons.mozilla.org/en-US/firefox/extensions/")));

  // The tools menu.
  auto *tools = page.findChild<QToolButton *>(QStringLiteral("settings-chevron-btn"));
  CHECK(tools && tools->property("extensionsTools").toBool() && tools->menu());
  const auto toolAction = [&page](const char *name) {
    return page.findChild<QAction *>(QString::fromLatin1(name));
  };
  QAction *checkUpdates = toolAction("extensions-tools-check-updates");
  QAction *install = toolAction("extensions-tools-install-file");
  QAction *auto_ = toolAction("extensions-tools-auto-update");
  QAction *reset = toolAction("extensions-tools-reset-auto-update");
  QAction *shortcuts = toolAction("extensions-tools-shortcuts");
  CHECK(checkUpdates && install && auto_ && reset && shortcuts);
  CHECK(checkUpdates->isEnabled() && install->isEnabled() && auto_->isEnabled() && reset->isEnabled());
  CHECK(!shortcuts->isEnabled() && !shortcuts->toolTip().isEmpty());
  checkUpdates->trigger();
  CHECK(checkAll == 1);
  CHECK(auto_->isCheckable() && auto_->isChecked());
  auto_->trigger();
  CHECK(autoUpdateSet == QList<bool>{false} && !auto_->isChecked());
  auto_->trigger();
  CHECK(autoUpdateSet == QList<bool>({false, true}) && auto_->isChecked());
  // Reset: every extension not on the default goes back to it.
  managed.clear();
  reset->trigger();
  CHECK(managed == (QList<QPair<QString, QString>>{{kUbo, QStringLiteral("auto_update_default")}}));

  // Recommendations and Themes.
  sidebar->itemClicked(sidebar->item(0));
  QApplication::processEvents();
  CHECK(sidebar->currentRow() == 0);
  auto *recommendations = page.findChild<QWidget *>(QStringLiteral("extensions-page-recommendations"));
  CHECK(recommendations && recommendations->isVisibleTo(&page));
  CHECK(shownText(recommendations, I18n::text(QStringLiteral("extensions.page.personalize_heading"))) ||
        shownText(&page, I18n::text(QStringLiteral("extensions.page.personalize_heading"))));
  {
    // A notice (not personalised), a card per missing extension (author,
    // Add), two DaliNira themes among them.
    int extensionCards = 0;
    int themeCards = 0;
    bool notice = false;
    for (auto *card : recommendations->findChildren<QFrame *>(QStringLiteral("settings-card"))) {
      if (!card->isVisibleTo(&page)) continue;
      if (!card->property("recommendedId").toString().isEmpty()) ++extensionCards;
      if (!card->property("extensionsThemeId").toString().isEmpty()) ++themeCards;
      notice = notice || card->property("extensionsRecommendationsNotice").toBool();
    }
    CHECK(notice && extensionCards == ExtensionsPage::recommendations().size() - 1 && themeCards == 2);
    // The author is a link (rich text): its name is shown.
    CHECK(shownText(recommendations, QStringLiteral("Dark Reader Ltd</a>")));
    QPushButton *applyRecommended = nullptr;
    for (auto *button : recommendations->findChildren<QPushButton *>())
      if (!button->property("extensionsApplyTheme").toString().isEmpty()) applyRecommended = button;
    CHECK(applyRecommended && applyRecommended->isEnabled());
    applyRecommended->click();
    CHECK(themesApplied == QStringList{applyRecommended->property("extensionsApplyTheme").toString()});
    QApplication::processEvents();
  }
  sidebar->itemClicked(sidebar->item(2));
  QApplication::processEvents();
  auto *themes = page.findChild<QWidget *>(QStringLiteral("extensions-page-themes"));
  CHECK(themes && themes->isVisibleTo(&page) && sidebar->currentRow() == 2);
  {
    // Light / dark / device.
    auto *dark = themes->findChild<QToolButton *>(QStringLiteral("extensions-theme-mode-dark"));
    CHECK(dark && dark->isEnabled() && themes->findChild<QToolButton *>(QStringLiteral("extensions-theme-mode-light")) &&
          themes->findChild<QToolButton *>(QStringLiteral("extensions-theme-mode-system")));
    dark->click();
    CHECK(modesSet == QStringList{QStringLiteral("dark")});
    QApplication::processEvents();
    // Enabled: the theme in use; DaliNira's themes: six, then all of them.
    const auto galleryThemes = [themes, &page] {
      QFrame *gallery = nullptr;
      for (auto *card : themes->findChildren<QFrame *>(QStringLiteral("settings-card")))
        if (card->property("extensionsThemeGallery").toBool() && card->isVisibleTo(&page)) gallery = card;
      int count = 0;
      for (auto *card : gallery ? gallery->findChildren<QFrame *>(QStringLiteral("settings-card")) : QList<QFrame *>{})
        if (!card->property("extensionsThemeId").toString().isEmpty()) ++count;
      return std::make_pair(gallery, count);
    };
    bool enabledTheme = false;
    // The rebuild runs queued; its new widgets show on the next pass.
    QApplication::processEvents();
    for (auto *card : themes->findChildren<QFrame *>(QStringLiteral("settings-card"))) {
      enabledTheme = enabledTheme || (card->isVisibleTo(&page) && card->property("extensionsEnabledTheme").toBool() &&
                                      card->property("extensionsThemeId").toString() == dalinira::theme::activeThemeId());
    }
    CHECK(enabledTheme);
    auto [gallery, count] = galleryThemes();
    CHECK(gallery && count == 6);
    QPushButton *more = nullptr;
    QPushButton *apply = nullptr;
    for (auto *button : gallery->findChildren<QPushButton *>()) {
      if (button->property("extensionsThemesMore").toBool()) more = button;
      if (!apply && !button->property("extensionsApplyTheme").toString().isEmpty()) apply = button;
    }
    CHECK(more && apply);
    apply->click();
    CHECK(themesApplied.last() == apply->property("extensionsApplyTheme").toString());
    QApplication::processEvents();
    QApplication::processEvents();
    CHECK(galleryThemes().first);
    for (auto *button : galleryThemes().first->findChildren<QPushButton *>())
      if (button->property("extensionsThemesMore").toBool()) more = button;
    more->click();
    QApplication::processEvents();
    QApplication::processEvents();
    CHECK(galleryThemes().second == int(dalinira::theme::builtinThemes().size()));
  }
  QPushButton *appearance = nullptr;
  for (auto *button : themes->findChildren<QPushButton *>())
    if (button->property("extensionsOpenAppearance").toBool()) appearance = button;
  CHECK(appearance && appearance->isEnabled());
  appearance->click();
  CHECK(settingsOpened.last() == QLatin1String("appearance"));
  // Details keep Extensions selected; the list again.
  page.showDetails(kUbo);
  CHECK(sidebar->currentRow() == 1 && page.detailsId() == kUbo);
  sidebar->itemClicked(sidebar->item(1));
  CHECK(page.detailsId().isEmpty() && pageRow(page, kUbo));

  // Everything recommended installed: the Recommendations view says so.
  QJsonArray all;
  for (const auto &recommendation : ExtensionsPage::recommendations())
    all.append(hostExtension(recommendation.id, recommendation.name));
  registry.updateFromHost(all);
  page.refresh();
  QApplication::processEvents();
  auto *listHost = page.findChild<QWidget *>(QStringLiteral("extensions-page-list"));
  for (auto *section : listHost->findChildren<QWidget *>())
    CHECK(!section->property("extensionsRecommendedCard").toBool());
  page.showRecommendations();
  QApplication::processEvents();
  CHECK(shownText(recommendations, I18n::text(QStringLiteral("extensions.page.recommended_all_installed"))));
  std::cout << "PASS extensions manager layout: sidebar, links, sections, tools menu, recommendations, themes" << std::endl;
}

// Firefox themes: DaliNira's palette from a theme's own colors, the worn
// theme stored and deciding light or dark, the Themes view's installed
// Firefox themes (enable, disable, remove), the theme install dialog.
// The zlib stream (IDAT payloads) of `image` saved as PNG.
QByteArray pngImageData(const QImage &image, QByteArray *ihdr = nullptr) {
  QByteArray png;
  QBuffer buffer(&png);
  buffer.open(QIODevice::WriteOnly);
  image.convertToFormat(QImage::Format_ARGB32).save(&buffer, "PNG");
  QByteArray data;
  for (qsizetype pos = 8; pos + 12 <= png.size();) {
    const quint32 length = (quint32(quint8(png[pos])) << 24) | (quint32(quint8(png[pos + 1])) << 16) |
                           (quint32(quint8(png[pos + 2])) << 8) | quint32(quint8(png[pos + 3]));
    const QByteArray type = png.mid(pos + 4, 4);
    if (type == "IDAT") data += png.mid(pos + 8, length);
    if (type == "IHDR" && ihdr) *ihdr = png.mid(pos + 8, length);
    pos += 12 + length;
  }
  return data;
}

QByteArray u32(quint32 v) {
  return QByteArray(1, char(v >> 24)) + char(v >> 16) + char(v >> 8) + char(v);
}

QByteArray u16(quint16 v) { return QByteArray(1, char(v >> 8)) + char(v); }

QByteArray frameControl(quint32 seq, quint32 w, quint32 h, quint32 x, quint32 y, quint16 num, quint16 den,
                        char dispose, char blend) {
  return u32(seq) + u32(w) + u32(h) + u32(x) + u32(y) + u16(num) + u16(den) + QByteArray(1, dispose) +
         QByteArray(1, blend);
}

// A 4x2 APNG: red (50 ms, cleared after), then green over its right half
// (no delay given: 100 ms, as browsers play it). secondX moves frame 2.
QByteArray buildApng(quint32 plays = 0, quint32 secondX = 2) {
  using dalinira::theme::pngChunk;
  QImage red(4, 2, QImage::Format_ARGB32);
  red.fill(QColor(255, 0, 0));
  QImage green(2, 2, QImage::Format_ARGB32);
  green.fill(QColor(0, 255, 0));
  QByteArray ihdr;
  const QByteArray first = pngImageData(red, &ihdr);
  const QByteArray second = pngImageData(green);
  QByteArray out("\x89PNG\r\n\x1a\n", 8);
  out += pngChunk("IHDR", ihdr);
  out += pngChunk("acTL", u32(2) + u32(plays));
  out += pngChunk("fcTL", frameControl(0, 4, 2, 0, 0, 5, 100, 1, 0));
  out += pngChunk("IDAT", first);
  out += pngChunk("fcTL", frameControl(1, 2, 2, secondX, 0, 0, 0, 0, 1));
  out += pngChunk("fdAT", u32(2) + second);
  out += pngChunk("IEND", QByteArray());
  return out;
}

void checkThemeArt() {
  using namespace dalinira::theme;
  // APNG: each frame decoded by Qt's PNG reader, composited on the canvas.
  const QByteArray apng = buildApng();
  AnimatedImage image = decodeApng(apng);
  CHECK(image.frames.size() == 2 && image.size() == QSize(4, 2) && image.plays == 0);
  CHECK(image.delays == (QList<int>{50, 100}));
  CHECK(image.frames[0].pixelColor(0, 0) == QColor(255, 0, 0) && image.frames[0].pixelColor(3, 1) == QColor(255, 0, 0));
  CHECK(image.frames[1].pixelColor(0, 0).alpha() == 0);  // the red frame was cleared
  CHECK(image.frames[1].pixelColor(3, 1) == QColor(0, 255, 0));
  CHECK(decodeThemeImage(apng).frames.size() == 2);
  // Limits: decoded bytes (frames past it dropped), canvas size, frames
  // outside the canvas; anything that is not an image.
  CHECK(decodeApng(apng, 4 * 2 * 4).frames.size() == 1);
  QByteArray huge = apng;
  huge.replace(16, 4, u32(5000));
  CHECK(decodeApng(huge).isNull() && decodeThemeImage(huge).isNull());
  CHECK(decodeApng(buildApng(0, 3)).frames.size() == 1);
  CHECK(decodeApng(apng.left(40)).isNull());
  CHECK(decodeThemeImage(QByteArray("<svg xmlns=\"http://www.w3.org/2000/svg\"/>")).isNull());
  CHECK(decodeThemeImage(QByteArray()).isNull());
  // A plain PNG is one frame, not an APNG.
  QByteArray plain;
  {
    QBuffer buffer(&plain);
    buffer.open(QIODevice::WriteOnly);
    QImage blue(3, 3, QImage::Format_ARGB32);
    blue.fill(QColor(0, 0, 255));
    blue.save(&buffer, "PNG");
  }
  CHECK(decodeApng(plain).isNull());
  image = decodeThemeImage(plain);
  CHECK(image.frames.size() == 1 && !image.isAnimated() && image.frames[0].pixelColor(1, 1) == QColor(0, 0, 255));
  // GIF (Qt's reader) when the plugin is there.
  if (QImageReader::supportedImageFormats().contains("gif")) {
    QByteArray gif;
    QBuffer buffer(&gif);
    buffer.open(QIODevice::WriteOnly);
    if (QImage(2, 2, QImage::Format_RGB32).save(&buffer, "GIF")) CHECK(decodeThemeImage(gif).frames.size() == 1);
  }

  // Alignment words (CSS background-position).
  CHECK(ThemeArtLayer::parseAlignment(QStringLiteral("right top")) == (Qt::AlignRight | Qt::AlignTop));
  CHECK(ThemeArtLayer::parseAlignment(QStringLiteral("bottom")) == (Qt::AlignHCenter | Qt::AlignBottom));
  CHECK(ThemeArtLayer::parseAlignment(QStringLiteral("left")) == (Qt::AlignLeft | Qt::AlignVCenter));

  // The animation: frame delays, then loops; a finite one stops on its
  // last frame.
  ThemeArt &art = ThemeArt::instance();
  ThemeArtLayer endless;
  endless.image = decodeApng(apng);
  ThemeArtLayer once;
  once.image = decodeApng(buildApng(1));
  CHECK(once.image.plays == 1);
  int changed = 0;
  const auto connection = QObject::connect(&art, &ThemeArt::changed, [&changed] { ++changed; });
  art.setPendingKey(QStringLiteral("stars@example.org|1.0"));
  art.setLayers(QStringLiteral("stars@example.org|1.0"), {endless, once});
  CHECK(changed == 1 && art.pendingKey().isEmpty() && art.key() == QLatin1String("stars@example.org|1.0"));
  CHECK(art.frameIndexes() == (QList<int>{0, 0}));
  art.advance(49);
  CHECK(art.frameIndexes() == (QList<int>{0, 0}));
  art.advance(1);
  CHECK(art.frameIndexes() == (QList<int>{1, 1}));
  art.advance(100);
  CHECK(art.frameIndexes() == (QList<int>{0, 1}));
  art.advance(3600000);
  CHECK(art.frameIndexes().at(1) == 1);

  // Painting: laid into the header by alignment, repeated by tiling,
  // clipped to it.
  ThemeArtLayer right;
  right.image = decodeThemeImage(plain);  // 3x3 blue
  right.alignment = Qt::AlignRight | Qt::AlignTop;
  art.setLayers(QStringLiteral("paint"), {right});
  QImage target(10, 5, QImage::Format_ARGB32_Premultiplied);
  target.fill(Qt::transparent);
  {
    QPainter painter(&target);
    art.paint(painter, QRect(0, 0, 10, 4));
  }
  CHECK(target.pixelColor(9, 0) == QColor(0, 0, 255) && target.pixelColor(7, 2) == QColor(0, 0, 255));
  CHECK(target.pixelColor(6, 0).alpha() == 0 && target.pixelColor(9, 3).alpha() == 0);
  right.alignment = Qt::AlignLeft | Qt::AlignBottom;
  right.repeatX = true;
  art.setLayers(QStringLiteral("paint"), {right});
  target.fill(Qt::transparent);
  {
    QPainter painter(&target);
    art.paint(painter, QRect(0, 0, 10, 4));
  }
  CHECK(target.pixelColor(0, 3) == QColor(0, 0, 255) && target.pixelColor(9, 1) == QColor(0, 0, 255));
  CHECK(target.pixelColor(5, 0).alpha() == 0 && target.pixelColor(5, 4).alpha() == 0);

  // The host's export, read strictly: 32-hex plain files only, removed once
  // read; the header image over the additional backgrounds.
  QTemporaryDir dir;
  CHECK(dir.isValid());
  const auto write = [&dir](const QString &name, const QByteArray &bytes) {
    QFile file(dir.filePath(name));
    CHECK(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size());
  };
  const QString frameFile(32, QLatin1Char('a'));
  const QString extraFile(32, QLatin1Char('b'));
  const QString linkFile(32, QLatin1Char('c'));
  write(frameFile, apng);
  write(extraFile, plain);
  write(QStringLiteral("outside.png"), plain);
  CHECK(QFile::link(dir.filePath(QStringLiteral("outside.png")), dir.filePath(linkFile)));
  const QJsonArray images{
      QJsonObject{{"file", frameFile}, {"role", "frame"}, {"alignment", "right top"}, {"tiling", "no-repeat"}},
      QJsonObject{{"file", linkFile}, {"role", "additional"}, {"alignment", "left top"}, {"tiling", "repeat"}},
      QJsonObject{{"file", "../outside.png"}, {"role", "additional"}, {"alignment", "left"}, {"tiling", "repeat"}},
      QJsonObject{{"file", extraFile}, {"role", "additional"}, {"alignment", "nowhere"}, {"tiling", "repeat-y"}}};
  const QList<ThemeArtLayer> layers = loadThemeArt(dir.path(), images);
  CHECK(layers.size() == 2);
  CHECK(!layers[0].image.isAnimated() && layers[0].repeatY && !layers[0].repeatX &&
        layers[0].alignment == (Qt::AlignRight | Qt::AlignTop));
  CHECK(layers[1].image.isAnimated() && !layers[1].repeatX && layers[1].alignment == (Qt::AlignRight | Qt::AlignTop));
  CHECK(!QFile::exists(dir.filePath(frameFile)) && !QFile::exists(dir.filePath(extraFile)));
  CHECK(QFile::exists(dir.filePath(QStringLiteral("outside.png"))));
  CHECK(loadThemeArt(QString(), images).isEmpty());
  art.clear();
  CHECK(art.isEmpty() && art.key().isEmpty());
  QObject::disconnect(connection);

  // Translucent theme colors: kept as given, laid over what they cover in
  // the (opaque) palette.
  FirefoxTheme glass{QStringLiteral("glass@example.org"), QStringLiteral("Glass"), QStringLiteral("dark"),
                     {{QStringLiteral("frame"), QStringLiteral("#000000")},
                      {QStringLiteral("toolbar"), QStringLiteral("#ffffff80")},
                      {QStringLiteral("toolbar_field"), QStringLiteral("#00000080")}}};
  CHECK(glass.color("toolbar").alpha() == 128 && glass.color("toolbar").red() == 255);
  const auto palette = resolveFirefoxTheme(glass);
  CHECK(palette.toolbarBg.alpha() == 255 && std::abs(palette.toolbarBg.red() - 128) <= 1);
  CHECK(palette.omniboxBg.alpha() == 255 && std::abs(palette.omniboxBg.red() - 64) <= 1);
  CHECK(setActiveFirefoxTheme(glass));
  CHECK(activeFirefoxTheme() && activeFirefoxTheme()->colors.value(QStringLiteral("toolbar")) == QLatin1String("#ffffff80"));
  clearActiveFirefoxTheme();
  syncFirefoxThemeAppearance();
}

void checkFirefoxThemes() {
  using dalinira::theme::FirefoxTheme;
  // The palette: Firefox's keys on DaliNira's chrome, exactly.
  FirefoxTheme purple{QStringLiteral("purple@example.org"), QStringLiteral("Purple starfield"), QStringLiteral("dark"),
                      {{QStringLiteral("frame"), QStringLiteral("#1e0b3a")},
                       {QStringLiteral("toolbar"), QStringLiteral("#281450")},
                       {QStringLiteral("toolbar_field"), QStringLiteral("#120624")},
                       {QStringLiteral("toolbar_text"), QStringLiteral("#f0e6ff")},
                       {QStringLiteral("tab_line"), QStringLiteral("#c58cff")},
                       {QStringLiteral("tab_selected"), QStringLiteral("#3a1f6e")}}};
  auto palette = dalinira::theme::resolveFirefoxTheme(purple);
  CHECK(!palette.isDefault && !palette.isLight && palette.category == QLatin1String("firefox"));
  CHECK(palette.windowBg == QColor(QStringLiteral("#1e0b3a")) && palette.toolbarBg == QColor(QStringLiteral("#281450")) &&
        palette.omniboxBg == QColor(QStringLiteral("#120624")) && palette.text == QColor(QStringLiteral("#f0e6ff")) &&
        palette.accent == QColor(QStringLiteral("#c58cff")) && palette.activeTabBg == QColor(QStringLiteral("#3a1f6e")));
  CHECK(dalinira::theme::contrastRatio(palette.text, palette.toolbarBg) >= 4.5);
  // Unreadable text and an invisible accent are made readable; light or
  // dark from the toolbar when the theme names no scheme.
  FirefoxTheme pale{QStringLiteral("pale@example.org"), QStringLiteral("Pale"), {},
                    {{QStringLiteral("toolbar"), QStringLiteral("#f4f4f4")},
                     {QStringLiteral("toolbar_text"), QStringLiteral("#f0f0f0")},
                     {QStringLiteral("tab_line"), QStringLiteral("#fafafa")}}};
  CHECK(pale.isLight() == std::optional<bool>(true));
  palette = dalinira::theme::resolveFirefoxTheme(pale);
  CHECK(palette.isLight && dalinira::theme::contrastRatio(palette.text, palette.toolbarBg) >= 4.5 &&
        dalinira::theme::contrastRatio(palette.accent, palette.toolbarBg) >= 3.0);
  CHECK(purple.isLight() == std::optional<bool>(false));
  const FirefoxTheme colorless{QStringLiteral("x@y"), QStringLiteral("X"), {}, {}};
  CHECK(!colorless.isLight());
  // Stored: it is the chrome theme and decides dark; cleared: DaliNira's again.
  CHECK(!dalinira::theme::activeFirefoxTheme());
  CHECK(dalinira::theme::setActiveFirefoxTheme(purple) && !dalinira::theme::setActiveFirefoxTheme(purple));
  CHECK(dalinira::theme::activeFirefoxTheme() == purple);
  dalinira::theme::syncFirefoxThemeAppearance();
  CHECK(dalinira::layout::appearanceSchemeOverride() == std::optional<bool>(true));
  CHECK(dalinira::layout::isDarkAppearance(dalinira::layout::AppearanceTheme::Light));
  CHECK(dalinira::theme::resolveActiveTheme(true).id == QLatin1String("firefox:purple@example.org"));
  // The New Tab page gets the Firefox colors under a DaliNira theme's
  // identity: its host validator knows only those ids and categories (a
  // "firefox:" id once blanked the New Tab page).
  {
    const QJsonObject active = dalinira::theme::buildNewTabThemesPayload(false).value(QStringLiteral("active")).toObject();
    static const QRegularExpression newTabThemeId(QStringLiteral("^[a-z0-9-]{1,48}$"));
    CHECK(newTabThemeId.match(active.value(QStringLiteral("id")).toString()).hasMatch());
    CHECK(active.value(QStringLiteral("id")).toString() == dalinira::theme::activeThemeId());
    CHECK((QStringList{QStringLiteral("classic"), QStringLiteral("colorful"), QStringLiteral("gradient"), QStringLiteral("custom")})
              .contains(active.value(QStringLiteral("category")).toString()));
    CHECK(active.value(QStringLiteral("background")).toString() == QLatin1String("#1e0b3a"));
  }
  // A tampered setting is not believed.
  {
    QSettings settings;
    settings.setValue(QStringLiteral("appearance/firefoxTheme"),
                      QByteArray(R"({"id":"t@x","name":"T","colors":{"frame":"red","toolbar":"#00ff00","Bad":"#000000"}})"));
  }
  const auto tampered = dalinira::theme::activeFirefoxTheme();
  CHECK(tampered && tampered->colors.size() == 1 && tampered->colors.value(QStringLiteral("toolbar")) == QLatin1String("#00ff00"));
  CHECK(dalinira::theme::clearActiveFirefoxTheme() && !dalinira::theme::clearActiveFirefoxTheme());
  dalinira::theme::syncFirefoxThemeAppearance();
  CHECK(!dalinira::layout::appearanceSchemeOverride() && !dalinira::layout::isDarkAppearance(dalinira::layout::AppearanceTheme::Light));
  CHECK(dalinira::theme::resolveActiveTheme(true).id == dalinira::theme::activeThemeId());

  // The Themes view: the worn Firefox theme is the enabled one; installed
  // themes switch on, off and are removed through the host.
  ExtensionRegistry registry;
  const auto hostTheme = [](const char *id, const char *name, bool active, bool hasImage) {
    return QJsonObject{{"id", id}, {"name", name}, {"version", "1.0"}, {"description", ""}, {"active", active},
                       {"userDisabled", !active}, {"signedVerified", true}, {"removable", true},
                       {"colors", QJsonObject{{"frame", "#1e0b3a"}, {"toolbar", "#281450"}}},
                       {"colorScheme", "dark"}, {"hasImage", hasImage}};
  };
  registry.updateThemesFromHost(QJsonArray{hostTheme("purple@example.org", "Purple starfield", true, true),
                                           hostTheme("plain@example.org", "Plain", false, false)});
  QList<QPair<QString, QString>> managed;
  QList<QUrl> opened;
  bool confirmAnswer = false;
  ExtensionsPage::Hooks hooks;
  hooks.extensions = [] { return QList<dalinira::engine::ExtensionInfo>{}; };
  hooks.firefoxThemes = [&registry] { return registry.themes(); };
  hooks.manage = [&managed](const QString &id, const QString &operation) { managed.append({id, operation}); };
  hooks.openAmo = [&opened](const QUrl &url) { opened.append(url); };
  hooks.confirm = [&confirmAnswer](QWidget *, const QString &, const QString &) { return confirmAnswer; };
  hooks.applyTheme = [](const QString &) {};
  ExtensionsPage page(std::move(hooks));
  page.resize(1100, 800);
  page.show();
  page.showThemes();
  QApplication::processEvents();
  QApplication::processEvents();
  auto *themes = page.findChild<QWidget *>(QStringLiteral("extensions-page-themes"));
  CHECK(themes && themes->isVisibleTo(&page));
  QFrame *enabled = nullptr;
  int activeBadges = 0;
  for (auto *card : themes->findChildren<QFrame *>(QStringLiteral("settings-card")))
    if (card->property("extensionsEnabledTheme").toBool()) enabled = card;
  for (auto *label : themes->findChildren<QLabel *>())
    if (label->property("extensionsThemeActive").toBool() && label->isVisibleTo(&page)) ++activeBadges;
  CHECK(enabled && enabled->property("extensionsFirefoxThemeId").toString() == QLatin1String("purple@example.org"));
  // Enabled: the worn Firefox theme (its card twice: Enabled and installed);
  // no DaliNira theme is shown as enabled.
  CHECK(activeBadges == 2);
  auto *installed = [&]() -> QWidget * {
    for (auto *widget : themes->findChildren<QWidget *>())
      if (widget->property("extensionsFirefoxThemes").toBool()) return widget;
    return nullptr;
  }();
  CHECK(installed && shownText(themes, I18n::text(QStringLiteral("extensions.page.firefox_themes"))));
  QStringList cardIds;
  for (auto *card : installed->findChildren<QFrame *>(QStringLiteral("settings-card")))
    cardIds.append(card->property("extensionsFirefoxThemeId").toString());
  CHECK(cardIds == (QStringList{QStringLiteral("purple@example.org"), QStringLiteral("plain@example.org")}));
  const auto buttonIn = [](QWidget *host, const char *property, const char *id) -> QPushButton * {
    for (auto *button : host->findChildren<QPushButton *>())
      if (button->property(property).toString() == QLatin1String(id)) return button;
    return nullptr;
  };
  auto *disable = buttonIn(installed, "extensionsFirefoxThemeDisable", "purple@example.org");
  auto *enable = buttonIn(installed, "extensionsFirefoxThemeEnable", "plain@example.org");
  CHECK(disable && disable->isEnabled() && enable && enable->isEnabled());
  CHECK(!buttonIn(installed, "extensionsFirefoxThemeEnable", "purple@example.org") &&
        !buttonIn(installed, "extensionsFirefoxThemeDisable", "plain@example.org"));
  disable->click();
  enable->click();
  CHECK(managed == (QList<QPair<QString, QString>>{{QStringLiteral("purple@example.org"), QStringLiteral("disable")},
                                                   {QStringLiteral("plain@example.org"), QStringLiteral("enable")}}));
  // Remove asks first.
  auto *remove = buttonIn(installed, "extensionsFirefoxThemeRemove", "plain@example.org");
  CHECK(remove);
  remove->click();
  CHECK(managed.size() == 2);
  confirmAnswer = true;
  remove->click();
  CHECK(managed.last() == (QPair<QString, QString>{QStringLiteral("plain@example.org"), QStringLiteral("uninstall")}));
  // "Find Firefox themes": addons.mozilla.org's themes.
  QPushButton *findThemes = nullptr;
  for (auto *button : themes->findChildren<QPushButton *>())
    if (button->property("extensionsFindThemes").toBool()) findThemes = button;
  CHECK(findThemes && findThemes->isEnabled());
  findThemes->click();
  CHECK(opened.size() == 1 && opened.last().host() == QLatin1String("addons.mozilla.org") &&
        opened.last().path().endsWith(QStringLiteral("/firefox/themes/")));
  CHECK(ExtensionsPage::amoThemesUrl(QStringLiteral("tr")) == QUrl(QStringLiteral("https://addons.mozilla.org/tr/firefox/themes/")));
  // Switched off in Gecko: DaliNira's theme is the enabled one again.
  registry.updateThemesFromHost(QJsonArray{hostTheme("purple@example.org", "Purple starfield", false, true)});
  page.refresh();
  QApplication::processEvents();
  QApplication::processEvents();
  enabled = nullptr;
  for (auto *card : themes->findChildren<QFrame *>(QStringLiteral("settings-card")))
    if (card->property("extensionsEnabledTheme").toBool()) enabled = card;
  CHECK(enabled && enabled->property("extensionsThemeId").toString() == dalinira::theme::activeThemeId() &&
        enabled->property("extensionsFirefoxThemeId").toString().isEmpty());

  // The install dialog of a theme: no permissions, no private-window choice.
  ExtensionsPage::InstallPrompt prompt;
  prompt.kind = QStringLiteral("amo");
  prompt.name = QStringLiteral("Purple starfield");
  prompt.theme = true;
  QDialog *dialog = ExtensionsPage::createInstallDialog(nullptr, prompt);
  bool themeNote = false;
  for (auto *label : dialog->findChildren<QLabel *>()) themeNote = themeNote || label->property("extensionsThemeNote").toBool();
  CHECK(themeNote && !dialog->findChild<QCheckBox *>(QStringLiteral("extensions-install-private")));
  CHECK(!shownText(dialog, I18n::text(QStringLiteral("extensions.install.confirm_no_permissions"))));
  delete dialog;
  const QJsonObject ready{{"status", "ready"}, {"installId", QString(32, QLatin1Char('a'))}, {"id", "purple@example.org"},
                          {"name", "Purple starfield"}, {"version", "1.0"}, {"addonType", "theme"}};
  const auto prepared = ExtensionsPage::PreparedInstall::fromHostJson(ready);
  CHECK(prepared && prepared->theme && ExtensionsPage::promptFor(*prepared).theme);
  QJsonObject extensionReady = ready;
  extensionReady.insert("addonType", "extension");
  const auto preparedExtension = ExtensionsPage::PreparedInstall::fromHostJson(extensionReady);
  CHECK(preparedExtension && !preparedExtension->theme);
  std::cout << "PASS Firefox themes: palette, stored theme, Themes view, install dialog" << std::endl;
}

// "Install from file (.xpi)": prepare, the permission confirmation, the
// install; every refusal has its own message.
void checkFileInstall() {
  CHECK(ExtensionsPage::permissionDescription(QStringLiteral("storage")).isEmpty());
  CHECK(!ExtensionsPage::permissionDescription(QStringLiteral("tabs")).isEmpty());
  CHECK(ExtensionsPage::siteAccessDescriptions({QStringLiteral("*://*.example.com/*"), QStringLiteral("https://a.org/*")}).size() == 2);
  CHECK(ExtensionsPage::siteAccessDescriptions({QStringLiteral("https://*/*")}) ==
        QStringList{I18n::text(QStringLiteral("extensions.site_access.all"))});
  QStringList many;
  for (int i = 0; i < 6; ++i) many.append(QStringLiteral("https://site%1.org/*").arg(i));
  CHECK(ExtensionsPage::siteAccessDescriptions(many).size() == 5);

  const QString installId = QStringLiteral("0123456789abcdef0123456789abcdef");
  QJsonObject reply;            // the host's prepare answer
  QString stagingError;         // or a staging error
  QStringList preparedPaths;
  QList<std::tuple<QString, bool, bool>> commits;
  QJsonObject commitReply;
  std::optional<ExtensionsPage::PreparedInstall> confirmed;
  ExtensionsPage::InstallAnswer answer{true, true};
  QList<QPair<QString, bool>> messages;
  ExtensionRegistry registry;
  ExtensionsPage::Hooks hooks;
  hooks.extensions = [&registry] { return registry.extensions(); };
  hooks.chooseFile = [](QWidget *) { return QStringLiteral("/downloads/picked-extension.xpi"); };
  hooks.prepareInstall = [&](const QString &path, ExtensionsPage::HostCallback done) {
    preparedPaths.append(path);
    done(stagingError, reply);
  };
  hooks.confirmInstall = [&](QWidget *, const ExtensionsPage::PreparedInstall &install) {
    confirmed = install;
    return answer;
  };
  hooks.commitInstall = [&](const QString &id, bool accept, bool allowPrivate, ExtensionsPage::HostCallback done) {
    commits.append({id, accept, allowPrivate});
    if (accept) registry.updateFromHost({hostExtension(kUbo, "uBlock Origin")});
    done({}, commitReply);
  };
  hooks.notify = [&messages](QWidget *, const QString &, const QString &text, bool error) { messages.append({text, error}); };
  ExtensionsPage page(std::move(hooks));
  page.show();
  QStringList finished;
  QObject::connect(&page, &ExtensionsPage::fileInstallFinished, [&finished](const QString &id) { finished.append(id); });
  const auto reset = [&] {
    confirmed.reset();
    commits.clear();
    messages.clear();
    finished.clear();
    stagingError.clear();
  };

  // Ready: the confirmation shows what the host read; accepted, installed.
  reply = {{"status", "ready"}, {"installId", installId}, {"id", kUbo}, {"name", "uBlock Origin"},
           {"version", "1.76.4"}, {"permissions", QJsonArray{"tabs"}}, {"origins", QJsonArray{"<all_urls>"}},
           {"installedVersion", ""}, {"privateBrowsingAllowed", false}};
  commitReply = {{"installed", true}, {"id", kUbo}};
  page.installFromFile();
  CHECK(preparedPaths == QStringList{QStringLiteral("/downloads/picked-extension.xpi")});
  CHECK(confirmed && confirmed->installId == installId && confirmed->id == kUbo && confirmed->version == QLatin1String("1.76.4") &&
        confirmed->permissions == QStringList{QStringLiteral("tabs")} &&
        confirmed->origins == QStringList{QStringLiteral("<all_urls>")});
  CHECK(commits.size() == 1 && commits.first() == std::make_tuple(installId, true, true));
  CHECK(finished == QStringList{kUbo} && messages.size() == 1 && !messages.first().second &&
        messages.first().first.contains(QStringLiteral("uBlock Origin")));
  CHECK(page.detailsId() == kUbo);
  page.showList();

  // Cancelled at the confirmation: the host cancels its install; no message.
  reset();
  answer = {false, false};
  commitReply = {{"installed", false}};
  page.installFromFile();
  CHECK(commits.size() == 1 && commits.first() == std::make_tuple(installId, false, false));
  CHECK(messages.isEmpty() && finished == QStringList{QString()});

  // Refusals: no confirmation, no install, a message naming the problem.
  const auto refused = [&](const QJsonObject &prepare, const QString &expected) {
    reset();
    reply = prepare;
    page.installFromFile();
    CHECK(!confirmed && commits.isEmpty() && finished == QStringList{QString()});
    CHECK(messages.size() == 1 && messages.first().second && messages.first().first == expected);
  };
  const QString file = QStringLiteral("picked-extension.xpi");
  refused({{"status", "unsigned"}, {"id", ""}, {"name", ""}},
          I18n::text(QStringLiteral("extensions.install.error_unsigned")).arg(file));
  refused({{"status", "not-allowed"}, {"id", kOther}, {"name", "Other"}},
          I18n::text(QStringLiteral("extensions.install.error_not_allowed")).arg(QStringLiteral("Other"), kOther));
  refused({{"status", "corrupt"}}, I18n::text(QStringLiteral("extensions.install.error_corrupt")).arg(file));
  refused({{"status", "unsupported"}}, I18n::text(QStringLiteral("extensions.install.error_unsupported")).arg(file));
  // A malformed "ready" answer is a failure, never a confirmation.
  refused({{"status", "ready"}, {"installId", "../../x"}, {"id", kUbo}},
          I18n::text(QStringLiteral("extensions.install.error_failed")).arg(file));
  reset();
  stagingError = QStringLiteral("file-too-large");
  page.installFromFile();
  CHECK(!confirmed && messages.size() == 1 &&
        messages.first().first == I18n::text(QStringLiteral("extensions.install.error_too_large")).arg(file));
  std::cout << "PASS install from file: confirmation, install, cancel, unsigned/not allowed/corrupt refusals" << std::endl;
}

// Stage 3: the store's install dialog (AMO, update, optional permissions),
// the partial-support warning, "Find more extensions", the support badge,
// the sidebar item and the "Allow all signed AMO extensions" setting.
void checkStoreInstall(BrowserProfileService *profileService) {
  // The prompt for an install from addons.mozilla.org, partly supported.
  ExtensionInstallRequest request;
  request.requestId = QString(32, QLatin1Char('a'));
  request.kind = QStringLiteral("amo");
  request.id = QStringLiteral("addon@darkreader.org");
  request.name = QStringLiteral("Dark Reader");
  request.version = QStringLiteral("4.9.99");
  request.permissions = {QStringLiteral("tabs"), QStringLiteral("storage")};
  request.origins = {QStringLiteral("<all_urls>")};
  request.support = QStringLiteral("partial");
  request.unsupported = {QStringLiteral("commands"), QStringLiteral("menus.overrideContext")};
  const ExtensionsPage::InstallPrompt prompt = ExtensionsPage::promptFor(request);
  CHECK(prompt.kind == QLatin1String("amo") && prompt.name == QLatin1String("Dark Reader") && !prompt.tested);
  const QString warning = ExtensionsPage::supportWarning(prompt);
  CHECK(warning.startsWith(I18n::text(QStringLiteral("extensions.install.partial_support"))) &&
        warning.contains(QStringLiteral("commands, menus.overrideContext")));
  {
    std::unique_ptr<QDialog> dialog(ExtensionsPage::createInstallDialog(nullptr, prompt));
    CHECK(dialog->property("extensionsInstallKind").toString() == QLatin1String("amo"));
    bool warned = false;
    for (auto *label : dialog->findChildren<QLabel *>())
      warned = warned || (label->property("extensionsSupportWarning").toBool() && label->text().contains(warning));
    CHECK(warned && shownText(dialog.get(), I18n::text(QStringLiteral("extensions.install.confirm_source_amo"))));
    CHECK(shownText(dialog.get(), I18n::text(QStringLiteral("extensions.install.confirm_signed_untested"))));
    auto *allowPrivate = dialog->findChild<QCheckBox *>(QStringLiteral("extensions-install-private"));
    CHECK(allowPrivate && !allowPrivate->isChecked() && !ExtensionsPage::allowsPrivate(dialog.get()));
    allowPrivate->setChecked(true);
    CHECK(ExtensionsPage::allowsPrivate(dialog.get()));
    auto *add = dialog->findChild<QPushButton *>(QStringLiteral("settings-primary-pill-btn"));
    CHECK(add && add->text() == I18n::text(QStringLiteral("extensions.install.add")));
  }
  // Tested and fully supported: no warning, the "tested" note.
  ExtensionsPage::InstallPrompt full = prompt;
  full.tested = true;
  full.support = QStringLiteral("full");
  full.unsupported.clear();
  CHECK(ExtensionsPage::supportWarning(full).isEmpty());
  {
    std::unique_ptr<QDialog> dialog(ExtensionsPage::createInstallDialog(nullptr, full));
    for (auto *label : dialog->findChildren<QLabel *>()) CHECK(!label->property("extensionsSupportWarning").toBool());
    CHECK(shownText(dialog.get(), I18n::text(QStringLiteral("extensions.install.confirm_signed"))));
  }
  // An update's or a running extension's request: no private-window choice,
  // every new permission named, its own button.
  for (const char *kind : {"update", "optional"}) {
    ExtensionsPage::InstallPrompt asked = full;
    asked.kind = QString::fromLatin1(kind);
    asked.permissions = {QStringLiteral("storage"), QStringLiteral("tabs")};
    std::unique_ptr<QDialog> dialog(ExtensionsPage::createInstallDialog(nullptr, asked));
    CHECK(!dialog->findChild<QCheckBox *>(QStringLiteral("extensions-install-private")));
    CHECK(!ExtensionsPage::allowsPrivate(dialog.get()));
    CHECK(shownText(dialog.get(), QStringLiteral("storage")));  // not described, still listed
    auto *accept = dialog->findChild<QPushButton *>(QStringLiteral("settings-primary-pill-btn"));
    CHECK(accept && accept->text() == I18n::text(asked.kind == QLatin1String("update")
                                                     ? QStringLiteral("extensions.install.update")
                                                     : QStringLiteral("extensions.install.allow")));
  }
  // Web refusals have their own messages.
  CHECK(ExtensionsPage::installErrorText("origin-not-allowed", "x", "Dark Reader", "id") ==
        I18n::text(QStringLiteral("extensions.install.error_origin")).arg(QStringLiteral("Dark Reader")));
  CHECK(ExtensionsPage::installErrorText("private-window", "x", "Dark Reader", "id") ==
        I18n::text(QStringLiteral("extensions.install.error_private")).arg(QStringLiteral("Dark Reader")));
  CHECK(ExtensionsPage::installErrorText("busy", "x", "Dark Reader", "id") ==
        I18n::text(QStringLiteral("extensions.install.error_busy")).arg(QStringLiteral("Dark Reader")));

  // addons.mozilla.org's search, in the UI language when AMO has it.
  CHECK(ExtensionsPage::amoSearchUrl(QStringLiteral("dark reader & more"), QStringLiteral("tr")) ==
        QUrl(QStringLiteral("https://addons.mozilla.org/tr/firefox/search/?q=dark%20reader%20%26%20more&type=extension")));
  CHECK(ExtensionsPage::amoSearchUrl(QStringLiteral("a+b"), QStringLiteral("en")).toString(QUrl::FullyEncoded) ==
        QLatin1String("https://addons.mozilla.org/en-US/firefox/search/?q=a%2Bb&type=extension"));
  CHECK(ExtensionsPage::amoSearchUrl(QStringLiteral("  "), QStringLiteral("fr")) ==
        QUrl(QStringLiteral("https://addons.mozilla.org/fr/firefox/extensions/")));
  CHECK(ExtensionsPage::amoSearchUrl(QStringLiteral("x"), QStringLiteral("de")).path() ==
        QLatin1String("/en-US/firefox/search/"));
  CHECK(ExtensionsPage::amoSearchUrl(QString(500, QLatin1Char('q')), QStringLiteral("ar")).query().size() < 260);

  // The manager page: the search box opens AMO, a partly supported
  // extension has its badge; a private window cannot search.
  ExtensionRegistry registry;
  QJsonObject partly = hostExtension(QStringLiteral("addon@darkreader.org"), "Dark Reader");
  partly.insert("support", "partial");
  partly.insert("unsupported", QJsonArray{"commands"});
  registry.updateFromHost({partly, hostExtension(kUbo, "uBlock Origin")});
  QList<QUrl> opened;
  ExtensionsPage::Hooks hooks;
  hooks.extensions = [&registry] { return registry.extensions(); };
  hooks.openAmo = [&opened](const QUrl &url) { opened.append(url); };
  ExtensionsPage page(std::move(hooks));
  page.show();
  auto *search = page.findChild<QLineEdit *>(QStringLiteral("extensions-amo-search"));
  CHECK(search && search->isEnabled() &&
        search->placeholderText() == I18n::text(QStringLiteral("extensions.page.find_more_placeholder")) &&
        shownText(&page, I18n::text(QStringLiteral("extensions.page.find_more"))));
  QPushButton *searchButton = nullptr;
  for (auto *button : page.findChildren<QPushButton *>())
    if (button->property("extensionsAmoSearch").toBool()) searchButton = button;
  CHECK(searchButton);
  // Nothing (or only spaces) typed: the button is off and Enter opens nothing.
  CHECK(!searchButton->isEnabled());
  search->setText(QStringLiteral("   "));
  CHECK(!searchButton->isEnabled());
  QMetaObject::invokeMethod(search, "returnPressed");
  CHECK(opened.isEmpty());
  search->setText(QStringLiteral("sponsorblock"));
  CHECK(searchButton->isEnabled());
  searchButton->click();
  CHECK(opened.size() == 1 && opened.first().host() == QLatin1String("addons.mozilla.org") &&
        opened.first().query().contains(QStringLiteral("q=sponsorblock")));
  QFrame *darkReaderRow = pageRow(page, QStringLiteral("addon@darkreader.org"));
  bool badge = false;
  for (auto *label : darkReaderRow ? darkReaderRow->findChildren<QLabel *>() : QList<QLabel *>{})
    badge = badge || label->property("extensionsPartial").toBool();
  CHECK(darkReaderRow && badge);
  for (auto *label : pageRow(page, kUbo)->findChildren<QLabel *>()) CHECK(!label->property("extensionsPartial").toBool());
  page.showDetails(QStringLiteral("addon@darkreader.org"));
  CHECK(shownText(&page, I18n::text(QStringLiteral("extensions.details.support"))));
  ExtensionsPage::Hooks readOnlyHooks;
  readOnlyHooks.readOnly = true;
  readOnlyHooks.openAmo = [&opened](const QUrl &url) { opened.append(url); };
  ExtensionsPage readOnly(std::move(readOnlyHooks));
  CHECK(!readOnly.findChild<QLineEdit *>(QStringLiteral("extensions-amo-search"))->isEnabled());

  // The toolbar menu opens or closes an extension's sidebar.
  {
    ExtensionRegistry sidebars;
    QJsonObject withSidebar = hostExtension(QStringLiteral("bw@example.org"), "Bitwarden");
    withSidebar.insert("hasSidebar", true);
    sidebars.updateFromHost({withSidebar, hostExtension(kOther, "Other")});
    Calls calls;
    ExtensionsToolbar::Hooks toolbarHooks = hooksFor(calls);
    bool open = false;
    QList<QPair<QString, bool>> requested;
    toolbarHooks.sidebarOpen = [&open](const QString &) { return open; };
    toolbarHooks.setSidebarOpen = [&requested](const QString &id, bool on) { requested.append({id, on}); };
    ExtensionsToolbar toolbar(&sidebars, std::move(toolbarHooks));
    std::unique_ptr<QMenu> menu(toolbar.createExtensionMenu(QStringLiteral("bw@example.org"), nullptr));
    QAction *item = menuAction(menu.get(), "extensionMenuSidebar");
    CHECK(item && item->text() == I18n::text(QStringLiteral("extensions.toolbar.sidebar_open")));
    item->trigger();
    open = true;
    std::unique_ptr<QMenu> again(toolbar.createExtensionMenu(QStringLiteral("bw@example.org"), nullptr));
    QAction *close = menuAction(again.get(), "extensionMenuSidebar");
    CHECK(close && close->text() == I18n::text(QStringLiteral("extensions.toolbar.sidebar_close")));
    close->trigger();
    CHECK(requested == (QList<QPair<QString, bool>>{{QStringLiteral("bw@example.org"), true},
                                                    {QStringLiteral("bw@example.org"), false}}));
    std::unique_ptr<QMenu> other(toolbar.createExtensionMenu(kOther, nullptr));
    CHECK(!menuAction(other.get(), "extensionMenuSidebar"));
  }

  // Settings > Extensions > Advanced: the stored policy mode. Turning it off
  // needs no confirmation (turning it on asks first, a modal warning).
  QSettings().setValue(QStringLiteral("extensions/policyMode"), QStringLiteral("signed"));
  CHECK(GeckoBackend::extensionPolicyMode() == QLatin1String("signed"));
  {
    SettingsPage settings(profileService, SettingsPage::Hooks{});
    settings.resize(960, 700);
    settings.show();
    settings.setCategory(SettingsPage::Category::Extensions);
    QApplication::processEvents();
    auto *allSigned = settings.findChild<QCheckBox *>(QStringLiteral("settings-extensions-allow-all-signed"));
    CHECK(allSigned && allSigned->isChecked());
    allSigned->setChecked(false);
    CHECK(GeckoBackend::extensionPolicyMode() == QLatin1String("tested"));
    CHECK(QSettings().value(QStringLiteral("extensions/policyMode")).toString() == QLatin1String("tested"));
  }
  // Anything else stored reads as the default (tested).
  QSettings().setValue(QStringLiteral("extensions/policyMode"), QStringLiteral("everything"));
  CHECK(GeckoBackend::extensionPolicyMode() == QLatin1String("tested"));
  GeckoBackend::setExtensionPolicyMode(QStringLiteral("bogus"));
  CHECK(QSettings().value(QStringLiteral("extensions/policyMode")).toString() == QLatin1String("tested"));
  std::cout << "PASS extension store UI: AMO/update/optional dialogs, partial-support warning, AMO search, "
               "support badge, sidebar item, policy setting"
            << std::endl;
}

void checkFeatureVisibility(BrowserProfileService *profileService) {
  using namespace dalinira::layout;
  // Shown by default; not extensions, never in the extensions registry.
  for (const QString &key : toolbarFeatureKeys()) CHECK(isToolbarFeatureVisible(key));
  CHECK(!isToolbarFeatureVisible(QStringLiteral("unknown")));
  QList<QPair<QString, bool>> changed;
  QObject::connect(ToolbarFeatureNotifier::instance(), &ToolbarFeatureNotifier::visibilityChanged,
                   [&changed](const QString &key, bool visible) { changed.append({key, visible}); });
  setToolbarFeatureVisible(QString::fromLatin1(ToolbarFeature::kTor), false);
  CHECK(changed.count() == 1 && changed.first() == qMakePair(QStringLiteral("tor"), false));
  // The same value again: no notice.
  setToolbarFeatureVisible(QString::fromLatin1(ToolbarFeature::kTor), false);
  CHECK(changed.count() == 1);
  // Persistent.
  CHECK(QSettings().value(QStringLiteral("toolbar/show/tor")).toBool() == false);
  CHECK(!isToolbarFeatureVisible(QString::fromLatin1(ToolbarFeature::kTor)));

  // Settings > Features: one switch per feature, showing and changing it.
  SettingsPage page(profileService, SettingsPage::Hooks{});
  page.resize(960, 700);
  page.show();
  page.setCategory(SettingsPage::Category::Features);
  QApplication::processEvents();
  auto *tor = page.findChild<QCheckBox *>(QStringLiteral("settings-feature-toolbar-tor"));
  auto *pulse = page.findChild<QCheckBox *>(QStringLiteral("settings-feature-toolbar-pulse"));
  CHECK(tor && pulse && page.findChild<QCheckBox *>(QStringLiteral("settings-feature-toolbar-downloads")) &&
        page.findChild<QCheckBox *>(QStringLiteral("settings-feature-toolbar-passwords")));
  CHECK(!tor->isChecked() && pulse->isChecked());
  pulse->click();
  CHECK(!isToolbarFeatureVisible(QString::fromLatin1(ToolbarFeature::kSongFinder)) && changed.count() == 2);
  // Changed elsewhere (another window): the switch follows.
  setToolbarFeatureVisible(QString::fromLatin1(ToolbarFeature::kTor), true);
  CHECK(tor->isChecked());
  std::cout << "PASS feature toolbar buttons: persistent switches in Settings > Features" << std::endl;
}

}  // namespace

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  QTemporaryDir root;
  CHECK(root.isValid());
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, root.path() + QStringLiteral("/settings"));
  app.setOrganizationName(QStringLiteral("DaliNiraTest"));
  app.setApplicationName(QStringLiteral("ExtensionsToolbarTest"));
  CHECK(QDir().mkpath(root.path() + QStringLiteral("/profile")));

  checkPinnedButtonsAndPersistence(root.path() + QStringLiteral("/profile/browser-preferences.ini"));
  checkPanel();
  checkMenu();
  checkPageStates();
  checkFeaturesInPanel();
  BrowserProfileService profileService(root.path() + QStringLiteral("/data"), nullptr, &app);
  checkSettingsRedirect(&profileService);
  checkExtensionsPage();
  checkExtensionsPageLayout();
  checkFirefoxThemes();
  checkThemeArt();
  checkFileInstall();
  checkStoreInstall(&profileService);
  checkFeatureVisibility(&profileService);
  return 0;
}
