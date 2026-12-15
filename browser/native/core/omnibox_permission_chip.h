#pragma once

#include <QToolButton>

class QTimer;
class QVariantAnimation;

// Chrome-style chip at the omnibox's left edge
// (docs/plans/2026-12-14-microphone-indicator-design.md, Revision 2):
// "Mikrofon kullanılsın mı?" stays open while a prompt waits; "Mikrofon
// kullanılıyor" opens when recording starts, holds, then collapses to the
// omnibox's plain microphone icon.
class OmniboxPermissionChip : public QToolButton {
  Q_OBJECT

 public:
  enum class Mode { Hidden, Asking, InUse };
  static constexpr int kAnimationMs = 200;
  static constexpr int kHoldMs = 4000;
  static constexpr int kCollapseMs = 350;

  explicit OmniboxPermissionChip(QWidget *parent = nullptr);

  void setMode(Mode mode, const QIcon &icon, const QString &text);
  Mode mode() const { return mode_; }
  qreal reveal() const { return reveal_; }  // 0 = icon only, 1 = full text
  bool holding() const;

  void finishAnimationForTest();
  void advanceAnimationForTest(int ms);
  qreal textOpacity() const;
  void fireHoldForTest();

 signals:
  // The chip's width changed: the omnibox moves its text out of the way.
  void widthChanged(int width);

 protected:
  void paintEvent(QPaintEvent *event) override;

 private:
  void animateTo(qreal target);
  void applyReveal(qreal reveal);
  int fullWidth() const;

  Mode mode_ = Mode::Hidden;
  qreal reveal_ = 0.0;
  qreal target_ = 0.0;  // where the running animation ends
  QVariantAnimation *animation_ = nullptr;
  QTimer *hold_ = nullptr;
};
