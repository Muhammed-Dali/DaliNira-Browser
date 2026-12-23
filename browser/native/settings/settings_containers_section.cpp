// Settings › Workspaces and containers. Workspaces group tabs; containers
// (kept by Gecko) separate cookies and site data. Changes go to the shared
// registry or, for containers, to the host through SettingsPage::Hooks; the
// lists always show the registries.
#include "settings_page.h"
#include "settings_ui_helpers.h"
#include "flow_layout.h"
#include "workspace_dialogs.h"
#include "desktop_tabs/tab_archiver.h"
#include "core/glow_toggle_switch.h"
#include "core/workspace_registry.h"
#include "engine/gecko/container_registry.h"
#include "i18n/i18n.h"
#include "i18n/language_manager.h"
#include "i18n/widget_i18n.h"
#include "layout/browser_layout.h"
#include "layout/theme_catalog.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <vector>

using namespace dalinira::settings_ui;
using dalinira::core::WorkspaceRegistry;
using dalinira::engine::ContainerRegistry;

namespace {

// List rows: the text role is the name alone.
constexpr int kSymbolRole = Qt::UserRole + 1;  // the workspace's icon or letter
constexpr int kNoteRole = Qt::UserRole + 2;    // its default container

// Color, symbol and name; the default container at the end of the row.
class IdentityRow final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;

  QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const override {
    return {0, qMax(44, option.fontMetrics.height() + 24)};
  }

  void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override {
    QStyleOptionViewItem row = option;
    initStyleOption(&row, index);
    const QIcon dot = row.icon;
    row.text.clear();
    row.icon = QIcon();
    const QStyle *style = row.widget ? row.widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &row, painter, row.widget);

    const bool light = dalinira::layout::applicationUsesLightTheme();
    const bool selected = row.state & QStyle::State_Selected;
    QColor text(light ? QStringLiteral("#17212b") : QStringLiteral("#e6edf5"));
    QColor muted(light ? QStringLiteral("#526274") : QStringLiteral("#9aabbd"));
    if (selected) text = muted = dalinira::theme::resolveActiveTheme(light).accentSoftText;
    painter->save();
    if (!(row.state & QStyle::State_Enabled)) painter->setOpacity(0.5);
    QRect area = option.rect.adjusted(14, 0, -14, 0);
    dot.paint(painter, QRect(area.left(), area.center().y() - 6, 14, 14), Qt::AlignCenter,
              selected ? QIcon::Selected : QIcon::Normal);
    area.setLeft(area.left() + 26);
    QFont font = option.font;
    font.setPixelSize(qMax(14, QFontInfo(option.font).pixelSize()));
    painter->setPen(text);
    const auto draw = [&](QRect place, const QString &what, Qt::Alignment side) {
      painter->setFont(font);
      painter->drawText(place, side | Qt::AlignVCenter | Qt::TextSingleLine,
                        painter->fontMetrics().elidedText(what, Qt::ElideRight, place.width()));
    };
    if (const QString symbol = index.data(kSymbolRole).toString(); !symbol.isEmpty()) {
      draw(QRect(area.left(), area.top(), 24, area.height()), symbol, Qt::AlignHCenter);
      area.setLeft(area.left() + 34);
    }
    int nameWidth = area.width();
    if (const QString note = index.data(kNoteRole).toString(); !note.isEmpty()) {
      const int wanted = QFontMetrics(font).horizontalAdvance(note) + 2;
      // Shortened only when the name needs the room as well.
      QFont bold = font;
      bold.setWeight(QFont::DemiBold);
      const int name = QFontMetrics(bold).horizontalAdvance(index.data(Qt::DisplayRole).toString()) + 18;
      const int noteWidth = qMin(wanted, qMax(area.width() * 2 / 5, area.width() - name));
      nameWidth -= noteWidth + 16;
      painter->setPen(muted);
      draw(QRect(area.right() - noteWidth, area.top(), noteWidth, area.height()), note, Qt::AlignRight);
      painter->setPen(text);
    }
    font.setWeight(QFont::DemiBold);
    draw(QRect(area.left(), area.top(), nameWidth, area.height()), index.data(Qt::DisplayRole).toString(),
         Qt::AlignLeft);
    painter->restore();
  }
};

// As high as its rows, up to six; more rows scroll.
class IdentityList final : public QListWidget {
 public:
  IdentityList(const char *name, QWidget *parent) : QListWidget(parent) {
    setObjectName(QString::fromLatin1(name));
    setProperty("identityList", true);
    setProperty(dalinira::i18n::kSkipRetranslationProperty, true);  // names the user gave
    setItemDelegate(new IdentityRow(this));
    setIconSize(QSize(14, 14));
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  }
  QSize sizeHint() const override {
    const int row = count() > 0 ? sizeHintForRow(0) : 44;
    return {240, qBound(1, count(), 6) * row + 2 * frameWidth()};
  }
  QSize minimumSizeHint() const override { return {120, sizeHint().height()}; }
};

