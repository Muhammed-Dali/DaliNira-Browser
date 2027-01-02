// Live spectrum bars of the 32-band equalizer page: band levels, the lock-free
// sample tap, when everything stops, the saved appearance, and that the sound
// is the same with and without them. Failures are printed, never asserted, so
// a failing run leaves no core dump.
//
// --measure on|off: processor time and memory with the bars on or off.
#include "audio_dsp_engine.h"
#include "audio_effects_page.h"
#include "audio_spectrum_widget.h"
#include "pipewire_audio_bridge.h"
#include "spectrum_analyzer.h"
#include "spectrum_tap.h"
#include "web_audio_effects_controller.h"

#include <QAction>
#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QImage>
#include <QListWidget>
#include <QMenu>
#include <QPixmap>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSlider>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QToolButton>

#include <malloc.h>
#include <sys/resource.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using dalinira::audio::AudioDspEngine;
using dalinira::audio::AudioDspParams;
using dalinira::audio::PipeWireAudioBridge;
using dalinira::audio::SpectrumAnalyzer;
using dalinira::audio::SpectrumTap;
using State = AudioSpectrumWidget::State;

namespace {
int failures = 0;

bool check(bool ok, const std::string &what) {
  if (!ok) ++failures;
  std::cout << (ok ? "ok    " : "FAIL  ") << what << std::endl;
  return ok;
}

std::vector<float> sine(double hz, int rate, std::size_t frames, double amplitude = 0.5, std::size_t from = 0) {
  std::vector<float> out(frames * 2);
  for (std::size_t i = 0; i < frames; ++i)
    out[2 * i] = out[2 * i + 1] =
        static_cast<float>(amplitude * std::sin(2.0 * 3.14159265358979 * hz * double(from + i) / rate));
  return out;
}

std::vector<float> bandFrequencies() {
  const QVector<int> &all = WebAudioEffectsController::equalizerFrequencies();
  return {all.cbegin(), all.cend()};
}

int loudestBand(const std::vector<float> &levels) {
  return static_cast<int>(std::max_element(levels.begin(), levels.end()) - levels.begin());
}

bool waitFor(const std::function<bool()> &done, int ms = 2000) {
  QElapsedTimer clock;
  clock.start();
  while (!done()) {
    if (clock.elapsed() > ms) return false;
    QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    QThread::msleep(1);
  }
  return true;
}

void settle(int ms) {
  QElapsedTimer clock;
  clock.start();
  waitFor([&] { return clock.elapsed() >= ms; }, ms + 1000);
}

void testBands() {
  SpectrumAnalyzer analyzer(bandFrequencies());
  for (const int rate : {44100, 48000}) {
    for (const int hz : {100, 1000, 10000}) {
      const auto tone = sine(hz, rate, SpectrumAnalyzer::kFrames);
      const auto &levels = analyzer.analyze(tone.data(), rate);
      const int band = loudestBand(levels);
      const int found = WebAudioEffectsController::equalizerFrequencies().value(band);
      check(found == hz, std::to_string(hz) + " Hz at " + std::to_string(rate) + " is loudest in band " +
                             std::to_string(found));
      check(std::abs(levels[std::size_t(band)] - -6.0f) < 1.0f,
            "a half-scale tone reads about -6 dB (" + std::to_string(levels[std::size_t(band)]) + ")");
    }
  }
  // Attack: a beat shows while it is young, not when it is over.
  const auto young = [&](int hz, std::size_t age) {
    std::vector<float> samples(SpectrumAnalyzer::kFrames * 2, 0.0f);
    const auto tone = sine(hz, 48000, age);
    std::copy(tone.begin(), tone.end(), samples.end() - std::ptrdiff_t(tone.size()));
    const auto &levels = analyzer.analyze(samples.data(), 48000);
    return levels[std::size_t(loudestBand(levels))];
  };
  check(young(1000, 1200) > -14.0f, "a 1 kHz sound shows after 25 ms (" + std::to_string(young(1000, 1200)) + ")");
  check(young(63, 2400) > -14.0f, "a bass beat shows after 50 ms (" + std::to_string(young(63, 2400)) + ")");
  // Opposite channels must not cancel each other out.
  auto opposite = sine(1000, 48000, SpectrumAnalyzer::kFrames);
  for (std::size_t i = 1; i < opposite.size(); i += 2) opposite[i] = -opposite[i];
  const auto &wide = analyzer.analyze(opposite.data(), 48000);
  const float loudest = wide[std::size_t(loudestBand(wide))];
  check(loudest > -8.0f && loudest < -4.0f, "out-of-phase stereo is not lost");
  const std::vector<float> silence(SpectrumAnalyzer::kFrames * 2, 0.0f);
  bool silent = true;
  for (const float level : analyzer.analyze(silence.data(), 48000)) silent &= level <= SpectrumAnalyzer::kSilenceDb;
  check(silent, "silence is silent in every band");
}

AudioDspParams richParams() {
  AudioDspParams p;
  p.enabled = true;
  p.preampDb = -2.0f;
  for (std::size_t i = 0; i < p.eqBandsDb.size(); ++i) p.eqBandsDb[i] = float(int(i % 7) - 3);
  p.bassDb = 3.0f;
  p.bassEnhancerEnabled = p.exciterEnabled = p.reverbEnabled = p.compressorEnabled = true;
  p.levellingEnabled = p.limiterEnabled = p.crossfeedEnabled = p.dialogueEnabled = true;
  return p;
}

void testTapAndSound() {
  auto plain = std::make_unique<AudioDspEngine>();
  auto watched = std::make_unique<AudioDspEngine>();
  plain->updateParams(richParams());
  watched->updateParams(richParams());
  const auto tap = watched->spectrumTap();
  tap->addReader();
  bool same = true;
  std::vector<float> last;
  for (std::size_t block = 0; block < 300; ++block) {
    auto a = sine(440, 48000, 512, 0.7, block * 512);
    auto b = a;
    plain->processStereo(a.data(), 512);
    watched->processStereo(b.data(), 512);
    same &= std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0;
    last = b;
  }
  check(same, "the sound is bit for bit the same with and without the bars");
  check(plain->spectrumTap()->position() == 0, "without a reader no sample is copied");
  check(tap->position() == 300 * 512, "with a reader every processed frame is copied");
  std::vector<float> copy(1024);
  check(tap->read(tap->position(), copy.data(), 512) && copy == last, "the tap holds the sound after the effects");
  tap->removeReader();
  auto more = sine(440, 48000, 512);
  watched->processStereo(more.data(), 512);
  check(tap->position() == 300 * 512, "the copying stops with the last reader");

  // Overwritten samples are refused, never returned as if they were intact.
  auto ring = std::make_unique<SpectrumTap>();
  const auto chunk = sine(100, 48000, 4096);
  for (int i = 0; i < 6; ++i) ring->write(chunk.data(), 4096, 44100);
  std::vector<float> old(8192);
  check(ring->position() == 6 * 4096 && !ring->read(4096, old.data(), 4096), "overwritten samples are refused");
  check(ring->read(ring->position(), old.data(), 4096) && old == chunk, "the newest samples are intact");
  check(ring->sampleRate() == 44100, "the sample rate travels with the samples");

  // One writer and a reader at the same time: every accepted copy is a run of
  // consecutive values.
  auto busy = std::make_unique<SpectrumTap>();
  std::atomic<bool> stop{false};
  std::thread writer([&] {
    float next = 0.0f;
    std::vector<float> block(512 * 2);
    while (!stop.load()) {
      for (std::size_t i = 0; i < 512; ++i) {
        block[2 * i] = block[2 * i + 1] = next;
        next = next >= 1000000.0f ? 0.0f : next + 1.0f;
      }
      busy->write(block.data(), 512, 48000);
      if (int(next) % 8192 < 512) std::this_thread::yield();
    }
  });
  int accepted = 0;
  bool intact = true;
  std::vector<float> seen(4096 * 2);
  QElapsedTimer clock;
  clock.start();
  while (clock.elapsed() < 300) {
    const auto end = busy->position();
    if (end < 4096 || !busy->read(end, seen.data(), 4096)) continue;
    ++accepted;
    for (std::size_t i = 1; i < 4096; ++i) {
      const float expected = seen[2 * i - 2] >= 1000000.0f ? 0.0f : seen[2 * i - 2] + 1.0f;
      intact &= seen[2 * i] == expected && seen[2 * i + 1] == expected;
    }
  }
  stop = true;
  writer.join();
  check(accepted > 0 && intact,
        "copies taken while the audio thread writes are never torn (" + std::to_string(accepted) + ")");
}

struct Fixture {
  PipeWireAudioBridge bridge;
  WebAudioEffectsController controller;
  Fixture() {
    bridge.setActiveForTest(true);
    controller.setEnabled(true);
    controller.setSpectrumShown(true);
    controller.attachNativePipeWireBridge(&bridge);
  }
  std::shared_ptr<SpectrumTap> tap() { return bridge.spectrumTap(); }
  // What the audio thread does: nothing is copied without a reader.
  void play(double hz = 1000, double amplitude = 0.5) {
    if (tap()->readerCount() <= 0) return;
    const auto tone = sine(hz, 48000, 1600, amplitude, std::size_t(tap()->position()));
    tap()->write(tone.data(), 1600, 48000);
  }
  bool playUntil(const std::function<bool()> &done, int ms = 2000, double amplitude = 0.5) {
    QElapsedTimer sinceBlock;
    sinceBlock.start();
    return waitFor([&] {
      if (sinceBlock.elapsed() >= 33) {
        play(1000, amplitude);
        sinceBlock.restart();
      }
      return done();
    }, ms);
  }
};

struct Page {
  AudioEffectsPage page;
  explicit Page(Fixture &fixture, int width = 1700) : page(&fixture.controller) {
    page.resize(width, 900);
    page.show();
    goTo("eq32");
    settle(150);
  }
  void goTo(const char *module) {
    page.findChild<QListWidget *>(QStringLiteral("audio-effects-navigation"))->setCurrentRow(page.moduleRow(module));
    QCoreApplication::processEvents();
  }
  AudioSpectrumWidget *bars() { return page.findChild<AudioSpectrumWidget *>(); }
};

bool stopped(AudioSpectrumWidget *bars) {
  return !bars->isListening() && !bars->hasBuffersForTest() && bars->timerIntervalForTest() == 0;
}

void testLifecycle() {
  Fixture f;
  Page p(f);
  AudioSpectrumWidget *bars = p.bars();
  if (!check(bars != nullptr, "the equalizer page has the bars")) return;
  const auto live = [&] { return bars->isDrawing(); };
  check(bars->isListening() && f.tap()->readerCount() == 1, "the open equalizer page listens");
  check(bars->state() == State::NoSound && !bars->message().isEmpty(), "without sound there is an explanation");
  if (!check(f.playUntil(live), "sound starts the bars")) return;
  check(bars->timerIntervalForTest() >= 34, "at most 30 pictures per second");
  check(bars->height() >= 150, "the bars have a tall area (" + std::to_string(bars->height()) + " px)");
  check(f.playUntil([&] { return bars->sliderLevel(17) > 0.6f; }), "the 1 kHz bar rises");
  check(bars->message().isEmpty(), "no explanation while the bars move");
  const auto centres = bars->barCentres();
  check(centres.size() >= 150, "many bars (" + std::to_string(centres.size()) + ")");
  check(bars->barWidth() >= 2.0 && bars->barWidth() <= 6.0 && centres.size() > 1 &&
            centres[1] - centres[0] - bars->barWidth() <= 4.0,
        "thin bars, close together (" + std::to_string(bars->barWidth()) + " px)");
  // A beat's end: down again before the next one.
  f.playUntil([&] { return bars->sliderLevel(17) > 0.8f; });
  QElapsedTimer sinceBeat;
  sinceBeat.start();
  f.playUntil([&] { return sinceBeat.elapsed() >= 260; }, 1000, 0.0);
  check(bars->sliderLevel(17) < 0.25f, "bars fall quickly after a beat (" + std::to_string(bars->sliderLevel(17)) + ")");
  // Quiet music still uses the height.
  check(f.playUntil([&] { return bars->sliderLevel(17) > 0.6f; }, 4000, 0.03), "quiet music moves the bars too");

  const auto stopsAndReturns = [&](const std::string &what, const std::function<void()> &leave,
                                   const std::function<void()> &comeBack) {
    leave();
    waitFor([&] { return stopped(bars); }, 500);
    const auto position = f.tap()->position();
    f.play();
    check(stopped(bars) && f.tap()->readerCount() == 0 && f.tap()->position() == position, what + ": everything stops");
    comeBack();
    check(f.playUntil(live), what + ": coming back starts it again");
  };
  stopsAndReturns("another section", [&] { p.goTo("reverb"); }, [&] { p.goTo("eq32"); });
  stopsAndReturns("another tab or a closed page", [&] { p.page.hide(); }, [&] { p.page.show(); });
  stopsAndReturns("minimised window", [&] { p.page.setWindowState(Qt::WindowMinimized); },
                  [&] { p.page.setWindowState(Qt::WindowNoState); });
  stopsAndReturns("bars switched off", [&] { f.controller.setSpectrumShown(false); },
                  [&] { f.controller.setSpectrumShown(true); });
  stopsAndReturns("effects switched off", [&] { f.controller.setEnabled(false); },
                  [&] { f.controller.setEnabled(true); });
  QScrollArea *own = nullptr;
  for (QScrollArea *area : p.page.findChildren<QScrollArea *>(QStringLiteral("audio-effects-content-scroll")))
    if (area->isAncestorOf(bars)) own = area;
  p.page.resize(1700, 300);
  settle(100);
  stopsAndReturns("scrolled out of view",
                  [&] { own->verticalScrollBar()->setValue(own->verticalScrollBar()->maximum()); },
                  [&] { own->verticalScrollBar()->setValue(0); });
  p.page.resize(1700, 900);

  // Texts for the states without bars.
  f.controller.setSpectrumShown(false);
  check(bars->state() == State::SwitchedOff && !bars->message().isEmpty(), "switched off is explained");
  f.controller.setSpectrumShown(true);
  f.controller.setEnabled(false);
  waitFor([&] { return bars->state() == State::EffectsOff; }, 500);
  check(bars->state() == State::EffectsOff && !bars->message().isEmpty(), "effects off is explained");
  f.controller.setEnabled(true);

  // A lost sound server and its return.
  f.playUntil(live);
  f.bridge.setStarterForTest([&f] {
    f.bridge.setActiveForTest(true);
    return true;
  });
  f.bridge.simulateCoreLostForTest();
  QCoreApplication::processEvents();
  check(stopped(bars) && bars->state() == State::NoNativeBridge && !bars->message().isEmpty(),
        "a lost native bridge stops the bars and is explained");
  f.bridge.fireRetryForTest();
  QCoreApplication::processEvents();
  check(f.playUntil(live), "the bars return with the bridge");

  // Silence: digital zeros first, then no blocks at all.
  check(f.playUntil([&] {
          bool zero = true;
          for (const float level : bars->levels()) zero &= level == 0.0f;
          return zero;
        }, 2500, 0.0), "in silence every bar sinks to zero");
  check(waitFor([&] { return bars->state() == State::NoSound; }, 6000), "after a few silent seconds drawing stops");
  check(bars->timerIntervalForTest() >= 200, "only a slow look for new sound remains");
  check(f.playUntil(live), "new sound starts the bars again");
}

void testTwoWindows() {
  Fixture f;
  Page first(f);
  Page second(f);
  if (!first.bars() || !second.bars()) return void(check(false, "two pages have bars"));
  check(f.playUntil([&] { return first.bars()->isDrawing() && second.bars()->isDrawing(); }), "two windows show bars");
  check(f.tap()->readerCount() == 2, "each window is its own reader");
  first.page.hide();
  check(stopped(first.bars()) && f.tap()->readerCount() == 1, "closing one leaves the other listening");
  settle(400);
  check(f.playUntil([&] { return second.bars()->sliderLevel(17) > 0.6f; }), "the other window keeps its bars");
  second.page.hide();
  check(f.tap()->readerCount() == 0 && stopped(second.bars()), "no reader is left behind");
}

void testAlignment() {
  Fixture f;
  for (const int width : {1900, 900}) {
    Page p(f, width);
    auto *bars = p.bars();
    if (!bars) return void(check(false, "the page has bars"));
    auto *scroll = p.page.findChild<QScrollArea *>(QStringLiteral("audio-effects-eq-scroll"));
    const auto aligned = [&] {
      const auto sliders = p.page.findChildren<QSlider *>(QStringLiteral("audio-effects-eq-slider"));
      const auto centres = bars->bandCentres();
      const auto all = bars->barCentres();
      if (sliders.size() != 32 || centres.size() != 32 || all.size() % 32 != 0) return false;
      const qsizetype group = all.size() / 32;
      for (int i = 0; i < 32; ++i) {
        const qreal slider = sliders[i]->mapToGlobal(QPoint(0, 0)).x() + sliders[i]->width() / 2.0;
        if (std::abs(slider - (bars->mapToGlobal(QPoint(0, 0)).x() + centres[i])) > 1.0) return false;
        if (std::abs(all[i * group + group / 2] - centres[i]) > 1.0) return false;
      }
      return true;
    };
    check(aligned(), "bars stand above their sliders at width " + std::to_string(width));
    if (width == 900) {
      check(scroll->horizontalScrollBar()->maximum() > 0, "the narrow page scrolls sideways");
      scroll->horizontalScrollBar()->setValue(scroll->horizontalScrollBar()->maximum());
      QCoreApplication::processEvents();
      check(aligned(), "bars follow the sliders when they are scrolled sideways");
    }
  }
}

// The whole equalizer page is visible at once; spare height goes to the bars.
void testFits() {
  Fixture f;
  int previous = 0;
  for (const int height : {820, 880, 1000}) {
    Page p(f);
    p.page.resize(1700, height);
    settle(100);
    auto *bars = p.bars();
    QScrollArea *own = nullptr;
    for (QScrollArea *area : p.page.findChildren<QScrollArea *>(QStringLiteral("audio-effects-content-scroll")))
      if (bars && area->isAncestorOf(bars)) own = area;
    if (!own) return void(check(false, "the equalizer page exists"));
    const int overflow = own->verticalScrollBar()->maximum();
    check(overflow == 0, "nothing to scroll at height " + std::to_string(height) + " (" + std::to_string(overflow) +
                             " px too much)");
    // Compact system styles already reach the bars' greatest height at 880.
    check(bars->height() > previous || bars->height() == bars->maximumHeight(),
          "taller window, taller bars (" + std::to_string(bars->height()) + " px)");
    previous = bars->height();
    for (const QSlider *slider : p.page.findChildren<QSlider *>(QStringLiteral("audio-effects-eq-slider")))
      if (slider->height() < 120) return void(check(false, "the sliders stay usable"));
  }
}

void saveShot(const QImage &image, const QString &name) {
  if (qEnvironmentVariableIsSet("DALINIRA_SPECTRUM_SHOTS"))
    image.save(qEnvironmentVariable("DALINIRA_SPECTRUM_SHOTS") + QLatin1Char('/') + name + QStringLiteral(".png"));
}

void testSettingsAndControls() {
  {
    WebAudioEffectsController fresh;
    fresh.setSpectrumStyle(QStringLiteral("nonsense"));
    fresh.setSpectrumPalette(QStringLiteral("nonsense"));
    check(fresh.spectrumShown() && fresh.spectrumStyle() == QLatin1String("bars") &&
              fresh.spectrumPalette() == QLatin1String("blue"),
          "defaults: on, bars, DaliNira blue; unknown values are ignored");
    check(WebAudioEffectsController::spectrumStyleIds().size() == 4 &&
              WebAudioEffectsController::spectrumPaletteIds().size() == 6, "four styles and six colours");
  }
  {
    Fixture f;
    Page p(f);
    auto *bars = p.bars();
    auto *toggle = p.page.findChild<QToolButton *>(QStringLiteral("audio-spectrum-toggle"));
    auto *style = p.page.findChild<QToolButton *>(QStringLiteral("audio-spectrum-style"));
    auto *palette = p.page.findChild<QToolButton *>(QStringLiteral("audio-spectrum-palette"));
    if (!check(bars && toggle && style && palette, "the three buttons exist")) return;
    for (QToolButton *button : {toggle, style, palette})
      check(button->focusPolicy() == Qt::StrongFocus && !button->accessibleName().isEmpty() &&
                !button->toolTip().isEmpty() && button->mapTo(bars, QPoint()).x() > bars->width() / 2,
            button->objectName().toStdString() + " is reachable and named");
    saveShot(p.page.grab().toImage(), QStringLiteral("page-silent"));
    const auto choose = [](QToolButton *button, const QString &id) {
      for (QAction *action : button->menu()->actions())
        if (action->data().toString() == id) action->trigger();
    };
    f.playUntil([&] { return bars->sliderLevel(17) > 0.6f; });
    // Every look paints something of its own.
    const auto allDifferent = [](const QVector<QImage> &images) {
      for (qsizetype i = 0; i < images.size(); ++i)
        for (qsizetype j = 0; j < i; ++j)
          if (images[i] == images[j]) return false;
      return true;
    };
    QVector<QImage> looks;
    for (const QString &id : WebAudioEffectsController::spectrumStyleIds()) {
      choose(style, id);
      check(f.controller.spectrumStyle() == id, "style menu: " + id.toStdString());
      looks.push_back(bars->grab().toImage());
    }
    check(allDifferent(looks), "every style looks different");
    looks.clear();
    for (const QString &id : WebAudioEffectsController::spectrumPaletteIds()) {
      choose(palette, id);
      check(f.controller.spectrumPalette() == id, "colour menu: " + id.toStdString());
      looks.push_back(bars->grab().toImage());
    }
    check(allDifferent(looks), "every colour looks different");
    // Turbine: every bar grows from the middle, upwards and downwards alike.
    choose(style, QStringLiteral("turbine"));
    choose(palette, QStringLiteral("white"));
    const auto litRows = [&](int column) {
      const QImage image = bars->grab().toImage();
      QVector<int> rows;
      for (int y = 32; y < image.height() - 3; ++y)
        if (image.pixelColor(column, y).lightness() > 150) rows.push_back(y);
      return rows;
    };
    const auto columns = bars->barCentres();
    const QVector<int> loud = litRows(int(columns.value(columns.size() / 32 * 17 + columns.size() / 64)));
    const double middle = 29.0 + (bars->height() - 29.0 - 5.0) / 2.0;
    check(loud.size() > 30 && std::abs((loud.first() + loud.last() + 1) / 2.0 - middle) <= 2.0,
          "a turbine bar is mirrored around the middle (" + std::to_string(loud.size()) + " rows)");
    // Rainbow: the colour changes from left to right.
    choose(palette, QStringLiteral("rainbow"));
    choose(style, QStringLiteral("led"));
    const QImage rainbow = bars->grab().toImage();
    const auto hueAt = [&](qsizetype bar) {
      int best = -1;
      int strongest = 0;
      for (int y = 32; y < rainbow.height() - 3; ++y) {
        const QColor colour = rainbow.pixelColor(int(columns.value(bar)), y);
        if (colour.value() > strongest) {
          strongest = colour.value();
          best = colour.hsvHue();
        }
      }
      return best;
    };
    const int left = hueAt(20);
    const int right = hueAt(90);
    check(left >= 0 && right >= 0 && std::abs(left - right) > 40,
          "the rainbow runs from left to right (" + std::to_string(left) + ", " + std::to_string(right) + ")");
    toggle->click();
    check(!f.controller.spectrumShown(), "the switch turns the bars off");
    choose(style, QStringLiteral("turbine"));
    choose(palette, QStringLiteral("orange"));
  }
  WebAudioEffectsController restarted;
  check(!restarted.spectrumShown() && restarted.spectrumStyle() == QLatin1String("turbine") &&
            restarted.spectrumPalette() == QLatin1String("orange"), "switch, style and colour survive a restart");
}

// The wave style is gone; whoever had chosen it gets the bars.
void testRemovedStyle() {
  const QString key = QStringLiteral("audioEffects/web/spectrum/style");
  {
    QSettings settings;
    settings.setValue(key, QStringLiteral("wave"));
  }
  {
    Fixture f;
    check(f.controller.spectrumStyle() == QLatin1String("bars"), "a saved wave style becomes bars");
    check(f.controller.spectrumPalette() == QLatin1String("orange"), "the saved colour stays");
    Page p(f);
    auto *bars = p.bars();
    auto *style = p.page.findChild<QToolButton *>(QStringLiteral("audio-spectrum-style"));
    if (!check(bars && style, "the page opens with a saved wave style")) return;
    QStringList offered;
    QStringList marked;
    for (QAction *action : style->menu()->actions()) {
      offered << action->data().toString();
      if (action->isChecked()) marked << action->data().toString();
    }
    check(offered == WebAudioEffectsController::spectrumStyleIds() && !offered.contains(QStringLiteral("wave")),
          "the menu no longer offers the wave");
    check(marked == QStringList{QStringLiteral("bars")}, "the menu marks bars");
    check(f.playUntil([&] { return bars->sliderLevel(17) > 0.6f; }), "the bars move");
    const QImage fallback = bars->grab().toImage();
    f.controller.setSpectrumStyle(QStringLiteral("wave"));
    check(f.controller.spectrumStyle() == QLatin1String("bars") && bars->grab().toImage() == fallback,
          "the wave can no longer be chosen");
    f.controller.setSpectrumStyle(QStringLiteral("led"));
  }
  WebAudioEffectsController restarted;
  check(restarted.spectrumStyle() == QLatin1String("led"), "a new choice replaces the saved wave");
}

// "Center": the strongest bass in one bar in the middle of the visible part,
// higher frequencies outwards, the same on both sides. Read from the picture.
void testCentreStyle() {
  {
    Fixture f;
    f.controller.setSpectrumStyle(QStringLiteral("center"));
    f.controller.setSpectrumPalette(QStringLiteral("white"));
    for (const int width : {1901, 900}) {
      Page p(f, width);
      auto *bars = p.bars();
      auto *scroll = p.page.findChild<QScrollArea *>(QStringLiteral("audio-effects-eq-scroll"));
      if (!bars || !scroll) return void(check(false, "the page has bars"));
      const std::string at = " at width " + std::to_string(width);
      const auto listenTo = [&](double hz) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 600) {
          f.play(hz);
          settle(33);
        }
      };
      struct Picture {
        QImage image;
        int left = 0;
        int right = 0;             // the visible columns: [left, right)
        std::vector<int> heights;  // lit rows from the bottom, per visible column
        int highest() const { return *std::max_element(heights.begin(), heights.end()); }
        // Mean height between two distances from the middle (0..1).
        double mean(double from, double to) const {
          const double half = double(heights.size()) / 2.0;
          double sum = 0.0;
          int count = 0;
          for (std::size_t i = 0; i < heights.size(); ++i) {
            const double away = std::abs(double(i) + 0.5 - half) / half;
            if (away < from || away >= to || heights[i] == 0) continue;
            sum += heights[i];
            ++count;
          }
          return count ? sum / count : 0.0;
        }
      };
      const auto look = [&] {
        Picture picture;
        picture.image = bars->grab().toImage();
        const int viewportLeft = bars->mapFromGlobal(scroll->viewport()->mapToGlobal(QPoint())).x();
        const QRect plot = bars->contentsRect().adjusted(3, 29, -3, -5);
        picture.left = std::max(plot.left(), viewportLeft);
        picture.right = std::min(plot.right() + 1, viewportLeft + scroll->viewport()->width());
        for (int x = picture.left; x < picture.right; ++x) {
          int height = 0;
          while (height < plot.height() && picture.image.pixelColor(x, plot.bottom() - height).lightness() > 150)
            ++height;
          picture.heights.push_back(height);
        }
        return picture;
      };
      const auto mirrored = [](const Picture &picture) {
        for (int y = 29; y < picture.image.height() - 5; ++y)
          for (int x = picture.left; x < picture.right; ++x)
            if (picture.image.pixel(x, y) != picture.image.pixel(picture.left + picture.right - 1 - x, y)) return false;
        return true;
      };
      // The highest columns are one run, exactly in the middle.
      const auto onlyMiddle = [](const Picture &picture) {
        const int highest = picture.highest();
        const auto first = std::find(picture.heights.begin(), picture.heights.end(), highest);
        const auto last = std::find(picture.heights.rbegin(), picture.heights.rend(), highest).base();
        return highest > 60 && last - first <= 8 && std::count(first, last, highest) == last - first &&
               first - picture.heights.begin() == picture.heights.end() - last;
      };

      listenTo(60);
      if (!check(bars->isDrawing(), "60 Hz moves the bars" + at)) return;
      const Picture bass = look();
      check(onlyMiddle(bass), "60 Hz: the single middle bar is the highest" + at + " (" +
                                  std::to_string(bass.highest()) + " px)");
      const double near = bass.mean(0.02, 0.15);
      const double far = bass.mean(0.15, 0.5);
      const double farthest = bass.mean(0.5, 1.0);
      check(bass.highest() > near && near > far && far >= farthest,
            "60 Hz: lower towards the sides" + at + " (" + std::to_string(near) + ", " + std::to_string(far) + ", " +
                std::to_string(farthest) + ")");
      check(mirrored(bass), "60 Hz: both sides are the same" + at);
      if (width == 900) {
        QScrollBar *sideways = scroll->horizontalScrollBar();
        check(sideways->maximum() > 0, "the narrow page scrolls sideways");
        for (const int value : {sideways->maximum() / 2, sideways->maximum()}) {
          sideways->setValue(value);
          listenTo(60);
          const Picture scrolled = look();
          check(onlyMiddle(scrolled) && mirrored(scrolled) && scrolled.left == bass.left &&
                    scrolled.right == bass.right,
                "scrolled to " + std::to_string(value) + ": the middle bar stays in the middle of what is visible");
        }
      }

      // Deep bass alone also stands in the middle: no hollow there.
      listenTo(30);
      check(onlyMiddle(look()), "30 Hz: still the middle bar" + at);

      // Joined levels keep their highest value, so no frequency is lost. From low to
      // high: the automatic height follows a louder reading at once, a quieter one slowly.
      for (const int hz : {100, 333, 1000, 3300, 7300, 18000}) {
        listenTo(hz);
        const Picture tone = look();
        check(tone.highest() > 0.8 * (bars->contentsRect().height() - 34) && !onlyMiddle(tone),
              std::to_string(hz) + " Hz has its own high bar" + at + " (" + std::to_string(tone.highest()) + " px)");
      }

      listenTo(14000);
      const Picture treble = look();
      const int highest = treble.highest();
      const auto first = std::find(treble.heights.begin(), treble.heights.end(), highest) - treble.heights.begin();
      const double away = 1.0 - 2.0 * double(first) / double(treble.heights.size());
      check(highest > 60 && away > 0.8, "treble: the highest bars are near the ends" + at + " (" +
                                            std::to_string(away) + ")");
      check(treble.mean(0.0, 0.3) < 0.25 * highest, "treble: the middle stays low" + at);
      check(mirrored(treble), "treble: both sides are the same" + at);

      f.controller.setSpectrumPalette(QStringLiteral("rainbow"));
      check(mirrored(look()), "the rainbow is the same on both sides" + at);
      f.controller.setSpectrumPalette(QStringLiteral("white"));
      p.page.hide();
      check(stopped(bars), "out of sight everything stops" + at);
    }
  }
  WebAudioEffectsController restarted;
  check(restarted.spectrumStyle() == QLatin1String("center"), "the center style survives a restart");
}

