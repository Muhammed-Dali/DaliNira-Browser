#pragma once

// Native UI fixture: records navigation and emits view signals without a
// browser runtime, page scripts, network requests or a personal profile.
#include "engine/engine_backend.h"
#include "engine/engine_profile.h"
#include "engine/engine_view.h"
#include <QSet>
#include <memory>
#include <utility>

namespace dalinira::test {
class RecordingView final : public engine::EngineView {
 public:
  explicit RecordingView(QWidget *parent = nullptr) : EngineView(parent) {}
  QUrl url() const override { return url_; }
  void load(const QUrl &url) override {
    navigations.append(url);
    url_ = url;
    emit urlChanged(url);
  }
  bool isLoading() const override { return loading; }
  void setContainerId(int id) override { container_ = id; }
  int containerId() const override { return container_; }
  bool hasMediaInUse() const override { return mediaInUse; }
  bool hasLeaveWarning() const override { return leaveWarning; }
  bool hasOpenDialog() const override { return dialogOpen_; }
  void setOpenDialog(bool open) {
    dialogOpen_ = open;
    emit dialogStateChanged(open);
  }
  bool requiresKnownUnsavedInputForDiscard() const override { return true; }
  void checkUnsavedInput(std::function<void(std::optional<bool>)> callback) override {
    ++inputChecks;
    if (holdInputAnswers) heldInputAnswers.append(std::move(callback));
    else callback(unsavedInput);
  }
  void answerInputChecks() {
    for (const auto &answer : std::exchange(heldInputAnswers, {})) answer(unsavedInput);
  }
  TabLifecycleState lifecycleState() const override { return lifecycle_; }
  bool supportsLifecycleState(TabLifecycleState state) const override {
    return canSleep || state == TabLifecycleState::Active;
  }
  bool setLifecycleState(TabLifecycleState state) override {
    if (!supportsLifecycleState(state)) return false;
    if (state == lifecycle_) return true;
    lifecycle_ = state;
    emit lifecycleStateChanged(state);
    return true;
  }
  void requestClose(std::function<void(bool)> done) override { done(allowClose); }
  QList<QUrl> navigations;
  bool loading = false;
  bool mediaInUse = false;
  bool leaveWarning = false;
  bool allowClose = true;
  std::optional<bool> unsavedInput = false;
  int inputChecks = 0;
  bool holdInputAnswers = false;
  QList<std::function<void(std::optional<bool>)>> heldInputAnswers;
  bool canSleep = false;
 private:
  TabLifecycleState lifecycle_ = TabLifecycleState::Active;
  bool dialogOpen_ = false;
  int container_ = 0;
  QUrl url_;
};

class RecordingBackend final : public engine::EngineBackend {
 public:
  RecordingBackend() : profile_(engine::EngineType::Gecko, QString{}) {}
  engine::EngineType engineType() const override { return engine::EngineType::Gecko; }
  QString name() const override { return QStringLiteral("Recording UI fixture"); }
  QString layoutEngine() const override { return QStringLiteral("No runtime"); }
  QString jsEngine() const override { return QStringLiteral("No runtime"); }
  bool supportsCapability(engine::EngineCapability capability) const override {
    return capabilities.contains(capability);
  }
  bool initialize(const engine::EngineStorageManager &) override { return true; }
  engine::EngineView *createView(QWidget *parent = nullptr) override {
    if (viewsLeft == 0) return nullptr;
    if (viewsLeft > 0) --viewsLeft;
    return new RecordingView(parent);
  }
  engine::EngineProfile *profile() const override { return &profile_; }
  int viewsLeft = -1;  // how many more views it creates; -1: any number
  QSet<engine::EngineCapability> capabilities{engine::EngineCapability::Navigation,
                                            engine::EngineCapability::PrivateProfile};
 private:
  mutable engine::EngineProfile profile_;
};

class ScopedRecordingBackend {
 public:
  ScopedRecordingBackend() {
    engine::EngineBackend::registerBackend(engine::EngineType::Gecko, std::make_unique<RecordingBackend>());
    engine::EngineBackend::setSelectedEngineType(engine::EngineType::Gecko);
  }
  ~ScopedRecordingBackend() { engine::EngineBackend::shutdown(); }
  ScopedRecordingBackend(const ScopedRecordingBackend &) = delete;
  ScopedRecordingBackend &operator=(const ScopedRecordingBackend &) = delete;
};
}  // namespace dalinira::test
