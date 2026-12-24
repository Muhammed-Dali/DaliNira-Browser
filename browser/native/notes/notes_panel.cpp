#include "notes/notes_panel.h"

#include "core/browser_icons.h"
#include "i18n/i18n.h"
#include "i18n/language_manager.h"
#include "layout/browser_layout.h"

#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextDocument>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

using dalinira::i18n::I18n;

namespace dalinira::notes {

namespace {
constexpr int kPanelWidth = 300;
constexpr int kMinEditorHeight = 62;
constexpr int kMaxEditorHeight = 320;

// A plain text field as tall as its text; a long one scrolls.
class NoteEdit final : public QPlainTextEdit {
 public:
  explicit NoteEdit(QWidget *parent) : QPlainTextEdit(parent) {
    setObjectName(QStringLiteral("noteText"));
    setTabChangesFocus(true);
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(document(), &QTextDocument::contentsChanged, this, &NoteEdit::fit);
  }

 protected:
  void resizeEvent(QResizeEvent *event) override {
    QPlainTextEdit::resizeEvent(event);
    if (event->oldSize().width() != event->size().width()) fit();
  }

 private:
  void fit() {
    // QPlainTextDocumentLayout counts lines, not pixels.
    int lines = 0;
    for (QTextBlock block = document()->begin(); block.isValid() && lines < 100; block = block.next())
      lines += std::max(1, block.layout() ? block.layout()->lineCount() : 1);
    const int wanted = lines * fontMetrics().lineSpacing() + int(2 * document()->documentMargin()) + 8;
    const int height = std::clamp(wanted, kMinEditorHeight, kMaxEditorHeight);
    if (height != minimumHeight() || height != maximumHeight()) setFixedHeight(height);
  }
};
}  // namespace

NotesPanel::NotesPanel(QWidget *parent) : QFrame(parent) {
  setObjectName(QStringLiteral("notesPanel"));
  setFixedWidth(kPanelWidth);
  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(12, 10, 12, 10);
  root->setSpacing(8);

  auto *header = new QHBoxLayout;
  header->setSpacing(2);
  title_ = new QLabel(this);
  title_->setObjectName(QStringLiteral("notesTitle"));
  header->addWidget(title_, 1);
  exportButton_ = new QToolButton(this);
  exportButton_->setObjectName(QStringLiteral("notesExport"));
  header->addWidget(exportButton_);
  closeButton_ = new QToolButton(this);
  closeButton_->setObjectName(QStringLiteral("notesClose"));
  header->addWidget(closeButton_);
  for (QToolButton *button : {exportButton_, closeButton_}) {
    button->setAutoRaise(true);
    button->setFixedSize(28, 28);
    button->setCursor(Qt::PointingHandCursor);
  }
  root->addLayout(header);

  const auto label = [this](const char *name) {
    auto *created = new QLabel(this);
    created->setObjectName(QLatin1String(name));
    created->setTextFormat(Qt::PlainText);
    created->setWordWrap(true);
    return created;
  };
  privacyLabel_ = label("notesPrivacy");
  root->addWidget(privacyLabel_);

  auto *sections = new QHBoxLayout;
  sections->setSpacing(6);
  siteButton_ = new QPushButton(this);
  siteButton_->setObjectName(QStringLiteral("notesSite"));
  generalButton_ = new QPushButton(this);
  generalButton_->setObjectName(QStringLiteral("notesGeneral"));
  for (QPushButton *button : {siteButton_, generalButton_}) {
    button->setCheckable(true);
    button->setAutoExclusive(true);
    button->setCursor(Qt::PointingHandCursor);
    sections->addWidget(button, 1);
  }
  root->addLayout(sections);
  siteLabel_ = label("notesSiteName");
  root->addWidget(siteLabel_);

  search_ = new QLineEdit(this);
  search_->setObjectName(QStringLiteral("notesSearch"));
  search_->setClearButtonEnabled(true);
  root->addWidget(search_);
  addButton_ = new QPushButton(this);
  addButton_->setObjectName(QStringLiteral("notesAdd"));
  addButton_->setCursor(Qt::PointingHandCursor);
  root->addWidget(addButton_);

  scroll_ = new QScrollArea(this);
  scroll_->setObjectName(QStringLiteral("notesScroll"));
  scroll_->setWidgetResizable(true);
  scroll_->setFrameShape(QFrame::NoFrame);
  scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  list_ = new QWidget;
  list_->setObjectName(QStringLiteral("notesList"));
  listLayout_ = new QVBoxLayout(list_);
  listLayout_->setContentsMargins(0, 0, 0, 0);
  listLayout_->setSpacing(8);
  emptyLabel_ = label("notesEmpty");
  listLayout_->addWidget(emptyLabel_);
  listLayout_->addStretch(1);
  scroll_->setWidget(list_);
  root->addWidget(scroll_, 1);

  undoRow_ = new QWidget(this);
  auto *undo = new QHBoxLayout(undoRow_);
  undo->setContentsMargins(0, 0, 0, 0);
  undoLabel_ = new QLabel(undoRow_);
  undoLabel_->setObjectName(QStringLiteral("notesUndoText"));
  undo->addWidget(undoLabel_, 1);
  undoButton_ = new QPushButton(undoRow_);
  undoButton_->setObjectName(QStringLiteral("notesUndo"));
  undoButton_->setCursor(Qt::PointingHandCursor);
  undo->addWidget(undoButton_);
  root->addWidget(undoRow_);
  errorLabel_ = label("notesError");
  root->addWidget(errorLabel_);
  passwordLabel_ = label("notesPasswordHint");
  root->addWidget(passwordLabel_);

  connect(closeButton_, &QToolButton::clicked, this, &NotesPanel::closeRequested);
  connect(exportButton_, &QToolButton::clicked, this, &NotesPanel::exportInteractively);
  connect(siteButton_, &QPushButton::clicked, this, [this] { setSection(Section::Site); });
  connect(generalButton_, &QPushButton::clicked, this, [this] { setSection(Section::General); });
  connect(search_, &QLineEdit::textChanged, this, [this] { rebuild(); });
  connect(addButton_, &QPushButton::clicked, this, &NotesPanel::addNote);
  connect(undoButton_, &QPushButton::clicked, this, [this] {
    if (!store_) return;
    const QString id = store_->undoRemove();
    if (auto *editor = editors_.value(id).data()) scroll_->ensureWidgetVisible(editor);
  });
  connect(&dalinira::i18n::LanguageManager::instance(), &dalinira::i18n::LanguageManager::languageChanged, this,
          &NotesPanel::retranslateUi);
  applyTheme();
  themed_ = true;
  retranslateUi();
}

NotesPanel::~NotesPanel() {
  if (store_) store_->flush();
}

void NotesPanel::setContext(std::shared_ptr<NotesStore> store, Privacy privacy, const QString &site) {
  if (store == store_ && privacy == privacy_ && site == site_) return;
  const bool otherStore = store != store_;
  const bool otherList = otherStore || (section_ == Section::Site && search_->text().trimmed().isEmpty());
  if (otherStore) {
    if (store_) {
      store_->flush();
      store_->disconnect(this);
    }
    store_ = std::move(store);
    search_->clear();
    if (store_) {
      connect(store_.get(), &NotesStore::listChanged, this, &NotesPanel::rebuild);
      connect(store_.get(), &NotesStore::errorChanged, this, &NotesPanel::updateState);
      // Written in another window's panel.
      connect(store_.get(), &NotesStore::textChanged, this, [this](const QString &id) {
        auto *editor = editors_.value(id).data();
        if (!editor || editor->hasFocus()) return;
        for (const Note &note : store_->notesFor(editor->property("noteSite").toString()))
          if (note.id == id && note.text != editor->toPlainText()) editor->setPlainText(note.text);
      });
    }
  }
  privacy_ = privacy;
  site_ = site;
  retranslateUi();
  if (otherList) rebuild();
}

void NotesPanel::setSection(Section section) {
  section_ = section;
  if (search_->text().isEmpty()) rebuild();
  else search_->clear();
}

bool NotesPanel::canAdd() const { return store_ && (section_ == Section::General || !site_.isEmpty()); }

void NotesPanel::addNote() {
  if (!canAdd()) return;
  search_->clear();
  const QString site = section_ == Section::Site ? site_ : QString();
  // One empty note at a time.
  QString id;
  for (const Note &note : store_->notesFor(site))
    if (note.text.trimmed().isEmpty()) id = note.id;
  if (id.isEmpty()) id = store_->add(site);
  if (auto *editor = editors_.value(id).data()) {
    editor->setFocus(Qt::OtherFocusReason);
    scroll_->ensureWidgetVisible(editor);
  }
}

void NotesPanel::focusFirst() {
  if (!editors_.isEmpty() && listLayout_->count() > 2) {
    if (auto *editor = listLayout_->itemAt(1)->widget()->findChild<QPlainTextEdit *>()) {
      editor->setFocus(Qt::OtherFocusReason);
      editor->moveCursor(QTextCursor::End);
      return;
    }
  }
  if (canAdd()) addButton_->setFocus(Qt::OtherFocusReason);
  else generalButton_->setFocus(Qt::OtherFocusReason);
}

QWidget *NotesPanel::createCard(const Note &note, bool withSite) {
  auto *card = new QFrame(list_);
  card->setObjectName(QStringLiteral("noteCard"));
  auto *layout = new QVBoxLayout(card);
  layout->setContentsMargins(8, 6, 6, 4);
  layout->setSpacing(2);
  auto *editor = new NoteEdit(card);
  editor->setPlaceholderText(I18n::text(QStringLiteral("notes.placeholder")));
  editor->setAccessibleName(I18n::text(QStringLiteral("notes.placeholder")));
  editor->setProperty("noteSite", note.site);
  editor->setPlainText(note.text);
  layout->addWidget(editor);
  auto *footer = new QHBoxLayout;
  auto *where = new QLabel(card);
  where->setObjectName(QStringLiteral("noteWhere"));
  where->setTextFormat(Qt::PlainText);
  if (withSite) {
    const QString name = note.site.isEmpty() ? I18n::text(QStringLiteral("notes.general")) : note.site;
    where->setText(where->fontMetrics().elidedText(name, Qt::ElideMiddle, 190));
    where->setToolTip(name);
  }
  footer->addWidget(where, 1);
  auto *remove = new QToolButton(card);
  remove->setObjectName(QStringLiteral("noteDelete"));
  remove->setAutoRaise(true);
  remove->setCursor(Qt::PointingHandCursor);
  remove->setIcon(BrowserIcons::icon(BrowserIcon::Trash));
  remove->setToolTip(I18n::text(QStringLiteral("notes.delete")));
  remove->setAccessibleName(remove->toolTip());
  footer->addWidget(remove);
  layout->addLayout(footer);
  const QString id = note.id;
  connect(editor, &QPlainTextEdit::textChanged, this, [this, editor, id] {
    if (store_) store_->setText(id, editor->toPlainText());
  });
  connect(remove, &QToolButton::clicked, this, [this, id] {
    if (store_) store_->remove(id);
  });
  editors_.insert(id, editor);
  return card;
}

void NotesPanel::rebuild() {
  // The note being written keeps its place, cursor and focus.
  QString focused;
  int cursor = 0;
  for (auto it = editors_.cbegin(); it != editors_.cend(); ++it)
    if (it.value() && it.value()->hasFocus()) {
      focused = it.key();
      cursor = it.value()->textCursor().position();
    }
  const int scrolled = scroll_->verticalScrollBar()->value();
  editors_.clear();
  while (listLayout_->count() > 2) {
    QLayoutItem *item = listLayout_->takeAt(1);
    // Later: this may run from the card's own delete button.
    if (QWidget *card = item->widget()) {
      card->disconnect(this);
      for (QObject *child : card->findChildren<QObject *>()) child->disconnect(this);
      card->hide();
      card->deleteLater();
    }
    delete item;
  }
  const QString query = search_->text().trimmed();
  QList<Note> shown;
  if (store_) {
    if (!query.isEmpty()) shown = store_->search(query);
    else if (section_ == Section::General || !site_.isEmpty())
      shown = store_->notesFor(section_ == Section::Site ? site_ : QString());
  }
  for (const Note &note : std::as_const(shown)) {
    QWidget *card = createCard(note, !query.isEmpty());
    listLayout_->insertWidget(listLayout_->count() - 1, card);
    card->show();  // now, not with the next event: it may take the focus
  }
  scroll_->verticalScrollBar()->setValue(scrolled);
  if (auto *editor = editors_.value(focused).data()) {
    QTextCursor place = editor->textCursor();
    place.setPosition(std::min(cursor, int(editor->toPlainText().size())));
    editor->setTextCursor(place);
    editor->setFocus(Qt::OtherFocusReason);
  }
  updateState();
}

void NotesPanel::updateState() {
  const bool searching = !search_->text().trimmed().isEmpty();
  siteButton_->setChecked(section_ == Section::Site);
  generalButton_->setChecked(section_ == Section::General);
  siteLabel_->setVisible(section_ == Section::Site && !searching && !site_.isEmpty());
  addButton_->setVisible(!searching);
  addButton_->setEnabled(canAdd());
  emptyLabel_->setVisible(editors_.isEmpty());
  emptyLabel_->setText(I18n::text(searching                                          ? QStringLiteral("notes.no_results")
                                  : section_ == Section::Site && site_.isEmpty() ? QStringLiteral("notes.no_site")
                                                                                  : QStringLiteral("notes.empty")));
  privacyLabel_->setVisible(privacy_ != Privacy::Kept);
  // Only kept notes are written anywhere, a file included.
  exportButton_->setVisible(privacy_ == Privacy::Kept);
  exportButton_->setEnabled(store_ && !store_->isEmpty());
  undoRow_->setVisible(store_ && store_->canUndoRemove());
  errorLabel_->setVisible(store_ && store_->hasError());
}

void NotesPanel::retranslateUi() {
  title_->setText(I18n::text(QStringLiteral("notes.title")));
  const auto name = [](QToolButton *button, const QString &text) {
    button->setToolTip(text);
    button->setAccessibleName(text);
  };
  name(exportButton_, I18n::text(QStringLiteral("notes.export")));
  name(closeButton_, I18n::text(QStringLiteral("notes.close")));
  siteButton_->setText(I18n::text(QStringLiteral("notes.this_site")));
  generalButton_->setText(I18n::text(QStringLiteral("notes.general")));
  search_->setPlaceholderText(I18n::text(QStringLiteral("notes.search")));
  search_->setAccessibleName(search_->placeholderText());
  addButton_->setText(I18n::text(QStringLiteral("notes.add")));
  undoLabel_->setText(I18n::text(QStringLiteral("notes.deleted")));
  undoButton_->setText(I18n::text(QStringLiteral("notes.undo")));
  errorLabel_->setText(I18n::text(QStringLiteral("notes.save_failed")));
  passwordLabel_->setText(I18n::text(QStringLiteral("notes.no_passwords")));
  privacyLabel_->setText(privacy_ == Privacy::TorTab ? I18n::text(QStringLiteral("notes.tor_not_kept"))
                                                     : I18n::text(QStringLiteral("notes.private_not_kept")));
  siteLabel_->setText(siteLabel_->fontMetrics().elidedText(site_, Qt::ElideMiddle, kPanelWidth - 30));
  siteLabel_->setToolTip(site_);
  for (const auto &editor : std::as_const(editors_)) {
    if (!editor) continue;
    editor->setPlaceholderText(I18n::text(QStringLiteral("notes.placeholder")));
    editor->setAccessibleName(editor->placeholderText());
    if (auto *remove = editor->parentWidget()->findChild<QToolButton *>())
      name(remove, I18n::text(QStringLiteral("notes.delete")));
  }
  updateState();
}

bool NotesPanel::exportTo(const QString &path) {
  if (!store_ || privacy_ != Privacy::Kept || path.isEmpty()) return false;
  const QByteArray text = store_->exportText(I18n::text(QStringLiteral("notes.general"))).toUtf8();
  QSaveFile file(path);
  return file.open(QIODevice::WriteOnly) && file.write(text) == text.size() && file.commit();
}

void NotesPanel::exportInteractively() {
  const QPointer<NotesPanel> guard(this);
  const QString path = QFileDialog::getSaveFileName(
      window(), I18n::text(QStringLiteral("notes.export")),
      QDir::homePath() + QLatin1Char('/') + I18n::text(QStringLiteral("notes.export_name")) + QStringLiteral(".txt"),
      I18n::text(QStringLiteral("notes.text_files")) + QStringLiteral(" (*.txt)"));
  if (!guard || path.isEmpty()) return;
  if (exportTo(path)) return;
  errorLabel_->setText(I18n::text(QStringLiteral("notes.save_failed")));
  errorLabel_->show();
}

void NotesPanel::keyPressEvent(QKeyEvent *event) {
  if (event->key() == Qt::Key_Escape) {
    if (!search_->text().isEmpty()) search_->clear();
    else emit closeRequested();
    event->accept();
    return;
  }
  QFrame::keyPressEvent(event);
}

void NotesPanel::changeEvent(QEvent *event) {
  QFrame::changeEvent(event);
  if (themed_ && !applyingTheme_ &&
      (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange))
    applyTheme();
}

void NotesPanel::applyTheme() {
  applyingTheme_ = true;
  const bool light = dalinira::layout::applicationUsesLightTheme();
  const QString back = light ? QStringLiteral("#f8fafc") : QStringLiteral("#141c25");
  const QString card = light ? QStringLiteral("#ffffff") : QStringLiteral("#1c2733");
  const QString line = light ? QStringLiteral("#cbd5e1") : QStringLiteral("#33404d");
  const QString text = light ? QStringLiteral("#17212b") : QStringLiteral("#e8eef5");
  const QString soft = light ? QStringLiteral("#526274") : QStringLiteral("#9fb0c2");
  const QString accent = light ? QStringLiteral("#1873d1") : QStringLiteral("#58a6c7");
  const QString accentText = light ? QStringLiteral("#ffffff") : QStringLiteral("#0b1620");
  const QString warn = light ? QStringLiteral("#b45309") : QStringLiteral("#fbbf24");
  const QString sheet = QStringLiteral(
      "#notesPanel { background: %1; border: none; border-left: 1px solid %3; }"
      "#notesPanel QLabel { color: %4; background: transparent; border: none; font-size: 12px; }"
      "#notesPanel #notesTitle { font-size: 15px; font-weight: 700; }"
      "#notesPanel #notesSiteName, #notesPanel #noteWhere, #notesPanel #notesEmpty, #notesPanel #notesPasswordHint"
      " { color: %5; }"
      "#notesPanel #notesPrivacy, #notesPanel #notesError { color: %8; font-weight: 600; }"
      "#notesPanel QPushButton { color: %4; background: %2; border: 1px solid %3; border-radius: 7px;"
      " padding: 6px 8px; font-size: 12px; }"
      "#notesPanel QPushButton:hover, #notesPanel QPushButton:focus { border-color: %6; }"
      "#notesPanel QPushButton:checked { background: %6; color: %7; border-color: %6; font-weight: 600; }"
      "#notesPanel QPushButton:disabled { color: %5; }"
      "#notesPanel QToolButton { background: transparent; border: none; border-radius: 6px; }"
      "#notesPanel QToolButton:hover, #notesPanel QToolButton:focus { background: %3; }"
      "#notesPanel QLineEdit { color: %4; background: %2; border: 1px solid %3; border-radius: 7px;"
      " padding: 5px 8px; font-size: 12px; }"
      "#notesPanel QLineEdit:focus { border-color: %6; }"
      "#notesPanel QScrollArea, #notesPanel #notesList { background: transparent; border: none; }"
      "#notesPanel #noteCard { background: %2; border: 1px solid %3; border-radius: 9px; }"
      "#notesPanel QPlainTextEdit { color: %4; background: transparent; border: none; font-size: 13px;"
      " selection-background-color: %6; selection-color: %7; }").arg(back, card, line, text, soft, accent, accentText, warn);
  if (styleSheet() != sheet) setStyleSheet(sheet);
  const QColor ink(soft), strong(text);
  exportButton_->setIcon(BrowserIcons::tintedIcon(BrowserIcon::Save, ink, strong, ink));
  closeButton_->setIcon(BrowserIcons::tintedIcon(BrowserIcon::Close, ink, strong, ink));
  applyingTheme_ = false;
}

}  // namespace dalinira::notes
