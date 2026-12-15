#include "pipewire_microphone_bridge.h"

#include "microphone_denoiser.h"
#include "pipewire_stream_recovery.h"

#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QTimer>

#include <algorithm>
#include <array>
#include <cstring>
#include <unordered_map>
#include <unistd.h>

#ifdef DALINIRA_HAS_PIPEWIRE
#include <pipewire/extensions/metadata.h>
#include <pipewire/pipewire.h>
#include <spa/param/audio/raw-utils.h>
#endif

namespace dalinira::audio {

namespace {
#ifdef DALINIRA_HAS_PIPEWIRE
// Lock-free single-producer (capture callback), single-consumer (source
// callback) mono float ring; fixed memory, no allocation in RT callbacks.
class MonoRing {
 public:
  static constexpr std::size_t kCapacity = 16384;
  static constexpr std::size_t kMask = kCapacity - 1;

  void requestReset() { resetRequested_.store(true, std::memory_order_release); }

  void write(const float *samples, std::size_t count) {
    const std::size_t r = readPos_.load(std::memory_order_acquire);
    const std::size_t w = writePos_.load(std::memory_order_relaxed);
    const std::size_t toWrite = std::min(count, kCapacity - (w - r));
    for (std::size_t i = 0; i < toWrite; ++i) data_[(w + i) & kMask] = samples[i];
    writePos_.store(w + toWrite, std::memory_order_release);
  }

  // Keeps at most maxQueued samples waiting, so a late start never leaves a
  // lasting delay on the voice.
  std::size_t read(float *samples, std::size_t count, std::size_t maxQueued) {
    const std::size_t w = writePos_.load(std::memory_order_acquire);
    std::size_t r = readPos_.load(std::memory_order_relaxed);
    if (resetRequested_.exchange(false, std::memory_order_acq_rel)) r = w;
    else if (w - r > maxQueued) r = w - maxQueued;
    const std::size_t toRead = std::min(count, w - r);
    for (std::size_t i = 0; i < toRead; ++i) samples[i] = data_[(r + i) & kMask];
    readPos_.store(r + toRead, std::memory_order_release);
    return toRead;
  }

 private:
  std::array<float, kCapacity> data_{};
  std::atomic<std::size_t> readPos_{0};
  std::atomic<std::size_t> writePos_{0};
  std::atomic<bool> resetRequested_{false};
};

pw_properties *toPipeWireProperties(const QList<QPair<QByteArray, QByteArray>> &properties) {
  pw_properties *result = pw_properties_new(nullptr, nullptr);
  if (!result) return nullptr;
  for (const auto &property : properties) pw_properties_set(result, property.first.constData(), property.second.constData());
  return result;
}

const spa_pod *monoFormat(spa_pod_builder *builder) {
  spa_audio_info_raw info{};
  info.format = SPA_AUDIO_FORMAT_F32;
  info.rate = 48000;  // RNNoise works at 48 kHz; PipeWire resamples others.
  info.channels = 1;
  info.position[0] = SPA_AUDIO_CHANNEL_MONO;
  return spa_format_audio_raw_build(builder, SPA_PARAM_EnumFormat, &info);
}
#endif
}  // namespace

struct PipeWireMicrophoneBridge::Impl {
#ifdef DALINIRA_HAS_PIPEWIRE
  PipeWireMicrophoneBridge *owner = nullptr;
  pw_thread_loop *loop = nullptr;
  pw_context *context = nullptr;
  pw_core *core = nullptr;
  spa_hook coreListener{};
  pw_stream *sourceStream = nullptr;
  spa_hook sourceListener{};
  pw_stream *captureStream = nullptr;
  spa_hook captureListener{};
  QByteArray captureName;
  QByteArray group;
  int syncSeq = 0;
  bool syncDone = false;
  bool coreError = false;
  MicrophoneConsumers consumers;  // loop thread only

  // The default-microphone watch (loop thread only): Audio/Source nodes and
  // the "default" metadata's default.audio.source. Passive: never opens one.
  struct SourceNode {
    QString name;
    QString description;
  };
  pw_registry *registry = nullptr;
  spa_hook registryListener{};
  pw_metadata *metadata = nullptr;
  spa_hook metadataListener{};
  uint32_t metadataId = SPA_ID_INVALID;
  std::unordered_map<uint32_t, SourceNode> sources;
  QString defaultSourceName;