// Pictures of every look with music-like sound, for a person to judge.
void takeShots() {
  Fixture f;
  Page p(f, 1700);
  auto *bars = p.bars();
  std::srand(3);
  std::array<double, 3> pink{};
  const auto music = [&] {
    if (f.tap()->readerCount() <= 0) return;
    std::vector<float> block(1600 * 2, 0.0f);
    const auto from = f.tap()->position();
    // Pink noise, a chord with overtones and a drum every half second.
    for (std::size_t i = 0; i < 1600; ++i) {
      const double at = double(from + i) / 48000.0;
      const double white = double(std::rand()) / RAND_MAX - 0.5;
      pink[0] = 0.997 * pink[0] + 0.099 * white;
      pink[1] = 0.963 * pink[1] + 0.297 * white;
      pink[2] = 0.570 * pink[2] + 1.053 * white;
      const double beat = std::fmod(at, 0.5);
      double value = 0.05 * (pink[0] + pink[1] + pink[2] + 0.185 * white);
      value += 0.5 * std::exp(-beat * 14.0) * std::sin(6.28318530718 * 58.0 * beat);
      for (const double note : {220.0, 277.2, 329.6})
        for (int overtone = 1; overtone <= 12; ++overtone)
          value += 0.05 / overtone * std::sin(6.28318530718 * note * overtone * at);
      block[2 * i] = block[2 * i + 1] = float(value);
    }
    f.tap()->write(block.data(), 1600, 48000);
  };
  for (const QString &style : WebAudioEffectsController::spectrumStyleIds()) {
    for (const QString &palette : WebAudioEffectsController::spectrumPaletteIds()) {
      f.controller.setSpectrumStyle(style);
      f.controller.setSpectrumPalette(palette);
      for (int i = 0; i < 12; ++i) {
        music();
        settle(33);
      }
      saveShot(bars->grab().toImage(), style + QLatin1Char('-') + palette);
    }
  }
  f.controller.setSpectrumStyle(QStringLiteral("bars"));
  f.controller.setSpectrumPalette(QStringLiteral("traffic"));
  for (const int height : {820, 970}) {
    p.page.resize(1700, height);
    for (int i = 0; i < 12; ++i) {
      music();
      settle(33);
    }
    saveShot(p.page.grab().toImage(), QStringLiteral("page-live-%1").arg(height));
  }
}

