#pragma once

// Pure rules for recovering the native PipeWire DSP after the daemon is lost
// (docs/plans/2026-12-12-pipewire-reconnect-design.md). No PipeWire types, so
// they are tested without a daemon.
namespace dalinira::audio::pipewire_recovery {

// Delay before reconnect attempt `attempt` (0-based): 0.25, 0.5, 1, 2, 5,
// 10 s, then every 30 s, with no limit. The sound services restart in about
// 0.4 s, so the first tries are quick and the gap stays short.
int reconnectDelayMs(int attempt);

// A core error `res` that means the daemon connection is gone (-EPIPE,
// "connection error"). Other core errors, such as a request to an object that
// was just destroyed (-ENOENT), leave the bridge running.
bool isConnectionLoss(int res);

// After a rebuild, the wait before reopen attempt `attempt` (0-based) asks the
// playing tabs to reopen their audio, as long as no stream reaches the sink:
// 0.25, 0.5, 1, 2, 4, 8 s, then negative (stop). Gecko cannot always open a
// stream right after the sound services restart; a later attempt can.
int reopenOutputDelayMs(int attempt);

}  // namespace dalinira::audio::pipewire_recovery