  MicrophoneDenoiser denoiser;  // capture callback only
  MonoRing ring;
  std::array<float, 8192> scratch{};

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
    if (id != PW_ID_CORE) return;
    self->coreError = true;
    qWarning().noquote() << "[DaliNira Microphone] core error" << res << (message ? message : "");
    pw_thread_loop_signal(self->loop, false);
    if (self->owner && pipewire_recovery::isConnectionLoss(res)) self->owner->noteCoreLost();
  }

  static void onSourceStateChanged(void *userdata, enum pw_stream_state old, enum pw_stream_state state,
                                   const char *error) {
    auto *self = static_cast<Impl *>(userdata);
    qInfo().noquote() << "[DaliNira Microphone] virtual source" << pw_stream_state_as_string(old) << "->"
                      << pw_stream_state_as_string(state);
    if (state == PW_STREAM_STATE_ERROR && error)
      qWarning().noquote() << "[DaliNira Microphone] source stream error:" << error;
    if (state != PW_STREAM_STATE_STREAMING) self->ring.requestReset();
    // Not the "site reads it" signal: our capture shares the node.group and
    // keeps this stream STREAMING. Only learn the node id the links leave.
    if (state == PW_STREAM_STATE_PAUSED || state == PW_STREAM_STATE_STREAMING) {
      const uint32_t nodeId = pw_stream_get_node_id(self->sourceStream);
      if (nodeId != SPA_ID_INVALID && self->consumers.setSource(nodeId)) self->publishConsumers();
    }
  }

  // A site started or stopped reading the virtual microphone.
  void publishConsumers() {
    const bool reading = consumers.any();
    qInfo().noquote() << "[DaliNira Microphone] site reading the virtual microphone:" << reading;
    PipeWireMicrophoneBridge *bridge = owner;
    QMetaObject::invokeMethod(bridge, [bridge, reading] { bridge->handleSourceStreaming(reading); },
                              Qt::QueuedConnection);
  }

  static void onCaptureStateChanged(void *, enum pw_stream_state, enum pw_stream_state state, const char *error) {
    if (state == PW_STREAM_STATE_ERROR && error)
      qWarning().noquote() << "[DaliNira Microphone] capture stream error:" << error;
  }

  // The real microphone's samples: denoise (or pass through) into the ring.
  static void onCaptureProcess(void *userdata) {
    auto *self = static_cast<Impl *>(userdata);
    pw_buffer *b = pw_stream_dequeue_buffer(self->captureStream);
    if (!b) return;
    spa_buffer *buf = b->buffer;
    if (buf && buf->n_datas > 0 && buf->datas[0].data && buf->datas[0].chunk) {
      self->denoiser.setEnabled(self->owner->processingEnabled_.load(std::memory_order_acquire));
      const auto *chunk = buf->datas[0].chunk;
      const std::size_t total = chunk->size / sizeof(float);
      const auto *src = reinterpret_cast<const float *>(static_cast<const uint8_t *>(buf->datas[0].data) + chunk->offset);
      float outPeak = meter::kFloorDb;
      for (std::size_t at = 0; at < total;) {
        const std::size_t n = std::min(total - at, self->scratch.size());
        self->denoiser.process(src + at, 1, self->scratch.data(), static_cast<int>(n));
        outPeak = std::max(outPeak, meter::peakDb(self->scratch.data(), static_cast<int>(n)));
        self->ring.write(self->scratch.data(), n);
        at += n;
      }
      self->owner->inputPeakDb_.store(meter::peakDb(src, static_cast<int>(total)), std::memory_order_relaxed);
      self->owner->outputPeakDb_.store(outPeak, std::memory_order_relaxed);
    }
    pw_stream_queue_buffer(self->captureStream, b);
  }

  // Hands the default input's name and description to the Qt thread (empty
  // when the default is unknown or not a listed source).
  void publishDefault() {
    QString name;
    QString description;
    for (const auto &entry : sources) {
      if (entry.second.name == defaultSourceName) {
        name = entry.second.name;
        description = entry.second.description;
        break;
      }
    }
    PipeWireMicrophoneBridge *bridge = owner;
    QMetaObject::invokeMethod(
        bridge,
        [bridge, name, description] {
          bridge->updateDefaultMicrophone(name, name.isEmpty() ? QString() : QStringLiteral("Audio/Source"), description,
                                          meter::busFromNodeName(name), QString());
        },
        Qt::QueuedConnection);
  }