double cpuSeconds() {
  rusage usage{};
  getrusage(RUSAGE_SELF, &usage);
  return double(usage.ru_utime.tv_sec + usage.ru_stime.tv_sec) +
         double(usage.ru_utime.tv_usec + usage.ru_stime.tv_usec) / 1e6;
}

// Real-time audio through the effect chain on its own thread, the page open
// for ten seconds. Offscreen: drawing is included, the desktop compositor is
// not.
int measure(bool on) {
  Fixture f;
  f.controller.setSpectrumShown(on);
  if (qEnvironmentVariableIsSet("DALINIRA_SPECTRUM_STYLE"))
    f.controller.setSpectrumStyle(qEnvironmentVariable("DALINIRA_SPECTRUM_STYLE"));
  if (qEnvironmentVariableIsSet("DALINIRA_SPECTRUM_PALETTE"))
    f.controller.setSpectrumPalette(qEnvironmentVariable("DALINIRA_SPECTRUM_PALETTE"));
  auto engine = std::make_unique<AudioDspEngine>();
  AudioDspParams params;
  params.enabled = true;
  engine->updateParams(params);
  Page p(f);
  const auto tap = f.tap();
  std::atomic<bool> stop{false};
  std::thread audio([&] {
    auto next = std::chrono::steady_clock::now();
    unsigned seed = 1;
    std::vector<float> block(1024 * 2);
    while (!stop.load()) {
      for (float &sample : block) sample = (float(rand_r(&seed)) / float(RAND_MAX) - 0.5f) * 0.6f;
      engine->processStereo(block.data(), 1024);
      if (tap->readerCount() > 0) tap->write(block.data(), 1024, 48000);
      next += std::chrono::microseconds(21333);
      std::this_thread::sleep_until(next);
    }
  });
  settle(1500);
  const double start = cpuSeconds();
  QElapsedTimer clock;
  clock.start();
  QEventLoop loop;
  QTimer::singleShot(10000, &loop, &QEventLoop::quit);
  loop.exec();
  const double percent = (cpuSeconds() - start) * 100000.0 / double(clock.elapsed());
  const auto heap = mallinfo2();
  std::cout << (on ? "bars on:  " : "bars off: ") << percent << " % of one core, heap "
            << (heap.uordblks + heap.hblkhd) / 1024 << " KiB, fixed tap " << sizeof(SpectrumTap) / 1024
            << " KiB, drawing " << (p.bars() && p.bars()->isDrawing()) << std::endl;
  stop = true;
  audio.join();
  return 0;
}
}  // namespace

int main(int argc, char *argv[]) {
  QApplication app(argc, argv);
  QTemporaryDir settings;
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
  QCoreApplication::setOrganizationName(QStringLiteral("DaliNiraTest"));
  QCoreApplication::setApplicationName(QStringLiteral("AudioSpectrum"));
  const QStringList arguments = app.arguments();
  if (arguments.value(1) == QLatin1String("--measure")) return measure(arguments.value(2) == QLatin1String("on"));
  if (arguments.value(1) == QLatin1String("--shots")) {
    takeShots();
    return 0;
  }
  testBands();
  testTapAndSound();
  testLifecycle();
  testTwoWindows();
  testAlignment();
  testFits();
  testSettingsAndControls();
  testRemovedStyle();
  testCentreStyle();
  std::cout << (failures ? "FAILED: " : "all passed, failures: ") << failures << std::endl;
  return failures ? 1 : 0;
}
