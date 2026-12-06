#include "layout/extensions_toolbar.h"

#include <QBuffer>
#include <QContextMenuEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QImageReader>
#include <QJsonArray>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QScreen>
#include <QToolButton>
#include <QVBoxLayout>

#include "core/browser_icons.h"
#include "engine/gecko/extension_registry.h"
#include "i18n/i18n.h"
#include "layout/browser_layout.h"
#include "layout/toolbar_features.h"

namespace dalinira::layout {

using engine::ExtensionInfo;

namespace {

constexpr int kPanelWidth = 320;
constexpr int kMaxIconSide = 128;

QImage pngImage(QByteArray png) {
  if (png.isEmpty()) return {};
  QBuffer buffer(&png);
  buffer.open(QIODevice::ReadOnly);
  QImageReader reader(&buffer, "png");
  const QSize size = reader.size();
  if (!size.isValid() || size.width() > kMaxIconSide || size.height() > kMaxIconSide) return {};
  return reader.read();
}

QColor actionColor(const QJsonObject &action, const char *name, const QColor &fallback) {
  const QJsonArray values = action.value(QString::fromLatin1(name)).toArray();
  if (values.size() != 4) return fallback;
  return QColor(values.at(0).toInt(), values.at(1).toInt(), values.at(2).toInt(), values.at(3).toInt());
}

// A toolbar button that opens its extension's menu on right click.
class ExtensionButton final : public QToolButton {
 public:
  using QToolButton::QToolButton;
  std::function<void(const QPoint &)> contextMenu;

