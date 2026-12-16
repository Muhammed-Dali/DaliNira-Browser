#include "pipewire_audio_bridge.h"
#include "pipewire_stream_recovery.h"

#include <QCoreApplication>
#include <QDebug>
#include <QMetaObject>
#include <QTimer>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <unistd.h>

#ifdef DALINIRA_HAS_PIPEWIRE
#include <pipewire/pipewire.h>
#include <spa/param/audio/raw-utils.h>
#include <spa/param/latency-utils.h>
#include <spa/param/props.h>
#include <spa/pod/iter.h>
#endif

namespace dalinira::audio {

namespace {

#ifdef DALINIRA_HAS_PIPEWIRE
// Lock-free single-producer, single-consumer stereo float32 ring buffer.
// Power-of-two capacity (16384 stereo frames ≈ 341 ms @ 48 kHz) keeps memory
// fixed (~128 KiB) with zero heap allocations in PipeWire RT callbacks.
//
// Ownership is strict: only the producer (sink capture callback) writes
// writePos_, only the consumer (playback callback) writes readPos_. Latency
// trimming and resets therefore happen on the consumer side; other threads
// only raise requestReset().
class StereoRingBuffer {
 public:
  static constexpr std::size_t kCapacity = 16384;
  static constexpr std::size_t kMask = kCapacity - 1;

  // Any thread: the consumer discards everything queued before its next read.
  void requestReset() { resetRequested_.store(true, std::memory_order_release); }

  // Producer only. Drops the newest frames when the consumer has stalled and
  // the buffer is full (never moves the read position).
  void write(const float *interleaved, std::size_t frames) {
    if (!interleaved || frames == 0) return;
    const std::size_t r = readPos_.load(std::memory_order_acquire);
    const std::size_t w = writePos_.load(std::memory_order_relaxed);
    const std::size_t freeSpace = kCapacity - (w - r);
    const std::size_t toWrite = std::min(frames, freeSpace);
    const std::size_t firstIdx = w & kMask;
    const std::size_t firstChunk = std::min(toWrite, kCapacity - firstIdx);
    std::memcpy(&data_[firstIdx * 2], interleaved, firstChunk * 2 * sizeof(float));
    if (toWrite > firstChunk) {
      std::memcpy(&data_[0], interleaved + firstChunk * 2, (toWrite - firstChunk) * 2 * sizeof(float));
    }
    writePos_.store(w + toWrite, std::memory_order_release);
  }

  // Consumer only. Keeps at most maxQueuedFrames queued before reading, so a
  // late-starting playback stream cannot leave a permanent, unreported delay
  // (the sink and playback streams share one driver, so the steady-state fill
  // is at most one quantum).
  std::size_t read(float *interleaved, std::size_t frames, std::size_t maxQueuedFrames) {
    if (!interleaved || frames == 0) return 0;
    const std::size_t w = writePos_.load(std::memory_order_acquire);
    std::size_t r = readPos_.load(std::memory_order_relaxed);
    if (resetRequested_.exchange(false, std::memory_order_acq_rel)) {
      r = w;
    } else if (w - r > maxQueuedFrames) {
      r = w - maxQueuedFrames;
    }
    const std::size_t avail = w - r;
    const std::size_t toRead = std::min(frames, avail);
    if (toRead > 0) {
      const std::size_t firstIdx = r & kMask;
      const std::size_t firstChunk = std::min(toRead, kCapacity - firstIdx);
      std::memcpy(interleaved, &data_[firstIdx * 2], firstChunk * 2 * sizeof(float));
      if (toRead > firstChunk) {
        std::memcpy(interleaved + firstChunk * 2, &data_[0], (toRead - firstChunk) * 2 * sizeof(float));
      }
    }
    // Also publishes a reset or trim when nothing was read.
    readPos_.store(r + toRead, std::memory_order_release);
    return toRead;
  }

 private:
  std::array<float, kCapacity * 2> data_{};
  std::atomic<std::size_t> readPos_{0};
  std::atomic<std::size_t> writePos_{0};
  std::atomic<bool> resetRequested_{false};
};
#endif

}  // namespace

struct PipeWireAudioBridge::Impl {
#ifdef DALINIRA_HAS_PIPEWIRE
  PipeWireAudioBridge *owner = nullptr;
  pw_thread_loop *loop = nullptr;
  pw_context *context = nullptr;
  pw_core *core = nullptr;
  spa_hook coreListener{};
  pw_stream *captureStream = nullptr;
  spa_hook captureListener{};
  pw_stream *playbackStream = nullptr;
  spa_hook playbackListener{};

