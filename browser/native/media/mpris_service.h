#pragma once

#include <QDBusAbstractAdaptor>
#include <QDBusObjectPath>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>

namespace dalinira::media {

struct MediaSessionSnapshot {
  bool active = false;
  QString tabId;
  QString playbackState;  // "playing", "paused", "none"
  QString title;
  QString artist;
  QString album;
  QString url;
  QString artToken;       // 32-hex export token in exportsDirectory
  QStringList supportedKeys;
  bool hasPosition = false;
  double durationSec = 0.0;
  double positionSec = 0.0;
  double playbackRate = 1.0;
};

// Native Linux MPRIS2 D-Bus service for DaliNira Browser.
// Replaces Gecko's built-in MPRISServiceHandler (which clears mpris:artUrl on
// repeated metadata, omits CanSeek from PropertiesChanged, and advertises
// Firefox's bus identity). Never exposed for private or Tor tabs.
class MprisService final : public QObject {
  Q_OBJECT
 public:
  explicit MprisService(QObject *parent = nullptr, bool connectDBus = true);
  ~MprisService() override;

  void setExportsDirectory(const QString &directory);
  void applySnapshot(const MediaSessionSnapshot &snapshot);
  void clear();
  // Off: leaves the session bus at once (clear()); later snapshots are only
  // remembered. On: shows the remembered session again.
  void setEnabled(bool enabled);
  bool isEnabled() const { return enabled_; }

  bool isActive() const { return active_; }
  QString activeTabId() const { return activeTabId_; }
  QString serviceName() const { return serviceName_; }
  QString playbackStatus() const;
  double rate() const { return playbackRate_; }
  QVariantMap metadata() const;
  qlonglong positionUs() const;
  bool canGoNext() const;
  bool canGoPrevious() const;
  bool canPlay() const;
  bool canPause() const;
  bool canSeek() const;
  QString artUrl() const { return artUrl_; }
  QString trackIdPath() const;

 signals:
  void actionRequested(const QString &tabId, const QString &action, double offsetSec, double positionSec);
  void raiseRequested(const QString &tabId);
  void seeked(qlonglong positionUs);

 private:
  friend class MprisRootAdaptor;
  friend class MprisPlayerAdaptor;

  void ensureRegistered();
  void unregisterService();
  void updateArtwork(const QString &token);
  void clearArtworkFile();
  void emitPropertiesChanged(const QVariantMap &changed);

  void handleRaise();
  void handlePlay();
  void handlePause();
  void handlePlayPause();
  void handleStop();
  void handleNext();
  void handlePrevious();
  void handleSeek(qlonglong offsetUs);
  void handleSetPosition(const QDBusObjectPath &trackId, qlonglong positionUs);

  bool connectDBus_ = true;
  bool enabled_ = true;
  // The newest snapshot while switched off, and when it arrived (its
  // position moves on until the switch is turned back on).
  MediaSessionSnapshot pendingSnapshot_;
  QElapsedTimer pendingClock_;
  bool registered_ = false;
  QString serviceName_;
  QString exportsDirectory_;

  bool active_ = false;
  QString activeTabId_;
  QString playbackState_ = QStringLiteral("none");
  QString title_;
  QString artist_;
  QString album_;
  QString url_;
  QStringList supportedKeys_;
  bool hasPosition_ = false;
  qlonglong durationUs_ = 0;
  qlonglong basePositionUs_ = 0;
  double playbackRate_ = 1.0;
  QElapsedTimer positionClock_;

  QString artToken_;
  QString artFilePath_;
  QString artUrl_;
  quint64 artCounter_ = 0;
  quint64 trackCounter_ = 1;
};

class MprisRootAdaptor final : public QDBusAbstractAdaptor {
  Q_OBJECT
  Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2")
  Q_PROPERTY(bool CanQuit READ canQuit)
  Q_PROPERTY(bool CanRaise READ canRaise)
  Q_PROPERTY(bool HasTrackList READ hasTrackList)
  Q_PROPERTY(QString Identity READ identity)
  Q_PROPERTY(QString DesktopEntry READ desktopEntry)
  Q_PROPERTY(QStringList SupportedUriSchemes READ supportedUriSchemes)
  Q_PROPERTY(QStringList SupportedMimeTypes READ supportedMimeTypes)
 public:
  explicit MprisRootAdaptor(MprisService *owner);

  bool canQuit() const { return false; }
  bool canRaise() const { return true; }
  bool hasTrackList() const { return false; }
  QString identity() const;
  QString desktopEntry() const;
  QStringList supportedUriSchemes() const { return {}; }
  QStringList supportedMimeTypes() const { return {}; }

 public slots:
  void Raise();
  void Quit();

 private:
  MprisService *owner_ = nullptr;
};

class MprisPlayerAdaptor final : public QDBusAbstractAdaptor {
  Q_OBJECT
  Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2.Player")
  Q_PROPERTY(QString PlaybackStatus READ playbackStatus)
  Q_PROPERTY(double Rate READ rate WRITE setRate)
  Q_PROPERTY(double MinimumRate READ minimumRate)
  Q_PROPERTY(double MaximumRate READ maximumRate)
  Q_PROPERTY(QVariantMap Metadata READ metadata)
  Q_PROPERTY(double Volume READ volume WRITE setVolume)
  Q_PROPERTY(qlonglong Position READ position)
  Q_PROPERTY(bool CanGoNext READ canGoNext)
  Q_PROPERTY(bool CanGoPrevious READ canGoPrevious)
  Q_PROPERTY(bool CanPlay READ canPlay)
  Q_PROPERTY(bool CanPause READ canPause)
  Q_PROPERTY(bool CanSeek READ canSeek)
  Q_PROPERTY(bool CanControl READ canControl)
 public:
  explicit MprisPlayerAdaptor(MprisService *owner);

  QString playbackStatus() const;
  double rate() const;
  void setRate(double) {}
  double minimumRate() const { return 0.25; }
  double maximumRate() const { return 4.0; }
  QVariantMap metadata() const;
  double volume() const { return 1.0; }
  void setVolume(double) {}
  qlonglong position() const;
  bool canGoNext() const;
  bool canGoPrevious() const;
  bool canPlay() const;
  bool canPause() const;
  bool canSeek() const;
  bool canControl() const { return true; }

 public slots:
  void Next();
  void Previous();
  void Pause();
  void PlayPause();
  void Stop();
  void Play();
  void Seek(qlonglong offsetUs);
  void SetPosition(const QDBusObjectPath &trackId, qlonglong positionUs);
  void OpenUri(const QString &uri);

 signals:
  void Seeked(qlonglong positionUs);

 private:
  MprisService *owner_ = nullptr;
};

}  // namespace dalinira::media
