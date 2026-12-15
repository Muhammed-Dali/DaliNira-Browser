// Meeting microphone (A1): which getUserMedia requests DaliNira offers to the
// user. Pure rule; the Gecko request and device objects are plain mocks.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import vm from 'node:vm';

const source = readFileSync(new URL('../../resources/gecko-host/chrome/content/DaliNiraMediaRules.sys.mjs', import.meta.url), 'utf8');
const rules = vm.runInNewContext(source.replace(/^export function /gm, 'function ') + '\n({microphoneDeviceIndex, microphoneDeviceView, mediaDeviceIndexes: typeof mediaDeviceIndexes === "function" ? mediaDeviceIndexes : undefined, mediaDeviceNames: typeof mediaDeviceNames === "function" ? mediaDeviceNames : undefined, applyDeviceChoice: typeof applyDeviceChoice === "function" ? applyDeviceChoice : undefined, validMediaDeviceName: typeof validMediaDeviceName === "function" ? validMediaDeviceName : undefined});');
const pick = rules.microphoneDeviceIndex;

const mic = (rawId = 'default') => ({ type: 'audioinput', mediaSource: 'microphone', rawId });
const cam = { type: 'videoinput', mediaSource: 'camera' };
const tabAudio = { type: 'audioinput', mediaSource: 'audioCapture' };
const speaker = { type: 'audiooutput', mediaSource: 'microphone' };

// A plain microphone request: the first microphone device.
assert.equal(pick('getusermedia', { audio: true }, [mic('a'), mic('b')]), 0);
assert.equal(pick('getusermedia', { audio: { echoCancellation: true, noiseSuppression: true } }, [speaker, mic()]), 1);
assert.equal(pick('getusermedia', { audio: { mediaSource: 'microphone' } }, [mic()]), 0);
assert.equal(pick('getusermedia', { audio: true, video: false }, [mic()]), 0);

// The camera is not offered: a request with video is refused as a whole.
assert.equal(pick('getusermedia', { audio: true, video: true }, [mic(), cam]), -1);
assert.equal(pick('getusermedia', { video: true }, [cam]), -1);
assert.equal(pick('getusermedia', { audio: true, picture: true }, [mic()]), -1);
// Screen sharing and tab audio capture stay denied.
assert.equal(pick('getusermedia', { audio: { mediaSource: 'audioCapture' } }, [tabAudio]), -1);
assert.equal(pick('getusermedia', { video: { mediaSource: 'screen' } }, [cam]), -1);
// Speaker selection and other request types stay denied.
assert.equal(pick('selectaudiooutput', { audio: true }, [mic()]), -1);
assert.equal(pick('getdisplaymedia', { audio: true }, [mic()]), -1);
// No microphone device, or no audio asked.
assert.equal(pick('getusermedia', { audio: true }, [tabAudio, cam]), -1);
assert.equal(pick('getusermedia', { audio: false }, [mic()]), -1);
assert.equal(pick('getusermedia', {}, [mic()]), -1);
// Malformed input never throws and never grants.
for (const [type, constraints, devices] of [[undefined, undefined, undefined], ['getusermedia', null, [mic()]],
  ['getusermedia', { audio: true }, null], ['getusermedia', { audio: true }, [null, 7, 'x']]])
  assert.equal(pick(type, constraints, devices), -1);
// A2: with noise suppression on, DaliNira's virtual microphone is preferred
// by name; when it is missing, the first microphone (never a refusal).
const named = (name) => ({ type: 'audioinput', mediaSource: 'microphone', name });
const devices = [named('USB PnP Audio Device'), named('Built-in Audio'), named('DaliNira Mikrofon')];
assert.equal(pick('getusermedia', { audio: true }, devices, 'DaliNira Mikrofon'), 2);
assert.equal(pick('getusermedia', { audio: true }, devices.slice(0, 2), 'DaliNira Mikrofon'), 0);
assert.equal(pick('getusermedia', { audio: true }, devices, ''), 0);
assert.equal(pick('getusermedia', { audio: true }, devices, 7), 0);
assert.equal(pick('getusermedia', { audio: true }, devices, undefined), 0);
// The preferred name never turns a refused request into a grant.
assert.equal(pick('getusermedia', { audio: true, video: true }, [...devices, cam], 'DaliNira Mikrofon'), -1);
assert.equal(pick('getusermedia', { audio: { mediaSource: 'audioCapture' } }, devices, 'DaliNira Mikrofon'), -1);
// A non-microphone device with the same name is not picked.
assert.equal(pick('getusermedia', { audio: true }, [named('x'), { type: 'audiooutput', mediaSource: 'microphone', name: 'DaliNira Mikrofon' }], 'DaliNira Mikrofon'), 0);
// Fingerprinting protection filters nsIMediaDevice.name ("Internal
// Microphone"); the real name is rawName (live A2 bug 2026-12-13).
const view = rules.microphoneDeviceView;
const filtered = { type: 'audioinput', mediaSource: 'microphone', name: 'Internal Microphone', rawName: 'DaliNira Mikrofon' };
assert.equal(view(filtered).name, 'DaliNira Mikrofon');
assert.equal(view({ type: 'audioinput', mediaSource: 'microphone', name: 'Built-in', rawName: '' }).name, 'Built-in');
assert.equal(pick('getusermedia', { audio: true },
  [{ ...filtered, rawName: 'USB PnP Audio Device' }, filtered].map(view), 'DaliNira Mikrofon'), 1);

