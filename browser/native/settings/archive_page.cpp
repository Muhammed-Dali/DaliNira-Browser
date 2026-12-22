#include "settings/archive_page.h"

#include <QComboBox>
#include <QDateEdit>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QVBoxLayout>

#include <algorithm>
#include <tuple>
#include <utility>

#include "core/browser_icons.h"
#include "desktop_tabs/tab_archiver.h"
#include "i18n/i18n.h"
#include "i18n/language_manager.h"
#include "layout/browser_layout.h"
#include "settings/settings_ui_helpers.h"

namespace dalinira {
namespace {

using i18n::I18n;
using session::ArchiveBatch;
using session::ArchivedTab;
using State = session::TabArchiveStore::State;

constexpr int kSearchDelayMs = 150;
constexpr int kTabsAtOnce = 150;

// One line of any text: never wider than its place, whole in its tooltip.
class ElidedLabel final : public QLabel {
 public:
  ElidedLabel(const QString &text, Qt::TextElideMode mode, QWidget *parent) : QLabel(parent), full_(text), mode_(mode) {
    setTextFormat(Qt::PlainText);
    setProperty("dalinira_i18n_skip", true);  // the page's own title or address
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    setAccessibleName(text);
    setToolTip(text.toHtmlEscaped());
    setText(text);
  }

 protected:
  void resizeEvent(QResizeEvent *event) override {
    QLabel::resizeEvent(event);
    setText(fontMetrics().elidedText(full_, mode_, width()));
  }

 private:
  QString full_;
  Qt::TextElideMode mode_;
};

QLocale uiLocale() { return QLocale(i18n::LanguageManager::instance().activeLanguageCode()); }

QString titleOf(const ArchivedTab &tab) { return tab.title.isEmpty() ? tab.url.toDisplayString() : tab.title; }

QPushButton *button(QWidget *parent, const char *name, const QString &text = {}) {
  auto *made = new QPushButton(text, parent);
  made->setObjectName(QLatin1String(name));
  made->setCursor(Qt::PointingHandCursor);
  return made;
}

QLabel *note(QWidget *parent, const char *name) {
  auto *label = new QLabel(parent);
  label->setObjectName(QLatin1String(name));
  label->setTextFormat(Qt::PlainText);
  label->setTextInteractionFlags(Qt::TextSelectableByMouse);
  label->setWordWrap(true);
  label->hide();
  return label;
}

QSet<QUuid> idsOf(const QVector<ArchivedTab> &tabs) {
  QSet<QUuid> ids;
  for (const ArchivedTab &tab : tabs) ids.insert(tab.id);
  return ids;
}

}  // namespace

ArchivePage::ArchivePage(TabArchiver *archiver, Hooks hooks, QWidget *parent)
    : QWidget(parent), archiver_(archiver), hooks_(std::move(hooks)), shownLimit_(kTabsAtOnce) {
  setObjectName(QStringLiteral("settings-page"));
  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  settings_ui::Section section = settings_ui::makeSection({}, {});
  layout_ = section.layout;
  heading_ = section.page->findChild<QLabel *>(QStringLiteral("settings-heading"));
  auto *scroll = new QScrollArea(this);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  scroll->setWidget(section.page);
  root->addWidget(scroll);

  auto *bar = new QHBoxLayout;
  bar->setSpacing(8);
  search_ = new QLineEdit(section.page);
  search_->setObjectName(QStringLiteral("archive-search"));
  search_->setClearButtonEnabled(true);
  search_->setMaxLength(200);
  bar->addWidget(search_, 1);
  dates_ = new QComboBox(section.page);
  dates_->setObjectName(QStringLiteral("archive-date"));
  for (const char *range : {"all", "today", "week", "month", "custom"}) dates_->addItem(QString(), QString::fromLatin1(range));
  bar->addWidget(dates_);
  auto *days = new QHBoxLayout;
  days->setSpacing(8);
  days->addStretch(1);
  const auto dateEdit = [&section, days](const char *name, const QDate &date) {
    auto *edit = new QDateEdit(date, section.page);
    edit->setObjectName(QLatin1String(name));
    edit->setCalendarPopup(true);
    edit->hide();
    days->addWidget(edit);
    return edit;
  };
  from_ = dateEdit("archive-from", QDate::currentDate().addDays(-6));
  to_ = dateEdit("archive-to", QDate::currentDate());
  deleteAll_ = button(section.page, "archive-delete-all");
  bar->addWidget(deleteAll_);
  auto *filters = new QVBoxLayout;
  filters->setSpacing(8);
  filters->addLayout(bar);
  filters->addLayout(days);
  layout_->addLayout(filters);

  problem_ = note(section.page, "archive-problem");
  layout_->addWidget(problem_);
  status_ = note(section.page, "archive-status");
  layout_->addWidget(status_);
  list_ = new QWidget(section.page);
  layout_->addWidget(list_);
  empty_ = note(section.page, "archive-empty");
  empty_->setAlignment(Qt::AlignCenter);
  layout_->addWidget(empty_);
  more_ = button(section.page, "archive-more");
  more_->hide();
  layout_->addWidget(more_, 0, Qt::AlignHCenter);
  layout_->addStretch(1);
  setFocusProxy(search_);

  refreshTimer_.setSingleShot(true);
  connect(&refreshTimer_, &QTimer::timeout, this, &ArchivePage::refresh);
  const auto searchAgain = [this](int delay) {
    shownLimit_ = kTabsAtOnce;
    setStatus({});  // it was about the list before
    refreshTimer_.start(delay);
  };
  connect(search_, &QLineEdit::textChanged, this, [searchAgain] { searchAgain(kSearchDelayMs); });
  connect(dates_, &QComboBox::currentIndexChanged, this, [this, searchAgain] {
    const bool custom = dates_->currentData().toString() == QLatin1String("custom");
    from_->setVisible(custom);
    to_->setVisible(custom);
    searchAgain(0);
  });
  for (QDateEdit *edit : {from_, to_}) connect(edit, &QDateEdit::dateChanged, this, [searchAgain] { searchAgain(0); });
  connect(deleteAll_, &QPushButton::clicked, this, &ArchivePage::removeAll);
  connect(more_, &QPushButton::clicked, this, [this] {
    shownLimit_ += kTabsAtOnce;
    refreshTimer_.start(0);
  });
  if (archiver_) connect(archiver_, &TabArchiver::archiveChanged, this, [this] { refreshTimer_.start(0); });
  connect(&i18n::LanguageManager::instance(), &i18n::LanguageManager::languageChanged, this, &ArchivePage::retranslate);
  retranslate();
  refreshAppearance();
}

void ArchivePage::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  refreshTimer_.start(0);  // icons, containers and workspaces may have changed
}

