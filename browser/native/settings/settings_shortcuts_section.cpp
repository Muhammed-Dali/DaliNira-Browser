#include "settings_page.h"
#include "settings_ui_helpers.h"
#include "core/keyboard_shortcut_service.h"
#include "i18n/i18n.h"

#include <QColor>
#include <QEvent>
#include <QFrame>
#include <QHash>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include <memory>
#include <vector>

using namespace dalinira::settings_ui;
using dalinira::KeyboardShortcutService;
using dalinira::ShortcutStatus;

namespace {

void repolish(QWidget *widget) {
  widget->style()->unpolish(widget);
  widget->style()->polish(widget);
  widget->update();
}

Qt::KeyboardModifiers modifierOf(int key) {
  switch (key) {
    case Qt::Key_Shift: return Qt::ShiftModifier;
    case Qt::Key_Control: return Qt::ControlModifier;
    case Qt::Key_Alt: return Qt::AltModifier;
    case Qt::Key_Meta:
    case Qt::Key_Super_L:
    case Qt::Key_Super_R: return Qt::MetaModifier;
    default: return Qt::NoModifier;
  }
}

// The shortcut "input" of a row, as in Zen: a quiet pill showing the current
// keys. Enter, Space or a click starts recording; while recording it takes
// every key (also the browser's own shortcuts and Tab) and records exactly one
// combination: the modifiers held when the first regular key goes down.
// Auto-repeat never records, so holding Enter or a key cannot add a second,
// accidental combination. Esc cancels; Backspace/Delete clear the shortcut.
class ShortcutCaptureButton final : public QPushButton {
 public:
  explicit ShortcutCaptureButton(QWidget *parent) : QPushButton(parent) {
    setObjectName(QStringLiteral("settings-shortcut-edit"));
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(this, &QPushButton::clicked, this, [this] { beginCapture(); });
  }

  std::function<void()> started;
  std::function<void(const QKeySequence &)> captured;
  std::function<void()> cleared;

  void setIdleText(const QString &text) {
    idleText_ = text;
    if (!capturing_) setText(text);
  }

  void beginCapture() {
    if (capturing_) return;
    capturing_ = true;
    held_ = Qt::NoModifier;
    setProperty("capturing", true);
    setText(I18n::text(QStringLiteral("shortcuts.capturing")));
    repolish(this);
    setFocus(Qt::OtherFocusReason);
    if (started) started();
  }

  void cancelCapture() { endCapture(); }

  // A short green or red outline after a change, as Zen's input does.
  void flash(bool valid) {
    setProperty("flash", valid ? QStringLiteral("valid") : QStringLiteral("invalid"));
    repolish(this);
    QPointer<ShortcutCaptureButton> self(this);
    QTimer::singleShot(1200, this, [self] {
      if (!self) return;
      self->setProperty("flash", QString());
      repolish(self);
    });
  }

 protected:
  bool event(QEvent *event) override {
    if (capturing_) {
      if (event->type() == QEvent::ShortcutOverride) {
        event->accept();
        return true;
      }
      if (event->type() == QEvent::KeyPress) {
        captureKey(static_cast<QKeyEvent *>(event));
        return true;
      }
      if (event->type() == QEvent::KeyRelease) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (!key->isAutoRepeat()) {
          held_ &= ~modifierOf(key->key());
          showHeld();
        }
        return true;
      }
    }
    return QPushButton::event(event);
  }

  void keyPressEvent(QKeyEvent *event) override {
    if (!event->isAutoRepeat() && event->modifiers() == Qt::NoModifier
        && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
      beginCapture();
      event->accept();
      return;
    }
    QPushButton::keyPressEvent(event);
  }

  void focusOutEvent(QFocusEvent *event) override {
    cancelCapture();
    QPushButton::focusOutEvent(event);
  }

 private:
  bool endCapture() {
    if (!capturing_) return false;
    capturing_ = false;
    setProperty("capturing", false);
    setText(idleText_);
    repolish(this);
    return true;
  }

  void showHeld() {
    const QString modifiers = KeyboardShortcutService::modifierText(held_);
    setText(modifiers.isEmpty() ? I18n::text(QStringLiteral("shortcuts.capturing"))
                                : modifiers + QStringLiteral("+…"));
  }

