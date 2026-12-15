#include "gecko_wayland_qt_buffer_registry.h"

#include <QAtomicInt>
#include <QElapsedTimer>
#include <QLibraryInfo>
#include <QVersionNumber>
#include <QWaylandCompositor>
#include <QtWaylandCompositor/private/qwaylandcompositor_p.h>
#include <QtWaylandCompositor/private/qwlbuffermanager_p.h>
#include <QtWaylandCompositor/private/qwlclientbuffer_p.h>

#include <cstdlib>
#include <cstring>
#include <ctime>

namespace dalinira::engine::wayland {
namespace {
QAtomicInt g_live;

// QWaylandCompositorPrivate::timer is protected.
struct TimerAccess : QWaylandCompositorPrivate {
  static QElapsedTimer QWaylandCompositorPrivate::*member() { return &TimerAccess::timer; }
};

class DmabufClientBuffer final : public QtWayland::ClientBuffer {
 public:
  DmabufClientBuffer(wl_resource *buffer, QSize pixels) : ClientBuffer(buffer), pixels_(pixels) { g_live.ref(); }
  ~DmabufClientBuffer() override { g_live.deref(); }
  QSize size() const override { return pixels_; }
  QWaylandSurface::Origin origin() const override { return QWaylandSurface::OriginTopLeft; }
  // No CPU image and no Qt texture: never presented through Qt.
  QImage image() const override { return QImage(); }
#if QT_CONFIG(opengl)
  QOpenGLTexture *toOpenGlTexture(int) override { return nullptr; }
#endif
 private:
  QSize pixels_;
};
}  // namespace

bool QtBufferRegistry::privateAbiMatches(QString *why) {
  const QVersionNumber runtime = QLibraryInfo::version();
  const QVersionNumber built(QT_VERSION_MAJOR, QT_VERSION_MINOR, QT_VERSION_PATCH);
  if (runtime == built) return true;
  if (why)
    *why = QStringLiteral("Qt %1 at runtime, built against %2 (private buffer API)")
               .arg(runtime.toString(), built.toString());
  return false;
}

bool QtBufferRegistry::registerDmabuf(QWaylandCompositor *compositor, wl_resource *wlBuffer, QSize pixels) {
  if (!compositor || !wlBuffer || !privateAbiMatches()) return false;
  QtWayland::BufferManager *manager = QWaylandCompositorPrivate::get(compositor)->bufferManager();
  if (!manager) return false;
  manager->registerBuffer(wlBuffer, new DmabufClientBuffer(wlBuffer, pixels));
  return true;
}

int QtBufferRegistry::liveBuffers() { return g_live.loadRelaxed(); }

bool QtBufferRegistry::useMonotonicClock(QWaylandCompositor *compositor) {
  if (!compositor || !privateAbiMatches()) return false;
  QElapsedTimer &timer = QWaylandCompositorPrivate::get(compositor)->*TimerAccess::member();
  // QElapsedTimer has no setter: a start point of all zeros is the
  // monotonic clock's epoch in both of its Linux layouts. Checked below
  // against clock_gettime and undone if the layout differs.
  static_assert(sizeof(QElapsedTimer) == 2 * sizeof(qint64));
  QElapsedTimer saved = timer;
  const qint64 zero[2] = {0, 0};
  std::memcpy(static_cast<void *>(&timer), zero, sizeof zero);
  timespec now{};
  clock_gettime(CLOCK_MONOTONIC, &now);
  const qint64 mono = qint64(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
  if (timer.isValid() && std::abs(timer.elapsed() - mono) < 50) return true;
  timer = saved;
  return false;
}

}  // namespace dalinira::engine::wayland
