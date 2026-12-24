#include "notes/notes_store.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>

#include <algorithm>

namespace dalinira::notes {

namespace {
constexpr int kVersion = 1;
constexpr int kSaveDelayMs = 400;

bool blank(const Note &note) { return note.text.trimmed().isEmpty(); }

QList<Note> newestFirst(QList<Note> notes) {
  std::stable_sort(notes.begin(), notes.end(), [](const Note &a, const Note &b) { return a.createdMs > b.createdMs; });
  return notes;
}
}  // namespace

NotesStore::NotesStore(const QString &filePath, QObject *parent) : QObject(parent), filePath_(filePath) {
  saveTimer_.setSingleShot(true);
  saveTimer_.setInterval(kSaveDelayMs);
  connect(&saveTimer_, &QTimer::timeout, this, &NotesStore::flush);
  if (isPersistent()) load();
}

NotesStore::~NotesStore() { flush(); }

std::shared_ptr<NotesStore> NotesStore::shared(const QString &filePath) {
  static QHash<QString, std::weak_ptr<NotesStore>> open;
  if (auto store = open.value(filePath).lock()) return store;
  auto store = std::make_shared<NotesStore>(filePath);
  open.insert(filePath, store);
  return store;
}

QString NotesStore::siteKey(const QUrl &page) {
  if (page.scheme() != QLatin1String("http") && page.scheme() != QLatin1String("https")) return {};
  QString host = page.host(QUrl::FullyDecoded).toLower();
  if (host.isEmpty()) return {};
  if (host.startsWith(QLatin1String("www."))) host.remove(0, 4);
  return page.port() > 0 ? QStringLiteral("%1:%2").arg(host).arg(page.port()) : host;
}

QList<Note> NotesStore::notesFor(const QString &site) const {
  QList<Note> found;
  for (const Note &note : notes_)
    if (note.site == site) found.append(note);
  return newestFirst(found);
}

QList<Note> NotesStore::search(const QString &query) const {
  const QStringList words = query.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
  QList<Note> found;
  for (const Note &note : notes_) {
    const bool all = std::all_of(words.cbegin(), words.cend(), [&note](const QString &word) {
      return note.text.contains(word, Qt::CaseInsensitive) || note.site.contains(word, Qt::CaseInsensitive);
    });
    if (all && !words.isEmpty()) found.append(note);
  }
  return newestFirst(found);
}

QString NotesStore::add(const QString &site, const QString &text) {
  Note note;
  note.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  note.site = site;
  note.text = text;
  note.createdMs = note.updatedMs = QDateTime::currentMSecsSinceEpoch();
  // Two notes of the same millisecond keep their order.
  for (const Note &other : std::as_const(notes_)) note.createdMs = std::max(note.createdMs, other.createdMs + 1);
  notes_.append(note);
  touch();
  emit listChanged();
  return note.id;
}

void NotesStore::setText(const QString &id, const QString &text) {
  for (Note &note : notes_) {
    if (note.id != id || note.text == text) continue;
    note.text = text;
    note.updatedMs = QDateTime::currentMSecsSinceEpoch();
    touch();
    emit textChanged(id);
    return;
  }
}

void NotesStore::remove(const QString &id) {
  for (qsizetype i = 0; i < notes_.size(); ++i) {
    if (notes_[i].id != id) continue;
    const Note note = notes_.takeAt(i);
    if (!blank(note)) removed_.append(note);
    touch();
    emit listChanged();
    return;
  }
}

QString NotesStore::undoRemove() {
  if (removed_.isEmpty()) return {};
  const Note note = removed_.takeLast();
  notes_.append(note);
  touch();
  emit listChanged();
  return note.id;
}

QString NotesStore::exportText(const QString &generalTitle) const {
  QStringList sites;
  for (const Note &note : notes_)
    if (!blank(note) && !sites.contains(note.site)) sites.append(note.site);
  sites.sort();  // the general notes ("") come first
  QString text;
  for (const QString &site : std::as_const(sites)) {
    text += QStringLiteral("== %1 ==\n\n").arg(site.isEmpty() ? generalTitle : site);
    for (const Note &note : notesFor(site)) {
      if (blank(note)) continue;
      const auto when = QDateTime::fromMSecsSinceEpoch(note.updatedMs);
      text += QStringLiteral("[%1]\n%2\n\n").arg(when.toString(QStringLiteral("yyyy-MM-dd HH:mm")), note.text.trimmed());
    }
  }
  return text;
}

void NotesStore::load() {
  QFile file(filePath_);
  if (!file.exists()) return;
  if (!file.open(QIODevice::ReadOnly)) {
    readOnly_ = failed_ = true;
    return;
  }
  const QByteArray raw = file.readAll();
  file.close();
  const QJsonObject root = QJsonDocument::fromJson(raw).object();
  if (root.value(QStringLiteral("version")).toInt() > kVersion) {
    readOnly_ = failed_ = true;  // written by a newer DaliNira
    return;
  }
  if (!root.value(QStringLiteral("notes")).isArray()) {
    // Damaged: kept beside the new file, never overwritten.
    if (!raw.trimmed().isEmpty() &&
        !QFile::copy(filePath_, filePath_ + QStringLiteral(".damaged-%1").arg(QDateTime::currentMSecsSinceEpoch())))
      readOnly_ = failed_ = true;
    return;
  }
  for (const QJsonValue &value : root.value(QStringLiteral("notes")).toArray()) {
    const QJsonObject entry = value.toObject();
    Note note;
    note.id = entry.value(QStringLiteral("id")).toString();
    note.site = entry.value(QStringLiteral("site")).toString();
    note.text = entry.value(QStringLiteral("text")).toString();
    note.createdMs = qint64(entry.value(QStringLiteral("created")).toDouble());
    note.updatedMs = qint64(entry.value(QStringLiteral("updated")).toDouble());
    if (note.id.isEmpty()) note.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!blank(note)) notes_.append(note);
  }
}

void NotesStore::touch() {
  if (!isPersistent()) return;
  dirty_ = true;
  // Not restarted: a long, steady typing is written all along.
  if (!saveTimer_.isActive()) saveTimer_.start();
}

bool NotesStore::flush() {
  saveTimer_.stop();
  if (!dirty_ || !isPersistent()) return !failed_;
  if (readOnly_) {
    setFailed(true);
    return false;
  }
  QJsonArray list;
  for (const Note &note : std::as_const(notes_))
    if (!blank(note))
      list.append(QJsonObject{{QStringLiteral("id"), note.id},
                              {QStringLiteral("site"), note.site},
                              {QStringLiteral("text"), note.text},
                              {QStringLiteral("created"), double(note.createdMs)},
                              {QStringLiteral("updated"), double(note.updatedMs)}});
  // Nothing was ever kept: no file.
  if (list.isEmpty() && !QFileInfo::exists(filePath_)) {
    dirty_ = false;
    return true;
  }
  const QByteArray data =
      QJsonDocument(QJsonObject{{QStringLiteral("version"), kVersion}, {QStringLiteral("notes"), list}}).toJson();
  QSaveFile file(filePath_);
  const bool written = file.open(QIODevice::WriteOnly) &&
                       file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) &&
                       file.write(data) == data.size() && file.commit();
  if (written) dirty_ = false;
  setFailed(!written);
  return written;
}

void NotesStore::setFailed(bool failed) {
  if (failed_ == failed) return;
  failed_ = failed;
  emit errorChanged(failed);
}

}  // namespace dalinira::notes
