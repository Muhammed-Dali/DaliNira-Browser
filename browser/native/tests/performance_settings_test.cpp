#include "browser_profile_service.h"
#include "settings_page.h"
#include "tab_manager.h"
#include "tab_performance_manager.h"
#include "system_memory_pressure_monitor.h"
#include "process_tree_memory.h"
#include "tab_hover_preview.h"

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

  SettingsPage::Hooks hooks;
  hooks.searchEngine = [] { return QStringLiteral("Google"); };
  hooks.setSearchEngine = [](const QString &) {};
  hooks.syncNewTabs = [] {};
  hooks.refreshBookmarks = [] {};
  hooks.performanceManager = [&perfManager] { return perfManager; };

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
  assert(perfManager->policyMode() == PerformancePolicyMode::MemorySaver);
  assert(!perfManager->isDiscardEnabled());

  // Click reset
  resetPerfBtn->click();
  QApplication::processEvents();

  assert(perfManager->policyMode() == PerformancePolicyMode::Balanced);
  assert(perfManager->isDiscardEnabled());
  assert(perfManager->siteAllowlist().isEmpty());
  assert(perfManager->sleepAfterMs() == 0);
  assert(!perfManager->sleepMediaTabs());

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

  return 0;
}