 protected:
  void contextMenuEvent(QContextMenuEvent *event) override {
    if (contextMenu) contextMenu(event->globalPos());
    event->accept();
  }
};

}  // namespace

ExtensionsToolbar::ExtensionsToolbar(engine::ExtensionRegistry *registry, Hooks hooks, QWidget *parent)
    : QWidget(parent), registry_(registry), hooks_(std::move(hooks)) {
  setObjectName(QStringLiteral("extensionsToolbar"));
  layout_ = new QHBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(0);

  menuButton_ = new ExtensionButton(this);
  menuButton_->setObjectName(QStringLiteral("extensionsMenuButton"));
  menuButton_->setIcon(BrowserIcons::icon(BrowserIcon::Extensions));
  if (hooks_.configureButton) hooks_.configureButton(menuButton_);
  connect(menuButton_, &QToolButton::clicked, this, [this] {
    if (panel_ && panel_->isVisible()) panel_->hide();
    else showPanel();
  });

  panel_ = new QFrame(this, Qt::Popup | Qt::FramelessWindowHint);
  panel_->setObjectName(QStringLiteral("extensionsPanel"));
  panel_->setFixedWidth(kPanelWidth);
  auto *panelLayout = new QVBoxLayout(panel_);
  panelLayout->setContentsMargins(0, 10, 0, 8);
  panelLayout->setSpacing(0);
  panelTitle_ = new QLabel(panel_);
  panelTitle_->setObjectName(QStringLiteral("extensionsPanelTitle"));
  panelTitle_->setContentsMargins(16, 0, 16, 2);
  panelLayout->addWidget(panelTitle_);
  panelNote_ = new QLabel(panel_);
  panelNote_->setObjectName(QStringLiteral("extensionsPanelNote"));
  panelNote_->setWordWrap(true);
  panelNote_->setContentsMargins(16, 0, 16, 8);
  panelLayout->addWidget(panelNote_);
  auto *rowsHost = new QWidget(panel_);
  rowsHost->setObjectName(QStringLiteral("extensionsPanelRows"));
  panelRows_ = new QVBoxLayout(rowsHost);
  panelRows_->setContentsMargins(6, 0, 6, 0);
  panelRows_->setSpacing(0);
  panelLayout->addWidget(rowsHost);
  panelEmpty_ = new QLabel(panel_);
  panelEmpty_->setObjectName(QStringLiteral("extensionsPanelEmpty"));
  panelEmpty_->setWordWrap(true);
  panelEmpty_->setContentsMargins(16, 4, 16, 4);
  panelLayout->addWidget(panelEmpty_);
  const auto addSeparator = [this, panelLayout] {
    auto *separator = new QFrame(panel_);
    separator->setObjectName(QStringLiteral("extensionsPanelSeparator"));
    separator->setFrameShape(QFrame::HLine);
    separator->setFixedHeight(1);
    panelLayout->addSpacing(6);
    panelLayout->addWidget(separator);
    panelLayout->addSpacing(4);
  };
  // DaliNira's own features: show or hide their toolbar buttons here too.
  addSeparator();
  featuresTitle_ = new QLabel(panel_);
  featuresTitle_->setObjectName(QStringLiteral("extensionsPanelFeaturesTitle"));
  featuresTitle_->setContentsMargins(16, 2, 16, 4);
  panelLayout->addWidget(featuresTitle_);
  auto *featuresHost = new QWidget(panel_);
  featuresHost->setObjectName(QStringLiteral("extensionsPanelFeatures"));
  featureRows_ = new QVBoxLayout(featuresHost);
  featureRows_->setContentsMargins(6, 0, 6, 0);
  featureRows_->setSpacing(0);
  panelLayout->addWidget(featuresHost);
  addSeparator();
  panelManage_ = new QToolButton(panel_);
  panelManage_->setObjectName(QStringLiteral("extensionsPanelManage"));
  panelManage_->setIcon(BrowserIcons::icon(BrowserIcon::Settings));
  panelManage_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  panelManage_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  panelManage_->setCursor(Qt::PointingHandCursor);
  auto *manageRow = new QHBoxLayout;
  manageRow->setContentsMargins(6, 0, 6, 0);
  manageRow->addWidget(panelManage_);
  panelLayout->addLayout(manageRow);
  connect(panelManage_, &QToolButton::clicked, this, [this] {
    panel_->hide();
    if (hooks_.manage) hooks_.manage({});
  });

  if (registry_) {
    connect(registry_, &engine::ExtensionRegistry::extensionsChanged, this, &ExtensionsToolbar::refresh);
  }
  // A feature shown or hidden (here, in Settings, in another window).
  connect(ToolbarFeatureNotifier::instance(), &ToolbarFeatureNotifier::visibilityChanged, this, [this] {
    if (panel_->isVisible()) rebuildPanel();
  });
  retranslate();
  refresh();
}

ExtensionsToolbar::~ExtensionsToolbar() = default;

QImage ExtensionsToolbar::actionImage(const QJsonObject &action) {
  return pngImage(QByteArray::fromBase64(action.value(QStringLiteral("icon")).toString().toLatin1()));
}

void ExtensionsToolbar::setPageState(const QHash<QString, QJsonObject> &actions, bool available,
                                     const QString &unavailableReason) {
  actions_ = actions;
  available_ = available;
  unavailableReason_ = available ? QString() : unavailableReason;
  if (available) {
    for (auto it = actions.cbegin(); it != actions.cend(); ++it) {
      if (it.value().value(QStringLiteral("visible")).toBool()) remembered_.insert(it.key(), it.value());
      else remembered_.remove(it.key());
      const QImage image = actionImage(it.value());
      if (!image.isNull()) emit actionIconSeen(it.key(), image);
    }
  }
  rebuildButtons();
  if (panel_->isVisible()) rebuildPanel();
}

void ExtensionsToolbar::refresh() {
  if (registry_) {
    // A removed or disabled extension leaves no remembered action behind.
    for (auto it = remembered_.begin(); it != remembered_.end();) {
      if (registry_->isEnabled(it.key())) ++it;
      else it = remembered_.erase(it);
    }
  }
  // Shown when the panel has something to list: an extension, or one of
  // DaliNira's features.
  const bool hasFeatures = hooks_.features && !hooks_.features().isEmpty();
  menuButton_->setVisible(hasFeatures || (registry_ && !registry_->extensions().isEmpty()));
  rebuildButtons();
  if (panel_->isVisible()) {
    if (menuButton_->isVisible()) rebuildPanel();
    else panel_->hide();
  }
}

void ExtensionsToolbar::retranslate() {
  const QString title = I18n::text(QStringLiteral("extensions.toolbar.title"));
  menuButton_->setToolTip(title);
  menuButton_->setAccessibleName(title);
  panelTitle_->setText(title);
  panelNote_->setText(I18n::text(QStringLiteral("extensions.toolbar.gecko_only_note")));
  panelEmpty_->setText(I18n::text(QStringLiteral("extensions.toolbar.empty")));
  featuresTitle_->setText(I18n::text(QStringLiteral("extensions.toolbar.features_title")));
  panelManage_->setText(I18n::text(QStringLiteral("extensions.toolbar.manage_all")));
  applyPanelStyle();
  rebuildButtons();
  if (panel_->isVisible()) rebuildPanel();
}

QToolButton *ExtensionsToolbar::actionButton(const QString &id) const {
  QToolButton *button = buttons_.value(id);
  return button && !button->isHidden() ? button : nullptr;
}

QStringList ExtensionsToolbar::shownIds() const {
  QStringList ids;
  for (const QString &id : order_)
    if (actionButton(id)) ids.append(id);
  return ids;
}

QWidget *ExtensionsToolbar::anchorFor(const QString &id) const {
  if (QToolButton *button = actionButton(id); button && button->isVisible()) return button;
  return menuButton_->isVisible() ? menuButton_ : nullptr;
}

void ExtensionsToolbar::rebuildButtons() {
  // Pinned and enabled extensions, in the registry's (host's) order.
  QStringList wanted;
  if (registry_) {
    for (const QString &id : registry_->pinnedIds())
      if (registry_->isEnabled(id)) wanted.append(id);
  }
  for (auto it = buttons_.begin(); it != buttons_.end();) {
    if (wanted.contains(it.key())) {
      ++it;
      continue;
    }
    it.value()->hide();
    it.value()->deleteLater();
    it = buttons_.erase(it);
  }
  for (const QString &id : wanted) {
    if (buttons_.contains(id)) continue;
    auto *button = new ExtensionButton(this);
    // Every extension's button carries the id it acts for.
    button->setObjectName(QStringLiteral("extensionActionButton"));
    button->setProperty("extensionId", id);
    if (hooks_.configureButton) hooks_.configureButton(button);
    button->contextMenu = [this, id, button](const QPoint &pos) { showMenuFor(id, button, pos); };
    connect(button, &QToolButton::clicked, this, [this, id, button] { activate(id, button); });
    buttons_.insert(id, button);
  }
  // Toolbar order: the registry's.
  for (const QString &id : wanted) layout_->removeWidget(buttons_.value(id));
  for (const QString &id : wanted) layout_->addWidget(buttons_.value(id));
  order_ = wanted;
  for (const QString &id : wanted) {
    if (const ExtensionInfo *info = registry_->find(id)) {
      updateButton(buttons_.value(id), *info);
      buttons_.value(id)->show();
    }
  }
}

QIcon ExtensionsToolbar::extensionIcon(const ExtensionInfo &info) const {
  const QImage own = pngImage(info.icon);
  if (!own.isNull()) return QIcon(QPixmap::fromImage(own));
  const QImage action = actionImage(remembered_.value(info.id));
  if (!action.isNull()) return QIcon(QPixmap::fromImage(action));
  return BrowserIcons::icon(BrowserIcon::Extensions);
}

QPixmap ExtensionsToolbar::buttonPixmap(const ExtensionInfo &info, const QJsonObject &action, const QSize &size,
                                        const QColor &textColor) const {
  QPixmap pixmap(size);
  pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  QImage icon = actionImage(action);
  if (icon.isNull()) icon = pngImage(info.icon);
  if (!icon.isNull()) {
    painter.drawImage(pixmap.rect(), icon);
  } else {
    // No usable icon: the first letters of the extension's name.
    painter.setPen(textColor);
    painter.drawText(pixmap.rect(), Qt::AlignCenter, info.name.left(3));
  }
  const QString badge = available_ ? action.value(QStringLiteral("badge")).toString() : QString();
  if (!badge.isEmpty()) {
    auto font = painter.font();
    font.setPixelSize(8);
    painter.setFont(font);
    const int width = qMin(size.width(), painter.fontMetrics().horizontalAdvance(badge) + 4);
    const QRect badgeRect(size.width() - width, size.height() - 10, width, 10);
    painter.setPen(Qt::NoPen);
    painter.setBrush(actionColor(action, "background", QColor(95, 99, 104)));
    painter.drawRoundedRect(badgeRect, 2, 2);
    painter.setPen(actionColor(action, "foreground", Qt::white));
    painter.drawText(badgeRect, Qt::AlignCenter, badge);
  }
  return pixmap;
}

QString ExtensionsToolbar::tooltipFor(const ExtensionInfo &info, const QJsonObject &action) const {
  QString title = action.value(QStringLiteral("title")).toString();
  if (title.isEmpty()) title = info.name;
  if (!available_ && !unavailableReason_.isEmpty()) title += QLatin1Char('\n') + unavailableReason_;
  return title;
}

void ExtensionsToolbar::updateButton(QToolButton *button, const ExtensionInfo &info) {
  QJsonObject action = available_ ? actions_.value(info.id) : QJsonObject{};
  // An action not reported on this page (yet), or a page extensions do not
  // run in: the last one seen, without its page's badge.
  if (action.isEmpty() || !action.value(QStringLiteral("visible")).toBool()) action = remembered_.value(info.id);
  const QSize size = button->iconSize().isValid() ? button->iconSize() : QSize(16, 16);
  const QPixmap pixmap = buttonPixmap(info, action, size, button->palette().color(QPalette::ButtonText));
  QIcon icon;
  if (available_) {
    icon.addPixmap(pixmap);
  } else {
    // Inactive on this page: drawn as disabled, still clickable for its menu.
    QIcon source(pixmap);
    icon.addPixmap(source.pixmap(size, QIcon::Disabled));
  }
  button->setIcon(icon);
  const QString tooltip = tooltipFor(info, action);
  button->setToolTip(QStringLiteral("<qt>") + tooltip.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")) +
                     QStringLiteral("</qt>"));
  button->setAccessibleName(info.name);
  button->setProperty("inactive", !available_);
  button->setProperty("badge", available_ ? action.value(QStringLiteral("badge")).toString() : QString());
}

void ExtensionsToolbar::activate(const QString &id, QWidget *anchor) {
  const QJsonObject action = actions_.value(id);
  const bool runnable = available_ && action.value(QStringLiteral("visible")).toBool() &&
                        action.value(QStringLiteral("enabled")).toBool();
  if (runnable) {
    if (hooks_.clickAction) hooks_.clickAction(id);
    return;
  }
  // Nothing to run here (inactive page, or no action on it): its menu.
  const QPoint below = anchor ? anchor->mapToGlobal(QPoint(0, anchor->height())) : QCursor::pos();
  showMenuFor(id, anchor, below);
}

void ExtensionsToolbar::showMenuFor(const QString &id, QWidget *anchor, const QPoint &globalPos) {
  Q_UNUSED(anchor);
  QMenu *menu = createExtensionMenu(id, this);
  if (!menu) return;
  menu->setAttribute(Qt::WA_DeleteOnClose);
  menu->popup(globalPos);
}

QMenu *ExtensionsToolbar::createExtensionMenu(const QString &id, QWidget *parent) {
  const ExtensionInfo *info = registry_ ? registry_->find(id) : nullptr;
  if (!info) return nullptr;
  const QString name = info->name;
  auto *menu = new QMenu(parent);
  menu->setObjectName(QStringLiteral("extensionMenu"));
  menu->setProperty("extensionId", id);
  QAction *title = menu->addAction(extensionIcon(*info), name);
  title->setObjectName(QStringLiteral("extensionMenuTitle"));
  title->setEnabled(false);
  menu->addSeparator();
  if (info->enabled && info->hasOptions()) {
    QAction *options = menu->addAction(I18n::text(QStringLiteral("extensions.toolbar.options")));
    options->setObjectName(QStringLiteral("extensionMenuOptions"));
    connect(options, &QAction::triggered, this, [this, id] {
      if (hooks_.openOptions) hooks_.openOptions(id);
    });
  }
  if (info->enabled && info->hasSidebar && hooks_.setSidebarOpen) {
    const bool open = hooks_.sidebarOpen && hooks_.sidebarOpen(id);
    QAction *sidebar = menu->addAction(I18n::text(open ? QStringLiteral("extensions.toolbar.sidebar_close")
                                                       : QStringLiteral("extensions.toolbar.sidebar_open")));
    sidebar->setObjectName(QStringLiteral("extensionMenuSidebar"));
    connect(sidebar, &QAction::triggered, this, [this, id, open] {
      if (hooks_.setSidebarOpen) hooks_.setSidebarOpen(id, !open);
    });
  }
  const bool pinned = registry_->isPinned(id);
  QAction *pin = menu->addAction(I18n::text(pinned ? QStringLiteral("extensions.toolbar.unpin")
                                                   : QStringLiteral("extensions.toolbar.pin")));
  pin->setObjectName(QStringLiteral("extensionMenuPin"));
  connect(pin, &QAction::triggered, this, [this, id, pinned] {
    if (registry_) registry_->setPinned(id, !pinned);
  });
  QAction *toggle = menu->addAction(I18n::text(info->enabled ? QStringLiteral("extensions.toolbar.disable")
                                                             : QStringLiteral("extensions.toolbar.enable")));
  toggle->setObjectName(QStringLiteral("extensionMenuToggle"));
  toggle->setEnabled(info->canToggle && static_cast<bool>(hooks_.setEnabled));
  const bool enable = !info->enabled;
  connect(toggle, &QAction::triggered, this, [this, id, enable] {
    if (hooks_.setEnabled) hooks_.setEnabled(id, enable);
  });
  QAction *remove = menu->addAction(I18n::text(QStringLiteral("extensions.toolbar.remove")));
  remove->setObjectName(QStringLiteral("extensionMenuRemove"));
  remove->setEnabled(info->removable && static_cast<bool>(hooks_.remove));
  connect(remove, &QAction::triggered, this, [this, id, name] {
    const QString text = I18n::text(QStringLiteral("settings.extensions.remove_confirm")).arg(name);
    QWidget *dialogParent = window();
    const bool confirmed = hooks_.confirm
        ? hooks_.confirm(dialogParent, name, text)
        : QMessageBox::question(dialogParent, name, text, QMessageBox::Yes | QMessageBox::No, QMessageBox::No) ==
              QMessageBox::Yes;
    if (confirmed && hooks_.remove) hooks_.remove(id);
  });
  menu->addSeparator();
  QAction *manage = menu->addAction(I18n::text(QStringLiteral("extensions.toolbar.manage_one")));
  manage->setObjectName(QStringLiteral("extensionMenuManage"));
  connect(manage, &QAction::triggered, this, [this, id] {
    if (hooks_.manage) hooks_.manage(id);
  });
  return menu;
}

void ExtensionsToolbar::showPanel() {
  if (!menuButton_->isVisible()) return;
  rebuildPanel();
  panel_->adjustSize();
  const bool rtl = layoutDirection() == Qt::RightToLeft;
  QPoint pos = menuButton_->mapToGlobal(QPoint(rtl ? 0 : menuButton_->width() - panel_->width(), menuButton_->height() + 4));
  if (QScreen *screen = menuButton_->screen()) {
    const QRect area = screen->availableGeometry();
    pos.setX(qBound(area.left(), pos.x(), qMax(area.left(), area.right() - panel_->width())));
  }
  panel_->move(pos);
  panel_->show();
  panel_->raise();
}

void ExtensionsToolbar::rebuildPanel() {
  for (QVBoxLayout *rows : {panelRows_, featureRows_}) {
    QLayoutItem *item = nullptr;
    while ((item = rows->takeAt(0)) != nullptr) {
      if (item->widget()) {
        item->widget()->hide();
        item->widget()->deleteLater();
      }
      delete item;
    }
  }
  rebuildFeatureRows();
  const QList<ExtensionInfo> extensions = registry_ ? registry_->extensions() : QList<ExtensionInfo>{};
  panelEmpty_->setVisible(extensions.isEmpty());
  for (const ExtensionInfo &info : extensions) {
    const QString id = info.id;
    auto *row = new QWidget(panelRows_->parentWidget());
    row->setObjectName(QStringLiteral("extensionsPanelRow"));
    row->setProperty("extensionId", id);
    row->setProperty("extensionEnabled", info.enabled);
    auto *rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(4, 2, 4, 2);
    rowLayout->setSpacing(2);

    // Icon and name: runs the extension's action, like its toolbar button.
    auto *open = new QToolButton(row);
    open->setObjectName(QStringLiteral("extensionsPanelOpen"));
    open->setProperty("extensionId", id);
    open->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    open->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    open->setIconSize(QSize(18, 18));
    open->setIcon(extensionIcon(info));
    QString label = info.name;
    if (!info.enabled) label = I18n::text(QStringLiteral("extensions.toolbar.disabled_name")).arg(info.name);
    open->setText(label);
    open->setToolTip(available_ || unavailableReason_.isEmpty() ? info.name
                                                                : info.name + QLatin1Char('\n') + unavailableReason_);
    open->setEnabled(info.enabled);
    connect(open, &QToolButton::clicked, this, [this, id, open] {
      panel_->hide();
      // Its toolbar button when pinned, else the puzzle button, anchors a menu.
      QWidget *anchor = actionButton(id) ? static_cast<QWidget *>(actionButton(id)) : menuButton_;
      Q_UNUSED(open);
      activate(id, anchor);
    });
    rowLayout->addWidget(open, 1);

    const bool pinned = registry_->isPinned(id);
    auto *pin = new QToolButton(row);
    pin->setObjectName(QStringLiteral("extensionsPanelPin"));
    pin->setProperty("extensionId", id);
    pin->setCheckable(true);
    pin->setChecked(pinned);
    pin->setIcon(BrowserIcons::icon(pinned ? BrowserIcon::PinFilled : BrowserIcon::Pin));
    const QString pinText = I18n::text(pinned ? QStringLiteral("extensions.toolbar.unpin")
                                              : QStringLiteral("extensions.toolbar.pin"));
    pin->setToolTip(pinText);
    pin->setAccessibleName(pinText);
    connect(pin, &QToolButton::clicked, this, [this, id](bool checked) {
      if (registry_) registry_->setPinned(id, checked);
    });
    rowLayout->addWidget(pin);

    auto *more = new QToolButton(row);
    more->setObjectName(QStringLiteral("extensionsPanelMore"));
    more->setProperty("extensionId", id);
    more->setIcon(BrowserIcons::icon(BrowserIcon::MoreVertical));
    const QString moreText = I18n::text(QStringLiteral("extensions.toolbar.more")).arg(info.name);
    more->setToolTip(moreText);
    more->setAccessibleName(moreText);
    connect(more, &QToolButton::clicked, this, [this, id, more] {
      showMenuFor(id, more, more->mapToGlobal(QPoint(0, more->height())));
    });
    rowLayout->addWidget(more);
    panelRows_->addWidget(row);
  }
}

void ExtensionsToolbar::rebuildFeatureRows() {
  const QList<Feature> features = hooks_.features ? hooks_.features() : QList<Feature>{};
  featuresTitle_->setVisible(!features.isEmpty());
  for (const Feature &feature : features) {
    const QString key = feature.key;
    auto *row = new QWidget(featureRows_->parentWidget());
    row->setObjectName(QStringLiteral("extensionsPanelFeatureRow"));
    row->setProperty("featureKey", key);
    auto *rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(4, 2, 4, 2);
    rowLayout->setSpacing(2);

    auto *open = new QToolButton(row);
    open->setObjectName(QStringLiteral("extensionsPanelFeatureOpen"));
    open->setProperty("featureKey", key);
    open->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    open->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    open->setIconSize(QSize(18, 18));
    open->setIcon(feature.icon);
    open->setText(feature.name);
    open->setToolTip(feature.name);
    connect(open, &QToolButton::clicked, this, [this, key] {
      panel_->hide();
      if (hooks_.activateFeature) hooks_.activateFeature(key);
    });
    rowLayout->addWidget(open, 1);

    const bool shown = isToolbarFeatureVisible(key);
    auto *pin = new QToolButton(row);
    pin->setObjectName(QStringLiteral("extensionsPanelFeaturePin"));
    pin->setProperty("featureKey", key);
    pin->setCheckable(true);
    pin->setChecked(shown);
    pin->setIcon(BrowserIcons::icon(shown ? BrowserIcon::PinFilled : BrowserIcon::Pin));
    const QString pinText = I18n::text(shown ? QStringLiteral("extensions.toolbar.unpin")
                                             : QStringLiteral("extensions.toolbar.pin"));
    pin->setToolTip(pinText);
    pin->setAccessibleName(pinText);
    connect(pin, &QToolButton::clicked, this, [key](bool checked) { setToolbarFeatureVisible(key, checked); });
    rowLayout->addWidget(pin);
    featureRows_->addWidget(row);
  }
}

void ExtensionsToolbar::applyPanelStyle() {
  const bool light = applicationUsesLightTheme();
  const QString card = light ? QStringLiteral("#ffffff") : QStringLiteral("#18222d");
  const QString border = light ? QStringLiteral("#c7d1dc") : QStringLiteral("#3a4a5b");
  const QString text = light ? QStringLiteral("#17212b") : QStringLiteral("#e8eef5");
  const QString muted = light ? QStringLiteral("#526274") : QStringLiteral("#91a0b0");
  const QString hover = light ? QStringLiteral("rgba(25,70,110,.10)") : QStringLiteral("rgba(255,255,255,.08)");
  const QString separator = light ? QStringLiteral("#e1e6ec") : QStringLiteral("#2b3947");
  panel_->setStyleSheet(
      QStringLiteral("#extensionsPanel{background:%1;border:1px solid %2;border-radius:12px;}"
                     "#extensionsPanelTitle{color:%3;font-weight:600;font-size:14px;}"
                     "#extensionsPanelNote,#extensionsPanelEmpty{color:%4;font-size:11px;}"
                     "#extensionsPanelFeaturesTitle{color:%4;font-size:11px;font-weight:600;}"
                     "#extensionsPanelSeparator{background:%6;border:0;}"
                     "#extensionsPanelRows,#extensionsPanelFeatures{background:transparent;}"
                     "#extensionsPanel QToolButton{color:%3;background:transparent;border:0;border-radius:6px;"
                     "padding:5px 6px;text-align:left;}"
                     "#extensionsPanel QToolButton:hover{background:%5;}"
                     "#extensionsPanel QToolButton:disabled{color:%4;}"
                     "#extensionsPanel QToolButton#extensionsPanelPin:checked,#extensionsPanel QToolButton#extensionsPanelFeaturePin:checked{background:transparent;}"
                     "#extensionsPanel QToolButton#extensionsPanelPin:checked:hover,#extensionsPanel QToolButton#extensionsPanelFeaturePin:checked:hover{background:%5;}")
          .arg(card, border, text, muted, hover, separator));
}

}  // namespace dalinira::layout
