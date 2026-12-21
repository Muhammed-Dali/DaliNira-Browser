#include "core/egl_vendor_policy.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <cstdio>
#include <cstdlib>

using dalinira::egl_vendor::decideMesaPin;

namespace {

#define CHECK(cond)                                                      \
  do {                                                                   \
    if (!(cond)) {                                                       \
      std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); \
      std::exit(1);                                                      \
    }                                                                    \
  } while (0)

void write(const QString &path, const QByteArray &data) {
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile f(path);
  CHECK(f.open(QIODevice::WriteOnly));
  f.write(data);
}

// card dir with boot_vga + a driver symlink, as sysfs lays it out.
void addCard(const QString &root, const QString &card, const QByteArray &bootVga, const QString &driver) {
  const QString dev = root + QStringLiteral("/sys/class/drm/") + card + QStringLiteral("/device");
  QDir().mkpath(dev);
  write(dev + QStringLiteral("/boot_vga"), bootVga + "\n");
  CHECK(QFile::link(QStringLiteral("../../../../bus/pci/drivers/") + driver, dev + QStringLiteral("/driver")));
}

QProcessEnvironment waylandEnv() {
  QProcessEnvironment e;
  e.insert(QStringLiteral("WAYLAND_DISPLAY"), QStringLiteral("wayland-0"));
  return e;
}

}  // namespace

int main(int argc, char *argv[]) {
  QCoreApplication app(argc, argv);
  const auto allow = [](const QString &) { return true; };
  const auto deny = [](const QString &) { return false; };

  QTemporaryDir dir;
  CHECK(dir.isValid());
  const QString root = dir.path() + QStringLiteral("/hybrid");
  const QString vendor = dir.path() + QStringLiteral("/egl_vendor.d");
  write(vendor + QStringLiteral("/50_mesa.json"), "{}");
  write(vendor + QStringLiteral("/10_nvidia.json"), "{}");
  addCard(root, QStringLiteral("card0"), "0", QStringLiteral("nvidia"));
  addCard(root, QStringLiteral("card1"), "1", QStringLiteral("i915"));
  QDir().mkpath(root + QStringLiteral("/sys/class/drm/card1-eDP-1"));

  // Intel boot_vga + nvidia manifest -> set.
  auto d = decideMesaPin(root, vendor, waylandEnv(), allow);
  CHECK(d.apply);
  CHECK(d.manifest == vendor + QStringLiteral("/50_mesa.json"));

  // QT_QPA_PLATFORM=wayland;xcb style values still count as Wayland.
  auto e = waylandEnv();
  e.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("wayland"));
  CHECK(decideMesaPin(root, vendor, e, allow).apply);

  // X11 / not Wayland -> not set.
  CHECK(!decideMesaPin(root, vendor, QProcessEnvironment(), allow).apply);
  e.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("xcb"));
  CHECK(!decideMesaPin(root, vendor, e, allow).apply);

  // User choices -> not set.
  for (const char *name : {"__EGL_VENDOR_LIBRARY_FILENAMES", "__EGL_VENDOR_LIBRARY_DIRS", "__GLX_VENDOR_LIBRARY_NAME",
                           "__NV_PRIME_RENDER_OFFLOAD", "DRI_PRIME"}) {
    auto u = waylandEnv();
    u.insert(QString::fromLatin1(name), QStringLiteral("1"));
    CHECK(!decideMesaPin(root, vendor, u, allow).apply);
  }

  // Manifest check fails -> not set.
  CHECK(!decideMesaPin(root, vendor, waylandEnv(), deny).apply);

  // NVIDIA boot_vga -> not set.
  const QString nvRoot = dir.path() + QStringLiteral("/nvidia-boot");
  addCard(nvRoot, QStringLiteral("card0"), "1", QStringLiteral("nvidia"));
  addCard(nvRoot, QStringLiteral("card1"), "0", QStringLiteral("i915"));
  CHECK(!decideMesaPin(nvRoot, vendor, waylandEnv(), allow).apply);

  // No boot_vga card at all -> not set.
  const QString noneRoot = dir.path() + QStringLiteral("/none");
  addCard(noneRoot, QStringLiteral("card0"), "0", QStringLiteral("i915"));
  CHECK(!decideMesaPin(noneRoot, vendor, waylandEnv(), allow).apply);

  // No nvidia manifest -> not set.
  const QString plainVendor = dir.path() + QStringLiteral("/plain_vendor.d");
  write(plainVendor + QStringLiteral("/50_mesa.json"), "{}");
  CHECK(!decideMesaPin(root, plainVendor, waylandEnv(), allow).apply);

  std::puts("egl vendor policy: all cases passed");
  return 0;
}
