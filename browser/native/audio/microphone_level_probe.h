#pragma once

// Camera C2 (docs/plans/2026-12-14-camera-prompt-design.md): the permission
// prompt's microphone level bar. DaliNira measures the selected microphone
// itself, only while the prompt is open; the site hears nothing.

#include <QObject>
#include <QString>

#include <atomic>
#include <memory>

// A source of microphone levels (the PipeWire probe; fakes in tests).
class MicrophoneLevelSource : public QObject {
  Q_OBJECT
 public:
  using QObject::QObject;
  // `description`: the microphone's name as Gecko shows it (PipeWire's
  // node.description); "" for the default source.
  virtual void start(const QString &description) = 0;
  virtual void stop() = 0;  // synchronous: the stream is gone on return

 signals:
  void levelChanged(float peakDb);  // meter::kFloorDb .. 0, at most ~20 per second
};

class PipeWireMicrophoneLevelProbe final : public MicrophoneLevelSource {
  Q_OBJECT
 public:
  explicit PipeWireMicrophoneLevelProbe(QObject *parent = nullptr);
  ~PipeWireMicrophoneLevelProbe() override;
  void start(const QString &description) override;
  void stop() override;

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
  std::atomic<quint64> generation_{0};
};
