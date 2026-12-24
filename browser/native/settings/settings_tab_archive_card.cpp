// Settings > Performance: the tab archive's switch, its time and the sites it
// never touches.
#include "settings_page.h"
#include "settings_ui_helpers.h"
#include "core/glow_toggle_switch.h"

#include <QComboBox>
#include <QGridLayout>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>

#include <algorithm>
#include <memory>

#include "desktop_tabs/tab_archiver.h"
#include "i18n/i18n.h"

using namespace dalinira::settings_ui;

namespace {

using dalinira::i18n::I18n;

// Sites where people write, added with one click. The names are brands.
struct Suggestion {
  QString name;
  QStringList sites;
};

const QList<Suggestion> &suggestions() {
  static const QList<Suggestion> list{
      {QStringLiteral("Gmail"), {QStringLiteral("mail.google.com")}},
      {QStringLiteral("Outlook"),
       {QStringLiteral("outlook.live.com"), QStringLiteral("outlook.office.com"), QStringLiteral("outlook.office365.com"),
        QStringLiteral("outlook.cloud.microsoft")}},
      {QStringLiteral("Google Docs"), {QStringLiteral("docs.google.com")}},
      {QStringLiteral("Office"),
       {QStringLiteral("office.com"), QStringLiteral("cloud.microsoft"), QStringLiteral("sharepoint.com"),
        QStringLiteral("onedrive.live.com")}},
      {QStringLiteral("Notion"), {QStringLiteral("notion.so"), QStringLiteral("notion.com")}},
      {QStringLiteral("Discord"), {QStringLiteral("discord.com")}},
      {QStringLiteral("Reddit"), {QStringLiteral("reddit.com")}},
  };
  return list;
}

// The addresses meant by a name that matches no page: one of the suggestions
// ("gmail"), or an address that only leads to another one ("gmail.com").
// Empty when nothing is known about `text`.
QStringList meantSites(const QString &text) {
  static const QHash<QString, QString> other{
      {QStringLiteral("gmail.com"), QStringLiteral("Gmail")},
      {QStringLiteral("googlemail"), QStringLiteral("Gmail")},
      {QStringLiteral("googlemail.com"), QStringLiteral("Gmail")},
      {QStringLiteral("outlook.com"), QStringLiteral("Outlook")},
      {QStringLiteral("hotmail"), QStringLiteral("Outlook")},
      {QStringLiteral("hotmail.com"), QStringLiteral("Outlook")},
      {QStringLiteral("docs"), QStringLiteral("Google Docs")},
      {QStringLiteral("googledocs"), QStringLiteral("Google Docs")},
  };
  const QString typed = text.simplified();
  const QString site = dalinira::normalizeKeepSite(typed);
  // http://docs is a name on the local network, typed on purpose.
  if (typed.contains(QLatin1String("://")) && !site.contains(QLatin1Char('.'))) return {};
  const QString name = other.value(site, other.value(typed.toLower(), site.isEmpty() ? typed : site));
  for (const Suggestion &suggestion : suggestions())
    if (suggestion.name.compare(name, Qt::CaseInsensitive) == 0) return suggestion.sites;
  return {};
}

}  // namespace

