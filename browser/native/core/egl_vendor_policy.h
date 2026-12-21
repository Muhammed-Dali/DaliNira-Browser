#pragma once

#include <QProcessEnvironment>
#include <QString>

#include <functional>

namespace dalinira::egl_vendor {

struct Decision {
  bool apply = false;
  QString manifest;  // value for __EGL_VENDOR_LIBRARY_FILENAMES when apply
  QString reason;    // one line for the log
};

// Whether this (Qt UI) process should pin glvnd's EGL to Mesa. On a hybrid
// Wayland system whose boot GPU is Intel/AMD the UI renders on that GPU, yet
// glvnd still loads and touches the NVIDIA EGL stack (~37 MB). Pure: reads
// only <sysRoot>/sys/class/drm and <vendorDir>, never the real environment.
// manifestAllowed vets the Mesa manifest path (root-owned system manifest).
Decision decideMesaPin(const QString &sysRoot, const QString &vendorDir,
                       const QProcessEnvironment &env,
                       const std::function<bool(const QString &)> &manifestAllowed);

}  // namespace dalinira::egl_vendor
