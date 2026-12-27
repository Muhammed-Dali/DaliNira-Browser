#include "eq_preset_page.h"

#include "eq_preset_cards.h"
#include "eq_preset_store.h"
#include "eq_used_preset.h"
#include "i18n/widget_i18n.h"
#include "settings/flow_layout.h"
#include "web_audio_effects_controller.h"

#include <QAccessible>
#include <QActionGroup>
#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPromise>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QThreadPool>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace {
constexpr int kFewestModelsForButton = 2;
constexpr int kToastMs = 6000;

QString filterKey() { return QStringLiteral("audioEffects/web/eqPresets/filter"); }
// In the order of EqPresetPage::Filter.
QStringList filterNames() {
  return {QStringLiteral("favorites"), QStringLiteral("all"), QStringLiteral("music"), QStringLiteral("headphones")};
}

bool isOwn(const QString &id) { return id.startsWith(QLatin1String("user:")); }
bool isHeadphone(const QString &id) { return id.endsWith(QLatin1String(".json")); }

// "wh1000xm4" finds "WH-1000XM4": letters and digits only.
QString compact(const QString &text) {
  QString result;
  for (const QChar c : text)
    if (c.isLetterOrNumber()) result.append(c.toLower());
  return result;
}

QString brandOf(const QString &model) {
  const QString first = model.section(QLatin1Char(' '), 0, 0);
  // The one brand here whose name is two words.
  return first == QLatin1String("Tin") ? QStringLiteral("Tin HiFi") : first;
}

QLabel *textLabel(QWidget *parent, const char *name, const QString &text = {}) {
  auto *label = new QLabel(text, parent);
  label->setObjectName(QLatin1String(name));
  label->setTextFormat(Qt::PlainText);
  return label;
}

QPushButton *button(QWidget *parent, const char *name, const QString &textKey, const char *look) {
  auto *result = new QPushButton(I18n::text(textKey), parent);
  result->setObjectName(QLatin1String(name));
  result->setProperty("look", QLatin1String(look));
  result->setFocusPolicy(Qt::StrongFocus);
  result->setCursor(Qt::PointingHandCursor);
  return result;
}
}  // namespace

