#pragma once

#include "audio_dsp_engine.h"

#include <QObject>
#include <QByteArray>
#include <QList>
#include <QPair>
#include <QString>

#include <atomic>
#include <functional>
#include <memory>

class QTimer;

namespace dalinira::audio {

// DaliNira-only PipeWire audio DSP bridge (Linux).
//
// Creates a private, non-default PipeWire virtual sink (`dalinira-audio-effects-<pid>`,
// priority.session=0, priority.driver=0) coupled in the same node.link-group with an
// auto-connected playback stream routed to the user's real default output device.
//
// Only DaliNira's normal (non-Tor) Gecko process targets this sink via PULSE_SINK /
// PIPEWIRE_NODE. Other OS applications are completely unaffected, Tor sessions remain
// isolated, and when PipeWire is unavailable the bridge degrades gracefully (start()
// returns false and Web Audio fallback remains active).
class PipeWireAudioBridge final : public QObject {
  Q_OBJECT

 public:
  explicit PipeWireAudioBridge(QObject *parent = nullptr);
  ~PipeWireAudioBridge() override;

  bool start();
  void stop();
  // For application quit: cancels any pending reconnect, then stop().
  void shutdown();

  bool isActive() const { return active_.load(std::memory_order_acquire); }
  // True from a lost daemon connection until a rebuild succeeds.
  bool isReconnecting() const { return reconnecting_; }
  bool isStreaming() const { return streaming_.load(std::memory_order_acquire); }
  // A stream (a tab's audio) is linked into the sink right now.
  bool hasLinkedInput() const { return inputLinked_.load(std::memory_order_acquire); }
  int sampleRate() const { return sampleRate_.load(std::memory_order_acquire); }
  QString sinkName() const { return sinkName_; }
  QString lastError() const { return lastError_; }

  // PipeWire node properties of the private sink (sink = true) or of the
  // playback stream to the real device. Both opt out of WirePlumber's
  // per-application volume restore: Gecko's page streams carry the same
  // application.id, so a saved page volume (Spotify at 30%) would otherwise
  // come back on the master output at the next start.
  static QList<QPair<QByteArray, QByteArray>> streamProperties(bool sink, const QByteArray &nodeName,
                                                               const QByteArray &group);

  void updateParams(const AudioDspParams &params);
  float compressorReductionDb() const { return dsp_.compressorReductionDb(); }
  float limiterReductionDb() const { return dsp_.limiterReductionDb(); }
  std::shared_ptr<SpectrumTap> spectrumTap() const { return dsp_.spectrumTap(); }

#ifdef DALINIRA_PIPEWIRE_TEST_HOOKS
  // Reconnect tests run without a daemon: the starter replaces start().
  void setStarterForTest(std::function<bool()> starter) { starter_ = std::move(starter); }
  void setActiveForTest(bool active) { active_.store(active, std::memory_order_release); }
  void simulateCoreLostForTest() { noteCoreLost(); }
  void setLinkedInputForTest(bool linked) { inputLinked_.store(linked, std::memory_order_release); }
  int pendingRetryDelayMsForTest() const;
  void fireRetryForTest();
#endif

 signals:
  void streamingChanged(bool streaming, int sampleRate);
  // The PipeWire daemon connection was lost; the bridge is down and retrying.
  void connectionLost();
  // A rebuild after connectionLost() succeeded under the same sink name.
  void reconnected();

 private:
  // Loop thread (or a test): queue exactly one teardown per loss to the Qt
  // thread. stop() must never run on the PipeWire loop thread.
  void noteCoreLost();
  void handleConnectionLost();
  void attemptReconnect();

  QTimer *retryTimer_ = nullptr;
  int attempt_ = 0;
  bool reconnecting_ = false;
  bool shuttingDown_ = false;
  std::atomic<bool> lossQueued_{false};
  std::function<bool()> starter_;

  struct Impl;
  std::unique_ptr<Impl> impl_;
  AudioDspEngine dsp_;
  QString sinkName_;
  QString lastError_;
  std::atomic<bool> active_{false};
  std::atomic<bool> streaming_{false};
  std::atomic<bool> inputLinked_{false};
  std::atomic<int> sampleRate_{48000};
};

}  // namespace dalinira::audio
