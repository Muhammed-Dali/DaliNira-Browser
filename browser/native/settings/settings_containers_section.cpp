// Settings › Workspaces and containers: the Gecko container list (each
// container keeps its own cookies and site data). Changes go to the host
// through SettingsPage::Hooks; the list always shows the shared registry.
#include "settings_page.h"
#include "settings_ui_helpers.h"
#include "desktop_tabs/tab_archiver.h"
#include "core/glow_toggle_switch.h"
#include "core/workspace_registry.h"
#include "engine/gecko/container_registry.h"
#include "i18n/i18n.h"
#include "i18n/language_manager.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>

using namespace dalinira::settings_ui;
using dalinira::core::WorkspaceRegistry;
using dalinira::engine::ContainerRegistry;

namespace {

QIcon colorDot(const QColor &color) {
  QPixmap dot(14, 14);
  dot.fill(Qt::transparent);
  QPainter painter(&dot);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(Qt::NoPen);
  painter.setBrush(color);
  painter.drawEllipse(QRectF(1, 1, 12, 12));
  painter.end();
  // On a selected row the highlight can share the dot's color (blue on
  // blue): the selected icon gets a light ring around a smaller dot.
  QPixmap selected(14, 14);
  selected.fill(Qt::transparent);
  QPainter ring(&selected);
  ring.setRenderHint(QPainter::Antialiasing);
  ring.setPen(Qt::NoPen);
  ring.setBrush(Qt::white);
  ring.drawEllipse(QRectF(0, 0, 14, 14));
  ring.setBrush(color);
  ring.drawEllipse(QRectF(2.5, 2.5, 9, 9));
  ring.end();
  QIcon icon(dot);
  icon.addPixmap(selected, QIcon::Selected);
  return icon;
}

QString colorLabel(const QString &color) {
  if (color == QLatin1String("blue")) return I18n::text(QStringLiteral("containers.color.blue"));
  if (color == QLatin1String("turquoise")) return I18n::text(QStringLiteral("containers.color.turquoise"));
  if (color == QLatin1String("green")) return I18n::text(QStringLiteral("containers.color.green"));
  if (color == QLatin1String("yellow")) return I18n::text(QStringLiteral("containers.color.yellow"));
  if (color == QLatin1String("orange")) return I18n::text(QStringLiteral("containers.color.orange"));
  if (color == QLatin1String("red")) return I18n::text(QStringLiteral("containers.color.red"));
  if (color == QLatin1String("pink")) return I18n::text(QStringLiteral("containers.color.pink"));
  if (color == QLatin1String("purple")) return I18n::text(QStringLiteral("containers.color.purple"));
  return I18n::text(QStringLiteral("containers.color.toolbar"));
}

// The name dialog of add and rename; nullopt when cancelled or invalid.
std::optional<QString> askName(QWidget *parent, const QString &initial) {
  QInputDialog dialog(parent);
  dialog.setObjectName(QStringLiteral("containers-name-dialog"));
  dialog.setWindowTitle(I18n::text(QStringLiteral("settings.containers.name_title")));
  dialog.setLabelText(I18n::text(QStringLiteral("settings.containers.name_label")));
  dialog.setInputMode(QInputDialog::TextInput);
  dialog.setTextValue(initial);
  if (dialog.exec() != QDialog::Accepted) return std::nullopt;
  const QString name = dialog.textValue().trimmed();
  if (!ContainerRegistry::validName(name)) return std::nullopt;
  return name;
}

// Marks the workspaces card's stand-in for a container the engine has not listed yet.
constexpr int kWaitingContainerRole = Qt::UserRole + 1;

// The workspace name dialog of add and rename; nullopt when cancelled.
std::optional<QString> askWorkspaceName(QWidget *parent, const QString &titleKey, const QString &initial) {
  QInputDialog dialog(parent);
  dialog.setObjectName(QStringLiteral("workspaceNameDialog"));
  dialog.setWindowTitle(I18n::text(titleKey));
  dialog.setLabelText(I18n::text(QStringLiteral("workspaces.name_label")));
  dialog.setInputMode(QInputDialog::TextInput);
  dialog.setTextValue(initial);
  if (dialog.exec() != QDialog::Accepted) return std::nullopt;
  return dialog.textValue().trimmed();
}

// Settings › Workspaces and containers: the workspaces card (on/off, the
// list, and the selected workspace's color, icon and new-tab container).
// Every change goes straight to the shared registry; the windows follow it.
QFrame *buildWorkspacesCard(QWidget *page, WorkspaceRegistry *registry,
                            const std::function<ContainerRegistry *()> &containerRegistry,
                            const std::function<int(const QUuid &)> &tabCount) {
  auto *card = makeCard(page, I18n::text(QStringLiteral("settings.workspaces.card")));
  auto *enabled = new GlowToggleSwitch(card);
  enabled->setObjectName(QStringLiteral("workspaces-enabled-switch"));
  enabled->setChecked(registry->enabled());
  enabled->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.enabled")));
  QWidget *enabledRow = settingRow(card, I18n::text(QStringLiteral("settings.workspaces.enabled")),
                                   I18n::text(QStringLiteral("settings.workspaces.description")), enabled);
  addRow(card, enabledRow);

  auto *swipe = new GlowToggleSwitch(card);
  swipe->setObjectName(QStringLiteral("workspaces-swipe-switch"));
  swipe->setChecked(registry->swipeSwitch());
  swipe->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.swipe")));
  QWidget *swipeRow = settingRow(card, I18n::text(QStringLiteral("settings.workspaces.swipe")),
                                 I18n::text(QStringLiteral("settings.workspaces.swipe_description")), swipe);
  addRow(card, swipeRow);

  auto *body = new QWidget(card);
  body->setObjectName(QStringLiteral("workspaces-card"));
  auto *bodyLayout = new QVBoxLayout(body);
  bodyLayout->setContentsMargins(18, 14, 18, 16);
  bodyLayout->setSpacing(10);
  auto *list = new QListWidget(body);
  list->setObjectName(QStringLiteral("workspaces-list"));
  list->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.list")));
  list->setMinimumHeight(120);
  list->setIconSize(QSize(14, 14));
  bodyLayout->addWidget(list);

  auto *details = new QHBoxLayout();
  details->setSpacing(8);
  auto *colors = new QComboBox(body);
  colors->setObjectName(QStringLiteral("workspaces-color-combo"));
  colors->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.color")));
  for (const QString &color : WorkspaceRegistry::colorNames())
    colors->addItem(colorDot(ContainerRegistry::colorCode(color)), colorLabel(color), color);
  auto *icon = new QLineEdit(body);
  icon->setObjectName(QStringLiteral("workspaces-icon-edit"));
  icon->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.icon")));
  icon->setToolTip(I18n::text(QStringLiteral("settings.workspaces.icon")));
  icon->setMaximumWidth(64);
  auto *containers = new QComboBox(body);
  containers->setObjectName(QStringLiteral("workspaces-container-combo"));
  containers->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.container")));
  containers->setToolTip(I18n::text(QStringLiteral("settings.workspaces.container")));
  details->addWidget(colors);
  details->addWidget(icon);
  details->addWidget(containers, 1);
  bodyLayout->addLayout(details);

  auto *controls = new QHBoxLayout();
  controls->setSpacing(8);
  auto *add = new QPushButton(I18n::text(QStringLiteral("workspaces.new")), body);
  add->setObjectName(QStringLiteral("workspaces-add-button"));
  auto *rename = new QPushButton(I18n::text(QStringLiteral("workspaces.rename")), body);
  rename->setObjectName(QStringLiteral("workspaces-rename-button"));
  auto *remove = new QPushButton(I18n::text(QStringLiteral("workspaces.delete")), body);
  remove->setObjectName(QStringLiteral("workspaces-delete-button"));
  remove->setProperty("danger", true);
  controls->addStretch(1);
  controls->addWidget(add);
  controls->addWidget(rename);
  controls->addWidget(remove);
  bodyLayout->addLayout(controls);
  cardLayout(card)->addWidget(body);

  const QPointer<WorkspaceRegistry> guarded(registry);
  const auto selected = [guarded, list]() -> std::optional<dalinira::core::WorkspaceInfo> {
    const auto *item = list->currentItem();
    return guarded && item ? guarded->find(item->data(Qt::UserRole).toUuid()) : std::nullopt;
  };
  // Kutusuz plus the engine's containers; a stored id the list does not
  // have (yet) shows as Kutusuz without being overwritten.
  const auto fillContainers = [containers, containerRegistry] {
    const QSignalBlocker block(containers);
    containers->clear();
    containers->addItem(I18n::text(QStringLiteral("containers.none")), 0);
    if (const auto *engine = containerRegistry ? containerRegistry() : nullptr)
      for (const auto &container : engine->containers())
        containers->addItem(colorDot(ContainerRegistry::colorCode(container.color)), container.name, container.id);
  };
  const auto syncControls = [guarded, selected, enabled, swipe, body, colors, icon, containers, rename, remove,
                             containerRegistry] {
    if (!guarded) return;
    const auto workspace = selected();
    const auto *engine = containerRegistry ? containerRegistry() : nullptr;
    const bool listReady = engine && engine->loaded();
    {
      const QSignalBlocker block(enabled);
      enabled->setChecked(guarded->enabled());
      const QSignalBlocker blockSwipe(swipe);
      swipe->setChecked(guarded->swipeSwitch());
    }
    swipe->setEnabled(guarded->enabled());
    body->setEnabled(guarded->enabled());
    rename->setEnabled(workspace.has_value());
    remove->setEnabled(workspace.has_value() && guarded->workspaces().size() > 1);
    colors->setEnabled(workspace.has_value());
    icon->setEnabled(workspace.has_value());
    // Until the engine's list is there, the choice waits for it.
    containers->setEnabled(workspace.has_value() && listReady);
    const QSignalBlocker blockColors(colors);
    const QSignalBlocker blockContainers(containers);
    colors->setCurrentIndex(workspace ? qMax(0, colors->findData(workspace->color)) : 0);
    // A stored container the list does not have yet shows as itself, not as
    // Kutusuz (once the list is there, a missing one counts as Kutusuz).
    for (int i = containers->count() - 1; i >= 0; --i)
      if (containers->itemData(i, kWaitingContainerRole).toBool()) containers->removeItem(i);
    int containerIndex = workspace ? containers->findData(workspace->defaultContainer) : 0;
    if (workspace && containerIndex < 0 && workspace->defaultContainer > 0 && !listReady) {
      containers->addItem(I18n::text(QStringLiteral("settings.workspaces.container_waiting")),
                          workspace->defaultContainer);
      containerIndex = containers->count() - 1;
      containers->setItemData(containerIndex, true, kWaitingContainerRole);
    }
    containers->setCurrentIndex(qMax(0, containerIndex));
    icon->setText(workspace ? workspace->icon : QString());
    icon->setPlaceholderText(workspace ? WorkspaceRegistry::displayIcon(*workspace) : QString());
  };
  const auto refresh = [guarded, list, syncControls] {
    if (!guarded) return;
    const QUuid keep = list->currentItem() ? list->currentItem()->data(Qt::UserRole).toUuid() : QUuid();
    const QSignalBlocker block(list);
    list->clear();
    for (const auto &workspace : guarded->workspaces()) {
      auto *item = new QListWidgetItem(colorDot(ContainerRegistry::colorCode(workspace.color)),
                                       WorkspaceRegistry::displayIcon(workspace) + QStringLiteral("  ") + workspace.name,
                                       list);
      item->setData(Qt::UserRole, workspace.id);
      if (workspace.id == keep) list->setCurrentItem(item);
    }
    if (!list->currentItem() && list->count() > 0) list->setCurrentRow(0);
    syncControls();
  };
  QObject::connect(registry, &WorkspaceRegistry::changed, card, refresh);
  QObject::connect(registry, &WorkspaceRegistry::enabledChanged, card, syncControls);
  QObject::connect(registry, &WorkspaceRegistry::swipeSwitchChanged, card, syncControls);
  if (auto *engine = containerRegistry ? containerRegistry() : nullptr)
    QObject::connect(engine, &ContainerRegistry::changed, card, [fillContainers, syncControls] {
      fillContainers();
      syncControls();
    });
  QObject::connect(list, &QListWidget::currentItemChanged, card, syncControls);

  QObject::connect(enabled, &QCheckBox::toggled, card, [guarded](bool on) {
    if (guarded) guarded->setEnabled(on);
  });
  QObject::connect(swipe, &QCheckBox::toggled, card, [guarded](bool on) {
    if (guarded) guarded->setSwipeSwitch(on);
  });
  // Edits one field of the selected workspace; a refused value (an icon of
  // more than one character) puts the stored one back.
  const auto edit = [guarded, selected, syncControls](const std::function<void(dalinira::core::WorkspaceInfo &)> &change) {
    auto workspace = selected();
    if (!guarded || !workspace) return;
    change(*workspace);
    if (!guarded->update(*workspace)) syncControls();
  };
  QObject::connect(colors, &QComboBox::currentIndexChanged, card, [edit, colors] {
    edit([&](auto &workspace) { workspace.color = colors->currentData().toString(); });
  });
  QObject::connect(containers, &QComboBox::currentIndexChanged, card, [edit, containers] {
    edit([&](auto &workspace) { workspace.defaultContainer = containers->currentData().toInt(); });
  });
  QObject::connect(icon, &QLineEdit::editingFinished, card, [edit, icon, selected] {
    const auto workspace = selected();
    if (workspace && icon->text().trimmed() != workspace->icon)
      edit([&](auto &changed) { changed.icon = icon->text().trimmed(); });
  });
  QObject::connect(add, &QPushButton::clicked, card, [guarded, list, page] {
    const auto name = askWorkspaceName(page, QStringLiteral("workspaces.name_title"), {});
    if (!name || !guarded) return;
    // The next color in the palette, as the window's "+" picks it.
    const QStringList palette = WorkspaceRegistry::colorNames();
    const QString color = palette.value(guarded->workspaces().size() % palette.size());
    if (const auto created = guarded->add(*name, QString(), color, 0))
      for (int row = 0; row < list->count(); ++row)
        if (list->item(row)->data(Qt::UserRole).toUuid() == created->id) list->setCurrentRow(row);
  });
  QObject::connect(rename, &QPushButton::clicked, card, [edit, selected, page] {
    const auto workspace = selected();
    if (!workspace) return;
    const auto name = askWorkspaceName(page, QStringLiteral("workspaces.rename"), workspace->name);
    if (name && *name != workspace->name) edit([&](auto &changed) { changed.name = *name; });
  });
  QObject::connect(remove, &QPushButton::clicked, card, [guarded, selected, tabCount, page] {
    const auto workspace = selected();
    if (!guarded || !workspace || guarded->workspaces().size() <= 1) return;
    // The first workspace takes the tabs (the second when deleting the first).
    QUuid fallback = guarded->first().id;
    if (fallback == workspace->id) fallback = guarded->next(workspace->id, 1);
    const auto fallbackInfo = guarded->find(fallback);
    QMessageBox box(QMessageBox::Warning, I18n::text(QStringLiteral("workspaces.delete")),
                    I18n::text(QStringLiteral("workspaces.delete_confirm"))
                        .arg(workspace->name, fallbackInfo ? fallbackInfo->name : QString())
                        .arg(tabCount ? tabCount(workspace->id) : 0),
                    QMessageBox::NoButton, page);
    box.setObjectName(QStringLiteral("workspaces-delete-confirm"));
    box.setTextFormat(Qt::PlainText);
    QPushButton *confirm = box.addButton(I18n::text(QStringLiteral("workspaces.delete")), QMessageBox::DestructiveRole);
    box.setDefaultButton(box.addButton(QMessageBox::Cancel));
    box.exec();
    if (box.clickedButton() == confirm && guarded) guarded->remove(workspace->id);
  });

  // Live language change: the texts this card set itself.
  QObject::connect(&dalinira::i18n::LanguageManager::instance(), &dalinira::i18n::LanguageManager::languageChanged, card,
                   [card, enabledRow, enabled, swipeRow, swipe, list, colors, icon, containers, add, rename, remove, fillContainers,
                    syncControls] {
                     if (auto *title = card->findChild<QLabel *>(QStringLiteral("settings-card-title")))
                       title->setText(I18n::text(QStringLiteral("settings.workspaces.card")));
                     if (auto *label = enabledRow->findChild<QLabel *>(QStringLiteral("settings-row-title")))
                       label->setText(I18n::text(QStringLiteral("settings.workspaces.enabled")));
                     if (auto *label = enabledRow->findChild<QLabel *>(QStringLiteral("settings-row-description")))
                       label->setText(I18n::text(QStringLiteral("settings.workspaces.description")));
                     enabled->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.enabled")));
                     if (auto *label = swipeRow->findChild<QLabel *>(QStringLiteral("settings-row-title")))
                       label->setText(I18n::text(QStringLiteral("settings.workspaces.swipe")));
                     if (auto *label = swipeRow->findChild<QLabel *>(QStringLiteral("settings-row-description")))
                       label->setText(I18n::text(QStringLiteral("settings.workspaces.swipe_description")));
                     swipe->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.swipe")));
                     list->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.list")));
                     colors->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.color")));
                     for (int i = 0; i < colors->count(); ++i)
                       colors->setItemText(i, colorLabel(colors->itemData(i).toString()));
                     icon->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.icon")));
                     icon->setToolTip(I18n::text(QStringLiteral("settings.workspaces.icon")));
                     containers->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.container")));
                     containers->setToolTip(I18n::text(QStringLiteral("settings.workspaces.container")));
                     fillContainers();
                     syncControls();
                     add->setText(I18n::text(QStringLiteral("workspaces.new")));
                     rename->setText(I18n::text(QStringLiteral("workspaces.rename")));
                     remove->setText(I18n::text(QStringLiteral("workspaces.delete")));
                   });
  fillContainers();
  refresh();
  return card;
}

}  // namespace

