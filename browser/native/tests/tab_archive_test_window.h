#pragma once
// A browser window with the tab archive, for tests: a real (offscreen) window
// over a temporary profile, a recording engine and a clock the test moves.
#include <QApplication>
#include <QElapsedTimer>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimeZone>

#include <functional>
#include <iostream>
#include <memory>

#include "browser_window.h"
#include "desktop_tabs/tab_archiver.h"
#include "recording_engine_backend.h"

namespace dalinira::test {

using session::TabArchiveStore;

inline int failures = 0;
#define EXPECT(c) \
  do { \
    if (!(c)) { \
      ++failures; \
      std::cerr << "FAIL " << __func__ << " line " << __LINE__ << ": " << #c << std::endl; \
    } \
  } while (false)
#define REQUIRE(c) \
  do { \
    EXPECT(c); \
    if (!(c)) return; \
  } while (false)

constexpr qint64 kMinute = 60 * 1000;
constexpr qint64 kDay = 24 * 60 * kMinute;

struct Browser {
  qint64 awake = 0;
  QDateTime now = QDateTime(QDate(2026, 12, 1), QTime(12, 0), QTimeZone::utc());
  QTemporaryDir directory;
  BrowserProfileService profile{directory.path(), nullptr};
  TabManager tabs{nullptr, {[this] { return awake; }, [this] { return awake; }, [this] { return now; }}};
  SessionStore sessions{directory.path()};
  std::unique_ptr<TabArchiver> archiver;
  BrowserServices services;
  std::unique_ptr<BrowserWindow> window;

  explicit Browser(bool enabled = true) {
    QSettings().remove(QStringLiteral("tabArchive"));
    QSettings().remove(QStringLiteral("performance"));
    start();
    if (enabled) archiver->setEnabled(true);
    services.profileService = &profile;
    services.tabManager = &tabs;
    services.sessionStore = &sessions;
    services.tabArchiver = archiver.get();
    window = open(services);
  }
  // Also "after a restart": a new archiver with the stored settings.
  void start() {
    archiver.reset();
    archiver = std::make_unique<TabArchiver>(&profile, &tabs, TabArchiver::Timing{}, [this] { return now; });
    services.tabArchiver = archiver.get();
  }
  static std::unique_ptr<BrowserWindow> open(const BrowserServices &services) {
    auto window = std::make_unique<BrowserWindow>(services);
    window->resize(1000, 700);
    window->show();
    settle();
    return window;
  }
  static void settle() {
    for (int i = 0; i < 8; ++i) QApplication::processEvents();
  }
  void pass(qint64 ms) {
    awake += ms;
    now = now.addMSecs(ms);
  }
  uint64_t add(const char *url) { return addTo(*window, url); }
  static uint64_t addTo(BrowserWindow &window, const char *url) {
    const uint64_t id = window.tabInfo(window.addNewTab(QUrl(url))).id;
    settle();
    return id;
  }
  int at(uint64_t id) const { return window->findIndexByTabId(id); }
  bool isOpen(uint64_t id) const { return at(id) >= 0; }
  QUuid uuid(uint64_t id) const { return window->tabInfo(at(id)).uuid; }
  RecordingView *view(uint64_t id) const { return static_cast<RecordingView *>(window->tabInfo(at(id)).engineView.data()); }
  // The question on screen after a check, if any (not the line about a result).
  TabArchiveNotice *look() {
    archiver->check();
    settle();
    auto *notice = archiver->notice();
    return notice && notice->isAsking() ? notice : nullptr;
  }
  void press(const char *button) {
    if (auto *notice = archiver->notice())
      if (auto *found = notice->findChild<QPushButton *>(QLatin1String(button))) found->click();
    settle();
  }
  QStringList archived() {
    QStringList urls;
    const TabArchiveStore onDisk(directory.path());
    for (const auto &batch : onDisk.batches())
      for (const auto &tab : batch.tabs) urls.append(tab.url.toString());
    urls.sort();
    return urls;
  }
};

inline void waitFor(const std::function<bool()> &done) {
  QElapsedTimer timer;
  timer.start();
  while (!done() && timer.elapsed() < 6000) QApplication::processEvents(QEventLoop::AllEvents, 20);
}

}  // namespace dalinira::test
