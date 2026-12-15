// Camera C2: the prompt's V4L2 preview reader. Pure conversions and the
// name -> device mapping; no camera is opened. Non-aborting checks: an abort
// would leave a core dump.
#include <QBuffer>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QImage>
#include <QThread>

#include <linux/videodev2.h>

#include <iostream>
#include <vector>

#include "media/camera_preview_source.h"

namespace {
int failures = 0;
void check(bool ok, const char *what) {
  if (!ok) {
    ++failures;
    std::cout << "FAIL " << what << std::endl;
  }
}
bool within(int v, int lo, int hi) { return v >= lo && v <= hi; }
}  // namespace

int main(int argc, char **argv) {
  QGuiApplication app(argc, argv);
  using namespace camerapreview;

  // YUYV 2x2 gray (Y=128, U=V=128).
  {
    const std::vector<uchar> gray = {128, 128, 128, 128, 128, 128, 128, 128};
    const QImage image = convertFrame(V4L2_PIX_FMT_YUYV, gray.data(), int(gray.size()), 2, 2, 4);
    check(!image.isNull() && image.size() == QSize(2, 2), "YUYV gray converts");
    bool allGray = !image.isNull();
    for (int y = 0; y < image.height(); ++y)
      for (int x = 0; x < image.width(); ++x) {
        const QColor c = image.pixelColor(x, y);
        allGray = allGray && within(c.red(), 126, 130) && within(c.green(), 126, 130) && within(c.blue(), 126, 130);
      }
    check(allGray, "YUYV gray is gray");
  }
  // YUYV pure red (Y=81, U=90, V=240).
  {
    const std::vector<uchar> red = {81, 90, 81, 240, 81, 90, 81, 240};
    const QImage image = convertFrame(V4L2_PIX_FMT_YUYV, red.data(), int(red.size()), 2, 2, 4);
    const QColor c = image.isNull() ? QColor() : image.pixelColor(1, 1);
    check(!image.isNull() && c.red() >= 230 && c.green() <= 30 && c.blue() <= 30, "YUYV red is red");
  }
  // YUV420 (I420) and NV12 2x2 gray.
  for (const quint32 fourcc : {quint32(V4L2_PIX_FMT_YUV420), quint32(V4L2_PIX_FMT_NV12)}) {
    const std::vector<uchar> gray(6, 128);
    const QImage image = convertFrame(fourcc, gray.data(), int(gray.size()), 2, 2, 2);
    const QColor c = image.isNull() ? QColor() : image.pixelColor(0, 1);
    check(!image.isNull() && image.size() == QSize(2, 2) && within(c.red(), 126, 130) && within(c.green(), 126, 130) &&
              within(c.blue(), 126, 130),
          fourcc == V4L2_PIX_FMT_NV12 ? "NV12 gray" : "I420 gray");
  }
  // MJPEG: a real JPEG.
  {
    QImage source(8, 8, QImage::Format_RGB32);
    source.fill(QColor(255, 0, 0));
    QByteArray jpeg;
    QBuffer buffer(&jpeg);
    buffer.open(QIODevice::WriteOnly);
    check(source.save(&buffer, "JPEG", 95), "JPEG encoder present");
    const QImage image = convertFrame(V4L2_PIX_FMT_MJPEG, reinterpret_cast<const uchar *>(jpeg.constData()),
                                      int(jpeg.size()), 8, 8, 0);
    check(!image.isNull() && image.size() == QSize(8, 8) && image.pixelColor(4, 4).red() >= 200, "MJPEG decodes");
  }
  // Malformed input: unknown format, short buffer, stride too small.
  {
    const std::vector<uchar> bytes(8, 128);
    check(convertFrame(0x31323334, bytes.data(), 8, 2, 2, 4).isNull(), "unknown fourcc is null");
    check(convertFrame(V4L2_PIX_FMT_YUYV, bytes.data(), 7, 2, 2, 4).isNull(), "short YUYV is null");
    check(convertFrame(V4L2_PIX_FMT_YUYV, bytes.data(), 8, 2, 2, 3).isNull(), "YUYV stride < width*2 is null");
    check(convertFrame(V4L2_PIX_FMT_NV12, bytes.data(), 5, 2, 2, 2).isNull(), "short NV12 is null");
    check(convertFrame(V4L2_PIX_FMT_YUYV, bytes.data(), 8, 0, 2, 4).isNull(), "zero width is null");
    check(convertFrame(V4L2_PIX_FMT_YUYV, nullptr, 8, 2, 2, 4).isNull(), "null data is null");
    check(convertFrame(V4L2_PIX_FMT_MJPEG, bytes.data(), 8, 2, 2, 0).isNull(), "garbage MJPEG is null");
  }
  // Name -> device: the first capture device with that card.
  {
    const QList<DeviceInfo> devices = {{"/dev/video1", "Other", true},
                                       {"/dev/video2", "DaliNira Test", false},
                                       {"/dev/video3", "DaliNira Test", true},
                                       {"/dev/video4", "DaliNira Test", true}};
    check(devicePathForName("DaliNira Test", devices) == QLatin1String("/dev/video3"), "first capture match");
    check(devicePathForName("Nope", devices).isEmpty(), "unknown name has no device");
    check(devicePathForName("", devices).isEmpty(), "empty name has no device");
  }
  // A camera that does not exist: failed() soon, not running.
  {
    V4l2CameraPreviewSource source;
    bool failed = false;
    QObject::connect(&source, &CameraFrameSource::failed, [&] { failed = true; });
    source.start(QStringLiteral("no such camera ☃"));
    QElapsedTimer timer;
    timer.start();
    while (!failed && timer.elapsed() < 1000) {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
      QThread::msleep(5);
    }
    check(failed, "unknown camera fails within 1 s");
    check(!source.running(), "unknown camera is not running");
    source.stop();
    check(!source.running(), "stop is idempotent");
  }

  if (failures) return 1;
  std::cout << "PASS camera preview: YUYV/I420/NV12/MJPEG conversion, malformed frames, name mapping, missing camera"
            << std::endl;
  return 0;
}
