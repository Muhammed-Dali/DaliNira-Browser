#include "audio/microphone_level_probe.h"

#include "audio/microphone_meter.h"

#include <QMetaObject>
#include <QPointer>

#include <chrono>
#include <cstring>

#ifdef DALINIRA_HAS_PIPEWIRE
#include <pipewire/pipewire.h>
#include <spa/param/audio/raw-utils.h>
#endif

using dalinira::audio::meter::kFloorDb;

// One prompt's probe: its own PipeWire loop, a registry pass that finds the
// Audio/Source whose node.description is the microphone Gecko named, and a
// capture-only mono stream on it. Levels go to the GUI thread at ~20 Hz.
struct PipeWireMicrophoneLevelProbe::Impl {
  PipeWireMicrophoneLevelProbe *owner = nullptr;
  quint64 generation = 0;
  QByteArray description;
#ifdef DALINIRA_HAS_PIPEWIRE
  pw_thread_loop *loop = nullptr;
  pw_context *context = nullptr;
  pw_core *core = nullptr;
  spa_hook coreListener{};
  pw_registry *registry = nullptr;
  spa_hook registryListener{};
  pw_stream *stream = nullptr;
  spa_hook streamListener{};
  int syncSeq = -1;
  QByteArray targetNode;
  std::chrono::steady_clock::time_point lastPost{};
  float pendingPeak = kFloorDb;

  void post(float db) {
    QPointer<PipeWireMicrophoneLevelProbe> self(owner);
    const quint64 wanted = generation;
    QMetaObject::invokeMethod(owner, [self, wanted, db] {
      if (self && self->generation_ == wanted) emit self->levelChanged(db);
    }, Qt::QueuedConnection);
  }

  static void onGlobal(void *data, uint32_t, uint32_t, const char *type, uint32_t, const spa_dict *props) {
    auto *self = static_cast<Impl *>(data);
    if (!props || !type || std::strcmp(type, PW_TYPE_INTERFACE_Node) != 0 || !self->targetNode.isEmpty()) return;
    const char *mediaClass = spa_dict_lookup(props, PW_KEY_MEDIA_CLASS);
    const char *description = spa_dict_lookup(props, PW_KEY_NODE_DESCRIPTION);
    const char *name = spa_dict_lookup(props, PW_KEY_NODE_NAME);
    if (mediaClass && description && name && std::strcmp(mediaClass, "Audio/Source") == 0 &&
        self->description == description)
      self->targetNode = name;
  }

  static void onProcess(void *data) {
    auto *self = static_cast<Impl *>(data);
    pw_buffer *buffer = pw_stream_dequeue_buffer(self->stream);
    if (!buffer) return;
    const spa_buffer *b = buffer->buffer;
    if (b->n_datas > 0 && b->datas[0].data && b->datas[0].chunk) {
      const auto *samples = static_cast<const float *>(b->datas[0].data);
      const uint32_t offset = qMin(b->datas[0].chunk->offset, b->datas[0].maxsize);
      const uint32_t size = qMin(b->datas[0].chunk->size, b->datas[0].maxsize - offset);
      const float db = dalinira::audio::meter::peakDb(samples + offset / sizeof(float),
                                                      static_cast<int>(size / sizeof(float)));
      self->pendingPeak = qMax(self->pendingPeak, db);
      const auto now = std::chrono::steady_clock::now();
      if (now - self->lastPost >= std::chrono::milliseconds(50)) {
        self->lastPost = now;
        self->post(self->pendingPeak);
        self->pendingPeak = kFloorDb;
      }
    }
    pw_stream_queue_buffer(self->stream, buffer);
  }

