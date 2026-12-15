// Meeting microphone A2: DaliNira's virtual microphone must outlive the Gecko
// host at quit. Gecko opens a named microphone with PA_STREAM_DONT_MOVE
// (cubeb-pulse stream.rs), so removing the source while a page records fails
// the stream and runs cubeb's error callback on libpulse's "threaded-ml"
// thread, racing Gecko's shutdown: the host segfaulted there on 2026-12-13
// (thread threaded-ml, SEGV_MAPERR, after the shutdown was acknowledged).
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const main = readFileSync(new URL('../main.cpp', import.meta.url), 'utf8');

// Not on aboutToQuit: Qt emits it before app.exec() returns, i.e. before the
// guarded Gecko shutdown below it runs.
assert.doesNotMatch(main, /aboutToQuit,\s*microphoneBridge/,
  'the microphone bridge must not shut down on aboutToQuit (the host is still running then)');

const hostShutdown = main.indexOf('while (!gecko->shutdownHost(10000))');
const bridgeShutdown = main.indexOf('microphoneBridge->shutdown()');
assert.ok(hostShutdown > 0, 'the guarded Gecko host shutdown loop exists');
assert.ok(bridgeShutdown > hostShutdown,
  'the microphone bridge shuts down after the Gecko host has exited');

console.log('PASS: the virtual microphone is removed only after the Gecko host has exited');