  static int onMetadataProperty(void *userdata, uint32_t subject, const char *key, const char *type,
                                const char *value) {
    Q_UNUSED(type);
    auto *self = static_cast<Impl *>(userdata);
    if (subject != PW_ID_CORE) return 0;
    if (key && std::strcmp(key, "default.audio.source") != 0) return 0;
    QString name;
    if (key && value) {
      // The value is JSON: {"name":"alsa_input...."}
      name = QJsonDocument::fromJson(QByteArray(value)).object().value(QStringLiteral("name")).toString();
    }
    if (name == self->defaultSourceName) return 0;
    self->defaultSourceName = name;
    self->publishDefault();
    return 0;
  }

  static void onRegistryGlobal(void *userdata, uint32_t id, uint32_t permissions, const char *type, uint32_t version,
                               const spa_dict *props) {
    Q_UNUSED(permissions);
    Q_UNUSED(version);
    auto *self = static_cast<Impl *>(userdata);
    if (!type || !props) return;
    if (std::strcmp(type, PW_TYPE_INTERFACE_Link) == 0) {
      const char *outputNode = spa_dict_lookup(props, PW_KEY_LINK_OUTPUT_NODE);
      if (!outputNode) return;
      bool ok = false;
      const uint32_t outputId = QByteArray(outputNode).toUInt(&ok);
      if (ok && self->consumers.addLink(id, outputId)) self->publishConsumers();
      return;
    }
    if (std::strcmp(type, PW_TYPE_INTERFACE_Node) == 0) {
      const char *mediaClass = spa_dict_lookup(props, PW_KEY_MEDIA_CLASS);
      const char *name = spa_dict_lookup(props, PW_KEY_NODE_NAME);
      if (!mediaClass || !name || std::strcmp(mediaClass, "Audio/Source") != 0) return;
      const char *nick = spa_dict_lookup(props, PW_KEY_NODE_NICK);
      const char *description = spa_dict_lookup(props, PW_KEY_NODE_DESCRIPTION);
      // The nick ("USB PnP Audio Device") is the device; the description
      // adds the profile ("... Tek Kanallı").
      self->sources[id] = {QString::fromUtf8(name),
                           QString::fromUtf8(nick && *nick ? nick : (description ? description : name))};
      if (self->sources[id].name == self->defaultSourceName) self->publishDefault();
      return;
    }
    if (std::strcmp(type, PW_TYPE_INTERFACE_Metadata) == 0 && !self->metadata) {
      const char *metadataName = spa_dict_lookup(props, PW_KEY_METADATA_NAME);
      if (!metadataName || std::strcmp(metadataName, "default") != 0) return;
      self->metadata = static_cast<pw_metadata *>(
          pw_registry_bind(self->registry, id, PW_TYPE_INTERFACE_Metadata, PW_VERSION_METADATA, 0));
      if (!self->metadata) return;
      self->metadataId = id;
      static pw_metadata_events metadataEvents{};
      metadataEvents.version = PW_VERSION_METADATA_EVENTS;
      metadataEvents.property = Impl::onMetadataProperty;
      pw_metadata_add_listener(self->metadata, &self->metadataListener, &metadataEvents, self);
    }
  }

  static void onRegistryGlobalRemove(void *userdata, uint32_t id) {
    auto *self = static_cast<Impl *>(userdata);
    if (self->consumers.removeLink(id)) {
      self->publishConsumers();
      return;
    }
    const auto found = self->sources.find(id);
    if (found != self->sources.end()) {
      const bool wasDefault = found->second.name == self->defaultSourceName;
      self->sources.erase(found);
      if (wasDefault) self->publishDefault();
      return;
    }
    if (id == self->metadataId) {
      self->dropMetadata();
      self->defaultSourceName.clear();
      self->publishDefault();
    }
  }

