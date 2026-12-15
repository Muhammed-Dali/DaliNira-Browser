// Camera C2: DaliNira's camera / microphone permission prompt with preview,
// device choice, level bar and "Kararımı hatırla". Fake frame and level
// sources record every start/stop. Non-aborting checks.
#include <QApplication>
#include <QImage>
#include <QKeyEvent>
#include <QStringList>

#include <iostream>

#include "audio/microphone_level_probe.h"
#include "core/media_permission_prompt_bubble.h"
#include "media/camera_preview_source.h"

namespace {
int failures = 0;
void check(bool ok, const char *what) {
  if (!ok) {
    ++failures;
    std::cout << "FAIL " << what << std::endl;
  }
}

QStringList calls;

class FakeFrames final : public CameraFrameSource {
 public:
  void start(const QString &name) override {
    calls << QStringLiteral("frames:start:") + name;
    on_ = true;
  }
  void stop() override {
    calls << QStringLiteral("frames:stop");
    on_ = false;
  }
  bool running() const override { return on_; }
  void frame() {
    QImage image(32, 18, QImage::Format_RGB32);
    image.fill(Qt::green);
    emit frameReady(image);
  }
  void fail() { emit failed(); }

 private:
  bool on_ = false;
};

class FakeLevels final : public MicrophoneLevelSource {
 public:
  void start(const QString &name) override { calls << QStringLiteral("levels:start:") + name; }
  void stop() override { calls << QStringLiteral("levels:stop"); }
  void level(float db) { emit levelChanged(db); }
};

MediaPromptRequest both() {
  MediaPromptRequest r;
  r.origin = QUrl(QStringLiteral("https://meet.example"));
  r.camera = r.microphone = true;
  r.cameras = {QStringLiteral("C1"), QStringLiteral("C2")};
  r.microphones = {QStringLiteral("M1"), QStringLiteral("M2")};
  r.preferredCamera = QStringLiteral("C2");
  r.preferredMicrophone = QStringLiteral("M9");
  return r;
}
}  // namespace

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  FakeFrames frames;
  FakeLevels levels;

  // Camera + microphone.
  {
    MediaPermissionPromptBubble prompt;
    prompt.setSources(&frames, &levels);
    calls.clear();
    prompt.setup(both());
    check(prompt.previewAreaVisible() && prompt.cameraRowVisible() && prompt.microphoneRowVisible(), "both rows shown");
    check(prompt.selectedCamera() == QLatin1String("C2"), "remembered camera preselected");
    check(prompt.selectedMicrophone() == QLatin1String("M1"), "missing remembered microphone: the first");
    check(prompt.titleText().contains(QStringLiteral("kameranızı ve mikrofonunuzu")), "title names both");
    check(!calls.join(' ').contains(QStringLiteral("frames:start")), "no preview before the click");
    check(calls.contains(QStringLiteral("levels:start:M1")), "meter on the selected microphone");
    check(prompt.rememberOptionCount() == 4, "four remember options");

    // Preview on demand.
    prompt.togglePreviewForTest();
    check(calls.contains(QStringLiteral("frames:start:C2")) && prompt.previewShown(), "preview starts on click");
    check(!prompt.previewHasImage(), "no picture before a frame");
    frames.frame();
    check(prompt.previewHasImage(), "frame shown");
    calls.clear();
    prompt.selectCameraForTest(0);
    check(calls == QStringList({"frames:stop", "frames:start:C1"}), "camera change restarts the preview");
    calls.clear();
    prompt.togglePreviewForTest();
    check(calls == QStringList({"frames:stop"}) && !prompt.previewShown(), "preview hides");
    prompt.togglePreviewForTest();
    frames.fail();
    check(prompt.previewMessage() == QStringLiteral("Kamera kullanılamıyor") && !prompt.previewHasImage(),
          "busy camera message");

    // Microphone change and level.
    calls.clear();
    prompt.selectMicrophoneForTest(1);
    check(calls == QStringList({"levels:stop", "levels:start:M2"}), "microphone change restarts the meter");
    levels.level(-12.0f);
    check(prompt.levelDb() == -12.0f, "level shown");

    // Allow, a week: devices stop before the decision.
    MediaPromptResult result;
    bool decided = false;
    QObject::connect(&prompt, &MediaPermissionPromptBubble::decided, [&](const MediaPromptResult &r) {
      calls << QStringLiteral("decided");
      result = r;
      decided = true;
    });
    calls.clear();
    prompt.setRememberForTest(RememberDuration::Week);
    prompt.clickAllowForTest();
    const int decidedAt = int(calls.indexOf(QStringLiteral("decided")));
    check(decided && result.allow && result.remember == RememberDuration::Week && result.camera == QLatin1String("C1") &&
              result.microphone == QLatin1String("M2"),
          "allow result");
    check(decidedAt > 0 && calls.indexOf(QStringLiteral("frames:stop")) >= 0 &&
              calls.indexOf(QStringLiteral("frames:stop")) < decidedAt &&
              calls.indexOf(QStringLiteral("levels:stop")) >= 0 && calls.indexOf(QStringLiteral("levels:stop")) < decidedAt,
          "camera and meter stop before the allow");
    check(!frames.running(), "camera released");
  }
  // Block with a duration.
  {
    MediaPermissionPromptBubble prompt;
    prompt.setSources(&frames, &levels);
    prompt.setup(both());
    MediaPromptResult result;
    result.allow = true;
    QObject::connect(&prompt, &MediaPermissionPromptBubble::decided, [&](const MediaPromptResult &r) { result = r; });
    prompt.setRememberForTest(RememberDuration::Day);
    prompt.clickBlockForTest();
    check(!result.allow && result.remember == RememberDuration::Day, "block result");
  }
  // Esc dismisses and stops both sources.
  {
    MediaPermissionPromptBubble prompt;
    prompt.setSources(&frames, &levels);
    prompt.setup(both());
    prompt.togglePreviewForTest();
    bool dismissed = false;
    QObject::connect(&prompt, &MediaPermissionPromptBubble::dismissed, [&] { dismissed = true; });
    calls.clear();
    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&prompt, &esc);
    check(dismissed && calls.contains(QStringLiteral("frames:stop")) && calls.contains(QStringLiteral("levels:stop")),
          "Esc dismisses and stops");
  }
  // Private window: one duration.
  {
    MediaPermissionPromptBubble prompt;
    prompt.setSources(&frames, &levels);
    MediaPromptRequest r = both();
    r.allowPersistent = false;
    prompt.setup(r);
    check(prompt.rememberOptionCount() == 1, "private: until closed only");
  }
  // Camera only / microphone only.
  {
    MediaPermissionPromptBubble prompt;
    prompt.setSources(&frames, &levels);
    MediaPromptRequest r = both();
    r.microphone = false;
    r.microphones.clear();
    calls.clear();
    prompt.setup(r);
    check(prompt.cameraRowVisible() && !prompt.microphoneRowVisible() && prompt.previewAreaVisible(), "camera only rows");
    check(!calls.join(' ').contains(QStringLiteral("levels:start")), "camera only: no meter");
    check(prompt.titleText().contains(QStringLiteral("kameranızı kullanmak")), "camera only title");

    r = both();
    r.camera = false;
    r.cameras.clear();
    calls.clear();
    prompt.setup(r);
    check(!prompt.cameraRowVisible() && prompt.microphoneRowVisible() && !prompt.previewAreaVisible(),
          "microphone only rows");
    prompt.togglePreviewForTest();
    check(!calls.join(' ').contains(QStringLiteral("frames:start")), "microphone only: no preview");
    check(prompt.titleText().contains(QStringLiteral("mikrofonunuzu kullanmak")), "microphone only title");
  }
  // A request without names: the default device, nothing chosen.
  {
    MediaPermissionPromptBubble prompt;
    prompt.setSources(&frames, &levels);
    MediaPromptRequest r = both();
    r.cameras.clear();
    r.microphones.clear();
    prompt.setup(r);
    check(prompt.selectedCamera().isEmpty() && prompt.selectedMicrophone().isEmpty(), "no names: empty selection");
    check(prompt.cameraRowVisible() && prompt.microphoneRowVisible(), "no names: rows still shown");
  }
  // Re-setup while a preview runs stops the old devices.
  {
    MediaPermissionPromptBubble prompt;
    prompt.setSources(&frames, &levels);
    prompt.setup(both());
    prompt.togglePreviewForTest();
    calls.clear();
    prompt.stopDevices();
    check(calls.contains(QStringLiteral("frames:stop")) && calls.contains(QStringLiteral("levels:stop")) &&
              !prompt.previewShown(),
          "stopDevices stops both");
  }

  if (failures) return 1;
  std::cout << "PASS media permission prompt: preview on demand, device choice, meter, remember durations, "
               "single-kind layouts, devices stop before the answer"
            << std::endl;
  return 0;
}
