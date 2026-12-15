/* Camera, microphone and screen capture in DaliNira's Gecko engine, decided
 * in the content process where getUserMedia asks (as Firefox's WebRTCChild).
 *
 * Meeting microphone (A1) and camera (C1): a microphone, camera or
 * camera+microphone request is offered to the user through DaliNira's
 * permission prompt (DaliNiraMediaWindow actor -> DngCore -> Qt), as one
 * question granted or denied whole. Everything else (screen, tab audio,
 * speaker choice) is denied at once, as before: without an answer a page's
 * request would wait forever. RTCPeerConnection is allowed, as in Firefox;
 * without an answer createOffer/createAnswer would wait forever as well.
 */
import { applyDeviceChoice, mediaDeviceIndexes, mediaDeviceNames, microphoneDeviceView }
  from "chrome://dng/content/DaliNiraMediaRules.sys.mjs";

const lazy = {};
ChromeUtils.defineLazyGetter(lazy, "mediaManager",
  () => Cc["@mozilla.org/mediaManagerService;1"].getService(Ci.nsIMediaManagerService));

// callID -> { devices, views, choice, windowID }: the request's devices (and
// their views), DaliNira's default choice among them and the asking window.
// Camera C2: the user may pick other devices of the same request.
const pending = new Map();

function deny(callID) {
  pending.delete(callID);
  Services.obs.notifyObservers(null, "getUserMedia:response:deny", callID);
}
function windowActor(win) {
  try {
    return win?.windowGlobalChild?.getActor("DaliNiraMediaWindow") ?? null;
  } catch (e) {
    return null;  // not an http(s) document: no actor, so the request is denied
  }
}
// Meeting microphone A2: DaliNira's noise-suppressed virtual microphone, set
// by DngCore from the launch environment (never in Tor); empty otherwise.
function preferredMicrophone() {
  try {
    const name = Services.cpmm.sharedData.get("DaliNira:MicrophoneName");
    return typeof name === "string" ? name : "";
  } catch (e) {
    return "";
  }
}
function handleRequest(subject) {
  let callID = "";
  try { callID = subject.callID; } catch (e) {}
  if (typeof callID !== "string" || !callID) return;
  try {
    const devices = [...subject.devices].map(d => d.QueryInterface(Ci.nsIMediaDevice));
    const preferred = preferredMicrophone();
    const views = devices.map(microphoneDeviceView);
    const choice = mediaDeviceIndexes(subject.type, subject.getConstraints(), views, preferred);
    const win = choice ? Services.wm.getOuterWindowWithId(subject.windowID) : null;
    const actor = win ? windowActor(win) : null;
    if (!actor) {
      deny(callID);
      return;
    }
    pending.set(callID, { devices, views, choice, windowID: subject.windowID });
    const { cameras, microphones } = mediaDeviceNames(choice, views);
    actor.sendAsyncMessage("Media:Request", { callID, kind: choice.kind, cameras, microphones });
  } catch (e) {
    deny(callID);
  }
}
// The window's capture state: { microphone, camera }, false when unknown.
function captured(win) {
  const camera = {}, microphone = {}, screen = {}, window = {}, browser = {}, devices = {};
  try {
    lazy.mediaManager.mediaCaptureWindowState(win, camera, microphone, screen, window, browser, devices);
  } catch (e) {
    return { microphone: false, camera: false };
  }
  const on = state => state.value !== undefined && state.value !== lazy.mediaManager.STATE_NOCAPTURE;
  return { microphone: on(microphone), camera: on(camera) };
}
function reportCapture(win, ended) {
  const actor = win ? windowActor(win) : null;
  if (actor) actor.sendAsyncMessage("Media:Capture", ended ? { microphone: false, camera: false } : captured(win));
}

export class DaliNiraMediaChild extends JSProcessActorChild {
  observe(subject, topic, data) {
    try {
      if (topic === "getUserMedia:request") {
        handleRequest(subject);
      } else if (topic === "PeerConnection:request") {
        Services.obs.notifyObservers(null, "PeerConnection:response:allow", subject.callID);
      } else if (topic === "recording-device-events") {
        const win = subject?.QueryInterface?.(Ci.nsIPropertyBag)?.getProperty("window");
        reportCapture(win, false);
      } else if (topic === "recording-window-ended") {
        reportCapture(Services.wm.getOuterWindowWithId(data), true);
      }
    } catch (e) {}
  }
}

// The answer DaliNira gave for a request of this window.
export class DaliNiraMediaWindowChild extends JSWindowActorChild {
  receiveMessage(message) {
    if (message.name === "Media:Stop") {
      // Firefox's own revoke (WebRTCChild "webrtc:StopSharing"): MediaManager
      // stops every capture of this inner window.
      const innerWindowId = this.manager?.innerWindowId;
      if (innerWindowId) Services.obs.notifyObservers(null, "getUserMedia:revoke", String(innerWindowId));
      return;
    }
    const callID = message.data?.callID;
    const request = typeof callID === "string" ? pending.get(callID) : null;
    if (!request) return;
    pending.delete(callID);
    // Only the window that asked, and only an explicit allow.
    if (message.name !== "Media:Allow" || !this.contentWindow ||
        Services.wm.getOuterWindowWithId(request.windowID) !== this.contentWindow) {
      Services.obs.notifyObservers(null, "getUserMedia:response:deny", callID);
      return;
    }
    // Camera C2: the devices the user picked in DaliNira's prompt, by name,
    // among this request's own devices; otherwise DaliNira's default choice.
    const chosen = applyDeviceChoice(request.choice, request.views,
      { camera: message.data?.camera, microphone: message.data?.microphone });
    const allowed = Cc["@mozilla.org/array;1"].createInstance(Ci.nsIMutableArray);
    for (const i of chosen.indexes) allowed.appendElement(request.devices[i]);
    Services.obs.notifyObservers(allowed, "getUserMedia:response:allow", callID);
  }
}
