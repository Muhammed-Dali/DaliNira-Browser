// The omnibox's Chrome-style microphone chip
// (docs/plans/2026-12-14-microphone-indicator-design.md, Revision 2).
#include <QApplication>
#include <QIcon>
#include <cstdio>

#include "core/omnibox_permission_chip.h"

namespace {
int failures = 0;
void check(bool ok, const char *name) {
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL %s\n", name);
  }
}
}  // namespace

int main(int argc, char **argv) {
  qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
  QApplication app(argc, argv);
  using Mode = OmniboxPermissionChip::Mode;
  QWidget host;
  OmniboxPermissionChip chip(&host);
  const QString asking = QStringLiteral("Mikrofon kullanılsın mı?");
  const QString inUse = QStringLiteral("Mikrofon kullanılıyor");

  check(chip.isHidden() && chip.mode() == Mode::Hidden, "hidden at start");
  check(OmniboxPermissionChip::kAnimationMs == 200 && OmniboxPermissionChip::kHoldMs == 4000, "timings");

  chip.setMode(Mode::Asking, QIcon(), asking);
  check(!chip.isHidden() && chip.text() == asking, "asking shows the question");
  chip.finishAnimationForTest();
  check(chip.reveal() == 1.0 && !chip.holding(), "asking stays open");
  const int openWidth = chip.width();

  chip.setMode(Mode::InUse, QIcon(), inUse);
  check(chip.text() == inUse && chip.holding(), "granted: in use, held open");
  chip.finishAnimationForTest();
  check(chip.reveal() == 1.0, "in use opens fully");
  const int fullWidth = chip.width();
  chip.fireHoldForTest();
  check(OmniboxPermissionChip::kCollapseMs >= 300, "collapsing is slow enough to see");
  chip.advanceAnimationForTest(OmniboxPermissionChip::kCollapseMs / 2);
  check(!chip.isHidden() && chip.width() < fullWidth && chip.width() > 30, "half way it is still sliding left");
  check(chip.textOpacity() == 1.0, "the text slides away instead of fading out at once");
  chip.finishAnimationForTest();
  check(!chip.isHidden() && chip.reveal() == 0.0 && chip.width() == chip.height() + 2, "after the hold it stays as a blue microphone circle (Chrome)");
  check(chip.mode() == Mode::InUse, "still in use after collapsing");

  chip.setMode(Mode::InUse, QIcon(), inUse);
  check(!chip.isHidden() && chip.reveal() == 0.0 && !chip.holding(), "in use again: no second animation");

  // Camera C1: a second device joining (camera, then camera + microphone)
  // changes what is in use, so the chip names it and opens again.
  const QString both = QStringLiteral("Kamera ve mikrofon kullanılıyor");
  chip.setMode(Mode::InUse, QIcon(), both);
  check(chip.text() == both && chip.holding(), "a new device in use: new text, opens again");
  chip.finishAnimationForTest();
  chip.fireHoldForTest();
  chip.finishAnimationForTest();
  chip.setMode(Mode::InUse, QIcon(), both);
  check(chip.reveal() == 0.0 && !chip.holding(), "the same devices again: no second animation");

  chip.setMode(Mode::Hidden, QIcon(), QString());
  chip.setMode(Mode::InUse, QIcon(), inUse);
  check(!chip.isHidden() && chip.holding(), "a new recording animates again");
  check(chip.width() < openWidth, "it starts narrow and grows");
  chip.finishAnimationForTest();
  check(chip.width() >= openWidth - 40, "fully open it shows the text");

  chip.setMode(Mode::Asking, QIcon(), asking);
  chip.finishAnimationForTest();
  chip.setMode(Mode::Hidden, QIcon(), QString());
  chip.finishAnimationForTest();
  check(chip.isHidden() && !chip.holding(), "a dismissed prompt hides the chip");

  if (failures == 0) std::printf("PASS: omnibox permission chip\n");
  return failures == 0 ? 0 : 1;
}