  int syncSeq = 0;
  bool syncDone = false;
  bool coreError = false;
  bool playbackVolumeSet = false;  // master output set to unity once per start()

  StereoRingBuffer ring;
  std::array<float, 8192 * 2> scratch{};

  // Page volume. Gecko applies element.volume (and mute) as the volume of its
  // own PipeWire stream (cubeb-pulse sets the sink-input volume when the sink
  // has no flat volume), so it is applied before the signal reaches the sink
  // and the DSP cannot hear it. Watch the Props of every node linked into the
  // sink and hand the loudest one's volume to the DSP. Loop thread only.
  struct WatchedNode {
    Impl *impl = nullptr;
    pw_proxy *proxy = nullptr;
    spa_hook listener{};
    float volume = 1.0f;
  };
  struct LinkEnds {
    uint32_t outputNode = SPA_ID_INVALID;
    uint32_t inputNode = SPA_ID_INVALID;
  };
  pw_registry *registry = nullptr;
  spa_hook registryListener{};
  std::map<uint32_t, LinkEnds> links;                          // link id -> ends
  std::map<uint32_t, std::unique_ptr<WatchedNode>> watched;   // node id -> watcher

  static uint32_t dictId(const spa_dict *props, const char *key) {
    const char *value = props ? spa_dict_lookup(props, key) : nullptr;
    if (!value || !*value) return SPA_ID_INVALID;
    char *end = nullptr;
    const unsigned long id = std::strtoul(value, &end, 10);
    return (end && *end == '\0') ? static_cast<uint32_t>(id) : SPA_ID_INVALID;
  }

  void publishInputVolume() {
    float loudest = watched.empty() ? 1.0f : 0.0f;
    for (const auto &entry : watched) loudest = std::max(loudest, entry.second->volume);
    loudest = std::clamp(loudest, 0.0f, 1.0f);
    owner->dsp_.setInputVolume(loudest);
    static const bool trace = qEnvironmentVariableIsSet("DALINIRA_AUDIO_EFFECTS_TRACE");
    if (trace && std::abs(loudest - publishedVolume) > 0.005f) {
      qInfo().noquote() << "[DaliNira PipeWire] page volume" << loudest << "from" << watched.size() << "stream(s)";
    }
    publishedVolume = loudest;
  }
  float publishedVolume = 1.0f;

  static void onNodeParam(void *userdata, int seq, uint32_t id, uint32_t index, uint32_t next,
                          const struct spa_pod *param) {
    Q_UNUSED(seq);
    Q_UNUSED(index);
    Q_UNUSED(next);
    auto *node = static_cast<WatchedNode *>(userdata);
    if (id != SPA_PARAM_Props || !param || !spa_pod_is_object(param)) return;
    bool mute = false;
    float master = 1.0f;
    float channels = -1.0f;
    const auto *object = reinterpret_cast<const struct spa_pod_object *>(param);
    const struct spa_pod_prop *prop = nullptr;
    SPA_POD_OBJECT_FOREACH(object, prop) {
      switch (prop->key) {
        case SPA_PROP_mute: {
          bool value = false;
          if (spa_pod_get_bool(&prop->value, &value) >= 0) mute = value;
          break;
        }
        case SPA_PROP_volume: {
          float value = 1.0f;
          if (spa_pod_get_float(&prop->value, &value) >= 0) master = value;
          break;
        }
        case SPA_PROP_channelVolumes: {
          std::array<float, SPA_AUDIO_MAX_CHANNELS> values{};
          const uint32_t count = spa_pod_copy_array(&prop->value, SPA_TYPE_Float, values.data(),
                                                    static_cast<uint32_t>(values.size()));
          for (uint32_t i = 0; i < count; ++i) channels = std::max(channels, values[i]);
          break;
        }
        default:
          break;
      }
    }
    const float level = mute ? 0.0f : master * (channels >= 0.0f ? channels : 1.0f);
    node->volume = std::isfinite(level) ? std::clamp(level, 0.0f, 1.0f) : 1.0f;
    node->impl->publishInputVolume();
  }

  void unwatch(uint32_t nodeId) {
    const auto it = watched.find(nodeId);
    if (it == watched.end()) return;
    spa_hook_remove(&it->second->listener);
    pw_proxy_destroy(it->second->proxy);
    watched.erase(it);
  }

