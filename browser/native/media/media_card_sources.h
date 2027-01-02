#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QUrl>

namespace dalinira::media {

// What plays in the tabs, for the New Tab's media card: the engine host's list
// ("media-sources"), and which one of them the card shows. Without a choice
// that is the one the user started last. One the user chose or controlled on
// the card stays until its tab closes or something else is started.
// Kept in memory only. The page knows a source by a passing id.
class MediaCardSources final : public QObject {
  Q_OBJECT

 public:
  struct Source {
    QString tabId;
    QString id;  // for the page: 16 hex digits, new for another site in the tab
    bool playing = false;
    int started = 0;  // grows with everything the user starts
    QString title, artist;
    QUrl origin;  // "https://example.org/"
    QString artId;
    QStringList keys;
    bool hasPosition = false;
    double duration = 0, position = 0, rate = 1;
  };

  explicit MediaCardSources(QObject *parent = nullptr);

  // The exact shape of the host's two messages.
  static bool isValidSourcesEvent(const QJsonObject &message);
  static bool isValidArtEvent(const QJsonObject &message);

  // The list is asked for only while a card can be seen (`who`: the card).
  void setWanted(QObject *who, bool wanted);
  bool isWanted() const { return !wanting_.isEmpty(); }
  // The host's messages, already validated.
  void apply(const QJsonObject &message);
  void applyArt(const QJsonObject &message);
  void tabClosed(const QString &tabId);
  // The host is gone; a new one is asked again.
  void clear();
  void hostReady();

  const QList<Source> &sources() const { return sources_; }
  const Source *shown() const { return find(shownTab_); }
  double positionNow(const Source &source) const;
  // The shown source's cover, "data:image/jpeg;base64,…", or empty.
  QString art() const;
  // The desktop asks for less motion.
  bool reducedMotion() const { return reducedMotion_; }

  static bool canStep(const Source &source, bool forward);
  static bool canSeek(const Source &source);
  // TikTok, Instagram, X and the like: nothing of theirs is on the card.
  static bool isSocialSite(const QUrl &origin);

  // A button of the card, for the source the user saw; false when that one is
  // gone or cannot do it. Nothing else is touched then. `position`: where
  // "seek" goes, in seconds.
  bool command(const QString &id, const QString &op, double position = 0);

 signals:
  void changed();  // the shown source, the list or the cover
  void requestSources(bool wanted, const QString &artTab);
  void actionRequested(const QString &tabId, const QString &action, double positionSec);
  void raiseRequested(const QString &tabId);

 private:
  const Source *find(const QString &tabId) const;
  void choose();
  void hold(const QString &tabId);
  void request();

  QSet<QObject *> wanting_;
  QList<Source> sources_;
  QElapsedTimer sinceReport_;
  QString shownTab_, heldTab_;
  int heldStart_ = 0;  // the newest start when the user chose
  bool asked_ = false;
  QString askedTab_;
  QString artId_, art_;
  bool reducedMotion_ = false;
  QTimer gone_;  // a tab between two songs may have no media for a moment
  QString goneTab_;
};

}  // namespace dalinira::media
