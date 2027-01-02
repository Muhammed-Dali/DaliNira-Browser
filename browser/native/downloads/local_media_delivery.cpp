#include "local_media_delivery.h"

#include "i18n/i18n.h"
#include "local_media_player_page.h"
#include "local_media_source.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QSet>
#include <QTcpSocket>
#include <QTimer>
#include <QUuid>

#include <algorithm>
#include <memory>
#include <utility>

namespace {
QSet<QUrl> activePlayers;
}

LocalMediaDelivery::LocalMediaDelivery(QObject *parent) : QTcpServer(parent) {
  setMaxPendingConnections(16);
  connect(this, &QTcpServer::newConnection, this, &LocalMediaDelivery::acceptClient);
  // (The lengths of a long list arrive one by one.)
  changeTimer_.setSingleShot(true);
  changeTimer_.setInterval(300);
  connect(&changeTimer_, &QTimer::timeout, this, &LocalMediaDelivery::touch);
  playlist_.changed = [this] {
    if (currentId_ && !playlist_.find(currentId_)) {
      delete current_;
      currentId_ = 0;
    }
    if (!changeTimer_.isActive()) changeTimer_.start();
  };
  playlist_.added = [this](quint32 first, const LocalMediaPlaylist::Found &found) {
    using dalinira::i18n::I18n;
    QStringList parts;
    if (found.skipped > 0) parts << I18n::text(QStringLiteral("media_player.skipped")).arg(found.skipped);
    if (found.left > 0)
      parts << I18n::text(QStringLiteral("media_player.list_full")).arg(LocalMediaPlaylist::kMaxItems).arg(found.left);
    if (parts.isEmpty() && found.media.isEmpty()) parts << I18n::text(QStringLiteral("media_player.nothing_found"));
    if (!parts.isEmpty()) say(parts.join(QLatin1Char(' ')));
    if (first) {
      startId_ = first;
      startNow_ = false;
      startVersion_ = version_ + 1;
    }
    touch();
  };
}

LocalMediaDelivery::~LocalMediaDelivery() {
  playlist_.changed = nullptr;
  activePlayers.remove(url_);
}

bool LocalMediaDelivery::ownsPlayerUrl(const QUrl &url) { return activePlayers.contains(url.adjusted(QUrl::RemoveFragment)); }

bool LocalMediaDelivery::start() {
  if (!listen(QHostAddress::LocalHost, 0)) return false;
  token_ = QUuid::createUuid().toString(QUuid::Id128).toLatin1();
  url_ = QUrl(QStringLiteral("http://127.0.0.1:%1/%2/player").arg(serverPort()).arg(QString::fromLatin1(token_)));
  html_ = LocalMediaPlayerPage::html().toUtf8();
  activePlayers.insert(url_);
  return true;
}

quint32 LocalMediaDelivery::playNow(const LocalMediaOpenRequest &request) {
  if (request.playerKind == LocalMediaPlayerKind::External ||
      !LocalMediaRouting::isSafeDownloadedFile(request.path, request.allowedRoot)) return 0;
  const QString path = QFileInfo(request.path).canonicalFilePath();
  quint32 id = 0;
  for (const LocalMediaItem &item : playlist_.items())
    if (!id && QFileInfo(item.request.path).canonicalFilePath() == path) id = item.id;
  if (!id) id = playlist_.append(request);
  if (!id) {
    say(dalinira::i18n::I18n::text(QStringLiteral("media_player.list_full")).arg(LocalMediaPlaylist::kMaxItems).arg(1));
    return 0;
  }
  startId_ = id;
  startNow_ = true;
  startVersion_ = version_ + 1;
  touch();
  return id;
}

void LocalMediaDelivery::add(const LocalMediaOpenRequest &request) {
  LocalMediaPlaylist::Found found;
  const quint32 id = LocalMediaRouting::isSafeDownloadedFile(request.path, request.allowedRoot) ? playlist_.append(request) : 0;
  if (id) found.media.append(request);
  else found.left = 1;
  playlist_.added(id, found);
}

QByteArray LocalMediaDelivery::artwork(bool *pending) const {
  *pending = false;
  return current_ ? current_->artwork(pending) : QByteArray();
}

bool LocalMediaDelivery::select(quint32 id) {
  const LocalMediaItem *item = playlist_.find(id);
  if (!item) return false;
  delete current_;  // with its ffmpeg and its connections
  currentId_ = 0;
  auto *source = new LocalMediaSource(this);
  if (!source->open(item->request)) {
    delete source;
    playlist_.setFailed(id, true);
    return false;
  }
  current_ = source;
  currentId_ = id;
  source->extractArtwork();
  return true;
}

void LocalMediaDelivery::say(const QString &text) {
  message_ = text;
  messageVersion_ = version_ + 1;
  touch();
}

void LocalMediaDelivery::downloadsChanged() {
  ++downloadsVersion_;
  touch();
}

void LocalMediaDelivery::barsChanged() {
  ++barsVersion_;
  touch();
}

void LocalMediaDelivery::setDropping(bool on) {
  dropping_ = on;
  touch();
}

