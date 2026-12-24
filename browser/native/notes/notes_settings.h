#pragma once

#include "core/simple_mode.h"

namespace dalinira::notes {

// Settings › Features "Notes" (notes/enabled): off by default. Off: no menu
// row, the shortcut does nothing, and open panels close; written notes stay.
class NotesSettings final : public QObject {
  Q_OBJECT
 public:
  static NotesSettings &instance();

  bool enabled() const;
  void setEnabled(bool enabled);

 signals:
  void enabledChanged(bool enabled);

 private:
  NotesSettings();
};

}  // namespace dalinira::notes
