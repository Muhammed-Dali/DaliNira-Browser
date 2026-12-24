#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QUrl>

#include <memory>

namespace dalinira::notes {

struct Note {
  QString id;
  QString site;  // NotesStore::siteKey(); empty: a general note
  QString text;
  qint64 createdMs = 0;
  qint64 updatedMs = 0;
};

// Plain-text notes, kept only on this computer. A store with a file writes it
// by itself shortly after each change (one JSON file, readable by the user
// alone); a store without one lives in memory only (private windows, Tor
// tabs). Neither pages nor extensions have any way to it: no message to the
// engine carries notes or says that there are any.
class NotesStore final : public QObject {
  Q_OBJECT

 public:
  // Empty `filePath`: memory only.
  explicit NotesStore(const QString &filePath, QObject *parent = nullptr);
  ~NotesStore() override;

  // The one store of a file, shared by the open panels and gone with the last.
  static std::shared_ptr<NotesStore> shared(const QString &filePath);
  // The site a page belongs to ("github.com"); empty: not a web page.
  static QString siteKey(const QUrl &page);

  bool isPersistent() const { return !filePath_.isEmpty(); }
  bool isEmpty() const { return notes_.isEmpty(); }
  // Newest first.
  QList<Note> notesFor(const QString &site) const;
  // Every note whose text or site has all of the words, newest first.
  QList<Note> search(const QString &query) const;

  QString add(const QString &site, const QString &text = {});
  void setText(const QString &id, const QString &text);
  void remove(const QString &id);
  // The notes removed since the store was opened, the last one first.
  bool canUndoRemove() const { return !removed_.isEmpty(); }
  QString undoRemove();

  QString exportText(const QString &generalTitle) const;

  // Writes what is not written yet. False: the file could not be written (or
  // read, and is left alone); the notes stay in memory.
  bool flush();
  bool hasError() const { return failed_; }

 signals:
  void textChanged(const QString &id);
  void listChanged();
  void errorChanged(bool failed);

 private:
  void load();
  void touch();
  void setFailed(bool failed);

  QString filePath_;
  QList<Note> notes_;
  QList<Note> removed_;
  QTimer saveTimer_;
  bool dirty_ = false;
  bool readOnly_ = false;  // the file is there but is not ours to replace
  bool failed_ = false;
};

}  // namespace dalinira::notes
