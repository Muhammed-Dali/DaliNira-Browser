#include "local_media_source.h"

#include "download_desktop_actions.h"
#include "local_media_levels.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QTimer>
#include <QtEndian>

#include <memory>
#include <sys/socket.h>
#include <unistd.h>

namespace {
quint32 number32(const QByteArray &bytes, qsizetype at) {
  return at >= 0 && at + 4 <= bytes.size() ? qFromBigEndian<quint32>(bytes.constData() + at) : 0;
}

// A piped MP4 does not say how long it will be, and the engine treats such
// media as endless: no media keys, no speaker on the tab, no protection from
// tab sleep. Adds the length ("mehd") to the header at the start of `head`.
// False while the header is incomplete.
bool addLength(QByteArray &head, double seconds) {
  const auto boxAt = [&](qsizetype from, qsizetype end, const char *name) -> qsizetype {
    for (qsizetype at = from; at + 8 <= end;) {
      const quint32 size = number32(head, at);
      if (head.mid(at + 4, 4) == name) return at;
      if (size < 8) return -1;
      at += size;
    }
    return -1;
  };
  const qsizetype moov = boxAt(0, head.size(), "moov");
  if (moov < 0) return head.size() > 1024 * 1024;  // not what is expected: as it is
  const qsizetype end = moov + number32(head, moov);
  if (end > head.size()) return false;
  const qsizetype mvhd = boxAt(moov + 8, end, "mvhd"), mvex = boxAt(moov + 8, end, "mvex");
  const quint32 scale = mvhd < 0 || head.at(mvhd + 8) != 0 ? 0 : number32(head, mvhd + 20);
  if (mvex < 0 || !scale || boxAt(mvex + 8, mvex + number32(head, mvex), "mehd") >= 0) return true;
  QByteArray mehd(16, '\0');
  qToBigEndian<quint32>(16, mehd.data());
  mehd.replace(4, 4, "mehd");
  qToBigEndian<quint32>(quint32(qBound(0.0, seconds * scale, 4e9)), mehd.data() + 12);
  for (const qsizetype box : {moov, mvex}) qToBigEndian<quint32>(number32(head, box) + 16, head.data() + box);
  head.insert(mvex + 8, mehd);
  return true;
}
}  // namespace

bool LocalMediaSource::open(const LocalMediaOpenRequest &request) {
  if (request.playerKind == LocalMediaPlayerKind::External ||
      !LocalMediaRouting::isSafeDownloadedFile(request.path, request.allowedRoot)) return false;
  allowedRoot_ = request.allowedRoot;
  media_.setFileName(QFileInfo(request.path).canonicalFilePath());
  if (!media_.open(QIODevice::ReadOnly)) return false;
  mime_ = LocalMediaRouting::detectedMimeType(media_.fileName(), {}).toLatin1();
  video_ = request.playerKind == LocalMediaPlayerKind::Video;
  if (!mime_.startsWith("audio/") && !mime_.startsWith("video/") && mime_ != "application/ogg")
    mime_ = "application/octet-stream";
  return true;
}

bool LocalMediaSource::hasLevels() const {
  return !video_ && !confinedInput().isEmpty() && !QStandardPaths::findExecutable(QStringLiteral("ffmpeg")).isEmpty();
}