void LocalMediaDelivery::touch() {
  ++version_;
  answerWaiting();
}

QByteArray LocalMediaDelivery::state() const {
  QJsonArray items;
  for (const LocalMediaItem &item : playlist_.items()) {
    const QFileInfo file(item.request.path);
    QJsonObject shown{{"id", qint64(item.id)},
                      {"title", item.request.title.trimmed().isEmpty() ? file.completeBaseName() : item.request.title},
                      {"file", file.fileName()},
                      {"video", item.request.playerKind == LocalMediaPlayerKind::Video},
                      {"seconds", std::max(0.0, item.seconds)}};
    if (item.failed) shown.insert("failed", true);
    items.append(shown);
  }
  QJsonObject all{{"version", qint64(version_)}, {"items", items}, {"current", qint64(currentId_)},
                  {"adding", playlist_.isAdding()}, {"dropping", dropping_}, {"downloads", qint64(downloadsVersion_)},
                  {"bars", qint64(barsVersion_)}};
  if (startId_) all.insert("start", QJsonObject{{"id", qint64(startId_)}, {"now", startNow_}, {"serial", qint64(startVersion_)}});
  if (!message_.isEmpty()) all.insert("message", QJsonObject{{"text", message_}, {"serial", qint64(messageVersion_)}});
  return QJsonDocument(all).toJson(QJsonDocument::Compact);
}

namespace {
void sendJson(QTcpSocket *socket, const QByteArray &body) {
  socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nCross-Origin-Resource-Policy: same-origin\r\nContent-Type: application/json\r\nContent-Length: " +
                QByteArray::number(body.size()) + "\r\n\r\n" + body);
  socket->disconnectFromHost();
}
}  // namespace

void LocalMediaDelivery::answerWaiting() {
  if (waiting_.isEmpty()) return;
  const QByteArray body = state();
  for (const QPointer<QTcpSocket> &socket : std::exchange(waiting_, {}))
    if (socket) sendJson(socket, body);
}

