#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QPair>
#include <QString>

#include "microphone_meter.h"

#include <atomic>
#include <functional>
#include <memory>

class QTimer;

namespace dalinira::audio {

// Meeting microphone A2 (docs/plans/2026-12-14-meeting-microphone-a2-design.md).
//
// A private, non-default PipeWire virtual microphone for DaliNira's sites:
// the source node `dalinira-microphone-<pid>` ("DaliNira Mikrofon",
// priority 0, never the default). While a site reads it, a capture stream
// from the user's default microphone feeds it through RNNoise. The capture
// stream exists only while the source streams, and it is closed 3 s after
// the source stops, so the real microphone (and the desktop's "microphone in
// use" indicator) stays off while no site records.
class PipeWireMicrophoneBridge final : public QObject {
  Q_OBJECT

 public:
  static constexpr int kCaptureIdleMs = 3000;

  explicit PipeWireMicrophoneBridge(QObject *parent = nullptr);
  ~PipeWireMicrophoneBridge() override;

  bool start();
  void stop();
  // For application quit: cancels any pending reconnect, then stop().
  void shutdown();

  bool isActive() const { return active_.load(std::memory_order_acquire); }
  bool isReconnecting() const { return reconnecting_; }
  // A site is reading the virtual microphone right now.
  bool isCapturing() const { return capturing_; }
  QString sourceName() const { return sourceName_; }
  QString lastError() const { return lastError_; }
  static QString sourceDescription() { return QStringLiteral("DaliNira Mikrofon"); }

  // false: the microphone passes through unprocessed (bypass).
  void setProcessingEnabled(bool enabled);
  bool processingEnabled() const { return processingEnabled_.load(std::memory_order_acquire); }

  // PipeWire properties of the virtual source (source = true) or of the
  // capture stream from the real microphone.
  static QList<QPair<QByteArray, QByteArray>> nodeProperties(bool source, const QByteArray &nodeName,
                                                             const QByteArray &group);

  // Microphone page meters (docs/plans/2026-12-14-microphone-meter-design.md).
  // Block peaks in dBFS before and after the denoiser; live only while the
  // capture stream from the real microphone is open.
  struct Levels {
    float inputDb = meter::kFloorDb;
    float outputDb = meter::kFloorDb;
    bool live = false;
  };
  Levels levels() const;

  // "Dene": keep the capture open without a site for as long as it is on.
  // Ending it closes the capture unless a site still records.
  void setTrial(bool on);
  bool trialActive() const { return trial_; }

  // The system's default microphone, from the PipeWire registry (passive:
  // watching never opens a device). Never DaliNira's own source.
  struct MicrophoneDevice {
    QString description;
    meter::MicrophoneKind kind = meter::MicrophoneKind::Other;
    bool present = false;
    bool known = false;  // the registry has reported (false: the bridge never ran)
    bool operator==(const MicrophoneDevice &other) const {
      return description == other.description && kind == other.kind && present == other.present
          && known == other.known;
    }
  };
  MicrophoneDevice defaultMicrophone() const { return defaultMicrophone_; }

#ifdef DALINIRA_PIPEWIRE_TEST_HOOKS
  // Tests run without a daemon: these replace start() and the capture stream.
  void setStarterForTest(std::function<bool()> starter) { starter_ = std::move(starter); }
  void setCaptureOpenerForTest(std::function<bool(bool open)> opener) { captureOpener_ = std::move(opener); }
  void setActiveForTest(bool active) { active_.store(active, std::memory_order_release); }
  void simulateSourceStreamingForTest(bool streaming) { handleSourceStreaming(streaming); }
  void simulateCoreLostForTest() { noteCoreLost(); }
  bool captureOpenForTest() const { return captureOpen_; }
  bool idleTimerPendingForTest() const;
  void fireIdleTimerForTest();
  int pendingRetryDelayMsForTest() const;
  void fireRetryForTest();
  void publishLevelsForTest(const float *in, const float *out, int n) { publishPeaks(in, n, out, n); }
  void setDefaultMicrophoneForTest(const QString &nodeName, const QString &mediaClass, const QString &description,
                                   const QString &bus, const QString &formFactor) {
    updateDefaultMicrophone(nodeName, mediaClass, description, bus, formFactor);
  }
#endif

 signals:
  // A site started (true) or stopped (false) reading the virtual microphone.
  void capturingChanged(bool capturing);
  void connectionLost();
  void reconnected();
  void trialChanged(bool on);
  void defaultMicrophoneChanged();
  // DaliNira's real-microphone capture opened or closed (in-app indicator).
  void captureOpenChanged(bool open);

 private:
  // Capture callback and test hook: publish the block peaks.
  void publishPeaks(const float *in, int inCount, const float *out, int outCount);
  // Qt thread: the registry's (or a test's) view of the default input.
  void updateDefaultMicrophone(const QString &nodeName, const QString &mediaClass, const QString &description,
                               const QString &bus, const QString &formFactor);
  void handleSourceStreaming(bool streaming);
  void setCaptureOpen(bool open);
  void closeIdleCapture();
  bool openCapture();
  void closeCapture();
  void noteCoreLost();
  void handleConnectionLost();
  void attemptReconnect();

  struct Impl;
  std::unique_ptr<Impl> impl_;
  QTimer *idleTimer_ = nullptr;
  QTimer *retryTimer_ = nullptr;
  int attempt_ = 0;
  bool reconnecting_ = false;
  bool shuttingDown_ = false;
  bool capturing_ = false;
  bool captureOpen_ = false;
  bool trial_ = false;
  MicrophoneDevice defaultMicrophone_;
  std::atomic<float> inputPeakDb_{meter::kFloorDb};
  std::atomic<float> outputPeakDb_{meter::kFloorDb};
  std::atomic<bool> lossQueued_{false};
  std::atomic<bool> active_{false};
  std::atomic<bool> processingEnabled_{true};
  std::function<bool()> starter_;
  std::function<bool(bool)> captureOpener_;
  QString sourceName_;
  QString lastError_;
};

}  // namespace dalinira::audio
