#pragma once

#include <QObject>

namespace dalinira::tiling {

// Settings › Features "Tab tiling" (tiling/enabled): on by default. Off:
// no tiling menu entries or toolbar button, and every window's tile groups
// end (their tabs stay open). Changes apply at once.
class TilingSettings final : public QObject {
  Q_OBJECT
 public:
  static TilingSettings &instance();

  bool enabled() const;
  void setEnabled(bool enabled);

 signals:
  void enabledChanged(bool enabled);

 private:
  TilingSettings() = default;
};

}  // namespace dalinira::tiling