  // Watches exactly the nodes that have a link into the sink.
  void refreshWatched() {
    if (!registry || !captureStream) return;
    const uint32_t sinkId = pw_stream_get_node_id(captureStream);
    std::map<uint32_t, bool> feeding;
    if (sinkId != SPA_ID_INVALID) {
      for (const auto &entry : links) {
        if (entry.second.inputNode == sinkId && entry.second.outputNode != SPA_ID_INVALID) {
          feeding[entry.second.outputNode] = true;
        }
      }
    }
    for (auto it = watched.begin(); it != watched.end();) {
      const uint32_t nodeId = it->first;
      ++it;
      if (!feeding.count(nodeId)) unwatch(nodeId);
    }
    for (const auto &entry : feeding) {
      const uint32_t nodeId = entry.first;
      if (watched.count(nodeId)) continue;
      auto *proxy = static_cast<pw_proxy *>(
          pw_registry_bind(registry, nodeId, PW_TYPE_INTERFACE_Node, PW_VERSION_NODE, 0));
      if (!proxy) continue;
      auto node = std::make_unique<WatchedNode>();
      node->impl = this;
      node->proxy = proxy;
      static pw_node_events nodeEvents{};
      nodeEvents.version = PW_VERSION_NODE_EVENTS;
      nodeEvents.param = onNodeParam;
      pw_node_add_listener(reinterpret_cast<pw_node *>(proxy), &node->listener, &nodeEvents, node.get());
      uint32_t ids[1] = {SPA_PARAM_Props};
      pw_node_subscribe_params(reinterpret_cast<pw_node *>(proxy), ids, 1);
      watched.emplace(nodeId, std::move(node));
    }
    publishLinkedInput(!feeding.empty());
    publishInputVolume();
  }

  // Whether some stream plays into the sink: after a rebuild the controller
  // keeps asking tabs to reopen their audio until one does.
  void publishLinkedInput(bool linked) {
    const bool was = owner->inputLinked_.exchange(linked, std::memory_order_acq_rel);
    static const bool trace = qEnvironmentVariableIsSet("DALINIRA_AUDIO_EFFECTS_TRACE");
    if (trace && was != linked) qInfo().noquote() << "[DaliNira PipeWire] input linked:" << linked;
  }

  static void onRegistryGlobal(void *userdata, uint32_t id, uint32_t permissions, const char *type,
                               uint32_t version, const struct spa_dict *props) {
    Q_UNUSED(permissions);
    Q_UNUSED(version);
    auto *self = static_cast<Impl *>(userdata);
    if (!type || std::strcmp(type, PW_TYPE_INTERFACE_Link) != 0) return;
    LinkEnds ends;
    ends.outputNode = dictId(props, PW_KEY_LINK_OUTPUT_NODE);
    ends.inputNode = dictId(props, PW_KEY_LINK_INPUT_NODE);
    self->links[id] = ends;
    self->refreshWatched();
  }

  static void onRegistryGlobalRemove(void *userdata, uint32_t id) {
    auto *self = static_cast<Impl *>(userdata);
    const bool wasLink = self->links.erase(id) > 0;
    if (self->watched.count(id)) self->unwatch(id);
    if (wasLink) self->refreshWatched();
    else self->publishInputVolume();
  }

  void stopWatching() {
    while (!watched.empty()) unwatch(watched.begin()->first);
    links.clear();
    publishLinkedInput(false);
    if (registry) {
      spa_hook_remove(&registryListener);
      pw_proxy_destroy(reinterpret_cast<pw_proxy *>(registry));
      registry = nullptr;
    }
    owner->dsp_.setInputVolume(1.0f);
  }

  static void onCoreDone(void *userdata, uint32_t id, int seq) {
    auto *self = static_cast<Impl *>(userdata);
    if (id == PW_ID_CORE && seq == self->syncSeq) {
      self->syncDone = true;
      pw_thread_loop_signal(self->loop, false);
    }
  }

