#pragma once

#include <QObject>
#include <QList>
#include <QPointer>
#include <utility>

class QWidget;
class QLineEdit;
class QToolButton;

namespace dalinira::layout {
class BrowserSidePanel;
class BrowserLayoutController;

// Moves the same navigation widgets between the classic toolbar, the optional
// single-row compact top bar (Classic layout), and the side panel.
// Owns placement/sizing state only; navigation actions remain window actions.
class NavigationControlsController : public QObject {
  Q_OBJECT
 public:
  enum class Placement {
    ClassicToolbar,
    CompactTopBar,
    SidePanel,
  };

  struct Controls {
    QWidget *navigationBar = nullptr;
    QWidget *topBar = nullptr;
    QWidget *tabStrip = nullptr;
    QLineEdit *address = nullptr;
    QToolButton *back = nullptr;
    QToolButton *forward = nullptr;
    QToolButton *reload = nullptr;
    QToolButton *bookmark = nullptr;
    QToolButton *menu = nullptr;
    QToolButton *minimize = nullptr;
    QToolButton *maximize = nullptr;
    QToolButton *close = nullptr;
    // The box holding minimize/maximize/close: the last item of the top bar
    // in the classic layout, of the layout controller's window controls strip
    // (revealed from the window's top edge) in the side layouts.
    QWidget *captions = nullptr;
  };

  NavigationControlsController(Controls controls, BrowserSidePanel *panel,
                               BrowserLayoutController *layout, QObject *parent = nullptr);
  void setPlacement(Placement placement, bool fullScreen = false);
  Placement placement() const { return placement_; }
  void setInSidePanel(bool inSidePanel, bool fullScreen = false);
  bool inSidePanel() const { return placement_ == Placement::SidePanel; }
  void setCompactTopBar(bool compact, bool fullScreen = false);
  bool inCompactTopBar() const { return placement_ == Placement::CompactTopBar; }

  QWidget *compactSplitterHandle() const { return compactHandle_; }
  int preferredCompactAddressWidth() const { return preferredCompactAddressWidth_; }
  void setPreferredCompactAddressWidth(int width, bool persist = true);
  void updateCompactAddressWidth();

 protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

 private:
  void enterSidePanel();
  void leaveSidePanel(bool showNavBar);
  void enterCompactTopBar();
  void leaveCompactTopBar(bool showNavBar);
  std::pair<int, int> compactAddressWidthBounds(int *availableOut = nullptr) const;
  void applyDraggedAddressWidth(int requestedWidth);
  void persistCompactAddressWidth();

  Controls controls_;
  BrowserSidePanel *sidePanel_ = nullptr;
  BrowserLayoutController *layoutController_ = nullptr;
  Placement placement_ = Placement::ClassicToolbar;
  QList<QWidget *> featureControls_;
  QPointer<QWidget> compactHandle_;
  int preferredCompactAddressWidth_ = 0;  // 0: half the free room
  bool updatingCompactWidth_ = false;
};
}  // namespace dalinira::layout