  void captureKey(QKeyEvent *event) {
    event->accept();
    // The Enter/Space that started recording, or any held key, repeats; a
    // repeat is never a new combination.
    if (event->isAutoRepeat()) return;
    const int key = event->key();
    held_ = (event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier))
        | modifierOf(key);
    if (key == Qt::Key_Escape && !held_) {
      cancelCapture();
      return;
    }
    if ((key == Qt::Key_Backspace || key == Qt::Key_Delete) && !held_) {
      endCapture();
      if (cleared) cleared();
      return;
    }
    if (key == Qt::Key_AltGr || modifierOf(key) != Qt::NoModifier
        || KeyboardShortcutService::validate(QKeySequence(QKeyCombination(held_, static_cast<Qt::Key>(key))))
               == ShortcutStatus::ModifierOnly) {
      showHeld();  // keep waiting for the regular key
      return;
    }
    if (key == 0 || key == Qt::Key_unknown) return;
    Qt::KeyboardModifiers modifiers = held_;
    // A character typed with AltGr: report it as the Ctrl+Alt it stands for,
    // which validation refuses with its own message.
    if (event->modifiers() & Qt::GroupSwitchModifier) modifiers |= Qt::ControlModifier | Qt::AltModifier;
    endCapture();
    if (captured)
      captured(KeyboardShortcutService::canonical(QKeySequence(QKeyCombination(modifiers, static_cast<Qt::Key>(key)))));
  }

  QString idleText_;
  bool capturing_ = false;
  Qt::KeyboardModifiers held_ = Qt::NoModifier;
};

struct ShortcutRow {
  QString actionId;
  QLabel *title = nullptr;
  ShortcutCaptureButton *edit = nullptr;
  QPushButton *reset = nullptr;
  QLabel *message = nullptr;
};

// Paints a classic monochrome BrowserIcon directly so it stays sharp on HiDPI
// screens and automatically follows live Dark/Light theme switches.
class ShortcutIconWidget final : public QWidget {
 public:
  explicit ShortcutIconWidget(BrowserIcon icon, int sizePx, QWidget *parent)
      : QWidget(parent), icon_(BrowserIcons::icon(icon)) {
    setObjectName(QStringLiteral("settings-shortcut-icon"));
    setFixedSize(sizePx, sizePx);
    setAttribute(Qt::WA_TransparentForMouseEvents);
  }

  void setIcon(BrowserIcon icon) {
    icon_ = BrowserIcons::icon(icon);
    update();
  }

 protected:
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    icon_.paint(&painter, rect(), Qt::AlignCenter);
  }

 private:
  QIcon icon_;
};

