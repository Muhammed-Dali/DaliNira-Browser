// Rules for recovering the native PipeWire DSP after a daemon restart
// (docs/plans/2026-12-12-pipewire-reconnect-design.md). Each case names the
// break it catches; values come from the spec and the live test.
#include "pipewire_stream_recovery.h"

#include <cstdio>

using namespace dalinira::audio::pipewire_recovery;

namespace {
int failures = 0;

void check(bool ok, const char *name) {
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL %s\n", name);
  }
}
}  // namespace

int main() {
  // Back-off: the sound services are back in about 0.4 s (journal, 2026-12-13),
  // so the first tries are quick: 0.25, 0.5, 1, 2, 5, 10 s, then every 30 s
  // with no limit.
  const int expected[] = {250, 500, 1000, 2000, 5000, 10000, 30000, 30000};
  for (int attempt = 0; attempt < 8; ++attempt)
    check(reconnectDelayMs(attempt) == expected[attempt], "back-off schedule");
  check(reconnectDelayMs(100) == 30000, "back-off stays at 30 s");
  check(reconnectDelayMs(-1) == 250, "negative attempt is the first");

  // Live test 2026-12-13: only a lost connection ("connection error", -EPIPE)
  // rebuilds the bridge. A request to an object that just vanished ("unknown
  // resource", -ENOENT) arrived first and must not.
  check(isConnectionLoss(-32), "-EPIPE (connection error) is a loss");
  check(!isConnectionLoss(-2), "-ENOENT (unknown resource) is not a loss");
  check(!isConnectionLoss(0), "no error is not a loss");

  // Tabs are asked to reopen their audio soon after the rebuild, and again
  // until audio reaches the sink: 0.25, 0.5, 1, 2, 4, 8 s, then no more. In
  // the live test the first ask (then at 1 s) already brought the sound back.
  const int reopen[] = {250, 500, 1000, 2000, 4000, 8000};
  for (int attempt = 0; attempt < 6; ++attempt)
    check(reopenOutputDelayMs(attempt) == reopen[attempt], "reopen schedule");
  check(reopenOutputDelayMs(6) < 0, "reopen gives up after six attempts");
  check(reopenOutputDelayMs(-1) == 250, "negative reopen attempt is the first");

  if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
  return failures ? 1 : 0;
}
