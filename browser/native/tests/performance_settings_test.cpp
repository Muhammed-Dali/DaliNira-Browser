#include "browser_profile_service.h"
#include "settings_page.h"
#include "tab_manager.h"
#include "core/power_saver.h"
#include "core/power_saving_flag.h"
#include "tab_performance_manager.h"
#include "system_memory_pressure_monitor.h"
#include "process_tree_memory.h"
#include "tab_hover_preview.h"
#include "i18n/i18n.h"
#include "i18n/language_manager.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QTemporaryDir>
#include <cassert>
#include <iostream>

using namespace dalinira;

int main(int argc, char **argv) {
  QApplication app(argc, argv);

  // Counted, not asserted: an abort would dump core.
  int failures = 0;
  const auto check = [&failures](bool ok, const char *what) {
    if (!ok) {
      std::cerr << "FAILED: " << what << std::endl;
      ++failures;
    }
  };

  QTemporaryDir settingsRoot;
  assert(settingsRoot.isValid());
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsRoot.path());
  app.setOrganizationName(QStringLiteral("DaliNiraTest"));
  app.setApplicationName(QStringLiteral("PerformanceSettingsTest"));

  QSettings settings;

  // Reset to clean test state
  settings.setValue(QStringLiteral("performance/policyMode"), QStringLiteral("balanced"));
  settings.setValue(QStringLiteral("performance/discardEnabled"), true);
  settings.remove(QStringLiteral("performance/siteAllowlist"));

  QTemporaryDir tempDir;
  assert(tempDir.isValid());
  BrowserProfileService profileService(tempDir.path(), nullptr, &app);

  TabManager tabManager;
  auto *perfManager = tabManager.performanceManager();
  assert(perfManager != nullptr);

  PowerSaver powerSaver;
  QObject::connect(&powerSaver, &PowerSaver::activeChanged, perfManager, &TabPerformanceManager::setPowerSaving);

  SettingsPage::Hooks hooks;
  hooks.searchEngine = [] { return QStringLiteral("Google"); };
  hooks.setSearchEngine = [](const QString &) {};
  hooks.syncNewTabs = [] {};
  hooks.refreshBookmarks = [] {};
  hooks.performanceManager = [&perfManager] { return perfManager; };
  hooks.swapSafety = [] { return SwapSafety::Safe; };

  SettingsPage page(&profileService, std::move(hooks));
  page.resize(960, 700);
  page.show();
  page.setCategory(SettingsPage::Category::Performance);
  QApplication::processEvents();

  // --------------------------------------------------------------------------
  // Test 1: Verify Initial Performance Category UI Components
  // --------------------------------------------------------------------------
  auto *modeContainer = page.findChild<QWidget *>(QStringLiteral("settings-mode-container"));
  assert(modeContainer != nullptr);

  auto modeCards = modeContainer->findChildren<QFrame *>(QStringLiteral("settings-mode-card"));
  assert(modeCards.size() == 3);

  auto radioButtons = modeContainer->findChildren<QRadioButton *>();
  assert(radioButtons.size() == 3);

  // Cards: Off (0), Balanced (1, default), Aggressive (2) — one policy for both engines.
  assert(!radioButtons[0]->isChecked());
  assert(radioButtons[1]->isChecked());
  assert(!radioButtons[2]->isChecked());
  assert(perfManager->policyMode() == PerformancePolicyMode::Balanced);

  // --------------------------------------------------------------------------
  // Test 2: Mode Switching (Aggressive, Off, Balanced)
  // --------------------------------------------------------------------------
  radioButtons[2]->click();
  QApplication::processEvents();
  assert(!radioButtons[0]->isChecked());
  assert(!radioButtons[1]->isChecked());
  assert(radioButtons[2]->isChecked());
  assert(perfManager->policyMode() == PerformancePolicyMode::MemorySaver);
  assert(settings.value(QStringLiteral("performance/policyMode")).toString() == QStringLiteral("memory_saver"));

  radioButtons[0]->click();
  QApplication::processEvents();
  assert(radioButtons[0]->isChecked());
  assert(perfManager->policyMode() == PerformancePolicyMode::Off);
  assert(!perfManager->automaticLifecycleEnabled());
  assert(settings.value(QStringLiteral("performance/policyMode")).toString() == QStringLiteral("off"));

  radioButtons[1]->click();
  QApplication::processEvents();
  assert(radioButtons[1]->isChecked());
  assert(perfManager->policyMode() == PerformancePolicyMode::Balanced);
  assert(perfManager->automaticLifecycleEnabled());
  assert(settings.value(QStringLiteral("performance/policyMode")).toString() == QStringLiteral("balanced"));

  // --------------------------------------------------------------------------
  // Test 3: Inactivity timeout and media-tab option
  // --------------------------------------------------------------------------
  auto *sleepAfter = page.findChild<QComboBox *>(QStringLiteral("settings-sleep-after-combo"));
  assert(sleepAfter != nullptr);
  assert(sleepAfter->currentData().toInt() == 0 && "mode default");
  // The default entry names the current mode's own timeout, and follows mode
  // switches (it used to list every mode and was elided to "...30 s").
  assert(sleepAfter->itemText(0) == QStringLiteral("Varsayılan (5 dakika)"));
  radioButtons[2]->click();
  QApplication::processEvents();
  assert(sleepAfter->itemText(0) == QStringLiteral("Varsayılan (30 saniye)"));
  radioButtons[0]->click();
  QApplication::processEvents();
  assert(sleepAfter->itemText(0) == QStringLiteral("Varsayılan (Kapalı)"));
  radioButtons[1]->click();
  QApplication::processEvents();
  assert(sleepAfter->itemText(0) == QStringLiteral("Varsayılan (5 dakika)"));
  assert(sleepAfter->itemText(4) == QStringLiteral("5 dakika"));
  assert(perfManager->effectiveSleepDelayMs() == TabPerformanceManager::modeDefaultSleepDelayMs(PerformancePolicyMode::Balanced));
  // Balanced sleeps after 5 minutes by default; the user can pick any listed time.
  assert(TabPerformanceManager::modeDefaultSleepDelayMs(PerformancePolicyMode::Balanced) == 5 * 60 * 1000);
  for (const int seconds : {30, 60, 3 * 60, 5 * 60, 10 * 60, 15 * 60, 30 * 60, 60 * 60, 2 * 60 * 60})
    assert(sleepAfter->findData(seconds) >= 0 && "listed sleep time");
  sleepAfter->setCurrentIndex(sleepAfter->findData(3 * 60));
  QApplication::processEvents();
  assert(perfManager->sleepAfterMs() == 3 * 60 * 1000);
  assert(perfManager->effectiveSleepDelayMs() == 3 * 60 * 1000);
  assert(settings.value(QStringLiteral("performance/sleepAfterSeconds")).toInt() == 3 * 60);

  // The full sleep button: its own time in Balanced, never shorter than light
  // sleep; the stored inactivity time in Aggressive.
  auto *fullSleep = page.findChild<QComboBox *>(QStringLiteral("settings-full-sleep-combo"));
  assert(fullSleep != nullptr && fullSleep->isEnabled() && sleepAfter->isEnabled());
  const auto choices = [](const QComboBox *box) {
    QList<int> list;
    for (int i = 0; i < box->count(); ++i) list.append(box->itemData(i).toInt());
    return list;
  };
  const auto pick = [](QComboBox *box, int seconds) {
    assert(box->findData(seconds) >= 0);
    box->setCurrentIndex(box->findData(seconds));
    QApplication::processEvents();
  };
  assert(choices(fullSleep) == QList<int>({0, 300, 600, 900, 1800, 3600, 7200, -1}));
  assert(fullSleep->currentIndex() == 0 && fullSleep->itemText(0) == QStringLiteral("Varsayılan (30 dakika)"));
  assert(fullSleep->itemText(7) == QStringLiteral("Yalnızca bellek azalınca"));
  pick(fullSleep, 600);
  assert(perfManager->fullSleepDelayMs() == 600 * 1000);
  assert(settings.value(QStringLiteral("performance/fullSleepAfterSeconds")).toInt() == 600);
  pick(sleepAfter, 1800);
  assert(choices(fullSleep) == QList<int>({0, 1800, 3600, 7200, -1}));
  assert(fullSleep->currentData().toInt() == 1800 && perfManager->fullSleepDelayMs() == 1800 * 1000);
  assert(fullSleep->itemText(0) == QStringLiteral("Varsayılan (2 saat)"));
  assert(settings.value(QStringLiteral("performance/fullSleepAfterSeconds")).toInt() == 600 && "the choice itself is kept");
  pick(sleepAfter, 180);
  assert(fullSleep->currentData().toInt() == 600);
  pick(fullSleep, -1);
  assert(perfManager->fullSleepAfterSeconds() == TabPerformanceManager::kFullSleepOnlyUnderPressure);

  radioButtons[2]->click();  // Aggressive
  QApplication::processEvents();
  auto *note = page.findChild<QLabel *>(QStringLiteral("settings-row-note"));
  assert(!sleepAfter->isEnabled() && fullSleep->isEnabled() && note && note->isVisible() && !note->text().isEmpty());
  assert(fullSleep->currentData().toInt() == 180 && "the stored time stays in force");
  pick(fullSleep, 30);
  assert(perfManager->sleepAfterMs() == 30 * 1000 && perfManager->fullSleepDelayMs() == 30 * 1000);
  assert(perfManager->fullSleepAfterSeconds() == -1 && "Balanced's choice is not touched");
  radioButtons[0]->click();  // Off
  QApplication::processEvents();
  assert(!sleepAfter->isEnabled() && !fullSleep->isEnabled());
  radioButtons[1]->click();  // Balanced
  QApplication::processEvents();
  assert(sleepAfter->isEnabled() && fullSleep->isEnabled() && !note->isVisible() && fullSleep->currentData().toInt() == -1);

  // Narrowed while the light row carries its reason: the text keeps the row's width.
  page.resize(1900, 1000);
  for (int i = 0; i < 10; ++i) QApplication::processEvents();
  radioButtons[2]->click();
  for (int i = 0; i < 10; ++i) QApplication::processEvents();
  page.resize(1040, 860);
  for (int i = 0; i < 10; ++i) QApplication::processEvents();
  for (const QComboBox *box : {sleepAfter, fullSleep}) {
    const QWidget *row = box->parentWidget();
    const auto *text = row->findChild<QLabel *>(QStringLiteral("settings-row-description"));
    std::cout << "row " << row->width() << " text ends " << text->geometry().right() << std::endl;
    assert(text->geometry().right() >= row->width() - 20);
  }
  radioButtons[1]->click();

  // Same width and edge in every language, no text cut, live; in a narrow
  // window the buttons move below the explanation.
  auto &languages = dalinira::i18n::LanguageManager::instance();
  for (const char *code : {"en", "fr", "ar", "tr"}) {
    languages.setLanguagePreference(QString::fromLatin1(code));
    for (const int width : {1900, 520}) {
      page.resize(width, 700);
      for (int i = 0; i < 10; ++i) QApplication::processEvents();
      const auto left = [&page](const QWidget *box) { return box->mapTo(&page, QPoint()).x(); };
      assert(sleepAfter->width() == fullSleep->width() && left(sleepAfter) == left(fullSleep));
      for (const QComboBox *box : {sleepAfter, fullSleep})
        for (int i = 0; i < box->count(); ++i)
          assert(box->fontMetrics().horizontalAdvance(box->itemText(i)) + 80 <= box->width());
      const auto *title = sleepAfter->parentWidget()->findChild<QLabel *>(QStringLiteral("settings-row-description"));
      const int below = title->mapTo(&page, QPoint(0, title->height())).y();
      const bool isBelow = sleepAfter->mapTo(&page, QPoint()).y() >= below;
      assert(isBelow == (width == 520));
      const auto *row = sleepAfter->parentWidget();
      if (isBelow) assert(title->mapTo(row, QPoint(title->width(), 0)).x() >= row->width() - 20 && "the text uses the whole row");
      std::cout << code << " " << width << ": " << sleepAfter->width() << (isBelow ? " below" : " beside") << std::endl;
    }
  }
  assert(sleepAfter->itemText(0) == QStringLiteral("Varsayılan (5 dakika)"));
  page.resize(960, 700);
  QApplication::processEvents();

  // What sleeps and what does not.
  auto *obstacles = page.findChild<QLabel *>(QStringLiteral("settings-sleep-obstacles-label"));
  assert(obstacles != nullptr && !obstacles->isVisible());
  assert(page.findChild<QLabel *>(QStringLiteral("settings-sleeping-count-label"))->text() == QStringLiteral("Uyuyan sekme yok"));

  // Restored tabs that were not loaded yet have their own line (tab_archiver_test).
  auto *waiting = page.findChild<QLabel *>(QStringLiteral("settings-waiting-tabs-label"));
  assert(waiting != nullptr && waiting->isHidden());

  auto *mediaToggle = page.findChild<QCheckBox *>(QStringLiteral("settings-sleep-media-toggle"));
  assert(mediaToggle != nullptr);
  assert(!mediaToggle->isChecked() && !perfManager->sleepMediaTabs());
  mediaToggle->click();
  QApplication::processEvents();
  assert(perfManager->sleepMediaTabs());
  assert(settings.value(QStringLiteral("performance/sleepMediaTabs")).toBool());
  mediaToggle->click();
  QApplication::processEvents();
  assert(!perfManager->sleepMediaTabs());
  assert(page.findChild<QLabel *>(QStringLiteral("settings-sleeping-count-label")) != nullptr);

  // Compressing the memory of sleeping tabs: off by default, stored on click.
  const QString compressKey = QStringLiteral("performance/compressSleepingTabs");
  auto *compressToggle = page.findChild<QCheckBox *>(QStringLiteral("settings-compress-sleeping-toggle"));
  check(compressToggle != nullptr, "compress toggle exists");
  if (compressToggle) {
    check(compressToggle->isEnabled() && !compressToggle->isChecked() && !settings.contains(compressKey),
          "compress toggle is usable and off by default");
    check(page.findChild<QLabel *>(QStringLiteral("settings-compress-sleeping-unavailable")) == nullptr,
          "no reason while it is available");
    compressToggle->click();
    check(compressToggle->isChecked() && settings.value(compressKey).toBool(), "turning it on stores true");
  }
  // Without swap in RAM: shown as off with the reason, the stored value kept.
  // Reasons that can pass while running keep the switch usable.
  for (const SwapSafety safety : {SwapSafety::NoSwap, SwapSafety::NoZram, SwapSafety::DiskPreferred,
                                  SwapSafety::ZramWriteback, SwapSafety::ZramTooFull}) {
    const bool unavailable = safety == SwapSafety::NoSwap || safety == SwapSafety::NoZram;
    settings.setValue(compressKey, true);
    SettingsPage::Hooks other;
    other.searchEngine = [] { return QStringLiteral("Google"); };
    other.setSearchEngine = [](const QString &) {};
    other.syncNewTabs = [] {};
    other.refreshBookmarks = [] {};
    other.performanceManager = [&perfManager] { return perfManager; };
    other.swapSafety = [safety] { return safety; };
    SettingsPage otherPage(&profileService, std::move(other));
    otherPage.resize(960, 700);
    otherPage.show();
    otherPage.setCategory(SettingsPage::Category::Performance);
    QApplication::processEvents();
    auto *toggle = otherPage.findChild<QCheckBox *>(QStringLiteral("settings-compress-sleeping-toggle"));
    auto *why = otherPage.findChild<QLabel *>(QStringLiteral("settings-compress-sleeping-unavailable"));
    check(toggle && toggle->isEnabled() == !unavailable && toggle->isChecked() == !unavailable,
          "availability follows the swap state");
    check(unavailable ? why && why->isVisible() && why->text() == QStringLiteral(
                            "Bu bilgisayarda kullanılamıyor: RAM içinde takas (zram) gerekiyor.")
                      : why == nullptr,
          "the reason is shown only when unavailable");
    check(settings.value(compressKey).toBool(), "the stored value is not changed");
  }

  // --------------------------------------------------------------------------
  // Test 4: Site Exceptions Allowlist Editor
  // --------------------------------------------------------------------------
  auto *siteInput = page.findChild<QLineEdit *>(QStringLiteral("settings-allowlist-input"));
  auto *addBtn = page.findChild<QPushButton *>(QStringLiteral("settings-allowlist-add"));
  auto *siteList = page.findChild<QListWidget *>(QStringLiteral("settings-allowlist-list"));
  auto *statusMsg = page.findChild<QLabel *>(QStringLiteral("settings-allowlist-status"));

  assert(siteInput != nullptr);
  assert(addBtn != nullptr);
  assert(siteList != nullptr);
  assert(statusMsg != nullptr);

  // Initial list is empty (shows 1 placeholder item)
  assert(perfManager->siteAllowlist().isEmpty());

  // 4a. Reject invalid scheme: javascript:
  siteInput->setText(QStringLiteral("javascript:alert(1)"));
  addBtn->click();
  QApplication::processEvents();
  assert(!statusMsg->isHidden() && !statusMsg->text().isEmpty());
  assert(perfManager->siteAllowlist().isEmpty());

  // 4b. Reject invalid scheme: file:
  siteInput->setText(QStringLiteral("file:///etc/passwd"));
  addBtn->click();
  QApplication::processEvents();
  assert(!statusMsg->isHidden() && !statusMsg->text().isEmpty());
  assert(perfManager->siteAllowlist().isEmpty());

  // 4c. Reject invalid credentials URL: user@site.com
  siteInput->setText(QStringLiteral("user@site.com"));
  addBtn->click();
  QApplication::processEvents();
  assert(!statusMsg->isHidden() && !statusMsg->text().isEmpty());
  assert(perfManager->siteAllowlist().isEmpty());

  // 4d. Add valid site: https://youtube.com/watch?v=123 -> normalizes to youtube.com
  siteInput->setText(QStringLiteral("https://youtube.com/watch?v=123"));
  addBtn->click();
  QApplication::processEvents();
  assert(statusMsg->isHidden());
  assert(siteInput->text().isEmpty());
  assert(perfManager->siteAllowlist().contains(QStringLiteral("youtube.com")));
  assert(settings.value(QStringLiteral("performance/siteAllowlist")).toStringList().contains(QStringLiteral("youtube.com")));

  // 4e. Reject duplicate addition
  siteInput->setText(QStringLiteral("https://www.youtube.com"));
  addBtn->click();
  QApplication::processEvents();
  assert(!statusMsg->isHidden() && !statusMsg->text().isEmpty());
  assert(perfManager->siteAllowlist().size() == 1);

  // 4f. Add second site: github.com
  siteInput->setText(QStringLiteral("github.com"));
  addBtn->click();
  QApplication::processEvents();
  assert(statusMsg->isHidden());
  assert(perfManager->siteAllowlist().size() == 2);
  assert(perfManager->siteAllowlist().contains(QStringLiteral("github.com")));

  // Site rows are drawn once, by their row widget: the item itself carries no
  // text (it was painted under the widget's label, doubling the domain), and
  // the row is tall enough for the stylesheet's 46px item minimum.
  for (int r = 0; r < siteList->count(); ++r) {
    auto *item = siteList->item(r);
    if (!siteList->itemWidget(item)) continue;
    assert(item->text().isEmpty());
    assert(!item->data(Qt::UserRole).toString().isEmpty());
    assert(item->sizeHint().height() >= 50);
  }

  // 4g. Remove youtube.com via [Kaldır] button
  bool removed = false;
  for (int r = 0; r < siteList->count(); ++r) {
    auto *item = siteList->item(r);
    if (item && item->data(Qt::UserRole).toString() == QStringLiteral("youtube.com")) {
      auto *w = siteList->itemWidget(item);
      assert(w != nullptr);
      auto *removeBtn = w->findChild<QPushButton *>();
      assert(removeBtn != nullptr);
      removeBtn->click();
      QApplication::processEvents();
      removed = true;
      break;
    }
  }
  assert(removed);
  assert(!perfManager->siteAllowlist().contains(QStringLiteral("youtube.com")));
  assert(perfManager->siteAllowlist().contains(QStringLiteral("github.com")));
  assert(perfManager->siteAllowlist().size() == 1);

  // --------------------------------------------------------------------------
  // Test 5: Memory Pressure Dynamic Status
  // --------------------------------------------------------------------------
  auto *statusLabel = page.findChild<QLabel *>(QStringLiteral("settings-memory-status-label"));
  assert(statusLabel != nullptr);

  // Normal
  perfManager->memoryPressureMonitor()->setSimulatedPressureLevel(MemoryPressureLevel::Normal);
  QApplication::processEvents();
  assert(statusLabel->text() == QStringLiteral("Bellek kullanımı normal"));

  // Moderate
  perfManager->memoryPressureMonitor()->setSimulatedPressureLevel(MemoryPressureLevel::Moderate);
  QApplication::processEvents();
  assert(statusLabel->text() == QStringLiteral("Bellek kullanımı yüksek"));

  // Critical
  perfManager->memoryPressureMonitor()->setSimulatedPressureLevel(MemoryPressureLevel::Critical);
  QApplication::processEvents();
  assert(statusLabel->text() == QStringLiteral("Bellek kullanımı çok yüksek"));

  // --------------------------------------------------------------------------
  // Test 6: Reset Performance Preferences
  // --------------------------------------------------------------------------
  page.setCategory(SettingsPage::Category::Reset);
  QApplication::processEvents();

  auto *resetPerfCard = page.findChild<QWidget *>(QStringLiteral("settings-section"));
  assert(resetPerfCard != nullptr);

  // Find the Reset Performance button
  QPushButton *resetPerfBtn = nullptr;
  for (auto *btn : page.findChildren<QPushButton *>()) {
    if (btn->text().contains(QStringLiteral("Performans ayarlarını sıfırla"))) {
      resetPerfBtn = btn;
      break;
    }
  }
  assert(resetPerfBtn != nullptr);

  // Change settings before reset
  perfManager->setPolicyMode(PerformancePolicyMode::MemorySaver);
  perfManager->setDiscardEnabled(false);
  perfManager->setSleepMediaTabs(true);
  perfManager->setFullSleepAfterSeconds(900);
  if (compressToggle) compressToggle->setChecked(true);
  settings.setValue(compressKey, true);
  assert(perfManager->policyMode() == PerformancePolicyMode::MemorySaver);
  assert(!perfManager->isDiscardEnabled());

  // Click reset
  resetPerfBtn->click();
  QApplication::processEvents();

  assert(perfManager->policyMode() == PerformancePolicyMode::Balanced);
  assert(perfManager->isDiscardEnabled());
  assert(perfManager->siteAllowlist().isEmpty());
  assert(perfManager->sleepAfterMs() == 0);
  assert(perfManager->fullSleepAfterSeconds() == 0 && sleepAfter->currentIndex() == 0 && fullSleep->currentIndex() == 0);
  assert(!perfManager->sleepMediaTabs());
  check(!settings.contains(compressKey), "restore defaults removes the compress key");
  check(compressToggle && !compressToggle->isChecked(), "restore defaults shows the switch off");

  // --------------------------------------------------------------------------
  // Test 7: Zero Forbidden Technical Terms in UI
  // --------------------------------------------------------------------------
  page.setCategory(SettingsPage::Category::Performance);
  QApplication::processEvents();

  // DaliNira memory use: a fake /proc tree. 100 (root) -> 200 (engine) -> 300
  // (content, smaps_rollup unreadable: falls back to VmRSS) and 400 (stat
  // command name with spaces and parentheses); 500 is unrelated.
  {
    QTemporaryDir proc;
    assert(proc.isValid());
    const auto writeProc = [&proc](int pid, int parent, const QByteArray &comm, const QByteArray &rollup, const QByteArray &status) {
      QDir(proc.path()).mkpath(QString::number(pid));
      const QString base = proc.path() + QLatin1Char('/') + QString::number(pid) + QLatin1Char('/');
      QFile stat(base + QStringLiteral("stat"));
      assert(stat.open(QIODevice::WriteOnly));
      stat.write(QByteArray::number(pid) + " (" + comm + ") S " + QByteArray::number(parent) + " 1 1 0\n");
      if (!rollup.isEmpty()) {
        QFile file(base + QStringLiteral("smaps_rollup"));
        assert(file.open(QIODevice::WriteOnly));
        file.write(rollup);
      }
      if (!status.isEmpty()) {
        QFile file(base + QStringLiteral("status"));
        assert(file.open(QIODevice::WriteOnly));
        file.write(status);
      }
    };
    writeProc(100, 1, "dalinira-browse", "Rss:  3000 kB\nPss:  1000 kB\n", "VmRSS:\t 3000 kB\n");
    writeProc(200, 100, "dalinira-engine", "Rss:  5000 kB\nPss:  2000 kB\n", {});
    writeProc(300, 200, "Isolated Web Co", {}, "Name:\tIsolated Web Co\nVmRSS:\t  400 kB\n");
    writeProc(400, 200, "Web (Content) x", "Pss:    50 kB\n", {});
    writeProc(500, 1, "other", "Pss: 99999 kB\n", {});
    QDir(proc.path()).mkpath(QStringLiteral("self"));  // non-numeric entries are ignored

    const auto usage = dalinira::ProcessTreeMemory::sample(100, proc.path());
    assert(usage.valid);
    assert(usage.processCount == 4);
    assert(usage.interfaceKb == 1000);
    assert(usage.totalKb == 1000 + 2000 + 400 + 50);
    assert(usage.enginesKb() == 2450);

    // An unreadable root is reported as unavailable, not as zero.
    assert(!dalinira::ProcessTreeMemory::sample(999, proc.path()).valid);
  }

  // Tab preview images switch: off on a fresh install (the user turns it on),
  // and it is the setting the tab hover card reads.
  {
    auto *previewToggle = page.findChild<QCheckBox *>(QStringLiteral("settings-tab-preview-images-toggle"));
    const bool ok = previewToggle && !previewToggle->isChecked() && !dalinira::desktop_tabs::TabHoverPreview::enabled();
    if (!ok) std::cerr << "preview toggle: missing or not off by default\n";
    assert(ok);
    previewToggle->click();
    assert(previewToggle->isChecked() && dalinira::desktop_tabs::TabHoverPreview::enabled());
    assert(settings.value(QLatin1String(dalinira::desktop_tabs::TabHoverPreview::kSettingsKey)).toBool() == true);
    previewToggle->click();
    assert(!dalinira::desktop_tabs::TabHoverPreview::enabled());
  }

  // The live row: the real process tree of this test is always readable.
  auto *usageLabel = page.findChild<QLabel *>(QStringLiteral("settings-memory-usage-label"));
  auto *usageDetail = page.findChild<QLabel *>(QStringLiteral("settings-memory-usage-detail"));
  assert(usageLabel && usageDetail);
  assert(!usageLabel->text().isEmpty() && usageLabel->text() != QStringLiteral("—"));
  assert(usageDetail->text().contains(QLatin1Char('%')) == false);
  assert(dalinira::ProcessTreeMemory::sample(QCoreApplication::applicationPid()).valid);

  // Battery saver: off by default; "on battery" follows the computer. (Its
  // real battery state may arrive at any time, so each step sets its own.)
  {
    auto *choice = page.findChild<QComboBox *>(QStringLiteral("settings-power-saver-combo"));
    powerSaver.setHasBattery(true);
    assert(choice && choice->count() == 3);
    const auto pick = [&](PowerSaver::Mode mode) { choice->setCurrentIndex(choice->findData(static_cast<int>(mode))); };
    const auto stored = [] { return QSettings().value(QStringLiteral("performance/powerSaver")).toString(); };
    perfManager->memoryPressureMonitor()->setSimulatedPressureLevel(MemoryPressureLevel::Normal);
    perfManager->setPolicyMode(PerformancePolicyMode::Balanced);
    check(choice->currentData().toInt() == static_cast<int>(PowerSaver::Mode::Off), "battery saver is off by default");
    powerSaver.setOnBattery(true);
    check(!powerSaver.isActive() && !powerSavingNow, "off saves nothing on battery either");
    check(perfManager->backgroundFreezeDelayMs() == 5 * 60 * 1000, "tab sleep unchanged while off");

    pick(PowerSaver::Mode::OnBattery);
    powerSaver.setOnBattery(true);
    check(stored() == QStringLiteral("battery"), "the choice is stored");
    check(powerSaver.isActive() && powerSavingNow, "saves on battery");
    check(perfManager->backgroundFreezeDelayMs() == TabPerformanceManager::kPowerSavingFreezeMs, "light sleep after a minute");
    check(perfManager->fullSleepDelayMs() == 30 * 60 * 1000, "full sleep keeps its time");
    perfManager->setSleepAfterMs(30 * 1000);
    check(perfManager->backgroundFreezeDelayMs() == 30 * 1000, "a shorter time stays");
    perfManager->setSleepAfterMs(0);
    const auto shows = [&](const char *key) {
      const QString text = I18n::text(QString::fromLatin1(key));
      for (const auto *label : choice->parentWidget()->findChildren<QLabel *>())
        if (!label->isHidden() && label->text() == text) return true;
      return false;
    };
    check(shows("settings.performance.power_saver_active"), "the card says that it saves");
    check(choice->isEnabled(), "can be changed on battery");
    powerSaver.setOnBattery(false);
    check(!powerSaver.isActive() && !powerSavingNow, "stops when plugged in");
    check(shows("settings.performance.power_saver_plugged_in"), "the card says that the computer is plugged in");
    check(!choice->isEnabled() && !choice->toolTip().isEmpty(), "cannot be changed while plugged in");
    check(choice->currentData().toInt() == static_cast<int>(PowerSaver::Mode::OnBattery), "plugging in keeps the choice");
    const auto *status = choice->parentWidget()->findChild<QLabel *>(QStringLiteral("settings-row-status"));
    QCoreApplication::sendPostedEvents();
    check(status && status->geometry().top() >= choice->geometry().bottom() && status->geometry().center().x() >= choice->geometry().left() &&
              status->geometry().center().x() <= choice->geometry().right(), "the words stand below the button");
    check(perfManager->backgroundFreezeDelayMs() == 5 * 60 * 1000, "the usual time is back");

    pick(PowerSaver::Mode::Always);
    check(stored() == QStringLiteral("always") && powerSaver.isActive(), "always saves, plugged in too");
    check(PowerSaver::storedMode() == PowerSaver::Mode::Always, "read back at the next start");
    powerSaver.setMode(PowerSaver::Mode::Off);
    check(choice->currentData().toInt() == static_cast<int>(PowerSaver::Mode::Off) && !powerSavingNow, "a change from elsewhere shows");
    check(!choice->isEnabled(), "locked while off too");
    powerSaver.setOnBattery(true);
    check(choice->isEnabled() && choice->toolTip().isEmpty(), "unplugging unlocks it");
    check(!shows("settings.performance.power_saver_plugged_in"), "no words while off on battery");
    powerSaver.setOnBattery(false);

    // A computer without a battery is not offered "on battery".
    const auto offered = [&] { return choice->findData(static_cast<int>(PowerSaver::Mode::OnBattery)) >= 0; };
    check(offered() && shows("settings.performance.power_saver"), "offered with a battery");
    powerSaver.setHasBattery(false);
    check(!offered() && choice->count() == 2, "not offered without a battery");
    check(choice->isEnabled(), "a desktop computer can always change it");
    check(shows("settings.performance.power_saver_no_battery"), "named power saver without a battery");
    check(choice->currentData().toInt() == static_cast<int>(PowerSaver::Mode::Off), "the choice stays");
    powerSaver.setOnBattery(false);
    powerSaver.setMode(PowerSaver::Mode::OnBattery);
    check(offered() && choice->currentData().toInt() == static_cast<int>(PowerSaver::Mode::OnBattery), "an earlier choice stays visible");
    check(!shows("settings.performance.power_saver_plugged_in"), "no promise without a battery");
    powerSaver.setMode(PowerSaver::Mode::Off);
    powerSaver.setHasBattery(true);
  }

  const QStringList forbiddenTerms = {
    QStringLiteral("Frozen"),
    QStringLiteral("Discarded"),
    QStringLiteral("LifecycleState"),
    QStringLiteral("recommendedState"),
    QStringLiteral("renderer process"),
    QStringLiteral("memory pressure"),
    QStringLiteral("QWebEnginePage"),
    QStringLiteral("RSS"),
    QStringLiteral("PSS")
  };

  for (const auto *lbl : page.findChildren<QLabel *>()) {
    for (const auto &term : forbiddenTerms) {
      assert(!lbl->text().contains(term, Qt::CaseInsensitive));
    }
  }

  return failures == 0 ? 0 : 1;
}
