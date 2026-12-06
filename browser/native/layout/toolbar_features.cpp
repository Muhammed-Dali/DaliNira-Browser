#include "layout/toolbar_features.h"

#include <QCoreApplication>
#include <QSettings>

namespace dalinira::layout {

namespace {
QString settingsKey(const QString &key) { return QStringLiteral("toolbar/show/") + key; }
}  // namespace

QStringList toolbarFeatureKeys() {
  return {QString::fromLatin1(ToolbarFeature::kSongFinder), QString::fromLatin1(ToolbarFeature::kDownloads),
          QString::fromLatin1(ToolbarFeature::kPasswords), QString::fromLatin1(ToolbarFeature::kTor)};
}

bool isToolbarFeatureVisible(const QString &key) {
  if (!toolbarFeatureKeys().contains(key)) return false;
  return QSettings().value(settingsKey(key), true).toBool();
}

void setToolbarFeatureVisible(const QString &key, bool visible) {
  if (!toolbarFeatureKeys().contains(key)) return;
  QSettings settings;
  const bool before = settings.value(settingsKey(key), true).toBool();
  settings.setValue(settingsKey(key), visible);
  settings.sync();
  if (before != visible) emit ToolbarFeatureNotifier::instance()->visibilityChanged(key, visible);
}

ToolbarFeatureNotifier *ToolbarFeatureNotifier::instance() {
  // Owned by the application: gone with it, never used after it.
  static ToolbarFeatureNotifier *notifier = new ToolbarFeatureNotifier(QCoreApplication::instance());
  return notifier;
}

}  // namespace dalinira::layout