void LocalMediaSource::readFacts(std::function<void(double, bool)> done) {
  const QString ffprobe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
  const QStringList input = confinedInput();
  if (ffprobe.isEmpty() || input.isEmpty()) { done(0, false); return; }
  runHelper(ffprobe, QStringList{"-v", "error"} + input +
      QStringList{"-show_entries", "format=duration:stream=codec_type,codec_name,nb_frames:stream_disposition=attached_pic", "-of", "json"},
      [this, done](const QByteArray &output) {
    const QJsonObject found = QJsonDocument::fromJson(output).object();
    bool sound = false, moving = false;
    for (const QJsonValue &value : found.value("streams").toArray()) {
      const QJsonObject stream = value.toObject();
      const QString type = stream.value("codec_type").toString();
      if (type == QLatin1String("audio")) sound = true;
      // A cover: marked as one, a single picture, or in a format for pictures.
      else if (type == QLatin1String("video") && stream.value("disposition").toObject().value("attached_pic").toInt() == 0 &&
               stream.value("nb_frames").toString() != QLatin1String("1") &&
               !QStringList{"png", "bmp", "webp"}.contains(stream.value("codec_name").toString()))
        moving = true;
    }
    const bool song = video_ && sound && !moving;
    if (song) video_ = false;
    const double seconds = found.value("format").toObject().value("duration").toString().toDouble();
    done(seconds > 0 && seconds < 1e7 ? seconds : 0, song);
  });
}

void LocalMediaSource::openExternally() const {
  // Never run a downloaded program.
  const QString path = media_.fileName();
  const QStringList mediaExtensions{QStringLiteral("mp3"), QStringLiteral("wav"), QStringLiteral("flac"), QStringLiteral("ogg"), QStringLiteral("opus"), QStringLiteral("m4a"), QStringLiteral("aac"), QStringLiteral("webm"), QStringLiteral("mp4"), QStringLiteral("mkv"), QStringLiteral("mov"), QStringLiteral("avi"), QStringLiteral("ogv"), QStringLiteral("wma"), QStringLiteral("wmv"), QStringLiteral("mpeg"), QStringLiteral("mpg"), QStringLiteral("m4v"), QStringLiteral("m4b"), QStringLiteral("mka"), QStringLiteral("oga"), QStringLiteral("aif"), QStringLiteral("aiff"), QStringLiteral("flv"), QStringLiteral("ts"), QStringLiteral("m2ts"), QStringLiteral("mts"), QStringLiteral("3gp")};
  if (!QFileInfo(path).isExecutable() && mediaExtensions.contains(QFileInfo(path).suffix().toLower()) &&
      LocalMediaRouting::detectedMimeType(path, {}).toLatin1() == mime_ &&
      (mime_.startsWith("audio/") || mime_.startsWith("video/") || mime_ == "application/ogg"))
    DownloadDesktopActions::openFile(path, allowedRoot_);
}

bool LocalMediaSource::answer(QTcpSocket *socket, const QByteArray &method, const QByteArray &name,
                              const QHash<QByteArray, QByteArray> &fields) {
  const auto finish = [socket](int status, const QByteArray &body = {}) {
    socket->write("HTTP/1.1 " + QByteArray::number(status) + " Response\r\nConnection: close\r\nContent-Length: " +
                  QByteArray::number(body.size()) + "\r\n\r\n" + body);
    socket->disconnectFromHost();
  };
  // The next song: this one's address ends with it.
  connect(this, &QObject::destroyed, socket, [socket] { socket->abort(); });
  if (name == "artwork") {
    if (artwork_.isEmpty()) { finish(artworkPending_ ? 202 : 404); return true; }
    socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: image/png\r\nX-Content-Type-Options: nosniff\r\nCache-Control: no-store\r\nContent-Length: " + QByteArray::number(artwork_.size()) + "\r\n\r\n");
    if (method == "GET") socket->write(artwork_);
    socket->disconnectFromHost();
    return true;
  }
  if (name == "convert" && method == "GET") {
    probe();
    finish(conversion_.isEmpty() ? 202 : 200, conversion_);
    return true;
  }
  for (const QByteArray &wanted : {QByteArray("levels?t="), QByteArray("keyframe?t="), QByteArray("stream?t=")}) {
    if (!name.startsWith(wanted) || method != "GET") continue;
    bool ok = false;
    const double at = name.mid(wanted.size()).toDouble(&ok);
    if (!ok || !(at >= 0 && at < 1e7)) return false;
    if (wanted.startsWith("levels")) {
      if (video_ || confinedInput().isEmpty()) return false;
      sendLevels(socket, at);
      return true;
    }
    if ((!hasPicture_ && !hasSound_) || !convertible_) return false;
    if (wanted.startsWith("stream")) streamConverted(socket, at);
    else sendKeyframe(socket, at);
    return true;
  }
  if (name != "media") return false;
  sendFile(socket, method, fields);
  return true;
}

