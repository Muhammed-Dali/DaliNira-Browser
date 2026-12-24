#pragma once

#include <QPointer>
#include <QTimer>
#include <QWidget>

#include "local_media_routing.h"

class BrowserProfileService;
class GeneralDownloadManager;
class MediaDownloadService;
class QFileDialog;
class QFrame;
class QLabel;
class QPushButton;
class QVBoxLayout;

// The "Media Player" tab: music and videos of this computer. It exists only
// while its tab is open. A file is opened only when the user picked it in the
// dialog, dropped it here from another application, or downloaded it; its
// content must be audio or video (LocalMediaRouting::chosenFileRequest).
class MediaPlayerPage final : public QWidget {
  Q_OBJECT
 public:
  // privateWindow: the file dialog leaves no trace of the visited folders.
  MediaPlayerPage(MediaDownloadService *service, BrowserProfileService *profileService, bool privateWindow,
                  QWidget *parent = nullptr);

  // The user's own choice; false (and a message) for anything but media.
  bool openChosenFile(const QString &path);

 signals:
  void openRequested(const LocalMediaOpenRequest &request);

 protected:
  void dragEnterEvent(QDragEnterEvent *event) override;
  void dragLeaveEvent(QDragLeaveEvent *event) override;
  void dropEvent(QDropEvent *event) override;
  void showEvent(QShowEvent *event) override;

 private:
  void chooseFile();
  void refreshList();
  void setDropHighlight(bool on);
  void showMessage(const QString &text);

  MediaDownloadService *service_ = nullptr;
  GeneralDownloadManager *generalDownloads_ = nullptr;
  bool privateWindow_ = false;
  QPushButton *openButton_ = nullptr;
  QFrame *dropCard_ = nullptr;
  QLabel *message_ = nullptr;
  QVBoxLayout *listLayout_ = nullptr;
  QPointer<QFileDialog> dialog_;
  QTimer refreshTimer_;
  QStringList shown_;  // what the list was built from
};