BrowserIcon actionIcon(const QString &actionId) {
  if (actionId == QLatin1String("window.new")) return BrowserIcon::Window;
  if (actionId == QLatin1String("window.new_incognito")) return BrowserIcon::Incognito;
  if (actionId == QLatin1String("window.close")) return BrowserIcon::Exit;
  if (actionId == QLatin1String("window.fullscreen")) return BrowserIcon::Fullscreen;
  if (actionId == QLatin1String("tabs.new")) return BrowserIcon::NewTab;
  if (actionId == QLatin1String("tabs.close")) return BrowserIcon::Close;
  if (actionId == QLatin1String("tabs.reopen_closed")) return BrowserIcon::Reset;
  if (actionId == QLatin1String("tabs.next")) return BrowserIcon::ArrowRight;
  if (actionId == QLatin1String("tabs.previous")) return BrowserIcon::ArrowLeft;
  if (actionId.startsWith(QLatin1String("tabs.select_"))) return BrowserIcon::Keyboard;
  if (actionId == QLatin1String("tabs.duplicate")) return BrowserIcon::Cards;
  if (actionId == QLatin1String("tabs.search")) return BrowserIcon::Search;
  if (actionId == QLatin1String("tabs.sleep_others")) return BrowserIcon::Clock;
  if (actionId == QLatin1String("tile.new_tab")) return BrowserIcon::Grid;
  if (actionId == QLatin1String("tile.next_pane")) return BrowserIcon::ArrowRight;
  if (actionId == QLatin1String("tile.previous_pane")) return BrowserIcon::ArrowLeft;
  if (actionId == QLatin1String("workspaces.next")) return BrowserIcon::ArrowRight;
  if (actionId == QLatin1String("workspaces.previous")) return BrowserIcon::ArrowLeft;
  if (actionId == QLatin1String("navigation.back")) return BrowserIcon::ArrowLeft;
  if (actionId == QLatin1String("navigation.forward")) return BrowserIcon::ArrowRight;
  if (actionId == QLatin1String("navigation.reload")) return BrowserIcon::Reload;
  if (actionId == QLatin1String("navigation.stop")) return BrowserIcon::Stop;
  if (actionId == QLatin1String("navigation.home")) return BrowserIcon::Home;
  if (actionId == QLatin1String("navigation.focus_address")) return BrowserIcon::Search;
  if (actionId == QLatin1String("find.open")) return BrowserIcon::FindInPage;
  if (actionId == QLatin1String("find.next")) return BrowserIcon::ChevronDown;
  if (actionId == QLatin1String("find.previous")) return BrowserIcon::ChevronUp;
  if (actionId == QLatin1String("page.save")) return BrowserIcon::Save;
  if (actionId == QLatin1String("page.print")) return BrowserIcon::Print;
  if (actionId == QLatin1String("page.view_source")) return BrowserIcon::Javascript;
  if (actionId == QLatin1String("history.open")) return BrowserIcon::History;
  if (actionId == QLatin1String("bookmarks.add_current")) return BrowserIcon::BookmarkAdd;
  if (actionId == QLatin1String("bookmarks.manager")) return BrowserIcon::BookmarksLibrary;
  if (actionId == QLatin1String("bookmarks.toggle_bar")) return BrowserIcon::BookmarksToolbar;
  if (actionId == QLatin1String("bookmarks.focus_bar")) return BrowserIcon::BookmarksMenu;
  if (actionId == QLatin1String("downloads.open")) return BrowserIcon::Download;
  if (actionId == QLatin1String("zoom.in") || actionId == QLatin1String("zoom.out")) return BrowserIcon::Zoom;
  if (actionId == QLatin1String("zoom.reset")) return BrowserIcon::Reset;
  if (actionId == QLatin1String("tabs.group_new")) return BrowserIcon::Folder;
  if (actionId == QLatin1String("tabs.group_add_tab")) return BrowserIcon::FolderOpen;
  if (actionId == QLatin1String("tabs.group_close")) return BrowserIcon::Close;
  if (actionId == QLatin1String("sidepanel.toggle")) return BrowserIcon::Pin;
  if (actionId == QLatin1String("settings.open")) return BrowserIcon::Settings;
  if (actionId == QLatin1String("dalinira.passwords")) return BrowserIcon::Password;
  if (actionId == QLatin1String("dalinira.media_player")) return BrowserIcon::Play;
  if (actionId == QLatin1String("dalinira.audio_effects")) return BrowserIcon::Audio;
  return BrowserIcon::Keyboard;
}

bool isTabNumberAction(const QString &actionId) {
  return actionId.startsWith(QLatin1String("tabs.select_"));
}

struct VisualShortcutGroup {
  QString labelKey;
  BrowserIcon icon;
  QVector<dalinira::ShortcutActionDefinition> mainItems;
  QVector<dalinira::ShortcutActionDefinition> collapsedItems;
};