void LocalMediaSource::sendFile(QTcpSocket *socket, const QByteArray &method, const QHash<QByteArray, QByteArray> &fields) {
  const auto finish = [socket](int status) {
    socket->write("HTTP/1.1 " + QByteArray::number(status) + " Response\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
    socket->disconnectFromHost();
  };
  const qint64 size = media_.size();
  qint64 start = 0, end = size - 1;
  const bool partial = fields.contains("range");
  if (partial) {
    const auto match = QRegularExpression(QStringLiteral("^bytes=(\\d*)-(\\d*)$")).match(QString::fromLatin1(fields.value("range")));
    bool ok = false;
    if (!match.hasMatch() || (match.captured(1).isEmpty() && match.captured(2).isEmpty())) { finish(416); return; }
    if (match.captured(1).isEmpty()) {
      const qint64 suffix = match.captured(2).toLongLong(&ok);
      if (!ok || suffix <= 0) { finish(416); return; }
      start = qMax(qint64(0), size - suffix);
    } else {
      start = match.captured(1).toLongLong(&ok);
      if (!ok) { finish(416); return; }
      if (!match.captured(2).isEmpty()) {
        end = match.captured(2).toLongLong(&ok);
        if (!ok) { finish(416); return; }
        end = qMin(end, size - 1);
      }
    }
    if (start < 0 || start >= size || end < start) { finish(416); return; }
  }
  QByteArray response = partial ? "HTTP/1.1 206 Partial Content\r\n" : "HTTP/1.1 200 OK\r\n";
  response += "Connection: close\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\nCross-Origin-Resource-Policy: same-origin\r\nContent-Type: " + mime_ + "\r\nContent-Length: " + QByteArray::number(qMax(qint64(0), end - start + 1)) + "\r\nAccept-Ranges: bytes\r\n";
  if (partial) response += "Content-Range: bytes " + QByteArray::number(start) + '-' + QByteArray::number(end) + '/' + QByteArray::number(size) + "\r\n";
  socket->write(response + "\r\n");
  if (method == "HEAD") { socket->disconnectFromHost(); return; }
  // Bounded streaming, with a per-client offset into the already-open descriptor.
  auto offset = std::make_shared<qint64>(start);
  const auto pump = [this, socket, offset, end] {
    while (*offset <= end && socket->bytesToWrite() < 128 * 1024) {
      if (!media_.seek(*offset)) { socket->abort(); return; }
      const auto bytes = media_.read(qMin(qint64(64 * 1024), end - *offset + 1));
      if (bytes.isEmpty()) { socket->abort(); return; }
      socket->write(bytes); *offset += bytes.size();
    }
    if (*offset > end) socket->disconnectFromHost();
  };
  connect(socket, &QTcpSocket::bytesWritten, this, [pump](qint64) { pump(); });
  pump();
}

QStringList LocalMediaSource::confinedInput() const {
  // Force a recognized container demuxer: downloaded playlists must never
  // become an ffmpeg file/network traversal mechanism.
  static const QHash<QByteArray, QString> formats{{"audio/mpeg", "mp3"}, {"audio/mp3", "mp3"}, {"audio/mp2", "mp3"},
    {"video/mp4", "mov"}, {"audio/mp4", "mov"}, {"audio/x-m4a", "mov"}, {"audio/x-m4b", "mov"}, {"video/x-m4v", "mov"},
    {"video/quicktime", "mov"}, {"video/3gpp", "mov"}, {"video/3gpp2", "mov"}, {"audio/3gpp", "mov"},
    {"video/webm", "matroska"}, {"audio/webm", "matroska"}, {"video/x-matroska", "matroska"}, {"video/matroska", "matroska"},
    {"audio/x-matroska", "matroska"}, {"audio/matroska", "matroska"},
    {"audio/flac", "flac"}, {"audio/x-flac", "flac"}, {"audio/aac", "aac"}, {"audio/ac3", "ac3"},
    {"audio/wav", "wav"}, {"audio/x-wav", "wav"}, {"audio/vnd.wave", "wav"}, {"audio/x-aiff", "aiff"}, {"audio/aiff", "aiff"},
    {"audio/x-ms-wma", "asf"}, {"video/x-ms-wmv", "asf"}, {"video/vnd.avi", "avi"}, {"video/x-msvideo", "avi"},
    {"video/avi", "avi"}, {"video/x-flv", "flv"}, {"video/mpeg", "mpeg"}, {"video/mp2t", "mpegts"}, {"application/ogg", "ogg"}};
  const QString format = mime_.endsWith("ogg") ? QStringLiteral("ogg") : formats.value(mime_);
  if (format.isEmpty()) return {};
  QString input = media_.fileName();
#ifdef Q_OS_LINUX
  // Reopen the validated descriptor, rather than resolving a path again if a
  // download is renamed/replaced while the program starts.
  input = QStringLiteral("/proc/%1/fd/%2").arg(QCoreApplication::applicationPid()).arg(media_.handle());
#endif
  return {"-max_alloc", "67108864", "-max_pixels", "16777216", "-probesize", "2097152", "-analyzeduration", "2000000",
          "-protocol_whitelist", "file", "-f", format, "-i", input};
}

void LocalMediaSource::runHelper(const QString &program, const QStringList &arguments,
                                   std::function<void(const QByteArray &)> done) {
  auto *process = new QProcess(this);
  auto bytes = std::make_shared<QByteArray>();
  process->setStandardInputFile(QProcess::nullDevice());
  process->setStandardErrorFile(QProcess::nullDevice());
  connect(process, &QProcess::readyReadStandardOutput, this, [process, bytes] {
    *bytes += process->readAllStandardOutput();
    if (bytes->size() > 256 * 1024) { bytes->clear(); process->kill(); }
  });
  connect(process, &QProcess::errorOccurred, this, [process, done](QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart) return;  // else finished() follows
    process->deleteLater();
    done({});
  });
  connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
          [process, bytes, done](int code, QProcess::ExitStatus status) {
    process->deleteLater();
    done(code == 0 && status == QProcess::NormalExit ? *bytes : QByteArray());
  });
  QTimer::singleShot(8000, process, [process] { if (process->state() != QProcess::NotRunning) process->kill(); });
  process->start(program, arguments);
}