  void dropMetadata() {
    if (!metadata) return;
    spa_hook_remove(&metadataListener);
    pw_proxy_destroy(reinterpret_cast<pw_proxy *>(metadata));
    metadata = nullptr;
    metadataId = SPA_ID_INVALID;
  }

  // Loop locked. Removes the watch before the core goes away.
  void dropRegistry() {
    dropMetadata();
    if (registry) {
      spa_hook_remove(&registryListener);
      pw_proxy_destroy(reinterpret_cast<pw_proxy *>(registry));
      registry = nullptr;
    }
    sources.clear();
    consumers.clear();
    defaultSourceName.clear();
  }

  // The site reads the virtual microphone: hand over what is ready, silence
  // for the rest (the capture stream has not started yet, or a gap).
  static void onSourceProcess(void *userdata) {
    auto *self = static_cast<Impl *>(userdata);
    pw_buffer *b = pw_stream_dequeue_buffer(self->sourceStream);
    if (!b) return;
    spa_buffer *buf = b->buffer;
    if (buf && buf->n_datas > 0 && buf->datas[0].data && buf->datas[0].chunk) {
      const std::size_t maxFrames = buf->datas[0].maxsize / sizeof(float);
      std::size_t frames = b->requested > 0 ? static_cast<std::size_t>(b->requested) : maxFrames;
      frames = std::min(frames, maxFrames);
      auto *dst = static_cast<float *>(buf->datas[0].data);
      const std::size_t maxQueued = std::max<std::size_t>(frames * 2, 2 * MicrophoneDenoiser::kFrame);
      const std::size_t got = self->ring.read(dst, frames, maxQueued);
      if (got < frames) std::memset(dst + got, 0, (frames - got) * sizeof(float));
      buf->datas[0].chunk->offset = 0;
      buf->datas[0].chunk->stride = sizeof(float);
      buf->datas[0].chunk->size = static_cast<uint32_t>(frames * sizeof(float));
    }
    pw_stream_queue_buffer(self->sourceStream, b);
  }
#endif
};

PipeWireMicrophoneBridge::PipeWireMicrophoneBridge(QObject *parent)
    : QObject(parent), impl_(std::make_unique<Impl>()) {}

PipeWireMicrophoneBridge::~PipeWireMicrophoneBridge() {
  shuttingDown_ = true;
  trial_ = false;  // no signals from a dying object
  stop();
}

QList<QPair<QByteArray, QByteArray>> PipeWireMicrophoneBridge::nodeProperties(bool source, const QByteArray &nodeName,
                                                                              const QByteArray &group) {
  QList<QPair<QByteArray, QByteArray>> properties;
  const auto add = [&properties](const char *key, const QByteArray &value) {
    properties.append({QByteArray(key), value});
  };
  if (source) {
    add("media.class", "Audio/Source");
    add("node.description", sourceDescription().toUtf8());
  } else {
    add("media.type", "Audio");
    add("media.category", "Capture");
    add("media.role", "Communication");
    add("media.class", "Stream/Input/Audio");
    add("node.description", "DaliNira");
  }
  add("node.name", nodeName);
  add("application.name", "DaliNira");
  add("application.icon-name", "dalinira");
  add("node.group", group);
  // The capture stream must never be linked back into DaliNira's own source.
  add("node.link-group", group);
  add("node.virtual", "true");
  if (source) {
    add("priority.session", "0");
    add("priority.driver", "0");
  }
  add("audio.channels", "1");
  add("audio.position", "MONO");
  add("state.restore-props", "false");
  return properties;
}

PipeWireMicrophoneBridge::Levels PipeWireMicrophoneBridge::levels() const {
  Levels levels;
  if (!captureOpen_) return levels;
  levels.live = true;
  levels.inputDb = inputPeakDb_.load(std::memory_order_relaxed);
  levels.outputDb = outputPeakDb_.load(std::memory_order_relaxed);
  return levels;
}

void PipeWireMicrophoneBridge::setTrial(bool on) {
  if (on == trial_) return;
  if (on) {
    if (!active_.load(std::memory_order_acquire)) return;
    trial_ = true;
    if (idleTimer_) idleTimer_->stop();
    if (!captureOpen_) setCaptureOpen(openCapture());
  } else {
    trial_ = false;
    if (!capturing_ && captureOpen_) {
      closeCapture();
      setCaptureOpen(false);
    }
  }
  emit trialChanged(on);
}