QWidget *SettingsPage::createContainersSection() {
  Section section = makeSection(I18n::text(QStringLiteral("settings.category.containers")).toHtmlEscaped(),
                                I18n::text(QStringLiteral("settings.containers.description")).toHtmlEscaped());
  if (auto *workspaces = hooks_.workspaceRegistry ? hooks_.workspaceRegistry() : nullptr)
    section.layout->addWidget(
        buildWorkspacesCard(section.page, workspaces, hooks_.containerRegistry, hooks_.workspaceTabCount));
  auto *card = makeCard(section.page, I18n::text(QStringLiteral("settings.containers.card")));
  section.layout->addWidget(card);
  section.layout->addStretch();

  ContainerRegistry *registry = hooks_.containerRegistry ? hooks_.containerRegistry() : nullptr;
  if (!registry) {
    auto *unavailable = new QLabel(I18n::text(QStringLiteral("settings.containers.unavailable")), card);
    unavailable->setObjectName(QStringLiteral("settings-site-empty"));
    unavailable->setWordWrap(true);
    unavailable->setContentsMargins(18, 16, 18, 16);
    cardLayout(card)->addWidget(unavailable);
    return section.page;
  }

  auto *body = new QWidget(card);
  auto *bodyLayout = new QVBoxLayout(body);
  bodyLayout->setContentsMargins(18, 14, 18, 16);
  bodyLayout->setSpacing(10);
  auto *list = new QListWidget(body);
  list->setObjectName(QStringLiteral("containers-list"));
  list->setAccessibleName(I18n::text(QStringLiteral("settings.containers.list")));
  list->setMinimumHeight(150);
  list->setIconSize(QSize(14, 14));
  bodyLayout->addWidget(list);

  auto *controls = new QHBoxLayout();
  controls->setSpacing(8);
  auto *colors = new QComboBox(body);
  colors->setObjectName(QStringLiteral("containers-color-combo"));
  colors->setAccessibleName(I18n::text(QStringLiteral("settings.containers.color")));
  for (const QString &color : ContainerRegistry::colorNames())
    colors->addItem(colorDot(ContainerRegistry::colorCode(color)), colorLabel(color), color);
  auto *add = new QPushButton(I18n::text(QStringLiteral("settings.containers.add")), body);
  add->setObjectName(QStringLiteral("containers-add-button"));
  auto *rename = new QPushButton(I18n::text(QStringLiteral("settings.containers.rename")), body);
  rename->setObjectName(QStringLiteral("containers-rename-button"));
  auto *remove = new QPushButton(I18n::text(QStringLiteral("settings.containers.delete")), body);
  remove->setObjectName(QStringLiteral("containers-delete-button"));
  remove->setProperty("danger", true);
  controls->addWidget(colors);
  controls->addStretch(1);
  controls->addWidget(add);
  controls->addWidget(rename);
  controls->addWidget(remove);
  bodyLayout->addLayout(controls);
  cardLayout(card)->addWidget(body);
  // Until the engine's list arrives (or while the engine is not running).
  auto *waiting = new QLabel(I18n::text(QStringLiteral("settings.containers.unavailable")), card);
  waiting->setObjectName(QStringLiteral("settings-site-empty"));
  waiting->setWordWrap(true);
  waiting->setContentsMargins(18, 16, 18, 16);
  cardLayout(card)->addWidget(waiting);

  const QPointer<ContainerRegistry> guarded(registry);
  const auto selected = [guarded, list]() -> std::optional<dalinira::engine::ContainerInfo> {
    const auto *item = list->currentItem();
    return guarded && item ? guarded->find(item->data(Qt::UserRole).toInt()) : std::nullopt;
  };
  const auto syncControls = [selected, colors, rename, remove] {
    const auto container = selected();
    rename->setEnabled(container.has_value());
    remove->setEnabled(container.has_value());
    colors->setEnabled(container.has_value());
    if (container) {
      const QSignalBlocker block(colors);
      colors->setCurrentIndex(qMax(0, colors->findData(container->color)));
    }
  };
  refreshContainers_ = [guarded, list, syncControls, body, waiting] {
    if (!guarded) return;
    body->setVisible(guarded->loaded());
    waiting->setVisible(!guarded->loaded());
    const int keep = list->currentItem() ? list->currentItem()->data(Qt::UserRole).toInt() : 0;
    const QSignalBlocker block(list);
    list->clear();
    for (const auto &container : guarded->containers()) {
      auto *item = new QListWidgetItem(colorDot(ContainerRegistry::colorCode(container.color)), container.name, list);
      item->setData(Qt::UserRole, container.id);
      if (container.id == keep) list->setCurrentItem(item);
    }
    syncControls();
  };
  connect(registry, &ContainerRegistry::changed, section.page, [this] {
    if (refreshContainers_) refreshContainers_();
  });
  connect(list, &QListWidget::currentItemChanged, section.page, syncControls);

  connect(colors, &QComboBox::currentIndexChanged, section.page, [this, selected, colors] {
    const auto container = selected();
    const QString color = colors->currentData().toString();
    if (container && color != container->color && hooks_.updateContainer)
      hooks_.updateContainer(container->id, container->name, color, container->icon);
  });
  connect(add, &QPushButton::clicked, section.page, [this, guarded, page = section.page] {
    const auto name = askName(page, {});
    if (!name || !guarded || !hooks_.addContainer) return;
    // The first color no container uses yet (then round again).
    QString color = ContainerRegistry::colorNames().first();
    const auto existing = guarded->containers();
    for (const QString &candidate : ContainerRegistry::colorNames())
      if (std::none_of(existing.begin(), existing.end(), [&](const auto &c) { return c.color == candidate; })) {
        color = candidate;
        break;
      }
    hooks_.addContainer(*name, color);
  });
  connect(rename, &QPushButton::clicked, section.page, [this, selected, page = section.page] {
    const auto container = selected();
    if (!container) return;
    const auto name = askName(page, container->name);
    if (name && *name != container->name && hooks_.updateContainer)
      hooks_.updateContainer(container->id, *name, container->color, container->icon);
  });
  connect(remove, &QPushButton::clicked, section.page, [this, selected, page = section.page] {
    const auto container = selected();
    if (!container || !hooks_.deleteContainer) return;
    const int tabs = hooks_.containerTabCount ? hooks_.containerTabCount(container->id) : 0;
    QString question = I18n::text(QStringLiteral("settings.containers.delete_confirm")).arg(container->name).arg(tabs);
    const QPointer<dalinira::TabArchiver> archiver = hooks_.tabArchiver ? hooks_.tabArchiver() : nullptr;
    if (const int archived = archiver ? archiver->store().tabCountInContainer(container->id) : 0)
      question += QLatin1Char('\n') + I18n::text(QStringLiteral("settings.containers.delete_archived")).arg(archived);
    QMessageBox box(QMessageBox::Warning, I18n::text(QStringLiteral("settings.containers.delete_title")), question,
                    QMessageBox::NoButton, page);
    box.setObjectName(QStringLiteral("containers-delete-confirm"));
    box.setTextFormat(Qt::PlainText);
    QPushButton *confirm = box.addButton(I18n::text(QStringLiteral("settings.containers.delete")), QMessageBox::DestructiveRole);
    QPushButton *cancel = box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(cancel);
    box.exec();
    if (box.clickedButton() != confirm) return;
    const QPointer<QWidget> guardedPage(page);
    // First, so no archived tab is left without its container.
    if (archiver && !archiver->store().removeContainer(container->id)) {
      QMessageBox::warning(page, I18n::text(QStringLiteral("settings.containers.delete_title")),
                           I18n::text(QStringLiteral("settings.containers.archive_failed")));
      return;
    }
    hooks_.deleteContainer(container->id, [guardedPage](bool deleted) {
      if (!deleted && guardedPage)
        QMessageBox::warning(guardedPage, I18n::text(QStringLiteral("settings.containers.delete_title")),
                             I18n::text(QStringLiteral("settings.containers.delete_failed")));
    });
  });

  // Live language change: the texts this section set itself.
  connect(&dalinira::i18n::LanguageManager::instance(), &dalinira::i18n::LanguageManager::languageChanged, section.page,
          [list, colors, add, rename, remove] {
            list->setAccessibleName(I18n::text(QStringLiteral("settings.containers.list")));
            colors->setAccessibleName(I18n::text(QStringLiteral("settings.containers.color")));
            for (int i = 0; i < colors->count(); ++i) colors->setItemText(i, colorLabel(colors->itemData(i).toString()));
            add->setText(I18n::text(QStringLiteral("settings.containers.add")));
            rename->setText(I18n::text(QStringLiteral("settings.containers.rename")));
            remove->setText(I18n::text(QStringLiteral("settings.containers.delete")));
          });
  refreshContainers_();
  return section.page;
}
