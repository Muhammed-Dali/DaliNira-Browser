#include "media/camera_preview_source.h"

#include <QMetaObject>
#include <QPointer>
#include <QTimer>

#include <linux/videodev2.h>

#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace {

int xioctl(int fd, unsigned long request, void *arg) {
  int r;
  do r = ::ioctl(fd, request, arg);
  while (r < 0 && errno == EINTR);
  return r;
}

inline uchar clamp8(int v) { return uchar(v < 0 ? 0 : (v > 255 ? 255 : v)); }

// BT.601 limited range, fixed point (x1024).
inline QRgb yuvToRgb(int y, int u, int v) {
  const int c = 1192 * (y - 16), d = u - 128, e = v - 128;
  return qRgb(clamp8((c + 1634 * e + 512) >> 10), clamp8((c - 833 * e - 400 * d + 512) >> 10),
              clamp8((c + 2066 * d + 512) >> 10));
}

bool supported(quint32 fourcc) {
  return fourcc == V4L2_PIX_FMT_YUYV || fourcc == V4L2_PIX_FMT_YUV420 || fourcc == V4L2_PIX_FMT_NV12 ||
         fourcc == V4L2_PIX_FMT_MJPEG || fourcc == V4L2_PIX_FMT_JPEG;
}

}  // namespace

namespace camerapreview {

QList<DeviceInfo> enumerateDevices() {
  QList<DeviceInfo> devices;
  for (int i = 0; i < 64; ++i) {
    const QByteArray path = "/dev/video" + QByteArray::number(i);
    const int fd = ::open(path.constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) continue;
    v4l2_capability cap{};
    if (xioctl(fd, VIDIOC_QUERYCAP, &cap) == 0) {
      const quint32 caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps : cap.capabilities;
      DeviceInfo info;
      info.path = QString::fromLatin1(path);
      info.card = QString::fromUtf8(reinterpret_cast<const char *>(cap.card),
                                    int(strnlen(reinterpret_cast<const char *>(cap.card), sizeof cap.card)));
      info.capture = (caps & V4L2_CAP_VIDEO_CAPTURE) && (caps & V4L2_CAP_STREAMING);
      devices.append(info);
    }
    ::close(fd);
  }
  return devices;
}

QString devicePathForName(const QString &name, const QList<DeviceInfo> &devices) {
  if (name.isEmpty()) return {};
  for (const DeviceInfo &d : devices)
    if (d.capture && d.card == name) return d.path;
  return {};
}

QImage convertFrame(quint32 fourcc, const uchar *data, int size, int width, int height, int bytesPerLine) {
  if (!data || size <= 0 || width <= 0 || height <= 0 || width > 8192 || height > 8192) return {};
  if (fourcc == V4L2_PIX_FMT_MJPEG || fourcc == V4L2_PIX_FMT_JPEG) {
    QImage image = QImage::fromData(data, size, "JPEG");
    return image.isNull() ? QImage() : image.convertToFormat(QImage::Format_RGB32);
  }
  QImage image(width, height, QImage::Format_RGB32);
  if (fourcc == V4L2_PIX_FMT_YUYV) {
    if (width % 2 || bytesPerLine < width * 2 || qint64(bytesPerLine) * height > size) return {};
    for (int y = 0; y < height; ++y) {
      const uchar *row = data + qint64(y) * bytesPerLine;
      auto *out = reinterpret_cast<QRgb *>(image.scanLine(y));
      for (int x = 0; x < width; x += 2, row += 4) {
        out[x] = yuvToRgb(row[0], row[1], row[3]);
        out[x + 1] = yuvToRgb(row[2], row[1], row[3]);
      }
    }
    return image;
  }
  if (fourcc == V4L2_PIX_FMT_YUV420 || fourcc == V4L2_PIX_FMT_NV12) {
    if (width % 2 || height % 2 || bytesPerLine < width) return {};
    const qint64 luma = qint64(bytesPerLine) * height;
    if (luma + luma / 2 > size) return {};
    const uchar *chroma = data + luma;
    for (int y = 0; y < height; ++y) {
      const uchar *row = data + qint64(y) * bytesPerLine;
      auto *out = reinterpret_cast<QRgb *>(image.scanLine(y));
      for (int x = 0; x < width; ++x) {
        int u, v;
        if (fourcc == V4L2_PIX_FMT_NV12) {
          const uchar *uv = chroma + qint64(y / 2) * bytesPerLine + (x & ~1);
          u = uv[0];
          v = uv[1];
        } else {
          const int stride = bytesPerLine / 2;
          const qint64 offset = qint64(y / 2) * stride + x / 2;
          u = chroma[offset];
          v = chroma[luma / 4 + offset];
        }
        out[x] = yuvToRgb(row[x], u, v);
      }
    }
    return image;
  }
  return {};
}

}  // namespace camerapreview

