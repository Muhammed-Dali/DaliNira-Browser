#pragma once

#include <QByteArray>
#include <QFile>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QStringList>

#include <functional>

#include "local_media_routing.h"

class QTcpSocket;

// The one file the player has open: its bytes, cover, bars and conversion.
// Deleting it closes the file, ends its ffmpeg and breaks off its answers.
// What the engine cannot play is converted by the installed ffmpeg while it
// plays: piped straight to the player, nothing is written to disk. Seeking
// starts it again at the new place.
class LocalMediaSource final : public QObject {
 public:
  using QObject::QObject;
  // Only an existing audio or video file inside its allowed folder.
  bool open(const LocalMediaOpenRequest &request);
  void extractArtwork();
  // Its picture (PNG), empty without one; `pending`: it is still looked for.
  QByteArray artwork(bool *pending) const { *pending = artworkPending_; return artwork_; }
  // The length in seconds, 0 when unknown; and whether it is a song although
  // it was taken for a video: sound with at most a cover, in a video's
  // container.
  void readFacts(std::function<void(double seconds, bool song)> done);
  // Whether bars can be read from it.
  bool hasLevels() const;
  void openExternally() const;
  // Answers a request for `name` ("media", "artwork", "levels?t=1.5", ...);
  // false, and no answer, for anything else.
  bool answer(QTcpSocket *socket, const QByteArray &method, const QByteArray &name,
              const QHash<QByteArray, QByteArray> &fields);

 private:
  // Options in front of the input that confine ffmpeg/ffprobe to this file;
  // empty for a type without a known demuxer.
  QStringList confinedInput() const;
  // Runs one bounded helper; `done` gets its output, empty when it failed.
  void runHelper(const QString &program, const QStringList &arguments, std::function<void(const QByteArray &)> done);
  void probe();
  void streamConverted(QTcpSocket *socket, double from);
  void sendKeyframe(QTcpSocket *socket, double at);
  void sendLevels(QTcpSocket *socket, double from);
  void sendFile(QTcpSocket *socket, const QByteArray &method, const QHash<QByteArray, QByteArray> &fields);

  QFile media_;
  QString allowedRoot_;
  QByteArray mime_, artwork_;
  bool artworkPending_ = false;
  bool video_ = false;  // the player shows a picture
  // probe(): empty while it runs, else the JSON answer for the page.
  bool probed_ = false, convertible_ = false;
  QByteArray conversion_;
  bool hasPicture_ = false, hasSound_ = false, copyPicture_ = false, copySound_ = false, aacSound_ = false, x264_ = false;
  double startTime_ = 0, duration_ = 0;
  QPointer<QProcess> converter_;
  QPointer<QProcess> levels_;
};