void ArchivePage::refreshAppearance() {
  settings_ui::applySettingsAppearance(this);
  const bool light = layout::applicationUsesLightTheme();
  setStyleSheet(styleSheet() +
                QStringLiteral("#archive-tab { background:transparent; }"
                               "#archive-tab:hover { background:%1; }"
                               "#archive-empty { color:%2; font-size:14px; padding:48px 0; }"
                               "#archive-status { color:%3; font-size:13px; }"
                               "#archive-problem { color:%4; font-size:13px; }"
                               "#settings-page QDateEdit { min-height:32px; background:%5; color:%6; border:1px solid %7;"
                               " border-radius:7px; padding:0 8px; }"
                               "#settings-page QDateEdit::drop-down { border:0; background:transparent; width:20px; }")
                    .arg(light ? QStringLiteral("#edf2f7") : QStringLiteral("#1e2935"),
                         light ? QStringLiteral("#526274") : QStringLiteral("#98a8b9"),
                         light ? QStringLiteral("#17212b") : QStringLiteral("#e7edf5"),
                         light ? QStringLiteral("#9a3412") : QStringLiteral("#fdba74"),
                         light ? QStringLiteral("#f4f7fa") : QStringLiteral("#111820"),
                         light ? QStringLiteral("#17212b") : QStringLiteral("#e6edf5"),
                         light ? QStringLiteral("#c7d1dc") : QStringLiteral("#3a4958")));
  refreshTimer_.start(0);
}

