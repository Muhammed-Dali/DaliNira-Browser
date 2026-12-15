/* Content-process observer for Gecko EME requests (drm-v1).
 *
 * Mirrors toolkit/browser's EncryptedMediaChild for DaliNira's Gecko host:
 * observes `mediakeys-request` notifications emitted by MediaKeySystemAccess,
 * answers `is-capture-possible` in-process (DaliNira denies screen capture),
 * and forwards validated key-system status notices to DaliNiraEncryptedMediaParent.
 */
export class DaliNiraEncryptedMediaChild extends JSWindowActorChild {
  observe(subject, topic, data) {
    if (topic !== "mediakeys-request" || typeof data !== "string" || data.length > 2048) {
      return;
    }
    let parsed;
    try {
      parsed = JSON.parse(data);
    } catch (_) {
      return;
    }
    if (!parsed || typeof parsed !== "object") {
      return;
    }
    const status = typeof parsed.status === "string" ? parsed.status : "";
    const keySystem = typeof parsed.keySystem === "string" ? parsed.keySystem : "";
    if (!status) {
      return;
    }
    if (status === "is-capture-possible") {
      Services.obs.notifyObservers(null, "mediakeys-response", "capture-not-possible");
      return;
    }
    this.sendAsyncMessage("DaliNiraEME:Request", { status, keySystem });
  }
}