void LocalMediaSource::probe() {
  if (probed_) return;
  probed_ = true;
  const QString ffprobe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
  const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
  if (ffprobe.isEmpty() || ffmpeg.isEmpty()) { conversion_ = R"({"ok":false,"reason":"no-ffmpeg"})"; return; }
  const QStringList input = confinedInput();
  if (input.isEmpty()) { conversion_ = R"({"ok":false,"reason":"unsupported"})"; return; }
  runHelper(ffprobe, QStringList{"-v", "error"} + input +
      QStringList{"-show_entries", "format=duration,start_time:stream=codec_type,codec_name,pix_fmt:stream_disposition=attached_pic", "-of", "json"},
      [this, ffmpeg](const QByteArray &output) {
    const QJsonObject found = QJsonDocument::fromJson(output).object();
    for (const QJsonValue &value : found.value("streams").toArray()) {
      const QJsonObject stream = value.toObject();
      const QString type = stream.value("codec_type").toString(), codec = stream.value("codec_name").toString();
      if (type == QLatin1String("audio") && !hasSound_) {
        hasSound_ = true;
        aacSound_ = codec == QLatin1String("aac");
        copySound_ = QStringList{"aac", "mp3", "opus", "flac"}.contains(codec);
      }
      if (video_ && type == QLatin1String("video") && !hasPicture_ &&
          stream.value("disposition").toObject().value("attached_pic").toInt() == 0) {
        hasPicture_ = true;
        copyPicture_ = QStringList{"h264", "vp9", "av1"}.contains(codec) &&
                       stream.value("pix_fmt").toString() == QLatin1String("yuv420p");
      }
    }
    const QJsonObject format = found.value("format").toObject();
    startTime_ = format.value("start_time").toString().toDouble();
    if (!hasSound_ && !hasPicture_) { conversion_ = R"({"ok":false,"reason":"unsupported"})"; return; }
    duration_ = format.value("duration").toString().toDouble();
    const auto ready = [this] {
      convertible_ = true;
      conversion_ = QJsonDocument(QJsonObject{{"ok", true}, {"duration", duration_}, {"picture", hasPicture_}, {"sound", hasSound_}})
                        .toJson(QJsonDocument::Compact);
    };
    if (!hasPicture_ || copyPicture_) { ready(); return; }
    // The picture has to be encoded: with what this ffmpeg has.
    runHelper(ffmpeg, {"-hide_banner", "-v", "error", "-encoders"}, [this, ready](const QByteArray &encoders) {
      x264_ = encoders.contains(" libx264 ");
      if (x264_ || encoders.contains(" libvpx ")) ready();
      else conversion_ = R"({"ok":false,"reason":"unsupported"})";
    });
  });
}