QVector<VisualShortcutGroup> buildVisualGroups() {
  QVector<VisualShortcutGroup> groups;
  const auto &reg = KeyboardShortcutService::registry();
  const auto collect = [&](auto predicate) {
    QVector<dalinira::ShortcutActionDefinition> out;
    for (const auto &def : reg)
      if (predicate(def)) out.append(def);
    return out;
  };
  // Split the dense Windows & Tabs category visually into main window/tab
  // shortcuts (+ collapsible 1-9 tab numbers), Split View (Tiling), and
  // Workspaces, while keeping the service's underlying 7 categories intact.
  groups.append({QStringLiteral("shortcuts.category.windows_tabs"), BrowserIcon::Window,
                 collect([](const auto &d) {
                   return d.category == QLatin1String("windows_tabs") &&
                          !isTabNumberAction(d.id) &&
                          !d.id.startsWith(QLatin1String("tile.")) &&
                          !d.id.startsWith(QLatin1String("workspaces."));
                 }),
                 collect([](const auto &d) {
                   return d.category == QLatin1String("windows_tabs") && isTabNumberAction(d.id);
                 })});
  groups.append({QStringLiteral("shortcuts.group.tiling"), BrowserIcon::Grid,
                 collect([](const auto &d) { return d.id.startsWith(QLatin1String("tile.")); }), {}});
  groups.append({QStringLiteral("shortcuts.group.workspaces"), BrowserIcon::Folder,
                 collect([](const auto &d) { return d.id.startsWith(QLatin1String("workspaces.")); }), {}});
  const std::pair<const char *, BrowserIcon> rest[] = {
      {"navigation", BrowserIcon::Website},
      {"search_find", BrowserIcon::Search},
      {"page_operations", BrowserIcon::Content},
      {"history_bookmarks", BrowserIcon::Bookmark},
      {"media_display", BrowserIcon::Zoom},
      {"dalinira", BrowserIcon::Tune},
  };
  for (const auto &[cat, icon] : rest) {
    const QString catId = QString::fromLatin1(cat);
    groups.append({QStringLiteral("shortcuts.category.") + catId, icon,
                   collect([&](const auto &d) { return d.category == catId; }), {}});
  }
  return groups;
}

// The reset icon in the page's theme (BrowserIcons are drawn for the dark chrome).
QIcon resetIcon(const QWidget *widget) {
  Q_UNUSED(widget);
  return BrowserIcons::icon(BrowserIcon::Reset);  // follows the theme when drawn
}

QString categoryLabel(const QString &category) {
  static const QHash<QString, QString> keys{
      {QStringLiteral("windows_tabs"), QStringLiteral("shortcuts.category.windows_tabs")},
      {QStringLiteral("navigation"), QStringLiteral("shortcuts.category.navigation")},
      {QStringLiteral("search_find"), QStringLiteral("shortcuts.category.search_find")},
      {QStringLiteral("page_operations"), QStringLiteral("shortcuts.category.page_operations")},
      {QStringLiteral("history_bookmarks"), QStringLiteral("shortcuts.category.history_bookmarks")},
      {QStringLiteral("media_display"), QStringLiteral("shortcuts.category.media_display")},
      {QStringLiteral("dalinira"), QStringLiteral("shortcuts.category.dalinira")},
  };
  Q_ASSERT_X(keys.contains(category), "categoryLabel", "every shortcut category needs a catalog key");
  return I18n::text(keys.value(category));
}

QString actionLabel(const QString &actionId) {
  const auto *definition = KeyboardShortcutService::definition(actionId);
  return definition ? I18n::text(definition->labelKey) : actionId;
}

QString errorText(ShortcutStatus status, const QKeySequence &sequence) {
  switch (status) {
    case ShortcutStatus::ModifierOnly: return I18n::text(QStringLiteral("shortcuts.error_modifier_only"));
    case ShortcutStatus::MissingModifier: return I18n::text(QStringLiteral("shortcuts.error_missing_modifier"));
    case ShortcutStatus::MetaModifier: return I18n::text(QStringLiteral("shortcuts.error_meta"));
    case ShortcutStatus::AltGraph: return I18n::text(QStringLiteral("shortcuts.error_altgr"));
    case ShortcutStatus::Reserved:
      return I18n::text(QStringLiteral("shortcuts.error_reserved")).arg(KeyboardShortcutService::displayText(sequence));
    default: return I18n::text(QStringLiteral("shortcuts.error_invalid"));
  }
}

void showMessage(const ShortcutRow &row, const QString &text, bool error) {
  row.message->setText(text);
  row.message->setAccessibleName(text);
  row.message->setProperty("error", error);
  repolish(row.message);
  row.message->setVisible(!text.isEmpty());
}

// DaliNira's standard confirmation: the safe choice (Cancel) is the default
// and the Escape button; nothing changes unless the user picks `acceptKey`.
bool confirm(QWidget *parent, const QString &objectName, const QString &title, const QString &text,
             const QString &acceptKey) {
  QMessageBox box(QMessageBox::Question, title, text, QMessageBox::NoButton, parent);
  box.setObjectName(objectName);
  QPushButton *accept = box.addButton(I18n::text(acceptKey), QMessageBox::AcceptRole);
  accept->setObjectName(objectName + QStringLiteral("-accept"));
  QPushButton *cancel = box.addButton(I18n::text(QStringLiteral("common.cancel")), QMessageBox::RejectRole);
  cancel->setObjectName(objectName + QStringLiteral("-cancel"));
  box.setDefaultButton(cancel);
  box.setEscapeButton(cancel);
  box.exec();
  return box.clickedButton() == accept;
}