  static void onCoreError(void *userdata, uint32_t id, int seq, int res, const char *message) {
    Q_UNUSED(seq);
    auto *self = static_cast<Impl *>(userdata);
    if (id == PW_ID_CORE) {
      self->coreError = true;
      qWarning().noquote() << "[DaliNira PipeWire] core error" << res << (message ? message : "");
      pw_thread_loop_signal(self->loop, false);
      // After setup (bridge active) a lost connection (a restart, a crash)
      // rebuilds the bridge. Other core errors, e.g. a request to a node that
      // was just destroyed, do not. Setup errors keep start()'s path.
      if (self->owner && pipewire_recovery::isConnectionLoss(res)) self->owner->noteCoreLost();
    }
  }

  // The sink and the playback stream are two separate PipeWire nodes, so the
  // graph cannot see that audio entering the sink leaves through the playback
  // stream. Like module-loopback, forward each latency report to the other
  // side: the real output's latency (Bluetooth, USB, HDMI) then reaches Gecko,
  // which uses it for audio/video sync, and the input-side latency reaches the
  // device. Only the expected direction is forwarded, so reports never loop.
  static void forwardLatency(const struct spa_pod *param, enum spa_direction expected, pw_stream *target) {
    if (!param || !target) return;
    struct spa_latency_info latency{};
    if (spa_latency_parse(param, &latency) < 0 || latency.direction != expected) return;
    uint8_t buffer[1024];
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
    const spa_pod *params[1] = {spa_latency_build(&builder, SPA_PARAM_Latency, &latency)};
    if (params[0]) pw_stream_update_params(target, params, 1);
  }

  static void onPlaybackParamChanged(void *userdata, uint32_t id, const struct spa_pod *param) {
    auto *self = static_cast<Impl *>(userdata);
    // Downstream (device) latency arrives on the playback stream: tell the sink.
    if (id == SPA_PARAM_Latency) forwardLatency(param, SPA_DIRECTION_INPUT, self->captureStream);
  }

  static void onCaptureParamChanged(void *userdata, uint32_t id, const struct spa_pod *param) {
    auto *self = static_cast<Impl *>(userdata);
    if (id == SPA_PARAM_Latency) {
      // Upstream (Gecko) latency arrives on the sink: tell the playback stream.
      forwardLatency(param, SPA_DIRECTION_OUTPUT, self->playbackStream);
      return;
    }
    if (!param || id != SPA_PARAM_Format) return;
    struct spa_audio_info_raw info{};
    if (spa_format_audio_raw_parse(param, &info) >= 0 && info.rate >= 8000 && info.rate <= 192000) {
      self->owner->sampleRate_.store(static_cast<int>(info.rate), std::memory_order_release);
      self->owner->dsp_.setSampleRate(static_cast<int>(info.rate));
    }
  }

  static void onCaptureStateChanged(void *userdata, enum pw_stream_state oldState,
                                    enum pw_stream_state state, const char *error) {
    Q_UNUSED(oldState);
    auto *self = static_cast<Impl *>(userdata);
    if (state == PW_STREAM_STATE_ERROR && error) {
      qWarning().noquote() << "[DaliNira PipeWire] sink stream error:" << error;
    }
    const bool nowStreaming = (state == PW_STREAM_STATE_STREAMING);
    const bool wasStreaming = self->owner->streaming_.exchange(nowStreaming, std::memory_order_acq_rel);
    if (!nowStreaming) {
      // This callback runs on the PipeWire loop thread, not in the RT process
      // callbacks: only request the resets; the audio callbacks perform them.
      self->ring.requestReset();
      self->owner->dsp_.requestReset();
    } else {
      // The sink's node id is certainly known now; pick up links seen earlier.
      self->refreshWatched();
    }
    if (nowStreaming != wasStreaming) {
      const int sr = self->owner->sampleRate_.load(std::memory_order_acquire);
      PipeWireAudioBridge *bridge = self->owner;
      QMetaObject::invokeMethod(bridge, [bridge, nowStreaming, sr] {
        emit bridge->streamingChanged(nowStreaming, sr);
      }, Qt::QueuedConnection);
    }
  }