EqPresetPage::EqPresetPage(WebAudioEffectsController *controller, QWidget *parent, bool embedded)
    : QWidget(parent), controller_(controller), embedded_(embedded), store_(EqPresetStore::shared()) {
  setObjectName(QStringLiteral("eq-preset-page"));
  setAttribute(Qt::WA_StyledBackground);
  // Left behind by the old drawing quality buttons.
  QSettings().remove(QStringLiteral("audioEffects/web/eqPresets/performanceMode"));

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  buildTopBar();
  auto *body = new QWidget(this);
  auto *bodyLayout = new QVBoxLayout(body);
  bodyLayout->setContentsMargins(17, 14, 17, 0);
  bodyLayout->setSpacing(10);
  layout->addWidget(body, 1);
  buildFilters();
  buildEditor();
  buildSearch();
  buildList();
  buildToast();

  setStyleSheet(QStringLiteral(R"CSS(
    #eq-preset-page { background: #050708; }
    #eq-preset-topbar { background: #0b1014; border-bottom: 1px solid #15333c; }
    #eq-preset-title { color: #f3f5f7; font-size: 24px; font-weight: 700; }
    #eq-preset-used { color: #9caab4; font-size: 12px; }
    #eq-preset-results, #eq-preset-empty { color: #9caab4; font-size: 13px; }
    #eq-mine-text, #eq-preset-toast-text { color: #dcfaff; font-size: 14px; font-weight: 700; }
    #eq-mine-error { color: #ff9a8b; font-size: 12px; }
    #eq-preset-list { background: transparent; border: 0; outline: 0; }
    #eq-preset-search, #eq-mine-name { background: #0e151a; color: #f3f5f7; border: 1px solid #1b5362; border-radius: 8px; padding: 9px 12px; font-size: 13px; }
    #eq-preset-search:focus, #eq-mine-name:focus { border-color: #27c8ef; }
    QPushButton { background: #1b2830; color: #e6f1f5; border: 1px solid #456171; border-radius: 8px; padding: 8px 16px; font-size: 13px; font-weight: 600; }
    QPushButton:hover { background: #25393f; border-color: #6fc3da; }
    QPushButton:focus { border-color: #dcfaff; }
    QPushButton:disabled { background: #1b2226; color: #6b767c; border-color: #2a353b; }
    QPushButton[look="primary"] { background: #2fc4ea; color: #04222a; border-color: #2fc4ea; font-weight: 700; }
    QPushButton[look="primary"]:hover { background: #55d4f4; }
    QPushButton[look="primary"]:focus { border-color: #ffffff; }
    QPushButton[look="primary"]:disabled { background: #1b2226; color: #6b767c; border-color: #2a353b; }
    QPushButton[look="section"] { background: #0e151a; border-color: #20272c; padding: 10px 24px; font-size: 14px; }
    QPushButton[look="section"]:hover { background: #111c22; border-color: #287c93; }
    QPushButton[look="section"]:checked { background: #092530; border-color: #27c8ef; color: #edfbff; }
    QPushButton[look="section"]:focus { border-color: #dcfaff; }
    QPushButton#eq-mine-save { padding: 10px 18px; font-size: 14px; }
    QPushButton[look="brand"] { background: #0e151a; border-color: #20272c; padding: 6px 13px; font-size: 12px; }
    QPushButton[look="brand"]:hover { background: #111c22; border-color: #287c93; }
    QPushButton[look="brand"]:checked { background: #092530; border-color: #27c8ef; color: #edfbff; }
    QPushButton[look="brand"]:focus { border-color: #dcfaff; }
    QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
    QScrollBar::handle:vertical { background: #2a3a43; border-radius: 4px; min-height: 36px; margin: 1px; }
    QScrollBar::handle:vertical:hover { background: #3d5561; }
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
    QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
    #eq-preset-toast { background: #0b1014; border: 1px solid #27c8ef; border-radius: 12px; }
  )CSS"));
  used_ = controller_ ? usedEqPreset(*store_, *controller_) : EqPreset();
  if (controller_) connect(controller_, &WebAudioEffectsController::stateChanged, this, &EqPresetPage::soundChanged);
  connect(store_.get(), &EqPresetStore::usedChanged, this, &EqPresetPage::soundChanged);
  connect(store_.get(), &EqPresetStore::changed, this, [this] {
    refreshCards(Scroll::Keep);
    soundChanged();  // the name of the preset in use
  });
  connect(&headphoneLoad_, &QFutureWatcherBase::finished, this, &EqPresetPage::headphonesArrived);

  const auto last = filterNames().indexOf(QSettings().value(filterKey()).toString());
  setFilter(last >= 0 ? static_cast<Filter>(last) : store_->favoritePresets().isEmpty() ? Filter::All : Filter::Favorites);
  list_->setFocus();
}

EqPresetPage::~EqPresetPage() {
  if (controller_) controller_->disconnect(this);
  store_->disconnect(this);
}

// --- Building ---------------------------------------------------------------

void EqPresetPage::buildTopBar() {
  auto *bar = new QFrame(this);
  bar->setObjectName(QStringLiteral("eq-preset-topbar"));
  auto *layout = new QHBoxLayout(bar);
  layout->setContentsMargins(17, 11, 17, 11);
  layout->setSpacing(14);
  auto *back = button(bar, "eq-preset-back", QStringLiteral("eq.back"), "secondary");
  dalinira::i18n::bindText(back, QStringLiteral("=‹  %1"), {QStringLiteral("@eq.back")});
  dalinira::i18n::bindAccessibleName(back, QStringLiteral("eq.back_to_equalizer"));
  dalinira::i18n::bindToolTip(back, QStringLiteral("eq.back_to_equalizer"));
  connect(back, &QPushButton::clicked, this, &EqPresetPage::backRequested);
  auto *title = textLabel(bar, "eq-preset-title", I18n::text(QStringLiteral("audio.presets")));
  back->setVisible(!embedded_);
  title->setVisible(!embedded_);
  usedText_ = textLabel(bar, "eq-preset-used");
  usedText_->setProperty(dalinira::i18n::kSkipRetranslationProperty, true);
  usedText_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  usedText_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  layout->addWidget(back);
  layout->addWidget(title);
  layout->addWidget(usedText_, 1);
  this->layout()->addWidget(bar);
}

void EqPresetPage::buildFilters() {
  auto *body = layout()->itemAt(1)->widget();
  auto *row = new QWidget(body);
  auto *flow = new dalinira::settings_ui::FlowLayout(8, row);
  auto *group = new QButtonGroup(this);
  const struct { const char *name; const char *key; } filters[] = {{"eq-filter-favorites", "eq.filter_favorites"},
                                                                  {"eq-filter-all", "eq.filter_all"},
                                                                  {"eq-filter-music", "eq.filter_music"},
                                                                  {"eq-filter-headphones", "eq.filter_headphones"}};
  for (int i = 0; i < 4; ++i) {
    filterButtons_[i] = button(row, filters[i].name, QLatin1String(filters[i].key), "section");
    filterButtons_[i]->setCheckable(true);
    group->addButton(filterButtons_[i], i);
    flow->addWidget(filterButtons_[i]);
  }
  filterButtons_[int(Filter::Favorites)]->setProperty(dalinira::i18n::kSkipRetranslationProperty, true);
  saveCurrent_ = button(row, "eq-mine-save", QStringLiteral("eq.save_current"), "secondary");
  flow->addWidget(saveCurrent_);
  body->layout()->addWidget(row);
  connect(group, &QButtonGroup::idClicked, this, [this](int id) { chooseFilter(static_cast<Filter>(id)); });
  connect(saveCurrent_, &QPushButton::clicked, this, [this] { startEditing(Editing::Save); });
}

// Asks for a name, or whether to delete.
void EqPresetPage::buildEditor() {
  auto *body = layout()->itemAt(1)->widget();
  editor_ = new QWidget(body);
  auto *row = new QHBoxLayout(editor_);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(8);
  editorText_ = textLabel(editor_, "eq-mine-text");
  editorText_->setProperty(dalinira::i18n::kSkipRetranslationProperty, true);
  nameEdit_ = new QLineEdit(editor_);
  nameEdit_->setObjectName(QStringLiteral("eq-mine-name"));
  nameEdit_->setMaxLength(EqPresetStore::kMaxNameLength);
  nameEdit_->setMaximumWidth(360);
  nameEdit_->setPlaceholderText(I18n::text(QStringLiteral("eq.name")));
  nameEdit_->setAccessibleName(I18n::text(QStringLiteral("eq.name")));
  editorConfirm_ = button(editor_, "eq-mine-confirm", QStringLiteral("common.save"), "primary");
  auto *cancel = button(editor_, "eq-mine-cancel", QStringLiteral("common.cancel"), "secondary");
  row->addWidget(editorText_);
  row->addWidget(nameEdit_, 1);
  row->addWidget(editorConfirm_);
  row->addWidget(cancel);
  row->addStretch();
  body->layout()->addWidget(editor_);
  error_ = textLabel(body, "eq-mine-error", I18n::text(QStringLiteral("eq.save_failed")));
  error_->setWordWrap(true);
  body->layout()->addWidget(error_);
  editor_->hide();
  error_->hide();

  connect(nameEdit_, &QLineEdit::textChanged, this, [this](const QString &text) {
    if (editing_ != Editing::Delete) editorConfirm_->setEnabled(!text.trimmed().isEmpty());
  });
  connect(nameEdit_, &QLineEdit::returnPressed, editorConfirm_, &QPushButton::click);
  connect(editorConfirm_, &QPushButton::clicked, this, [this] { finishEditing(true); });
  connect(cancel, &QPushButton::clicked, this, [this] { finishEditing(false); });
  auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), editor_, nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
  connect(escape, &QShortcut::activated, this, [this] { finishEditing(false); });
}

void EqPresetPage::buildSearch() {
  auto *body = layout()->itemAt(1)->widget();
  search_ = new QLineEdit(body);
  search_->setObjectName(QStringLiteral("eq-preset-search"));
  search_->setPlaceholderText(I18n::text(QStringLiteral("eq.search")));
  search_->setAccessibleName(I18n::text(QStringLiteral("eq.search_name")));
  search_->setClearButtonEnabled(true);
  body->layout()->addWidget(search_);
  brands_ = new QWidget(body);
  brands_->setObjectName(QStringLiteral("eq-preset-brands"));
  new dalinira::settings_ui::FlowLayout(8, brands_);
  body->layout()->addWidget(brands_);
  results_ = textLabel(body, "eq-preset-results");
  results_->setProperty(dalinira::i18n::kSkipRetranslationProperty, true);
  results_->hide();
  body->layout()->addWidget(results_);
  connect(search_, &QLineEdit::textChanged, this, [this] {
    if (searching()) setBrand({});
    refreshCards(Scroll::ToUsed);
  });
}

void EqPresetPage::buildList() {
  auto *body = layout()->itemAt(1)->widget();
  empty_ = textLabel(body, "eq-preset-empty");
  empty_->setProperty(dalinira::i18n::kSkipRetranslationProperty, true);
  empty_->setWordWrap(true);
  empty_->hide();
  body->layout()->addWidget(empty_);
  model_ = new EqPresetCardModel(this);
  list_ = new EqPresetCardView(body);
  list_->setObjectName(QStringLiteral("eq-preset-list"));
  list_->setAccessibleName(I18n::text(QStringLiteral("audio.presets")));
  list_->setModel(model_);
  static_cast<QVBoxLayout *>(body->layout())->addWidget(list_, 1);
  // Keeps the rest at the top while there is no list.
  static_cast<QVBoxLayout *>(body->layout())->addStretch(0);
  const auto ownRow = [this](int row) { return isOwn(model_->card(row).id); };
  connect(list_, &EqPresetCardView::chosen, this, &EqPresetPage::choose);
  connect(list_, &EqPresetCardView::favoriteToggled, this, [this](int row) { toggleFavorite(model_->card(row).id); });
  connect(list_, &EqPresetCardView::menuRequested, this, &EqPresetPage::openMenu);
  connect(list_, &EqPresetCardView::renameRequested, this, [this, ownRow](int row) {
    if (ownRow(row)) startEditing(Editing::Rename, row);
  });
  connect(list_, &EqPresetCardView::deleteRequested, this, [this, ownRow](int row) {
    if (ownRow(row)) startEditing(Editing::Delete, row);
  });
}

// Lies over the end of the list, so nothing moves when it comes and goes.
void EqPresetPage::buildToast() {
  toast_ = new QFrame(this);
  toast_->setObjectName(QStringLiteral("eq-preset-toast"));
  auto *row = new QHBoxLayout(toast_);
  row->setContentsMargins(18, 9, 10, 9);
  row->setSpacing(16);
  toastText_ = textLabel(toast_, "eq-preset-toast-text");
  toastText_->setProperty(dalinira::i18n::kSkipRetranslationProperty, true);
  undoButton_ = button(toast_, "eq-preset-undo", QStringLiteral("eq.undo"), "secondary");
  row->addWidget(toastText_);
  row->addWidget(undoButton_);
  toast_->hide();
  connect(undoButton_, &QPushButton::clicked, this, &EqPresetPage::undo);
  toastTimer_.setInterval(kToastMs);
  connect(&toastTimer_, &QTimer::timeout, this, [this] {
    // Not while somebody is about to press the button.
    if (!toast_->underMouse() && !undoButton_->hasFocus()) hideToast();
  });
}

// --- The sound --------------------------------------------------------------

void EqPresetPage::choose(int row) {
  const EqPresetCard &card = model_->card(row);
  apply({card.id, card.name, {}, card.bands});
}

void EqPresetPage::apply(const EqPreset &preset) {
  if (!controller_ || preset.id == used_.id) return;
  undo_ = {used_.id, controller_->equalizerBands(), -1, {}, {}};
  changingSound_ = true;
  useEqPreset(*store_, *controller_, preset.id, preset.bands);
  changingSound_ = false;
  refreshUsed();
  showToast();
}

void EqPresetPage::chooseMeasurement(int model, const QString &oldId, int index) {
  const EqPreset preset = headphones_->presets.at(index);
  if (preset.id == oldId && preset.id == used_.id) return;
  chosenMeasurement_.insert(model, index);
  apply(preset);
  undo_.model = model;
  if (store_->favorites().contains(oldId) && store_->replaceFavorite(oldId, preset.id)) {
    undo_.oldFavorite = oldId;
    undo_.newFavorite = preset.id;
  }
  refreshCards(Scroll::Keep);  // the row now shows this measurement
}

void EqPresetPage::undo() {
  if (!controller_) return;
  const auto before = std::exchange(undo_, {});
  hideToast();
  if (before.model >= 0) chosenMeasurement_.remove(before.model);
  changingSound_ = true;
  useEqPreset(*store_, *controller_, before.id, before.bands);
  changingSound_ = false;
  refreshUsed();
  if (!before.newFavorite.isEmpty()) store_->replaceFavorite(before.newFavorite, before.oldFavorite);
  if (before.model >= 0) refreshCards(Scroll::Keep);
}

void EqPresetPage::soundChanged() {
  if (changingSound_ || !controller_) return;
  // The equalizer was moved somewhere else: there is nothing to undo here.
  const bool moved = controller_->equalizerBands() != used_.bands;
  refreshUsed();
  if (!moved) return;
  hideToast();
  // A headphone's row shows the measurement in use.
  if (isHeadphone(used_.id) && model_->rowOf(used_.id) < 0) refreshCards(Scroll::Keep);
}

// --- The screen -------------------------------------------------------------

bool EqPresetPage::searching() const { return !search_->text().trimmed().isEmpty(); }

void EqPresetPage::setFilter(Filter filter) {
  filter_ = filter;
  filterButtons_[int(filter)]->setChecked(true);
  finishEditing(false);
  setBrand({});
  refreshCards(Scroll::ToUsed);
  refreshUsed();
}

void EqPresetPage::chooseFilter(Filter filter) {
  QSettings().setValue(filterKey(), filterNames().at(int(filter)));
  setFilter(filter);
}

void EqPresetPage::refreshCards(Scroll scroll) {
  // Only the music presets are there without reading the headphone files.
  const auto &favorites = store_->favorites();
  if (filter_ == Filter::All || filter_ == Filter::Headphones ||
      (filter_ == Filter::Favorites && std::any_of(favorites.cbegin(), favorites.cend(), isHeadphone)))
    loadHeadphones();

  const QString current = list_->currentIndex().isValid() ? model_->card(list_->currentIndex().row()).id : QString();
  const int currentRow = list_->currentIndex().row(), place = list_->verticalScrollBar()->value();
  QVector<EqPresetCard> cards = this->cards();

  QString explanation;
  if (cards.isEmpty()) {
    const bool wantsHeadphones = filter_ == Filter::All || filter_ == Filter::Headphones;
    if (filter_ == Filter::Favorites && !searching()) explanation = QStringLiteral("eq.favorites_empty");
    else if (wantsHeadphones && !headphones_) explanation = QStringLiteral("eq.loading");
    else if (filter_ == Filter::Headphones && headphones_->models.isEmpty()) explanation = QStringLiteral("eq.headphones_missing");
    else explanation = QStringLiteral("eq.no_results");
    explanation = I18n::text(explanation);
  }
  filterButtons_[int(Filter::Favorites)]->setText(
      I18n::text(QStringLiteral("eq.filter_favorites")).arg(store_->favoritePresets().size()));
  brands_->setVisible(filter_ == Filter::Headphones && headphones_);
  results_->setVisible(searching() && !cards.isEmpty());
  results_->setText(I18n::text(QStringLiteral("eq.results")).arg(cards.size()));
  empty_->setText(explanation);
  empty_->setVisible(!explanation.isEmpty());
  list_->setVisible(!cards.isEmpty());
  // Without the list the space goes below, not between the parts above it.
  auto *bodyLayout = static_cast<QVBoxLayout *>(list_->parentWidget()->layout());
  bodyLayout->setStretch(bodyLayout->count() - 1, cards.isEmpty() ? 1 : 0);
  model_->setCards(std::move(cards));
  model_->setSelectedId(used_.id);

  const int used = model_->rowOf(used_.id);
  if (scroll == Scroll::Keep) {
    int row = model_->rowOf(current);
    if (row < 0) row = std::min(currentRow, model_->rowCount() - 1);
    if (row >= 0) list_->setCurrentIndex(model_->index(row));
    list_->doItemsLayout();  // the new rows' height, before going back to it
    list_->verticalScrollBar()->setValue(place);
    return;
  }
  if (model_->rowCount() > 0) list_->setCurrentIndex(model_->index(std::max(0, used)));
  // The list may get its size only now.
  layout()->activate();
  list_->doItemsLayout();
  if (used >= 0) list_->scrollTo(model_->index(used), QAbstractItemView::PositionAtCenter);
  else list_->scrollToTop();
}

void EqPresetPage::refreshUsed() {
  if (controller_) used_ = usedEqPreset(*store_, *controller_);
  model_->setSelectedId(used_.id);
  usedText_->setText(I18n::text(QStringLiteral("eq.used")).arg(used_.name));
}

// The one in use, else the one picked here, else the favourite, else the
// preferred source.
int EqPresetPage::shownMeasurement(int model) const {
  const EqHeadphoneModel &headphone = headphones_->models.at(model);
  for (const int index : headphone.measurements)
    if (headphones_->presets.at(index).id == used_.id) return index;
  if (chosenMeasurement_.contains(model)) return chosenMeasurement_.value(model);
  for (const int index : headphone.measurements)
    if (store_->favorites().contains(headphones_->presets.at(index).id)) return index;
  return headphone.measurements.first();
}

EqPresetCard EqPresetPage::headphoneCard(int model, int index) const {
  const EqHeadphoneModel &headphone = headphones_->models.at(model);
  const EqPreset &preset = headphones_->presets.at(index);
  const QStringList labels = EqPresetRepository::measurementLabels(*headphones_, headphone);
  return {preset.id, headphone.name, {}, preset.bands, labels.value(headphone.measurements.indexOf(index)),
          headphone.measurements.size() > 1, store_->favorites().contains(preset.id)};
}

QVector<EqPresetCard> EqPresetPage::cards() const {
  QStringList words;
  for (const QString &word : search_->text().split(QLatin1Char(' '), Qt::SkipEmptyParts)) words.append(compact(word));
  const auto matches = [&words](const QString &key) {
    return std::all_of(words.cbegin(), words.cend(), [&](const QString &word) { return !word.isEmpty() && key.contains(word); });
  };
  QVector<EqPresetCard> cards;
  const auto add = [&](const EqPreset &preset) {
    if (!matches(compact(preset.name))) return;
    const bool favorite = store_->favorites().contains(preset.id);
    if (const int model = modelOf_.value(preset.id, -1); model >= 0) {
      for (const int index : headphones_->models.at(model).measurements)
        if (headphones_->presets.at(index).id == preset.id) cards.append(headphoneCard(model, index));
    } else if (isHeadphone(preset.id)) {
      cards.append({preset.id, preset.name, {}, preset.bands, EqPresetRepository::measurementSource(preset), false, favorite});
    } else {
      const bool own = isOwn(preset.id);
      cards.append({preset.id, preset.name, preset.description, preset.bands, {}, own, favorite});
    }
  };
  if (filter_ == Filter::Favorites) {
    for (const EqPreset &preset : store_->favoritePresets()) add(preset);
    return cards;
  }
  if (filter_ != Filter::Headphones) {
    for (const EqPreset &preset : store_->music()) add(preset);
  }
  if (filter_ == Filter::All) {
    for (const EqPreset &preset : store_->own()) add(preset);
  }
  if (filter_ == Filter::Music || !headphones_) return cards;
  for (int model = 0; model < headphones_->models.size(); ++model) {
    if (!brand_.isEmpty() && brandOf(headphones_->models.at(model).name) != brand_) continue;
    if (matches(searchKeys_.at(model))) cards.append(headphoneCard(model, shownMeasurement(model)));
  }
  return cards;
}

void EqPresetPage::loadHeadphones() {
  if (headphones_ || headphoneLoad_.isRunning()) return;
  // Some 1800 files: read on another thread. The page may be closed before
  // they are; the promise then keeps the result until the work is done.
  using Result = std::shared_ptr<const EqHeadphones>;
  auto promise = std::make_shared<QPromise<Result>>();
  promise->start();
  headphoneLoad_.setFuture(promise->future());
  QThreadPool::globalInstance()->start([promise, path = EqPresetRepository::bundledPath()] {
    promise->addResult(Result(std::make_shared<EqHeadphones>(EqPresetRepository::headphones(path))));
    promise->finish();
  });
}

void EqPresetPage::headphonesArrived() {
  headphones_ = headphoneLoad_.result();
  searchKeys_.clear();
  for (int model = 0; model < headphones_->models.size(); ++model) {
    searchKeys_.append(compact(headphones_->models.at(model).name));
    for (const int index : headphones_->models.at(model).measurements) modelOf_.insert(headphones_->presets.at(index).id, model);
  }
  createBrandButtons();
  // To the headphone in use, unless the user is already somewhere else.
  const bool waiting = model_->rowOf(used_.id) < 0 && list_->verticalScrollBar()->value() == 0;
  refreshCards(waiting ? Scroll::ToUsed : Scroll::Keep);
}

void EqPresetPage::createBrandButtons() {
  QHash<QString, int> counts;
  for (const EqHeadphoneModel &model : headphones_->models) ++counts[brandOf(model.name)];
  QStringList names;
  for (auto it = counts.cbegin(); it != counts.cend(); ++it)
    if (it.value() >= kFewestModelsForButton) names.append(it.key());
  std::sort(names.begin(), names.end(), [&](const QString &a, const QString &b) {
    return counts[a] != counts[b] ? counts[a] > counts[b] : a.compare(b, Qt::CaseInsensitive) < 0;
  });
  for (const QString &name : std::as_const(names)) {
    auto *brand = new QPushButton(name, brands_);
    brand->setObjectName(QStringLiteral("eq-preset-brand"));
    brand->setProperty("look", QStringLiteral("brand"));
    brand->setProperty(dalinira::i18n::kSkipRetranslationProperty, true);
    brand->setCheckable(true);
    brand->setCursor(Qt::PointingHandCursor);
    brands_->layout()->addWidget(brand);
    connect(brand, &QPushButton::clicked, this, [this, name](bool on) {
      {
        const QSignalBlocker blocker(search_);
        search_->clear();
      }
      setBrand(on ? name : QString());
      refreshCards(Scroll::ToUsed);
    });
  }
}

void EqPresetPage::setBrand(const QString &brand) {
  brand_ = brand;
  for (QPushButton *each : brands_->findChildren<QPushButton *>()) each->setChecked(each->text() == brand);
}

void EqPresetPage::toggleFavorite(const QString &id) {
  error_->setVisible(!store_->setFavorite(id, !store_->favorites().contains(id)));
}

void EqPresetPage::openMenu(int row, const QPoint &globalPosition) {
  const EqPresetCard card = model_->card(row);
  auto *menu = new QMenu(this);
  menu->setObjectName(QStringLiteral("eq-preset-menu"));
  connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
  QAction *favorite = menu->addAction(I18n::text(card.favorite ? QStringLiteral("eq.remove_favorite") : QStringLiteral("eq.add_favorite")));
  favorite->setData(QStringLiteral("favorite"));
  connect(favorite, &QAction::triggered, this, [this, id = card.id] { toggleFavorite(id); });
  if (isOwn(card.id)) {
    QAction *rename = menu->addAction(I18n::text(QStringLiteral("eq.rename")));
    rename->setData(QStringLiteral("rename"));
    QAction *remove = menu->addAction(I18n::text(QStringLiteral("common.delete")));
    remove->setData(QStringLiteral("delete"));
    connect(rename, &QAction::triggered, this, [this, id = card.id] { startEditing(Editing::Rename, model_->rowOf(id)); });
    connect(remove, &QAction::triggered, this, [this, id = card.id] { startEditing(Editing::Delete, model_->rowOf(id)); });
  } else if (const int model = modelOf_.value(card.id, -1); model >= 0 && card.hasMenu) {
    menu->addSection(I18n::text(QStringLiteral("eq.measurement_source")));
    const EqHeadphoneModel &headphone = headphones_->models.at(model);
    const QStringList labels = EqPresetRepository::measurementLabels(*headphones_, headphone);
    auto *group = new QActionGroup(menu);
    for (int i = 0; i < labels.size(); ++i) {
      const int index = headphone.measurements.at(i);
      const QString id = headphones_->presets.at(index).id;
      QAction *action = menu->addAction(labels.at(i));
      action->setData(id);
      action->setCheckable(true);
      action->setChecked(id == card.id);
      group->addAction(action);
      connect(action, &QAction::triggered, this, [this, model, old = card.id, index] { chooseMeasurement(model, old, index); });
    }
  }
  menu->popup(globalPosition);
}

void EqPresetPage::showToast() {
  toast_->show();
  toast_->raise();
  placeToast();
  toastTimer_.start();
  QAccessibleEvent event(toast_, QAccessible::Alert);
  QAccessible::updateAccessibility(&event);
}

void EqPresetPage::hideToast() {
  toastTimer_.stop();
  if (undoButton_->hasFocus()) list_->setFocus();
  toast_->hide();
}

void EqPresetPage::placeToast() {
  if (toast_->isHidden()) return;
  const QString text = I18n::text(QStringLiteral("eq.applied")).arg(used_.name);
  toastText_->ensurePolished();
  toastText_->setText(toastText_->fontMetrics().elidedText(text, Qt::ElideMiddle, std::max(60, width() - 110 - undoButton_->sizeHint().width())));
  toast_->setAccessibleName(text);
  toast_->adjustSize();
  toast_->move((width() - toast_->width()) / 2, height() - toast_->height() - 18);
}

void EqPresetPage::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  placeToast();
}

// --- Own presets ------------------------------------------------------------

void EqPresetPage::startEditing(Editing what, int row) {
  if (what != Editing::Save && row < 0) return;
  editing_ = what;
  const bool naming = what != Editing::Delete;
  editedId_ = what == Editing::Save ? QString() : model_->card(row).id;
  const QString name = what == Editing::Save ? QString() : model_->card(row).name;
  editorText_->setText(I18n::text(QStringLiteral("eq.delete_question")).arg(name));
  editorText_->setVisible(!naming);
  nameEdit_->setVisible(naming);
  nameEdit_->setText(name);
  editorConfirm_->setText(I18n::text(naming ? QStringLiteral("common.save") : QStringLiteral("common.delete")));
  editorConfirm_->setEnabled(!naming || !name.isEmpty());
  error_->hide();
  editor_->show();
  if (naming) {
    nameEdit_->setFocus();
    nameEdit_->selectAll();
  } else {
    editorConfirm_->setFocus();
  }
}

void EqPresetPage::finishEditing(bool accepted) {
  const Editing what = editing_;
  if (what == Editing::None) return;
  QString added;
  if (accepted) {
    bool done = false;
    if (what == Editing::Save && controller_) {
      added = store_->add(nameEdit_->text(), controller_->equalizerBands());
      done = !added.isEmpty();
    } else if (what == Editing::Rename) {
      done = store_->rename(editedId_, nameEdit_->text());
    } else if (what == Editing::Delete) {
      done = store_->remove(editedId_);
    }
    if (!done) {
      error_->show();
      return;
    }
  }
  editing_ = Editing::None;
  editor_->hide();
  error_->hide();
  if (!added.isEmpty()) {
    // What is heard now has a name; show it among the favourites.
    useEqPreset(*store_, *controller_, added, controller_->equalizerBands());
    {
      const QSignalBlocker blocker(search_);
      search_->clear();
    }
    chooseFilter(Filter::Favorites);
  }
  if (list_->isVisible()) list_->setFocus();
  else saveCurrent_->setFocus();
}
