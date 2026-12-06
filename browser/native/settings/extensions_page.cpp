#include "settings/extensions_page.h"

#include "browser_icons.h"
#include "glow_toggle_switch.h"
#include "i18n/i18n.h"
#include "i18n/language_manager.h"
#include "layout/browser_layout.h"
#include "layout/theme_catalog.h"
#include "settings/settings_ui_helpers.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QButtonGroup>
#include <QFile>
#include <QFileInfo>
#include <QGridLayout>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QToolButton>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <cmath>
#include <utility>

using namespace dalinira::settings_ui;
using dalinira::engine::ExtensionInfo;

namespace {

// The extension's own icon (a PNG from the host); the generic one if it has
// none.
QPixmap extensionPixmap(const QByteArray &png, int size, qreal ratio) {
  QPixmap own;
  if (!png.isEmpty() && own.loadFromData(png, "PNG")) {
    own = own.scaled(QSize(size, size) * ratio, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    own.setDevicePixelRatio(ratio);
    return own;
  }
  return BrowserIcons::icon(BrowserIcon::Extensions).pixmap(size, size);
}

QLabel *iconLabel(const QByteArray &png, int size, QWidget *parent) {
  auto *label = new QLabel(parent);
  label->setObjectName(QStringLiteral("extensions-page-icon"));
  label->setPixmap(extensionPixmap(png, size, parent->devicePixelRatioF()));
  label->setFixedSize(size + 2, size + 2);
  label->setAlignment(Qt::AlignCenter);
  return label;
}

QScrollArea *scrollFor(QWidget *content, QWidget *parent) {
  auto *scroll = new QScrollArea(parent);
  scroll->setObjectName(QStringLiteral("settings-scroll"));
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  scroll->setWidget(content);
  return scroll;
}

void clearLayout(QLayout *layout) {
  while (QLayoutItem *item = layout->takeAt(0)) {
    if (QWidget *widget = item->widget()) {
      // Out of the page at once (lookups, focus); deleted later, as a switch
      // being clicked may be the one rebuilt.
      widget->hide();
      widget->setParent(nullptr);
      widget->deleteLater();
    } else if (QLayout *child = item->layout()) {
      clearLayout(child);
    }
    delete item;
  }
}

QString boundedString(const QJsonObject &data, const char *key, qsizetype max) {
  const QJsonValue value = data.value(QString::fromLatin1(key));
  return value.isString() && value.toString().size() <= max ? value.toString() : QString();
}

QStringList boundedList(const QJsonObject &data, const char *key) {
  QStringList list;
  const QJsonArray array = data.value(QString::fromLatin1(key)).toArray();
  for (const QJsonValue &value : array) {
    if (list.size() >= 32) break;
    if (value.isString() && !value.toString().isEmpty() && value.toString().size() <= 160) list.append(value.toString());
  }
  return list;
}

// The host part of a match pattern: "*://*.example.com/*" -> "*.example.com".
QString patternHost(const QString &pattern) {
  QString host = pattern;
  const int scheme = host.indexOf(QLatin1String("://"));
  if (scheme >= 0) host = host.mid(scheme + 3);
  const int path = host.indexOf(QLatin1Char('/'));
  if (path >= 0) host = host.left(path);
  return host;
}

bool allSites(const QString &origin) {
  if (origin == QLatin1String("<all_urls>")) return true;
  const QString host = patternHost(origin);
  return host == QLatin1String("*");
}

// A theme's look, drawn like about:addons' theme previews: the tab strip
// (its gradient, the selected tab), then the toolbar (buttons, address
// field, menu), in the theme's colours for the current light / dark mode.
class ThemePreview final : public QWidget {
 public:
  using Resolver = std::function<dalinira::theme::ResolvedThemePalette()>;
  ThemePreview(Resolver resolve, int height, QWidget *parent) : QWidget(parent), resolve_(std::move(resolve)) {
    setObjectName(QStringLiteral("extensions-theme-preview"));
    setFixedHeight(height);
    setMinimumWidth(160);
    setAttribute(Qt::WA_TransparentForMouseEvents);
  }

 protected:
  void paintEvent(QPaintEvent *) override {
    const auto palette = resolve_();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF area = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QPainterPath clip;
    clip.addRoundedRect(area, 10, 10);
    painter.setClipPath(clip);
    const qreal strip = area.height() * 0.42;
    QLinearGradient gradient(area.topLeft(), area.topRight());
    gradient.setColorAt(0, palette.gradientStart);
    gradient.setColorAt(1, palette.gradientEnd);
    painter.fillRect(QRectF(area.left(), area.top(), area.width(), strip), palette.windowBg);
    painter.fillRect(QRectF(area.left(), area.top(), area.width(), strip), gradient);
    painter.fillRect(QRectF(area.left(), area.top() + strip, area.width(), area.height() - strip), palette.toolbarBg);
    const qreal unit = std::max<qreal>(4.0, area.height() / 12.0);
    // The selected tab and another one.
    const QRectF tab(area.left() + unit * 1.4, area.top() + strip * 0.18, area.width() * 0.3, strip * 0.64);
    painter.setPen(QPen(palette.accent, 1.4));
    painter.setBrush(palette.activeTabBg);
    painter.drawRoundedRect(tab, tab.height() / 2, tab.height() / 2);
    painter.setPen(QPen(palette.text, std::max<qreal>(1.5, unit * 0.32), Qt::SolidLine, Qt::RoundCap));
    painter.drawLine(QPointF(tab.left() + tab.width() * 0.16, tab.center().y()),
                     QPointF(tab.right() - tab.width() * 0.16, tab.center().y()));
    painter.setPen(QPen(palette.mutedText, std::max<qreal>(1.5, unit * 0.32), Qt::SolidLine, Qt::RoundCap));
    painter.drawLine(QPointF(tab.right() + unit * 2.2, tab.center().y()),
                     QPointF(tab.right() + area.width() * 0.22, tab.center().y()));
    // The toolbar: two buttons, the address field, the menu.
    const qreal row = area.top() + strip + (area.height() - strip) / 2;
    const qreal dot = std::max<qreal>(3.0, unit * 0.62);
    painter.setPen(QPen(palette.text, 1.3));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(QPointF(area.left() + unit * 2.4, row), dot, dot);
    painter.drawEllipse(QPointF(area.left() + unit * 5.2, row), dot, dot);
    const QRectF field(area.left() + unit * 7.6, row - (area.height() - strip) * 0.3, area.width() * 0.56,
                       (area.height() - strip) * 0.6);
    painter.setPen(QPen(palette.omniboxBorder, 1.0));
    painter.setBrush(palette.omniboxBg);
    painter.drawRoundedRect(field, field.height() / 2, field.height() / 2);
    painter.setPen(QPen(palette.text, 1.2));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(QPointF(field.left() + field.height() * 0.5, row), dot * 0.8, dot * 0.8);
    painter.setPen(QPen(palette.mutedText, std::max<qreal>(1.5, unit * 0.3), Qt::SolidLine, Qt::RoundCap));
    painter.drawLine(QPointF(field.left() + field.height(), row), QPointF(field.right() - field.width() * 0.12, row));
    painter.setPen(QPen(palette.text, 1.5, Qt::SolidLine, Qt::RoundCap));
    const qreal menuX = area.right() - unit * 2.8;
    for (int i = -1; i <= 1; ++i)
      painter.drawLine(QPointF(menuX, row + i * dot * 0.9), QPointF(menuX + unit * 1.6, row + i * dot * 0.9));
    painter.setClipping(false);
    painter.setPen(QPen(palette.border, 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(area, 10, 10);
  }

 private:
  Resolver resolve_;
};

dalinira::theme::FirefoxTheme firefoxThemeOf(const dalinira::engine::ThemeAddonInfo &info) {
  return {info.id, info.name, info.colorScheme, info.colors};
}

// about:addons' rating: five stars, filled to the average (halves too).
class StarRating final : public QWidget {
 public:
  StarRating(double rating, QWidget *parent) : QWidget(parent), rating_(std::clamp(rating, 0.0, 5.0)) {
    setObjectName(QStringLiteral("extensions-rating"));
    setProperty("rating", rating_);
    setFixedSize(5 * 18 + 4 * 2, 18);
  }

 protected:
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor on = palette().color(QPalette::WindowText);
    QColor off = on;
    off.setAlphaF(0.28);
    for (int i = 0; i < 5; ++i) {
      const QRectF box(i * 20.0, 0, 18, 18);
      QPainterPath star;
      for (int point = 0; point < 10; ++point) {
        const double radius = (point % 2 == 0) ? 8.6 : 3.7;
        const double angle = -M_PI / 2 + point * M_PI / 5;
        const QPointF p(box.center().x() + radius * std::cos(angle), box.center().y() + 0.6 + radius * std::sin(angle));
        if (point == 0) star.moveTo(p);
        else star.lineTo(p);
      }
      star.closeSubpath();
      painter.fillPath(star, off);
      // Filled to the nearest half star.
      const double fill = std::clamp(std::round(rating_ * 2) / 2 - i, 0.0, 1.0);
      if (fill > 0) {
        painter.save();
        painter.setClipRect(QRectF(box.left(), box.top(), box.width() * fill, box.height()));
        painter.fillPath(star, on);
        painter.restore();
      }
    }
  }

 private:
  double rating_;
};

}  // namespace

std::optional<ExtensionsPage::PreparedInstall> ExtensionsPage::PreparedInstall::fromHostJson(const QJsonObject &data) {
  static const QRegularExpression installId(QStringLiteral("^[0-9a-f]{32}$"));
  PreparedInstall install;
  install.installId = boundedString(data, "installId", 32);
  install.id = boundedString(data, "id", 128);
  install.name = boundedString(data, "name", 128);
  install.version = boundedString(data, "version", 64);
  install.description = boundedString(data, "description", 256);
  install.installedVersion = boundedString(data, "installedVersion", 64);
  install.permissions = boundedList(data, "permissions");
  install.origins = boundedList(data, "origins");
  install.privateBrowsingAllowed = data.value(QStringLiteral("privateBrowsingAllowed")).toBool();
  if (data.value(QStringLiteral("status")).toString() != QLatin1String("ready") ||
      !installId.match(install.installId).hasMatch() || install.id.isEmpty())
    return std::nullopt;
  if (install.name.isEmpty()) install.name = install.id;
  install.tested = data.value(QStringLiteral("tested")).toBool();
  const QString support = data.value(QStringLiteral("support")).toString();
  if (support == QLatin1String("full") || support == QLatin1String("partial")) install.support = support;
  install.unsupported = boundedList(data, "unsupported");
  install.theme = data.value(QStringLiteral("addonType")).toString() == QLatin1String("theme");
  return install;
}

ExtensionsPage::InstallPrompt ExtensionsPage::promptFor(const PreparedInstall &install) {
  InstallPrompt prompt;
  prompt.kind = QStringLiteral("file");
  prompt.name = install.name;
  prompt.version = install.version;
  prompt.installedVersion = install.installedVersion;
  prompt.permissions = install.permissions;
  prompt.origins = install.origins;
  prompt.privateBrowsingAllowed = install.privateBrowsingAllowed;
  prompt.tested = install.tested;
  prompt.support = install.support;
  prompt.unsupported = install.unsupported;
  prompt.theme = install.theme;
  return prompt;
}

ExtensionsPage::InstallPrompt ExtensionsPage::promptFor(const dalinira::engine::ExtensionInstallRequest &request) {
  InstallPrompt prompt;
  prompt.kind = request.kind;
  prompt.name = request.name.isEmpty() ? request.id : request.name;
  prompt.version = request.version;
  prompt.installedVersion = request.installedVersion;
  prompt.permissions = request.permissions;
  prompt.origins = request.origins;
  prompt.privateBrowsingAllowed = request.privateBrowsingAllowed;
  prompt.tested = request.tested;
  prompt.support = request.support;
  prompt.unsupported = request.unsupported;
  prompt.theme = request.isTheme();
  return prompt;
}

QString ExtensionsPage::supportWarning(const InstallPrompt &prompt) {
  if (prompt.support != QLatin1String("partial")) return {};
  QString text = I18n::text(QStringLiteral("extensions.install.partial_support"));
  if (!prompt.unsupported.isEmpty())
    text += QLatin1Char(' ') +
            I18n::text(QStringLiteral("extensions.install.partial_missing")).arg(prompt.unsupported.join(QStringLiteral(", ")));
  return text;
}

QUrl ExtensionsPage::amoSearchUrl(const QString &query, const QString &language) {
  // AMO's own locales for the UI languages DaliNira has; English otherwise.
  static const QHash<QString, QString> locales{{QStringLiteral("tr"), QStringLiteral("tr")},
                                               {QStringLiteral("fr"), QStringLiteral("fr")},
                                               {QStringLiteral("ar"), QStringLiteral("ar")},
                                               {QStringLiteral("en"), QStringLiteral("en-US")}};
  const QString locale = locales.value(language.section(QLatin1Char('_'), 0, 0).section(QLatin1Char('-'), 0, 0).toLower(),
                                       QStringLiteral("en-US"));
  QUrl url(QStringLiteral("https://addons.mozilla.org/%1/firefox/").arg(locale));
  const QString text = query.simplified().left(200);
  if (text.isEmpty()) {
    url.setPath(url.path() + QStringLiteral("extensions/"));
    return url;
  }
  url.setPath(url.path() + QStringLiteral("search/"));
  QUrlQuery search;
  search.addQueryItem(QStringLiteral("q"), QString::fromLatin1(QUrl::toPercentEncoding(text)));
  search.addQueryItem(QStringLiteral("type"), QStringLiteral("extension"));
  url.setQuery(search.query(QUrl::FullyEncoded), QUrl::StrictMode);
  return url;
}

QUrl ExtensionsPage::amoAddonUrl(const QString &slug, const QString &language) {
  static const QRegularExpression valid(QStringLiteral("^[a-z0-9][a-z0-9-]{0,63}$"));
  if (!valid.match(slug).hasMatch()) return amoSearchUrl({}, language);
  QUrl url = amoSearchUrl({}, language);  // https://addons.mozilla.org/<locale>/firefox/extensions/
  url.setPath(url.path().chopped(QStringLiteral("extensions/").size()) + QStringLiteral("addon/%1/").arg(slug));
  return url;
}

QUrl ExtensionsPage::amoHomeUrl(const QString &language) {
  QUrl url = amoSearchUrl({}, language);  // https://addons.mozilla.org/<locale>/firefox/extensions/
  url.setPath(url.path().chopped(QStringLiteral("extensions/").size()));
  return url;
}

QUrl ExtensionsPage::amoThemesUrl(const QString &language) {
  QUrl url = amoHomeUrl(language);  // https://addons.mozilla.org/<locale>/firefox/
  url.setPath(url.path() + QStringLiteral("themes/"));
  return url;
}

QUrl ExtensionsPage::supportUrl() {
  return QUrl(QStringLiteral("https://support.mozilla.org/kb/find-and-install-add-ons-add-features-to-firefox"));
}

const QList<ExtensionsPage::Recommendation> &ExtensionsPage::recommendations() {
  // DaliNiraExtensionPolicy's TESTED list (each checked live: install, its
  // toolbar button, menus, sidebar), in about:addons' order of usefulness.
  static const QList<Recommendation> list = {
      {QStringLiteral("uBlock0@raymondhill.net"), QStringLiteral("ublock-origin"), QStringLiteral("uBlock Origin"),
       QStringLiteral("Raymond Hill"), QStringLiteral("extensions.recommended.ublock"), 4.8, 22367, 11866147},
      {QStringLiteral("jid1-MnnxcxisBPnSXQ@jetpack"), QStringLiteral("privacy-badger17"), QStringLiteral("Privacy Badger"),
       QStringLiteral("EFF Technologists"), QStringLiteral("extensions.recommended.privacy_badger"), 4.81, 3189, 1973674},
      {QStringLiteral("addon@darkreader.org"), QStringLiteral("darkreader"), QStringLiteral("Dark Reader"),
       QStringLiteral("Dark Reader Ltd"), QStringLiteral("extensions.recommended.dark_reader"), 4.48, 7008, 1387396},
      {QStringLiteral("sponsorBlocker@ajay.app"), QStringLiteral("sponsorblock"), QStringLiteral("SponsorBlock"),
       QStringLiteral("Ajay (SponsorBlock)"), QStringLiteral("extensions.recommended.sponsorblock"), 4.81, 3269, 833436},
      {QStringLiteral("{74145f27-f039-47ce-a470-a662b129930a}"), QStringLiteral("clearurls"), QStringLiteral("ClearURLs"),
       QStringLiteral("Kevin"), QStringLiteral("extensions.recommended.clearurls"), 4.25, 1143, 513635},
      {QStringLiteral("jid1-BoFifL9Vbdl2zQ@jetpack"), QStringLiteral("decentraleyes"), QStringLiteral("Decentraleyes"),
       QStringLiteral("Thomas Rientjes"), QStringLiteral("extensions.recommended.decentraleyes"), 4.78, 1603, 251513},
      {QStringLiteral("simple-translate@sienori"), QStringLiteral("simple-translate"), QStringLiteral("Simple Translate"),
       QStringLiteral("sienori"), QStringLiteral("extensions.recommended.simple_translate"), 4.58, 2155, 253805},
      {QStringLiteral("{aecec67f-0d10-4fa7-b7c7-609a2db280cf}"), QStringLiteral("violentmonkey"), QStringLiteral("Violentmonkey"),
       QStringLiteral("Gerald, tophf"), QStringLiteral("extensions.recommended.violentmonkey"), 4.72, 815, 217815},
  };
  return list;
}

QByteArray ExtensionsPage::recommendationIcon(const Recommendation &recommendation) {
  QFile file(QStringLiteral(":/extension-icons/%1.png").arg(recommendation.slug));
  return file.open(QIODevice::ReadOnly) ? file.read(256 * 1024) : QByteArray();
}

QDialog *ExtensionsPage::createInstallDialog(QWidget *parent, const InstallPrompt &prompt) {
  // Firefox's "Add X?" prompt (ExtensionsUI): the permissions, then Add or
  // Cancel; Cancel is the default.
  const bool install = prompt.kind == QLatin1String("file") || prompt.kind == QLatin1String("amo");
  auto *dialog = new QDialog(parent);
  dialog->setObjectName(QStringLiteral("settings-page"));
  dialog->setProperty("extensionsInstallKind", prompt.kind);
  dialog->setWindowTitle(I18n::text(QStringLiteral("extensions.page.title")));
  applySettingsAppearance(dialog);
  auto *layout = new QVBoxLayout(dialog);
  layout->setContentsMargins(22, 20, 22, 18);
  layout->setSpacing(12);
  auto *top = new QHBoxLayout();
  top->setSpacing(12);
  top->addWidget(iconLabel({}, 32, dialog), 0, Qt::AlignTop);
  const QString titleKey = prompt.kind == QLatin1String("update")     ? QStringLiteral("extensions.install.update_title")
                           : prompt.kind == QLatin1String("optional") ? QStringLiteral("extensions.install.optional_title")
                                                                      : QStringLiteral("extensions.install.confirm_title");
  auto *title = new QLabel(I18n::text(titleKey).arg(prompt.name), dialog);
  title->setObjectName(QStringLiteral("settings-subpage-title"));
  title->setWordWrap(true);
  top->addWidget(title, 1);
  layout->addLayout(top);
  if (install && prompt.theme) {
    // A theme: signed, no code; what DaliNira shows of it.
    auto *themeNote = new QLabel(I18n::text(QStringLiteral("extensions.install.confirm_theme")), dialog);
    themeNote->setObjectName(QStringLiteral("settings-row-description"));
    themeNote->setProperty("extensionsThemeNote", true);
    themeNote->setWordWrap(true);
    layout->addWidget(themeNote);
    if (prompt.kind == QLatin1String("amo")) {
      auto *source = new QLabel(I18n::text(QStringLiteral("extensions.install.confirm_source_amo")), dialog);
      source->setObjectName(QStringLiteral("settings-row-description"));
      source->setWordWrap(true);
      layout->addWidget(source);
    }
  } else if (install) {
    auto *signedNote = new QLabel(I18n::text(prompt.tested ? QStringLiteral("extensions.install.confirm_signed")
                                                           : QStringLiteral("extensions.install.confirm_signed_untested")),
                                  dialog);
    signedNote->setObjectName(QStringLiteral("settings-row-description"));
    signedNote->setWordWrap(true);
    layout->addWidget(signedNote);
    if (prompt.kind == QLatin1String("amo")) {
      auto *source = new QLabel(I18n::text(QStringLiteral("extensions.install.confirm_source_amo")), dialog);
      source->setObjectName(QStringLiteral("settings-row-description"));
      source->setWordWrap(true);
      layout->addWidget(source);
    }
  }
  const QString warning = supportWarning(prompt);
  if (!warning.isEmpty()) {
    auto *partial = new QLabel(QStringLiteral("⚠  ") + warning, dialog);
    partial->setObjectName(QStringLiteral("settings-row-title"));
    partial->setProperty("extensionsSupportWarning", true);
    partial->setWordWrap(true);
    layout->addWidget(partial);
  }
  if (!prompt.installedVersion.isEmpty() && install) {
    auto *upgrade = new QLabel(I18n::text(QStringLiteral("extensions.install.confirm_upgrade"))
                                   .arg(prompt.installedVersion, prompt.version), dialog);
    upgrade->setObjectName(QStringLiteral("settings-row-description"));
    upgrade->setWordWrap(true);
    layout->addWidget(upgrade);
  }
  QStringList lines = siteAccessDescriptions(prompt.origins);
  for (const QString &permission : prompt.permissions) {
    const QString described = permissionDescription(permission);
    // An update or a request names every permission it adds.
    if (!described.isEmpty()) lines.append(described);
    else if (!install) lines.append(permission);
  }
  if (!prompt.theme) {
    auto *intro = new QLabel(lines.isEmpty() ? I18n::text(QStringLiteral("extensions.install.confirm_no_permissions"))
                                             : I18n::text(QStringLiteral("extensions.install.confirm_permissions")),
                             dialog);
    intro->setObjectName(QStringLiteral("settings-row-title"));
    layout->addWidget(intro);
    for (const QString &line : lines) {
      auto *item = new QLabel(QStringLiteral("•  ") + line, dialog);
      item->setObjectName(QStringLiteral("settings-row-description"));
      item->setWordWrap(true);
      layout->addWidget(item);
    }
  }
  if (install && !prompt.theme) {
    auto *allowPrivate = new QCheckBox(I18n::text(QStringLiteral("extensions.install.allow_private")), dialog);
    allowPrivate->setObjectName(QStringLiteral("extensions-install-private"));
    allowPrivate->setChecked(prompt.privateBrowsingAllowed);
    layout->addWidget(allowPrivate);
  }
  auto *buttons = new QDialogButtonBox(dialog);
  const QString acceptKey = prompt.kind == QLatin1String("update")     ? QStringLiteral("extensions.install.update")
                            : prompt.kind == QLatin1String("optional") ? QStringLiteral("extensions.install.allow")
                                                                       : QStringLiteral("extensions.install.add");
  auto *add = buttons->addButton(I18n::text(acceptKey), QDialogButtonBox::AcceptRole);
  add->setObjectName(QStringLiteral("settings-primary-pill-btn"));
  auto *cancel = buttons->addButton(I18n::text(QStringLiteral("common.cancel")), QDialogButtonBox::RejectRole);
  cancel->setDefault(true);
  QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
  layout->addWidget(buttons);
  dialog->setMinimumWidth(440);
  return dialog;
}

bool ExtensionsPage::allowsPrivate(QDialog *dialog) {
  auto *box = dialog ? dialog->findChild<QCheckBox *>(QStringLiteral("extensions-install-private")) : nullptr;
  return box && box->isChecked();
}

QString ExtensionsPage::permissionDescription(const QString &permission) {
  // Firefox's install prompt lists these; the others (storage, alarms,
  // contextMenus, webRequest, ...) need no confirmation.
  static const QList<QPair<QString, QString>> keys = {
      {QStringLiteral("bookmarks"), QStringLiteral("extensions.permission.bookmarks")},
      {QStringLiteral("browserSettings"), QStringLiteral("extensions.permission.browser_settings")},
      {QStringLiteral("browsingData"), QStringLiteral("extensions.permission.browsing_data")},
      {QStringLiteral("clipboardRead"), QStringLiteral("extensions.permission.clipboard_read")},
      {QStringLiteral("clipboardWrite"), QStringLiteral("extensions.permission.clipboard_write")},
      {QStringLiteral("declarativeNetRequest"), QStringLiteral("extensions.permission.declarative_net_request")},
      {QStringLiteral("downloads"), QStringLiteral("extensions.permission.downloads")},
      {QStringLiteral("downloads.open"), QStringLiteral("extensions.permission.downloads_open")},
      {QStringLiteral("geolocation"), QStringLiteral("extensions.permission.geolocation")},
      {QStringLiteral("history"), QStringLiteral("extensions.permission.history")},
      {QStringLiteral("management"), QStringLiteral("extensions.permission.management")},
      {QStringLiteral("nativeMessaging"), QStringLiteral("extensions.permission.native_messaging")},
      {QStringLiteral("notifications"), QStringLiteral("extensions.permission.notifications")},
      {QStringLiteral("privacy"), QStringLiteral("extensions.permission.privacy")},
      {QStringLiteral("proxy"), QStringLiteral("extensions.permission.proxy")},
      {QStringLiteral("sessions"), QStringLiteral("extensions.permission.sessions")},
      {QStringLiteral("tabs"), QStringLiteral("extensions.permission.tabs")},
      {QStringLiteral("topSites"), QStringLiteral("extensions.permission.top_sites")},
      {QStringLiteral("webNavigation"), QStringLiteral("extensions.permission.web_navigation")},
  };
  for (const auto &[name, key] : keys)
    if (name == permission) return I18n::text(key);
  return {};
}

QStringList ExtensionsPage::siteAccessDescriptions(const QStringList &origins) {
  for (const QString &origin : origins)
    if (allSites(origin)) return {I18n::text(QStringLiteral("extensions.site_access.all"))};
  QStringList hosts;
  for (const QString &origin : origins) {
    const QString host = patternHost(origin);
    if (!host.isEmpty() && !hosts.contains(host)) hosts.append(host);
  }
  QStringList lines;
  for (int i = 0; i < hosts.size() && i < 4; ++i)
    lines.append(I18n::text(QStringLiteral("extensions.site_access.site")).arg(hosts.at(i)));
  if (hosts.size() > 4)
    lines.append(I18n::text(QStringLiteral("extensions.site_access.more")).arg(hosts.size() - 4));
  return lines;
}

QString ExtensionsPage::installErrorText(const QString &statusOrCode, const QString &file, const QString &name,
                                         const QString &id) {
  const QString subject = name.isEmpty() ? file : name;
  if (statusOrCode == QLatin1String("unsigned"))
    return I18n::text(QStringLiteral("extensions.install.error_unsigned")).arg(subject);
  if (statusOrCode == QLatin1String("not-allowed") || statusOrCode == QLatin1String("extension-not-allowed"))
    return I18n::text(QStringLiteral("extensions.install.error_not_allowed")).arg(subject, id.isEmpty() ? file : id);
  if (statusOrCode == QLatin1String("corrupt"))
    return I18n::text(QStringLiteral("extensions.install.error_corrupt")).arg(file);
  if (statusOrCode == QLatin1String("incompatible"))
    return I18n::text(QStringLiteral("extensions.install.error_incompatible")).arg(subject);
  if (statusOrCode == QLatin1String("unsupported"))
    return I18n::text(QStringLiteral("extensions.install.error_unsupported")).arg(file);
  if (statusOrCode == QLatin1String("file-too-large"))
    return I18n::text(QStringLiteral("extensions.install.error_too_large")).arg(file);
  if (statusOrCode == QLatin1String("file-unreadable"))
    return I18n::text(QStringLiteral("extensions.install.error_unreadable")).arg(file);
  // Installs from web pages (addons.mozilla.org).
  if (statusOrCode == QLatin1String("origin-not-allowed"))
    return I18n::text(QStringLiteral("extensions.install.error_origin")).arg(subject);
  if (statusOrCode == QLatin1String("private-window"))
    return I18n::text(QStringLiteral("extensions.install.error_private")).arg(subject);
  if (statusOrCode == QLatin1String("busy"))
    return I18n::text(QStringLiteral("extensions.install.error_busy")).arg(subject);
  return I18n::text(QStringLiteral("extensions.install.error_failed")).arg(subject);
}

ExtensionsPage::ExtensionsPage(Hooks hooks, QWidget *parent) : QWidget(parent), hooks_(std::move(hooks)) {
  setObjectName(QStringLiteral("settings-page"));
  auto *root = new QHBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  // The sidebar (about:addons' categories): DaliNira's icon and "Add-ons",
  // the categories, then DaliNira Settings and Add-ons Support.
  auto *nav = new QFrame(this);
  nav->setObjectName(QStringLiteral("settings-sidebar"));
  nav->setProperty("extensionsNav", true);
  nav->setMinimumWidth(220);
  nav->setMaximumWidth(252);
  nav->setStyleSheet(QStringLiteral(
      "QListWidget#settings-sidebar { border:0; padding:0; background:transparent; }"
      "QPushButton#extensions-page-link { background:transparent; border:0; border-radius:17px; text-align:left;"
      " padding:8px 12px; color:palette(text); }"
      "QPushButton#extensions-page-link:hover { background:rgba(127,140,155,0.18); }"
      "QLabel#extensions-page-brand { font-size:19px; font-weight:650; }"));
  auto *navLayout = new QVBoxLayout(nav);
  navLayout->setContentsMargins(8, 16, 8, 14);
  navLayout->setSpacing(10);
  auto *brand = new QHBoxLayout();
  brand->setContentsMargins(10, 0, 6, 8);
  brand->setSpacing(10);
  brandIcon_ = new QLabel(nav);
  brandIcon_->setObjectName(QStringLiteral("extensions-page-brand-icon"));
  brandIcon_->setFixedSize(32, 32);
  brandIcon_->setPixmap(BrowserIcons::appIcon().pixmap(32, 32));
  brand->addWidget(brandIcon_);
  title_ = new QLabel(nav);
  title_->setObjectName(QStringLiteral("extensions-page-brand"));
  brand->addWidget(title_, 1);
  navLayout->addLayout(brand);

  sidebar_ = new QListWidget(nav);
  sidebar_->setObjectName(QStringLiteral("settings-sidebar"));
  sidebar_->setIconSize(QSize(18, 18));
  sidebar_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  sidebar_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  sidebar_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
  const auto addCategory = [this](BrowserIcon icon, const char *category) {
    auto *item = new QListWidgetItem(BrowserIcons::icon(icon), QString(), sidebar_);
    item->setData(Qt::UserRole, QString::fromLatin1(category));
  };
  addCategory(BrowserIcon::Bookmark, "recommendations");
  addCategory(BrowserIcon::Extensions, "extensions");
  addCategory(BrowserIcon::Appearance, "themes");
  sidebar_->setCurrentRow(1);
  connect(sidebar_, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
    if (!item) return;
    const QString category = item->data(Qt::UserRole).toString();
    if (category == QLatin1String("recommendations")) showRecommendations();
    else if (category == QLatin1String("themes")) showThemes();
    else showList();
  });
  navLayout->addWidget(sidebar_, 1);

  const auto link = [nav, navLayout](BrowserIcon icon, const char *property) {
    auto *button = new QPushButton(nav);
    button->setObjectName(QStringLiteral("extensions-page-link"));
    button->setProperty(property, true);
    button->setIcon(BrowserIcons::icon(icon));
    button->setIconSize(QSize(18, 18));
    button->setCursor(Qt::PointingHandCursor);
    navLayout->addWidget(button);
    return button;
  };
  settingsLink_ = link(BrowserIcon::Settings, "extensionsSettingsLink");
  settingsLink_->setEnabled(static_cast<bool>(hooks_.openSettings));
  connect(settingsLink_, &QPushButton::clicked, this, [this] {
    if (hooks_.openSettings) hooks_.openSettings({});
  });
  supportLink_ = link(BrowserIcon::Help, "extensionsSupportLink");
  supportLink_->setEnabled(!hooks_.readOnly && static_cast<bool>(hooks_.openAmo));
  connect(supportLink_, &QPushButton::clicked, this, [this] {
    if (!hooks_.readOnly && hooks_.openAmo) hooks_.openAmo(supportUrl());
  });
  root->addWidget(nav);

  auto *main = new QWidget(this);
  auto *mainLayout = new QVBoxLayout(main);
  mainLayout->setContentsMargins(0, 0, 0, 0);
  mainLayout->setSpacing(0);

  // "Find more add-ons" (about:addons' search): addons.mozilla.org's results
  // in a new Gecko tab, where "Add to Firefox" installs.
  // It sits above the content column, at its right edge, as in about:addons.
  auto *header = new QWidget(main);
  header->setObjectName(QStringLiteral("extensions-page-find-more"));
  auto *headerOuter = new QHBoxLayout(header);
  headerOuter->setContentsMargins(22, 16, 22, 0);
  headerOuter->addStretch(1);
  auto *headerColumn = new QWidget(header);
  headerColumn->setMaximumWidth(kContentMaxWidth);
  headerColumn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  auto *headerLayout = new QHBoxLayout(headerColumn);
  headerLayout->setContentsMargins(0, 0, 0, 0);
  headerLayout->setSpacing(10);
  headerOuter->addWidget(headerColumn, 2);
  headerOuter->addStretch(1);
  headerLayout->addStretch(1);
  findMoreLabel_ = new QLabel(header);
  findMoreLabel_->setObjectName(QStringLiteral("settings-row-title"));
  headerLayout->addWidget(findMoreLabel_);
  const bool canSearch = !hooks_.readOnly && static_cast<bool>(hooks_.openAmo);
  amoSearch_ = new QLineEdit(header);
  amoSearch_->setObjectName(QStringLiteral("extensions-amo-search"));
  amoSearch_->setClearButtonEnabled(true);
  amoSearch_->setMaxLength(200);
  amoSearch_->setMinimumWidth(220);
  amoSearch_->setMaximumWidth(320);
  amoSearch_->setEnabled(canSearch);
  connect(amoSearch_, &QLineEdit::returnPressed, this, &ExtensionsPage::searchAmo);
  headerLayout->addWidget(amoSearch_);
  amoSearchButton_ = new QPushButton(header);
  amoSearchButton_->setObjectName(QStringLiteral("settings-pill-btn"));
  amoSearchButton_->setProperty("extensionsAmoSearch", true);
  amoSearchButton_->setIcon(BrowserIcons::icon(BrowserIcon::Search));
  // Nothing typed: nothing to search (the button stays off).
  amoSearchButton_->setEnabled(false);
  connect(amoSearch_, &QLineEdit::textChanged, amoSearchButton_, [this, canSearch](const QString &text) {
    amoSearchButton_->setEnabled(canSearch && !text.trimmed().isEmpty());
  });
  connect(amoSearchButton_, &QPushButton::clicked, this, &ExtensionsPage::searchAmo);
  headerLayout->addWidget(amoSearchButton_);
  mainLayout->addWidget(header);

  views_ = new QStackedWidget(main);
  views_->setObjectName(QStringLiteral("settings-content"));

  // The list: "Manage your extensions", its tools menu, Enabled, Disabled,
  // Recommended extensions.
  Section list = makeSection(QString(), QString());
  if (auto *heading = list.page->findChild<QLabel *>(QStringLiteral("settings-heading"))) heading->hide();
  auto *listTop = new QWidget(list.page);
  auto *listTopLayout = new QHBoxLayout(listTop);
  listTopLayout->setContentsMargins(0, 0, 0, 0);
  listTopLayout->setSpacing(10);
  listHeading_ = new QLabel(listTop);
  listHeading_->setObjectName(QStringLiteral("settings-heading"));
  listHeading_->setProperty("extensionsListHeading", true);
  listHeading_->setWordWrap(true);
  listTopLayout->addWidget(listHeading_, 1);
  toolsButton_ = new QToolButton(listTop);
  toolsButton_->setObjectName(QStringLiteral("settings-chevron-btn"));
  toolsButton_->setProperty("extensionsTools", true);
  toolsButton_->setIcon(BrowserIcons::icon(BrowserIcon::Settings));
  toolsButton_->setIconSize(QSize(18, 18));
  toolsButton_->setAutoRaise(true);
  toolsButton_->setCursor(Qt::PointingHandCursor);
  toolsButton_->setPopupMode(QToolButton::InstantPopup);
  auto *tools = new QMenu(toolsButton_);
  tools->setObjectName(QStringLiteral("extensions-page-tools"));
  tools->setToolTipsVisible(true);
  checkAllAction_ = tools->addAction(QString());
  checkAllAction_->setObjectName(QStringLiteral("extensions-tools-check-updates"));
  connect(checkAllAction_, &QAction::triggered, this, [this] {
    if (!hooks_.readOnly && hooks_.checkAllUpdates) hooks_.checkAllUpdates();
  });
  tools->addSeparator();
  installAction_ = tools->addAction(BrowserIcons::icon(BrowserIcon::Download), QString());
  installAction_->setObjectName(QStringLiteral("extensions-tools-install-file"));
  connect(installAction_, &QAction::triggered, this, &ExtensionsPage::installFromFile);
  tools->addSeparator();
  autoUpdateAction_ = tools->addAction(QString());
  autoUpdateAction_->setObjectName(QStringLiteral("extensions-tools-auto-update"));
  autoUpdateAction_->setCheckable(true);
  connect(autoUpdateAction_, &QAction::triggered, this, [this](bool checked) {
    if (!hooks_.readOnly && hooks_.setAutoUpdate) hooks_.setAutoUpdate(checked);
    updateToolsMenu();
  });
  resetAutoUpdateAction_ = tools->addAction(QString());
  resetAutoUpdateAction_->setObjectName(QStringLiteral("extensions-tools-reset-auto-update"));
  connect(resetAutoUpdateAction_, &QAction::triggered, this, [this] {
    if (hooks_.readOnly || !hooks_.manage || !hooks_.extensions) return;
    for (const ExtensionInfo &info : hooks_.extensions())
      if (info.autoUpdate != QLatin1String("default")) hooks_.manage(info.id, QStringLiteral("auto_update_default"));
  });
  tools->addSeparator();
  // Extension keyboard shortcuts (commands) are not in DaliNira yet: shown,
  // off, saying so.
  shortcutsAction_ = tools->addAction(QString());
  shortcutsAction_->setObjectName(QStringLiteral("extensions-tools-shortcuts"));
  shortcutsAction_->setEnabled(false);
  connect(tools, &QMenu::aboutToShow, this, &ExtensionsPage::updateToolsMenu);
  toolsButton_->setMenu(tools);
  listTopLayout->addWidget(toolsButton_, 0, Qt::AlignTop);
  list.layout->addWidget(listTop);
  listDescription_ = new QLabel(list.page);
  listDescription_->setObjectName(QStringLiteral("settings-row-description"));
  listDescription_->setWordWrap(true);
  list.layout->addWidget(listDescription_);
  listHost_ = new QWidget(list.page);
  listHost_->setObjectName(QStringLiteral("extensions-page-list"));
  listLayout_ = new QVBoxLayout(listHost_);
  listLayout_->setContentsMargins(0, 0, 0, 0);
  listLayout_->setSpacing(18);
  list.layout->addWidget(listHost_);
  list.layout->addStretch(1);
  views_->addWidget(scrollFor(list.page, views_));

  // The details of one extension.
  Section details = makeSection(QString(), QString());
  if (auto *detailsHeading = details.page->findChild<QLabel *>(QStringLiteral("settings-heading")))
    detailsHeading->hide();
  detailsHost_ = new QWidget(details.page);
  detailsHost_->setObjectName(QStringLiteral("extensions-page-details"));
  detailsLayout_ = new QVBoxLayout(detailsHost_);
  detailsLayout_->setContentsMargins(0, 0, 0, 0);
  detailsLayout_->setSpacing(18);
  details.layout->addWidget(detailsHost_);
  details.layout->addStretch(1);
  views_->addWidget(scrollFor(details.page, views_));

  // Recommendations.
  Section recommended = makeSection(QString(), QString());
  recommendationsHeading_ = recommended.page->findChild<QLabel *>(QStringLiteral("settings-heading"));
  recommendationsHost_ = new QWidget(recommended.page);
  recommendationsHost_->setObjectName(QStringLiteral("extensions-page-recommendations"));
  recommendationsLayout_ = new QVBoxLayout(recommendationsHost_);
  recommendationsLayout_->setContentsMargins(0, 0, 0, 0);
  recommendationsLayout_->setSpacing(18);
  recommended.layout->addWidget(recommendationsHost_);
  recommended.layout->addStretch(1);
  views_->addWidget(scrollFor(recommended.page, views_));

  // Themes.
  Section themes = makeSection(QString(), QString());
  themesHeading_ = themes.page->findChild<QLabel *>(QStringLiteral("settings-heading"));
  themesHost_ = new QWidget(themes.page);
  themesHost_->setObjectName(QStringLiteral("extensions-page-themes"));
  themesLayout_ = new QVBoxLayout(themesHost_);
  themesLayout_->setContentsMargins(0, 0, 0, 0);
  themesLayout_->setSpacing(18);
  themes.layout->addWidget(themesHost_);
  themes.layout->addStretch(1);
  views_->addWidget(scrollFor(themes.page, views_));

  mainLayout->addWidget(views_, 1);
  root->addWidget(main, 1);

  connect(&dalinira::i18n::LanguageManager::instance(), &dalinira::i18n::LanguageManager::languageChanged, this,
          [this] { retranslate(); });
  retranslate();
  refreshAppearance();
}

void ExtensionsPage::retranslate() {
  title_->setText(I18n::text(QStringLiteral("extensions.page.nav_title")));
  sidebar_->setAccessibleName(I18n::text(QStringLiteral("extensions.page.sidebar_accessible")));
  static const QHash<QString, QString> categoryKeys{
      {QStringLiteral("recommendations"), QStringLiteral("extensions.page.recommendations")},
      {QStringLiteral("extensions"), QStringLiteral("extensions.toolbar.title")},
      {QStringLiteral("themes"), QStringLiteral("extensions.page.themes")}};
  for (int i = 0; i < sidebar_->count(); ++i) {
    QListWidgetItem *item = sidebar_->item(i);
    item->setText(I18n::text(categoryKeys.value(item->data(Qt::UserRole).toString())));
    item->setToolTip(item->text());
  }
  settingsLink_->setText(I18n::text(QStringLiteral("extensions.page.settings_link")));
  supportLink_->setText(I18n::text(QStringLiteral("extensions.page.support_link")));
  supportLink_->setToolTip(supportUrl().host());
  findMoreLabel_->setText(I18n::text(QStringLiteral("extensions.page.find_more")));
  amoSearch_->setPlaceholderText(I18n::text(QStringLiteral("extensions.page.find_more_placeholder")));
  amoSearch_->setAccessibleName(I18n::text(QStringLiteral("extensions.page.find_more")));
  amoSearchButton_->setText(I18n::text(QStringLiteral("extensions.page.find_more_button")));
  amoSearchButton_->setToolTip(I18n::text(QStringLiteral("extensions.page.find_more_tooltip")));
  listHeading_->setText(QStringLiteral("<h2>%1</h2>").arg(I18n::text(QStringLiteral("extensions.page.heading")).toHtmlEscaped()));
  listDescription_->setText(hooks_.readOnly ? I18n::text(QStringLiteral("extensions.page.read_only"))
                                            : I18n::text(QStringLiteral("extensions.page.description")));
  toolsButton_->setToolTip(I18n::text(QStringLiteral("extensions.page.tools")));
  toolsButton_->setAccessibleName(I18n::text(QStringLiteral("extensions.page.tools")));
  checkAllAction_->setText(I18n::text(QStringLiteral("extensions.page.check_all_updates")));
  installAction_->setText(installing_ ? I18n::text(QStringLiteral("extensions.install.preparing"))
                                      : I18n::text(QStringLiteral("extensions.page.install_file")));
  autoUpdateAction_->setText(I18n::text(QStringLiteral("extensions.page.auto_update")));
  resetAutoUpdateAction_->setText(I18n::text(QStringLiteral("extensions.page.reset_auto_update")));
  shortcutsAction_->setText(I18n::text(QStringLiteral("extensions.page.manage_shortcuts")));
  shortcutsAction_->setToolTip(I18n::text(QStringLiteral("extensions.page.manage_shortcuts_soon")));
  if (recommendationsHeading_)
    recommendationsHeading_->setText(
        QStringLiteral("<h2>%1</h2><p>%2</p>")
            .arg(I18n::text(QStringLiteral("extensions.page.personalize_heading")).toHtmlEscaped(),
                 I18n::text(QStringLiteral("extensions.page.personalize_desc")).toHtmlEscaped()));
  if (themesHeading_)
    themesHeading_->setText(QStringLiteral("<h2>%1</h2>")
                                .arg(I18n::text(QStringLiteral("extensions.page.themes_heading")).toHtmlEscaped()));
  updateToolsMenu();
  rebuildList();
  rebuildDetails();
  rebuildRecommendations();
  rebuildThemes();
}

void ExtensionsPage::updateToolsMenu() {
  const bool canChange = !hooks_.readOnly;
  checkAllAction_->setEnabled(canChange && static_cast<bool>(hooks_.checkAllUpdates));
  installAction_->setEnabled(canChange && !installing_ && static_cast<bool>(hooks_.prepareInstall));
  autoUpdateAction_->setEnabled(canChange && static_cast<bool>(hooks_.setAutoUpdate));
  {
    const QSignalBlocker block(autoUpdateAction_);
    autoUpdateAction_->setChecked(hooks_.autoUpdate ? hooks_.autoUpdate() : true);
  }
  resetAutoUpdateAction_->setEnabled(canChange && static_cast<bool>(hooks_.manage) &&
                                     static_cast<bool>(hooks_.extensions));
}

void ExtensionsPage::searchAmo() {
  if (hooks_.readOnly || !hooks_.openAmo || amoSearch_->text().trimmed().isEmpty()) return;
  hooks_.openAmo(amoSearchUrl(amoSearch_->text(), dalinira::i18n::LanguageManager::instance().activeLanguageCode()));
}

void ExtensionsPage::refreshAppearance() {
  applySettingsAppearance(this);
  if (brandIcon_) brandIcon_->setPixmap(BrowserIcons::appIcon().pixmap(32, 32));
  refresh();
  rebuildThemes();
}

void ExtensionsPage::refresh() {
  updateToolsMenu();
  rebuildList();
  rebuildDetails();
  rebuildRecommendations();
  rebuildThemes();
}

QList<dalinira::engine::ThemeAddonInfo> ExtensionsPage::firefoxThemes() const {
  return hooks_.firefoxThemes ? hooks_.firefoxThemes() : QList<dalinira::engine::ThemeAddonInfo>{};
}

void ExtensionsPage::selectCategory(const QString &category) {
  for (int i = 0; i < sidebar_->count(); ++i) {
    if (sidebar_->item(i)->data(Qt::UserRole).toString() == category) {
      sidebar_->setCurrentRow(i);
      return;
    }
  }
}

void ExtensionsPage::showList() {
  detailsId_.clear();
  views_->setCurrentIndex(0);
  selectCategory(QStringLiteral("extensions"));
}

void ExtensionsPage::showRecommendations() {
  detailsId_.clear();
  views_->setCurrentIndex(2);
  selectCategory(QStringLiteral("recommendations"));
}

void ExtensionsPage::showThemes() {
  detailsId_.clear();
  views_->setCurrentIndex(3);
  selectCategory(QStringLiteral("themes"));
}

void ExtensionsPage::showDetails(const QString &id) {
  const QList<ExtensionInfo> extensions = hooks_.extensions ? hooks_.extensions() : QList<ExtensionInfo>{};
  const bool installed = std::any_of(extensions.begin(), extensions.end(),
                                     [&id](const ExtensionInfo &info) { return info.id == id; });
  if (id.isEmpty() || !installed) {
    showList();
    return;
  }
  detailsId_ = id;
  rebuildDetails();
  views_->setCurrentIndex(1);
  selectCategory(QStringLiteral("extensions"));
}

bool ExtensionsPage::askConfirm(const QString &title, const QString &text) {
  if (hooks_.confirm) return hooks_.confirm(this, title, text);
  return QMessageBox::question(this, title, text, QMessageBox::Yes | QMessageBox::No, QMessageBox::No) ==
         QMessageBox::Yes;
}

void ExtensionsPage::showMessage(const QString &text, bool error) {
  const QString title = error ? I18n::text(QStringLiteral("extensions.install.error_title"))
                              : I18n::text(QStringLiteral("extensions.page.title"));
  if (hooks_.notify) {
    hooks_.notify(this, title, text, error);
    return;
  }
  if (error) QMessageBox::warning(this, title, text);
  else QMessageBox::information(this, title, text);
}

void ExtensionsPage::removeExtension(const QString &id, const QString &name) {
  if (hooks_.readOnly || !hooks_.manage) return;
  if (askConfirm(name, I18n::text(QStringLiteral("settings.extensions.remove_confirm")).arg(name)))
    hooks_.manage(id, QStringLiteral("uninstall"));
}

QWidget *ExtensionsPage::policyCard(QWidget *parent) {
  auto *card = makeCard(parent, I18n::text(QStringLiteral("settings.extensions.policy_card")));
  card->setProperty("extensionsPolicyCard", true);
  addRow(card, settingRow(card, I18n::text(QStringLiteral("settings.extensions.policy_signing_title")),
                          I18n::text(QStringLiteral("settings.extensions.policy_signing_desc")), nullptr,
                          BrowserIcon::Privacy, true));
  addRow(card, settingRow(card, I18n::text(QStringLiteral("settings.extensions.policy_curated_title")),
                          I18n::text(QStringLiteral("settings.extensions.policy_curated_desc")), nullptr,
                          BrowserIcon::Tools, true));
  return card;
}

QWidget *ExtensionsPage::extensionRow(const ExtensionInfo &info, QWidget *parent) {
  auto *row = new ClickableFrame(parent);
  row->setObjectName(QStringLiteral("settings-row"));
  row->setProperty("extensionId", info.id);
  row->setCursor(Qt::PointingHandCursor);
  row->setFocusPolicy(Qt::StrongFocus);
  row->setAccessibleName(info.name);
  const QString id = info.id;
  row->clicked = [this, id] { showDetails(id); };
  auto *layout = new QHBoxLayout(row);
  layout->setContentsMargins(18, 14, 18, 14);
  layout->setSpacing(14);
  layout->addWidget(iconLabel(info.icon, 32, row), 0, Qt::AlignTop);

  auto *text = new QVBoxLayout();
  text->setContentsMargins(0, 0, 0, 0);
  text->setSpacing(4);
  auto *titleLine = new QHBoxLayout();
  titleLine->setSpacing(8);
  auto *name = new QLabel(info.name, row);
  name->setObjectName(QStringLiteral("settings-row-title"));
  titleLine->addWidget(name);
  if (!info.version.isEmpty()) {
    auto *version = new QLabel(info.version, row);
    version->setObjectName(QStringLiteral("settings-row-description"));
    titleLine->addWidget(version);
  }
  if (info.userDisabled || !info.enabled) {
    auto *badge = new QLabel(I18n::text(QStringLiteral("settings.extensions.status_disabled")), row);
    badge->setObjectName(QStringLiteral("settings-mode-badge"));
    titleLine->addWidget(badge);
  }
  if (info.support == QLatin1String("partial")) {
    auto *badge = new QLabel(I18n::text(QStringLiteral("extensions.page.partial_badge")), row);
    badge->setObjectName(QStringLiteral("settings-mode-badge"));
    badge->setProperty("extensionsPartial", true);
    badge->setToolTip(I18n::text(QStringLiteral("extensions.install.partial_missing"))
                          .arg(info.unsupported.join(QStringLiteral(", "))));
    titleLine->addWidget(badge);
  }
  if (!info.updateAvailable.isEmpty()) {
    auto *badge = new QLabel(I18n::text(QStringLiteral("extensions.page.update_badge")), row);
    badge->setObjectName(QStringLiteral("settings-mode-badge"));
    badge->setToolTip(I18n::text(QStringLiteral("extensions.update.available"))
                          .arg(info.name, info.updateAvailable, info.version));
    titleLine->addWidget(badge);
  }
  titleLine->addStretch(1);
  text->addLayout(titleLine);
  if (!info.description.isEmpty()) {
    auto *description = new QLabel(info.description, row);
    description->setObjectName(QStringLiteral("settings-row-description"));
    description->setWordWrap(true);
    text->addWidget(description);
  }
  layout->addLayout(text, 1);

  auto *toggle = new GlowToggleSwitch(row);
  toggle->setObjectName(QStringLiteral("extensions-page-toggle"));
  toggle->setChecked(!info.userDisabled);
  toggle->setEnabled(!hooks_.readOnly && info.canToggle && static_cast<bool>(hooks_.manage));
  toggle->setAccessibleName(I18n::text(QStringLiteral("extensions.enabled")) + QStringLiteral(": ") + info.name);
  connect(toggle, &QCheckBox::toggled, this, [this, id](bool checked) {
    if (hooks_.manage) hooks_.manage(id, checked ? QStringLiteral("enable") : QStringLiteral("disable"));
  });
  layout->addWidget(toggle, 0, Qt::AlignVCenter);

  auto *more = new QToolButton(row);
  more->setObjectName(QStringLiteral("settings-more-btn"));
  more->setProperty("extensionMore", true);
  more->setIcon(BrowserIcons::icon(BrowserIcon::MoreVertical));
  more->setIconSize(QSize(18, 18));
  more->setAutoRaise(true);
  more->setCursor(Qt::PointingHandCursor);
  more->setToolTip(I18n::text(QStringLiteral("extensions.toolbar.more")));
  more->setAccessibleName(I18n::text(QStringLiteral("extensions.toolbar.more")) + QStringLiteral(": ") + info.name);
  more->setPopupMode(QToolButton::InstantPopup);
  auto *menu = new QMenu(more);
  menu->setObjectName(QStringLiteral("extensions-page-menu"));
  auto *options = menu->addAction(I18n::text(QStringLiteral("extensions.toolbar.options")));
  options->setObjectName(QStringLiteral("extensions-page-menu-options"));
  options->setEnabled(info.enabled && info.hasOptions() && static_cast<bool>(hooks_.manage));
  connect(options, &QAction::triggered, this, [this, id] { if (hooks_.manage) hooks_.manage(id, QStringLiteral("open_options")); });
  auto *detailsAction = menu->addAction(I18n::text(QStringLiteral("extensions.page.details")));
  detailsAction->setObjectName(QStringLiteral("extensions-page-menu-details"));
  connect(detailsAction, &QAction::triggered, this, [this, id] { showDetails(id); });
  auto *check = menu->addAction(I18n::text(QStringLiteral("settings.extensions.check_updates")));
  check->setObjectName(QStringLiteral("extensions-page-menu-check-update"));
  check->setEnabled(!hooks_.readOnly && info.policyAllowed && static_cast<bool>(hooks_.checkUpdate));
  connect(check, &QAction::triggered, this, [this, id] { if (hooks_.checkUpdate) hooks_.checkUpdate(id); });
  menu->addSeparator();
  auto *remove = menu->addAction(I18n::text(QStringLiteral("common.remove")));
  remove->setObjectName(QStringLiteral("extensions-page-menu-remove"));
  remove->setEnabled(!hooks_.readOnly && info.removable && static_cast<bool>(hooks_.manage));
  const QString extensionName = info.name;
  connect(remove, &QAction::triggered, this, [this, id, extensionName] { removeExtension(id, extensionName); });
  more->setMenu(menu);
  layout->addWidget(more, 0, Qt::AlignVCenter);
  return row;
}

void ExtensionsPage::rebuildList() {
  if (!listLayout_) return;
  clearLayout(listLayout_);
  const QList<ExtensionInfo> extensions = hooks_.extensions ? hooks_.extensions() : QList<ExtensionInfo>{};
  // about:addons' sections: Enabled, then Disabled (when there is one).
  QList<ExtensionInfo> enabled;
  QList<ExtensionInfo> disabled;
  for (const ExtensionInfo &info : extensions) (info.userDisabled || !info.enabled ? disabled : enabled).append(info);
  auto *card = makeCard(listHost_, I18n::text(QStringLiteral("extensions.page.enabled_section")));
  card->setProperty("extensionsInstalledCard", true);
  card->setProperty("extensionsSection", QStringLiteral("enabled"));
  if (enabled.isEmpty()) {
    auto *empty = new QLabel(I18n::text(extensions.isEmpty() ? QStringLiteral("settings.extensions.empty")
                                                             : QStringLiteral("extensions.page.none_enabled")),
                             card);
    empty->setObjectName(QStringLiteral("settings-site-empty"));
    empty->setProperty("extensionsEmpty", true);
    empty->setWordWrap(true);
    empty->setContentsMargins(18, 16, 18, 16);
    addRow(card, empty);
  }
  for (const ExtensionInfo &info : enabled) addRow(card, extensionRow(info, card));
  listLayout_->addWidget(card);
  if (!disabled.isEmpty()) {
    auto *off = makeCard(listHost_, I18n::text(QStringLiteral("extensions.page.disabled_section")));
    off->setProperty("extensionsSection", QStringLiteral("disabled"));
    for (const ExtensionInfo &info : disabled) addRow(off, extensionRow(info, off));
    listLayout_->addWidget(off);
  }
  if (QWidget *recommended = recommendationsCard(listHost_, extensions)) listLayout_->addWidget(recommended);
  listLayout_->addWidget(policyCard(listHost_));
  listLayout_->addWidget(explorePromo(listHost_));
}

QWidget *ExtensionsPage::recommendationsCard(QWidget *parent, const QList<ExtensionInfo> &installed) {
  // About:addons' "Recommended Extensions" under the installed ones: the
  // tested extensions not installed yet, one card each. A fixed local list:
  // nothing is sent to Mozilla to choose it.
  QList<Recommendation> missing;
  for (const Recommendation &recommendation : recommendations()) {
    const bool present = std::any_of(installed.begin(), installed.end(),
                                     [&recommendation](const ExtensionInfo &info) { return info.id == recommendation.id; });
    if (!present) missing.append(recommendation);
  }
  if (missing.isEmpty()) return nullptr;
  auto *section = new QWidget(parent);
  section->setProperty("extensionsRecommendedCard", true);
  auto *layout = new QVBoxLayout(section);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(12);
  auto *heading = new QLabel(I18n::text(QStringLiteral("extensions.page.recommended_heading")), section);
  heading->setObjectName(QStringLiteral("settings-section-subheading"));
  layout->addWidget(heading);
  for (const Recommendation &recommendation : missing) layout->addWidget(recommendationCard(recommendation, section));
  return section;
}

QWidget *ExtensionsPage::recommendationCard(const Recommendation &recommendation, QWidget *parent) {
  // about:addons' recommended add-on card: icon, name and author (links to
  // its addons.mozilla.org page), what it does, its rating and users, and
  // "Add to Firefox" (here: that page in a new tab, whose Add installs).
  const bool canOpen = !hooks_.readOnly && static_cast<bool>(hooks_.openAmo);
  const QString slug = recommendation.slug;
  const auto openPage = [this, slug] {
    if (!hooks_.readOnly && hooks_.openAmo)
      hooks_.openAmo(amoAddonUrl(slug, dalinira::i18n::LanguageManager::instance().activeLanguageCode()));
  };
  const auto link = [canOpen](const QString &text) {
    return canOpen ? QStringLiteral("<a href=\"amo\" style=\"color:palette(link);\">%1</a>").arg(text.toHtmlEscaped())
                   : text.toHtmlEscaped();
  };
  auto *card = makeCard(parent);
  card->setProperty("recommendedId", recommendation.id);
  auto *layout = new QHBoxLayout();
  layout->setContentsMargins(18, 16, 18, 16);
  layout->setSpacing(14);
  layout->addWidget(iconLabel(recommendationIcon(recommendation), 40, card), 0, Qt::AlignTop);
  auto *text = new QVBoxLayout();
  text->setSpacing(3);
  auto *titleLine = new QHBoxLayout();
  titleLine->setSpacing(8);
  auto *name = new QLabel(canOpen ? QStringLiteral("<a href=\"amo\" style=\"color:palette(text); text-decoration:none;\">%1</a>")
                                        .arg(recommendation.name.toHtmlEscaped())
                                  : recommendation.name.toHtmlEscaped(),
                          card);
  name->setObjectName(QStringLiteral("settings-row-title"));
  name->setProperty("extensionsRecommendedName", true);
  name->setTextFormat(Qt::RichText);
  name->setCursor(canOpen ? Qt::PointingHandCursor : Qt::ArrowCursor);
  name->setToolTip(canOpen ? I18n::text(QStringLiteral("extensions.page.open_amo_page")) : QString());
  connect(name, &QLabel::linkActivated, this, openPage);
  titleLine->addWidget(name);
  auto *badge = new QLabel(I18n::text(QStringLiteral("extensions.details.support_tested_badge")), card);
  badge->setObjectName(QStringLiteral("settings-mode-badge"));
  titleLine->addWidget(badge);
  titleLine->addStretch(1);
  text->addLayout(titleLine);
  auto *author = new QLabel(I18n::text(QStringLiteral("extensions.page.by_author"))
                                .toHtmlEscaped()
                                .replace(QStringLiteral("%1"), link(recommendation.author)),
                            card);
  author->setObjectName(QStringLiteral("settings-row-description"));
  author->setProperty("extensionsRecommendedAuthor", true);
  author->setTextFormat(Qt::RichText);
  author->setToolTip(canOpen ? I18n::text(QStringLiteral("extensions.page.open_amo_page")) : QString());
  connect(author, &QLabel::linkActivated, this, openPage);
  text->addWidget(author);
  auto *description = new QLabel(I18n::text(recommendation.descriptionKey), card);
  description->setObjectName(QStringLiteral("settings-row-title"));
  description->setProperty("extensionsRecommendedDescription", true);
  description->setWordWrap(true);
  text->addSpacing(6);
  text->addWidget(description);
  if (recommendation.users > 0) {
    // Its rating and users, as addons.mozilla.org showed them on kStatsDate.
    auto *stats = new QHBoxLayout();
    stats->setContentsMargins(0, 8, 0, 0);
    stats->setSpacing(24);
    auto *stars = new StarRating(recommendation.rating, card);
    const QLocale locale(dalinira::i18n::LanguageManager::instance().activeLanguageCode());
    const QString statsTip = I18n::text(QStringLiteral("extensions.page.stats_tooltip"))
                                 .arg(locale.toString(recommendation.rating, 'f', 1),
                                      locale.toString(recommendation.ratingCount),
                                      QString::fromLatin1(kStatsDate));
    stars->setToolTip(statsTip);
    stars->setAccessibleName(statsTip);
    stats->addWidget(stars, 0, Qt::AlignVCenter);
    auto *users = new QLabel(I18n::text(QStringLiteral("extensions.page.users")).arg(locale.toString(recommendation.users)),
                             card);
    users->setObjectName(QStringLiteral("settings-row-description"));
    users->setProperty("extensionsRecommendedUsers", recommendation.users);
    users->setToolTip(statsTip);
    stats->addWidget(users, 0, Qt::AlignVCenter);
    stats->addStretch(1);
    text->addLayout(stats);
  }
  layout->addLayout(text, 1);
  auto *add = new QPushButton(I18n::text(QStringLiteral("extensions.page.add_to_dalinira")), card);
  add->setObjectName(QStringLiteral("settings-pill-btn"));
  add->setProperty("extensionsRecommendedAdd", recommendation.slug);
  add->setCursor(Qt::PointingHandCursor);
  add->setEnabled(canOpen);
  add->setToolTip(I18n::text(QStringLiteral("extensions.page.add_to_dalinira_tooltip")));
  add->setAccessibleName(I18n::text(QStringLiteral("extensions.page.add_to_dalinira")) + QStringLiteral(": ") +
                         recommendation.name);
  connect(add, &QPushButton::clicked, this, openPage);
  layout->addWidget(add, 0, Qt::AlignTop);
  cardLayout(card)->addLayout(layout);
  return card;
}

QWidget *ExtensionsPage::explorePromo(QWidget *parent) {
  // about:addons' "Find your next favorite extension": addons.mozilla.org's
  // home page in a new tab.
  auto *card = makeCard(parent);
  card->setProperty("extensionsExplorePromo", true);
  auto *layout = new QHBoxLayout();
  layout->setContentsMargins(24, 20, 24, 20);
  layout->setSpacing(18);
  auto *text = new QVBoxLayout();
  text->setSpacing(6);
  auto *title = new QLabel(I18n::text(QStringLiteral("extensions.page.explore_title")), card);
  title->setObjectName(QStringLiteral("settings-section-subheading"));
  title->setWordWrap(true);
  text->addWidget(title);
  auto *description = new QLabel(I18n::text(QStringLiteral("extensions.page.explore_desc")), card);
  description->setObjectName(QStringLiteral("settings-row-description"));
  description->setWordWrap(true);
  text->addWidget(description);
  auto *explore = new QPushButton(I18n::text(QStringLiteral("extensions.page.explore_button")), card);
  explore->setObjectName(QStringLiteral("settings-pill-btn"));
  explore->setProperty("extensionsExplore", true);
  explore->setCursor(Qt::PointingHandCursor);
  explore->setEnabled(!hooks_.readOnly && static_cast<bool>(hooks_.openAmo));
  connect(explore, &QPushButton::clicked, this, [this] {
    if (!hooks_.readOnly && hooks_.openAmo)
      hooks_.openAmo(amoHomeUrl(dalinira::i18n::LanguageManager::instance().activeLanguageCode()));
  });
  auto *buttonRow = new QHBoxLayout();
  buttonRow->setContentsMargins(0, 8, 0, 0);
  buttonRow->addWidget(explore);
  buttonRow->addStretch(1);
  text->addLayout(buttonRow);
  layout->addLayout(text, 1);
  // DaliNira's icon among puzzle pieces (about:addons draws its fox).
  auto *art = new QWidget(card);
  art->setFixedSize(150, 110);
  auto *logo = new QLabel(art);
  logo->setPixmap(BrowserIcons::appIcon().pixmap(72, 72));
  logo->setGeometry(39, 19, 72, 72);
  const struct {
    int x, y, size;
  } pieces[] = {{4, 18, 24}, {118, 30, 22}, {18, 78, 18}, {112, 80, 16}};
  for (const auto &piece : pieces) {
    auto *icon = new QLabel(art);
    icon->setPixmap(BrowserIcons::icon(BrowserIcon::Extensions).pixmap(piece.size, piece.size));
    icon->setGeometry(piece.x, piece.y, piece.size, piece.size);
  }
  layout->addWidget(art, 0, Qt::AlignVCenter);
  cardLayout(card)->addLayout(layout);
  return card;
}

void ExtensionsPage::rebuildRecommendations() {
  // about:addons' Recommendations: what it is, a notice, then add-on and
  // theme cards. DaliNira's: the tested extensions not installed and two
  // of its own themes; nothing comes from (or goes to) Mozilla.
  if (!recommendationsLayout_) return;
  clearLayout(recommendationsLayout_);
  auto *notice = makeCard(recommendationsHost_);
  notice->setProperty("extensionsRecommendationsNotice", true);
  addRow(notice, settingRow(notice, I18n::text(QStringLiteral("extensions.page.recommended_notice")), {}, nullptr,
                            BrowserIcon::Info, true));
  recommendationsLayout_->addWidget(notice);
  const QList<ExtensionInfo> extensions = hooks_.extensions ? hooks_.extensions() : QList<ExtensionInfo>{};
  QList<Recommendation> missing;
  for (const Recommendation &recommendation : recommendations()) {
    const bool present = std::any_of(extensions.begin(), extensions.end(),
                                     [&recommendation](const ExtensionInfo &info) { return info.id == recommendation.id; });
    if (!present) missing.append(recommendation);
  }
  // Two DaliNira themes not in use, among the extensions (as Firefox mixes
  // themes into its recommendations).
  QStringList themes;
  const QString active = dalinira::theme::activeThemeId();
  for (const auto &theme : dalinira::theme::builtinThemes())
    if (theme.category == QLatin1String("gradient") && theme.id != active && themes.size() < 2) themes.append(theme.id);
  int themeIndex = 0;
  for (int i = 0; i < missing.size(); ++i) {
    if ((i == 0 || i == 3) && themeIndex < themes.size())
      recommendationsLayout_->addWidget(themeCard(themes.at(themeIndex++), true, recommendationsHost_));
    recommendationsLayout_->addWidget(recommendationCard(missing.at(i), recommendationsHost_));
  }
  while (themeIndex < themes.size())
    recommendationsLayout_->addWidget(themeCard(themes.at(themeIndex++), true, recommendationsHost_));
  if (missing.isEmpty()) {
    auto *done = makeCard(recommendationsHost_);
    auto *label = new QLabel(I18n::text(QStringLiteral("extensions.page.recommended_all_installed")), done);
    label->setObjectName(QStringLiteral("settings-site-empty"));
    label->setWordWrap(true);
    label->setContentsMargins(18, 16, 18, 16);
    addRow(done, label);
    recommendationsLayout_->addWidget(done);
  }
  recommendationsLayout_->addWidget(explorePromo(recommendationsHost_));
}

QWidget *ExtensionsPage::themeCard(const QString &themeId, bool large, QWidget *parent) {
  // A theme: its preview, its name, then Apply (Enabled when it is the one
  // in use).
  const dalinira::theme::ThemeDefinition theme = dalinira::theme::themeById(themeId);
  // While a Firefox theme is worn, no DaliNira theme is the enabled one.
  bool firefoxWorn = false;
  for (const auto &firefox : firefoxThemes()) firefoxWorn = firefoxWorn || firefox.active;
  const bool active = !firefoxWorn && dalinira::theme::activeThemeId() == theme.id;
  auto *card = makeCard(parent);
  card->setProperty("extensionsThemeId", theme.id);
  auto *layout = cardLayout(card);
  auto *previewBox = new QVBoxLayout();
  previewBox->setContentsMargins(large ? 0 : 8, large ? 0 : 8, large ? 0 : 8, 0);
  previewBox->addWidget(new ThemePreview(
      [theme] { return dalinira::theme::resolveTheme(theme, dalinira::layout::applicationUsesLightTheme()); },
      large ? 96 : 58, card));
  layout->addLayout(previewBox);
  auto *footer = new QHBoxLayout();
  footer->setContentsMargins(large ? 18 : 12, large ? 12 : 8, large ? 18 : 10, large ? 14 : 10);
  footer->setSpacing(8);
  auto *name = new QLabel(theme.displayName(), card);
  name->setObjectName(QStringLiteral("settings-row-title"));
  name->setProperty("extensionsThemeName", true);
  footer->addWidget(name, 1);
  if (active) {
    auto *badge = new QLabel(I18n::text(QStringLiteral("extensions.page.theme_active")), card);
    badge->setObjectName(QStringLiteral("settings-mode-badge"));
    badge->setProperty("extensionsThemeActive", true);
    footer->addWidget(badge);
  } else {
    auto *apply = new QPushButton(I18n::text(QStringLiteral("extensions.page.theme_apply")), card);
    apply->setObjectName(QStringLiteral("settings-pill-btn"));
    apply->setProperty("extensionsApplyTheme", theme.id);
    apply->setCursor(Qt::PointingHandCursor);
    apply->setEnabled(static_cast<bool>(hooks_.applyTheme));
    apply->setAccessibleName(I18n::text(QStringLiteral("extensions.page.theme_apply")) + QStringLiteral(": ") +
                             theme.displayName());
    const QString id = theme.id;
    connect(apply, &QPushButton::clicked, this, [this, id] {
      if (hooks_.applyTheme) hooks_.applyTheme(id);
      // The windows refresh this page (refreshAppearance); tests have none.
      QMetaObject::invokeMethod(this, [this] { rebuildThemes(); rebuildRecommendations(); }, Qt::QueuedConnection);
    });
    footer->addWidget(apply);
  }
  layout->addLayout(footer);
  return card;
}

QWidget *ExtensionsPage::firefoxThemeCard(const dalinira::engine::ThemeAddonInfo &theme, bool large,
                                          QWidget *parent) {
  // An installed Firefox theme: its colors as DaliNira paints them, then
  // Enable or Disable (Gecko wears one theme at a time) and Remove.
  auto *card = makeCard(parent);
  card->setProperty("extensionsFirefoxThemeId", theme.id);
  auto *layout = cardLayout(card);
  auto *previewBox = new QVBoxLayout();
  previewBox->setContentsMargins(large ? 0 : 8, large ? 0 : 8, large ? 0 : 8, 0);
  const dalinira::theme::FirefoxTheme colors = firefoxThemeOf(theme);
  previewBox->addWidget(
      new ThemePreview([colors] { return dalinira::theme::resolveFirefoxTheme(colors); }, large ? 96 : 58, card));
  layout->addLayout(previewBox);
  auto *footer = new QHBoxLayout();
  footer->setContentsMargins(large ? 18 : 12, large ? 12 : 8, large ? 18 : 10, large ? 14 : 10);
  footer->setSpacing(8);
  auto *text = new QVBoxLayout();
  text->setSpacing(2);
  auto *name = new QLabel(theme.name, card);
  name->setObjectName(QStringLiteral("settings-row-title"));
  name->setProperty("extensionsThemeName", true);
  name->setWordWrap(true);
  text->addWidget(name);
  footer->addLayout(text, 1);
  const bool canManage = !hooks_.readOnly && static_cast<bool>(hooks_.manage);
  const QString id = theme.id;
  const auto button = [&](const QString &key, const char *property, const QString &operation, bool primary) {
    auto *b = new QPushButton(I18n::text(key), card);
    b->setObjectName(primary ? QStringLiteral("settings-primary-pill-btn") : QStringLiteral("settings-pill-btn"));
    b->setProperty(property, id);
    b->setCursor(Qt::PointingHandCursor);
    b->setEnabled(canManage);
    b->setAccessibleName(I18n::text(key) + QStringLiteral(": ") + theme.name);
    const QString shown = theme.name;
    connect(b, &QPushButton::clicked, this, [this, id, operation, shown] {
      if (hooks_.readOnly || !hooks_.manage) return;
      if (operation == QLatin1String("uninstall") &&
          !askConfirm(shown, I18n::text(QStringLiteral("settings.extensions.remove_confirm")).arg(shown)))
        return;
      hooks_.manage(id, operation);
    });
    footer->addWidget(b, 0, Qt::AlignVCenter);
  };
  if (theme.active) {
    auto *badge = new QLabel(I18n::text(QStringLiteral("extensions.page.theme_active")), card);
    badge->setObjectName(QStringLiteral("settings-mode-badge"));
    badge->setProperty("extensionsThemeActive", true);
    footer->addWidget(badge, 0, Qt::AlignVCenter);
    button(QStringLiteral("extensions.page.firefox_theme_disable"), "extensionsFirefoxThemeDisable", QStringLiteral("disable"), false);
  } else {
    button(QStringLiteral("extensions.page.firefox_theme_enable"), "extensionsFirefoxThemeEnable", QStringLiteral("enable"), true);
  }
  if (theme.removable)
    button(QStringLiteral("common.remove"), "extensionsFirefoxThemeRemove", QStringLiteral("uninstall"), false);
  layout->addLayout(footer);
  return card;
}

void ExtensionsPage::rebuildThemes() {
  // about:addons' Themes: light / dark / device, the enabled theme, the
  // themes to choose from (DaliNira's own: Firefox themes paint Firefox's
  // toolbars, not DaliNira's), the saved (custom) ones.
  if (!themesLayout_) return;
  clearLayout(themesLayout_);

  auto *modeRow = new QWidget(themesHost_);
  auto *modeOuter = new QHBoxLayout(modeRow);
  modeOuter->setContentsMargins(0, 0, 0, 0);
  auto *modeSwitch = new QFrame(modeRow);
  modeSwitch->setObjectName(QStringLiteral("settings-theme-switch"));
  modeSwitch->setProperty("extensionsThemeMode", true);
  auto *modeLayout = new QHBoxLayout(modeSwitch);
  modeLayout->setContentsMargins(4, 4, 4, 4);
  modeLayout->setSpacing(4);
  auto *modes = new QButtonGroup(modeSwitch);
  modes->setExclusive(true);
  const QString currentMode = dalinira::layout::appearanceThemeToString(dalinira::layout::currentAppearanceTheme());
  struct Mode {
    const char *id;
    const char *key;
    const char *icon;
  };
  static const Mode kModes[] = {{"light", "settings.appearance.theme_light", ":/browser-icons/sun.svg"},
                                {"dark", "settings.appearance.theme_dark", ":/browser-icons/moon.svg"},
                                {"system", "settings.appearance.theme_system", ":/browser-icons/laptop.svg"}};
  for (const Mode &mode : kModes) {
    auto *option = new QToolButton(modeSwitch);
    option->setObjectName(QStringLiteral("extensions-theme-mode-%1").arg(QString::fromLatin1(mode.id)));
    option->setText(I18n::text(QString::fromLatin1(mode.key)));
    option->setIcon(QIcon(QString::fromLatin1(mode.icon)));
    option->setIconSize(QSize(16, 16));
    option->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    option->setCheckable(true);
    option->setChecked(currentMode == QLatin1String(mode.id));
    option->setCursor(Qt::PointingHandCursor);
    option->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    option->setEnabled(static_cast<bool>(hooks_.setAppearanceMode));
    modes->addButton(option);
    const QString id = QString::fromLatin1(mode.id);
    connect(option, &QToolButton::clicked, this, [this, id] {
      if (hooks_.setAppearanceMode) hooks_.setAppearanceMode(id);
      QMetaObject::invokeMethod(this, [this] { rebuildThemes(); }, Qt::QueuedConnection);
    });
    modeLayout->addWidget(option, 1);
  }
  modeOuter->addWidget(modeSwitch, 1);
  themesLayout_->addWidget(modeRow);

  const auto sectionLabel = [this](const QString &text) {
    auto *label = new QLabel(text, themesHost_);
    label->setObjectName(QStringLiteral("settings-section-subheading"));
    themesLayout_->addWidget(label);
  };
  sectionLabel(I18n::text(QStringLiteral("extensions.page.enabled_section")));
  // The worn Firefox theme, else DaliNira's.
  const QList<dalinira::engine::ThemeAddonInfo> firefox = firefoxThemes();
  QWidget *enabled = nullptr;
  for (const auto &theme : firefox)
    if (theme.active && !enabled) enabled = firefoxThemeCard(theme, true, themesHost_);
  if (!enabled) enabled = themeCard(dalinira::theme::activeThemeId(), true, themesHost_);
  enabled->setProperty("extensionsEnabledTheme", true);
  themesLayout_->addWidget(enabled);

  // Firefox themes installed from addons.mozilla.org (or a file).
  if (!firefox.isEmpty()) {
    sectionLabel(I18n::text(QStringLiteral("extensions.page.firefox_themes")));
    auto *installed = new QWidget(themesHost_);
    installed->setProperty("extensionsFirefoxThemes", true);
    auto *list = new QGridLayout(installed);
    list->setContentsMargins(0, 0, 0, 0);
    list->setHorizontalSpacing(12);
    list->setVerticalSpacing(12);
    int index = 0;
    for (const auto &theme : firefox) {
      list->addWidget(firefoxThemeCard(theme, false, installed), index / 2, index % 2);
      ++index;
    }
    themesLayout_->addWidget(installed);
  }

  // DaliNira's themes, six at first (Show more: all of them).
  auto *gallery = makeCard(themesHost_, I18n::text(QStringLiteral("extensions.page.dalinira_themes")));
  gallery->setProperty("extensionsThemeGallery", true);
  auto *grid = new QGridLayout();
  grid->setContentsMargins(16, 4, 16, 8);
  grid->setHorizontalSpacing(12);
  grid->setVerticalSpacing(12);
  const auto &builtin = dalinira::theme::builtinThemes();
  const int shown = themesShowAll_ ? int(builtin.size()) : std::min<int>(6, int(builtin.size()));
  for (int i = 0; i < shown; ++i) grid->addWidget(themeCard(builtin.at(i).id, false, gallery), i / 2, i % 2);
  cardLayout(gallery)->addLayout(grid);
  if (builtin.size() > 6) {
    auto *more = new QPushButton(themesShowAll_ ? I18n::text(QStringLiteral("extensions.page.show_less"))
                                                : I18n::text(QStringLiteral("extensions.page.show_more")),
                                 gallery);
    more->setObjectName(QStringLiteral("settings-pill-btn"));
    more->setProperty("extensionsThemesMore", true);
    more->setCursor(Qt::PointingHandCursor);
    connect(more, &QPushButton::clicked, this, [this] {
      themesShowAll_ = !themesShowAll_;
      QMetaObject::invokeMethod(this, [this] { rebuildThemes(); }, Qt::QueuedConnection);
    });
    auto *moreRow = new QHBoxLayout();
    moreRow->setContentsMargins(0, 4, 0, 14);
    moreRow->addStretch(1);
    moreRow->addWidget(more);
    moreRow->addStretch(1);
    cardLayout(gallery)->addLayout(moreRow);
  }
  themesLayout_->addWidget(gallery);

  // Saved themes: the user's own (made on the New Tab page).
  const QVector<dalinira::theme::ThemeDefinition> custom = dalinira::theme::loadCustomThemes();
  if (!custom.isEmpty()) {
    sectionLabel(I18n::text(QStringLiteral("extensions.page.saved_themes")));
    for (const auto &theme : custom) themesLayout_->addWidget(themeCard(theme.id, true, themesHost_));
  }

  // Where the rest of DaliNira's look is set; why Firefox themes are not here.
  auto *about = makeCard(themesHost_);
  auto *open = new QPushButton(I18n::text(QStringLiteral("extensions.page.themes_open_appearance")), about);
  open->setObjectName(QStringLiteral("settings-pill-btn"));
  open->setProperty("extensionsOpenAppearance", true);
  open->setCursor(Qt::PointingHandCursor);
  open->setEnabled(static_cast<bool>(hooks_.openSettings));
  connect(open, &QPushButton::clicked, this, [this] {
    if (hooks_.openSettings) hooks_.openSettings(QStringLiteral("appearance"));
  });
  addRow(about, settingRow(about, I18n::text(QStringLiteral("extensions.page.themes_appearance_title")),
                           I18n::text(QStringLiteral("extensions.page.themes_appearance_desc")), open,
                           BrowserIcon::Appearance, true));
  auto *findThemes = new QPushButton(I18n::text(QStringLiteral("extensions.page.find_firefox_themes")), about);
  findThemes->setObjectName(QStringLiteral("settings-pill-btn"));
  findThemes->setProperty("extensionsFindThemes", true);
  findThemes->setCursor(Qt::PointingHandCursor);
  findThemes->setEnabled(static_cast<bool>(hooks_.openAmo) && !hooks_.readOnly);
  connect(findThemes, &QPushButton::clicked, this, [this] {
    if (hooks_.openAmo)
      hooks_.openAmo(amoThemesUrl(dalinira::i18n::LanguageManager::instance().activeLanguageCode()));
  });
  addRow(about, settingRow(about, I18n::text(QStringLiteral("extensions.page.themes_firefox_title")),
                           I18n::text(QStringLiteral("extensions.page.themes_firefox_desc")), findThemes,
                           BrowserIcon::Info, true));
  themesLayout_->addWidget(about);
}

void ExtensionsPage::rebuildDetails() {
  if (!detailsLayout_) return;
  clearLayout(detailsLayout_);
  if (detailsId_.isEmpty()) return;
  const QList<ExtensionInfo> extensions = hooks_.extensions ? hooks_.extensions() : QList<ExtensionInfo>{};
  const auto found = std::find_if(extensions.begin(), extensions.end(),
                                  [this](const ExtensionInfo &info) { return info.id == detailsId_; });
  if (found == extensions.end()) {
    // Removed (here or elsewhere): back to the list.
    showList();
    return;
  }
  const ExtensionInfo info = *found;
  const QString id = info.id;
  const bool canManage = !hooks_.readOnly && static_cast<bool>(hooks_.manage);

  // Back, icon, name, version, on/off.
  auto *header = new QWidget(detailsHost_);
  header->setObjectName(QStringLiteral("extensions-page-details-header"));
  auto *headerLayout = new QHBoxLayout(header);
  headerLayout->setContentsMargins(0, 0, 0, 4);
  headerLayout->setSpacing(12);
  auto *back = new QPushButton(header);
  back->setObjectName(QStringLiteral("settings-subpage-back-btn"));
  back->setFixedSize(36, 36);
  back->setCursor(Qt::PointingHandCursor);
  back->setIcon(BrowserIcons::icon(BrowserIcon::ArrowLeft));
  back->setIconSize(QSize(18, 18));
  back->setToolTip(I18n::text(QStringLiteral("common.back")));
  back->setAccessibleName(I18n::text(QStringLiteral("common.back")));
  connect(back, &QPushButton::clicked, this, &ExtensionsPage::showList);
  headerLayout->addWidget(back, 0, Qt::AlignVCenter);
  headerLayout->addWidget(iconLabel(info.icon, 40, header), 0, Qt::AlignVCenter);
  auto *nameColumn = new QVBoxLayout();
  nameColumn->setSpacing(2);
  auto *name = new QLabel(info.name, header);
  name->setObjectName(QStringLiteral("settings-subpage-title"));
  nameColumn->addWidget(name);
  if (!info.description.isEmpty()) {
    auto *description = new QLabel(info.description, header);
    description->setObjectName(QStringLiteral("settings-row-description"));
    description->setWordWrap(true);
    nameColumn->addWidget(description);
  }
  headerLayout->addLayout(nameColumn, 1);
  auto *toggle = new GlowToggleSwitch(header);
  toggle->setObjectName(QStringLiteral("extensions-details-toggle"));
  toggle->setChecked(!info.userDisabled);
  toggle->setEnabled(canManage && info.canToggle);
  toggle->setAccessibleName(I18n::text(QStringLiteral("extensions.enabled")) + QStringLiteral(": ") + info.name);
  connect(toggle, &QCheckBox::toggled, this, [this, id](bool checked) {
    if (hooks_.manage) hooks_.manage(id, checked ? QStringLiteral("enable") : QStringLiteral("disable"));
  });
  headerLayout->addWidget(toggle, 0, Qt::AlignVCenter);
  detailsLayout_->addWidget(header);

  // Actions.
  auto *actions = new QWidget(detailsHost_);
  auto *actionsLayout = new QHBoxLayout(actions);
  actionsLayout->setContentsMargins(0, 0, 0, 0);
  actionsLayout->setSpacing(8);
  if (info.enabled && info.hasOptions()) {
    auto *options = new QPushButton(I18n::text(QStringLiteral("extensions.toolbar.options")), actions);
    options->setObjectName(QStringLiteral("extensions-details-options"));
    options->setEnabled(static_cast<bool>(hooks_.manage));
    connect(options, &QPushButton::clicked, this, [this, id] { if (hooks_.manage) hooks_.manage(id, QStringLiteral("open_options")); });
    actionsLayout->addWidget(options);
  }
  auto *check = new QPushButton(I18n::text(QStringLiteral("settings.extensions.check_updates")), actions);
  check->setObjectName(QStringLiteral("extensions-details-check-update"));
  check->setEnabled(!hooks_.readOnly && info.policyAllowed && static_cast<bool>(hooks_.checkUpdate));
  connect(check, &QPushButton::clicked, this, [this, id] { if (hooks_.checkUpdate) hooks_.checkUpdate(id); });
  actionsLayout->addWidget(check);
  if (!info.updateAvailable.isEmpty()) {
    auto *update = new QPushButton(I18n::text(QStringLiteral("extensions.update.install_now")), actions);
    update->setObjectName(QStringLiteral("extensions-details-install-update"));
    update->setToolTip(I18n::text(QStringLiteral("extensions.update.available"))
                           .arg(info.name, info.updateAvailable, info.version));
    update->setEnabled(!hooks_.readOnly && static_cast<bool>(hooks_.installUpdate));
    connect(update, &QPushButton::clicked, this, [this, id] { if (hooks_.installUpdate) hooks_.installUpdate(id); });
    actionsLayout->addWidget(update);
  }
  actionsLayout->addStretch(1);
  auto *remove = new QPushButton(I18n::text(QStringLiteral("common.remove")), actions);
  remove->setObjectName(QStringLiteral("extensions-details-remove"));
  remove->setProperty("danger", true);
  remove->setEnabled(canManage && info.removable);
  const QString extensionName = info.name;
  connect(remove, &QPushButton::clicked, this, [this, id, extensionName] { removeExtension(id, extensionName); });
  actionsLayout->addWidget(remove);
  detailsLayout_->addWidget(actions);

  // Facts and settings.
  auto *card = makeCard(detailsHost_, I18n::text(QStringLiteral("extensions.page.details")));
  const auto valueLabel = [card](const QString &text, const char *objectName) {
    auto *label = new QLabel(text, card);
    label->setObjectName(QStringLiteral("settings-value"));
    label->setProperty("extensionsDetail", QString::fromLatin1(objectName));
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setWordWrap(true);
    label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return label;
  };
  addRow(card, settingRow(card, I18n::text(QStringLiteral("extensions.details.version")), {},
                          valueLabel(info.version, "version")));
  addRow(card, settingRow(card, I18n::text(QStringLiteral("extensions.details.id")), {},
                          valueLabel(info.id, "id")));
  addRow(card, settingRow(card, I18n::text(QStringLiteral("extensions.details.signature")),
                          info.signedVerified ? I18n::text(QStringLiteral("extensions.details.signature_ok"))
                                              : I18n::text(QStringLiteral("extensions.details.signature_missing")),
                          valueLabel(info.signedVerified ? I18n::text(QStringLiteral("settings.extensions.badge_signed"))
                                                         : I18n::text(QStringLiteral("extensions.details.unsigned")),
                                     "signature")));
  addRow(card, settingRow(card, I18n::text(QStringLiteral("extensions.details.policy")),
                          info.policyAllowed ? I18n::text(QStringLiteral("extensions.details.policy_ok"))
                                             : I18n::text(QStringLiteral("extensions.details.policy_missing")),
                          nullptr));
  // DaliNira's support: tested, partial (with the missing APIs) or not tested.
  const QString supportText =
      info.support == QLatin1String("partial")
          ? I18n::text(QStringLiteral("extensions.install.partial_missing")).arg(info.unsupported.join(QStringLiteral(", ")))
          : info.tested ? I18n::text(QStringLiteral("extensions.details.support_tested"))
                        : I18n::text(QStringLiteral("extensions.details.support_untested"));
  addRow(card, settingRow(card, I18n::text(QStringLiteral("extensions.details.support")), supportText,
                          valueLabel(info.support == QLatin1String("partial")
                                         ? I18n::text(QStringLiteral("extensions.page.partial_badge"))
                                         : info.tested ? I18n::text(QStringLiteral("extensions.details.support_tested_badge"))
                                                       : I18n::text(QStringLiteral("extensions.details.support_untested_badge")),
                                     "support")));

  auto *updates = new QComboBox(card);
  updates->setObjectName(QStringLiteral("extensions-details-auto-update"));
  updates->addItem(I18n::text(QStringLiteral("extensions.details.updates_default")), QStringLiteral("default"));
  updates->addItem(I18n::text(QStringLiteral("extensions.details.updates_on")), QStringLiteral("on"));
  updates->addItem(I18n::text(QStringLiteral("extensions.details.updates_off")), QStringLiteral("off"));
  updates->setCurrentIndex(std::max(0, updates->findData(info.autoUpdate)));
  updates->setEnabled(canManage && info.policyAllowed && info.signedVerified);
  connect(updates, &QComboBox::activated, this, [this, id, updates](int index) {
    if (hooks_.manage) hooks_.manage(id, QStringLiteral("auto_update_") + updates->itemData(index).toString());
  });
  addRow(card, settingRow(card, I18n::text(QStringLiteral("extensions.details.updates")),
                          I18n::text(QStringLiteral("extensions.details.updates_desc")), updates));

  auto *privateToggle = new GlowToggleSwitch(card);
  privateToggle->setObjectName(QStringLiteral("extensions-details-private"));
  privateToggle->setChecked(info.privateBrowsingAllowed);
  privateToggle->setEnabled(canManage && info.canChangePrivateBrowsing);
  privateToggle->setAccessibleName(I18n::text(QStringLiteral("extensions.details.private")));
  connect(privateToggle, &QCheckBox::toggled, this, [this, id](bool checked) {
    if (hooks_.manage) hooks_.manage(id, checked ? QStringLiteral("allow_private") : QStringLiteral("deny_private"));
  });
  addRow(card, settingRow(card, I18n::text(QStringLiteral("extensions.details.private")),
                          I18n::text(QStringLiteral("extensions.details.private_desc")), privateToggle));
  detailsLayout_->addWidget(card);

  // Permissions: the described ones first, every one by its own name.
  auto *permissions = makeCard(detailsHost_, I18n::text(QStringLiteral("extensions.details.permissions_card")));
  permissions->setProperty("extensionsPermissions", true);
  if (info.permissions.isEmpty()) {
    addRow(permissions, settingRow(permissions, I18n::text(QStringLiteral("extensions.details.permissions_none")), {}, nullptr));
  }
  for (const QString &permission : info.permissions) {
    const QString described = permissionDescription(permission);
    addRow(permissions, settingRow(permissions, described.isEmpty() ? permission : described,
                                   described.isEmpty() ? QString() : permission, nullptr));
  }
  detailsLayout_->addWidget(permissions);

  auto *sites = makeCard(detailsHost_, I18n::text(QStringLiteral("extensions.details.site_access_card")));
  sites->setProperty("extensionsSiteAccess", true);
  const QStringList siteLines = siteAccessDescriptions(info.origins);
  if (siteLines.isEmpty())
    addRow(sites, settingRow(sites, I18n::text(QStringLiteral("extensions.details.site_access_none")), {}, nullptr));
  for (const QString &line : siteLines) addRow(sites, settingRow(sites, line, {}, nullptr, BrowserIcon::Privacy, true));
  detailsLayout_->addWidget(sites);
}

void ExtensionsPage::installFromFile() {
  if (installing_ || hooks_.readOnly || !hooks_.prepareInstall) return;
  QString path;
  if (hooks_.chooseFile) {
    path = hooks_.chooseFile(this);
  } else {
    path = QFileDialog::getOpenFileName(
        this, I18n::text(QStringLiteral("extensions.install.choose_title")),
        QStandardPaths::writableLocation(QStandardPaths::DownloadLocation),
        I18n::text(QStringLiteral("extensions.install.file_filter")) + QStringLiteral(" (*.xpi)"));
  }
  if (path.isEmpty()) return;
  installing_ = true;
  installAction_->setEnabled(false);
  installAction_->setText(I18n::text(QStringLiteral("extensions.install.preparing")));
  const QString file = QFileInfo(path).fileName();
  const QPointer<ExtensionsPage> self(this);
  hooks_.prepareInstall(path, [self, file](const QString &error, const QJsonObject &data) {
    if (self) self->finishPrepare(file, error, data);
  });
}

void ExtensionsPage::finishPrepare(const QString &file, const QString &error, const QJsonObject &data) {
  const auto done = [this](const QString &id) {
    installing_ = false;
    installAction_->setText(I18n::text(QStringLiteral("extensions.page.install_file")));
    updateToolsMenu();
    emit fileInstallFinished(id);
  };
  const std::optional<PreparedInstall> prepared = error.isEmpty() ? PreparedInstall::fromHostJson(data) : std::nullopt;
  if (!prepared) {
    const QString status = error.isEmpty() ? data.value(QStringLiteral("status")).toString() : error;
    showMessage(installErrorText(status, file, boundedString(data, "name", 128), boundedString(data, "id", 128)), true);
    done({});
    return;
  }
  InstallAnswer answer;
  if (hooks_.confirmInstall) {
    answer = hooks_.confirmInstall(this, *prepared);
  } else {
    QDialog *dialog = createInstallDialog(this, promptFor(*prepared));
    answer.accepted = dialog->exec() == QDialog::Accepted;
    answer.allowPrivate = allowsPrivate(dialog);
    delete dialog;
  }
  if (!hooks_.commitInstall) {
    done({});
    return;
  }
  const QPointer<ExtensionsPage> self(this);
  const PreparedInstall install = *prepared;
  const bool accepted = answer.accepted;
  hooks_.commitInstall(install.installId, answer.accepted, answer.allowPrivate,
                       [self, install, file, accepted, done](const QString &commitError, const QJsonObject &result) {
    if (!self) return;
    const bool installed = commitError.isEmpty() && result.value(QStringLiteral("installed")).toBool() &&
                           result.value(QStringLiteral("id")).toString() == install.id;
    if (installed) {
      self->showMessage(I18n::text(QStringLiteral("extensions.install.done")).arg(install.name), false);
      self->refresh();
      // A theme is shown among the themes; an extension in its details.
      if (install.theme) self->showThemes();
      else self->showDetails(install.id);
    } else if (accepted) {
      self->showMessage(installErrorText(commitError, file, install.name, install.id), true);
    }
    done(installed ? install.id : QString());
  });
}