  static void onCaptureProcess(void *userdata) {
    auto *self = static_cast<Impl *>(userdata);
    pw_buffer *b = pw_stream_dequeue_buffer(self->captureStream);
    if (!b) return;

    spa_buffer *buf = b->buffer;
    if (buf && buf->n_datas > 0 && buf->datas[0].data && buf->datas[0].chunk) {
      const auto *chunk = buf->datas[0].chunk;
      constexpr uint32_t kStride = 2 * sizeof(float);
      const uint32_t availBytes = chunk->size;
      const std::size_t totalFrames = availBytes / kStride;
      const auto *srcBase = static_cast<const uint8_t *>(buf->datas[0].data) + chunk->offset;
      std::size_t offsetFrames = 0;
      while (offsetFrames < totalFrames) {
        const std::size_t chunkFrames = std::min<std::size_t>(totalFrames - offsetFrames, self->scratch.size() / 2);
        std::memcpy(self->scratch.data(), srcBase + offsetFrames * kStride, chunkFrames * kStride);
        self->owner->dsp_.processStereo(self->scratch.data(), chunkFrames);
        self->ring.write(self->scratch.data(), chunkFrames);
        offsetFrames += chunkFrames;
      }
    }
    pw_stream_queue_buffer(self->captureStream, b);
  }

  static void onPlaybackStateChanged(void *userdata, enum pw_stream_state oldState,
                                     enum pw_stream_state state, const char *error) {
    Q_UNUSED(oldState);
    auto *self = static_cast<Impl *>(userdata);
    if (state == PW_STREAM_STATE_ERROR && error) {
      qWarning().noquote() << "[DaliNira PipeWire] playback stream error:" << error;
    }
    // Start the master output at unity once per start(): a volume restored
    // by a session manager is not DaliNira's. A later change made by the user
    // in a system mixer is left alone.
    if (!self->playbackVolumeSet && self->playbackStream
        && (state == PW_STREAM_STATE_PAUSED || state == PW_STREAM_STATE_STREAMING)) {
      self->playbackVolumeSet = true;
      float unity = 1.0f;
      float notMuted = 0.0f;
      float channels[2] = {1.0f, 1.0f};
      pw_stream_set_control(self->playbackStream, SPA_PROP_volume, 1, &unity, SPA_PROP_mute, 1, &notMuted,
                            SPA_PROP_channelVolumes, 2, channels, 0);
    }
  }

