#pragma once
#include <QTcpServer>
#include <QFile>
#include <QPointer>
#include <QProcess>
#include <QStringList>
#include <QUrl>
#include <functional>
#include "local_media_routing.h"

class QTcpSocket;

// One capability URL serves one already validated download. No directory or file URL API.
// What the engine cannot play is converted by the installed ffmpeg while it
// plays: piped straight to the player, nothing is written to disk. Seeking
// starts it again at the new place.
class LocalMediaDelivery final : public QTcpServer {
 public:
  explicit LocalMediaDelivery(QObject *parent = nullptr);
  ~LocalMediaDelivery() override;
  static bool ownsPlayerUrl(const QUrl &url);
  bool open(const LocalMediaOpenRequest &request, bool embeddedFullscreen = false);
  QUrl playerUrl() const;
  std::function<void()> audioEffectsRequested;
  std::function<bool(int)> fullscreenRequested;
  std::function<bool()> audioReady;
 private:
  void acceptClient();
  void extractArtwork();
  // Options in front of the input that confine ffmpeg/ffprobe to this file;
  // empty for a type without a known demuxer.
  QStringList confinedInput() const;
  // Runs one bounded helper; `done` gets its output, empty when it failed.
  void runHelper(const QString &program, const QStringList &arguments, std::function<void(const QByteArray &)> done);
  void probe();
  void streamConverted(QTcpSocket *socket, double from);
  void sendKeyframe(QTcpSocket *socket, double at);
  QFile media_;
  QString allowedRoot_;
  QByteArray token_, mime_, html_, artwork_;
  bool artworkPending_ = false;
  bool video_ = false;  // the player shows a picture
  // probe(): empty while it runs, else the JSON answer for the page.
  bool probed_ = false, convertible_ = false;
  QByteArray conversion_;
  bool hasPicture_ = false, hasSound_ = false, copyPicture_ = false, copySound_ = false, aacSound_ = false, x264_ = false;
  double startTime_ = 0, duration_ = 0;
  QPointer<QProcess> converter_;
  QUrl url_;
};