void LocalMediaDelivery::acceptClient() {
  while (hasPendingConnections()) {
    auto *socket = nextPendingConnection();
    if (findChildren<QTcpSocket *>(QString{}, Qt::FindDirectChildrenOnly).size() > 40) {
      socket->abort(); socket->deleteLater(); continue;
    }
    socket->setReadBufferSize(16385);
    auto header = std::make_shared<QByteArray>();
    connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    QTimer::singleShot(10000, socket, [socket] { if (!socket->property("answered").toBool()) socket->disconnectFromHost(); });
    connect(socket, &QTcpSocket::readyRead, socket, [this, socket, header] {
      if (socket->property("answered").toBool()) return;
      *header += socket->readAll();
      if (header->size() > 16384) { socket->disconnectFromHost(); return; }
      if (!header->contains("\r\n\r\n")) return;
      socket->setProperty("answered", true);
      const auto lines = header->split('\n');
      const auto request = lines.first().trimmed().split(' ');
      const auto finish = [socket](int status, const QByteArray &body = {}) {
        socket->write("HTTP/1.1 " + QByteArray::number(status) + " Response\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
        socket->disconnectFromHost();
      };
      if (request.size() != 3) { finish(400); return; }
      QHash<QByteArray, QByteArray> fields;
      for (qsizetype i = 1; i < lines.size(); ++i) {
        const int colon = lines[i].indexOf(':');
        if (colon > 0) {
          const auto key = lines[i].left(colon).trimmed().toLower();
          if (fields.contains(key)) { finish(400); return; }
          fields.insert(key, lines[i].mid(colon + 1).trimmed());
        }
      }
      const QByteArray host = "127.0.0.1:" + QByteArray::number(serverPort());
      const QByteArray origin = "http://" + host;
      if (fields.value("host") != host ||
          (fields.contains("origin") && fields.value("origin") != origin) ||
          fields.value("sec-fetch-site") == "cross-site") { finish(403); return; }
      const QByteArray prefix = '/' + token_ + '/';
      if (!request[1].startsWith(prefix)) { finish(request[0] == "GET" || request[0] == "HEAD" ? 404 : 405); return; }
      answer(socket, request[0], request[1].mid(prefix.size()), fields);
    });
  }
}

void LocalMediaDelivery::answer(QTcpSocket *socket, const QByteArray &method, const QByteArray &name,
                                const QHash<QByteArray, QByteArray> &fields) {
  const auto finish = [socket](int status, const QByteArray &body = {}) {
    socket->write("HTTP/1.1 " + QByteArray::number(status) + " Response\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
    socket->disconnectFromHost();
  };
  // A number of the list at the end of `name`, 0 for anything else.
  const auto numberAfter = [](const QByteArray &name, const char *start) -> quint32 {
    if (!name.startsWith(start)) return 0;
    const QByteArray digits = name.mid(qsizetype(qstrlen(start)));
    if (digits.isEmpty() || digits.size() > 9 || digits.startsWith('0') ||
        !std::all_of(digits.cbegin(), digits.cend(), [](char c) { return c >= '0' && c <= '9'; })) return 0;
    return digits.toUInt();
  };
  // What may open a window runs after this handler: a desktop's file dialog
  // turns the event loop while it opens, and the answered socket, whose signal
  // is being handled here, would be deleted meanwhile.
  const auto later = [this](std::function<void()> act) {
    QMetaObject::invokeMethod(qApp, [self = QPointer<LocalMediaDelivery>(this), act = std::move(act)] {
      if (self) act();
    }, Qt::QueuedConnection);
  };
  if (method == "POST") {
    // Not a simple request: another page cannot send it.
    if (fields.value("x-dalinira-player") != "1") { finish(405); return; }
    if (name.startsWith("fullscreen/")) {
      const QByteArray mode = name.mid(11);
      if (!fullscreenRequested || (mode != "on" && mode != "off" && mode != "state")) { finish(403); return; }
      finish(200, fullscreenRequested(mode == "state" ? -1 : mode == "on" ? 1 : 0) ? "1" : "0");
      return;
    }
    if (name == "effects") {
      finish(204);
      later([this] { if (audioEffectsRequested) audioEffectsRequested(); });
      return;
    }
    if (name == "external") {
      finish(current_ ? 204 : 404);
      later([this] { if (current_) current_->openExternally(); });
      return;
    }
    if (name == "add/files" || name == "add/folder") {
      finish(204);
      later([this, folder = name.endsWith("folder")] { if (filesRequested) filesRequested(folder); });
      return;
    }
    if (name == "clear") {
      finish(204);
      playlist_.clear();
      return;
    }
    if (name.startsWith("bars/")) {
      finish(barsChosen && barsChosen(QString::fromLatin1(name.mid(5))) ? 204 : 404);
      return;
    }
    if (const quint32 id = numberAfter(name, "play/")) {
      if (!select(id)) { finish(playlist_.find(id) ? 409 : 404); return; }
      const auto opened = [this, id, finish] {
        finish(200, playlist_.find(id)->request.playerKind == LocalMediaPlayerKind::Video ? "video" : "audio");
      };
      const LocalMediaItem *item = playlist_.find(id);
      if (item->request.playerKind != LocalMediaPlayerKind::Video || item->seconds >= 0) { opened(); return; }
      // A song may be in a video's container: looked at before it is shown.
      connect(current_, &QObject::destroyed, socket, [socket] { socket->abort(); });
      current_->readFacts([this, id, opened, client = QPointer<QTcpSocket>(socket)](double seconds, bool song) {
        playlist_.learn(id, seconds, song);
        if (client && playlist_.find(id)) opened();
      });
      return;
    }
    if (const quint32 id = numberAfter(name, "remove/")) { finish(playlist_.remove(id) ? 204 : 404); return; }
    for (const bool failed : {true, false}) {
      const quint32 id = numberAfter(name, failed ? "failed/" : "works/");
      if (!id) continue;
      finish(playlist_.find(id) ? 204 : 404);
      playlist_.setFailed(id, failed);
      return;
    }
    for (const bool play : {true, false}) {
      const quint32 id = numberAfter(name, play ? "downloads/play/" : "downloads/add/");
      if (!id) continue;
      finish(204);
      later([this, id, play] { if (downloadChosen) downloadChosen(int(id), play); });
      return;
    }
    finish(404);
    return;
  }
  if (method != "GET" && method != "HEAD") { finish(405); return; }
  if (name == "player") {
    socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\nCross-Origin-Resource-Policy: same-origin\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " + QByteArray::number(html_.size()) + "\r\n\r\n");
    if (method == "GET") socket->write(html_);
    socket->disconnectFromHost();
    return;
  }
  if (name == "audio-ready") { finish(audioReady && audioReady() ? 204 : 202); return; }
  if (name.startsWith("state?v=") && method == "GET") {
    const quint64 known = name.mid(8).toULongLong();
    // The page has seen it.
    if (startId_ && known >= startVersion_) startId_ = 0;
    if (known != version_) { sendJson(socket, state()); return; }
    waiting_.append(socket);
    // (Before the engine gives up on it.)
    QTimer::singleShot(240000, socket, [this, socket] {
      if (waiting_.removeAll(socket) > 0) sendJson(socket, state());
    });
    return;
  }
  if (name == "downloads") { sendJson(socket, QJsonDocument(downloads ? downloads() : QJsonArray()).toJson(QJsonDocument::Compact)); return; }
  if (name == "bars") {
    QJsonObject look = barsLook ? barsLook() : QJsonObject();
    look.insert("available", current_ && current_->hasLevels());
    sendJson(socket, QJsonDocument(look).toJson(QJsonDocument::Compact));
    return;
  }
  if (name == "bars/live") {
    if (method != "GET" || !barsLive || !barsLive(socket)) finish(404);
    return;
  }
  // i/7/media: something of the file that plays.
  const qsizetype slash = name.startsWith("i/") ? name.indexOf('/', 2) : -1;
  const quint32 id = slash > 0 ? numberAfter(name.left(slash), "i/") : 0;
  if (!id || id != currentId_ || !current_ || !current_->answer(socket, method, name.mid(slash + 1), fields)) finish(404);
}
