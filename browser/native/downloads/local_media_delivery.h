#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QPointer>
#include <QTcpServer>
#include <QTimer>
#include <QUrl>

#include <functional>

#include "local_media_playlist.h"
#include "local_media_routing.h"

class LocalMediaSource;
class QTcpSocket;

// The Media Player's page and its list, under one unguessable address of this
// computer. The page knows the files by their number in the list only: never
// a path, and there is no address that takes one. At any moment one file is
// served, the one that plays, examined again when it is opened; every other
// number is refused. No directory or file URL API.
class LocalMediaDelivery final : public QTcpServer {
 public:
  explicit LocalMediaDelivery(QObject *parent = nullptr);
  ~LocalMediaDelivery() override;
  static bool ownsPlayerUrl(const QUrl &url);
  // Serves the page, with an empty list.
  bool start();
  QUrl playerUrl() const { return url_; }

  LocalMediaPlaylist &playlist() { return playlist_; }
  // Plays the file now: the one in the list, or added at its end. Its number,
  // 0 when it is refused.
  quint32 playNow(const LocalMediaOpenRequest &request);
  // Adds it at the end; it plays only when nothing else does.
  void add(const LocalMediaOpenRequest &request);
  // Opens the file with this number for the page, in place of the last one.
  bool select(quint32 id);
  quint32 currentId() const { return currentId_; }
  // The cover of the file that is open (LocalMediaSource::artwork).
  QByteArray artwork(bool *pending) const;
  // A short message in the page.
  void say(const QString &text);
  void downloadsChanged();
  // The look of the bars, other than by the page's own choice.
  void barsChanged();
  // Files are being dragged over the page.
  void setDropping(bool on);

  std::function<void()> audioEffectsRequested;
  std::function<bool(int)> fullscreenRequested;
  std::function<bool()> audioReady;
  std::function<void(bool folder)> filesRequested;
  // The finished downloads (id, title, meta), and the user's choice of
  // one: play it, or only add it.
  std::function<QJsonArray()> downloads;
  std::function<void(int id, bool play)> downloadChosen;
  // The live bars: what they look like now (AudioSpectrumWidget::playerLook()
  // with "shown", "style" and "live"), and a choice: "on", "off" or
  // "style/led"; false when there is no such choice.
  std::function<QJsonObject()> barsLook;
  std::function<bool(const QString &choice)> barsChosen;
  // Answers with the sound after the effects, as it is played, until the
  // connection ends; false, and no answer, without such sound.
  std::function<bool(QTcpSocket *socket)> barsLive;

 private:
  void acceptClient();
  void answer(QTcpSocket *socket, const QByteArray &method, const QByteArray &name,
              const QHash<QByteArray, QByteArray> &fields);
  // The list as the page shows it.
  QByteArray state() const;
  void touch();
  void answerWaiting();

  LocalMediaPlaylist playlist_;
  QPointer<LocalMediaSource> current_;
  quint32 currentId_ = 0;
  // The page waits with one request for the next change.
  quint64 version_ = 1;
  QList<QPointer<QTcpSocket>> waiting_;
  QTimer changeTimer_;
  // A file that is to be played: at once, or only when nothing plays.
  quint32 startId_ = 0;
  bool startNow_ = false;
  quint64 startVersion_ = 0;
  bool dropping_ = false;
  QString message_;
  quint64 messageVersion_ = 0, downloadsVersion_ = 1, barsVersion_ = 1;
  QByteArray token_, html_;
  QUrl url_;
};