// A copied picture can only start at a keyframe: tells the page where the one
// before `at` is, so that the shown time stays right.
void LocalMediaSource::sendKeyframe(QTcpSocket *socket, double at) {
  const QPointer<QTcpSocket> client(socket);
  const auto answer = [client](double seconds) {
    if (!client) return;
    const QByteArray body = QByteArray::number(qMax(0.0, seconds), 'f', 3);
    client->write("HTTP/1.1 200 OK\r\nConnection: close\r\nCache-Control: no-store\r\nContent-Type: text/plain\r\nContent-Length: " +
                  QByteArray::number(body.size()) + "\r\n\r\n" + body);
    client->disconnectFromHost();
  };
  if (!hasPicture_ || !copyPicture_ || at <= 0) { answer(at); return; }
  runHelper(QStandardPaths::findExecutable(QStringLiteral("ffprobe")),
            QStringList{"-v", "error"} + confinedInput() +
                QStringList{"-select_streams", "v:0", "-read_intervals", QString::number(at + startTime_, 'f', 3) + QStringLiteral("%+#1"),
                            "-show_entries", "packet=pts_time", "-of", "csv=p=0"},
            [this, answer, at](const QByteArray &output) {
    bool ok = false;
    const double found = output.trimmed().split('\n').first().split(',').first().toDouble(&ok) - startTime_;
    answer(ok && found <= at ? found : at);
  });
}

