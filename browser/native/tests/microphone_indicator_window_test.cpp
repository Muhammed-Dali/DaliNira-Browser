// In-app microphone indicator, Chrome style
// (docs/plans/2026-12-14-microphone-indicator-design.md, Revision 2): the tab
// mark, the omnibox chip and the site controls bubble's Mikrofon row.
// Non-aborting checks only: an abort would latch the health guard.
#include <QAction>
#include <QApplication>
#include <QLineEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QToolButton>
#include <QUrl>
#include <cstdio>
#include <memory>

#include "audio/web_audio_effects_controller.h"
#include "browser_window.h"
#include "core/browser_profile_service.h"
#include "core/omnibox_permission_chip.h"
#include "core/site_controls_bubble.h"
#include "desktop_tabs/tab_strip_widget.h"
#include "engine/engine_backend.h"
#include "recording_engine_backend.h"
#include "settings/settings_page.h"

namespace {
int failures = 0;
void check(bool ok, const char *name) {
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL %s\n", name);
  }
}
}  // namespace

int main(int argc, char *argv[]) {
  qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
  QApplication app(argc, argv);
  dalinira::test::ScopedRecordingBackend recordingBackend;
  // Like the real Gecko backend, the test engine reports no Permissions
  // capability: Gecko still applies the profile's microphone rules.
  QTemporaryDir tempDir;
  if (!tempDir.isValid()) return 1;

  WebAudioEffectsController audio;
  BrowserServices services;
  auto profileService = std::make_shared<BrowserProfileService>(tempDir.path(), nullptr);
  services.profileService = profileService.get();
  services.audioEffects = &audio;
  using Mode = OmniboxPermissionChip::Mode;
  const QString origin = QStringLiteral("https://meet.example.com");
  const QString key = QStringLiteral("microphone");

  BrowserWindow window(services);
  const int tab = window.addNewTab(QUrl(QStringLiteral("https://meet.example.com/room")));
  auto *chip = window.permissionChipForTesting();
  check(chip && chip->mode() == Mode::Hidden && chip->isHidden(), "no chip while nothing records");

  window.setTabActiveMediaForTesting(tab, false, true);
  check(window.tabStrip()->isTabRecording(tab), "the recording tab gets the red mark");
  check(chip && chip->mode() == Mode::InUse && !chip->isHidden(), "recording opens the chip");
  check(chip && chip->text() == QStringLiteral("Mikrofon kullanılıyor"), "chip says the microphone is in use");
  if (chip) {
    chip->finishAnimationForTest();
    chip->fireHoldForTest();
    chip->finishAnimationForTest();
  }
  check(chip && !chip->isHidden() && chip->reveal() == 0.0 && chip->mode() == Mode::InUse,
        "then it collapses to a blue microphone circle");
  check(window.omniboxLeadingAction()->toolTip().contains(QStringLiteral("Mikrofon kullanımda")),
        "the address bar icon still names it");

  // The leading icon opens the bubble, with a Mikrofon row on its main page.
  window.grantTabSessionPermission(window.tabInfo(tab).id, origin, key);
  window.toggleSiteControlsBubble();
  auto *bubble = window.siteControlsBubble();
  check(bubble && bubble->isMicrophoneRowVisible(), "the bubble shows a Mikrofon row");
  check(bubble && bubble->microphoneSwitchChecked(), "switch on while allowed");
  check(bubble && bubble->microphoneSwitchEnabled(), "the switch is usable on a Gecko page");
  check(bubble && bubble->microphoneRowSubtitle() == QStringLiteral("Yalnız bu sefer"), "visit grant: this time only");

  if (bubble) bubble->setMicrophoneSwitch(false);
  check(profileService->deniedOrigins(key).contains(origin), "switch off writes a Block rule");
  check(!window.hasTabSessionPermission(window.tabInfo(tab).id, origin, key), "and drops the visit grant");
  check(bubble && bubble->microphoneRowSubtitle() == QStringLiteral("Engellendi"), "subtitle: blocked");

  if (bubble) bubble->setMicrophoneSwitch(true);
  check(profileService->allowedOrigins(key).contains(origin), "switch on writes Allow");
  check(bubble && bubble->microphoneRowSubtitle() == QStringLiteral("Her zaman izin verildi"), "subtitle: always");

  window.grantTabSessionPermission(window.tabInfo(tab).id, origin, key);
  if (bubble) bubble->triggerMicrophoneReset();
  check(!profileService->allowedOrigins(key).contains(origin) && !profileService->deniedOrigins(key).contains(origin),
        "reset removes the rule");
  check(!window.hasTabSessionPermission(window.tabInfo(tab).id, origin, key), "and the visit grant: it asks again");
  check(bubble && bubble->isMicrophoneRowVisible(), "the row stays while the site still records");

  // The row's › opens the Chrome-style Mikrofon page.
  if (bubble) bubble->openMicrophonePage();
  check(bubble && bubble->isMicrophonePageShown(), "› opens the Mikrofon page");
  check(bubble && !bubble->microphoneAlwaysChecked(), "no rule: 'Her ziyarette izin ver' unticked");
  if (bubble) bubble->setMicrophoneAlways(true);
  check(profileService->allowedOrigins(key).contains(origin), "ticking it writes Allow");
  check(bubble && bubble->microphoneRowSubtitle() == QStringLiteral("Her zaman izin verildi"), "the row follows");
  if (bubble) bubble->setMicrophoneAlways(false);
  check(!profileService->allowedOrigins(key).contains(origin) && !profileService->deniedOrigins(key).contains(origin),
        "unticking removes the rule");
  check(window.tabInfo(tab).activeMicrophone, "unticking keeps the running capture");
  check(window.hasTabSessionPermission(window.tabInfo(tab).id, origin, key), "and turns it into this visit's grant");
  check(bubble && bubble->microphoneRowSubtitle() == QStringLiteral("Yalnız bu sefer"), "subtitle: this time only");
  if (bubble) {
    bubble->setMicrophoneLevelProvider([] { return -20.0f; });
    bubble->pollMicrophoneLevelForTest();
  }
  check(bubble && bubble->microphoneLevelPercent() > 50 && bubble->microphoneLevelPercent() < 80,
        "the meter shows what the site hears");
  check(bubble && bubble->microphoneDeviceText() == QStringLiteral("Sistem varsayılanı"), "device: system default");
  // The bubble is as tall as the page it shows (no empty space below the
  // short Mikrofon page).
  if (bubble) {
    const int micPageHeight = bubble->sizeHint().height();
    bubble->setStackIndex(3);  // the long "Site izinleri" list
    const int permissionsPageHeight = bubble->sizeHint().height();
    check(micPageHeight + 100 < permissionsPageHeight, "the Mikrofon page leaves no empty space");
    bubble->openMicrophonePage();
  }
  if (bubble) bubble->triggerMicrophoneManage();
  auto *settings = window.findChild<SettingsPage *>();
  check(settings && settings->openedSitePermission() == key, "Yönet opens Settings at the microphone sites");

  // Settings adds a site in place, as the never-sleep list does: no dialog.
  if (settings) {
    auto *deniedInput = settings->findChild<QLineEdit *>(QStringLiteral("settings-site-add-input-denied"));
    auto *deniedAdd = settings->findChild<QPushButton *>(QStringLiteral("settings-site-add-btn-denied"));
    auto *allowedInput = settings->findChild<QLineEdit *>(QStringLiteral("settings-site-add-input-allowed"));
    check(deniedInput && deniedAdd && allowedInput, "each list has its own address field and Ekle");
    if (deniedInput && deniedAdd) {
      deniedInput->setText(QStringLiteral("blocked.example"));
      deniedAdd->click();
      check(profileService->deniedOrigins(key).contains(QStringLiteral("https://blocked.example")),
            "Ekle blocks the typed site");
      check(deniedInput->text().isEmpty(), "and clears the field");
      deniedInput->setText(QStringLiteral("not a site"));
      deniedAdd->click();
      check(!deniedInput->text().isEmpty(), "an invalid address stays for correction");
    }
    // Privacy › third-party cookie exceptions: the same in-place field
    // (stored per host by the profile service).
    settings->openPrivacyDetail(QStringLiteral("thirdPartyCookies"));
    auto *cookieInput = settings->findChild<QLineEdit *>(QStringLiteral("settings-cookie-add-input"));
    auto *cookieAdd = settings->findChild<QPushButton *>(QStringLiteral("settings-cookie-add-btn"));
    check(cookieInput && cookieAdd, "the cookie exceptions list has an address field and Ekle");
    if (cookieInput && cookieAdd) {
      cookieInput->setText(QStringLiteral("cookies.example"));
      cookieAdd->click();
      check(profileService->allowedOrigins(QStringLiteral("thirdPartyCookies"))
                .join(QLatin1Char(' ')).contains(QStringLiteral("cookies.example")),
            "Ekle adds the cookie exception");
      check(cookieInput->text().isEmpty(), "and clears the cookie field");
    }
    if (allowedInput) {
      allowedInput->setText(QStringLiteral("https://allowed.example/path"));
      emit allowedInput->returnPressed();
      check(profileService->allowedOrigins(key).contains(QStringLiteral("https://allowed.example")),
            "Enter allows the typed site");
    }
  }
  window.dismissSiteControlsBubble();

  window.setTabActiveMediaForTesting(tab, false, false);
  check(!window.tabStrip()->isTabRecording(tab), "the mark goes when recording stops");
  check(chip && chip->mode() == Mode::Hidden, "the chip goes too");

  // A site that neither records nor has a rule shows no Mikrofon row.
  const int other = window.addNewTab(QUrl(QStringLiteral("https://news.example.com/")));
  check(window.tabStrip()->currentIndex() == other, "the new tab is current");
  window.toggleSiteControlsBubble();
  check(bubble && !bubble->isMicrophoneRowVisible(), "no Mikrofon row for an unrelated site");
  window.dismissSiteControlsBubble();

  // A recording tab in the background shows its mark but not the chip.
  window.setTabActiveMediaForTesting(tab, false, true);
  check(window.tabStrip()->isTabRecording(tab), "background recording keeps the tab mark");
  check(chip && chip->mode() == Mode::Hidden, "the chip follows the current tab only");

  if (failures == 0) std::printf("PASS: microphone indicator in the window\n");
  return failures == 0 ? 0 : 1;
}
