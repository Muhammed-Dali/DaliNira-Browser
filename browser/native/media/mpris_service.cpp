#include "media/mpris_service.h"

#include "core/application_identity.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QRegularExpression>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <unistd.h>

namespace dalinira::media {

namespace {
constexpr auto kObjectPath = "/org/mpris/MediaPlayer2";
constexpr auto kPlayerInterface = "org.mpris.MediaPlayer2.Player";
constexpr auto kPropertiesInterface = "org.freedesktop.DBus.Properties";
constexpr int kMaxArtEdge = 512;

bool isValidArtToken(const QString &token) {
  static const QRegularExpression hex32(QStringLiteral("^[0-9a-f]{32}$"));
  return hex32.match(token).hasMatch();
}

qlonglong secondsToUs(double seconds) {
  if (!std::isfinite(seconds) || seconds <= 0.0) return 0;
  constexpr double kMaxSec = 86400.0 * 30.0;
  return static_cast<qlonglong>(std::llround(std::min(seconds, kMaxSec) * 1000000.0));
}
}  // namespace

MprisService::MprisService(QObject *parent, bool connectDBus)
    : QObject(parent),
      connectDBus_(connectDBus),
      serviceName_(QStringLiteral("org.mpris.MediaPlayer2.dalinira.instance%1").arg(::getpid())) {
  new MprisRootAdaptor(this);
  auto *player = new MprisPlayerAdaptor(this);
  connect(this, &MprisService::seeked, player, &MprisPlayerAdaptor::Seeked);
}

MprisService::~MprisService() {
  clear();
}

void MprisService::setExportsDirectory(const QString &directory) {
  if (exportsDirectory_ == directory) return;
  clearArtworkFile();
  exportsDirectory_ = directory;
}

void MprisService::clearArtworkFile() {
  if (!artFilePath_.isEmpty()) {
    QFile::remove(artFilePath_);
    artFilePath_.clear();
  }
  artUrl_.clear();
  artToken_.clear();
}

void MprisService::updateArtwork(const QString &token) {
  if (token.isEmpty()) {
    clearArtworkFile();
    return;
  }
  if (token == artToken_ && !artUrl_.isEmpty() && QFileInfo::exists(artFilePath_)) return;
  if (!isValidArtToken(token) || exportsDirectory_.isEmpty()) return;

  const QString rawPath = QDir(exportsDirectory_).filePath(QStringLiteral("mpris-raw-%1.bin").arg(token));
  QImage image;
  const bool loaded = QFileInfo(rawPath).isFile() && image.load(rawPath);
  QFile::remove(rawPath);
  if (!loaded || image.isNull()) return;

  if (image.width() > kMaxArtEdge || image.height() > kMaxArtEdge) {
    image = image.scaled(kMaxArtEdge, kMaxArtEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation);
  }
  const QString nextPath =
      QDir(exportsDirectory_).filePath(QStringLiteral("mpris-art-%1-%2.png").arg(::getpid()).arg(++artCounter_));
  if (!image.save(nextPath, "PNG")) return;
  QFile::setPermissions(nextPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
  if (!artFilePath_.isEmpty() && artFilePath_ != nextPath) QFile::remove(artFilePath_);
  artFilePath_ = nextPath;
  artToken_ = token;
  artUrl_ = QUrl::fromLocalFile(nextPath).toString();
}

void MprisService::ensureRegistered() {
  if (!connectDBus_ || registered_) return;
  QDBusConnection bus = QDBusConnection::sessionBus();
  if (!bus.isConnected()) return;
  if (!bus.registerObject(QString::fromLatin1(kObjectPath), this, QDBusConnection::ExportAdaptors)) return;
  if (!bus.registerService(serviceName_)) {
    bus.unregisterObject(QString::fromLatin1(kObjectPath));
    return;
  }
  registered_ = true;
}

void MprisService::unregisterService() {
  if (!registered_) return;
  registered_ = false;
  QDBusConnection bus = QDBusConnection::sessionBus();
  if (!bus.isConnected()) return;
  bus.unregisterService(serviceName_);
  bus.unregisterObject(QString::fromLatin1(kObjectPath));
}

void MprisService::emitPropertiesChanged(const QVariantMap &changed) {
  if (!connectDBus_ || !registered_ || changed.isEmpty()) return;
  QDBusConnection bus = QDBusConnection::sessionBus();
  if (!bus.isConnected()) return;
  QDBusMessage signal = QDBusMessage::createSignal(
      QString::fromLatin1(kObjectPath),
      QString::fromLatin1(kPropertiesInterface),
      QStringLiteral("PropertiesChanged"));
  signal << QString::fromLatin1(kPlayerInterface) << changed << QStringList{};
  bus.send(signal);
}

void MprisService::clear() {
  const bool wasActive = active_;
  active_ = false;
  activeTabId_.clear();
  playbackState_ = QStringLiteral("none");
  title_.clear();
  artist_.clear();
  album_.clear();
  url_.clear();
  supportedKeys_.clear();
  hasPosition_ = false;
  durationUs_ = 0;
  basePositionUs_ = 0;
  playbackRate_ = 1.0;
  positionClock_.invalidate();
  clearArtworkFile();
  if (wasActive && registered_) {
    emitPropertiesChanged({{QStringLiteral("PlaybackStatus"), QStringLiteral("Stopped")}});
  }
  unregisterService();
}

void MprisService::setEnabled(bool enabled) {
  if (enabled_ == enabled) return;
  enabled_ = enabled;
  if (!enabled_) {
    pendingSnapshot_ = {};
    if (active_) {
      // Remember what is showing now, so turning back on restores it.
      pendingSnapshot_.active = true;
      pendingSnapshot_.tabId = activeTabId_;
      pendingSnapshot_.playbackState = playbackState_;
      pendingSnapshot_.title = title_;
      pendingSnapshot_.artist = artist_;
      pendingSnapshot_.album = album_;
      pendingSnapshot_.url = url_;
      pendingSnapshot_.supportedKeys = supportedKeys_;
      pendingSnapshot_.hasPosition = hasPosition_;
      pendingSnapshot_.durationSec = static_cast<double>(durationUs_) / 1e6;
      pendingSnapshot_.positionSec = static_cast<double>(positionUs()) / 1e6;
      pendingSnapshot_.playbackRate = playbackRate_;
    }
    pendingClock_.start();
    clear();
    return;
  }
  MediaSessionSnapshot snapshot = pendingSnapshot_;
  pendingSnapshot_ = {};
  if (snapshot.active && snapshot.hasPosition && snapshot.playbackState == QLatin1String("playing") &&
      pendingClock_.isValid())
    snapshot.positionSec += static_cast<double>(pendingClock_.elapsed()) / 1000.0 * snapshot.playbackRate;
  pendingClock_.invalidate();
  applySnapshot(snapshot);
}

void MprisService::applySnapshot(const MediaSessionSnapshot &snapshot) {
  if (!enabled_) {
    // Nothing reaches the bus; the artwork handed over is not kept.
    if (isValidArtToken(snapshot.artToken) && !exportsDirectory_.isEmpty())
      QFile::remove(QDir(exportsDirectory_).filePath(QStringLiteral("mpris-raw-%1.bin").arg(snapshot.artToken)));
    pendingSnapshot_ = snapshot;
    pendingSnapshot_.artToken.clear();
    pendingClock_.start();
    return;
  }
  if (!snapshot.active || snapshot.tabId.isEmpty()) {
    clear();
    return;
  }

  const bool wasRegistered = registered_;
  const QString prevStatus = playbackStatus();
  const QVariantMap prevMeta = metadata();
  const bool prevCanNext = canGoNext();
  const bool prevCanPrev = canGoPrevious();
  const bool prevCanPlay = canPlay();
  const bool prevCanPause = canPause();
  const bool prevCanSeek = canSeek();
  const double prevRate = playbackRate_;
  const qlonglong prevPredictedPos = positionUs();
  const bool trackChanged =
      !active_ || activeTabId_ != snapshot.tabId || title_ != snapshot.title || url_ != snapshot.url;

  active_ = true;
  activeTabId_ = snapshot.tabId;
  playbackState_ = (snapshot.playbackState == QLatin1String("playing") ||
                    snapshot.playbackState == QLatin1String("paused"))
                       ? snapshot.playbackState
                       : QStringLiteral("none");
  title_ = snapshot.title;
  artist_ = snapshot.artist;
  album_ = snapshot.album;
  url_ = snapshot.url;
  supportedKeys_ = snapshot.supportedKeys;
  if (trackChanged) ++trackCounter_;

  updateArtwork(snapshot.artToken);

  const double nextRate =
      (std::isfinite(snapshot.playbackRate) && snapshot.playbackRate > 0.0 && snapshot.playbackRate <= 16.0)
          ? snapshot.playbackRate
          : 1.0;
  playbackRate_ = nextRate;

  const qlonglong nextDurationUs = snapshot.hasPosition ? secondsToUs(snapshot.durationSec) : 0;
  const qlonglong nextPositionUs =
      (snapshot.hasPosition && nextDurationUs > 0)
          ? std::clamp(secondsToUs(snapshot.positionSec), qlonglong(0), nextDurationUs)
          : 0;
  hasPosition_ = snapshot.hasPosition && nextDurationUs > 0;
  durationUs_ = nextDurationUs;
  basePositionUs_ = nextPositionUs;
  positionClock_.start();

  ensureRegistered();

  QVariantMap changed;
  const QString nextStatus = playbackStatus();
  const QVariantMap nextMeta = metadata();
  if (!wasRegistered || prevStatus != nextStatus) changed.insert(QStringLiteral("PlaybackStatus"), nextStatus);
  if (!wasRegistered || prevMeta != nextMeta) changed.insert(QStringLiteral("Metadata"), nextMeta);
  if (!wasRegistered || prevCanNext != canGoNext()) changed.insert(QStringLiteral("CanGoNext"), canGoNext());
  if (!wasRegistered || prevCanPrev != canGoPrevious()) changed.insert(QStringLiteral("CanGoPrevious"), canGoPrevious());
  if (!wasRegistered || prevCanPlay != canPlay()) changed.insert(QStringLiteral("CanPlay"), canPlay());
  if (!wasRegistered || prevCanPause != canPause()) changed.insert(QStringLiteral("CanPause"), canPause());
  if (!wasRegistered || prevCanSeek != canSeek()) changed.insert(QStringLiteral("CanSeek"), canSeek());
  if (!wasRegistered || std::abs(prevRate - playbackRate_) > 1e-4) changed.insert(QStringLiteral("Rate"), playbackRate_);
  emitPropertiesChanged(changed);

  const bool significantSeek =
      hasPosition_ && (!wasRegistered || trackChanged || std::llabs(nextPositionUs - prevPredictedPos) > 1500000LL);
  if (significantSeek) emit seeked(nextPositionUs);
}

QString MprisService::playbackStatus() const {
  if (!active_) return QStringLiteral("Stopped");
  if (playbackState_ == QLatin1String("playing")) return QStringLiteral("Playing");
  if (playbackState_ == QLatin1String("paused")) return QStringLiteral("Paused");
  return QStringLiteral("Stopped");
}

QString MprisService::trackIdPath() const {
  return QStringLiteral("/org/mpris/MediaPlayer2/dalinira/track/%1").arg(trackCounter_);
}

QVariantMap MprisService::metadata() const {
  QVariantMap map;
  if (!active_) return map;
  map.insert(QStringLiteral("mpris:trackid"), QVariant::fromValue(QDBusObjectPath(trackIdPath())));
  map.insert(QStringLiteral("xesam:title"), title_);
  if (!artist_.isEmpty()) map.insert(QStringLiteral("xesam:artist"), QStringList{artist_});
  if (!album_.isEmpty()) map.insert(QStringLiteral("xesam:album"), album_);
  if (!url_.isEmpty()) map.insert(QStringLiteral("xesam:url"), url_);
  if (hasPosition_ && durationUs_ > 0) map.insert(QStringLiteral("mpris:length"), QVariant::fromValue(durationUs_));
  if (!artUrl_.isEmpty()) map.insert(QStringLiteral("mpris:artUrl"), artUrl_);
  return map;
}

qlonglong MprisService::positionUs() const {
  if (!active_ || !hasPosition_ || durationUs_ <= 0) return 0;
  if (playbackState_ != QLatin1String("playing") || !positionClock_.isValid()) return basePositionUs_;
  const double elapsedUs = static_cast<double>(positionClock_.elapsed()) * 1000.0 * playbackRate_;
  return std::clamp(basePositionUs_ + static_cast<qlonglong>(std::llround(elapsedUs)), qlonglong(0), durationUs_);
}

bool MprisService::canGoNext() const {
  return active_ && supportedKeys_.contains(QLatin1String("nexttrack"));
}

bool MprisService::canGoPrevious() const {
  return active_ && supportedKeys_.contains(QLatin1String("previoustrack"));
}

bool MprisService::canPlay() const {
  return active_ && (supportedKeys_.contains(QLatin1String("play")) ||
                     supportedKeys_.contains(QLatin1String("playpause")) ||
                     playbackState_ != QLatin1String("none"));
}

bool MprisService::canPause() const {
  return active_ && (supportedKeys_.contains(QLatin1String("pause")) ||
                     supportedKeys_.contains(QLatin1String("playpause")) ||
                     playbackState_ == QLatin1String("playing"));
}

bool MprisService::canSeek() const {
  return active_ && hasPosition_ && durationUs_ > 0 &&
         (supportedKeys_.contains(QLatin1String("seekto")) ||
          supportedKeys_.contains(QLatin1String("seekforward")) ||
          supportedKeys_.contains(QLatin1String("seekbackward")));
}

void MprisService::handleRaise() {
  if (active_ && !activeTabId_.isEmpty()) emit raiseRequested(activeTabId_);
}

void MprisService::handlePlay() {
  if (active_ && !activeTabId_.isEmpty()) emit actionRequested(activeTabId_, QStringLiteral("play"), 0.0, 0.0);
}

void MprisService::handlePause() {
  if (active_ && !activeTabId_.isEmpty()) emit actionRequested(activeTabId_, QStringLiteral("pause"), 0.0, 0.0);
}

void MprisService::handlePlayPause() {
  if (active_ && !activeTabId_.isEmpty()) emit actionRequested(activeTabId_, QStringLiteral("playpause"), 0.0, 0.0);
}

void MprisService::handleStop() {
  if (active_ && !activeTabId_.isEmpty()) emit actionRequested(activeTabId_, QStringLiteral("stop"), 0.0, 0.0);
}

void MprisService::handleNext() {
  if (active_ && !activeTabId_.isEmpty()) emit actionRequested(activeTabId_, QStringLiteral("next"), 0.0, 0.0);
}

void MprisService::handlePrevious() {
  if (active_ && !activeTabId_.isEmpty()) emit actionRequested(activeTabId_, QStringLiteral("previous"), 0.0, 0.0);
}

void MprisService::handleSeek(qlonglong offsetUs) {
  if (!active_ || activeTabId_.isEmpty()) return;
  emit actionRequested(activeTabId_, QStringLiteral("seek"), static_cast<double>(offsetUs) / 1000000.0, 0.0);
}

void MprisService::handleSetPosition(const QDBusObjectPath &trackId, qlonglong positionUs) {
  if (!active_ || activeTabId_.isEmpty() || !hasPosition_ || durationUs_ <= 0) return;
  if (trackId.path() != trackIdPath()) return;
  const qlonglong clamped = std::clamp(positionUs, qlonglong(0), durationUs_);
  basePositionUs_ = clamped;
  positionClock_.start();
  emit actionRequested(activeTabId_, QStringLiteral("set_position"), 0.0, static_cast<double>(clamped) / 1000000.0);
  emit seeked(clamped);
}

// --- Adaptors ---------------------------------------------------------------

MprisRootAdaptor::MprisRootAdaptor(MprisService *owner) : QDBusAbstractAdaptor(owner), owner_(owner) {}

QString MprisRootAdaptor::identity() const {
  return QStringLiteral("DaliNira Browser");
}

QString MprisRootAdaptor::desktopEntry() const {
  return QString::fromLatin1(dalinira::application_identity::kDesktopFileName);
}

void MprisRootAdaptor::Raise() {
  if (owner_) owner_->handleRaise();
}

void MprisRootAdaptor::Quit() {}

MprisPlayerAdaptor::MprisPlayerAdaptor(MprisService *owner) : QDBusAbstractAdaptor(owner), owner_(owner) {}

QString MprisPlayerAdaptor::playbackStatus() const {
  return owner_ ? owner_->playbackStatus() : QStringLiteral("Stopped");
}

double MprisPlayerAdaptor::rate() const {
  return owner_ ? owner_->rate() : 1.0;
}

QVariantMap MprisPlayerAdaptor::metadata() const {
  return owner_ ? owner_->metadata() : QVariantMap{};
}

qlonglong MprisPlayerAdaptor::position() const {
  return owner_ ? owner_->positionUs() : 0;
}

bool MprisPlayerAdaptor::canGoNext() const {
  return owner_ && owner_->canGoNext();
}

bool MprisPlayerAdaptor::canGoPrevious() const {
  return owner_ && owner_->canGoPrevious();
}

bool MprisPlayerAdaptor::canPlay() const {
  return owner_ && owner_->canPlay();
}

bool MprisPlayerAdaptor::canPause() const {
  return owner_ && owner_->canPause();
}

bool MprisPlayerAdaptor::canSeek() const {
  return owner_ && owner_->canSeek();
}

void MprisPlayerAdaptor::Next() {
  if (owner_) owner_->handleNext();
}

void MprisPlayerAdaptor::Previous() {
  if (owner_) owner_->handlePrevious();
}

void MprisPlayerAdaptor::Pause() {
  if (owner_) owner_->handlePause();
}

void MprisPlayerAdaptor::PlayPause() {
  if (owner_) owner_->handlePlayPause();
}

void MprisPlayerAdaptor::Stop() {
  if (owner_) owner_->handleStop();
}

void MprisPlayerAdaptor::Play() {
  if (owner_) owner_->handlePlay();
}

void MprisPlayerAdaptor::Seek(qlonglong offsetUs) {
  if (owner_) owner_->handleSeek(offsetUs);
}

void MprisPlayerAdaptor::SetPosition(const QDBusObjectPath &trackId, qlonglong positionUs) {
  if (owner_) owner_->handleSetPosition(trackId, positionUs);
}

void MprisPlayerAdaptor::OpenUri(const QString &) {}

}  // namespace dalinira::media
