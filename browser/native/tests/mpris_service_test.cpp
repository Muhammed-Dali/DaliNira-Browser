#include "media/mpris_service.h"
#include "media/mpris_settings.h"

#include <QColor>
#include <QDBusObjectPath>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>

#include <cstdlib>
#include <iostream>

namespace {
int failures = 0;

void check(bool condition, const char *expr, int line) {
  if (!condition) {
    std::cerr << "FAIL line " << line << ": " << expr << std::endl;
    ++failures;
  }
}

#define CHECK(expr) check(static_cast<bool>(expr), #expr, __LINE__)

using dalinira::media::MediaSessionSnapshot;
using dalinira::media::MprisPlayerAdaptor;
using dalinira::media::MprisRootAdaptor;
using dalinira::media::MprisService;

QString writeRawArt(const QString &exportsDir, const QString &token, const QColor &color) {
  QImage img(160, 90, QImage::Format_ARGB32);
  img.fill(color);
  const QString path = exportsDir + QStringLiteral("/mpris-raw-") + token + QStringLiteral(".bin");
  CHECK(img.save(path, "PNG"));
  return path;
}
}  // namespace

int main(int argc, char **argv) {
  QGuiApplication app(argc, argv);
  QCoreApplication::setOrganizationName(QStringLiteral("dalinira-mpris-service-test"));
  QTemporaryDir tempDir;
  CHECK(tempDir.isValid());
  const QString exportsDir = tempDir.path() + QStringLiteral("/exports");
  CHECK(QDir().mkpath(exportsDir));

  MprisService service(nullptr, /*connectDBus=*/false);
  service.setExportsDirectory(exportsDir);
  auto *root = service.findChild<MprisRootAdaptor *>();
  auto *player = service.findChild<MprisPlayerAdaptor *>();
  CHECK(root != nullptr);
  CHECK(player != nullptr);

  // Identity & initial state
  CHECK(root->identity() == QStringLiteral("DaliNira Browser"));
  CHECK(root->desktopEntry() == QStringLiteral("dalinira"));
  CHECK(root->canRaise());
  CHECK(!service.isActive());
  CHECK(player->playbackStatus() == QStringLiteral("Stopped"));
  CHECK(!player->canPlay());
  CHECK(!player->canPause());
  CHECK(!player->canSeek());
  CHECK(!player->canGoNext());
  CHECK(!player->canGoPrevious());

  // Apply active YouTube-like snapshot with artwork, position, and next/prev keys.
  const QString tabId = QStringLiteral("tab-") + QString(32, QLatin1Char('a'));
  const QString token1 = QString(32, QLatin1Char('1'));
  writeRawArt(exportsDir, token1, QColor(220, 40, 40));

  MediaSessionSnapshot snap;
  snap.active = true;
  snap.tabId = tabId;
  snap.playbackState = QStringLiteral("playing");
  snap.title = QStringLiteral("DUORUSH - Right Now (Original Mix)");
  snap.artist = QStringLiteral("DUORUSH");
  snap.album = QStringLiteral("YouTube Mix");
  snap.url = QStringLiteral("https://www.youtube.com/watch?v=2TxpB5BUrgU");
  snap.artToken = token1;
  snap.supportedKeys = {QStringLiteral("play"), QStringLiteral("pause"), QStringLiteral("previoustrack"),
                        QStringLiteral("nexttrack"), QStringLiteral("seekto")};
  snap.hasPosition = true;
  snap.durationSec = 427.0;
  snap.positionSec = 12.5;
  snap.playbackRate = 1.0;

  service.applySnapshot(snap);
  CHECK(service.isActive());
  CHECK(player->playbackStatus() == QStringLiteral("Playing"));
  CHECK(player->canPlay());
  CHECK(player->canPause());
  CHECK(player->canSeek());
  CHECK(player->canGoNext());
  CHECK(player->canGoPrevious());

  const QVariantMap meta1 = player->metadata();
  CHECK(meta1.value(QStringLiteral("xesam:title")).toString() == snap.title);
  CHECK(meta1.value(QStringLiteral("xesam:artist")).toStringList() == QStringList{snap.artist});
  CHECK(meta1.value(QStringLiteral("xesam:album")).toString() == snap.album);
  CHECK(meta1.value(QStringLiteral("xesam:url")).toString() == snap.url);
  CHECK(meta1.value(QStringLiteral("mpris:length")).toLongLong() == 427000000LL);
  const QString artUrl1 = meta1.value(QStringLiteral("mpris:artUrl")).toString();
  CHECK(artUrl1.startsWith(QLatin1String("file://")));
  const QString artPath1 = QUrl(artUrl1).toLocalFile();
  CHECK(QFileInfo::exists(artPath1));
  QImage decodedArt(artPath1);
  CHECK(!decodedArt.isNull() && decodedArt.width() == 160 && decodedArt.height() == 90);
  const qlonglong posBefore = player->position();
  CHECK(posBefore >= 12500000LL);

  // Repeated metadata update with same artToken MUST NOT clear mpris:artUrl
  // (Gecko's upstream MPRISServiceHandler bug).
  snap.title = QStringLiteral("DUORUSH - Right Now (Original Mix)");
  service.applySnapshot(snap);
  CHECK(player->metadata().value(QStringLiteral("mpris:artUrl")).toString() == artUrl1);
  CHECK(QFileInfo::exists(artPath1));

  // Position advances while playing, then freezes when paused.
  QThread::msleep(60);
  const qlonglong posPlaying = player->position();
  CHECK(posPlaying > posBefore);

  snap.playbackState = QStringLiteral("paused");
  snap.positionSec = 30.0;
  service.applySnapshot(snap);
  CHECK(player->playbackStatus() == QStringLiteral("Paused"));
  const qlonglong posPaused1 = player->position();
  CHECK(posPaused1 == 30000000LL);
  QThread::msleep(40);
  CHECK(player->position() == posPaused1);

  // Actions dispatch properly back to GeckoSession.
  struct RecordedAction {
    QString tabId;
    QString action;
    double offset;
    double position;
  };
  QList<RecordedAction> actions;
  QString raisedTab;
  qlonglong lastSeeked = -1;
  QObject::connect(&service, &MprisService::actionRequested,
                   [&](const QString &t, const QString &a, double off, double pos) {
                     actions.append({t, a, off, pos});
                   });
  QObject::connect(&service, &MprisService::raiseRequested, [&](const QString &t) { raisedTab = t; });
  QObject::connect(&service, &MprisService::seeked, [&](qlonglong us) { lastSeeked = us; });

  player->Play();
  player->Pause();
  player->PlayPause();
  player->Next();
  player->Previous();
  player->Seek(5000000LL);
  const QDBusObjectPath trackPath = meta1.value(QStringLiteral("mpris:trackid")).value<QDBusObjectPath>();
  player->SetPosition(QDBusObjectPath(QStringLiteral("/wrong/track")), 10000000LL);  // must be ignored
  player->SetPosition(trackPath, 60000000LL);
  root->Raise();

  CHECK(actions.size() == 7);
  CHECK(actions[0].action == QLatin1String("play") && actions[0].tabId == tabId);
  CHECK(actions[1].action == QLatin1String("pause"));
  CHECK(actions[2].action == QLatin1String("playpause"));
  CHECK(actions[3].action == QLatin1String("next"));
  CHECK(actions[4].action == QLatin1String("previous"));
  CHECK(actions[5].action == QLatin1String("seek") && actions[5].offset == 5.0);
  CHECK(actions[6].action == QLatin1String("set_position") && actions[6].position == 60.0);
  CHECK(lastSeeked == 60000000LL);
  CHECK(raisedTab == tabId);

  // New track with new artwork replaces previous temp file cleanly.
  const QString token2 = QString(32, QLatin1Char('2'));
  writeRawArt(exportsDir, token2, QColor(30, 120, 220));
  snap.title = QStringLiteral("Next Track");
  snap.artToken = token2;
  service.applySnapshot(snap);
  const QString artUrl2 = player->metadata().value(QStringLiteral("mpris:artUrl")).toString();
  CHECK(!artUrl2.isEmpty() && artUrl2 != artUrl1);
  const QString artPath2 = QUrl(artUrl2).toLocalFile();
  CHECK(!QFileInfo::exists(artPath1));
  CHECK(QFileInfo::exists(artPath2));

  // clear() resets state and removes artwork file.
  service.clear();
  CHECK(!service.isActive());
  CHECK(player->playbackStatus() == QStringLiteral("Stopped"));
  CHECK(!player->canSeek());
  CHECK(!QFileInfo::exists(artPath2));

  // The Settings switch (media/mprisEnabled): on by default, stored, one
  // signal per real change.
  {
    using dalinira::media::MprisSettings;
    QSettings().remove(QStringLiteral("media/mprisEnabled"));
    auto &settings = MprisSettings::instance();
    CHECK(settings.enabled());
    int emitted = 0;
    bool lastValue = true;
    const auto connection = QObject::connect(&settings, &MprisSettings::enabledChanged, [&](bool on) {
      ++emitted;
      lastValue = on;
    });
    settings.setEnabled(false);
    CHECK(!settings.enabled());
    CHECK(QSettings().value(QStringLiteral("media/mprisEnabled")).toBool() == false);
    CHECK(emitted == 1 && !lastValue);
    settings.setEnabled(false);
    CHECK(emitted == 1);
    settings.setEnabled(true);
    CHECK(emitted == 2 && lastValue);
    QObject::disconnect(connection);
    QSettings().remove(QStringLiteral("media/mprisEnabled"));
  }

  // Switched off while playing: the player entry goes at once and stays
  // away; switched on: the last track comes back.
  {
    CHECK(service.isEnabled());
    const QString token3 = QString(32, QLatin1Char('3'));
    writeRawArt(exportsDir, token3, QColor(40, 40, 220));
    MediaSessionSnapshot playing = snap;
    playing.artToken = token3;
    service.applySnapshot(playing);
    CHECK(service.isActive());
    const QString artPath3 = QUrl(service.artUrl()).toLocalFile();
    CHECK(!artPath3.isEmpty() && QFileInfo::exists(artPath3));
    service.setEnabled(false);
    CHECK(!service.isEnabled());
    CHECK(!service.isActive());
    CHECK(!QFileInfo::exists(artPath3));
    MediaSessionSnapshot next = snap;
    next.title = QStringLiteral("Next track while off");
    const QString token4 = QString(32, QLatin1Char('4'));
    writeRawArt(exportsDir, token4, QColor(40, 220, 40));
    next.artToken = token4;
    service.applySnapshot(next);
    CHECK(!service.isActive());
    CHECK(service.artUrl().isEmpty());
    // The art handed over while off is not left behind.
    CHECK(!QFileInfo::exists(exportsDir + QStringLiteral("/mpris-raw-") + token4 + QStringLiteral(".bin")));
    service.setEnabled(true);
    CHECK(service.isActive());
    CHECK(player->metadata().value(QStringLiteral("xesam:title")).toString() == next.title);
    // A session that stopped while off is remembered as stopped.
    service.setEnabled(false);
    service.applySnapshot(MediaSessionSnapshot{});
    service.setEnabled(true);
    CHECK(!service.isActive());
    service.clear();
  }

  if (failures) {
    std::cerr << failures << " mpris service check(s) failed" << std::endl;
    return EXIT_FAILURE;
  }
  std::cout << "PASS mpris service: artwork persistence, seek/position, next/prev, actions and cleanup" << std::endl;
  return EXIT_SUCCESS;
}
