#include "downloads/local_media_routing.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <cassert>
#include <iostream>

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  QTemporaryDir root;
  assert(root.isValid());
  const QString audioWebm = QDir(root.path()).filePath(QStringLiteral("audio-only.webm"));
  const QString video = QDir(root.path()).filePath(QStringLiteral("movie.mp4"));
  const QString unsupported = QDir(root.path()).filePath(QStringLiteral("notes.txt"));
  for (const QString &path : {audioWebm, video, unsupported}) {
    QFile file(path);
    assert(file.open(QIODevice::WriteOnly));
    assert(file.write("fixture") == 7);
  }

  const MediaDownloadKind audioKind = MediaDownloadKind::AudioOriginal;
  const MediaDownloadKind videoKind = MediaDownloadKind::Video;
  assert(LocalMediaRouting::classify(audioWebm, QStringLiteral("video/webm"), &audioKind)
         == LocalMediaPlayerKind::Audio);
  assert(LocalMediaRouting::classify(video, QStringLiteral("video/mp4"), &videoKind)
         == LocalMediaPlayerKind::Video);
  assert(LocalMediaRouting::classify(video, QStringLiteral("video/mp4"))
         == LocalMediaPlayerKind::Video);
  assert(LocalMediaRouting::classify(unsupported, QStringLiteral("text/plain"))
         == LocalMediaPlayerKind::External);
  assert(LocalMediaRouting::isSafeDownloadedFile(audioWebm, root.path()));
  assert(!LocalMediaRouting::isSafeDownloadedFile(QStringLiteral("/etc/passwd"), root.path()));

  // A picked or dropped file: its content decides, never its name.
  const auto write = [&](const char *name, const QByteArray &bytes) {
    const QString path = QDir(root.path()).filePath(QLatin1String(name));
    QFile file(path);
    assert(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size());
    return path;
  };
  const QByteArray wav = QByteArray::fromHex(
      "524946463400000057415645666d74201000000001000100401f0000803e00000200100064617461100000000000000000000000");
  const QByteArray mp4 = QByteArray::fromHex("0000001866747970") + "mp42" + QByteArray(4, '\0') + "mp42isom" + QByteArray(64, '\0');
  const auto song = LocalMediaRouting::chosenFileRequest(write("song.wav", wav));
  assert(song && song->playerKind == LocalMediaPlayerKind::Audio && song->title == QLatin1String("song"));
  assert(LocalMediaRouting::isSafeDownloadedFile(song->path, song->allowedRoot));
  const auto renamed = LocalMediaRouting::chosenFileRequest(write("song.txt", wav));
  assert(renamed && renamed->playerKind == LocalMediaPlayerKind::Audio);
  const auto clip = LocalMediaRouting::chosenFileRequest(write("clip.mp4", mp4));
  assert(clip && clip->playerKind == LocalMediaPlayerKind::Video);
  for (const QString &path :
       {write("fake.mp3", "just text"), write("empty.mp3", {}), write("page.mp4", "<!DOCTYPE html><html></html>"),
        write("binary.mp3", QByteArray::fromHex("7f454c4602010100")), write("key.m4a", "-----BEGIN PRIVATE KEY-----\n"),
        write("list.m3u", "#EXTM3U\nhttps://example.test/a.mp3\n"), write("list.pls", "[playlist]\nFile1=/etc/passwd\n"),
        root.path(), QStringLiteral("song.wav"), QString(), root.path() + QStringLiteral("/missing.mp3"),
        QStringLiteral("/dev/zero")})
    if (LocalMediaRouting::chosenFileRequest(path)) {
      std::cerr << "accepted: " << path.toStdString() << std::endl;
      return 1;
    }
  // A link opens its real file, and only when that is media.
  const QString link = root.path() + QStringLiteral("/link.mp3"), badLink = root.path() + QStringLiteral("/bad.mp3");
  assert(QFile::link(song->path, link) && QFile::link(QStringLiteral("/etc/passwd"), badLink));
  assert(LocalMediaRouting::chosenFileRequest(link)->path == song->path);
  assert(!LocalMediaRouting::chosenFileRequest(badLink));

  std::cout << "audio/video/external routing, audio-only WebM metadata and root confinement: ok\n";
  return 0;
}
