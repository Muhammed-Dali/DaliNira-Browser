/* Native media-session bridge for DaliNira's Linux MPRIS2 service
 * (media-session-v1). Observes Gecko's per-tab MediaController (metadata,
 * playback state, position state, supported keys) in normal, non-private,
 * non-Tor tabs, fetches the active artwork anonymously through Gecko's own
 * network stack into the session export directory, and executes validated
 * media-control actions from DaliNira.
 *
 * Web content never receives this object or IPC. */
"use strict";
const DngMediaControl = (() => {
  const FEATURE = "media-session-v1";
  const EXPORT_ROOT = Services.env.get("DNG_EXPORT_ROOT");
  const { NetUtil } = ChromeUtils.importESModule("resource://gre/modules/NetUtil.sys.mjs");
  const MAX_ART_BYTES = 2 * 1024 * 1024;
  const MAX_TEXT = 512;
  const ALLOWED_KEYS = new Set([
    "focus", "play", "pause", "playpause", "stop",
    "previoustrack", "nexttrack", "seekbackward", "seekforward", "seekto",
  ]);

  let enabled = false;
  let activeTabId = null;
  let lastPayload = "";
  const tabState = new Map();  // tabId -> { mc, position, artUrl, artToken, artFetchSeq, lastActivated, lastUrl, lastTitle }
  let artSeq = 0;
  let writtenArtFiles = [];

  function isTorProfileMode() {
    return Services.prefs.getBoolPref("dalinira.tor.mode", false);
  }
  function isEligibleTab(t) {
    if (!t || !DngTabs.tabs.has(t.id) || t.crashed || t.closing || t.lifecycleDiscarded) return false;
    if (isTorProfileMode()) return false;
    if (t.display?.private || t.browser?.browsingContext?.usePrivateBrowsing) return false;
    return true;
  }
  function clipText(value) {
    if (typeof value !== "string") return "";
    return value.replace(/[\x00-\x1f\x7f]/g, " ").trim().slice(0, MAX_TEXT);
  }
  function tokenHex() {
    return Services.uuid.generateUUID().toString().replace(/[{}-]/g, "");
  }

  function parseArtSize(sizes) {
    if (typeof sizes !== "string") return 0;
    let best = 0;
    for (const part of sizes.trim().split(/\s+/)) {
      const m = /^(\d+)x(\d+)$/i.exec(part);
      if (!m) continue;
      const w = Number(m[1]), h = Number(m[2]);
      if (w > 0 && h > 0 && w <= 2048 && h <= 2048) best = Math.max(best, Math.min(w, h));
    }
    return best;
  }

  function pickArtworkUrl(artwork) {
    if (!Array.isArray(artwork) || !artwork.length) return "";
    let bestUrl = "";
    let bestScore = -1;
    for (const item of artwork) {
      const src = typeof item?.src === "string" ? item.src.trim() : "";
      if (!src || src.length > 4096) continue;
      if (!/^https:\/\//i.test(src) && !/^data:image\/(png|jpeg|jpg|webp|gif);base64,/i.test(src)) continue;
      const size = parseArtSize(item.sizes);
      // Prefer crisp artwork around 256..512px, otherwise largest available.
      const score = size === 0 ? 1 : (size <= 640 ? 1000 + size : 1000 - Math.min(900, size - 640));
      if (score > bestScore) {
        bestScore = score;
        bestUrl = src;
      }
    }
    return bestUrl;
  }

  function hasValidImageMagic(bytes) {
    if (!bytes || bytes.length < 12) return false;
    // PNG
    if (bytes[0] === 0x89 && bytes[1] === 0x50 && bytes[2] === 0x4e && bytes[3] === 0x47) return true;
    // JPEG
    if (bytes[0] === 0xff && bytes[1] === 0xd8 && bytes[2] === 0xff) return true;
    // GIF
    if (bytes[0] === 0x47 && bytes[1] === 0x49 && bytes[2] === 0x46 && bytes[3] === 0x38) return true;
    // WebP (RIFF....WEBP)
    if (bytes[0] === 0x52 && bytes[1] === 0x49 && bytes[2] === 0x46 && bytes[3] === 0x46 &&
        bytes[8] === 0x57 && bytes[9] === 0x45 && bytes[10] === 0x42 && bytes[11] === 0x50) return true;
    return false;
  }

  function decodeDataImageUrl(url) {
    const comma = url.indexOf(",");
    if (comma < 0) return null;
    const b64 = url.slice(comma + 1);
    if (b64.length > MAX_ART_BYTES * 2) return null;
    try {
      const binary = atob(b64);
      if (!binary.length || binary.length > MAX_ART_BYTES) return null;
      const bytes = new Uint8Array(binary.length);
      for (let i = 0; i < binary.length; ++i) bytes[i] = binary.charCodeAt(i) & 0xff;
      return hasValidImageMagic(bytes) ? bytes : null;
    } catch (_) {
      return null;
    }
  }

  // The page's own content principal (never the system principal): the
  // artwork request then passes content blocking and keeps the tab's origin
  // attributes, like any image the page loads. HTTPS only.
  function pagePrincipal(t) {
    const principal = t?.browser?.browsingContext?.currentWindowGlobal?.documentPrincipal;
    return principal && principal.isContentPrincipal && !principal.isSystemPrincipal ? principal : null;
  }
  function fetchRemoteImage(url, principal) {
    return new Promise(resolve => {
      try {
        const uri = Services.io.newURI(url);
        if (!principal || !uri.schemeIs("https") || uri.userPass) {
          resolve(null);
          return;
        }
        const channel = Services.io.newChannelFromURI(
          uri,
          null,
          principal,
          principal,
          Ci.nsILoadInfo.SEC_ALLOW_CROSS_ORIGIN_SEC_CONTEXT_IS_NULL,
          Ci.nsIContentPolicy.TYPE_IMAGE
        );
        channel.loadFlags |= Ci.nsIRequest.LOAD_ANONYMOUS | Ci.nsIRequest.LOAD_BACKGROUND;
        if (channel instanceof Ci.nsIHttpChannelInternal) channel.blockAuthPrompt = true;
        NetUtil.asyncFetch(channel, (stream, status) => {
          try {
            if (!Components.isSuccessCode(status) || !stream) {
              resolve(null);
              return;
            }
            const bin = Cc["@mozilla.org/binaryinputstream;1"].createInstance(Ci.nsIBinaryInputStream);
            bin.setInputStream(stream);
            const chunks = [];
            let total = 0;
            while (true) {
              let avail = 0;
              try { avail = bin.available(); } catch (_) { break; }
              if (avail <= 0) break;
              if (total + avail > MAX_ART_BYTES) {
                resolve(null);
                return;
              }
              const part = new Uint8Array(avail);
              bin.readArrayBuffer(avail, part.buffer);
              chunks.push(part);
              total += avail;
            }
            if (!total) {
              resolve(null);
              return;
            }
            const out = new Uint8Array(total);
            let offset = 0;
            for (const c of chunks) {
              out.set(c, offset);
              offset += c.length;
            }
            resolve(hasValidImageMagic(out) ? out : null);
          } catch (_) {
            resolve(null);
          } finally {
            try { stream?.close(); } catch (_) {}
          }
        });
      } catch (_) {
        resolve(null);
      }
    });
  }

  async function writeArtExport(bytes) {
    if (!EXPORT_ROOT || !bytes) return "";
    const token = tokenHex();
    const path = PathUtils.join(EXPORT_ROOT, `mpris-raw-${token}.bin`);
    try {
      await IOUtils.write(path, bytes, { mode: "create" });
      writtenArtFiles.push(path);
      while (writtenArtFiles.length > 4) {
        const old = writtenArtFiles.shift();
        IOUtils.remove(old, { ignoreAbsent: true }).catch(() => {});
      }
      return token;
    } catch (_) {
      return "";
    }
  }

  async function ensureArtwork(t, entry, artUrl) {
    if (!artUrl || !EXPORT_ROOT) return;
    if (entry.artUrl === artUrl && entry.artToken) return;
    if (entry.pendingArtUrl === artUrl) return;
    const seq = ++artSeq;
    entry.pendingArtUrl = artUrl;
    entry.artFetchSeq = seq;
    const bytes = artUrl.startsWith("data:") ? decodeDataImageUrl(artUrl) : await fetchRemoteImage(artUrl, pagePrincipal(t));
    if (tabState.get(t.id) !== entry || entry.artFetchSeq !== seq) return;
    entry.pendingArtUrl = "";
    if (!bytes) return;
    const token = await writeArtExport(bytes);
    if (!token || tabState.get(t.id) !== entry || entry.artFetchSeq !== seq) return;
    entry.artUrl = artUrl;
    entry.artToken = token;
    publish();
  }

  function readMetadata(t, mc) {
    let raw = null;
    try { raw = mc.getMetadata(); } catch (_) {}
    const title = clipText(raw?.title) || clipText(t.browser?.contentTitle || "");
    const artist = clipText(raw?.artist);
    const album = clipText(raw?.album);
    const artUrl = pickArtworkUrl(raw?.artwork);
    return { title, artist, album, artUrl };
  }

  function readSupportedKeys(mc) {
    const out = [];
    try {
      for (const key of mc.supportedKeys || []) {
        if (typeof key === "string" && ALLOWED_KEYS.has(key) && !out.includes(key)) out.push(key);
      }
    } catch (_) {}
    return out;
  }

  function readPlaybackState(mc) {
    try {
      const s = mc.playbackState;
      if (s === "playing" || s === "paused" || s === "none") return s;
    } catch (_) {}
    return mc.isPlaying ? "playing" : "none";
  }

  function isControllerLive(mc) {
    try {
      return !!(mc && (mc.isActive || mc.isPlaying || mc.isAnyMediaBeingControlled));
    } catch (_) {
      return false;
    }
  }

  function pickMainTab() {
    let bestPlaying = null;
    let bestOther = null;
    for (const [id, entry] of tabState) {
      const t = DngTabs.tabs.get(id);
      if (!isEligibleTab(t)) continue;
      const mc = t.browser?.browsingContext?.mediaController;
      if (!mc || mc !== entry.mc || !isControllerLive(mc)) continue;
      const pb = readPlaybackState(mc);
      if (pb === "playing" || mc.isPlaying) {
        if (!bestPlaying || entry.lastActivated >= bestPlaying.entry.lastActivated) {
          bestPlaying = { tab: t, entry, mc };
        }
      } else if (pb === "paused" || mc.isActive) {
        if (!bestOther || entry.lastActivated >= bestOther.entry.lastActivated) {
          bestOther = { tab: t, entry, mc };
        }
      }
    }
    return bestPlaying || bestOther;
  }

  function currentPositionSnapshot(entry, pb) {
    const pos = entry.position;
    if (!pos) return { hasPosition: false, duration: 0, position: 0, playbackRate: 1.0 };
    let current = pos.position;
    if (pos.wasPlaying && pos.updatedAt > 0) {
      const elapsedSec = Math.max(0, (Date.now() - pos.updatedAt) / 1000);
      current = pos.position + elapsedSec * pos.playbackRate;
      if (pos.duration > 0) current = Math.min(current, pos.duration);
    }
    if (pb !== "playing" && pos.wasPlaying) {
      pos.position = current;
      pos.updatedAt = Date.now();
      pos.wasPlaying = false;
    } else if (pb === "playing" && !pos.wasPlaying) {
      pos.updatedAt = Date.now();
      pos.wasPlaying = true;
    }
    return {
      hasPosition: pos.duration > 0,
      duration: pos.duration,
      position: Math.max(0, current),
      playbackRate: pos.playbackRate,
    };
  }

  function publish() {
    if (!enabled || !DngIpc.connected || DngIpc.protocol !== 3) return;
    const chosen = pickMainTab();
    if (!chosen) {
      activeTabId = null;
      const empty = { active: false };
      const key = JSON.stringify(empty);
      if (key !== lastPayload) {
        lastPayload = key;
        DngIpc.send("media-session", empty);
      }
      return;
    }
    const { tab, entry, mc } = chosen;
    activeTabId = tab.id;
    const pb = readPlaybackState(mc);
    const meta = readMetadata(tab, mc);
    const pageUrl = (() => {
      try {
        const spec = tab.browser?.browsingContext?.currentURI?.spec || "";
        return /^https?:\/\//i.test(spec) ? spec.slice(0, 2048) : "";
      } catch (_) {
        return "";
      }
    })();
    // Keep existing artwork when the artwork URL is unchanged (or briefly empty
    // on the same page/title). Only clear artwork when switching to a genuinely
    // different track that supplies no artwork.
    if (meta.artUrl) {
      if (meta.artUrl !== entry.artUrl) {
        ensureArtwork(tab, entry, meta.artUrl);
      }
    } else if (entry.artToken && (entry.lastUrl !== pageUrl || (meta.title && entry.lastTitle && meta.title !== entry.lastTitle))) {
      entry.artUrl = "";
      entry.artToken = "";
    }
    entry.lastUrl = pageUrl;
    if (meta.title) entry.lastTitle = meta.title;

    const keys = readSupportedKeys(mc);
    const pos = currentPositionSnapshot(entry, pb);
    const report = {
      active: true,
      tabId: tab.id,
      playbackState: pb,
      title: meta.title,
      artist: meta.artist,
      album: meta.album,
      url: pageUrl,
      artToken: entry.artToken || "",
      supportedKeys: keys,
      hasPosition: pos.hasPosition,
      duration: pos.duration,
      position: pos.position,
      playbackRate: pos.playbackRate,
    };
    const key = JSON.stringify(report);
    if (key !== lastPayload) {
      lastPayload = key;
      DngIpc.send("media-session", report);
    }
  }

  function detachEntry(tabId) {
    const entry = tabState.get(tabId);
    if (!entry) return;
    tabState.delete(tabId);
    if (entry.mc && entry.handlers) {
      for (const [ev, fn] of Object.entries(entry.handlers)) {
        try { entry.mc.removeEventListener(ev, fn); } catch (_) {}
      }
    }
  }

  function observeTab(t) {
    if (!enabled) return;
    if (!isEligibleTab(t)) {
      if (tabState.has(t?.id)) {
        detachEntry(t.id);
        publish();
      }
      return;
    }
    const mc = t.browser?.browsingContext?.mediaController;
    if (!mc) return;
    const existing = tabState.get(t.id);
    if (existing?.mc === mc) return;
    detachEntry(t.id);
    const entry = {
      mc,
      position: null,
      artUrl: "",
      pendingArtUrl: "",
      artToken: "",
      artFetchSeq: 0,
      lastActivated: isControllerLive(mc) ? Date.now() : 0,
      lastUrl: "",
      lastTitle: "",
      handlers: {},
    };
    const bump = () => {
      entry.lastActivated = Date.now();
      publish();
    };
    entry.handlers = {
      activated: bump,
      deactivated: () => {
        entry.position = null;
        publish();
      },
      playbackstatechange: () => {
        const pb = readPlaybackState(mc);
        if (pb === "playing") entry.lastActivated = Date.now();
        if (entry.position) currentPositionSnapshot(entry, pb);
        publish();
      },
      metadatachange: () => publish(),
      supportedkeyschange: () => publish(),
      audiblechange: () => {
        if (mc.isAudible) entry.lastActivated = Date.now();
        publish();
      },
      positionstatechange: event => {
        const duration = Number(event?.duration);
        const position = Number(event?.position);
        const rawRate = Number(event?.playbackRate);
        const playbackRate = Number.isFinite(rawRate) && rawRate > 0 && rawRate <= 16 ? rawRate : 1.0;
        if (Number.isFinite(duration) && duration > 0 && duration <= 86400 * 30 &&
            Number.isFinite(position) && position >= 0) {
          const pb = readPlaybackState(mc);
          entry.position = {
            duration,
            position: Math.min(position, duration),
            playbackRate,
            updatedAt: Date.now(),
            wasPlaying: pb === "playing",
          };
        } else {
          entry.position = null;
        }
        publish();
      },
    };
    for (const [ev, fn] of Object.entries(entry.handlers)) {
      try { mc.addEventListener(ev, fn); } catch (_) {}
    }
    tabState.set(t.id, entry);
    if (isControllerLive(mc)) publish();
  }

  function retire(t) {
    if (!t) return;
    const had = tabState.has(t.id);
    detachEntry(t.id);
    if (had || activeTabId === t.id) publish();
  }

  function poll(t) {
    if (!enabled) return;
    observeTab(t);
  }

  function action(msg) {
    if (!enabled) throw new Error("invalid-argument");
    const act = msg.action;
    if (typeof act !== "string" ||
        !["play", "pause", "playpause", "stop", "next", "previous", "seek", "set_position"].includes(act)) {
      throw new Error("invalid-argument");
    }
    const t = DngTabs.tabs.get(msg.tabId);
    if (!t || !isEligibleTab(t)) throw new Error("unknown-tab");
    const mc = t.browser?.browsingContext?.mediaController;
    if (!mc) throw new Error("tab-busy");
    const entry = tabState.get(t.id);
    switch (act) {
      case "play": mc.play(); break;
      case "pause": mc.pause(); break;
      case "playpause":
        if (readPlaybackState(mc) === "playing") mc.pause();
        else mc.play();
        break;
      case "stop": mc.stop(); break;
      case "next": mc.nextTrack(); break;
      case "previous": mc.prevTrack(); break;
      case "seek": {
        const offset = Number(msg.offset);
        if (!Number.isFinite(offset) || Math.abs(offset) > 86400) throw new Error("invalid-argument");
        const keys = readSupportedKeys(mc);
        if (offset >= 0 && keys.includes("seekforward")) {
          mc.seekForward(offset);
        } else if (offset < 0 && keys.includes("seekbackward")) {
          mc.seekBackward(-offset);
        } else if (entry?.position && keys.includes("seekto")) {
          const snap = currentPositionSnapshot(entry, readPlaybackState(mc));
          const target = Math.max(0, Math.min(snap.duration, snap.position + offset));
          mc.seekTo(target, false);
        } else if (offset >= 0) {
          mc.seekForward(offset);
        } else {
          mc.seekBackward(-offset);
        }
        break;
      }
      case "set_position": {
        const pos = Number(msg.position);
        if (!Number.isFinite(pos) || pos < 0 || pos > 86400 * 30) throw new Error("invalid-argument");
        mc.seekTo(pos, false);
        break;
      }
    }
    return {};
  }

  function negotiate(features) {
    enabled = !isTorProfileMode() && !!EXPORT_ROOT &&
              Array.isArray(features) && features.includes(FEATURE);
    lastPayload = "";
    if (enabled) {
      for (const t of DngTabs.tabs.values()) observeTab(t);
      publish();
    }
  }

  return { feature: FEATURE, get enabled() { return enabled; }, negotiate, observeTab, poll, retire, action };
})();
