/* Meeting microphone (A1) and camera (C1): which getUserMedia requests
 * DaliNira offers to the user. A microphone, camera or camera+microphone
 * request is offered; a screen/window/tab capture, picture or speaker choice
 * stays denied.
 * Pure: `devices` are the request's nsIMediaDevice objects (or plain objects
 * with `type` and `mediaSource` in the unit test).
 */

// The fields microphoneDeviceIndex reads from one nsIMediaDevice. `name` is
// filtered by fingerprinting protection ("Internal Microphone"); `rawName` is
// the real device name, as Firefox's own prompt uses it (WebRTCChild), so
// DaliNira's virtual microphone is matched by rawName.
export function microphoneDeviceView(device) {
  return { type: device.type, mediaSource: device.mediaSource, name: device.rawName || device.name };
}

// Index (in `devices`) of the microphone to share, or -1 when DaliNira must
// deny the request. Meeting microphone A2: `preferredName` is DaliNira's
// noise-suppressed virtual microphone ("DaliNira Mikrofon"); it exists only
// while noise suppression is on, and when it is missing the first microphone
// is shared as before.
export function microphoneDeviceIndex(type, constraints, devices, preferredName) {
  try {
    if (type !== "getusermedia" || !constraints || typeof constraints !== "object" || !Array.isArray(devices)) {
      return -1;
    }
    const audio = constraints.audio;
    if (!audio || constraints.video || constraints.picture) return -1;
    if (typeof audio === "object" && audio.mediaSource !== undefined && audio.mediaSource !== "microphone") return -1;
    let first = -1;
    for (let i = 0; i < devices.length; ++i) {
      const device = devices[i];
      if (device && typeof device === "object" && device.type === "audioinput" && device.mediaSource === "microphone") {
        if (typeof preferredName === "string" && preferredName && device.name === preferredName) return i;
        if (first < 0) first = i;
      }
    }
    return first;
  } catch (e) {}
  return -1;
}

// Camera C1: what DaliNira offers for a getUserMedia request. Returns
// { kind, indexes } (indexes into `devices`: the microphone first, then the
// camera) or null when the request must be denied as a whole:
//   - "microphone": audio only (microphoneDeviceIndex's rule);
//   - "camera": video only, from a camera (no mediaSource, or "camera");
//   - "camera-microphone": both; each part must find its device.
// Screen, window and browser capture, picture, audio capture and every other
// request type are refused: a combined request is never downgraded.
export function mediaDeviceIndexes(type, constraints, devices, preferredName) {
  try {
    if (type !== "getusermedia" || !constraints || typeof constraints !== "object" || !Array.isArray(devices)) {
      return null;
    }
    const audio = constraints.audio, video = constraints.video;
    if (constraints.picture || (!audio && !video)) return null;
    let microphone = -1, camera = -1;
    if (audio) {
      microphone = microphoneDeviceIndex(type, { audio }, devices, preferredName);
      if (microphone < 0) return null;
    }
    if (video) {
      if (typeof video === "object" && video.mediaSource !== undefined && video.mediaSource !== "camera") return null;
      camera = devices.findIndex(d => d && typeof d === "object" && d.type === "videoinput" && d.mediaSource === "camera");
      if (camera < 0) return null;
    }
    if (microphone >= 0 && camera >= 0) return { kind: "camera-microphone", indexes: [microphone, camera] };
    if (camera >= 0) return { kind: "camera", indexes: [camera] };
    return { kind: "microphone", indexes: [microphone] };
  } catch (e) {}
  return null;
}

// Camera C2: a device name that may cross DaliNira's IPC (1..256 characters,
// no control characters); the same rule core.js and Qt apply.
export function validMediaDeviceName(name) {
  return typeof name === "string" && name.length >= 1 && name.length <= 256 && !/[\u0000-\u001f\u007f]/.test(name);
}
const MAX_MEDIA_DEVICE_NAMES = 16;
const isCameraDevice = d => d && typeof d === "object" && d.type === "videoinput" && d.mediaSource === "camera";
const isMicrophoneDevice = d => d && typeof d === "object" && d.type === "audioinput" && d.mediaSource === "microphone";

// The names DaliNira's prompt offers for a mediaDeviceIndexes() choice:
// every camera and/or microphone of the request, at most 16 each. The device
// DaliNira would share by default comes first (the prompt preselects it),
// then the others in device order. `devices` are device views
// (microphoneDeviceView: name = rawName).
export function mediaDeviceNames(choice, devices) {
  const names = { cameras: [], microphones: [] };
  try {
    const kind = choice?.kind;
    const indexes = Array.isArray(choice?.indexes) ? choice.indexes : [];
    if (typeof kind !== "string" || !Array.isArray(devices)) return names;
    const collect = (list, test, defaultIndex) => {
      const order = devices.map((d, i) => i);
      if (Number.isInteger(defaultIndex) && test(devices[defaultIndex])) {
        order.splice(defaultIndex, 1);
        order.unshift(defaultIndex);
      }
      for (const i of order) {
        if (list.length >= MAX_MEDIA_DEVICE_NAMES) break;
        if (test(devices[i]) && validMediaDeviceName(devices[i].name)) list.push(devices[i].name);
      }
    };
    if (kind.includes("camera")) collect(names.cameras, isCameraDevice, indexes[indexes.length - 1]);
    if (kind.includes("microphone")) collect(names.microphones, isMicrophoneDevice, indexes[0]);
  } catch (e) {}
  return names;
}

// The user's choice applied to a mediaDeviceIndexes() choice: each kind's
// index becomes the first device of that kind named exactly as chosen; an
// unknown, missing or malformed name keeps the default. The microphone is the
// first index, the camera the last (mediaDeviceIndexes' order).
export function applyDeviceChoice(choice, devices, names) {
  const result = { kind: choice?.kind, indexes: Array.isArray(choice?.indexes) ? [...choice.indexes] : [] };
  try {
    if (!Array.isArray(devices) || !names || typeof names !== "object" || !result.indexes.length) return result;
    const pick = (slot, wanted, test) => {
      if (!validMediaDeviceName(wanted)) return;
      const i = devices.findIndex(d => test(d) && d.name === wanted);
      if (i >= 0) result.indexes[slot] = i;
    };
    const kind = String(result.kind);
    if (kind.includes("microphone")) pick(0, names.microphone, isMicrophoneDevice);
    if (kind.includes("camera")) pick(result.indexes.length - 1, names.camera, isCameraDevice);
  } catch (e) {}
  return result;
}
