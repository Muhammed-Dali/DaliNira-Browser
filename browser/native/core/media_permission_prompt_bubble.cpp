#include "core/media_permission_prompt_bubble.h"

#include <QComboBox>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QStyleOption>
#include <QToolButton>
#include <QVBoxLayout>

#include "audio/microphone_level_probe.h"
#include "core/browser_icons.h"
#include "core/site_permission_prompt_bubble.h"
#include "i18n/i18n.h"
#include "media/camera_preview_source.h"

namespace {
constexpr float kFloorDb = -60.0f;
constexpr int kPreviewHeight = 196;  // 16:9 of the content width

QString mediaStyleSheet(bool light) {
  // The parts SitePermissionPromptBubble's look has no rule for.
  return light ? QStringLiteral(
                     "QWidget#media-preview-area { background-color: #eef2f7; border: 1px solid #d9e2ec;"
                     "  border-radius: 9px; }"
                     "QLabel#media-preview-message { color: #5b6d80; font-size: 12px; }"
                     "QPushButton#media-preview-btn { background-color: #ffffff; border: 1px solid #c2ceda;"
                     "  color: #17212b; min-height: 28px; }"
                     "QPushButton#media-preview-btn:hover { background-color: #dce6f0; }"
                     "QComboBox { font-size: 12px; min-height: 28px; padding: 2px 8px; border-radius: 7px;"
                     "  border: 1px solid #c2ceda; background-color: #ffffff; color: #17212b; }"
                     "QLabel#media-remember-label { font-size: 12px; color: #465769; }"
                     "QProgressBar#media-level-bar { border: none; border-radius: 2px; background-color: #e3e9f0; }"
                     "QProgressBar#media-level-bar::chunk { border-radius: 2px; background-color: #1873d1; }")
               : QStringLiteral(
                     "QWidget#media-preview-area { background-color: #121821; border: 1px solid #293645;"
                     "  border-radius: 9px; }"
                     "QLabel#media-preview-message { color: #9cb0c6; font-size: 12px; }"
                     "QPushButton#media-preview-btn { background-color: #1a232d; border: 1px solid #334354;"
                     "  color: #d1dce7; min-height: 28px; }"
                     "QPushButton#media-preview-btn:hover { background-color: #23303e; }"
                     "QComboBox { font-size: 12px; min-height: 28px; padding: 2px 8px; border-radius: 7px;"
                     "  border: 1px solid #334354; background-color: #1a232d; color: #e4ebf5; }"
                     "QLabel#media-remember-label { font-size: 12px; color: #cbd7e4; }"
                     "QProgressBar#media-level-bar { border: none; border-radius: 2px; background-color: #233040; }"
                     "QProgressBar#media-level-bar::chunk { border-radius: 2px; background-color: #58a6c7; }");
}
}  // namespace

MediaPermissionPromptBubble::MediaPermissionPromptBubble(QWidget *parent) : QFrame(parent, Qt::FramelessWindowHint) {
  initializeUi();
}

MediaPermissionPromptBubble::~MediaPermissionPromptBubble() { stopDevices(); }

