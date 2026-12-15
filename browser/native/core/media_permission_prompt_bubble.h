#pragma once

// Camera C2 (docs/plans/2026-12-14-camera-prompt-design.md): DaliNira's
// camera / microphone permission prompt. The user picks the camera and the
// microphone, may look at the camera (only after a click), sees the
// microphone level and chooses how long the decision is kept.

#include <QFrame>
#include <QImage>
#include <QPointer>
#include <QStringList>
#include <QUrl>

class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QToolButton;
class QWidget;
class CameraFrameSource;
class MicrophoneLevelSource;

enum class RememberDuration { UntilClosed, Day, Week, Forever };

struct MediaPromptRequest {
  QUrl origin;
  bool camera = false;
  bool microphone = false;
  QStringList cameras;  // the request's names; the host's default first
  QStringList microphones;
  QString preferredCamera;  // the last one the user allowed with
  QString preferredMicrophone;
  bool allowPersistent = true;  // false: private window, "until closed" only
};

struct MediaPromptResult {
  bool allow = false;
  RememberDuration remember = RememberDuration::UntilClosed;
  QString camera;  // "" when the request named no device
  QString microphone;
};

class MediaPermissionPromptBubble : public QFrame {
  Q_OBJECT

 public:
  explicit MediaPermissionPromptBubble(QWidget *parent = nullptr);
  ~MediaPermissionPromptBubble() override;

  // Not owned; they outlive the prompt.
  void setSources(CameraFrameSource *frames, MicrophoneLevelSource *levels);
  void setup(const MediaPromptRequest &request);
  // Stops the preview and the meter (idempotent).
  void stopDevices();
  void refreshAppearance();

  QUrl origin() const { return request_.origin; }

  // Test accessors.
  bool previewAreaVisible() const;
  bool cameraRowVisible() const;
  bool microphoneRowVisible() const;
  bool previewShown() const { return previewShown_; }
  bool previewHasImage() const;
  QString previewMessage() const;
  QString selectedCamera() const;
  QString selectedMicrophone() const;
  int rememberOptionCount() const;
  float levelDb() const { return levelDb_; }
  QString titleText() const;
  void togglePreviewForTest() { togglePreview(); }
  void selectCameraForTest(int index);
  void selectMicrophoneForTest(int index);
  void setRememberForTest(RememberDuration duration);
  void clickAllowForTest() { decide(true); }
  void clickBlockForTest() { decide(false); }

 signals:
  void decided(const MediaPromptResult &result);
  void dismissed();

 protected:
  void keyPressEvent(QKeyEvent *event) override;
  void paintEvent(QPaintEvent *event) override;
  void hideEvent(QHideEvent *event) override;

 private:
  void initializeUi();
  void togglePreview();
  void showPreviewMessage(const QString &text);
  void cameraChanged();
  void microphoneChanged();
  void decide(bool allow);
  void dismiss();
  static void fillDevices(QComboBox *combo, const QStringList &names, const QString &preferred);

  MediaPromptRequest request_;
  QPointer<CameraFrameSource> frames_;
  QPointer<MicrophoneLevelSource> levels_;
  bool previewShown_ = false;
  bool meterRunning_ = false;
  float levelDb_ = -60.0f;

  QLabel *iconLabel_ = nullptr;
  QLabel *originLabel_ = nullptr;
  QToolButton *closeBtn_ = nullptr;
  QLabel *promptTextLabel_ = nullptr;
  QWidget *previewArea_ = nullptr;
  QLabel *previewImage_ = nullptr;
  QLabel *previewMessage_ = nullptr;
  QPushButton *previewButton_ = nullptr;
  QWidget *cameraRow_ = nullptr;
  QComboBox *cameraCombo_ = nullptr;
  QWidget *microphoneRow_ = nullptr;
  QComboBox *microphoneCombo_ = nullptr;
  QProgressBar *levelBar_ = nullptr;
  QComboBox *rememberCombo_ = nullptr;
  QPushButton *blockBtn_ = nullptr;
  QPushButton *allowBtn_ = nullptr;
};