// The texts of a card: set now, and again when the language changes.
class Texts {
 public:
  void add(std::function<void()> set) {
    set();
    sets_.push_back(std::move(set));
  }
  void refresh() const {
    for (const auto &set : sets_) set();
  }

 private:
  std::vector<std::function<void()>> sets_;
};

QLabel *cardNote(QWidget *card, const char *style) {
  auto *label = new QLabel(card);
  label->setObjectName(QString::fromLatin1(style));
  label->setTextFormat(Qt::PlainText);
  label->setWordWrap(true);
  return label;
}

QVBoxLayout *cardBody(QWidget *body) {
  auto *layout = new QVBoxLayout(body);
  layout->setContentsMargins(18, 10, 18, 18);
  layout->setSpacing(14);
  return layout;
}

// A visible label above its control, for the line of fields under a list.
QLabel *addField(FlowLayout *line, QWidget *control, QWidget *parent) {
  auto *box = new QWidget(parent);
  auto *column = new QVBoxLayout(box);
  column->setContentsMargins(0, 0, 0, 0);
  column->setSpacing(6);
  auto *label = new QLabel(box);
  label->setObjectName(QStringLiteral("settings-home-field-label"));
  label->setBuddy(control);
  column->addWidget(label);
  column->addWidget(control);
  line->addWidget(box);
  return label;
}

struct ListButtons {
  IdentityButton *add, *rename, *remove;
};

ListButtons addListButtons(QVBoxLayout *layout, QWidget *body, const QString &prefix) {
  const auto make = [&](BrowserIcon icon, IdentityButton::Kind kind, const char *name) {
    auto *button = new IdentityButton(icon, kind, body);
    button->setObjectName(prefix + QString::fromLatin1(name));
    return button;
  };
  ListButtons buttons{make(BrowserIcon::NewTab, IdentityButton::Kind::Primary, "-add-button"),
                      make(BrowserIcon::Pencil, IdentityButton::Kind::Normal, "-rename-button"),
                      make(BrowserIcon::Trash, IdentityButton::Kind::Danger, "-delete-button")};
  auto *line = new FlowLayout(8);
  line->addWidget(buttons.add);
  line->addWidget(buttons.rename);
  line->addWidget(buttons.remove);
  layout->addLayout(line);
  return buttons;
}

void retranslateColors(QComboBox *colors) {
  for (int i = 0; i < colors->count(); ++i) colors->setItemText(i, colorLabel(colors->itemData(i).toString()));
}

void onLanguageChange(QObject *context, const std::function<void()> &run) {
  QObject::connect(&dalinira::i18n::LanguageManager::instance(), &dalinira::i18n::LanguageManager::languageChanged,
                   context, run);
}

