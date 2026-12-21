#pragma once

#include <QObject>
#include <QPointer>
#include <QVector>
#include <functional>
#include "browser_layout.h"
#include "browser_side_panel.h"
#include "side_panel_icon_strip.h"
#include "engine/engine_view.h"

namespace dalinira::layout {
class BrowserLayoutController;

// The window publishes snapshots; this controller projects them into the panel.
// It neither owns tabs nor selects/navigates them, and never presents Gecko.
class BrowserSidePanelController : public QObject {
  Q_OBJECT
 public:
  struct TabState {
    SidePanelTabInfo info;
    QPointer<engine::EngineView> view;
    QUrl quickAccessUrl;
  };
  struct PageState {
    quint64 tabId = 0;
    QPointer<engine::EngineView> view;
    bool newTab = false;
    bool loading = false;
  };
  using BackgroundPath = std::function<QString()>;
  using GalleryPath = std::function<QString(const QString &imageId)>;

  BrowserSidePanelController(BrowserSidePanel *panel, BrowserLayoutController *layout,
                             BackgroundPath backgroundPath = {}, QObject *parent = nullptr);
  void setGalleryPathProvider(GalleryPath provider) { galleryPath_ = std::move(provider); }
  static BrowserLayoutMode initialLayoutMode();
  static BrowserLayoutMode preferredDockedMode();
  void applyLayoutMode(BrowserLayoutMode mode, bool animated);
  void setTabs(const QVector<TabState> &tabs, int activeIndex);
  void setTabs(const QVector<TabState> &tabs, int activeIndex, const QVector<SidePanelQuickAccessItem> &items,
               const QVector<SidePanelGroupInfo> &groups = {});
  void setQuickAccessIcon(const QUrl &url, const QIcon &icon);
  // The icon strip shows the same tabs as the panel (see iconStripItems).
  void setIconStrip(SidePanelIconStrip *strip);
  void setActivePage(const PageState &page);
  void refreshBackdrop();

 private:
  void updateBackdrop();
  NewTabBackdrop resolveNativeNewTabBackdrop() const;
  void updateTabProjection();
  bool canShowBackdrop() const;
  QPointer<BrowserSidePanel> panel_;
  QPointer<SidePanelIconStrip> strip_;
  QPointer<BrowserLayoutController> layout_;
  BackgroundPath backgroundPath_;
  GalleryPath galleryPath_;
  PageState page_;
  quint64 pageRevision_ = 0;
  bool backdropQueued_ = false;
  QVector<TabState> tabs_;
  QVector<SidePanelQuickAccessItem> quickAccess_;
  QVector<SidePanelGroupInfo> groups_;
  int activeIndex_ = -1;
};
}  // namespace dalinira::layout