void MediaPermissionPromptBubble::initializeUi() {
  setObjectName(QStringLiteral("media-permission-prompt-bubble"));
  setAttribute(Qt::WA_StyledBackground, true);
  setFixedWidth(380);
  auto *shadow = new QGraphicsDropShadowEffect(this);
  shadow->setBlurRadius(20);
  shadow->setOffset(0, 8);
  setGraphicsEffect(shadow);

  auto *main = new QVBoxLayout(this);
  main->setContentsMargins(16, 14, 16, 14);
  main->setSpacing(8);

  auto *header = new QHBoxLayout;
  header->setSpacing(10);
  iconLabel_ = new QLabel(this);
  iconLabel_->setFixedSize(20, 20);
  iconLabel_->setAlignment(Qt::AlignCenter);
  header->addWidget(iconLabel_);
  originLabel_ = new QLabel(this);
  originLabel_->setObjectName(QStringLiteral("permission-origin-label"));
  header->addWidget(originLabel_, 1);
  closeBtn_ = new QToolButton(this);
  closeBtn_->setObjectName(QStringLiteral("permission-close-btn"));
  closeBtn_->setText(QStringLiteral("✕"));
  closeBtn_->setToolTip(I18n::text(QStringLiteral("permission.close_tooltip")));
  closeBtn_->setAccessibleName(I18n::text(QStringLiteral("permission.close_acc")));
  header->addWidget(closeBtn_, 0, Qt::AlignRight);
  main->addLayout(header);

  promptTextLabel_ = new QLabel(this);
  promptTextLabel_->setObjectName(QStringLiteral("permission-prompt-label"));
  promptTextLabel_->setWordWrap(true);
  main->addWidget(promptTextLabel_);

  // The preview: empty until "Ön izlemeyi göster".
  previewArea_ = new QWidget(this);
  previewArea_->setObjectName(QStringLiteral("media-preview-area"));
  previewArea_->setAttribute(Qt::WA_StyledBackground, true);
  previewArea_->setFixedHeight(kPreviewHeight);
  auto *preview = new QVBoxLayout(previewArea_);
  preview->setContentsMargins(6, 6, 6, 8);
  preview->setSpacing(6);
  previewImage_ = new QLabel(previewArea_);
  previewImage_->setAlignment(Qt::AlignCenter);
  previewImage_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
  previewImage_->hide();
  preview->addWidget(previewImage_, 1);
  previewMessage_ = new QLabel(previewArea_);
  previewMessage_->setObjectName(QStringLiteral("media-preview-message"));
  previewMessage_->setAlignment(Qt::AlignCenter);
  previewMessage_->hide();
  preview->addWidget(previewMessage_, 1);
  previewButton_ = new QPushButton(previewArea_);
  previewButton_->setObjectName(QStringLiteral("media-preview-btn"));
  preview->addWidget(previewButton_, 0, Qt::AlignHCenter | Qt::AlignBottom);
  main->addWidget(previewArea_);

  const auto deviceRow = [this](BrowserIcon icon, const char *accKey, QComboBox *&combo) {
    auto *row = new QWidget(this);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);
    auto *glyph = new QLabel(row);
    glyph->setFixedSize(18, 18);
    glyph->setPixmap(BrowserIcons::icon(icon).pixmap(QSize(16, 16)));
    layout->addWidget(glyph);
    combo = new QComboBox(row);
    combo->setAccessibleName(I18n::text(QString::fromLatin1(accKey)));
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(12);
    layout->addWidget(combo, 1);
    return row;
  };
  cameraRow_ = deviceRow(BrowserIcon::Camera, "permission.camera_device_acc", cameraCombo_);
  main->addWidget(cameraRow_);
  microphoneRow_ = new QWidget(this);
  auto *micLayout = new QVBoxLayout(microphoneRow_);
  micLayout->setContentsMargins(0, 0, 0, 0);
  micLayout->setSpacing(5);
  micLayout->addWidget(deviceRow(BrowserIcon::Microphone, "permission.microphone_device_acc", microphoneCombo_));
  levelBar_ = new QProgressBar(microphoneRow_);
  levelBar_->setObjectName(QStringLiteral("media-level-bar"));
  levelBar_->setAccessibleName(I18n::text(QStringLiteral("permission.microphone_level_acc")));
  levelBar_->setRange(0, 60);
  levelBar_->setValue(0);
  levelBar_->setTextVisible(false);
  levelBar_->setFixedHeight(4);
  levelBar_->setContentsMargins(26, 0, 0, 0);
  auto *barRow = new QHBoxLayout;
  barRow->setContentsMargins(26, 0, 0, 0);
  barRow->addWidget(levelBar_);
  micLayout->addLayout(barRow);
  main->addWidget(microphoneRow_);

  auto *remember = new QHBoxLayout;
  remember->setSpacing(8);
  auto *rememberLabel = new QLabel(I18n::text(QStringLiteral("permission.remember_label")), this);
  rememberLabel->setObjectName(QStringLiteral("media-remember-label"));
  remember->addWidget(rememberLabel);
  rememberCombo_ = new QComboBox(this);
  rememberCombo_->setAccessibleName(I18n::text(QStringLiteral("permission.remember_label")));
  remember->addWidget(rememberCombo_, 1);
  main->addLayout(remember);

  auto *buttons = new QHBoxLayout;
  buttons->setSpacing(8);
  buttons->addStretch(1);
  blockBtn_ = new QPushButton(I18n::text(QStringLiteral("permission.block")), this);
  blockBtn_->setObjectName(QStringLiteral("permission-block-btn"));
  blockBtn_->setAccessibleName(I18n::text(QStringLiteral("permission.block_acc")));
  buttons->addWidget(blockBtn_);
  allowBtn_ = new QPushButton(I18n::text(QStringLiteral("permission.allow")), this);
  // The primary button: the prompt's "allow" look.
  allowBtn_->setObjectName(QStringLiteral("permission-allow-visit-btn"));
  allowBtn_->setAccessibleName(I18n::text(QStringLiteral("permission.allow_acc")));
  allowBtn_->setDefault(true);
  buttons->addWidget(allowBtn_);
  main->addLayout(buttons);

  connect(previewButton_, &QPushButton::clicked, this, [this] { togglePreview(); });
  connect(cameraCombo_, &QComboBox::currentIndexChanged, this, [this] { cameraChanged(); });
  connect(microphoneCombo_, &QComboBox::currentIndexChanged, this, [this] { microphoneChanged(); });
  connect(allowBtn_, &QPushButton::clicked, this, [this] { decide(true); });
  connect(blockBtn_, &QPushButton::clicked, this, [this] { decide(false); });
  connect(closeBtn_, &QToolButton::clicked, this, [this] { dismiss(); });
  refreshAppearance();
}