  void connectStream() {
    // A microphone no node has: no stream, the bar stays empty.
    if (!description.isEmpty() && targetNode.isEmpty()) return;
    pw_properties *props = pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Capture",
                                             PW_KEY_MEDIA_ROLE, "Communication", PW_KEY_NODE_NAME,
                                             "dalinira-permission-meter", PW_KEY_NODE_DESCRIPTION, "DaliNira",
                                             PW_KEY_APP_NAME, "DaliNira", nullptr);
    if (!props) return;
    if (!targetNode.isEmpty()) pw_properties_set(props, PW_KEY_TARGET_OBJECT, targetNode.constData());
    static pw_stream_events events{};
    events.version = PW_VERSION_STREAM_EVENTS;
    events.process = onProcess;
    stream = pw_stream_new(core, "dalinira-permission-meter", props);
    if (!stream) return;
    pw_stream_add_listener(stream, &streamListener, &events, this);
    spa_audio_info_raw info{};
    info.format = SPA_AUDIO_FORMAT_F32;
    info.channels = 1;
    info.position[0] = SPA_AUDIO_CHANNEL_MONO;
    uint8_t podBuffer[512];
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(podBuffer, sizeof(podBuffer));
    const spa_pod *params[1] = {spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info)};
    if (pw_stream_connect(stream, PW_DIRECTION_INPUT, PW_ID_ANY,
                          static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS |
                                                       PW_STREAM_FLAG_RT_PROCESS),
                          params, 1) < 0) {
      spa_hook_remove(&streamListener);
      pw_stream_destroy(stream);
      stream = nullptr;
    }
  }

  static void onDone(void *data, uint32_t id, int seq) {
    auto *self = static_cast<Impl *>(data);
    if (id != PW_ID_CORE || seq != self->syncSeq || self->stream) return;
    self->connectStream();
  }
#endif
};

PipeWireMicrophoneLevelProbe::PipeWireMicrophoneLevelProbe(QObject *parent) : MicrophoneLevelSource(parent) {}

PipeWireMicrophoneLevelProbe::~PipeWireMicrophoneLevelProbe() { stop(); }

void PipeWireMicrophoneLevelProbe::start(const QString &description) {
  stop();
  impl_ = std::make_unique<Impl>();
  impl_->owner = this;
  impl_->generation = ++generation_;
  impl_->description = description.toUtf8();
#ifdef DALINIRA_HAS_PIPEWIRE
  pw_init(nullptr, nullptr);
  impl_->loop = pw_thread_loop_new("dalinira-permission-meter", nullptr);
  if (!impl_->loop) return;
  impl_->context = pw_context_new(pw_thread_loop_get_loop(impl_->loop), nullptr, 0);
  if (!impl_->context || pw_thread_loop_start(impl_->loop) < 0) return;
  pw_thread_loop_lock(impl_->loop);
  impl_->core = pw_context_connect(impl_->context, nullptr, 0);
  if (impl_->core) {
    static pw_core_events coreEvents{};
    coreEvents.version = PW_VERSION_CORE_EVENTS;
    coreEvents.done = Impl::onDone;
    pw_core_add_listener(impl_->core, &impl_->coreListener, &coreEvents, impl_.get());
    impl_->registry = pw_core_get_registry(impl_->core, PW_VERSION_REGISTRY, 0);
    if (impl_->registry) {
      static pw_registry_events registryEvents{};
      registryEvents.version = PW_VERSION_REGISTRY_EVENTS;
      registryEvents.global = Impl::onGlobal;
      pw_registry_add_listener(impl_->registry, &impl_->registryListener, &registryEvents, impl_.get());
    }
    // Every node is announced before this sync's done: the stream is made then.
    impl_->syncSeq = pw_core_sync(impl_->core, PW_ID_CORE, 0);
  }
  pw_thread_loop_unlock(impl_->loop);
#endif
}

void PipeWireMicrophoneLevelProbe::stop() {
  ++generation_;  // levels still queued for the GUI thread are dropped
  if (!impl_) return;
#ifdef DALINIRA_HAS_PIPEWIRE
  if (impl_->loop) pw_thread_loop_stop(impl_->loop);  // no callback runs after this
  if (impl_->stream) {
    spa_hook_remove(&impl_->streamListener);
    pw_stream_destroy(impl_->stream);
  }
  if (impl_->registry) {
    spa_hook_remove(&impl_->registryListener);
    pw_proxy_destroy(reinterpret_cast<pw_proxy *>(impl_->registry));
  }
  if (impl_->core) {
    spa_hook_remove(&impl_->coreListener);
    pw_core_disconnect(impl_->core);
  }
  if (impl_->context) pw_context_destroy(impl_->context);
  if (impl_->loop) {
    pw_thread_loop_destroy(impl_->loop);
    pw_deinit();
  }
#endif
  impl_.reset();
}
