#include "layout/toolbar_features.h"

#include "core/simple_mode.h"

#include <QCoreApplication>
#include <QSettings>

namespace dalinira::layout {

namespace {
QString settingsKey(const QString &key) { return QStringLiteral("toolbar/show/") + key; }
QString simpleModeId(const QString &key) { return QStringLiteral("toolbar.") + key; }
}  // namespace

QStringList toolbarFeatureKeys() {
  return {QString::fromLatin1(ToolbarFeature::kSongFinder), QString::fromLatin1(ToolbarFeature::kDownloads),
          QString::fromLatin1(ToolbarFeature::kPasswords), QString::fromLatin1(ToolbarFeature::kTor)};
}

bool isToolbarFeatureVisible(const QString &key) {
  if (!toolbarFeatureKeys().contains(key)) return false;
  const bool stored = QSettings().value(settingsKey(key), true).toBool();
  // Downloads stays in simple mode; the others are extras.
  if (key == QLatin1String(ToolbarFeature::kDownloads)) return stored;
  return core::SimpleMode::effective(simpleModeId(key), stored);
}

void setToolbarFeatureVisible(const QString &key, bool visible) {
  if (!toolbarFeatureKeys().contains(key)) return;
  const bool before = isToolbarFeatureVisible(key);
  if (key == QLatin1String(ToolbarFeature::kDownloads) || !core::SimpleMode::capture(simpleModeId(key), visible)) {
    QSettings settings;
    settings.setValue(settingsKey(key), visible);
    settings.sync();
  }
  if (before != visible) emit ToolbarFeatureNotifier::instance()->visibilityChanged(key, visible);
}

ToolbarFeatureNotifier *ToolbarFeatureNotifier::instance() {
  // Owned by the application: gone with it, never used after it.
  static ToolbarFeatureNotifier *notifier = [] {
    auto *created = new ToolbarFeatureNotifier(QCoreApplication::instance());
    for (const QString &key : toolbarFeatureKeys())
      core::SimpleMode::watch(created, [key] { return isToolbarFeatureVisible(key); },
                              [created, key] { emit created->visibilityChanged(key, isToolbarFeatureVisible(key)); });
    return created;
  }();
  return notifier;
}

}  // namespace dalinira::layout