  static void onPlaybackProcess(void *userdata) {
    auto *self = static_cast<Impl *>(userdata);
    pw_buffer *b = pw_stream_dequeue_buffer(self->playbackStream);
    if (!b) return;

    spa_buffer *buf = b->buffer;
    if (buf && buf->n_datas > 0 && buf->datas[0].data && buf->datas[0].chunk) {
      constexpr uint32_t kStride = 2 * sizeof(float);
      const std::size_t maxFrames = buf->datas[0].maxsize / kStride;
      std::size_t reqFrames = b->requested > 0 ? static_cast<std::size_t>(b->requested) : maxFrames;
      reqFrames = std::min(reqFrames, maxFrames);
      auto *dst = static_cast<float *>(buf->datas[0].data);
      // At most two quanta may wait in the ring; the reported ProcessLatency
      // covers the one quantum that is normal when playback runs first.
      const std::size_t maxQueued = std::max<std::size_t>(reqFrames * 2, 512);
      const std::size_t got = self->ring.read(dst, reqFrames, maxQueued);
      if (got < reqFrames) {
        std::memset(dst + got * 2, 0, (reqFrames - got) * kStride);
      }
      buf->datas[0].chunk->offset = 0;
      buf->datas[0].chunk->stride = kStride;
      buf->datas[0].chunk->size = static_cast<uint32_t>(reqFrames * kStride);
    }
    pw_stream_queue_buffer(self->playbackStream, b);
  }
#endif
};

// The keys are the values of PipeWire's PW_KEY_* / SPA_KEY_* macros, spelled
// out so that builds without libpipewire (the bridge then stays off) compile.
QList<QPair<QByteArray, QByteArray>> PipeWireAudioBridge::streamProperties(bool sink, const QByteArray &nodeName,
                                                                         const QByteArray &group) {
  QList<QPair<QByteArray, QByteArray>> properties;
  const auto add = [&properties](const char *key, const QByteArray &value) {
    properties.append({QByteArray(key), value});
  };
  if (sink) {
    add("media.class", "Audio/Sink");
    add("node.description", "DaliNira Audio Effects");
  } else {
    add("media.type", "Audio");
    add("media.category", "Playback");
    add("media.role", "Music");
    add("media.class", "Stream/Output/Audio");
    add("node.description", "DaliNira");
  }
  add("node.name", nodeName);
  add("application.name", "DaliNira");
  add("application.icon-name", "dalinira");
  add("node.group", group);
  add("node.link-group", group);
  add("node.virtual", "true");
  add("node.passive", "true");
  if (sink) {
    add("priority.session", "0");
    add("priority.driver", "0");
  }
  add("audio.channels", "2");
  add("audio.position", "FL,FR");
  // WirePlumber keys saved volumes by application.id, which Gecko's page
  // streams share; these two nodes must always start at unity.
  add("state.restore-props", "false");
  return properties;
}

#ifdef DALINIRA_HAS_PIPEWIRE
namespace {
pw_properties *toPipeWireProperties(const QList<QPair<QByteArray, QByteArray>> &properties) {
  pw_properties *result = pw_properties_new(nullptr, nullptr);
  if (!result) return nullptr;
  for (const auto &property : properties) pw_properties_set(result, property.first.constData(), property.second.constData());
  return result;
}
}  // namespace
#endif

PipeWireAudioBridge::PipeWireAudioBridge(QObject *parent)
    : QObject(parent), impl_(std::make_unique<Impl>()) {}

PipeWireAudioBridge::~PipeWireAudioBridge() {
  shuttingDown_ = true;
  stop();
}

void PipeWireAudioBridge::noteCoreLost() {
  if (!active_.load(std::memory_order_acquire)) return;
  if (lossQueued_.exchange(true, std::memory_order_acq_rel)) return;
  QMetaObject::invokeMethod(this, [this] { handleConnectionLost(); }, Qt::QueuedConnection);
}

void PipeWireAudioBridge::handleConnectionLost() {
  if (shuttingDown_) return;
  stop();
  reconnecting_ = true;
  attempt_ = 0;
  if (!retryTimer_) {
    retryTimer_ = new QTimer(this);
    retryTimer_->setSingleShot(true);
    connect(retryTimer_, &QTimer::timeout, this, &PipeWireAudioBridge::attemptReconnect);
  }
  const int delay = pipewire_recovery::reconnectDelayMs(attempt_);
  qWarning().noquote() << "[DaliNira PipeWire] connection lost; retrying in" << delay << "ms";
  emit connectionLost();
  retryTimer_->start(delay);
}

void PipeWireAudioBridge::attemptReconnect() {
  if (shuttingDown_ || !reconnecting_) return;
  const bool ok = starter_ ? starter_() : start();
  if (!ok) {
    ++attempt_;
    const int delay = pipewire_recovery::reconnectDelayMs(attempt_);
    qInfo().noquote() << "[DaliNira PipeWire] reconnect failed:" << lastError_ << "- retrying in" << delay << "ms";
    retryTimer_->start(delay);
    return;
  }
  attempt_ = 0;
  reconnecting_ = false;
  lossQueued_.store(false, std::memory_order_release);
  qInfo().noquote() << "[DaliNira PipeWire] reconnected:" << sinkName_;
  emit reconnected();
}

void PipeWireAudioBridge::shutdown() {
  shuttingDown_ = true;
  reconnecting_ = false;
  if (retryTimer_) retryTimer_->stop();
  stop();
}

#ifdef DALINIRA_PIPEWIRE_TEST_HOOKS
int PipeWireAudioBridge::pendingRetryDelayMsForTest() const {
  return retryTimer_ && retryTimer_->isActive() ? retryTimer_->interval() : -1;
}

void PipeWireAudioBridge::fireRetryForTest() {
  if (!retryTimer_ || !retryTimer_->isActive()) return;
  retryTimer_->stop();
  attemptReconnect();
}
#endif

void PipeWireAudioBridge::updateParams(const AudioDspParams &params) {
  dsp_.updateParams(params);
}

bool PipeWireAudioBridge::start() {
#ifndef DALINIRA_HAS_PIPEWIRE
  lastError_ = QStringLiteral("PipeWire support not compiled in");
  return false;
#else
  if (active_.load(std::memory_order_acquire)) return true;

  pw_init(nullptr, nullptr);
  impl_->owner = this;
  impl_->syncDone = false;
  impl_->coreError = false;
  impl_->playbackVolumeSet = false;
  impl_->ring.requestReset();
  dsp_.setSampleRate(48000);
  dsp_.resetState();

  impl_->loop = pw_thread_loop_new("dalinira-audio-dsp", nullptr);
  if (!impl_->loop) {
    lastError_ = QStringLiteral("pw_thread_loop_new failed");
    pw_deinit();
    return false;
  }

  impl_->context = pw_context_new(pw_thread_loop_get_loop(impl_->loop), nullptr, 0);
  if (!impl_->context) {
    lastError_ = QStringLiteral("pw_context_new failed");
    stop();
    return false;
  }

  if (pw_thread_loop_start(impl_->loop) < 0) {
    lastError_ = QStringLiteral("pw_thread_loop_start failed");
    stop();
    return false;
  }

  pw_thread_loop_lock(impl_->loop);

  impl_->core = pw_context_connect(impl_->context, nullptr, 0);
  if (!impl_->core) {
    pw_thread_loop_unlock(impl_->loop);
    lastError_ = QStringLiteral("Could not connect to PipeWire daemon");
    stop();
    return false;
  }

  static pw_core_events coreEvents{};
  coreEvents.version = PW_VERSION_CORE_EVENTS;
  coreEvents.done = Impl::onCoreDone;
  coreEvents.error = Impl::onCoreError;
  pw_core_add_listener(impl_->core, &impl_->coreListener, &coreEvents, impl_.get());

  const QString pidStr = QString::number(static_cast<qint64>(::getpid()));
  const QString sinkNodeName = QStringLiteral("dalinira-audio-effects-%1").arg(pidStr);
  const QString outNodeName = QStringLiteral("dalinira-audio-effects-out-%1").arg(pidStr);
  const QString groupName = sinkNodeName;
  const QByteArray sinkUtf8 = sinkNodeName.toUtf8();
  const QByteArray outUtf8 = outNodeName.toUtf8();
  const QByteArray groupUtf8 = groupName.toUtf8();

  // Stream 1: Private non-default virtual Audio/Sink exclusively for DaliNira Gecko.
  pw_properties *captureProps = toPipeWireProperties(streamProperties(true, sinkUtf8, groupUtf8));

  static pw_stream_events captureEvents{};
  captureEvents.version = PW_VERSION_STREAM_EVENTS;
  captureEvents.state_changed = Impl::onCaptureStateChanged;
  captureEvents.param_changed = Impl::onCaptureParamChanged;
  captureEvents.process = Impl::onCaptureProcess;

  impl_->captureStream = pw_stream_new(impl_->core, sinkUtf8.constData(), captureProps);
  if (!impl_->captureStream) {
    pw_thread_loop_unlock(impl_->loop);
    lastError_ = QStringLiteral("pw_stream_new (sink) failed");
    stop();
    return false;
  }
  pw_stream_add_listener(impl_->captureStream, &impl_->captureListener, &captureEvents, impl_.get());

  // Stream 2: Auto-connected playback stream targeting the user's real default output device.
  pw_properties *playbackProps = toPipeWireProperties(streamProperties(false, outUtf8, groupUtf8));

  static pw_stream_events playbackEvents{};
  playbackEvents.version = PW_VERSION_STREAM_EVENTS;
  playbackEvents.state_changed = Impl::onPlaybackStateChanged;
  playbackEvents.param_changed = Impl::onPlaybackParamChanged;
  playbackEvents.process = Impl::onPlaybackProcess;

  impl_->playbackStream = pw_stream_new(impl_->core, outUtf8.constData(), playbackProps);
  if (!impl_->playbackStream) {
    pw_thread_loop_unlock(impl_->loop);
    lastError_ = QStringLiteral("pw_stream_new (playback) failed");
    stop();
    return false;
  }
  pw_stream_add_listener(impl_->playbackStream, &impl_->playbackListener, &playbackEvents, impl_.get());

  // Build stereo float32 48 kHz SPA format pod.
  uint8_t podBuf1[512];
  spa_pod_builder b1 = SPA_POD_BUILDER_INIT(podBuf1, sizeof(podBuf1));
  spa_audio_info_raw rawInfo{};
  rawInfo.format = SPA_AUDIO_FORMAT_F32;
  rawInfo.rate = 48000;
  rawInfo.channels = 2;
  rawInfo.position[0] = SPA_AUDIO_CHANNEL_FL;
  rawInfo.position[1] = SPA_AUDIO_CHANNEL_FR;
  const spa_pod *params1[1] = {spa_format_audio_raw_build(&b1, SPA_PARAM_EnumFormat, &rawInfo)};

  const int rcCap = pw_stream_connect(
      impl_->captureStream, PW_DIRECTION_INPUT, PW_ID_ANY,
      static_cast<pw_stream_flags>(PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS),
      params1, 1);

  uint8_t podBuf2[512];
  spa_pod_builder b2 = SPA_POD_BUILDER_INIT(podBuf2, sizeof(podBuf2));
  const spa_pod *params2[1] = {spa_format_audio_raw_build(&b2, SPA_PARAM_EnumFormat, &rawInfo)};

  const int rcPlay = pw_stream_connect(
      impl_->playbackStream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
      static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS),
      params2, 1);

