#include "power_saver.h"

#include "power_saving_flag.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QSettings>

namespace dalinira {

namespace {
PowerSaver *theInstance = nullptr;
QString modeKey() { return QStringLiteral("performance/powerSaver"); }
QString service() { return QStringLiteral("org.freedesktop.UPower"); }
QString path() { return QStringLiteral("/org/freedesktop/UPower"); }
QString properties() { return QStringLiteral("org.freedesktop.DBus.Properties"); }
QString onBatteryName() { return QStringLiteral("OnBattery"); }
}  // namespace

PowerSaver::PowerSaver(QObject *parent) : QObject(parent), mode_(storedMode()) {
  if (!theInstance) theInstance = this;
  watchBattery();
  update();
}

PowerSaver::~PowerSaver() {
  if (theInstance != this) return;
  theInstance = nullptr;
  powerSavingNow = false;
}

PowerSaver *PowerSaver::instance() { return theInstance; }

PowerSaver::Mode PowerSaver::storedMode() {
  const QString stored = QSettings().value(modeKey()).toString();
  return stored == QLatin1String("always") ? Mode::Always : stored == QLatin1String("battery") ? Mode::OnBattery : Mode::Off;
}

void PowerSaver::setMode(Mode mode) {
  if (mode_ == mode) return;
  mode_ = mode;
  QSettings().setValue(modeKey(), mode == Mode::Always      ? QStringLiteral("always")
                                  : mode == Mode::OnBattery ? QStringLiteral("battery")
                                                            : QStringLiteral("off"));
  watchBattery();
  emit modeChanged();
  update();
}

void PowerSaver::watchBattery() {
  if (mode_ != Mode::OnBattery || watching_) return;
  QDBusConnection bus = QDBusConnection::systemBus();
  if (!bus.isConnected()) return;  // no system bus: never on battery
  watching_ = bus.connect(service(), path(), properties(), QStringLiteral("PropertiesChanged"), this,
                          SLOT(onPowerPropertiesChanged(QString, QVariantMap, QStringList)));
  readBattery();
}

void PowerSaver::readBattery() {
  QDBusMessage ask = QDBusMessage::createMethodCall(service(), path(), properties(), QStringLiteral("Get"));
  ask << service() << onBatteryName();
  auto *answer = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(ask), this);
  connect(answer, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *finished) {
    const QDBusPendingReply<QDBusVariant> reply = *finished;
    if (!reply.isError()) setOnBattery(reply.value().variant().toBool());
    finished->deleteLater();
  });
}

void PowerSaver::onPowerPropertiesChanged(const QString &interface, const QVariantMap &changed,
                                          const QStringList &invalidated) {
  if (interface != service()) return;
  const auto value = changed.constFind(onBatteryName());
  if (value != changed.cend())
    setOnBattery(value->toBool());
  else if (invalidated.contains(onBatteryName()))
    readBattery();
}

void PowerSaver::setOnBattery(bool onBattery) {
  onBattery_ = onBattery;
  update();
}

void PowerSaver::update() {
  const bool active = mode_ == Mode::Always || (mode_ == Mode::OnBattery && onBattery_);
  if (theInstance == this) powerSavingNow = active;
  if (active_ == active) return;
  active_ = active;
  emit activeChanged(active);
}

}  // namespace dalinira