void PipeWireMicrophoneBridge::publishPeaks(const float *in, int inCount, const float *out, int outCount) {
  inputPeakDb_.store(meter::peakDb(in, inCount), std::memory_order_relaxed);
  outputPeakDb_.store(meter::peakDb(out, outCount), std::memory_order_relaxed);
}

void PipeWireMicrophoneBridge::updateDefaultMicrophone(const QString &nodeName, const QString &mediaClass,
                                                       const QString &description, const QString &bus,
                                                       const QString &formFactor) {
  MicrophoneDevice device;
  device.known = true;
  if (meter::isCandidateSource(nodeName, mediaClass)) {
    device.present = true;
    device.description = description.isEmpty() ? nodeName : description;
    device.kind = meter::classify(bus, formFactor);
  }
  if (device == defaultMicrophone_) return;
  defaultMicrophone_ = device;
  emit defaultMicrophoneChanged();
}

void PipeWireMicrophoneBridge::setProcessingEnabled(bool enabled) {
  processingEnabled_.store(enabled, std::memory_order_release);
}

bool PipeWireMicrophoneBridge::start() {
  if (starter_) return starter_();
#ifndef DALINIRA_HAS_PIPEWIRE
  lastError_ = QStringLiteral("PipeWire support not compiled in");
  return false;
#else
  if (active_.load(std::memory_order_acquire)) return true;
  pw_init(nullptr, nullptr);
  impl_->owner = this;
  impl_->syncDone = false;
  impl_->coreError = false;
  impl_->ring.requestReset();

  impl_->loop = pw_thread_loop_new("dalinira-microphone", nullptr);
  if (!impl_->loop) {
    lastError_ = QStringLiteral("pw_thread_loop_new failed");
    pw_deinit();
    return false;
  }
  impl_->context = pw_context_new(pw_thread_loop_get_loop(impl_->loop), nullptr, 0);
  if (!impl_->context || pw_thread_loop_start(impl_->loop) < 0) {
    lastError_ = QStringLiteral("PipeWire loop setup failed");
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

  // The device line's default-microphone watch.
  impl_->registry = pw_core_get_registry(impl_->core, PW_VERSION_REGISTRY, 0);
  if (impl_->registry) {
    static pw_registry_events registryEvents{};
    registryEvents.version = PW_VERSION_REGISTRY_EVENTS;
    registryEvents.global = Impl::onRegistryGlobal;
    registryEvents.global_remove = Impl::onRegistryGlobalRemove;
    pw_registry_add_listener(impl_->registry, &impl_->registryListener, &registryEvents, impl_.get());
  }

  const QByteArray pid = QByteArray::number(static_cast<qint64>(::getpid()));
  const QByteArray sourceName = "dalinira-microphone-" + pid;
  impl_->captureName = "dalinira-microphone-in-" + pid;
  impl_->group = sourceName;

  static pw_stream_events sourceEvents{};
  sourceEvents.version = PW_VERSION_STREAM_EVENTS;
  sourceEvents.state_changed = Impl::onSourceStateChanged;
  sourceEvents.process = Impl::onSourceProcess;
  impl_->sourceStream = pw_stream_new(impl_->core, sourceName.constData(),
                                      toPipeWireProperties(nodeProperties(true, sourceName, impl_->group)));
  if (!impl_->sourceStream) {
    pw_thread_loop_unlock(impl_->loop);
    lastError_ = QStringLiteral("pw_stream_new (source) failed");
    stop();
    return false;
  }
  pw_stream_add_listener(impl_->sourceStream, &impl_->sourceListener, &sourceEvents, impl_.get());
  uint8_t podBuffer[512];
  spa_pod_builder builder = SPA_POD_BUILDER_INIT(podBuffer, sizeof(podBuffer));
  const spa_pod *params[1] = {monoFormat(&builder)};
  const int rc = pw_stream_connect(impl_->sourceStream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
                                   static_cast<pw_stream_flags>(PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS),
                                   params, 1);
  if (rc < 0) {
    pw_thread_loop_unlock(impl_->loop);
    lastError_ = QStringLiteral("pw_stream_connect (source) failed (%1)").arg(rc);
    stop();
    return false;
  }

  // Wait for the roundtrip, so the source is listed before any site asks.
  impl_->syncSeq = pw_core_sync(impl_->core, PW_ID_CORE, 0);
  if (!impl_->syncDone && !impl_->coreError) pw_thread_loop_timed_wait(impl_->loop, 2);
  const bool failed = impl_->coreError || !impl_->syncDone;
  pw_thread_loop_unlock(impl_->loop);
  if (failed) {
    lastError_ = QStringLiteral("PipeWire did not confirm the virtual microphone within 2 s");
    stop();
    return false;
  }
  sourceName_ = QString::fromUtf8(sourceName);
  active_.store(true, std::memory_order_release);
  qInfo().noquote() << "[DaliNira Microphone] virtual microphone ready:" << sourceName_;
  return true;
#endif
}

bool PipeWireMicrophoneBridge::openCapture() {
  qInfo().noquote() << "[DaliNira Microphone] real microphone opened (site" << capturing_ << "trial" << trial_ << ")";
  if (captureOpener_) return captureOpener_(true);
#ifdef DALINIRA_HAS_PIPEWIRE
  if (!impl_->loop || !impl_->core) return false;
  pw_thread_loop_lock(impl_->loop);
  if (!impl_->captureStream) {
    static pw_stream_events captureEvents{};
    captureEvents.version = PW_VERSION_STREAM_EVENTS;
    captureEvents.state_changed = Impl::onCaptureStateChanged;
    captureEvents.process = Impl::onCaptureProcess;
    impl_->captureStream = pw_stream_new(impl_->core, impl_->captureName.constData(),
                                         toPipeWireProperties(nodeProperties(false, impl_->captureName, impl_->group)));
    if (impl_->captureStream) {
      pw_stream_add_listener(impl_->captureStream, &impl_->captureListener, &captureEvents, impl_.get());
      uint8_t podBuffer[512];
      spa_pod_builder builder = SPA_POD_BUILDER_INIT(podBuffer, sizeof(podBuffer));
      const spa_pod *params[1] = {monoFormat(&builder)};
      const int rc = pw_stream_connect(
          impl_->captureStream, PW_DIRECTION_INPUT, PW_ID_ANY,
          static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS),
          params, 1);
      if (rc < 0) {
        qWarning().noquote() << "[DaliNira Microphone] capture connect failed:" << rc;
        spa_hook_remove(&impl_->captureListener);
        pw_stream_destroy(impl_->captureStream);
        impl_->captureStream = nullptr;
      }
    }
  }
  const bool open = impl_->captureStream != nullptr;
  pw_thread_loop_unlock(impl_->loop);
  return open;
#else
  return false;
#endif
}