  if (rcCap < 0 || rcPlay < 0) {
    pw_thread_loop_unlock(impl_->loop);
    lastError_ = QStringLiteral("pw_stream_connect failed (%1, %2)").arg(rcCap).arg(rcPlay);
    stop();
    return false;
  }

  // The sink holds one quantum before the playback stream drains it (the
  // playback node usually runs first in each cycle). Report it, so the latency
  // Gecko sees through the sink includes this bridge as well as the device.
  {
    spa_process_latency_info processLatency{};
    processLatency.quantum = 1.0f;
    uint8_t podBuf3[256];
    spa_pod_builder b3 = SPA_POD_BUILDER_INIT(podBuf3, sizeof(podBuf3));
    const spa_pod *params3[1] = {spa_process_latency_build(&b3, SPA_PARAM_ProcessLatency, &processLatency)};
    if (params3[0]) pw_stream_update_params(impl_->captureStream, params3, 1);
  }

  // Follow the page volume of whatever plays into the sink (see WatchedNode).
  // Without it the DSP assumes full volume, as before.
  impl_->registry = pw_core_get_registry(impl_->core, PW_VERSION_REGISTRY, 0);
  if (impl_->registry) {
    static pw_registry_events registryEvents{};
    registryEvents.version = PW_VERSION_REGISTRY_EVENTS;
    registryEvents.global = Impl::onRegistryGlobal;
    registryEvents.global_remove = Impl::onRegistryGlobalRemove;
    pw_registry_add_listener(impl_->registry, &impl_->registryListener, &registryEvents, impl_.get());
  }