V4l2CameraPreviewSource::V4l2CameraPreviewSource(QObject *parent) : CameraFrameSource(parent) {}

V4l2CameraPreviewSource::~V4l2CameraPreviewSource() { stop(); }

bool V4l2CameraPreviewSource::running() const { return worker_.joinable(); }

void V4l2CameraPreviewSource::start(const QString &deviceName) {
  if (running() && deviceName == device_) return;
  stop();
  device_ = deviceName;
  const quint64 generation = ++generation_;
  const QString path = camerapreview::devicePathForName(deviceName, camerapreview::enumerateDevices());
  if (path.isEmpty()) {
    QTimer::singleShot(0, this, [this, generation] {
      if (generation == generation_) emit failed();
    });
    return;
  }
  quit_ = std::make_shared<std::atomic<bool>>(false);
  worker_ = std::thread([this, path, generation] { run(path, generation); });
}

void V4l2CameraPreviewSource::stop() {
  ++generation_;  // frames still queued for the GUI thread are dropped
  if (quit_) quit_->store(true);
  if (worker_.joinable()) worker_.join();
  quit_.reset();
}

// The worker: opens the camera read-only, streams with mmap and hands scaled
// frames to the GUI thread at up to 15 per second. It closes the device
// before it returns, so stop() (which joins it) is synchronous.
void V4l2CameraPreviewSource::run(QString path, quint64 generation) {
  const std::shared_ptr<std::atomic<bool>> quit = quit_;
  QPointer<V4l2CameraPreviewSource> self(this);
  const auto post = [&](auto &&fn) {
    QMetaObject::invokeMethod(this, [self, generation, fn] {
      if (self && generation == self->generation_) fn(self.data());
    }, Qt::QueuedConnection);
  };
  const auto fail = [&] { post([](V4l2CameraPreviewSource *s) { emit s->failed(); }); };

  const int fd = ::open(path.toLocal8Bit().constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    fail();
    return;
  }
  struct Buffer {
    void *start = MAP_FAILED;
    size_t length = 0;
  };
  Buffer buffers[4];
  quint32 count = 0;
  bool streaming = false;
  const auto cleanup = [&] {
    if (streaming) {
      int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
      xioctl(fd, VIDIOC_STREAMOFF, &type);
    }
    for (quint32 i = 0; i < count; ++i)
      if (buffers[i].start != MAP_FAILED) ::munmap(buffers[i].start, buffers[i].length);
    if (count) {
      v4l2_requestbuffers release{};
      release.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
      release.memory = V4L2_MEMORY_MMAP;
      xioctl(fd, VIDIOC_REQBUFS, &release);
    }
    ::close(fd);
  };

  // Keep the camera's current format when it is one we read; otherwise ask
  // for YUYV, then MJPEG, at most 1280x720.
  v4l2_format format{};
  format.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  bool ok = xioctl(fd, VIDIOC_G_FMT, &format) == 0;
  if (ok && !supported(format.fmt.pix.pixelformat)) {
    ok = false;
    for (const quint32 fourcc : {quint32(V4L2_PIX_FMT_YUYV), quint32(V4L2_PIX_FMT_MJPEG)}) {
      v4l2_fmtdesc desc{};
      desc.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
      bool offered = false;
      for (desc.index = 0; xioctl(fd, VIDIOC_ENUM_FMT, &desc) == 0 && desc.index < 64; ++desc.index)
        offered = offered || desc.pixelformat == fourcc;
      if (!offered) continue;
      v4l2_format wanted{};
      wanted.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
      wanted.fmt.pix.width = qMin<quint32>(format.fmt.pix.width ? format.fmt.pix.width : 640, 1280);
      wanted.fmt.pix.height = qMin<quint32>(format.fmt.pix.height ? format.fmt.pix.height : 480, 720);
      wanted.fmt.pix.pixelformat = fourcc;
      wanted.fmt.pix.field = V4L2_FIELD_ANY;
      if (xioctl(fd, VIDIOC_S_FMT, &wanted) == 0 && wanted.fmt.pix.pixelformat == fourcc) {
        format = wanted;
        ok = true;
        break;
      }
    }
  }
  if (ok) {
    v4l2_requestbuffers request{};
    request.count = 4;
    request.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    request.memory = V4L2_MEMORY_MMAP;
    ok = xioctl(fd, VIDIOC_REQBUFS, &request) == 0 && request.count >= 1;
    count = ok ? qMin<quint32>(request.count, 4) : 0;
    for (quint32 i = 0; ok && i < count; ++i) {
      v4l2_buffer buffer{};
      buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
      buffer.memory = V4L2_MEMORY_MMAP;
      buffer.index = i;
      ok = xioctl(fd, VIDIOC_QUERYBUF, &buffer) == 0;
      if (!ok) break;
      buffers[i].length = buffer.length;
      buffers[i].start = ::mmap(nullptr, buffer.length, PROT_READ, MAP_SHARED, fd, buffer.m.offset);
      ok = buffers[i].start != MAP_FAILED && xioctl(fd, VIDIOC_QBUF, &buffer) == 0;
    }
  }
  if (ok) {
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    ok = streaming = xioctl(fd, VIDIOC_STREAMON, &type) == 0;
  }
  if (!ok) {
    cleanup();
    fail();
    return;
  }

  using Clock = std::chrono::steady_clock;
  Clock::time_point last{};
  int idlePolls = 0;
  while (!quit->load()) {
    pollfd pfd{fd, POLLIN, 0};
    const int ready = ::poll(&pfd, 1, 100);
    if (ready < 0 && errno == EINTR) continue;
    if (ready < 0 || (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))) {
      fail();
      break;
    }
    if (ready == 0) {
      if (++idlePolls > 50) {  // five seconds without a frame
        fail();
        break;
      }
      continue;
    }
    idlePolls = 0;
    v4l2_buffer buffer{};
    buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buffer.memory = V4L2_MEMORY_MMAP;
    if (xioctl(fd, VIDIOC_DQBUF, &buffer) < 0) {
      if (errno == EAGAIN) continue;
      fail();
      break;
    }
    const Clock::time_point now = Clock::now();
    if (buffer.index < count && now - last >= std::chrono::milliseconds(66)) {
      last = now;
      const quint32 used = qMin<quint32>(buffer.bytesused ? buffer.bytesused : buffer.length,
                                         quint32(buffers[buffer.index].length));
      QImage frame = camerapreview::convertFrame(format.fmt.pix.pixelformat,
                                                 static_cast<const uchar *>(buffers[buffer.index].start), int(used),
                                                 int(format.fmt.pix.width), int(format.fmt.pix.height),
                                                 int(format.fmt.pix.bytesperline));
      if (!frame.isNull()) {
        if (frame.width() > 640) frame = frame.scaledToWidth(640, Qt::SmoothTransformation);
        post([frame](V4l2CameraPreviewSource *s) { emit s->frameReady(frame); });
      }
    }
    if (xioctl(fd, VIDIOC_QBUF, &buffer) < 0) {
      fail();
      break;
    }
  }
  cleanup();
}