void PipeWireMicrophoneBridge::closeCapture() {
  qInfo().noquote() << "[DaliNira Microphone] real microphone closed (site" << capturing_ << "trial" << trial_ << ")";
  inputPeakDb_.store(meter::kFloorDb, std::memory_order_relaxed);
  outputPeakDb_.store(meter::kFloorDb, std::memory_order_relaxed);
  if (captureOpener_) {
    captureOpener_(false);
    return;
  }
#ifdef DALINIRA_HAS_PIPEWIRE
  if (!impl_->loop) return;
  pw_thread_loop_lock(impl_->loop);
  if (impl_->captureStream) {
    spa_hook_remove(&impl_->captureListener);
    pw_stream_destroy(impl_->captureStream);
    impl_->captureStream = nullptr;
  }
  pw_thread_loop_unlock(impl_->loop);
#endif
}

void PipeWireMicrophoneBridge::handleSourceStreaming(bool streaming) {
  if (!active_.load(std::memory_order_acquire) || streaming == capturing_) return;
  capturing_ = streaming;
  if (!idleTimer_) {
    idleTimer_ = new QTimer(this);
    idleTimer_->setSingleShot(true);
    connect(idleTimer_, &QTimer::timeout, this, &PipeWireMicrophoneBridge::closeIdleCapture);
  }
  if (streaming) {
    idleTimer_->stop();
    if (!captureOpen_) setCaptureOpen(openCapture());
  } else {
    idleTimer_->start(kCaptureIdleMs);
  }
  emit capturingChanged(streaming);
}