void MediaPermissionPromptBubble::refreshAppearance() {
  const bool light = SitePermissionPromptBubble::lightAppearance();
  if (auto *shadow = qobject_cast<QGraphicsDropShadowEffect *>(graphicsEffect()))
    shadow->setColor(light ? QColor(15, 23, 42, 50) : QColor(0, 0, 0, 190));
  setStyleSheet(SitePermissionPromptBubble::styleSheetFor(light, objectName()) + mediaStyleSheet(light));
}

void MediaPermissionPromptBubble::setSources(CameraFrameSource *frames, MicrophoneLevelSource *levels) {
  stopDevices();
  if (frames_) disconnect(frames_, nullptr, this, nullptr);
  if (levels_) disconnect(levels_, nullptr, this, nullptr);
  frames_ = frames;
  levels_ = levels;
  if (frames_) {
    connect(frames_, &CameraFrameSource::frameReady, this, [this](const QImage &frame) {
      if (!previewShown_ || frame.isNull()) return;
      previewMessage_->hide();
      previewImage_->show();
      const QSize box = previewImage_->size().isEmpty() ? QSize(340, kPreviewHeight - 50) : previewImage_->size();
      previewImage_->setPixmap(QPixmap::fromImage(frame.scaled(box, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    });
    connect(frames_, &CameraFrameSource::failed, this, [this] {
      if (previewShown_) showPreviewMessage(I18n::text(QStringLiteral("permission.preview_unavailable")));
    });
  }
  if (levels_) {
    connect(levels_, &MicrophoneLevelSource::levelChanged, this, [this](float db) {
      if (!meterRunning_) return;
      levelDb_ = qBound(kFloorDb, db, 0.0f);
      levelBar_->setValue(int(levelDb_ - kFloorDb + 0.5f));
    });
  }
}

void MediaPermissionPromptBubble::fillDevices(QComboBox *combo, const QStringList &names, const QString &preferred) {
  const QSignalBlocker block(combo);
  combo->clear();
  if (names.isEmpty()) {
    combo->addItem(I18n::text(QStringLiteral("permission.device_default")), QString());
    combo->setEnabled(false);
    return;
  }
  combo->setEnabled(names.size() > 1);
  for (const QString &name : names) combo->addItem(name, name);
  const int at = preferred.isEmpty() ? -1 : int(names.indexOf(preferred));
  combo->setCurrentIndex(at >= 0 ? at : 0);
}

void MediaPermissionPromptBubble::setup(const MediaPromptRequest &request) {
  stopDevices();
  request_ = request;
  refreshAppearance();
  const QString host = SitePermissionPromptBubble::displayHost(request.origin);
  originLabel_->setText(host);
  const char *feature = request.camera && request.microphone ? "permission.camera_microphone"
                        : request.camera                     ? "permission.camera"
                                                             : "permission.microphone";
  promptTextLabel_->setText(
      I18n::text(QStringLiteral("permission.prompt_title")).arg(host, I18n::text(QString::fromLatin1(feature))));
  iconLabel_->setPixmap(BrowserIcons::icon(request.camera ? BrowserIcon::Camera : BrowserIcon::Microphone)
                            .pixmap(QSize(18, 18)));

  previewArea_->setVisible(request.camera);
  cameraRow_->setVisible(request.camera);
  microphoneRow_->setVisible(request.microphone);
  fillDevices(cameraCombo_, request.camera ? request.cameras : QStringList(), request.preferredCamera);
  fillDevices(microphoneCombo_, request.microphone ? request.microphones : QStringList(), request.preferredMicrophone);
  previewImage_->clear();
  previewImage_->hide();
  previewMessage_->hide();
  previewButton_->setText(I18n::text(QStringLiteral("permission.preview_show")));
  levelDb_ = kFloorDb;
  levelBar_->setValue(0);

  {
    const QSignalBlocker block(rememberCombo_);
    rememberCombo_->clear();
    rememberCombo_->addItem(I18n::text(QStringLiteral("permission.remember_until_closed")),
                            int(RememberDuration::UntilClosed));
    if (request.allowPersistent) {
      rememberCombo_->addItem(I18n::text(QStringLiteral("permission.remember_day")), int(RememberDuration::Day));
      rememberCombo_->addItem(I18n::text(QStringLiteral("permission.remember_week")), int(RememberDuration::Week));
      rememberCombo_->addItem(I18n::text(QStringLiteral("permission.remember_forever")), int(RememberDuration::Forever));
    }
    rememberCombo_->setCurrentIndex(0);
    rememberCombo_->setEnabled(request.allowPersistent);
  }

  // The meter runs while the prompt is open; the camera only after a click.
  if (request.microphone && levels_) {
    meterRunning_ = true;
    levels_->start(selectedMicrophone());
  }
  allowBtn_->setFocus();
  adjustSize();
}

void MediaPermissionPromptBubble::stopDevices() {
  if (previewShown_ || (frames_ && frames_->running())) {
    if (frames_) frames_->stop();
  }
  previewShown_ = false;
  if (meterRunning_ && levels_) levels_->stop();
  meterRunning_ = false;
  if (previewButton_) previewButton_->setText(I18n::text(QStringLiteral("permission.preview_show")));
  if (previewImage_) {
    previewImage_->clear();
    previewImage_->hide();
  }
}

void MediaPermissionPromptBubble::togglePreview() {
  if (!request_.camera || !frames_) return;
  if (previewShown_) {
    frames_->stop();
    previewShown_ = false;
    previewImage_->clear();
    previewImage_->hide();
    previewMessage_->hide();
    previewButton_->setText(I18n::text(QStringLiteral("permission.preview_show")));
    return;
  }
  previewShown_ = true;
  previewMessage_->hide();
  previewButton_->setText(I18n::text(QStringLiteral("permission.preview_hide")));
  frames_->start(selectedCamera());
}

void MediaPermissionPromptBubble::showPreviewMessage(const QString &text) {
  previewImage_->clear();
  previewImage_->hide();
  previewMessage_->setText(text);
  previewMessage_->show();
}

void MediaPermissionPromptBubble::cameraChanged() {
  if (!previewShown_ || !frames_) return;
  frames_->stop();
  previewImage_->clear();
  previewMessage_->hide();
  frames_->start(selectedCamera());
}

void MediaPermissionPromptBubble::microphoneChanged() {
  if (!meterRunning_ || !levels_) return;
  levels_->stop();
  levelDb_ = kFloorDb;
  levelBar_->setValue(0);
  levels_->start(selectedMicrophone());
}

void MediaPermissionPromptBubble::decide(bool allow) {
  MediaPromptResult result;
  result.allow = allow;
  result.remember = RememberDuration(rememberCombo_->currentData().toInt());
  result.camera = request_.camera ? selectedCamera() : QString();
  result.microphone = request_.microphone ? selectedMicrophone() : QString();
  // The site must find the camera free: DaliNira lets go first.
  stopDevices();
  emit decided(result);
  hide();
}

void MediaPermissionPromptBubble::dismiss() {
  stopDevices();
  emit dismissed();
  hide();
}

bool MediaPermissionPromptBubble::previewAreaVisible() const { return !previewArea_->isHidden(); }
bool MediaPermissionPromptBubble::cameraRowVisible() const { return !cameraRow_->isHidden(); }
bool MediaPermissionPromptBubble::microphoneRowVisible() const { return !microphoneRow_->isHidden(); }
bool MediaPermissionPromptBubble::previewHasImage() const {
  return previewShown_ && !previewImage_->isHidden() && !previewImage_->pixmap().isNull();
}
QString MediaPermissionPromptBubble::previewMessage() const {
  return previewMessage_->isHidden() ? QString() : previewMessage_->text();
}
QString MediaPermissionPromptBubble::selectedCamera() const { return cameraCombo_->currentData().toString(); }
QString MediaPermissionPromptBubble::selectedMicrophone() const { return microphoneCombo_->currentData().toString(); }
int MediaPermissionPromptBubble::rememberOptionCount() const { return rememberCombo_->count(); }
QString MediaPermissionPromptBubble::titleText() const { return promptTextLabel_->text(); }
void MediaPermissionPromptBubble::selectCameraForTest(int index) { cameraCombo_->setCurrentIndex(index); }
void MediaPermissionPromptBubble::selectMicrophoneForTest(int index) { microphoneCombo_->setCurrentIndex(index); }
void MediaPermissionPromptBubble::setRememberForTest(RememberDuration duration) {
  const int at = rememberCombo_->findData(int(duration));
  if (at >= 0) rememberCombo_->setCurrentIndex(at);
}

void MediaPermissionPromptBubble::keyPressEvent(QKeyEvent *event) {
  if (event->key() == Qt::Key_Escape) {
    event->accept();
    dismiss();
    return;
  }
  QFrame::keyPressEvent(event);
}

void MediaPermissionPromptBubble::hideEvent(QHideEvent *event) {
  stopDevices();  // never hold the camera or the microphone behind a hidden prompt
  QFrame::hideEvent(event);
}

void MediaPermissionPromptBubble::paintEvent(QPaintEvent *event) {
  QStyleOption opt;
  opt.initFrom(this);
  QPainter p(this);
  style()->drawPrimitive(QStyle::PE_Widget, &opt, &p, this);
  QFrame::paintEvent(event);
}
