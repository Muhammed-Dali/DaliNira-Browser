#include "pipewire_stream_recovery.h"

#include <cerrno>

namespace dalinira::audio::pipewire_recovery {

int reconnectDelayMs(int attempt) {
  static constexpr int kSchedule[] = {250, 500, 1000, 2000, 5000, 10000};
  constexpr int kSteps = static_cast<int>(sizeof(kSchedule) / sizeof(kSchedule[0]));
  if (attempt < 0) attempt = 0;
  return attempt < kSteps ? kSchedule[attempt] : 30000;
}

int reopenOutputDelayMs(int attempt) {
  static constexpr int kSchedule[] = {250, 500, 1000, 2000, 4000, 8000};
  constexpr int kSteps = static_cast<int>(sizeof(kSchedule) / sizeof(kSchedule[0]));
  if (attempt < 0) attempt = 0;
  return attempt < kSteps ? kSchedule[attempt] : -1;
}

bool isConnectionLoss(int res) {
  return res == -EPIPE;
}

}  // namespace dalinira::audio::pipewire_recovery
