#include "workspace_dialogs.h"

#include "i18n/i18n.h"
#include "i18n/widget_i18n.h"
#include "layout/browser_layout.h"
#include "layout/theme_catalog.h"

#include <QComboBox>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>

namespace dalinira::settings_ui {
namespace {

using core::WorkspaceInfo;
using core::WorkspaceRegistry;
using engine::ContainerRegistry;

QColor dangerText(bool light) { return QColor(light ? QStringLiteral("#b42318") : QStringLiteral("#ff9d96")); }

QString windowStyle() {
  const bool light = layout::applicationUsesLightTheme();
  const auto theme = theme::resolveActiveTheme(light);
  QString style = QStringLiteral(R"CSS(
    QDialog { background:@window; color:@text; }
    QLabel { background:transparent; color:@text; font-size:13px; padding:0; }
    QWidget#identity-header { background:@header; border-bottom:1px solid @line; }
    QLabel#identity-mark { background:@markBg; border:1px solid @markLine; border-radius:10px; }
    QLabel#identity-mark[danger="true"] { background:@dangerBg; border-color:@dangerLine; }
    QLabel#identity-title { font-size:18px; font-weight:650; }
    QLabel#identity-explanation, QLabel#identity-icon-hint { color:@muted; }
    QLabel#identity-icon-hint { font-size:12px; }
    QLabel#identity-icon-hint[error="true"] { color:@danger; }
    QLabel#identity-label { font-weight:600; }
    QLabel#identity-question { font-size:14px; }
    QLineEdit { min-height:36px; background:@field; color:@text; border:1px solid @fieldLine; border-radius:8px; padding:0 10px; font-size:14px;
                selection-background-color:@accent; selection-color:@accentText; }
    QLineEdit:focus { border:1px solid @focus; }
    QComboBox { combobox-popup:0; min-height:32px; background:@field; color:@text; border:1px solid @fieldLine; border-radius:8px; padding:2px 10px; font-size:14px; }
    QComboBox:focus { border:1px solid @focus; }
    QComboBox:disabled { color:@muted; }
    QComboBox::drop-down { subcontrol-origin:padding; subcontrol-position:top right; width:26px; border:none; }
    QComboBox QAbstractItemView { background:@field; color:@text; border:1px solid @fieldLine; padding:4px; outline:none; }
    QComboBox QAbstractItemView::item { min-height:32px; padding:4px 8px; border-radius:6px; }
    QComboBox QAbstractItemView::item:selected { background:@softBg; color:@softText; }
    QPushButton { min-height:34px; background:@button; color:@text; border:1px solid @fieldLine; border-radius:8px; padding:0 16px; font-size:14px; font-weight:550; }
    QPushButton:hover { background:@buttonHover; }
    QPushButton:focus { border:1px solid @focus; }
    QPushButton[primary="true"] { background:@accent; color:@accentText; border-color:@accent; }
    QPushButton[primary="true"]:hover { background:@accentHover; }
    QPushButton[primary="true"]:focus { border:2px solid @text; }
    QPushButton[danger="strong"] { background:@dangerBg; color:@danger; border-color:@dangerLine; }
    QPushButton[danger="strong"]:hover { border-color:@danger; }
    QPushButton[danger="strong"]:focus { border:2px solid @danger; }
    QPushButton:disabled { background:@button; color:@muted; border-color:@line; }
  )CSS");
  // Longer names first: "@accent" is also the start of "@accentText".
  const QList<std::pair<const char *, QString>> colors{
      {"@accentHover", theme.accentHover.name()},
      {"@accentText", theme.accentFg.name()},
      {"@accent", theme.accent.name()},
      {"@softBg", theme.accentSoftBg.name()},
      {"@softText", theme.accentSoftText.name()},
      {"@focus", theme.accentFocus.name()},
      {"@markBg", theme.accentSoftBg.name()},
      {"@markLine", theme.accentSoftBorder.name()},
      {"@dangerBg", light ? QStringLiteral("#fdecea") : QStringLiteral("#3a2026")},
      {"@dangerLine", light ? QStringLiteral("#f1b4ae") : QStringLiteral("#7a3640")},
      {"@danger", dangerText(light).name()},
      {"@window", light ? QStringLiteral("#ffffff") : QStringLiteral("#151d26")},
      {"@header", light ? QStringLiteral("#f4f7fb") : QStringLiteral("#1c2633")},
      {"@fieldLine", light ? QStringLiteral("#c2ceda") : QStringLiteral("#3a4958")},
      {"@field", light ? QStringLiteral("#f4f7fa") : QStringLiteral("#111820")},
      {"@line", light ? QStringLiteral("#d6dee8") : QStringLiteral("#2d3b4b")},
      {"@buttonHover", light ? QStringLiteral("#dce6f0") : QStringLiteral("#2d4358")},
      {"@button", light ? QStringLiteral("#e8eef5") : QStringLiteral("#243140")},
      {"@muted", light ? QStringLiteral("#526274") : QStringLiteral("#9aabbd")},
      {"@text", light ? QStringLiteral("#17212b") : QStringLiteral("#edf5fc")},
  };
  for (const auto &[name, color] : colors) style.replace(QLatin1String(name), color);
  return style;
}

QLabel *wrapped(const QString &text, const char *objectName, QWidget *parent) {
  auto *label = new QLabel(text, parent);
  label->setObjectName(QString::fromLatin1(objectName));
  label->setTextFormat(Qt::PlainText);
  label->setWordWrap(true);
  return label;
}

// A visible label above its control.
QVBoxLayout *field(const QString &text, QWidget *control, QWidget *parent) {
  auto *column = new QVBoxLayout;
  column->setSpacing(6);
  auto *label = new QLabel(text, parent);
  label->setObjectName(QStringLiteral("identity-label"));
  label->setTextFormat(Qt::PlainText);
  label->setBuddy(control);
  column->addWidget(label);
  column->addWidget(control);
  return column;
}

QString titleOf(IdentityDialog::Kind kind) {
  switch (kind) {
    case IdentityDialog::Kind::NewWorkspace: return I18n::text(QStringLiteral("workspaces.name_title"));
    case IdentityDialog::Kind::EditWorkspace: return I18n::text(QStringLiteral("workspaces.rename_title"));
    case IdentityDialog::Kind::NewContainer: return I18n::text(QStringLiteral("settings.containers.add"));
    case IdentityDialog::Kind::EditContainer: break;
  }
  return I18n::text(QStringLiteral("settings.containers.rename"));
}

QString explanationOf(IdentityDialog::Kind kind) {
  switch (kind) {
    case IdentityDialog::Kind::NewWorkspace: return I18n::text(QStringLiteral("workspaces.new_explanation"));
    case IdentityDialog::Kind::EditWorkspace: return I18n::text(QStringLiteral("workspaces.rename_explanation"));
    case IdentityDialog::Kind::NewContainer: return I18n::text(QStringLiteral("containers.new_explanation"));
    case IdentityDialog::Kind::EditContainer: break;
  }
  return I18n::text(QStringLiteral("containers.rename_explanation"));
}

bool isNew(IdentityDialog::Kind kind) {
  return kind == IdentityDialog::Kind::NewWorkspace || kind == IdentityDialog::Kind::NewContainer;
}

bool isWorkspace(IdentityDialog::Kind kind) {
  return kind == IdentityDialog::Kind::NewWorkspace || kind == IdentityDialog::Kind::EditWorkspace;
}

}  // namespace

QIcon colorDot(const QColor &color) {
  QPixmap dot(14, 14);
  dot.fill(Qt::transparent);
  QPainter painter(&dot);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(Qt::NoPen);
  painter.setBrush(color);
  painter.drawEllipse(QRectF(1, 1, 12, 12));
  painter.end();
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

void fillColorCombo(QComboBox *combo) {
  for (const QString &color : ContainerRegistry::colorNames())
    combo->addItem(colorDot(ContainerRegistry::colorCode(color)), colorLabel(color), color);
}

void fillContainerCombo(QComboBox *combo, const ContainerRegistry *containers, int stored) {
  const QSignalBlocker block(combo);
  const bool ready = containers && containers->loaded();
  QList<engine::ContainerInfo> choices{{0, I18n::text(QStringLiteral("containers.none")), QString(), QString()}};
  if (containers) choices += containers->containers();
  if (!ready && stored > 0 &&
      std::none_of(choices.cbegin(), choices.cend(), [&](const auto &choice) { return choice.id == stored; }))
    choices.append({stored, I18n::text(QStringLiteral("settings.workspaces.container_waiting")), QString(), QString()});
  // Rebuilt only for new contents: this also runs while the user chooses.
  bool same = combo->count() == choices.size();
  for (int i = 0; same && i < choices.size(); ++i)
    same = combo->itemData(i).toInt() == choices[i].id && combo->itemText(i) == choices[i].name &&
           combo->itemData(i, Qt::UserRole + 1).toString() == choices[i].color;
  if (!same) {
    combo->clear();
    for (const auto &choice : std::as_const(choices)) {
      combo->addItem(choice.color.isEmpty() ? QIcon() : colorDot(ContainerRegistry::colorCode(choice.color)),
                     choice.name, choice.id);
      combo->setItemData(combo->count() - 1, choice.color, Qt::UserRole + 1);
    }
  }
  combo->setCurrentIndex(qMax(0, combo->findData(stored)));
}

IdentityButton::IdentityButton(BrowserIcon icon, Kind kind, QWidget *parent)
    : QPushButton(parent), icon_(icon), kind_(kind) {
  setProperty("identityButton", true);
  if (kind == Kind::Primary) setProperty("primary", true);
  if (kind == Kind::Danger) setProperty("danger", QStringLiteral("strong"));
  setIconSize(QSize(18, 18));
  setCursor(Qt::PointingHandCursor);
  tint();
}

void IdentityButton::changeEvent(QEvent *event) {
  QPushButton::changeEvent(event);
  // Every theme change sets the page's style sheet again.
  if (event->type() == QEvent::StyleChange) tint();
}

void IdentityButton::tint() {
  if (tinting_) return;
  tinting_ = true;
  const bool light = layout::applicationUsesLightTheme();
  const QColor plain(light ? QStringLiteral("#243343") : QStringLiteral("#edf5fc"));
  const QColor color = kind_ == Kind::Primary  ? theme::resolveActiveTheme(light).accentFg
                       : kind_ == Kind::Danger ? dangerText(light)
                                               : plain;
  setIcon(BrowserIcons::tintedIcon(icon_, color, color, QColor(QStringLiteral("#7b8b9c"))));
  tinting_ = false;
}

IdentityWindow::IdentityWindow(BrowserIcon icon, const QString &title, const QString &explanation,
                               const QString &action, IdentityButton::Kind actionKind, QWidget *parent)
    : QDialog(parent) {
  const bool danger = actionKind == IdentityButton::Kind::Danger;
  setWindowTitle(title);
  setAccessibleName(title);
  setAccessibleDescription(explanation);
  setStyleSheet(windowStyle());
  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  auto *header = new QWidget(this);
  header->setObjectName(QStringLiteral("identity-header"));
  auto *headerLayout = new QHBoxLayout(header);
  headerLayout->setContentsMargins(20, 18, 20, 18);
  headerLayout->setSpacing(14);
  auto *mark = new QLabel(header);
  mark->setObjectName(QStringLiteral("identity-mark"));
  mark->setProperty("danger", danger);
  mark->setFixedSize(42, 42);
  mark->setAlignment(Qt::AlignCenter);
  const bool light = layout::applicationUsesLightTheme();
  const QColor ink = danger ? dangerText(light) : theme::resolveActiveTheme(light).accentSoftText;
  mark->setPixmap(BrowserIcons::tintedIcon(icon, ink, ink, ink).pixmap(24, 24));
  headerLayout->addWidget(mark, 0, Qt::AlignTop);
  auto *texts = new QVBoxLayout;
  texts->setSpacing(4);
  texts->addWidget(wrapped(title, "identity-title", header));
  if (!explanation.isEmpty()) texts->addWidget(wrapped(explanation, "identity-explanation", header));
  else texts->setAlignment(Qt::AlignVCenter);
  headerLayout->addLayout(texts, 1);
  root->addWidget(header);

  body_ = new QVBoxLayout;
  body_->setContentsMargins(20, 18, 20, 4);
  body_->setSpacing(14);
  root->addLayout(body_);
  root->addStretch(1);

  auto *buttons = new QHBoxLayout;
  buttons->setContentsMargins(20, 14, 20, 18);
  buttons->setSpacing(10);
  buttons->addStretch(1);
  cancel_ = new QPushButton(I18n::text(QStringLiteral("common.cancel")), this);
  cancel_->setObjectName(QStringLiteral("identity-cancel"));
  auto *act = new IdentityButton(danger ? BrowserIcon::Trash : BrowserIcon::Save, actionKind, this);
  if (!danger) act->setIcon(QIcon());
  act->setText(action);
  act->setObjectName(QStringLiteral("identity-accept"));
  action_ = act;
  buttons->addWidget(cancel_);
  buttons->addWidget(action_);
  root->addLayout(buttons);
  connect(cancel_, &QPushButton::clicked, this, &QDialog::reject);
  connect(action_, &QPushButton::clicked, this, &QDialog::accept);
}

void IdentityWindow::showEvent(QShowEvent *event) {
  // As wide as the texts need, then as high as they are at that width.
  const auto children = findChildren<QWidget *>();
  for (QWidget *child : children) child->ensurePolished();
  layout()->invalidate();
  const int width = qMax(kMinimumWidth, layout()->totalMinimumSize().width());
  const int height = layout()->hasHeightForWidth() ? layout()->totalHeightForWidth(width) : layout()->totalSizeHint().height();
  setMinimumSize(width, height);
  resize(width, height);
  QDialog::showEvent(event);
}

IdentityDialog::IdentityDialog(Kind kind, const Values &values, ContainerRegistry *containers, QWidget *parent)
    : IdentityWindow(isWorkspace(kind) ? BrowserIcon::Grid : BrowserIcon::Cookie, titleOf(kind), explanationOf(kind),
                     isNew(kind) ? I18n::text(QStringLiteral("workspaces.create"))
                                 : I18n::text(QStringLiteral("common.save")),
                     IdentityButton::Kind::Primary, parent),
      kind_(kind), initial_(values), containers_(containers) {
  setObjectName(isWorkspace(kind) ? QStringLiteral("workspaceNameDialog") : QStringLiteral("containers-name-dialog"));

  name_ = new QLineEdit(values.name, this);
  name_->setObjectName(QStringLiteral("identity-name"));
  name_->setAccessibleName(I18n::text(QStringLiteral("workspaces.name_label")));
  name_->setPlaceholderText(I18n::text(QStringLiteral("workspaces.name_example")));
  name_->setMaxLength(forWorkspace() ? WorkspaceRegistry::kMaxName : ContainerRegistry::kMaxName);
  body()->addLayout(field(I18n::text(QStringLiteral("workspaces.name_label")), name_, this));

  color_ = new QComboBox(this);
  color_->setObjectName(QStringLiteral("identity-color"));
  color_->setAccessibleName(I18n::text(QStringLiteral("settings.workspaces.color")));
  fillColorCombo(color_);
  color_->setCurrentIndex(qMax(0, color_->findData(values.color)));
  auto *colorField = field(I18n::text(QStringLiteral("settings.workspaces.color")), color_, this);
  if (!forWorkspace()) {
    body()->addLayout(colorField);
  } else {
    icon_ = new QLineEdit(values.icon, this);
    icon_->setObjectName(QStringLiteral("identity-icon"));
    icon_->setAccessibleName(I18n::text(QStringLiteral("workspaces.icon_label")));
    icon_->setAccessibleDescription(I18n::text(QStringLiteral("workspaces.icon_hint")));
    auto *row = new QHBoxLayout;
    row->setSpacing(14);
    row->addLayout(colorField, 1);
    row->addLayout(field(I18n::text(QStringLiteral("workspaces.icon_label")), icon_, this), 1);
    auto *block = new QVBoxLayout;
    block->setSpacing(6);
    block->addLayout(row);
    iconHint_ = wrapped(I18n::text(QStringLiteral("workspaces.icon_hint")), "identity-icon-hint", this);
    block->addWidget(iconHint_);
    body()->addLayout(block);

    container_ = new QComboBox(this);
    container_->setObjectName(QStringLiteral("identity-container"));
    container_->setAccessibleName(I18n::text(QStringLiteral("workspaces.default_container")));
    container_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    container_->setMinimumContentsLength(12);
    container_->setProperty(i18n::kSkipRetranslationProperty, true);
    const auto fill = [this] {
      fillContainerCombo(container_, containers_,
                         containerChosen_ ? container_->currentData().toInt() : initial_.container);
      container_->setEnabled(containers_ && containers_->loaded());
    };
    fill();
    if (containers) connect(containers, &ContainerRegistry::changed, this, fill);
    connect(container_, &QComboBox::currentIndexChanged, this, [this] { containerChosen_ = true; });
    body()->addLayout(field(I18n::text(QStringLiteral("workspaces.default_container")), container_, this));
    connect(icon_, &QLineEdit::textChanged, this, &IdentityDialog::validate);
    setTabOrder(icon_, container_);
  }
  connect(name_, &QLineEdit::textChanged, this, &IdentityDialog::validate);
  actionButton()->setDefault(true);
  cancelButton()->setAutoDefault(false);
  setTabOrder(container_ ? static_cast<QWidget *>(container_) : color_, cancelButton());
  setTabOrder(cancelButton(), actionButton());
  name_->selectAll();
  name_->setFocus();
  validate();
}

IdentityDialog::Values IdentityDialog::values() const {
  Values values = initial_;
  values.name = name_->text().trimmed();
  values.color = color_->currentData().toString();
  if (icon_) values.icon = icon_->text().trimmed();
  // Untouched, the stored container stays, also one that is not listed.
  if (containerChosen_) values.container = container_->currentData().toInt();
  return values;
}

void IdentityDialog::validate() {
  const Values now = values();
  bool valid = false;
  if (forWorkspace()) {
    WorkspaceInfo info{QUuid::createUuid(), QStringLiteral("x"), now.icon, now.color, 0};
    const bool iconValid = WorkspaceRegistry::valid(info);
    info.name = now.name;
    valid = WorkspaceRegistry::valid(info);
    icon_->setPlaceholderText(WorkspaceRegistry::displayIcon({{}, now.name, {}, {}, 0}));
    if (iconHint_->property("error").toBool() == iconValid) {
      iconHint_->setProperty("error", !iconValid);
      iconHint_->style()->unpolish(iconHint_);
      iconHint_->style()->polish(iconHint_);
    }
  } else {
    valid = ContainerRegistry::validName(now.name);
  }
  actionButton()->setEnabled(valid);
}

namespace {

class DeleteWindow final : public IdentityWindow {
 public:
  DeleteWindow(const QString &title, const QString &question, QWidget *parent)
      : IdentityWindow(BrowserIcon::Trash, title, QString(), I18n::text(QStringLiteral("common.delete")),
                       IdentityButton::Kind::Danger, parent) {
    setAccessibleDescription(question);
    body()->addWidget(wrapped(question, "identity-question", this));
    actionButton()->setAutoDefault(false);
    actionButton()->setObjectName(QStringLiteral("workspaceDeleteConfirmButton"));
    cancelButton()->setDefault(true);
    cancelButton()->setFocus();
  }
};

}  // namespace

bool confirmDelete(QWidget *parent, const QString &objectName, const QString &title, const QString &question) {
  DeleteWindow window(title, question, parent);
  window.setObjectName(objectName);
  return window.exec() == QDialog::Accepted;
}

std::optional<WorkspaceInfo> addWorkspaceInteractively(QWidget *parent, WorkspaceRegistry *registry,
                                                       ContainerRegistry *containers) {
  if (!registry) return std::nullopt;
  const QPointer<WorkspaceRegistry> guarded(registry);
  // The next color in the palette, as Firefox picks for a new container.
  const QStringList palette = WorkspaceRegistry::colorNames();
  IdentityDialog dialog(IdentityDialog::Kind::NewWorkspace,
                        {QString(), palette.value(registry->workspaces().size() % palette.size()), QString(), 0},
                        containers, parent);
  if (dialog.exec() != QDialog::Accepted || !guarded) return std::nullopt;
  const auto values = dialog.values();
  return guarded->add(values.name, values.icon, values.color, values.container);
}

void editWorkspaceInteractively(QWidget *parent, WorkspaceRegistry *registry, const QUuid &id,
                                ContainerRegistry *containers) {
  const auto before = registry ? registry->find(id) : std::nullopt;
  if (!before) return;
  const QPointer<WorkspaceRegistry> guarded(registry);
  IdentityDialog dialog(IdentityDialog::Kind::EditWorkspace,
                        {before->name, before->color, before->icon, before->defaultContainer}, containers, parent);
  if (dialog.exec() != QDialog::Accepted || !guarded) return;
  auto workspace = guarded->find(id);
  if (!workspace) return;
  // Only what was changed here; another window may have changed the rest.
  const auto values = dialog.values();
  if (values.name != before->name) workspace->name = values.name;
  if (values.color != before->color) workspace->color = values.color;
  if (values.icon != before->icon) workspace->icon = values.icon;
  if (values.container != before->defaultContainer) workspace->defaultContainer = values.container;
  guarded->update(*workspace);
}

void deleteWorkspaceInteractively(QWidget *parent, WorkspaceRegistry *registry, const QUuid &id, int tabCount,
                                  const QString &objectName) {
  const auto workspace = registry ? registry->find(id) : std::nullopt;
  if (!workspace || registry->workspaces().size() <= 1) return;
  const QPointer<WorkspaceRegistry> guarded(registry);
  QUuid fallback = registry->first().id;
  if (fallback == id) fallback = registry->next(id, 1);
  const auto target = registry->find(fallback);
  const QString question = I18n::text(QStringLiteral("workspaces.delete_confirm"))
                               .arg(workspace->name, target ? target->name : QString())
                               .arg(tabCount);
  if (confirmDelete(parent, objectName, I18n::text(QStringLiteral("settings.workspaces.delete")), question) && guarded)
    guarded->remove(id);
}

}  // namespace dalinira::settings_ui