void LocalMediaSource::streamConverted(QTcpSocket *socket, double from) {
  if (converter_) converter_->kill();  // one at a time
  const bool mp4 = !hasPicture_ || copyPicture_ || x264_;
  auto *process = new QProcess(socket);
  converter_ = process;
  process->setStandardInputFile(QProcess::nullDevice());
  process->setStandardErrorFile(QProcess::nullDevice());
  // QProcess reads all it can get. Through a socket with a bounded buffer
  // ffmpeg has to wait: it runs only as far ahead as is played.
  int ends[2];
  if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0) { socket->abort(); return; }
  auto *output = new QLocalSocket(process);
  output->setReadBufferSize(256 * 1024);
  output->setSocketDescriptor(ends[0], QLocalSocket::ConnectedState, QIODevice::ReadOnly);
  process->setStandardOutputFile(QProcess::nullDevice());
  process->setChildProcessModifier([out = ends[1]] { ::dup2(out, STDOUT_FILENO); });
  QStringList arguments{"-nostdin", "-v", "error", "-threads", "4", "-filter_threads", "2"};
  if (from > 0) arguments << "-ss" << QString::number(from + (copyPicture_ ? 0.001 : 0.0), 'f', 3);
  arguments += confinedInput();
  if (hasPicture_) {
    arguments << "-map" << "0:v:0";
    if (copyPicture_) arguments << "-c:v" << "copy";
    else {
      arguments << "-vf" << "scale=trunc(min(1920\\,iw)/2)*2:-2" << "-pix_fmt" << "yuv420p" << "-threads" << "4";
      if (x264_) arguments << "-c:v" << "libx264" << "-preset" << "ultrafast" << "-crf" << "21" << "-g" << "50";
      else arguments << "-c:v" << "libvpx" << "-deadline" << "realtime" << "-cpu-used" << "8" << "-b:v" << "4M" << "-g" << "50";
    }
  }
  if (hasSound_) {
    arguments << "-map" << "0:a:0";
    if (mp4 && copySound_) {
      arguments << "-c:a" << "copy";
      // MPEG-TS and .aac files carry AAC with headers that MP4 does not take.
      if (aacSound_) arguments << "-bsf:a" << "aac_adtstoasc";
    }
    else if (mp4) arguments << "-c:a" << "aac" << "-b:a" << "192k" << "-ac" << "2";
    else arguments << "-c:a" << "libopus" << "-b:a" << "160k" << "-ac" << "2";
  }
  arguments << "-map_metadata" << "-1" << "-map_chapters" << "-1" << "-sn" << "-dn";
  // (delay_moov: the header waits for what the sound's filter finds out.)
  if (mp4) arguments << "-movflags" << "delay_moov+default_base_moof+frag_keyframe" << "-frag_duration" << "1000000" << "-f" << "mp4";
  else arguments << "-f" << "webm";
  arguments << "pipe:1";
  socket->write(QByteArray("HTTP/1.1 200 OK\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nAccept-Ranges: none\r\nCross-Origin-Resource-Policy: same-origin\r\nContent-Type: ") +
                (hasPicture_ ? "video/" : "audio/") + (mp4 ? "mp4" : "webm") + "\r\n\r\n");
  auto head = std::make_shared<QByteArray>();
  const auto ready = std::make_shared<bool>(!mp4 || duration_ <= from);
  const auto pump = [socket, output, head, ready, left = duration_ - from] {
    if (!*ready) {
      *head += output->readAll();
      if (!addLength(*head, left) && output->state() == QLocalSocket::ConnectedState) return;
      *ready = true;
      socket->write(*head);
      head->clear();
    }
    while (output->bytesAvailable() > 0 && socket->bytesToWrite() < 256 * 1024) socket->write(output->read(64 * 1024));
    if (output->state() != QLocalSocket::ConnectedState && output->bytesAvailable() == 0) socket->disconnectFromHost();
  };
  connect(output, &QLocalSocket::readyRead, socket, pump);
  connect(output, &QLocalSocket::disconnected, socket, pump);
  connect(process, &QProcess::errorOccurred, socket, [socket](QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) socket->abort();
  });
  connect(socket, &QTcpSocket::bytesWritten, output, pump);
  connect(socket, &QTcpSocket::disconnected, process, [process] { process->kill(); });
  process->start(QStandardPaths::findExecutable(QStringLiteral("ffmpeg")), arguments);
  ::close(ends[1]);
}

