// Camera C1 (docs/plans/2026-12-14-camera-design.md): the tab mark, the
// omnibox chip and the site controls bubble's Kamera row and page, as the
// microphone indicator test does for the Mikrofon row.
// Non-aborting checks only: an abort would latch the health guard.
#include <QAction>
#include <QApplication>
#include <QDateTime>
#include <QImage>
#include <algorithm>
#include <QTemporaryDir>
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
  QTemporaryDir tempDir;
  if (!tempDir.isValid()) return 1;

  WebAudioEffectsController audio;
  BrowserServices services;
  auto profileService = std::make_shared<BrowserProfileService>(tempDir.path(), nullptr);
  services.profileService = profileService.get();
  services.audioEffects = &audio;
  using Mode = OmniboxPermissionChip::Mode;
  const QString origin = QStringLiteral("https://meet.example.com");
  const QString key = QStringLiteral("camera");

  BrowserWindow window(services);
  const int tab = window.addNewTab(QUrl(QStringLiteral("https://meet.example.com/room")));
  auto *chip = window.permissionChipForTesting();
  check(chip && chip->mode() == Mode::Hidden, "no chip while nothing captures");

  // The camera alone: red tab mark, "Kamera kullanılıyor", camera icon.
  window.setTabActiveMediaForTesting(tab, true, false);
  check(window.tabStrip()->isTabRecording(tab), "a camera tab gets the red mark");
  check(chip && chip->mode() == Mode::InUse && chip->text() == QStringLiteral("Kamera kullanılıyor"),
        "chip says the camera is in use");
  check(window.omniboxLeadingAction()->toolTip().contains(QStringLiteral("meet.example.com")),
        "the address bar icon names the site");
  // Camera and microphone together.
  window.setTabActiveMediaForTesting(tab, true, true);
  check(chip && chip->text() == QStringLiteral("Kamera ve mikrofon kullanılıyor"), "chip names both");
  if (chip && chip->text() != QStringLiteral("Kamera ve mikrofon kullanılıyor"))
    std::fprintf(stderr, "  chip text: %s\n", qPrintable(chip->text()));
  // The chip is a light-blue pill: its camera+microphone icon must be drawn
  // dark, as the single-device icons are, or it vanishes into the pill.
  if (chip) {
    const QImage image = chip->icon().pixmap(20, 20).toImage();
    double darkest = 1.0;
    for (int y = 0; y < image.height(); ++y)
      for (int x = 0; x < image.width(); ++x) {
        const QColor c = image.pixelColor(x, y);
        if (c.alpha() > 200) darkest = std::min(darkest, double(c.lightnessF()));
      }
    check(darkest < 0.3, "the camera+microphone chip icon is dark on the light pill");
  }

  // The bubble's Kamera row: switch, subtitle, reset.
  window.grantTabSessionPermission(window.tabInfo(tab).id, origin, key);
  window.toggleSiteControlsBubble();
  auto *bubble = window.siteControlsBubble();
  check(bubble && bubble->isCameraRowVisible(), "the bubble shows a Kamera row");
  check(bubble && bubble->isMicrophoneRowVisible(), "next to the Mikrofon row");
  check(bubble && bubble->cameraSwitchChecked() && bubble->cameraSwitchEnabled(), "switch on and usable");
  check(bubble && bubble->cameraRowSubtitle() == QStringLiteral("Yalnız bu sefer"), "visit grant: this time only");

  if (bubble) bubble->setCameraSwitch(false);
  check(profileService->deniedOrigins(key).contains(origin), "switch off writes a camera Block rule");
  check(!profileService->deniedOrigins(QStringLiteral("microphone")).contains(origin),
        "and leaves the microphone rule alone");
  check(!window.hasTabSessionPermission(window.tabInfo(tab).id, origin, key), "and drops the camera visit grant");
  check(bubble && bubble->cameraRowSubtitle() == QStringLiteral("Engellendi"), "subtitle: blocked");

  if (bubble) bubble->setCameraSwitch(true);
  check(profileService->allowedOrigins(key).contains(origin), "switch on writes Allow");
  check(bubble && bubble->cameraRowSubtitle() == QStringLiteral("Her zaman izin verildi"), "subtitle: always");

  // Camera C2: a timed allow ("24 saat") names its end.
  profileService->addSitePermissionRule(key, origin, true, QDateTime::currentSecsSinceEpoch() + 86400);
  window.dismissSiteControlsBubble();
  window.toggleSiteControlsBubble();
  bubble = window.siteControlsBubble();
  check(bubble && bubble->cameraRowSubtitle().contains(QStringLiteral("tarihine kadar izin verildi")),
        "subtitle: allowed until a date");
  profileService->addSitePermissionRule(key, origin, true);
  window.dismissSiteControlsBubble();
  window.toggleSiteControlsBubble();
  bubble = window.siteControlsBubble();
  check(bubble && bubble->cameraRowSubtitle() == QStringLiteral("Her zaman izin verildi"), "subtitle: always again");

  if (bubble) bubble->triggerCameraReset();
  check(!profileService->allowedOrigins(key).contains(origin) && !profileService->deniedOrigins(key).contains(origin),
        "reset removes the rule");
  check(bubble && bubble->isCameraRowVisible(), "the row stays while the site still captures");

  // The row's › opens the Kamera page.
  if (bubble) bubble->openCameraPage();
  check(bubble && bubble->isCameraPageShown(), "› opens the Kamera page");
  check(bubble && !bubble->cameraAlwaysChecked(), "no rule: 'Her ziyarette izin ver' unticked");
  if (bubble) bubble->setCameraAlways(true);
  check(profileService->allowedOrigins(key).contains(origin), "ticking it writes Allow");
  if (bubble) bubble->setCameraAlways(false);
  check(!profileService->allowedOrigins(key).contains(origin), "unticking removes the rule");
  check(window.hasTabSessionPermission(window.tabInfo(tab).id, origin, key), "and keeps this visit's grant");
  if (bubble) bubble->triggerCameraManage();
  auto *settings = window.findChild<SettingsPage *>();
  check(settings && settings->openedSitePermission() == key, "Yönet opens Settings at the camera sites");
  window.dismissSiteControlsBubble();

  window.setTabActiveMediaForTesting(tab, false, false);
  check(!window.tabStrip()->isTabRecording(tab), "the mark goes when capture stops");
  check(chip && chip->mode() == Mode::Hidden, "the chip goes too");

  // A site that neither captures nor has a rule shows no Kamera row.
  window.addNewTab(QUrl(QStringLiteral("https://news.example.com/")));
  window.toggleSiteControlsBubble();
  check(bubble && !bubble->isCameraRowVisible(), "no Kamera row for an unrelated site");
  window.dismissSiteControlsBubble();

  if (failures == 0) std::printf("PASS: camera indicator in the window\n");
  return failures == 0 ? 0 : 1;
}