  // Wait briefly for PipeWire roundtrip so the sink name is registered before Gecko spawns.
  impl_->syncSeq = pw_core_sync(impl_->core, PW_ID_CORE, 0);
  if (!impl_->syncDone && !impl_->coreError) {
    pw_thread_loop_timed_wait(impl_->loop, 2);
  }
  const bool coreError = impl_->coreError;
  const bool synced = impl_->syncDone;
  pw_thread_loop_unlock(impl_->loop);

  if (coreError || !synced) {
    // Without a completed roundtrip the sink may not exist yet when Gecko
    // starts: Gecko would play to the default device while Web Audio stays
    // bypassed, losing every effect silently. Fall back to Web Audio instead.
    lastError_ = coreError ? QStringLiteral("PipeWire core reported an error during setup")
                           : QStringLiteral("PipeWire did not confirm the private sink within 2 s");
    stop();
    return false;
  }

  sinkName_ = sinkNodeName;
  active_.store(true, std::memory_order_release);
  qInfo().noquote() << "[DaliNira PipeWire] Active private DSP sink:" << sinkName_;
  return true;
#endif
}

void PipeWireAudioBridge::stop() {
  // Cleared in every build: a stopped bridge is never active, even where
  // PipeWire is not compiled in (the portable archive).
  active_.store(false, std::memory_order_release);
  streaming_.store(false, std::memory_order_release);
#ifdef DALINIRA_HAS_PIPEWIRE
  if (!impl_->loop) return;

  pw_thread_loop_lock(impl_->loop);
  if (impl_->owner) impl_->stopWatching();
  if (impl_->captureStream) {
    spa_hook_remove(&impl_->captureListener);
    pw_stream_destroy(impl_->captureStream);
    impl_->captureStream = nullptr;
  }
  if (impl_->playbackStream) {
    spa_hook_remove(&impl_->playbackListener);
    pw_stream_destroy(impl_->playbackStream);
    impl_->playbackStream = nullptr;
  }
  if (impl_->core) {
    spa_hook_remove(&impl_->coreListener);
    pw_core_disconnect(impl_->core);
    impl_->core = nullptr;
  }
  if (impl_->context) {
    pw_context_destroy(impl_->context);
    impl_->context = nullptr;
  }
  pw_thread_loop_unlock(impl_->loop);

  pw_thread_loop_stop(impl_->loop);
  pw_thread_loop_destroy(impl_->loop);
  impl_->loop = nullptr;
  pw_deinit();
  sinkName_.clear();
#endif
}

}  // namespace dalinira::audio