void ArchivePage::retranslate() {
  heading_->setText(QStringLiteral("<h2>%1</h2><p>%2</p>")
                        .arg(I18n::text(QStringLiteral("settings.tab_archive.card")).toHtmlEscaped(),
                             I18n::text(QStringLiteral("tab_archive.page.description")).toHtmlEscaped()));
  search_->setPlaceholderText(I18n::text(QStringLiteral("tab_archive.page.search")));
  search_->setAccessibleName(search_->placeholderText());
  dates_->setAccessibleName(I18n::text(QStringLiteral("tab_archive.page.date")));
  dates_->setItemText(0, I18n::text(QStringLiteral("tab_archive.page.date_all")));
  dates_->setItemText(1, I18n::text(QStringLiteral("tab_archive.page.date_today")));
  dates_->setItemText(2, I18n::text(QStringLiteral("settings.privacy.range_week")));
  dates_->setItemText(3, I18n::text(QStringLiteral("tab_archive.page.date_month")));
  dates_->setItemText(4, I18n::text(QStringLiteral("tab_archive.page.date_custom")));
  from_->setAccessibleName(I18n::text(QStringLiteral("tab_archive.page.date_from")));
  to_->setAccessibleName(I18n::text(QStringLiteral("tab_archive.page.date_to")));
  for (QDateEdit *edit : {from_, to_}) {
    edit->setLocale(uiLocale());
    edit->setDisplayFormat(uiLocale().dateFormat(QLocale::ShortFormat));
    edit->setToolTip(edit->accessibleName());
  }
  more_->setText(I18n::text(QStringLiteral("tab_archive.page.more")));
  if (statusText_) status_->setText(statusText_());
  refreshTimer_.start(0);
}

bool ArchivePage::filtered() const { return !search_->text().trimmed().isEmpty() || dates_->currentIndex() != 0; }

void ArchivePage::refresh() {
  if (asking_ || !archiver_) return;
  const session::TabArchiveStore &store = archiver_->store();

  // Whole days in local time, both ends included.
  const QDate today = QDate::currentDate();
  QDate first, last;
  const QString range = dates_->currentData().toString();
  if (range == QLatin1String("today")) first = today;
  else if (range == QLatin1String("week")) first = today.addDays(-6);
  else if (range == QLatin1String("month")) first = today.addDays(-29);
  else if (range == QLatin1String("custom")) std::tie(first, last) = std::minmax(from_->date(), to_->date());
  found_ = store.search(search_->text(), first.isValid() ? first.startOfDay() : QDateTime(),
                        last.isValid() ? last.addDays(1).startOfDay() : QDateTime());

  auto *list = new QWidget(list_->parentWidget());
  auto *listLayout = new QVBoxLayout(list);
  listLayout->setContentsMargins(0, 0, 0, 0);
  listLayout->setSpacing(18);
  qsizetype count = 0, shown = 0;
  for (const ArchiveBatch &batch : std::as_const(found_)) {
    count += batch.tabs.size();
    if (shown >= shownLimit_) continue;
    shown += batch.tabs.size();
    listLayout->addWidget(batchCard(batch, list));
  }
  delete layout_->replaceWidget(list_, list);
  delete std::exchange(list_, list);
  list_->setVisible(shown > 0);
  more_->setVisible(shown < count);

  const bool ready = store.state() == State::Ready;
  empty_->setText(I18n::text(filtered() ? QStringLiteral("tab_archive.page.no_match")
                                        : QStringLiteral("tab_archive.page.empty")));
  empty_->setVisible(ready && count == 0);
  deleteAll_->setText(I18n::text(QStringLiteral("tab_archive.page.delete_all")).arg(count));
  deleteAll_->setEnabled(ready && count > 0);

  QString problem;
  if (store.state() == State::NewerVersion)
    problem = I18n::text(QStringLiteral("tab_archive.page.newer")).arg(store.filePath());
  else if (!ready)
    problem = I18n::text(QStringLiteral("tab_archive.page.unavailable")).arg(store.filePath());
  else if (!store.damagedFilePath().isEmpty())
    problem = I18n::text(QStringLiteral("tab_archive.page.damaged")).arg(store.damagedFilePath());
  problem_->setText(problem);
  problem_->setVisible(!problem.isEmpty());
}

