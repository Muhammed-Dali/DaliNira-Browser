#pragma once

#include "notes/notes_store.h"

#include <QFrame>
#include <QHash>
#include <QPointer>

#include <memory>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class QToolButton;
class QVBoxLayout;

namespace dalinira::notes {

// The notes column beside the page: "This site" and "General", search, delete
// with undo, export. It exists only while it is open (BrowserWindow makes and
// deletes it) and is plain Qt, never part of a page.
class NotesPanel final : public QFrame {
  Q_OBJECT

 public:
  enum class Section { Site, General };
  // Kept: the profile's notes. The others say what happens to what is written.
  enum class Privacy { Kept, PrivateWindow, TorTab };

  explicit NotesPanel(QWidget *parent = nullptr);
  ~NotesPanel() override;

  // The notes to show and the page's site ("" where a page has none).
  void setContext(std::shared_ptr<NotesStore> store, Privacy privacy, const QString &site);
  void setSection(Section section);
  Section section() const { return section_; }
  NotesStore *store() const { return store_.get(); }
  // An empty note at the top, ready to type in.
  void addNote();
  bool exportTo(const QString &path);
  void focusFirst();

 signals:
  void closeRequested();

 protected:
  void keyPressEvent(QKeyEvent *event) override;
  void changeEvent(QEvent *event) override;

 private:
  void retranslateUi();
  void applyTheme();
  void rebuild();
  void updateState();
  QWidget *createCard(const Note &note, bool withSite);
  void exportInteractively();
  bool canAdd() const;

  std::shared_ptr<NotesStore> store_;
  Privacy privacy_ = Privacy::Kept;
  QString site_;
  Section section_ = Section::Site;
  bool themed_ = false;
  bool applyingTheme_ = false;

  QLabel *title_ = nullptr;
  QToolButton *exportButton_ = nullptr;
  QToolButton *closeButton_ = nullptr;
  QLabel *privacyLabel_ = nullptr;
  QPushButton *siteButton_ = nullptr;
  QPushButton *generalButton_ = nullptr;
  QLabel *siteLabel_ = nullptr;
  QLineEdit *search_ = nullptr;
  QPushButton *addButton_ = nullptr;
  QScrollArea *scroll_ = nullptr;
  QWidget *list_ = nullptr;
  QVBoxLayout *listLayout_ = nullptr;
  QLabel *emptyLabel_ = nullptr;
  QWidget *undoRow_ = nullptr;
  QLabel *undoLabel_ = nullptr;
  QPushButton *undoButton_ = nullptr;
  QLabel *errorLabel_ = nullptr;
  QLabel *passwordLabel_ = nullptr;
  QHash<QString, QPointer<QPlainTextEdit>> editors_;
};

}  // namespace dalinira::notes
