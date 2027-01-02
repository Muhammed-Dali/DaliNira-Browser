#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>

namespace dalinira {

// The one switch behind Settings > Performance > "Power and battery". It says
// whether DaliNira saves power now; the parts that can save ask it or follow
// activeChanged(). UPower tells whether the computer runs on battery, by
// signal: nothing is polled, and nothing is asked unless the choice needs it.
class PowerSaver : public QObject {
  Q_OBJECT

 public:
  enum class Mode { Off, OnBattery, Always };

  explicit PowerSaver(QObject *parent = nullptr);
  ~PowerSaver() override;
  // The running browser's; null in tests and tools without one.
  static PowerSaver *instance();

  // Stored as performance/powerSaver: "off" (the default), "battery", "always".
  static Mode storedMode();
  Mode mode() const { return mode_; }
  void setMode(Mode mode);

  bool isOnBattery() const { return onBattery_; }
  bool isActive() const { return active_; }

  // UPower's answer; tests call it too.
  void setOnBattery(bool onBattery);

 signals:
  void modeChanged();
  void activeChanged(bool active);

 private slots:
  void onPowerPropertiesChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);

 private:
  void watchBattery();
  void readBattery();
  void update();

  Mode mode_ = Mode::Off;
  bool onBattery_ = false;
  bool active_ = false;
  bool watching_ = false;
};

}  // namespace dalinira
