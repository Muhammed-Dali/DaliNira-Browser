#pragma once

#include <QHash>
#include <QJsonArray>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>

#include <memory>
#include <optional>

#include "local_media_routing.h"

class BrowserProfileService;
class GeneralDownloadManager;
class LocalMediaDelivery;
class MediaDownloadService;
class QDropEvent;
class QFileDialog;
class QTcpSocket;
class WebAudioEffectsController;

namespace dalinira::audio {
class SpectrumTap;
}

// The browser's side of the "Media Player" tab: the page's server with its
// list, the file and folder dialogs, files dropped on the page, the finished
// downloads and the look of the live bars. A child of the tab's view, so
// everything ends with the tab. A file gets into the list only when the user
// picked it, dropped it here from another application, or downloaded it.
class MediaPlayerTab final : public QObject {
  Q_OBJECT
 public:
  struct Services {
    MediaDownloadService *mediaDownload = nullptr;
    BrowserProfileService *profile = nullptr;
    WebAudioEffectsController *audioEffects = nullptr;
    bool privateWindow = false;  // the dialogs leave no trace of the visited folders
  };
  explicit MediaPlayerTab(const Services &services, QObject *parent = nullptr);
  ~MediaPlayerTab() override;

  // The page's address; empty when it cannot be served.
  QUrl start();
  // The tab's page, on which files are dropped; it owns this object from now on.
  void attach(QWidget *view);
  LocalMediaDelivery *delivery() const { return delivery_; }

 protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

 private:
  struct Download {
    int id = 0;
    LocalMediaOpenRequest request;
    QString meta;
  };
  QList<Download> downloads() const;
  QJsonArray downloadList() const;
  void chooseDownload(int id, bool play);
  void openDialog(bool folder);
  // The sound after the effects; null while they are off.
  std::shared_ptr<dalinira::audio::SpectrumTap> liveSound() const;
  bool sendLive(QTcpSocket *socket);
  bool overPage(QObject *watched, const QDropEvent *event) const;

  Services services_;
  QPointer<MediaDownloadService> mediaDownload_;
  QPointer<GeneralDownloadManager> generalDownloads_;
  QPointer<WebAudioEffectsController> audioEffects_;
  LocalMediaDelivery *delivery_;
  QPointer<QWidget> view_;
  QPointer<QFileDialog> dialog_;
  QTimer downloadsTimer_;
  QJsonArray shownDownloads_;
  mutable QHash<QString, int> downloadIds_;  // by path; the page sees the number only
  bool dragging_ = false;
  // As the page knows them.
  QString shownColour_;
  bool shownLive_ = false;
};