QString conflictText(const QString &ownerId) {
  const auto *owner = KeyboardShortcutService::definition(ownerId);
  return I18n::text(QStringLiteral("shortcuts.conflict_inline"))
      .arg(owner ? categoryLabel(owner->category) : QString(), actionLabel(ownerId));
}

}  // namespace

// Laid out like Zen's keyboard-shortcuts preferences: the page heading and
// description, one "reset all" button, then flat groups (a header over a thin
// divider) of rows "action label | shortcut pill", with no cards. A reset
// button appears beside a pill only while that shortcut differs from its
// default; problems are reported in red under the pill.
QWidget *SettingsPage::createShortcutsSection() {
  Section section = makeSection(I18n::text(QStringLiteral("settings.category.shortcuts")),
                                I18n::text(QStringLiteral("settings.description.shortcuts")));
  // Zen's preferences use one readable column: here it takes the available
  // width up to 760 px (the shared section layout would otherwise give rows
  // without a width preference only half of it).
  if (QWidget *column = section.layout->parentWidget()) {
    column->setMaximumWidth(760);
    if (auto *outer = qobject_cast<QBoxLayout *>(section.page->layout())) outer->setStretchFactor(column, 100);
  }
  section.layout->setSpacing(0);
  KeyboardShortcutService &service = KeyboardShortcutService::instance();
  auto rows = std::make_shared<std::vector<ShortcutRow>>();
  auto groupTitles = std::make_shared<std::vector<std::pair<QLabel *, QString>>>();
  auto disclosureLabels = std::make_shared<std::vector<std::pair<QLabel *, QString>>>();

  auto *intro = new QLabel(I18n::text(QStringLiteral("shortcuts.instructions")), section.page);
  intro->setObjectName(QStringLiteral("settings-shortcuts-intro"));
  intro->setWordWrap(true);
  section.layout->addSpacing(6);
  section.layout->addWidget(intro);
  section.layout->addSpacing(12);

  auto *resetAll = new QPushButton(I18n::text(QStringLiteral("shortcuts.reset_all_button")), section.page);
  resetAll->setObjectName(QStringLiteral("settings-shortcuts-reset-all"));
  resetAll->setIcon(resetIcon(this));
  resetAll->setAccessibleName(I18n::text(QStringLiteral("shortcuts.reset_all")));
  resetAll->setToolTip(I18n::text(QStringLiteral("shortcuts.reset_all_desc")));
  auto *resetAllRow = new QHBoxLayout;
  resetAllRow->setContentsMargins(0, 0, 0, 0);
  resetAll->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  resetAllRow->addWidget(resetAll);
  auto *status = new QLabel(section.page);
  status->setObjectName(QStringLiteral("settings-shortcuts-status"));
  status->setWordWrap(true);
  status->hide();
  resetAllRow->addWidget(status, 1);
  resetAllRow->addStretch(1);
  section.layout->addLayout(resetAllRow);

  // Assigning: a key owned by another action needs the user's explicit
  // confirmation before that action loses it.
  const auto assign = [this](const ShortcutRow &row, const QKeySequence &sequence) {
    KeyboardShortcutService &service = KeyboardShortcutService::instance();
    dalinira::ShortcutChangeResult result = service.setShortcut(row.actionId, sequence);
    if (result.status == ShortcutStatus::Conflict) {
      const QString keyText = KeyboardShortcutService::displayText(result.conflictSequence);
      const QString owner = actionLabel(result.conflictActionId);
      if (!confirm(this, QStringLiteral("settings-shortcut-conflict"), I18n::text(QStringLiteral("shortcuts.conflict_title")),
                   I18n::text(QStringLiteral("shortcuts.conflict_text")).arg(keyText, owner, actionLabel(row.actionId)),
                   QStringLiteral("shortcuts.conflict_reassign"))) {
        showMessage(row, conflictText(result.conflictActionId), true);
        row.edit->flash(false);
        return;
      }
      result = service.setShortcut(row.actionId, sequence, KeyboardShortcutService::ConflictPolicy::Reassign);
      if (result.ok()) {
        showMessage(row, I18n::text(QStringLiteral("shortcuts.status_reassigned"))
                             .arg(actionLabel(row.actionId), keyText, owner), false);
        row.edit->flash(true);
        return;
      }
    }
    if (!result.ok()) {
      showMessage(row, errorText(result.status, result.conflictSequence.isEmpty() ? sequence : result.conflictSequence),
                  true);
      row.edit->flash(false);
      return;
    }
    showMessage(row, QString(), false);
    row.edit->flash(true);
  };

  const auto resetOne = [this](const ShortcutRow &row) {
    KeyboardShortcutService &service = KeyboardShortcutService::instance();
    dalinira::ShortcutChangeResult result = service.resetShortcut(row.actionId);
    if (result.status == ShortcutStatus::Conflict) {
      if (!confirm(this, QStringLiteral("settings-shortcut-reset-conflict"),
                   I18n::text(QStringLiteral("shortcuts.conflict_title")),
                   I18n::text(QStringLiteral("shortcuts.reset_conflict_text"))
                       .arg(KeyboardShortcutService::displayText(result.conflictSequence),
                            actionLabel(result.conflictActionId), actionLabel(row.actionId)),
                   QStringLiteral("shortcuts.reset_conflict_restore"))) {
        showMessage(row, conflictText(result.conflictActionId), true);
        return;
      }
      result = service.resetShortcut(row.actionId, KeyboardShortcutService::ConflictPolicy::Reassign);
    }
    if (!result.ok()) return;
    showMessage(row, QString(), false);
    row.edit->flash(true);
  };

  const auto addShortcutRow = [&](QWidget *parent, QVBoxLayout *targetLayout,
                                  const dalinira::ShortcutActionDefinition &definition) {
    auto *row = new QWidget(parent);
    row->setObjectName(QStringLiteral("settings-shortcut-row"));
    row->setProperty("shortcutAction", definition.id);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 3, 0, 3);
    layout->setSpacing(12);

    ShortcutRow entry;
    entry.actionId = definition.id;

    // Leading classic 16x16 icon + label column (~60% width).
    auto *labelWrap = new QWidget(row);
    labelWrap->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto *labelLayout = new QHBoxLayout(labelWrap);
    labelLayout->setContentsMargins(0, 0, 0, 0);
    labelLayout->setSpacing(10);
    auto *iconWidget = new ShortcutIconWidget(actionIcon(definition.id), 16, labelWrap);
    labelLayout->addWidget(iconWidget, 0, Qt::AlignVCenter);
    entry.title = new QLabel(I18n::text(definition.labelKey), labelWrap);
    entry.title->setObjectName(QStringLiteral("settings-shortcut-label"));
    entry.title->setWordWrap(true);
    entry.title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    entry.title->setMinimumHeight(30);
    labelLayout->addWidget(entry.title, 1, Qt::AlignVCenter);
    layout->addWidget(labelWrap, 3, Qt::AlignTop);

    // The pill column: ~40% of the row, as in Zen; the reset button sits
    // just before the pill and keeps its space while hidden.
    auto *pillColumn = new QWidget(row);
    pillColumn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    pillColumn->setMinimumWidth(220);
    auto *pillLayout = new QVBoxLayout(pillColumn);
    pillLayout->setContentsMargins(0, 0, 0, 0);
    pillLayout->setSpacing(4);
    auto *pillLine = new QHBoxLayout;
    pillLine->setContentsMargins(0, 0, 0, 0);
    pillLine->setSpacing(6);
    entry.reset = new QPushButton(pillColumn);
    entry.reset->setObjectName(QStringLiteral("settings-shortcut-reset"));
    entry.reset->setProperty("shortcutAction", definition.id);
    entry.reset->setIcon(resetIcon(this));
    entry.reset->setIconSize(QSize(14, 14));
    entry.reset->setCursor(Qt::PointingHandCursor);
    QSizePolicy keepSpace = entry.reset->sizePolicy();
    keepSpace.setRetainSizeWhenHidden(true);
    entry.reset->setSizePolicy(keepSpace);
    pillLine->addWidget(entry.reset, 0, Qt::AlignVCenter);
    entry.edit = new ShortcutCaptureButton(pillColumn);
    entry.edit->setProperty("shortcutAction", definition.id);
    entry.title->setBuddy(entry.edit);
    pillLine->addWidget(entry.edit, 1);
    pillLayout->addLayout(pillLine);
    entry.message = new QLabel(pillColumn);
    entry.message->setObjectName(QStringLiteral("settings-shortcut-message"));
    entry.message->setWordWrap(true);
    entry.message->hide();
    pillLayout->addWidget(entry.message);
    layout->addWidget(pillColumn, 2, Qt::AlignTop);

    entry.edit->started = [entry] { showMessage(entry, QString(), false); };
    entry.edit->captured = [assign, entry](const QKeySequence &sequence) {
      assign(entry, sequence);
      entry.edit->setFocus(Qt::OtherFocusReason);
    };
    entry.edit->cleared = [entry] {
      KeyboardShortcutService::instance().clearShortcut(entry.actionId);
      showMessage(entry, QString(), false);
    };
    connect(entry.reset, &QPushButton::clicked, this, [resetOne, entry] {
      resetOne(entry);
      entry.edit->setFocus(Qt::OtherFocusReason);
    });
    rows->push_back(entry);
    targetLayout->addWidget(row);
  };

  bool firstGroup = true;
  for (const VisualShortcutGroup &group : buildVisualGroups()) {
    if (group.mainItems.isEmpty() && group.collapsedItems.isEmpty()) continue;
    auto *headerRow = new QHBoxLayout;
    headerRow->setContentsMargins(0, 0, 0, 0);
    headerRow->setSpacing(8);
    headerRow->addWidget(new ShortcutIconWidget(group.icon, 16, section.page), 0, Qt::AlignVCenter);
    auto *header = new QLabel(I18n::text(group.labelKey), section.page);
    header->setObjectName(QStringLiteral("settings-shortcut-group"));
    header->setAccessibleName(I18n::text(group.labelKey));
    groupTitles->emplace_back(header, group.labelKey);
    headerRow->addWidget(header, 1, Qt::AlignVCenter);
    section.layout->addSpacing(firstGroup ? 22 : 26);
    firstGroup = false;
    section.layout->addLayout(headerRow);
    section.layout->addSpacing(8);
    auto *divider = new QFrame(section.page);
    divider->setObjectName(QStringLiteral("settings-shortcut-divider"));
    divider->setFrameShape(QFrame::NoFrame);
    divider->setFixedHeight(1);
    section.layout->addWidget(divider);
    section.layout->addSpacing(10);

    for (const auto &definition : group.mainItems)
      addShortcutRow(section.page, section.layout, definition);

    if (!group.collapsedItems.isEmpty()) {
      section.layout->addSpacing(6);
      auto *toggle = new QPushButton(section.page);
      toggle->setObjectName(QStringLiteral("settings-shortcut-disclosure"));
      toggle->setCheckable(true);
      toggle->setChecked(false);
      toggle->setCursor(Qt::PointingHandCursor);
      auto *toggleLayout = new QHBoxLayout(toggle);
      toggleLayout->setContentsMargins(8, 4, 10, 4);
      toggleLayout->setSpacing(8);
      auto *chevron = new ShortcutIconWidget(BrowserIcon::ChevronRight, 14, toggle);
      auto *numIcon = new ShortcutIconWidget(BrowserIcon::Keyboard, 15, toggle);
      auto *toggleLabel = new QLabel(I18n::text(QStringLiteral("shortcuts.group.tab_numbers")), toggle);
      toggleLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
      disclosureLabels->emplace_back(toggleLabel, QStringLiteral("shortcuts.group.tab_numbers"));
      auto *hint = new QLabel(QStringLiteral("Ctrl+1…9"), toggle);
      hint->setObjectName(QStringLiteral("settings-shortcut-disclosure-hint"));
      hint->setAttribute(Qt::WA_TransparentForMouseEvents);
      toggleLayout->addWidget(chevron, 0, Qt::AlignVCenter);
      toggleLayout->addWidget(numIcon, 0, Qt::AlignVCenter);
      toggleLayout->addWidget(toggleLabel, 1, Qt::AlignVCenter);
      toggleLayout->addWidget(hint, 0, Qt::AlignVCenter);
      section.layout->addWidget(toggle);

      auto *panel = new QWidget(section.page);
      panel->setObjectName(QStringLiteral("settings-shortcut-tab-numbers-panel"));
      auto *panelLayout = new QVBoxLayout(panel);
      panelLayout->setContentsMargins(16, 6, 0, 2);
      panelLayout->setSpacing(0);
      for (const auto &definition : group.collapsedItems)
        addShortcutRow(panel, panelLayout, definition);
      panel->hide();
      section.layout->addWidget(panel);
      // Settings search opens the section when what it finds is inside.
      toggle->setProperty("settingsDisclosurePanel", QVariant::fromValue<QObject *>(panel));

      connect(toggle, &QPushButton::toggled, panel, [panel, chevron](bool open) {
        panel->setVisible(open);
        chevron->setIcon(open ? BrowserIcon::ChevronDown : BrowserIcon::ChevronRight);
      });
    }
  }

  // Everything shown comes from the service, so a change made anywhere (this
  // page, another window's Settings, a reset) shows up at once. Labels are set
  // by key: several share their text with other catalog entries, so a live
  // language switch must not guess their key from the text.
  const auto refresh = [rows, groupTitles, disclosureLabels, resetAll] {
    const KeyboardShortcutService &service = KeyboardShortcutService::instance();
    for (const auto &[header, labelKey] : *groupTitles) {
      header->setText(I18n::text(labelKey));
      header->setAccessibleName(I18n::text(labelKey));
    }
    for (const auto &[label, key] : *disclosureLabels) label->setText(I18n::text(key));
    for (const ShortcutRow &row : *rows) {
      const QList<QKeySequence> keys = service.shortcuts(row.actionId);
      const bool customized = service.isCustomized(row.actionId);
      const QString keyText = keys.isEmpty() ? I18n::text(QStringLiteral("shortcuts.not_set"))
                                             : KeyboardShortcutService::displayText(keys);
      const QString label = actionLabel(row.actionId);
      row.title->setText(label);
      row.edit->setIdleText(keyText);
      row.edit->setProperty("customized", customized);
      row.edit->setProperty("unset", keys.isEmpty());
      repolish(row.edit);
      row.edit->setAccessibleName(I18n::text(QStringLiteral("shortcuts.edit_accessible")).arg(label, keyText));
      const QString hint = I18n::text(QStringLiteral("shortcuts.edit_description"));
      row.edit->setAccessibleDescription(
          customized ? QStringLiteral("%1. %2").arg(I18n::text(QStringLiteral("shortcuts.custom_badge")), hint) : hint);
      row.edit->setToolTip(hint);
      const QList<QKeySequence> defaults = service.defaultShortcuts(row.actionId);
      row.reset->setVisible(customized);
      row.reset->setIcon(resetIcon(row.reset));
      row.reset->setAccessibleName(I18n::text(QStringLiteral("shortcuts.reset_accessible")).arg(label));
      row.reset->setToolTip(I18n::text(QStringLiteral("shortcuts.reset_tooltip"))
                                .arg(defaults.isEmpty() ? I18n::text(QStringLiteral("shortcuts.not_set"))
                                                        : KeyboardShortcutService::displayText(defaults)));
    }
    resetAll->setEnabled(service.customizedCount() > 0);
    resetAll->setIcon(resetIcon(resetAll));
  };
  refresh();
  connect(&service, &KeyboardShortcutService::shortcutsChanged, this, [refresh] { refresh(); });
  languageRefreshers_.push_back([refresh, rows, status] {
    refresh();
    status->hide();
    for (const ShortcutRow &row : *rows) row.message->hide();
  });

  connect(resetAll, &QPushButton::clicked, this, [this, status, rows] {
    if (!confirm(this, QStringLiteral("settings-shortcuts-reset-all-confirm"),
                 I18n::text(QStringLiteral("shortcuts.reset_all_confirm_title")),
                 I18n::text(QStringLiteral("shortcuts.reset_all_confirm")),
                 QStringLiteral("shortcuts.reset_all_button"))) {
      return;
    }
    KeyboardShortcutService::instance().resetAll();
    for (const ShortcutRow &row : *rows) row.message->hide();
    status->setText(I18n::text(QStringLiteral("shortcuts.reset_all_done")));
    status->setAccessibleName(status->text());
    status->show();
  });

  section.layout->addStretch(1);
  return section.page;
}
