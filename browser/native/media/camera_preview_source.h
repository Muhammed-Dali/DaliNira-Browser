#pragma once

// Camera C2 (docs/plans/2026-12-14-camera-prompt-design.md): the permission
// prompt's camera preview. DaliNira opens the camera itself, read-only, only
// after the user's click, and closes it before the site is allowed.

#include <QImage>
#include <QList>
#include <QObject>
#include <QString>

#include <atomic>
#include <memory>
#include <thread>

// A source of preview frames (the V4L2 reader; fakes in tests).
class CameraFrameSource : public QObject {
  Q_OBJECT
 public:
  using QObject::QObject;
  // Starts the camera Gecko calls `deviceName`; a no-op when already on it.
  virtual void start(const QString &deviceName) = 0;
  // Synchronous: the device is closed when this returns.
  virtual void stop() = 0;
  virtual bool running() const = 0;

 signals:
  void frameReady(const QImage &frame);
  void failed();  // the camera cannot be opened, or stopped delivering
};

namespace camerapreview {

struct DeviceInfo {
  QString path;
  QString card;  // VIDIOC_QUERYCAP card: the name Gecko shows
  bool capture = false;
};

// /dev/video0..63, QUERYCAP only.
QList<DeviceInfo> enumerateDevices();
// The first capture device whose card is `name`; empty when none.
QString devicePathForName(const QString &name, const QList<DeviceInfo> &devices);
// One V4L2 frame as an RGB image: YUYV, YUV420 (I420), NV12, MJPEG/JPEG.
// Null for an unknown format or a short or malformed buffer.
QImage convertFrame(quint32 fourcc, const uchar *data, int size, int width, int height, int bytesPerLine);

}  // namespace camerapreview

class V4l2CameraPreviewSource final : public CameraFrameSource {
  Q_OBJECT
 public:
  explicit V4l2CameraPreviewSource(QObject *parent = nullptr);
  ~V4l2CameraPreviewSource() override;
  void start(const QString &deviceName) override;
  void stop() override;
  bool running() const override;

 private:
  void run(QString path, quint64 generation);

  QString device_;
  std::thread worker_;
  std::shared_ptr<std::atomic<bool>> quit_;
  std::atomic<quint64> generation_{0};
};