QWidget *ArchivePage::batchCard(const ArchiveBatch &batch, QWidget *parent) {
  QFrame *card = settings_ui::makeCard(parent);
  auto *header = new QWidget(card);
  header->setObjectName(QStringLiteral("archive-batch"));
  auto *line = new QHBoxLayout(header);
  line->setContentsMargins(18, 10, 14, 10);
  line->setSpacing(8);
  const QDateTime at = batch.archivedAt.toLocalTime();
  auto *title = new QLabel(uiLocale().toString(at.date(), QLocale::LongFormat) + QLatin1Char(' ') +
                               uiLocale().toString(at.time(), QLocale::ShortFormat),
                           header);
  title->setObjectName(QStringLiteral("settings-row-title"));
  title->setWordWrap(true);
  line->addWidget(title, 1);
  auto *openAll = button(header, "archive-open-batch",
                         I18n::text(QStringLiteral("tab_archive.page.open_batch")).arg(batch.tabs.size()));
  connect(openAll, &QPushButton::clicked, this, [this, tabs = batch.tabs] { open(tabs, false); });
  line->addWidget(openAll);
  auto *deleteBatch = button(header, "archive-delete-batch",
                             I18n::text(QStringLiteral("tab_archive.page.delete_batch")).arg(batch.tabs.size()));
  connect(deleteBatch, &QPushButton::clicked, this, [this, ids = idsOf(batch.tabs)] { remove(ids, ids.size() > 1); });
  line->addWidget(deleteBatch);
  settings_ui::addRow(card, header);
  for (const ArchivedTab &tab : batch.tabs) settings_ui::addRow(card, tabRow(tab, card));
  return card;
}

QWidget *ArchivePage::tabRow(const ArchivedTab &tab, QWidget *parent) {
  auto *row = new QWidget(parent);
  row->setObjectName(QStringLiteral("archive-tab"));
  row->setAttribute(Qt::WA_StyledBackground, true);
  row->setProperty("url", tab.url);
  auto *line = new QHBoxLayout(row);
  line->setContentsMargins(18, 10, 14, 10);
  line->setSpacing(12);
  auto *icon = new QLabel(row);
  icon->setFixedSize(18, 18);
  QIcon known = hooks_.icon ? hooks_.icon(tab.url) : QIcon();
  if (known.isNull()) known = BrowserIcons::icon(BrowserIcon::Website);
  icon->setPixmap(known.pixmap(18, 18));
  line->addWidget(icon);

  auto *texts = new QVBoxLayout;
  texts->setSpacing(2);
  auto *title = new ElidedLabel(titleOf(tab), Qt::ElideRight, row);
  title->setObjectName(QStringLiteral("settings-row-title"));
  texts->addWidget(title);
  auto *address = new ElidedLabel(tab.url.toDisplayString(), Qt::ElideMiddle, row);
  address->setObjectName(QStringLiteral("settings-row-description"));
  texts->addWidget(address);
  QStringList details;
  if (tab.lastUsedAt.isValid())
    details.append(I18n::text(QStringLiteral("tab_archive.page.last_used"))
                       .arg(uiLocale().toString(tab.lastUsedAt.toLocalTime().date(), QLocale::ShortFormat)));
  if (tab.containerId > 0 && hooks_.container) {
    const Container container = hooks_.container(tab.containerId);
    details.append(container.gone ? I18n::text(QStringLiteral("tab_archive.page.container_gone"))
                                  : I18n::text(QStringLiteral("containers.tab_accessible")).arg(container.name));
  }
  if (const QString workspace = hooks_.workspace ? hooks_.workspace(tab.workspaceId) : QString(); !workspace.isEmpty())
    details.append(I18n::text(QStringLiteral("tab_archive.page.workspace")).arg(workspace));
  if (!details.isEmpty()) {
    auto *detail = new ElidedLabel(details.join(QStringLiteral("  ·  ")), Qt::ElideRight, row);
    detail->setObjectName(QStringLiteral("settings-row-description"));
    texts->addWidget(detail);
  }
  line->addLayout(texts, 1);

  auto *openTab = button(row, "archive-open", I18n::text(QStringLiteral("menu.open")));
  openTab->setAccessibleName(I18n::text(QStringLiteral("tab_archive.page.open_tab")).arg(titleOf(tab)));
  connect(openTab, &QPushButton::clicked, this, [this, tab] { open({tab}, true); });
  line->addWidget(openTab);
  auto *deleteTab = button(row, "archive-delete");
  deleteTab->setIcon(BrowserIcons::icon(BrowserIcon::Trash));
  deleteTab->setAccessibleName(I18n::text(QStringLiteral("tab_archive.page.delete_tab")).arg(titleOf(tab)));
  deleteTab->setToolTip(I18n::text(QStringLiteral("common.delete")));
  connect(deleteTab, &QPushButton::clicked, this, [this, id = tab.id] { remove({id}, false); });
  line->addWidget(deleteTab);
  return row;
}