void PipeWireMicrophoneBridge::setCaptureOpen(bool open) {
  if (open == captureOpen_) return;
  captureOpen_ = open;
  if (!shuttingDown_) emit captureOpenChanged(open);
}

void PipeWireMicrophoneBridge::closeIdleCapture() {
  if (capturing_ || trial_ || !captureOpen_) return;
  closeCapture();
  setCaptureOpen(false);
}

void PipeWireMicrophoneBridge::stop() {
  active_.store(false, std::memory_order_release);
  const bool hadTrial = trial_;
  trial_ = false;
  if (idleTimer_) idleTimer_->stop();
  if (captureOpen_) {
    closeCapture();
    setCaptureOpen(false);
  }
#ifdef DALINIRA_HAS_PIPEWIRE
  if (impl_->loop) {
    pw_thread_loop_lock(impl_->loop);
    impl_->dropRegistry();
    if (impl_->captureStream) {
      spa_hook_remove(&impl_->captureListener);
      pw_stream_destroy(impl_->captureStream);
      impl_->captureStream = nullptr;
    }
    if (impl_->sourceStream) {
      spa_hook_remove(&impl_->sourceListener);
      pw_stream_destroy(impl_->sourceStream);
      impl_->sourceStream = nullptr;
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
  }
#endif
  sourceName_.clear();
  if (capturing_) {
    capturing_ = false;
    if (!shuttingDown_) emit capturingChanged(false);
  }
  if (hadTrial) emit trialChanged(false);
}

void PipeWireMicrophoneBridge::shutdown() {
  shuttingDown_ = true;
  reconnecting_ = false;
  if (retryTimer_) retryTimer_->stop();
  stop();
}

void PipeWireMicrophoneBridge::noteCoreLost() {
  if (!active_.load(std::memory_order_acquire)) return;
  if (lossQueued_.exchange(true, std::memory_order_acq_rel)) return;
  QMetaObject::invokeMethod(this, [this] { handleConnectionLost(); }, Qt::QueuedConnection);
}

void PipeWireMicrophoneBridge::handleConnectionLost() {
  if (shuttingDown_) return;
  stop();
  reconnecting_ = true;
  attempt_ = 0;
  if (!retryTimer_) {
    retryTimer_ = new QTimer(this);
    retryTimer_->setSingleShot(true);
    connect(retryTimer_, &QTimer::timeout, this, &PipeWireMicrophoneBridge::attemptReconnect);
  }
  const int delay = pipewire_recovery::reconnectDelayMs(attempt_);
  qWarning().noquote() << "[DaliNira Microphone] connection lost; retrying in" << delay << "ms";
  emit connectionLost();
  retryTimer_->start(delay);
}

void PipeWireMicrophoneBridge::attemptReconnect() {
  if (shuttingDown_ || !reconnecting_) return;
  if (!start()) {
    ++attempt_;
    const int delay = pipewire_recovery::reconnectDelayMs(attempt_);
    qInfo().noquote() << "[DaliNira Microphone] reconnect failed:" << lastError_ << "- retrying in" << delay << "ms";
    retryTimer_->start(delay);
    return;
  }
  attempt_ = 0;
  reconnecting_ = false;
  lossQueued_.store(false, std::memory_order_release);
  qInfo().noquote() << "[DaliNira Microphone] reconnected:" << sourceName_;
  emit reconnected();
}

#ifdef DALINIRA_PIPEWIRE_TEST_HOOKS
bool PipeWireMicrophoneBridge::idleTimerPendingForTest() const { return idleTimer_ && idleTimer_->isActive(); }

void PipeWireMicrophoneBridge::fireIdleTimerForTest() {
  if (!idleTimer_ || !idleTimer_->isActive()) return;
  idleTimer_->stop();
  closeIdleCapture();
}

int PipeWireMicrophoneBridge::pendingRetryDelayMsForTest() const {
  return retryTimer_ && retryTimer_->isActive() ? retryTimer_->interval() : -1;
}

void PipeWireMicrophoneBridge::fireRetryForTest() {
  if (!retryTimer_ || !retryTimer_->isActive()) return;
  retryTimer_->stop();
  attemptReconnect();
}
#endif

}  // namespace dalinira::audio