QWidget *SettingsPage::createTabArchiveCard(QWidget *parent) {
  const QPointer<dalinira::TabArchiver> archiver = hooks_.tabArchiver ? hooks_.tabArchiver() : nullptr;
  if (!archiver) return nullptr;
  auto *card = makeCard(parent, I18n::text(QStringLiteral("settings.tab_archive.card")));

  auto *toggle = new GlowToggleSwitch(card);
  toggle->setObjectName(QStringLiteral("settings-tab-archive-toggle"));
  toggle->setAccessibleName(I18n::text(QStringLiteral("settings.tab_archive.enable")));
  addRow(card, settingRow(card, I18n::text(QStringLiteral("settings.tab_archive.enable")),
                          I18n::text(QStringLiteral("settings.tab_archive.enable_desc")), toggle, BrowserIcon::Clock, true));

  auto *days = new QComboBox(card);
  days->setObjectName(QStringLiteral("settings-tab-archive-days"));
  days->setAccessibleName(I18n::text(QStringLiteral("settings.tab_archive.after")));
  for (const int count : dalinira::TabArchiver::dayChoices()) days->addItem(QString(), count);
  const auto labelDays = [days] {
    for (int i = 0; i < days->count(); ++i) {
      const int count = days->itemData(i).toInt();
      days->setItemText(i, count == 1 ? I18n::text(QStringLiteral("settings.tab_archive.one_day"))
                                      : I18n::text(QStringLiteral("settings.tab_archive.days")).arg(count));
    }
  };
  labelDays();
  languageRefreshers_.push_back(labelDays);
  addRow(card, settingRow(card, I18n::text(QStringLiteral("settings.tab_archive.after")),
                          I18n::text(QStringLiteral("settings.tab_archive.after_desc")), days, BrowserIcon::History, true));

  auto *body = new QWidget(card);
  auto *layout = new QVBoxLayout(body);
  layout->setContentsMargins(18, 14, 18, 14);
  layout->setSpacing(12);
  auto *title = new QLabel(I18n::text(QStringLiteral("settings.tab_archive.keep_title")), body);
  title->setObjectName(QStringLiteral("settings-row-title"));
  layout->addWidget(title);
  auto *description = new QLabel(I18n::text(QStringLiteral("settings.tab_archive.keep_desc")), body);
  description->setObjectName(QStringLiteral("settings-row-description"));
  description->setWordWrap(true);
  layout->addWidget(description);

  // Two rows, so the card also fits a narrow window.
  auto *suggested = new QWidget(body);
  auto *grid = new QGridLayout(suggested);
  grid->setContentsMargins(0, 0, 0, 0);
  grid->setSpacing(8);
  QList<QPushButton *> buttons;
  for (const Suggestion &suggestion : suggestions()) {
    auto *button = new QPushButton(suggestion.name, suggested);
    button->setObjectName(QStringLiteral("settings-tab-archive-suggestion"));
    button->setIcon(BrowserIcons::icon(BrowserIcon::NewTab));
    button->setToolTip(suggestion.sites.join(QLatin1Char('\n')));
    const auto position = static_cast<int>(buttons.size());
    grid->addWidget(button, position / 4, position % 4);
    connect(button, &QPushButton::clicked, card, [archiver, sites = suggestion.sites] {
      if (!archiver) return;
      QStringList kept = archiver->keepSites();
      for (const QString &site : sites)
        if (!kept.contains(site)) kept.append(site);
      archiver->setKeepSites(kept);
    });
    buttons.append(button);
  }
  layout->addWidget(suggested);

  auto *inputRow = new QWidget(body);
  auto *inputLayout = new QHBoxLayout(inputRow);
  inputLayout->setContentsMargins(0, 0, 0, 0);
  inputLayout->setSpacing(10);
  auto *input = new QLineEdit(inputRow);
  input->setObjectName(QStringLiteral("settings-tab-archive-input"));
  input->setPlaceholderText(I18n::text(QStringLiteral("settings.tab_archive.input_placeholder")));
  input->setAccessibleName(I18n::text(QStringLiteral("settings.tab_archive.keep_title")));
  input->setClearButtonEnabled(true);
  auto *add = new QPushButton(I18n::text(QStringLiteral("common.add")), inputRow);
  add->setObjectName(QStringLiteral("settings-tab-archive-add"));
  inputLayout->addWidget(input, 1);
  inputLayout->addWidget(add);
  layout->addWidget(inputRow);

  auto *status = new QLabel(body);
  status->setObjectName(QStringLiteral("settings-tab-archive-status"));
  status->setStyleSheet(QStringLiteral("color: #f28b82; font-size: 12px;"));
  status->setWordWrap(true);
  status->hide();
  layout->addWidget(status);
  auto *addMeant = new QPushButton(I18n::text(QStringLiteral("settings.tab_archive.add_correct")), body);
  addMeant->setObjectName(QStringLiteral("settings-tab-archive-add-correct"));
  addMeant->hide();
  layout->addWidget(addMeant, 0, Qt::AlignLeft);

  auto *list = new QListWidget(body);
  list->setObjectName(QStringLiteral("settings-tab-archive-list"));
  list->setAccessibleName(I18n::text(QStringLiteral("settings.tab_archive.keep_title")));
  // Rows only hold a label and a button: no selection, and none of the style's
  // light row highlights, which hide light text.
  list->setSelectionMode(QAbstractItemView::NoSelection);
  list->setStyleSheet(QStringLiteral(
      "QListWidget { outline: 0; } QListWidget::item, QListWidget::item:hover, QListWidget::item:selected, QListWidget::item:focus"
      " { background: transparent; border: none; }"));
  list->setMinimumHeight(110);
  list->setMaximumHeight(240);
  layout->addWidget(list);
  addRow(card, body);

  // Every open settings page and window shows the same stored values.
  const auto refresh = [archiver, toggle, days, list, buttons] {
    if (!archiver) return;
    const QSignalBlocker blockToggle(toggle), blockDays(days);
    toggle->setChecked(archiver->enabled());
    days->setCurrentIndex(days->findData(archiver->days()));
    const QStringList kept = archiver->keepSites();
    for (qsizetype i = 0; i < buttons.size(); ++i) {
      const QStringList &sites = suggestions().at(i).sites;
      buttons.at(i)->setEnabled(std::any_of(sites.cbegin(), sites.cend(),
                                            [&kept](const QString &site) { return !kept.contains(site); }));
    }
    list->clear();
    for (const QString &site : kept) {
      auto *item = new QListWidgetItem(list);
      auto *row = new QWidget;
      auto *rowLayout = new QHBoxLayout(row);
      rowLayout->setContentsMargins(8, 4, 8, 4);
      auto *name = new QLabel(site, row);
      name->setObjectName(QStringLiteral("settings-row-title"));
      name->setTextFormat(Qt::PlainText);
      auto *remove = new QPushButton(I18n::text(QStringLiteral("common.remove")), row);
      remove->setObjectName(QStringLiteral("settings-tab-archive-remove"));
      remove->setProperty("danger", true);
      remove->setAccessibleName(I18n::text(QStringLiteral("settings.tab_archive.remove_site")).arg(site));
      remove->setMinimumHeight(28);
      // Queued: the refresh deletes this button.
      QObject::connect(remove, &QPushButton::clicked, list, [archiver, site] {
        if (!archiver) return;
        QStringList left = archiver->keepSites();
        left.removeAll(site);
        archiver->setKeepSites(left);
      }, Qt::QueuedConnection);
      rowLayout->addWidget(name, 1);
      rowLayout->addWidget(remove);
      item->setSizeHint(QSize(0, 50));
      item->setData(Qt::AccessibleTextRole, site);
      list->setItemWidget(item, row);
    }
    if (kept.isEmpty()) {
      auto *empty = new QListWidgetItem(I18n::text(QStringLiteral("settings.tab_archive.no_sites")), list);
      empty->setFlags(Qt::NoItemFlags);
    }
  };
  refresh();
  languageRefreshers_.push_back(refresh);
  connect(archiver, &dalinira::TabArchiver::settingsChanged, card, refresh);

  connect(toggle, &QCheckBox::toggled, card, [archiver](bool on) {
    if (archiver) archiver->setEnabled(on);
  });
  connect(days, &QComboBox::currentIndexChanged, card, [archiver, days] {
    if (archiver) archiver->setDays(days->currentData().toInt());
  });
  // An address that would match nothing: says so and shows the right one.
  const auto warnIncomplete = [archiver, input, status, addMeant] {
    status->hide();
    addMeant->hide();
    const QString typed = input->text().simplified();
    const QStringList meant = meantSites(typed);
    if (!archiver || typed.isEmpty() || (meant.isEmpty() && !dalinira::isIncompleteKeepSite(typed))) return false;
    const QStringList kept = archiver->keepSites();
    const bool known = !meant.isEmpty();
    const bool missing = std::any_of(meant.cbegin(), meant.cend(), [&kept](const QString &site) { return !kept.contains(site); });
    if (known && !missing)
      status->setText(I18n::text(QStringLiteral("settings.performance.site_already_added")));
    else if (known)
      status->setText(I18n::text(QStringLiteral("settings.tab_archive.incomplete_known")).arg(typed, meant.join(QStringLiteral(", "))));
    else
      status->setText(I18n::text(QStringLiteral("settings.tab_archive.incomplete_site"))
                          .arg(typed, dalinira::normalizeKeepSite(typed).section(QLatin1Char('/'), 0, 0)));
    status->show();
    addMeant->setVisible(known && missing);
    return true;
  };
  // While typing: once the text rests, so half a word is not called wrong.
  auto *typingRest = new QTimer(card);
  typingRest->setSingleShot(true);
  typingRest->setInterval(500);
  connect(typingRest, &QTimer::timeout, card, warnIncomplete);
  connect(input, &QLineEdit::textChanged, card, [typingRest, status, addMeant] {
    status->hide();
    addMeant->hide();
    typingRest->start();
  });
  languageRefreshers_.push_back([status, warnIncomplete] {
    if (!status->isHidden()) warnIncomplete();
  });
  connect(addMeant, &QPushButton::clicked, card, [archiver, input] {
    if (!archiver) return;
    QStringList kept = archiver->keepSites();
    for (const QString &site : meantSites(input->text()))
      if (!kept.contains(site)) kept.append(site);
    input->clear();
    archiver->setKeepSites(kept);
  });
  const auto addTyped = [archiver, input, status, typingRest, warnIncomplete] {
    typingRest->stop();
    if (warnIncomplete() || !archiver || input->text().trimmed().isEmpty()) return;
    const QString site = dalinira::normalizeKeepSite(input->text());
    QStringList kept = archiver->keepSites();
    if (site.isEmpty() || kept.contains(site)) {
      status->setText(site.isEmpty() ? I18n::text(QStringLiteral("settings.performance.invalid_site"))
                                     : I18n::text(QStringLiteral("settings.performance.site_already_added")));
      status->show();
      return;
    }
    input->clear();
    archiver->setKeepSites(kept << site);
  };
  connect(add, &QPushButton::clicked, card, addTyped);
  connect(input, &QLineEdit::returnPressed, card, addTyped);
  return card;
}
