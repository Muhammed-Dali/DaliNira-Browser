#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

namespace dalinira::layout {

// DaliNira's own toolbar features (not WebExtensions): each has a toolbar
// button the user can show or hide (Settings > Features). The choice is kept
// in the application settings ("toolbar/show/<key>", shown by default) and
// applies to every window at once.
namespace ToolbarFeature {
inline constexpr const char *kSongFinder = "pulse";
inline constexpr const char *kDownloads = "downloads";
inline constexpr const char *kPasswords = "passwords";
inline constexpr const char *kTor = "tor";
}  // namespace ToolbarFeature

// The feature keys, in toolbar order.
QStringList toolbarFeatureKeys();
bool isToolbarFeatureVisible(const QString &key);
// Stores the choice and notifies every window (ToolbarFeatureNotifier).
void setToolbarFeatureVisible(const QString &key, bool visible);

class ToolbarFeatureNotifier : public QObject {
  Q_OBJECT

 public:
  static ToolbarFeatureNotifier *instance();

 signals:
  void visibilityChanged(const QString &key, bool visible);

 private:
  using QObject::QObject;
};

}  // namespace dalinira::layout
