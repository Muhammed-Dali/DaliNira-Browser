#include "desktop_tabs/tab_archive_notice.h"

#include <QCheckBox>
#include <QEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPalette>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>

#include "core/browser_icons.h"
#include "desktop_tabs/tab_appearance.h"
#include "i18n/i18n.h"
#include "i18n/language_manager.h"

namespace dalinira {
namespace {

using i18n::I18n;

constexpr int kRowTextWidth = 520;
constexpr int kListHeight = 220;

}  // namespace

TabArchiveNotice::TabArchiveNotice(const QVector<Tab> &tabs, QWidget *parent) : QFrame(parent) {
  setObjectName(QStringLiteral("tab-archive-notice"));
  setAttribute(Qt::WA_StyledBackground, true);
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(12, 7, 12, 7);
  layout->setSpacing(6);

  auto *line = new QHBoxLayout;
  line->setSpacing(8);
  text_ = new QLabel(this);
  text_->setObjectName(QStringLiteral("tab-archive-text"));
  text_->setWordWrap(true);
  text_->setTextFormat(Qt::PlainText);
  line->addWidget(text_, 1);
  const auto button = [this, line](const char *name) {
    auto *made = new QPushButton(this);
    made->setObjectName(QLatin1String(name));
    made->setCursor(Qt::PointingHandCursor);
    line->addWidget(made);
    return made;
  };
  choose_ = button("tab-archive-choose");
  choose_->setCheckable(true);
  cancel_ = button("tab-archive-cancel");
  later_ = button("tab-archive-later");
  archive_ = button("tab-archive-accept");
  open_ = button("tab-archive-open");
  open_->hide();
  close_ = new QToolButton(this);
  close_->setObjectName(QStringLiteral("tab-archive-close"));
  close_->setAutoRaise(true);
  close_->hide();
  line->addWidget(close_);
  layout->addLayout(line);

  hint_ = new QLabel(this);
  hint_->setObjectName(QStringLiteral("tab-archive-hint"));
  hint_->setWordWrap(true);
  hint_->hide();
  layout->addWidget(hint_);

  auto *content = new QWidget;
  content->setObjectName(QStringLiteral("tab-archive-list"));
  rowsLayout_ = new QVBoxLayout(content);
  rowsLayout_->setContentsMargins(0, 0, 0, 0);
  rowsLayout_->setSpacing(2);
  rowsLayout_->addStretch(1);
  for (const Tab &tab : tabs) appendRow(tab);
  list_ = new QScrollArea(this);
  list_->setWidget(content);
  list_->setWidgetResizable(true);
  list_->setFrameShape(QFrame::NoFrame);
  list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  list_->hide();
  layout->addWidget(list_);

  connect(choose_, &QPushButton::toggled, this, [this, content](bool open) {
    list_->setFixedHeight(qMin(kListHeight, content->sizeHint().height() + 2));
    list_->setVisible(open);
    hint_->setVisible(open);
  });
  connect(archive_, &QPushButton::clicked, this, &TabArchiveNotice::archiveRequested);
  connect(later_, &QPushButton::clicked, this, &TabArchiveNotice::laterRequested);
  connect(cancel_, &QPushButton::clicked, this, &TabArchiveNotice::cancelRequested);
  connect(open_, &QPushButton::clicked, this, &TabArchiveNotice::openArchiveRequested);
  connect(close_, &QToolButton::clicked, this, &TabArchiveNotice::dismissed);
  connect(&i18n::LanguageManager::instance(), &i18n::LanguageManager::languageChanged, this,
          &TabArchiveNotice::retranslate);
  retranslate();
  applyStyle();
  if (parent) {
    window()->installEventFilter(this);
    followWindow();
  }
}

void TabArchiveNotice::appendRow(const Tab &tab) {
  Row row{tab.id, tab.title.isEmpty() ? tab.url.toDisplayString() : tab.title};
  row.widget = new QWidget(rowsLayout_->parentWidget());
  auto *rowLayout = new QHBoxLayout(row.widget);
  rowLayout->setContentsMargins(0, 0, 6, 0);
  row.check = new QCheckBox(row.widget);
  row.check->setProperty("dalinira_i18n_skip", true);  // the page's own title
  row.check->setIcon(tab.icon);
  const QString full = row.title + QStringLiteral(" — ") + tab.url.host();
  row.check->setText(row.check->fontMetrics().elidedText(full, Qt::ElideMiddle, kRowTextWidth)
                         .replace(QLatin1Char('&'), QLatin1String("&&")));
  row.check->setAccessibleName(full);
  row.check->setToolTip(tab.url.toDisplayString().toHtmlEscaped());
  row.check->setChecked(true);
  connect(row.check, &QCheckBox::toggled, this, &TabArchiveNotice::updateCounts);
  row.pin = new QToolButton(row.widget);
  row.pin->setObjectName(QStringLiteral("tab-archive-pin"));
  connect(row.pin, &QToolButton::clicked, this, [this, id = tab.id] { emit pinRequested(id); });
  rowLayout->addWidget(row.check, 1);
  rowLayout->addWidget(row.pin);
  rowsLayout_->insertWidget(rowsLayout_->count() - 1, row.widget);
  rows_.append(row);
}

void TabArchiveNotice::addTab(const Tab &tab) {
  appendRow(tab);
  retranslate();
}

bool TabArchiveNotice::isChoosing() const { return isAsking() && choose_->isChecked(); }

bool TabArchiveNotice::isInHand() const {
  const QWidget *focused = window()->focusWidget();
  return underMouse() || (window()->isActiveWindow() && focused && isAncestorOf(focused));
}

QSet<QUuid> TabArchiveNotice::tabs() const {
  QSet<QUuid> ids;
  for (const Row &row : rows_) ids.insert(row.id);
  return ids;
}

QSet<QUuid> TabArchiveNotice::chosen() const {
  QSet<QUuid> ids;
  for (const Row &row : rows_)
    if (row.check->isChecked()) ids.insert(row.id);
  return ids;
}

void TabArchiveNotice::removeTab(const QUuid &id) {
  rows_.removeIf([&id](const Row &row) {
    if (row.id != id) return false;
    row.widget->hide();
    row.widget->deleteLater();
    return true;
  });
  updateCounts();
}

void TabArchiveNotice::showResult(const std::function<QString()> &text, bool archived) {
  result_ = text;
  for (QWidget *widget : {static_cast<QWidget *>(archive_), static_cast<QWidget *>(later_),
                          static_cast<QWidget *>(cancel_), static_cast<QWidget *>(choose_),
                          static_cast<QWidget *>(list_), static_cast<QWidget *>(hint_)})
    widget->hide();
  open_->setVisible(archived);
  close_->show();
  updateCounts();
}

bool TabArchiveNotice::eventFilter(QObject *watched, QEvent *event) {
  if (event->type() == QEvent::WindowStateChange && watched == window()) followWindow();
  return QFrame::eventFilter(watched, event);
}

void TabArchiveNotice::changeEvent(QEvent *event) {
  QFrame::changeEvent(event);
  if (event->type() == QEvent::PaletteChange) applyStyle();
}

void TabArchiveNotice::followWindow() { setVisible(!window()->isFullScreen()); }

void TabArchiveNotice::retranslate() {
  later_->setText(I18n::text(QStringLiteral("tab_archive.later")));
  later_->setToolTip(I18n::text(QStringLiteral("tab_archive.later_hint")));
  cancel_->setText(I18n::text(QStringLiteral("common.cancel")));
  cancel_->setToolTip(I18n::text(QStringLiteral("tab_archive.cancel_hint")));
  choose_->setText(I18n::text(QStringLiteral("tab_archive.choose")));
  open_->setText(I18n::text(QStringLiteral("tab_archive.open_archive")));
  hint_->setText(I18n::text(QStringLiteral("tab_archive.choose_hint")));
  close_->setAccessibleName(I18n::text(QStringLiteral("common.close")));
  close_->setToolTip(I18n::text(QStringLiteral("common.close")));
  for (const Row &row : std::as_const(rows_)) {
    row.pin->setText(I18n::text(QStringLiteral("tab.context.pin")));
    row.pin->setAccessibleName(I18n::text(QStringLiteral("tab_archive.pin_tab")).arg(row.title));
  }
  updateCounts();
}

void TabArchiveNotice::updateCounts() {
  const qsizetype count = chosen().size();
  text_->setText(result_ ? result_() : I18n::text(QStringLiteral("tab_archive.question")).arg(rows_.size()));
  archive_->setText(I18n::text(QStringLiteral("tab_archive.archive")).arg(count));
  archive_->setEnabled(count > 0);
}

void TabArchiveNotice::applyStyle() {
  if (styling_) return;  // setStyleSheet() sends PaletteChange back
  const QScopedValueRollback<bool> guard(styling_, true);
  const bool dark = !desktop_tabs::tabsUseLightTheme();
  const QString text = dark ? QStringLiteral("#edf3fa") : QStringLiteral("#17212b");
  const QString quiet = dark ? QStringLiteral("#aeb9c7") : QStringLiteral("#526274");
  const QString hover = dark ? QStringLiteral("#303945") : QStringLiteral("#e8eef5");
  close_->setIcon(BrowserIcons::tintedIcon(BrowserIcon::Close, QColor(quiet), QColor(text), QColor(quiet)));
  const QPalette palette = QGuiApplication::palette();
  setStyleSheet(QStringLiteral(
      "#tab-archive-notice { background: %1; border-bottom: 1px solid %2; }"
      "#tab-archive-notice QScrollArea, #tab-archive-list { background: transparent; }"
      "#tab-archive-notice QLabel, #tab-archive-notice QCheckBox { color: %3; font-size: 12.5px; }"
      "#tab-archive-notice #tab-archive-hint { color: %4; font-size: 12px; }"
      "#tab-archive-notice QPushButton, #tab-archive-pin { background: transparent; color: %3; border: 1px solid %2;"
      " border-radius: 7px; padding: 4px 11px; font-size: 12px; }"
      "#tab-archive-notice QPushButton:hover, #tab-archive-pin:hover, #tab-archive-notice QPushButton:checked"
      " { background: %5; }"
      "#tab-archive-notice QPushButton:focus, #tab-archive-pin:focus { border-color: %6; }"
      "#tab-archive-notice #tab-archive-accept { background: %6; color: %7; border-color: %6; font-weight: 600; }"
      "#tab-archive-notice #tab-archive-accept:disabled { background: transparent; color: %4; border-color: %2; }")
                    .arg(dark ? QStringLiteral("#20252d") : QStringLiteral("#ffffff"),
                         dark ? QStringLiteral("#465465") : QStringLiteral("#b8c5d3"), text, quiet, hover,
                         palette.color(QPalette::Highlight).name(), palette.color(QPalette::HighlightedText).name()));
}

}  // namespace dalinira
