#include "core/egl_vendor_policy.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringList>

namespace dalinira::egl_vendor {

namespace {

Decision no(const QString &reason) {
  Decision d;
  d.reason = reason;
  return d;
}

}  // namespace

Decision decideMesaPin(const QString &sysRoot, const QString &vendorDir,
                       const QProcessEnvironment &env,
                       const std::function<bool(const QString &)> &manifestAllowed) {
  if (env.value(QStringLiteral("WAYLAND_DISPLAY")).isEmpty()) return no(QStringLiteral("not a Wayland session"));
  const QString platform = env.value(QStringLiteral("QT_QPA_PLATFORM"));
  if (!platform.isEmpty() && !platform.startsWith(QLatin1String("wayland")))
    return no(QStringLiteral("Qt platform is not Wayland"));

  static const QStringList userChoices = {
      QStringLiteral("__EGL_VENDOR_LIBRARY_FILENAMES"), QStringLiteral("__EGL_VENDOR_LIBRARY_DIRS"),
      QStringLiteral("__GLX_VENDOR_LIBRARY_NAME"), QStringLiteral("__NV_PRIME_RENDER_OFFLOAD"),
      QStringLiteral("DRI_PRIME")};
  for (const QString &name : userChoices)
    if (env.contains(name)) return no(name + QStringLiteral(" is set by the user"));

  const QString manifest = QDir(vendorDir).filePath(QStringLiteral("50_mesa.json"));
  if (!manifestAllowed || !manifestAllowed(manifest)) return no(QStringLiteral("Mesa EGL manifest not usable"));

  bool hasNvidiaManifest = false;
  for (const QString &name : QDir(vendorDir).entryList({QStringLiteral("*.json")}, QDir::Files))
    if (name.contains(QLatin1String("nvidia"), Qt::CaseInsensitive)) hasNvidiaManifest = true;
  if (!hasNvidiaManifest) return no(QStringLiteral("no NVIDIA EGL manifest, nothing to save"));

  static const QRegularExpression cardName(QStringLiteral("\\Acard[0-9]+\\z"));
  static const QStringList allowedDrivers = {QStringLiteral("i915"), QStringLiteral("xe"), QStringLiteral("amdgpu")};
  const QDir drm(QDir(sysRoot).filePath(QStringLiteral("sys/class/drm")));
  int bootCards = 0;
  for (const QString &card : drm.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
    if (!cardName.match(card).hasMatch()) continue;
    QFile bootVga(drm.filePath(card + QStringLiteral("/device/boot_vga")));
    if (!bootVga.open(QIODevice::ReadOnly) || bootVga.readAll().trimmed() != "1") continue;
    const QString driver = QFileInfo(QFile::symLinkTarget(drm.filePath(card + QStringLiteral("/device/driver")))).fileName();
    if (!allowedDrivers.contains(driver))
      return no(QStringLiteral("boot GPU %1 uses driver '%2'").arg(card, driver));
    ++bootCards;
  }
  if (bootCards == 0) return no(QStringLiteral("no boot GPU found"));

  Decision d;
  d.apply = true;
  d.manifest = manifest;
  d.reason = QStringLiteral("Intel/AMD boot GPU with NVIDIA EGL present");
  return d;
}

}  // namespace dalinira::egl_vendor