void ArchivePage::open(const QVector<ArchivedTab> &tabs, bool show) {
  if (!hooks_.reopen) return;
  QSet<QUuid> ids = idsOf(tabs), homeless;
  for (const ArchivedTab &tab : tabs)
    if (tab.containerId > 0 && hooks_.container && hooks_.container(tab.containerId).gone) homeless.insert(tab.id);
  // Without its container a page would see other accounts: never silently.
  if (!homeless.isEmpty()) {
    const QPointer<ArchivePage> self(this);
    const bool without = ask(QStringLiteral("archive-container-confirm"),
                             I18n::text(QStringLiteral("tab_archive.page.container_gone")),
                             I18n::text(QStringLiteral("tab_archive.page.container_question")).arg(homeless.size()),
                             I18n::text(QStringLiteral("tab_archive.page.open_without_container")),
                             I18n::text(QStringLiteral("tab_archive.page.keep")));
    if (!self) return;
    if (!without) ids -= homeless;
    if (ids.isEmpty()) return;
  }
  const ReopenedTabs result = hooks_.reopen(ids, show);
  if (result.left > 0)
    setStatus([left = result.left] { return I18n::text(QStringLiteral("tab_archive.page.not_opened")).arg(left); });
  else if (result.opened > 0 && !result.removed)
    setStatus([] { return I18n::text(QStringLiteral("tab_archive.page.not_removed")); });
  else if (result.opened > 0 && !show)
    setStatus([opened = result.opened] { return I18n::text(QStringLiteral("tab_archive.page.opened")).arg(opened); });
  else
    setStatus({});
}

void ArchivePage::remove(const QSet<QUuid> &tabs, bool ask) {
  const QPointer<ArchivePage> self(this);
  if (ask && !confirmDeleting(tabs.size(), false)) return;
  if (!self || !archiver_) return;
  const bool removed = archiver_->store().removeTabs(tabs);
  setStatus(removed ? std::function<QString()>()
                    : [] { return I18n::text(QStringLiteral("tab_archive.page.delete_failed")); });
}

void ArchivePage::removeAll() {
  if (!archiver_) return;
  QSet<QUuid> ids;
  for (const ArchiveBatch &batch : std::as_const(found_)) ids += idsOf(batch.tabs);
  if (filtered()) return remove(ids, true);
  const QPointer<ArchivePage> self(this);
  if (!confirmDeleting(ids.size(), archiver_->store().hasDamagedCopies()) || !self || !archiver_) return;
  const bool removed = archiver_->store().clear();
  setStatus(removed ? std::function<QString()>()
                    : [] { return I18n::text(QStringLiteral("tab_archive.page.delete_failed")); });
}

bool ArchivePage::confirmDeleting(qsizetype count, bool damagedCopies) {
  QString text = I18n::text(QStringLiteral("tab_archive.page.delete_question")).arg(count);
  if (damagedCopies) text += QLatin1Char('\n') + I18n::text(QStringLiteral("tab_archive.page.delete_copies"));
  return ask(QStringLiteral("archive-delete-confirm"), I18n::text(QStringLiteral("tab_archive.page.delete_title")), text,
             I18n::text(QStringLiteral("common.delete")), I18n::text(QStringLiteral("common.cancel")));
}

bool ArchivePage::ask(const QString &name, const QString &title, const QString &text, const QString &yes,
                      const QString &no) {
  if (asking_) return false;
  const QPointer<ArchivePage> self(this);
  asking_ = true;
  bool accepted = false;
  {
    // On the heap: closing the window deletes it with the page.
    const QPointer<QMessageBox> box = new QMessageBox(QMessageBox::Question, title, text, QMessageBox::NoButton, this);
    box->setObjectName(name);
    box->setTextFormat(Qt::PlainText);
    QPushButton *accept = box->addButton(yes, QMessageBox::AcceptRole);
    QPushButton *reject = box->addButton(no, QMessageBox::RejectRole);
    box->setDefaultButton(reject);
    box->setEscapeButton(reject);
    box->exec();
    accepted = box && box->clickedButton() == accept;
    delete box.data();
  }
  if (!self) return false;
  asking_ = false;
  refreshTimer_.start(0);
  return accepted;
}

void ArchivePage::setStatus(std::function<QString()> text) {
  statusText_ = std::move(text);
  status_->setText(statusText_ ? statusText_() : QString());
  status_->setVisible(static_cast<bool>(statusText_));
}

}  // namespace dalinira
