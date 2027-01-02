#include "local_media_routing.h"

#include <QDir>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QMimeType>

namespace {

bool isPlayableMediaMime(const QString &mime, const QString &prefix) {
  if (mime.startsWith(prefix)) return true;
  if (prefix == QLatin1String("audio/")) {
    return mime == QLatin1String("application/ogg")
        || mime == QLatin1String("application/x-ogg");
  }
  return false;
}

// Matroska and Windows Media files often have a content type that does not say
// "audio" or "video": then the name decides which of the two. So it does for
// MP4 and WebM, whose content type is that of a video for songs too.
QString namedContainer(const QString &mime, const QString &suffix) {
  if (mime == QLatin1String("application/x-matroska") || mime == QLatin1String("application/matroska"))
    return suffix.compare(QLatin1String("mka"), Qt::CaseInsensitive) == 0 ? QStringLiteral("audio/x-matroska")
                                                                          : QStringLiteral("video/x-matroska");
  if (mime == QLatin1String("application/vnd.ms-asf") || mime == QLatin1String("video/x-ms-asf"))
    return suffix.compare(QLatin1String("wma"), Qt::CaseInsensitive) == 0 ? QStringLiteral("audio/x-ms-wma")
                                                                          : QStringLiteral("video/x-ms-wmv");
  if (mime == QLatin1String("video/mp4") && (suffix.compare(QLatin1String("m4a"), Qt::CaseInsensitive) == 0 ||
                                             suffix.compare(QLatin1String("m4b"), Qt::CaseInsensitive) == 0))
    return QStringLiteral("audio/mp4");
  if (mime == QLatin1String("video/webm") && suffix.compare(QLatin1String("weba"), Qt::CaseInsensitive) == 0)
    return QStringLiteral("audio/webm");
  return mime;
}

}  // namespace

QString LocalMediaRouting::detectedMimeType(const QString &path, const QString &mimeHint) {
  const QString normalizedHint = mimeHint.trimmed().toLower().section(QLatin1Char(';'), 0, 0);
  if (normalizedHint.startsWith(QLatin1String("audio/"))
      || normalizedHint.startsWith(QLatin1String("video/"))) {
    return normalizedHint;
  }
  const QFileInfo file(path);
  if (!file.isFile()) return normalizedHint;
  QMimeDatabase database;
  const QMimeType content = database.mimeTypeForFile(file, QMimeDatabase::MatchContent);
  if (content.isValid() && content.name() != QLatin1String("application/octet-stream")) {
    return namedContainer(content.name().toLower(), file.suffix());
  }
  return database.mimeTypeForFile(file, QMimeDatabase::MatchExtension).name().toLower();
}

LocalMediaPlayerKind LocalMediaRouting::classify(const QString &path,
                                                 const QString &mimeHint,
                                                 const MediaDownloadKind *downloadKind) {
  if (downloadKind) {
    if (*downloadKind == MediaDownloadKind::AudioOriginal
        || *downloadKind == MediaDownloadKind::AudioConvert) {
      return LocalMediaPlayerKind::Audio;
    }
    if (*downloadKind == MediaDownloadKind::Video) return LocalMediaPlayerKind::Video;
    return LocalMediaPlayerKind::External;
  }
  const QString mime = detectedMimeType(path, mimeHint);
  if (isPlayableMediaMime(mime, QStringLiteral("audio/"))) return LocalMediaPlayerKind::Audio;
  if (isPlayableMediaMime(mime, QStringLiteral("video/"))) return LocalMediaPlayerKind::Video;
  return LocalMediaPlayerKind::External;
}

bool LocalMediaRouting::isSafeDownloadedFile(const QString &path, const QString &allowedRoot) {
  const QFileInfo file(path);
  const QFileInfo root(allowedRoot);
  if (!file.isAbsolute() || !file.isFile() || !file.isReadable() || !root.isAbsolute() || !root.isDir()) {
    return false;
  }
  const QString canonicalFile = file.canonicalFilePath();
  const QString canonicalRoot = root.canonicalFilePath();
  if (canonicalFile.isEmpty() || canonicalRoot.isEmpty()) return false;
  const QString relative = QDir(canonicalRoot).relativeFilePath(canonicalFile);
  return relative != QLatin1String("..") && !QDir::isAbsolutePath(relative)
      && !relative.startsWith(QStringLiteral("../"))
      && !relative.startsWith(QStringLiteral("..\\"));
}

std::optional<LocalMediaOpenRequest> LocalMediaRouting::chosenFileRequest(const QString &path) {
  const QFileInfo file(path);
  if (!file.isAbsolute() || !file.isFile() || !file.isReadable()) return std::nullopt;
  const QFileInfo target(file.canonicalFilePath());
  if (!target.isAbsolute() || !target.isFile()) return std::nullopt;
  const QMimeType type = QMimeDatabase().mimeTypeForFile(target, QMimeDatabase::MatchContent);
  const QString mime = namedContainer(type.name().toLower(), target.suffix());
  // Playlists are lists of other files and addresses, some of them "audio/".
  if (!type.isValid() || type.inherits(QStringLiteral("text/plain")) || type.inherits(QStringLiteral("application/xml")) ||
      mime.contains(QLatin1String("url")) || mime.contains(QLatin1String("scpls")) || mime.contains(QLatin1String("asx")))
    return std::nullopt;
  LocalMediaOpenRequest request;
  if (isPlayableMediaMime(mime, QStringLiteral("video/"))) request.playerKind = LocalMediaPlayerKind::Video;
  else if (isPlayableMediaMime(mime, QStringLiteral("audio/"))) request.playerKind = LocalMediaPlayerKind::Audio;
  else return std::nullopt;
  request.path = target.absoluteFilePath();
  request.allowedRoot = target.absolutePath();
  request.title = file.completeBaseName();
  request.mimeType = mime;
  return request;
}