// The workspaces card: on/off, swiping, the list, and the selected
// workspace's color, icon and new-tab container. Every change goes straight
// to the shared registry; the windows follow it.
QFrame *buildWorkspacesCard(QWidget *page, WorkspaceRegistry *registry,
                            const std::function<ContainerRegistry *()> &containerRegistry,
                            const std::function<int(const QUuid &)> &tabCount) {
  const auto texts = std::make_shared<Texts>();
  auto *card = makeCard(page, I18n::text(QStringLiteral("settings.workspaces.card")));
  auto *explain = cardNote(card, "settings-row-description");
  explain->setContentsMargins(18, 0, 18, 14);
  cardLayout(card)->addWidget(explain);

  auto *enabled = new GlowToggleSwitch(card);
  enabled->setObjectName(QStringLiteral("workspaces-enabled-switch"));
  enabled->setChecked(registry->enabled());
  QWidget *enabledRow = settingRow(card, I18n::text(QStringLiteral("settings.workspaces.enabled")),
                                   I18n::text(QStringLiteral("settings.workspaces.description")), enabled);
  addRow(card, enabledRow);

  auto *swipe = new GlowToggleSwitch(card);
  swipe->setObjectName(QStringLiteral("workspaces-swipe-switch"));
  swipe->setChecked(registry->swipeSwitch());
  QWidget *swipeRow = settingRow(card, I18n::text(QStringLiteral("settings.workspaces.swipe")),
                                 I18n::text(QStringLiteral("settings.workspaces.swipe_description")), swipe);
  addRow(card, swipeRow);
  auto *swipeHint = cardNote(card, "settings-subpage-note");
  cardLayout(card)->addWidget(swipeHint);

  auto *body = new QWidget(card);
  body->setObjectName(QStringLiteral("workspaces-card"));
  auto *bodyLayout = cardBody(body);
  auto *list = new IdentityList("workspaces-list", body);
  bodyLayout->addWidget(list);

  auto *details = new FlowLayout(12);
  auto *colors = new QComboBox(body);
  colors->setObjectName(QStringLiteral("workspaces-color-combo"));
  colors->setSizeAdjustPolicy(QComboBox::AdjustToContents);
  fillColorCombo(colors);
  auto *icon = new QLineEdit(body);
  icon->setObjectName(QStringLiteral("workspaces-icon-edit"));
  icon->setFixedWidth(84);
  auto *containers = new QComboBox(body);
  containers->setObjectName(QStringLiteral("workspaces-container-combo"));
  containers->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  containers->setMinimumContentsLength(20);
  containers->setProperty(dalinira::i18n::kSkipRetranslationProperty, true);
  auto *colorLabelText = addField(details, colors, body);
  auto *iconLabelText = addField(details, icon, body);
  auto *containerLabelText = addField(details, containers, body);
  bodyLayout->addLayout(details);
  const auto [add, rename, remove] = addListButtons(bodyLayout, body, QStringLiteral("workspaces"));
  cardLayout(card)->addWidget(body);

  texts->add([=] {
    const auto row = [](QWidget *owner, const char *name, const QString &text) {
      if (auto *label = owner->findChild<QLabel *>(QString::fromLatin1(name))) label->setText(text);
    };
    row(card, "settings-card-title", I18n::text(QStringLiteral("settings.workspaces.card")));
    row(enabledRow, "settings-row-title", I18n::text(QStringLiteral("settings.workspaces.enabled")));
    row(enabledRow, "settings-row-description", I18n::text(QStringLiteral("settings.workspaces.description")));
    row(swipeRow, "settings-row-title", I18n::text(QStringLiteral("settings.workspaces.swipe")));
    row(swipeRow, "settings-row-description", I18n::text(QStringLiteral("settings.workspaces.swipe_description")));
    explain->setText(I18n::text(QStringLiteral("settings.workspaces.explain")));
    swipeHint->setText(I18n::text(QStringLiteral("settings.workspaces.swipe_hint")));
    enabled->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.enabled")));
    swipe->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.swipe")));
    list->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.list")));
    colorLabelText->setText(I18n::text(QStringLiteral("settings.workspaces.color")));
    colors->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.color")));
    retranslateColors(colors);
    iconLabelText->setText(I18n::text(QStringLiteral("workspaces.icon_label")));
    icon->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.icon")));
    icon->setToolTip(I18n::text(QStringLiteral("settings.workspaces.icon")));
    containerLabelText->setText(I18n::text(QStringLiteral("workspaces.default_container")));
    containers->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.container")));
    containers->setToolTip(I18n::text(QStringLiteral("settings.workspaces.container")));
    add->setText(I18n::text(QStringLiteral("workspaces.name_title")));
    rename->setText(I18n::text(QStringLiteral("settings.workspaces.rename")));
    remove->setText(I18n::text(QStringLiteral("settings.workspaces.delete")));
  });

  const QPointer<WorkspaceRegistry> guarded(registry);
  const auto engineList = [containerRegistry]() -> ContainerRegistry * {
    return containerRegistry ? containerRegistry() : nullptr;
  };
  const auto selected = [guarded, list]() -> std::optional<dalinira::core::WorkspaceInfo> {
    const auto *item = list->currentItem();
    return guarded && item ? guarded->find(item->data(Qt::UserRole).toUuid()) : std::nullopt;
  };
  const auto syncControls = [=] {
    if (!guarded) return;
    const auto workspace = selected();
    const auto *engine = engineList();
    {
      const QSignalBlocker block(enabled);
      enabled->setChecked(guarded->enabled());
      const QSignalBlocker blockSwipe(swipe);
      swipe->setChecked(guarded->swipeSwitch());
    }
    swipe->setEnabled(guarded->enabled());
    swipeHint->setVisible(guarded->workspaces().size() < 2);
    body->setEnabled(guarded->enabled());
    rename->setEnabled(workspace.has_value());
    remove->setEnabled(workspace.has_value() && guarded->workspaces().size() > 1);
    colors->setEnabled(workspace.has_value());
    icon->setEnabled(workspace.has_value());
    // Until the engine's list is there, the choice waits for it.
    containers->setEnabled(workspace.has_value() && engine && engine->loaded());
    const QSignalBlocker blockColors(colors);
    colors->setCurrentIndex(workspace ? qMax(0, colors->findData(workspace->color)) : 0);
    fillContainerCombo(containers, engine, workspace ? workspace->defaultContainer : 0);
    icon->setText(workspace ? workspace->icon : QString());
    icon->setPlaceholderText(workspace ? WorkspaceRegistry::displayIcon(*workspace) : QString());
  };
  const auto refresh = [=] {
    if (!guarded) return;
    const auto *engine = engineList();
    const QUuid keep = list->currentItem() ? list->currentItem()->data(Qt::UserRole).toUuid() : QUuid();
    const QSignalBlocker block(list);
    list->clear();
    for (const auto &workspace : guarded->workspaces()) {
      auto *item = new QListWidgetItem(colorDot(ContainerRegistry::colorCode(workspace.color)), workspace.name, list);
      item->setData(Qt::UserRole, workspace.id);
      item->setData(kSymbolRole, WorkspaceRegistry::displayIcon(workspace));
      const auto container = engine ? engine->find(workspace.defaultContainer) : std::nullopt;
      const QString note = container ? container->name
                           : workspace.defaultContainer > 0 && !(engine && engine->loaded())
                               ? I18n::text(QStringLiteral("settings.workspaces.container_waiting"))
                               : I18n::text(QStringLiteral("containers.none"));
      item->setData(kNoteRole, note);
      item->setData(Qt::AccessibleTextRole,
                    I18n::text(QStringLiteral("settings.workspaces.row_accessible")).arg(workspace.name, note));
      if (workspace.id == keep) list->setCurrentItem(item);
    }
    if (!list->currentItem() && list->count() > 0) list->setCurrentRow(0);
    list->updateGeometry();
    syncControls();
  };
  QObject::connect(registry, &WorkspaceRegistry::changed, card, refresh);
  QObject::connect(registry, &WorkspaceRegistry::enabledChanged, card, syncControls);
  QObject::connect(registry, &WorkspaceRegistry::swipeSwitchChanged, card, syncControls);
  if (auto *engine = engineList()) QObject::connect(engine, &ContainerRegistry::changed, card, refresh);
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
  QObject::connect(add, &QPushButton::clicked, card, [guarded, list, page, engineList] {
    const QPointer<QListWidget> shown(list);
    const auto created = addWorkspaceInteractively(page->window(), guarded, engineList());
    if (!created || !shown) return;
    for (int row = 0; row < shown->count(); ++row)
      if (shown->item(row)->data(Qt::UserRole).toUuid() == created->id) shown->setCurrentRow(row);
  });
  QObject::connect(rename, &QPushButton::clicked, card, [guarded, selected, page, engineList] {
    if (const auto workspace = selected())
      editWorkspaceInteractively(page->window(), guarded, workspace->id, engineList());
  });
  QObject::connect(remove, &QPushButton::clicked, card, [guarded, selected, tabCount, page] {
    if (const auto workspace = selected())
      deleteWorkspaceInteractively(page->window(), guarded, workspace->id, tabCount ? tabCount(workspace->id) : 0,
                                   QStringLiteral("workspaces-delete-confirm"));
  });

  onLanguageChange(card, [texts, refresh] {
    texts->refresh();
    refresh();
  });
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
  auto *explain = cardNote(card, "settings-row-description");
  explain->setContentsMargins(18, 0, 18, 14);
  cardLayout(card)->addWidget(explain);
  section.layout->addWidget(card);
  section.layout->addStretch();
  const auto texts = std::make_shared<Texts>();
  texts->add([card, explain] {
    if (auto *title = card->findChild<QLabel *>(QStringLiteral("settings-card-title")))
      title->setText(I18n::text(QStringLiteral("settings.containers.card")));
    explain->setText(I18n::text(QStringLiteral("settings.containers.explain")));
  });
  onLanguageChange(section.page, [texts] { texts->refresh(); });

  // Until the engine's list arrives (or while the engine is not running).
  auto *waiting = cardNote(card, "settings-site-empty");
  waiting->setContentsMargins(18, 16, 18, 16);
  texts->add([waiting] { waiting->setText(I18n::text(QStringLiteral("settings.containers.unavailable"))); });
  ContainerRegistry *registry = hooks_.containerRegistry ? hooks_.containerRegistry() : nullptr;
  if (!registry) {
    cardLayout(card)->addWidget(waiting);
    return section.page;
  }

  auto *body = new QWidget(card);
  auto *bodyLayout = cardBody(body);
  auto *list = new IdentityList("containers-list", body);
  bodyLayout->addWidget(list);
  auto *details = new FlowLayout(12);
  auto *colors = new QComboBox(body);
  colors->setObjectName(QStringLiteral("containers-color-combo"));
  colors->setSizeAdjustPolicy(QComboBox::AdjustToContents);
  fillColorCombo(colors);
  auto *colorLabelText = addField(details, colors, body);
  bodyLayout->addLayout(details);
  const auto [add, rename, remove] = addListButtons(bodyLayout, body, QStringLiteral("containers"));
  cardLayout(card)->addWidget(body);
  cardLayout(card)->addWidget(waiting);
  texts->add([=] {
    list->setAccessibleName(I18n::text(QStringLiteral("settings.containers.list")));
    colorLabelText->setText(I18n::text(QStringLiteral("settings.containers.color")));
    colors->setAccessibleName(I18n::text(QStringLiteral("settings.containers.color")));
    colors->setPlaceholderText(I18n::text(QStringLiteral("settings.containers.choose_first")));
    retranslateColors(colors);
    add->setText(I18n::text(QStringLiteral("settings.containers.add")));
    rename->setText(I18n::text(QStringLiteral("settings.containers.rename")));
    remove->setText(I18n::text(QStringLiteral("settings.containers.delete")));
  });

  const QPointer<ContainerRegistry> guarded(registry);
  const auto selected = [guarded, list]() -> std::optional<dalinira::engine::ContainerInfo> {
    const auto *item = list->currentItem();
    return guarded && item ? guarded->find(item->data(Qt::UserRole).toInt()) : std::nullopt;
  };
  const auto syncControls = [selected, colors, rename = rename, remove = remove] {
    const auto container = selected();
    rename->setEnabled(container.has_value());
    remove->setEnabled(container.has_value());
    colors->setEnabled(container.has_value());
    const QSignalBlocker block(colors);
    colors->setCurrentIndex(container ? qMax(0, colors->findData(container->color)) : -1);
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
    list->updateGeometry();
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
    if (!guarded) return;
    // The first color no container uses yet (then round again).
    QString color = ContainerRegistry::colorNames().first();
    const auto existing = guarded->containers();
    for (const QString &candidate : ContainerRegistry::colorNames())
      if (std::none_of(existing.begin(), existing.end(), [&](const auto &c) { return c.color == candidate; })) {
        color = candidate;
        break;
      }
    const QPointer<QWidget> guardedPage(page);
    IdentityDialog dialog(IdentityDialog::Kind::NewContainer, {QString(), color, QString(), 0}, nullptr, page->window());
    if (dialog.exec() != QDialog::Accepted || !guardedPage || !guarded || !hooks_.addContainer) return;
    hooks_.addContainer(dialog.values().name, dialog.values().color);
  });
  connect(rename, &QPushButton::clicked, section.page, [this, guarded, selected, page = section.page] {
    const auto before = selected();
    if (!before) return;
    const QPointer<QWidget> guardedPage(page);
    IdentityDialog dialog(IdentityDialog::Kind::EditContainer, {before->name, before->color, QString(), 0}, nullptr,
                          page->window());
    if (dialog.exec() != QDialog::Accepted || !guardedPage || !guarded || !hooks_.updateContainer) return;
    auto container = guarded->find(before->id);
    if (!container) return;
    // Only what was changed here; another window may have changed the rest.
    const auto values = dialog.values();
    if (values.name == before->name && values.color == before->color) return;
    if (values.name != before->name) container->name = values.name;
    if (values.color != before->color) container->color = values.color;
    hooks_.updateContainer(container->id, container->name, container->color, container->icon);
  });
  connect(remove, &QPushButton::clicked, section.page, [this, selected, page = section.page] {
    const auto container = selected();
    if (!container || !hooks_.deleteContainer) return;
    const int tabs = hooks_.containerTabCount ? hooks_.containerTabCount(container->id) : 0;
    QString question = I18n::text(QStringLiteral("settings.containers.delete_confirm")).arg(container->name).arg(tabs);
    const QPointer<dalinira::TabArchiver> archiver = hooks_.tabArchiver ? hooks_.tabArchiver() : nullptr;
    if (const int archived = archiver ? archiver->store().tabCountInContainer(container->id) : 0)
      question += QLatin1Char('\n') + I18n::text(QStringLiteral("settings.containers.delete_archived")).arg(archived);
    const QPointer<QWidget> guardedPage(page);
    if (!confirmDelete(page->window(), QStringLiteral("containers-delete-confirm"),
                       I18n::text(QStringLiteral("settings.containers.delete_title")), question) ||
        !guardedPage)
      return;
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

  refreshContainers_();
  return section.page;
}
