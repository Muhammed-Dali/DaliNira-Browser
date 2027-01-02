#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QWindow>

#include <functional>
#include <memory>

class LiveSpectrum;
class MediaPlayerTab;
class QWidget;
class WebAudioEffectsController;

namespace dalinira::engine {
class GeckoEngineView;
class GeckoRequest;
}

// The browser's side of one New Tab's media card: tells its page what plays
// (dalinira::media::MediaCardSources) in small messages of their own, and
// draws no sound itself: the live bars are the equalizer's (LiveSpectrum), at
// most 30 pictures a second. Nothing runs and nothing is asked for while the
// card is off or cannot be seen, and no sound is read while its source rests.
class NewTabMediaCard final : public QObject {
  Q_OBJECT

 public:
  // `icon`: a site's icon as a small data URL, or empty.
  NewTabMediaCard(dalinira::engine::GeckoEngineView *view, std::function<QString(const QUrl &)> icon, QObject *parent);
  ~NewTabMediaCard() override;

  // Whether this New Tab may have the card at all (never in private windows
  // or Tor).
  static bool isPossible(const dalinira::engine::GeckoEngineView *view);
  // The card's settings, with every change of them.
  void configure(bool shown, int barsOpacity, WebAudioEffectsController *effects);
  // A button of the card.
  void command(const QJsonObject &action);
  // The sound is being read for the bars.
  bool isListening() const { return spectrum_ != nullptr; }

 protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

 private:
  bool canBeSeen() const;
  void watch(bool on);
  void evaluate();
  void publish();
  QJsonValue card() const;
  QJsonValue look() const;
  QString art();
  MediaPlayerTab *ownPlayer(const QString &tabId) const;
  void followSound();
  void picture();

  QPointer<dalinira::engine::GeckoEngineView> view_;
  std::function<QString(const QUrl &)> icon_;
  QPointer<WebAudioEffectsController> effects_;
  bool shown_ = false;
  int barsOpacity_ = 100;
  bool watching_ = false, visible_ = false;
  QPointer<QWidget> window_;
  QPointer<QWindow> handle_;

  // What the page has: for its document `instance_`.
  QString instance_;
  QJsonValue sent_;
  double sentPosition_ = 0;
  QElapsedTimer sentAt_;
  QString sentArt_;
  QTimer artTimer_;  // the own player finds a cover a moment later
  int artTries_ = 0;

  std::unique_ptr<LiveSpectrum> spectrum_;
  QTimer frame_;
  QPointer<dalinira::engine::GeckoRequest> pending_;
};
