// Camera C2: the prompt's microphone level probe. The meter scale is A2's
// meter::peakDb; the probe must start and stop cleanly even when the
// microphone (or PipeWire itself) is not there. Non-aborting checks.
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>

#include <cmath>
#include <iostream>

#include "audio/microphone_level_probe.h"
#include "audio/microphone_meter.h"

namespace {
int failures = 0;
void check(bool ok, const char *what) {
  if (!ok) {
    ++failures;
    std::cout << "FAIL " << what << std::endl;
  }
}
void pump(int ms) {
  QElapsedTimer timer;
  timer.start();
  while (timer.elapsed() < ms) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    QThread::msleep(5);
  }
}
}  // namespace

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  using dalinira::audio::meter::kFloorDb;
  using dalinira::audio::meter::peakDb;

  // The scale the bar shows.
  const float zeros[4] = {0, 0, 0, 0};
  const float half[4] = {0.1f, -0.5f, 0.25f, 0};
  check(peakDb(zeros, 4) == kFloorDb, "silence is the floor");
  check(std::fabs(peakDb(half, 4) - (-6.02f)) < 0.1f, "0.5 peak is -6 dB");
  check(peakDb(half, 0) == kFloorDb, "no samples is the floor");

  // A microphone no PipeWire node has: nothing above the floor, clean stop.
  {
    PipeWireMicrophoneLevelProbe probe;
    float loudest = kFloorDb;
    QObject::connect(&probe, &MicrophoneLevelSource::levelChanged, [&](float db) { loudest = std::max(loudest, db); });
    probe.start(QStringLiteral("DaliNira no such microphone ☃"));
    pump(300);
    probe.stop();
    check(loudest == kFloorDb, "unknown microphone reports no level");
    probe.stop();  // idempotent
    probe.start(QStringLiteral("still none"));
    probe.start(QStringLiteral("another none"));  // restart while running
  }  // destroyed while started
  pump(50);

  if (failures) return 1;
  std::cout << "PASS microphone level probe: meter scale, unknown microphone, start/stop/restart" << std::endl;
  return 0;
}
