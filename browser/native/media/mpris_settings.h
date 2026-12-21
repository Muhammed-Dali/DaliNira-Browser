#pragma once

#include <QObject>

namespace dalinira::media {

// Settings › Features "Media controls": whether DaliNira shows its playing
// media in the desktop's media player (MPRIS). On by default; changes
// apply at once. DALINIRA_DISABLE_MPRIS still overrides it.
class MprisSettings final : public QObject {
  Q_OBJECT
 public:
  static MprisSettings &instance();

  bool enabled() const;
  void setEnabled(bool enabled);

 signals:
  void enabledChanged(bool enabled);

 private:
  MprisSettings() = default;
};

}  // namespace dalinira::media