// The next seconds of the bars. The file is decoded a second time for them,
// beside the player: its sound takes the same way with and without bars.
void LocalMediaSource::sendLevels(QTcpSocket *socket, double from) {
  if (levels_) levels_->kill();  // one at a time
  auto *process = new QProcess(socket);
  levels_ = process;
  process->setStandardInputFile(QProcess::nullDevice());
  process->setStandardErrorFile(QProcess::nullDevice());
  const auto levels = std::make_shared<LocalMediaLevels>(from);
  connect(process, &QProcess::readyReadStandardOutput, socket, [process, levels] { levels->add(process->readAllStandardOutput()); });
  connect(process, &QProcess::errorOccurred, socket, [socket](QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) socket->abort();
  });
  connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), socket,
          [socket, process, levels](int, QProcess::ExitStatus status) {
    if (status != QProcess::NormalExit) { socket->abort(); return; }
    levels->add(process->readAllStandardOutput());
    const QByteArray &body = levels->levels();
    socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nCross-Origin-Resource-Policy: same-origin\r\nContent-Type: application/octet-stream\r\nContent-Length: " +
                  QByteArray::number(body.size()) + "\r\n\r\n" + body);
    socket->disconnectFromHost();
  });
  connect(socket, &QTcpSocket::disconnected, process, [process] { process->kill(); });
  QTimer::singleShot(15000, process, [process] { if (process->state() != QProcess::NotRunning) process->kill(); });
  QStringList arguments{"-nostdin", "-v", "error", "-threads", "1", "-filter_threads", "1"};
  if (levels->decodeFrom() > 0) arguments << "-ss" << QString::number(levels->decodeFrom(), 'f', 3);
  arguments += confinedInput();
  arguments << "-map" << "0:a:0" << "-vn" << "-sn" << "-dn" << "-t" << QString::number(levels->decodeSeconds(), 'f', 3)
            // Missing sound counts as silence, so everything stays at its time.
            << "-af" << "aresample=async=1:first_pts=0" << "-ac" << "2" << "-ar" << QString::number(LocalMediaLevels::kSampleRate) << "-f" << "f32le" << "pipe:1";
  process->start(QStandardPaths::findExecutable(QStringLiteral("ffmpeg")), arguments);
}

void LocalMediaSource::extractArtwork() {
  const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
  if (ffmpeg.isEmpty() || !LocalMediaRouting::isSafeDownloadedFile(media_.fileName(), allowedRoot_)) return;
  const QStringList input = confinedInput();
  if (input.isEmpty()) return;
  artworkPending_ = true;
  auto *process = new QProcess(this);
  auto bytes = std::make_shared<QByteArray>();
  process->setStandardInputFile(QProcess::nullDevice());
  process->setStandardErrorFile(QProcess::nullDevice());
  process->setProgram(ffmpeg);
  process->setArguments(QStringList{"-nostdin", "-v", "error", "-threads", "1", "-filter_threads", "1"} + input +
    QStringList{"-map", "0:v:0", "-frames:v", "1",
    "-vf", "scale=640:640:force_original_aspect_ratio=decrease", "-threads", "1",
    "-f", "image2pipe", "-c:v", "png", "pipe:1"});
  connect(process, &QProcess::readyReadStandardOutput, this, [process, bytes] {
    *bytes += process->readAllStandardOutput();
    if (bytes->size() > 2 * 1024 * 1024) { bytes->clear(); process->kill(); }
  });
  connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) { artworkPending_ = false; });
  connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
          [this, process, bytes](int code, QProcess::ExitStatus status) {
    artworkPending_ = false;
    if (code == 0 && status == QProcess::NormalExit && !bytes->isEmpty() && bytes->size() <= 2 * 1024 * 1024) {
      QBuffer buffer(bytes.get()); buffer.open(QIODevice::ReadOnly);
      QImageReader reader(&buffer, "PNG");
      const QSize size = reader.size();
      if (size.isValid() && size.width() <= 640 && size.height() <= 640 && !reader.read().isNull()) artwork_ = *bytes;
    }
    process->deleteLater();
  });
  QTimer::singleShot(8000, process, [process] { if (process->state() != QProcess::NotRunning) process->kill(); });
  process->start();
}