// Camera C1: mediaDeviceIndexes offers the camera alone or together with the
// microphone (microphone index first, then camera); everything else is null.
const pickAll = (...args) => {
  const result = rules.mediaDeviceIndexes(...args);
  return result === null ? null : JSON.parse(JSON.stringify(result));
};
const M = { type: 'audioinput', mediaSource: 'microphone', name: 'M' };
const M2 = { ...M, name: 'M2' };
const C = { type: 'videoinput', mediaSource: 'camera', name: 'C' };
const S = { type: 'videoinput', mediaSource: 'screen', name: 'S' };
assert.deepEqual(pickAll('getusermedia', { audio: true }, [M, C]), { kind: 'microphone', indexes: [0] });
assert.deepEqual(pickAll('getusermedia', { video: true }, [M, C]), { kind: 'camera', indexes: [1] });
assert.deepEqual(pickAll('getusermedia', { video: { deviceId: 'x' } }, [C]), { kind: 'camera', indexes: [0] });
assert.deepEqual(pickAll('getusermedia', { video: { mediaSource: 'camera' } }, [C]), { kind: 'camera', indexes: [0] });
assert.deepEqual(pickAll('getusermedia', { audio: true, video: true }, [C, M]), { kind: 'camera-microphone', indexes: [1, 0] });
assert.deepEqual(pickAll('getusermedia', { audio: true, video: true }, [M, C, M2], 'M2'), { kind: 'camera-microphone', indexes: [2, 1] });
// A screen share dressed as a camera request is refused whole, never
// downgraded to a microphone-only grant (Review Focus 5).
assert.equal(pickAll('getusermedia', { audio: true, video: { mediaSource: 'screen' } }, [M, S]), null);
assert.equal(pickAll('getusermedia', { video: { mediaSource: 'window' } }, [S]), null);
assert.equal(pickAll('getusermedia', { video: { mediaSource: 'browser' } }, [C]), null);
assert.equal(pickAll('getusermedia', { picture: true }, [C]), null);
assert.equal(pickAll('getusermedia', { audio: true, picture: true }, [M]), null);
assert.equal(pickAll('getusermedia', { audio: { mediaSource: 'audioCapture' } }, [tabAudio]), null);
assert.equal(pickAll('getusermedia', { audio: { mediaSource: 'audioCapture' }, video: true }, [tabAudio, C]), null);
// Whatever is asked must exist: no camera, or no microphone for a combined request.
assert.equal(pickAll('getusermedia', { video: true }, [M]), null);
assert.equal(pickAll('getusermedia', { video: true }, [S]), null);
assert.equal(pickAll('getusermedia', { audio: true, video: true }, [C]), null);
assert.equal(pickAll('getusermedia', { audio: true, video: true }, [M]), null);
// Other request types, nothing asked, malformed input.
assert.equal(pickAll('selectaudiooutput', { audio: true }, [M]), null);
assert.equal(pickAll('getdisplaymedia', { video: true }, [C]), null);
assert.equal(pickAll('getusermedia', {}, [M, C]), null);
assert.equal(pickAll('getusermedia', { audio: false, video: false }, [M, C]), null);
for (const [type, constraints, devices] of [[undefined, undefined, undefined], ['getusermedia', null, [C]],
  ['getusermedia', 'x', [C]], ['getusermedia', { video: true }, null], ['getusermedia', { video: true }, [null, 7, 'x']]])
  assert.equal(pickAll(type, constraints, devices), null);
// A getter that throws is a refusal, not an exception.
assert.equal(pickAll('getusermedia', { get video() { throw new Error('x'); } }, [C]), null);
// The device view keeps the camera's type and mediaSource.
assert.deepEqual(JSON.parse(JSON.stringify(view({ type: 'videoinput', mediaSource: 'camera', name: 'Internal Camera', rawName: 'DaliNira Test' }))),
  { type: 'videoinput', mediaSource: 'camera', name: 'DaliNira Test' });
// Camera C2: the device names DaliNira's prompt offers, and the user's choice.
assert.equal(typeof rules.mediaDeviceNames, 'function', 'mediaDeviceNames is not a function');
assert.equal(typeof rules.applyDeviceChoice, 'function', 'applyDeviceChoice is not a function');
const nm = (type, name) => ({ type, mediaSource: type === 'videoinput' ? 'camera' : 'microphone', name });
const devs = [nm('audioinput', 'M1'), nm('videoinput', 'C1'), nm('audioinput', 'M2'), nm('videoinput', 'C2'), nm('videoinput', 'C1')];
const plain = v => JSON.parse(JSON.stringify(v));
const both = { kind: 'camera-microphone', indexes: [0, 1] };
assert.deepEqual(plain(rules.mediaDeviceNames(both, devs)), { cameras: ['C1', 'C2', 'C1'], microphones: ['M1', 'M2'] });
assert.deepEqual(plain(rules.mediaDeviceNames({ kind: 'camera', indexes: [1] }, devs)), { cameras: ['C1', 'C2', 'C1'], microphones: [] });
assert.deepEqual(plain(rules.mediaDeviceNames({ kind: 'microphone', indexes: [0] }, devs)), { cameras: [], microphones: ['M1', 'M2'] });
// Screen sources are not cameras; names that cannot cross IPC are left out.
assert.deepEqual(plain(rules.mediaDeviceNames({ kind: 'camera', indexes: [0] },
  [{ type: 'videoinput', mediaSource: 'screen', name: 'S' }, nm('videoinput', 'bell\u0007'), nm('videoinput', 'x'.repeat(300)),
   nm('videoinput', ''), nm('videoinput', 'del\u007f'), nm('videoinput', 'ok')])), { cameras: ['ok'], microphones: [] });
const many = Array.from({ length: 20 }, (_, i) => nm('videoinput', 'cam' + i));
assert.equal(rules.mediaDeviceNames({ kind: 'camera', indexes: [0] }, many).cameras.length, 16);
assert.deepEqual(plain(rules.mediaDeviceNames(null, devs)), { cameras: [], microphones: [] });
// DaliNira's default choice comes first, so the prompt preselects what the
// host would share (A2: the noise-suppressed microphone is not the first one).
assert.deepEqual(plain(rules.mediaDeviceNames({ kind: 'camera-microphone', indexes: [2, 3] }, devs)),
  { cameras: ['C2', 'C1', 'C1'], microphones: ['M2', 'M1'] });
assert.deepEqual(plain(rules.mediaDeviceNames({ kind: 'microphone', indexes: [2] }, devs)), { cameras: [], microphones: ['M2', 'M1'] });
assert.equal(rules.mediaDeviceNames({ kind: 'camera', indexes: [3] }, many).cameras.length, 16);
// The choice: first device of that kind with exactly that name, else the default.
assert.deepEqual(plain(rules.applyDeviceChoice(both, devs, { camera: 'C2', microphone: 'M2' })), { kind: 'camera-microphone', indexes: [2, 3] });
assert.deepEqual(plain(rules.applyDeviceChoice(both, devs, { camera: 'C1' })), { kind: 'camera-microphone', indexes: [0, 1] });
assert.deepEqual(plain(rules.applyDeviceChoice({ kind: 'camera-microphone', indexes: [2, 3] }, devs, { camera: 'C1' })),
  { kind: 'camera-microphone', indexes: [2, 1] });
assert.deepEqual(plain(rules.applyDeviceChoice(both, devs, { camera: 'nope' })), plain(both));
assert.deepEqual(plain(rules.applyDeviceChoice(both, devs, { microphone: 'C2' })), plain(both));
assert.deepEqual(plain(rules.applyDeviceChoice({ kind: 'camera', indexes: [1] }, devs, { camera: 'C2', microphone: 'M2' })),
  { kind: 'camera', indexes: [3] });
assert.deepEqual(plain(rules.applyDeviceChoice({ kind: 'microphone', indexes: [0] }, devs, { camera: 'C2', microphone: 'M2' })),
  { kind: 'microphone', indexes: [2] });
for (const names of [undefined, null, 7, 'C2', { camera: 3 }, { camera: ['C2'] }])
  assert.deepEqual(plain(rules.applyDeviceChoice(both, devs, names)), plain(both));
// Never an index outside `devices`.
for (const names of [{ camera: 'C2' }, { microphone: 'M2' }, {}])
  for (const i of rules.applyDeviceChoice(both, devs, names).indexes) assert.ok(i >= 0 && i < devs.length);
assert.equal(rules.validMediaDeviceName('DaliNira Test'), true);
assert.equal(rules.validMediaDeviceName('a\nb'), false);
assert.equal(rules.validMediaDeviceName('x'.repeat(256)), true);
assert.equal(rules.validMediaDeviceName('x'.repeat(257)), false);
console.log('PASS: C2 device names (cameras/microphones, capped, IPC-safe) and the user\'s device choice (first exact match, else the default)');
console.log('PASS: camera and camera+microphone requests get the first camera (and the DaliNira/first microphone); screen, window, picture and capture requests are refused whole');
console.log('PASS: microphone-only requests get the DaliNira microphone when present, else the first microphone; camera, screen, capture, speaker and malformed requests are refused');
