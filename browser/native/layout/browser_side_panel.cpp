#include "browser_side_panel.h"
#include "browser_layout.h"
#include "browser_layout_controller.h"
#include "theme_art.h"
#include "theme_catalog.h"
#include "core/browser_icons.h"
#include "core/browser_ui_metrics.h"
#include "desktop_tabs/tab_appearance.h"
#include "i18n/i18n.h"
#include "i18n/language_manager.h"

using dalinira::i18n::I18n;

#include <QHBoxLayout>
#include <QGridLayout>
#include <QVBoxLayout>
#include <QLabel>
#include <QListWidget>
// quickAccessMenuAboutToShow(QUrl, QMenu *): moc needs the complete type
// (older Qt 6 releases do not pull it in through other headers).
#include <QMenu>
#include <QToolButton>
#include <QStyle>
#include <QApplication>
#include <QCursor>
#include <QMouseEvent>
#include <QImageReader>
#include <QPainter>
#include <QRegularExpression>
#include <QtMath>
#include <cmath>
#include <QPainterPath>
#include <QResizeEvent>
#include <QRegion>
#include <QPointer>
#include <QTimer>
#include <functional>
#include <utility>


namespace {

// A CSS colour as getComputedStyle reports it: rgb()/rgba() or #hex.
QColor cssColor(const QString &text) {
  static const QRegularExpression rgb(QStringLiteral(R"(rgba?\(\s*([\d.]+)[ ,]+([\d.]+)[ ,]+([\d.]+)(?:[ ,/]+([\d.]+%?))?\s*\))"));
  const auto match = rgb.match(text.trimmed());
  if (match.hasMatch()) {
    QColor color(qRound(match.captured(1).toDouble()), qRound(match.captured(2).toDouble()),
                 qRound(match.captured(3).toDouble()));
    if (!match.captured(4).isEmpty()) {
      const QString alpha = match.captured(4);
      color.setAlphaF(alpha.endsWith(QLatin1Char('%')) ? alpha.chopped(1).toDouble() / 100.0 : alpha.toDouble());
    }
    return color;
  }
  return QColor(text.trimmed());
}

// Splits "a, b(c, d), e" at top-level commas.
QStringList topLevelParts(const QString &text) {
  QStringList parts;
  int depth = 0;
  int start = 0;
  for (int i = 0; i < text.size(); ++i) {
    if (text[i] == QLatin1Char('(')) ++depth;
    else if (text[i] == QLatin1Char(')')) --depth;
    else if (text[i] == QLatin1Char(',') && depth == 0) {
      parts << text.mid(start, i - start).trimmed();
      start = i + 1;
    }
  }
  parts << text.mid(start).trimmed();
  return parts;
}

// A CSS linear-gradient() laid out over `box` exactly as the page lays it out
// over its viewport (angle, gradient-line length, colour stops); outside the
// box it pads, so the panel continues the page's edge colour.
bool cssLinearGradient(const QString &css, const QRectF &box, QLinearGradient *gradient) {
  const int open = css.indexOf(QLatin1String("linear-gradient("));
  if (open < 0 || !css.endsWith(QLatin1Char(')'))) return false;
  QStringList parts = topLevelParts(css.mid(open + 16, css.size() - open - 17));
  qreal angle = 180.0;
  if (!parts.isEmpty()) {
    const QString first = parts.first();
    static const QRegularExpression deg(QStringLiteral(R"(^(-?[\d.]+)deg$)"));
    const auto match = deg.match(first);
    if (match.hasMatch()) {
      angle = match.captured(1).toDouble();
      parts.removeFirst();
    } else if (first.startsWith(QLatin1String("to "))) {
      const bool top = first.contains(QLatin1String("top")), bottom = first.contains(QLatin1String("bottom"));
      const bool left = first.contains(QLatin1String("left")), right = first.contains(QLatin1String("right"));
      angle = top ? (left ? 315 : right ? 45 : 0) : bottom ? (left ? 225 : right ? 135 : 180) : left ? 270 : 90;
      parts.removeFirst();
    }
  }
  if (parts.size() < 2) return false;
  QVector<QPair<qreal, QColor>> stops;
  static const QRegularExpression position(QStringLiteral(R"(\s([\d.]+)%$)"));
  for (const QString &part : std::as_const(parts)) {
    const auto match = position.match(part);
    const QColor color = cssColor(match.hasMatch() ? part.left(match.capturedStart()) : part);
    if (!color.isValid()) return false;
    stops.append({match.hasMatch() ? match.captured(1).toDouble() / 100.0 : -1.0, color});
  }
  if (stops.first().first < 0) stops.first().first = 0;
  if (stops.last().first < 0) stops.last().first = 1;
  for (int i = 1; i < stops.size() - 1; ++i) {  // unpositioned stops share the gap evenly
    if (stops[i].first >= 0) continue;
    int next = i;
    while (stops[next].first < 0) ++next;
    const qreal from = stops[i - 1].first, to = stops[next].first;
    for (int k = i; k < next; ++k) stops[k].first = from + (to - from) * (k - i + 1) / (next - i + 1);
  }
  const qreal radians = qDegreesToRadians(angle);
  const QPointF direction(std::sin(radians), -std::cos(radians));
  const qreal length = std::abs(box.width() * std::sin(radians)) + std::abs(box.height() * std::cos(radians));
  const QPointF centre = box.center();
  *gradient = QLinearGradient(centre - direction * length / 2, centre + direction * length / 2);
  gradient->setSpread(QGradient::PadSpread);
  for (const auto &stop : std::as_const(stops)) gradient->setColorAt(qBound(0.0, stop.first, 1.0), stop.second);
  return true;
}

}  // namespace

namespace dalinira::layout {

class SidePanelTabList final : public QListWidget {
 public:
  explicit SidePanelTabList(BrowserSidePanel *owner) : QListWidget(owner), owner_(owner) {
    // QDrag starts a nested native drag loop. That loop changes the X11 focus
    // while the Gecko host window is embedded and can leave the embedded
    // page with a stale focus window. Keep this drag entirely in Qt mouse events;
    // the actual tab/window transfer happens only after mouse release.
    setAcceptDrops(false);
    setDragEnabled(false);
    setDropIndicatorShown(false);
    setDragDropMode(QAbstractItemView::NoDragDrop);
  }

  std::function<void(int, int)> reorder;
  std::function<void(int)> closeRow;
  std::function<void(bool)> dragActive;
  std::function<void(int, QPoint)> dragMove;
  std::function<void(int, QPoint)> detach;
  std::function<void(BrowserSidePanel *, int, int)> transfer;
  // A row released outside the list: true when the panel took the drop.
  std::function<bool(int, QPoint)> dropInPanel;
  // A row released outside the panel: true when the window took or suppressed it.
  std::function<bool(int, QPoint)> dropOutside;
  // Rows and their widgets get valid geometry now, not at the next event loop turn.
  void settleLayout() { doItemsLayout(); }

 protected:
  void mousePressEvent(QMouseEvent *event) override {
    // Middle-click closes a tab, as on the horizontal tab strip.
    if (event->button() == Qt::MiddleButton) {
      const int row = indexAt(event->position().toPoint()).row();
      if (row >= 0 && closeRow) closeRow(row);
      event->accept();
      return;
    }
    // A right-click only opens the tab's menu (customContextMenuRequested):
    // it never selects, so it never switches to that tab (Chrome, Vivaldi).
    if (event->button() == Qt::RightButton) {
      event->accept();
      return;
    }
    if (event->button() == Qt::LeftButton) {
      pressedRow_ = indexAt(event->position().toPoint()).row();
      // A folder header (UserRole + 2 == "group") is not a tab: no drag.
      if (pressedRow_ >= 0 && item(pressedRow_)->data(Qt::UserRole + 2).toString() == QLatin1String("group"))
        pressedRow_ = -1;
      pressGlobal_ = event->globalPosition().toPoint();
      if (pressedRow_ >= 0) {
        // Defer tab selection until release so dragging a background tab onto
        // the page area keeps the current page visible and splits with it.
        // The list still takes keyboard focus now, as a normal click would.
        setFocus(Qt::MouseFocusReason);
        event->accept();
        return;
      }
    }
    QListWidget::mousePressEvent(event);
  }

  void mouseMoveEvent(QMouseEvent *event) override {
    if (pressedRow_ < 0 || !(event->buttons() & Qt::LeftButton)) {
      cancelManualDrag();
      QListWidget::mouseMoveEvent(event);
      return;
    }

    const QPoint globalPosition = event->globalPosition().toPoint();
    if (!manualDragging_) {
      if ((globalPosition - pressGlobal_).manhattanLength() <
          QApplication::startDragDistance()) {
        return;
      }
      manualDragging_ = true;
      setCursor(Qt::ClosedHandCursor);
      showDragPreview();
      if (dragActive) dragActive(true);
    }

    if (dragPreview_)
      dragPreview_->move(globalPosition + QPoint(14, 14));
    if (dragMove) dragMove(pressedRow_, globalPosition);
    event->accept();
  }

  void mouseReleaseEvent(QMouseEvent *event) override {
    if (event->button() == Qt::RightButton) {
      event->accept();
      return;
    }
    if (event->button() != Qt::LeftButton || !manualDragging_) {
      const int clickedRow = (event->button() == Qt::LeftButton && !manualDragging_) ? pressedRow_ : -1;
      cancelManualDrag();
      if (clickedRow >= 0 && clickedRow < count()) {
        // Released anywhere on the list (it may slip onto the next row, under
        // the drag distance): the pressed tab. Released off the list: nothing.
        if (viewport()->rect().contains(event->position().toPoint())) setCurrentRow(clickedRow);
        event->accept();
        return;
      }
      QListWidget::mouseReleaseEvent(event);
      return;
    }

    const int sourceRow = pressedRow_;
    const QPoint globalPosition = event->globalPosition().toPoint();
    SidePanelTabList *targetList = listAt(globalPosition);
    const QPointer<BrowserSidePanel> sourceOwner(owner_);
    const auto reorderCallback = reorder;
    const auto detachCallback = detach;
    const auto transferCallback = targetList ? targetList->transfer
                                             : std::function<void(BrowserSidePanel *, int, int)>();
    int targetRow = -1;
    if (targetList) {
      const QModelIndex targetIndex = targetList->indexAt(
          targetList->viewport()->mapFromGlobal(globalPosition));
      targetRow = targetIndex.isValid() ? targetIndex.row() : targetList->count();
    }

    cancelManualDrag();
    event->accept();

    // Run mutations after the release event has completely unwound. In
    // particular this prevents reparenting an embedded page surface from an
    // active mouse/native-event callback.
    if (targetList == this) {
      // count(): past the last row (the owner decides what that means).
      const int boundedTarget = qBound(0, targetRow, count());
      if (sourceRow != boundedTarget && reorderCallback) {
        QTimer::singleShot(0, sourceOwner, [sourceOwner, reorderCallback, sourceRow, boundedTarget] {
          if (sourceOwner) reorderCallback(sourceRow, boundedTarget);
        });
      }
      return;
    }
    if (targetList && transferCallback) {
      const int boundedTarget = qBound(0, targetRow, targetList->count());
      QTimer::singleShot(0, targetList,
                         [sourceOwner, transferCallback, sourceRow, boundedTarget] {
        if (sourceOwner) transferCallback(sourceOwner, sourceRow, boundedTarget);
      });
      return;
    }

    // Elsewhere in the panel (the pinned grid) before a detach is considered.
    if (dropInPanel && dropInPanel(sourceRow, globalPosition)) return;
    // The window's page area (split/tile drop in side-panel mode) takes
    // precedence over detaching into a new window.
    if (dropOutside && dropOutside(sourceRow, globalPosition)) return;
    const QRect safeRect(viewport()->mapToGlobal(QPoint(0, 0)) - QPoint(24, 24),
                         viewport()->size() + QSize(48, 48));
    if (!safeRect.contains(globalPosition) && detachCallback) {
      QTimer::singleShot(0, sourceOwner,
                         [sourceOwner, detachCallback, sourceRow, globalPosition] {
        if (sourceOwner) detachCallback(sourceRow, globalPosition);
      });
    }
  }

 private:
  static SidePanelTabList *listAt(const QPoint &globalPosition) {
    QWidget *candidate = QApplication::widgetAt(globalPosition);
    while (candidate) {
      if (auto *list = dynamic_cast<SidePanelTabList *>(candidate)) return list;
      candidate = candidate->parentWidget();
    }
    return nullptr;
  }

  void showDragPreview() {
    QListWidgetItem *draggedItem =
        pressedRow_ >= 0 && pressedRow_ < count() ? item(pressedRow_) : nullptr;
    QWidget *row = draggedItem ? itemWidget(draggedItem) : nullptr;
    if (!row) return;
    auto *preview = new QLabel(nullptr, Qt::ToolTip | Qt::FramelessWindowHint |
                                           Qt::BypassWindowManagerHint);
    preview->setAttribute(Qt::WA_ShowWithoutActivating);
    preview->setAttribute(Qt::WA_TransparentForMouseEvents);
    preview->setPixmap(row->grab());
    preview->setFixedSize(row->size());
    preview->setWindowOpacity(0.90);
    preview->move(QCursor::pos() + QPoint(14, 14));
    preview->show();
    dragPreview_ = preview;
  }

  void cancelManualDrag() {
    if (manualDragging_) {
      unsetCursor();
      if (dragActive) dragActive(false);
    }
    manualDragging_ = false;
    pressedRow_ = -1;
    if (dragPreview_) dragPreview_->deleteLater();
    dragPreview_.clear();
  }

  BrowserSidePanel *owner_ = nullptr;
  int pressedRow_ = -1;
  bool manualDragging_ = false;
  QPoint pressGlobal_;
  QPointer<QLabel> dragPreview_;
};

BrowserSidePanel::BrowserSidePanel(QWidget *parent)
    : QWidget(parent),
      translucentEnabled_(sidePanelTranslucentEnabled()),
      wallpaperGlassEnabled_(sidePanelWallpaperGlassEnabled()),
      opacityPercent_(sidePanelOpacity()),
      blurPercent_(sidePanelBlur()) {
  setObjectName(QStringLiteral("browserSidePanel"));
  // Paint the style sheet background: a plain QWidget subclass does not, and
  // over a page (the revealed overlay) the panel was see-through.
  setAttribute(Qt::WA_StyledBackground, true);
  setMinimumWidth(180);
  setMaximumWidth(240);
  setupUi();
  updateStyles();
  retranslateUi();
  auto &art = dalinira::theme::ThemeArt::instance();
  art.addViewer(this);
  liveGlass_ = new dalinira::layout::LiveGlass(this);
  liveGlass_->setActive(isGlassEnabled());
  connect(&art, &dalinira::theme::ThemeArt::changed, this, [this] {
    backdropCacheKey_.clear();
    update();
  });
  connect(&art, &dalinira::theme::ThemeArt::frameAdvanced, this, [this] {
    if (translucentEnabled_ && isVisible()) {
      backdropCacheKey_.clear();
      update();
    }
  });
}

void BrowserSidePanel::setupUi() {
  auto *rootLayout = new QVBoxLayout(this);
  rootLayout->setContentsMargins(6, 8, 6, 8);
  rootLayout->setSpacing(6);

  // 1. Top bar (Zen's sidebar top buttons): the pin toggle, then the
  // window's navigation controls while a side layout is active.
  topBar_ = new QWidget(this);
  topBar_->setObjectName(QStringLiteral("sidePanelTopBar"));
  topLayout_ = new QHBoxLayout(topBar_);
  topLayout_->setContentsMargins(0, 0, 0, 2);
  topLayout_->setSpacing(2);
  pinButton_ = new QToolButton(topBar_);
  pinButton_->setObjectName(QStringLiteral("sidePanelPinButton"));
  pinButton_->setCheckable(true);
  pinButton_->setFixedSize(30, 30);
  pinButton_->setIconSize(QSize(18, 18));
  pinButton_->setCursor(Qt::PointingHandCursor);
  connect(pinButton_, &QToolButton::clicked, this, [this] {
    pinButton_->setChecked(pinned_);  // the window decides; setPinned() follows
    emit pinToggleRequested();
  });
  topLayout_->addWidget(pinButton_);
  topLayout_->addStretch(1);
  rootLayout->addWidget(topBar_);

  navigationRow_ = new QWidget(this);
  navigationRow_->setObjectName(QStringLiteral("sidePanelNavigation"));
  navigationLayout_ = new QHBoxLayout(navigationRow_);
  navigationLayout_->setContentsMargins(0, 0, 0, 0);
  navigationLayout_->setSpacing(2);
  navigationLayout_->addStretch(1);
  navigationRow_->hide();
  rootLayout->addWidget(navigationRow_);

  addressRow_ = new QWidget(this);
  addressRow_->setObjectName(QStringLiteral("sidePanelAddress"));
  addressLayout_ = new QHBoxLayout(addressRow_);
  addressLayout_->setContentsMargins(0, 0, 0, 0);
  addressRow_->hide();
  rootLayout->addWidget(addressRow_);

  featureRow_ = new QWidget(this);
  featureRow_->setObjectName(QStringLiteral("sidePanelActions"));
  featureLayout_ = new QGridLayout(featureRow_);
  featureLayout_->setContentsMargins(0, 0, 0, 0);
  featureLayout_->setSpacing(2);
  featureRow_->hide();
  rootLayout->addWidget(featureRow_);

  quickAccess_ = new SidePanelQuickAccessWidget(this);
  rootLayout->addWidget(quickAccess_);
  connect(quickAccess_, &SidePanelQuickAccessWidget::activated, this, &BrowserSidePanel::quickAccessActivated);
  connect(quickAccess_, &SidePanelQuickAccessWidget::removeRequested, this, &BrowserSidePanel::quickAccessRemoveRequested);
  connect(quickAccess_, &SidePanelQuickAccessWidget::menuAboutToShow, this, &BrowserSidePanel::quickAccessMenuAboutToShow);
  connect(quickAccess_, &SidePanelQuickAccessWidget::tabActivated, this, &BrowserSidePanel::tabSelected);
  connect(quickAccess_, &SidePanelQuickAccessWidget::tabContextMenuRequested, this,
          &BrowserSidePanel::tabContextMenuRequested);
  // A pinned tab's icon dropped on the tab list: unpinned.
  connect(quickAccess_, &SidePanelQuickAccessWidget::tabDragReleased, this, [this](int index, QPoint global) {
    if (tabList_ && tabList_->rect().contains(tabList_->mapFromGlobal(global))) emit tabPinDropRequested(index, false);
  });

  bookmarks_ = new SidePanelBookmarksWidget(this);
  rootLayout->addWidget(bookmarks_);
  connect(bookmarks_, &SidePanelBookmarksWidget::activated, this, &BrowserSidePanel::bookmarkActivated);

  // 2. Tabs Section Header
  auto *tabsHeaderWidget = new QWidget(this);
  auto *tabsHeaderLayout = new QHBoxLayout(tabsHeaderWidget);
  tabsHeaderLayout->setContentsMargins(4, 4, 4, 0);
  tabsHeaderLayout->setSpacing(4);

  tabsHeader_ = new QLabel(tabsHeaderWidget);
  tabsHeader_->setObjectName(QStringLiteral("sidePanelTabsHeader"));
  // A long translation or a wide font must never make the panel wider than
  // its narrowest width: the heading gives up room instead.
  tabsHeader_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  tabsHeaderLayout->addWidget(tabsHeader_, 1);

  newTabButton_ = new QToolButton(tabsHeaderWidget);
  newTabButton_->setObjectName(QStringLiteral("sidePanelNewTabButton"));
  newTabButton_->setText(QString::fromUtf8("+"));
  newTabButton_->setFixedSize(22, 22);
  newTabButton_->setCursor(Qt::PointingHandCursor);
  newTabButton_->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(newTabButton_, &QToolButton::clicked, this, &BrowserSidePanel::newTabRequested);
  connect(newTabButton_, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
    emit newTabContextMenuRequested(newTabButton_->mapToGlobal(pos));
  });
  tabsHeaderLayout->addWidget(newTabButton_);

  rootLayout->addWidget(tabsHeaderWidget);

  // 3. Tab List
  tabList_ = new SidePanelTabList(this);
  tabList_->setObjectName(QStringLiteral("sidePanelTabList"));
  tabList_->viewport()->setAutoFillBackground(false);
  tabList_->setSelectionMode(QAbstractItemView::SingleSelection);
  tabList_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  tabList_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  // The list's callbacks speak in rows; folder header rows are not tabs.
  connect(tabList_, &QListWidget::currentRowChanged, this, [this](int row) {
    const int index = tabIndexForRow(row);
    if (!updating_ && index >= 0) emit tabSelected(index);
  });
  // A drop on a row lands at that row's tab; on a header, at its folder's first
  // tab; past the last row, at the end.
  const auto targetTab = [this](int row) {
    for (int r = std::max(0, row); r < tabList_->count(); ++r)
      if (const int index = tabIndexForRow(r); index >= 0) return index;
    return tabCount();
  };
  tabList_->reorder = [this](int fromRow, int toRow) { requestTabDrop(tabIndexForRow(fromRow), toRow); };
  tabList_->detach = [this](int row, QPoint globalPosition) {
    requestTabDetach(tabIndexForRow(row), globalPosition);
  };
  tabList_->transfer = [this, targetTab](BrowserSidePanel *source, int sourceRow, int targetRow) {
    if (source) requestTabTransfer(source, source->tabIndexForRow(sourceRow), targetTab(targetRow));
  };
  // A tab row dropped on the pinned grid: pinned.
  tabList_->dropInPanel = [this](int row, QPoint global) {
    const int index = tabIndexForRow(row);
    if (index < 0 || !quickAccess_->isVisible() || !quickAccess_->rect().contains(quickAccess_->mapFromGlobal(global)))
      return false;
    QTimer::singleShot(0, this, [this, index] { emit tabPinDropRequested(index, true); });
    return true;
  };
  tabList_->closeRow = [this](int row) {
    if (const int index = tabIndexForRow(row); index >= 0) emit tabCloseRequested(index);
  };
  tabList_->dragActive = [this](bool active) {
    if (active) endTabHover();
    emit tabDragActiveChanged(active);
  };
  tabList_->dragMove = [this](int row, QPoint globalPosition) {
    if (const int index = tabIndexForRow(row); index >= 0) emit tabDragMoved(index, globalPosition);
  };
  tabList_->dropOutside = [this](int row, QPoint globalPosition) {
    const int index = tabIndexForRow(row);
    return index >= 0 && pageDropHandler_ && pageDropHandler_(index, globalPosition);
  };
  hoverTimer_ = new QTimer(this);
  hoverTimer_->setSingleShot(true);
  connect(hoverTimer_, &QTimer::timeout, this, &BrowserSidePanel::emitTabHover);
  tabList_->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(tabList_, &QListWidget::customContextMenuRequested, this, [this](const QPoint &position) {
    const int row = tabList_->indexAt(position).row();
    if (row < 0) return;
    // The memory card never stays over the tab's menu.
    endTabHover();
    const QPoint global = tabList_->viewport()->mapToGlobal(position);
    if (const int index = tabIndexForRow(row); index >= 0) emit tabContextMenuRequested(index, global);
    else emit groupContextMenuRequested(QUuid::fromString(tabList_->item(row)->data(Qt::UserRole + 3).toString()), global);
  });
  tabList_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  rootLayout->addWidget(tabList_, 1);

  // 4. Quick Tools Navigation Bar
  auto *toolsWidget = new QWidget(this);
  auto *toolsLayout = new QHBoxLayout(toolsWidget);
  toolsLayout->setContentsMargins(2, 4, 2, 0);
  toolsLayout->setSpacing(4);

  const auto createToolBtn = [this, toolsWidget](const QIcon &icon, const QString &objName) {
    auto *btn = new QToolButton(toolsWidget);
    btn->setObjectName(objName);
    btn->setIcon(icon);
    btn->setIconSize(QSize(18, 18));
    btn->setFixedSize(28, 28);
    btn->setCursor(Qt::PointingHandCursor);
    return btn;
  };

  bookmarksButton_ = createToolBtn(BrowserIcons::icon(BrowserIcon::Bookmark), QStringLiteral("sidePanelBookmarksBtn"));
  connect(bookmarksButton_, &QToolButton::clicked, this, &BrowserSidePanel::bookmarksRequested);
  toolsLayout->addWidget(bookmarksButton_);

  historyButton_ = createToolBtn(BrowserIcons::icon(BrowserIcon::History), QStringLiteral("sidePanelHistoryBtn"));
  connect(historyButton_, &QToolButton::clicked, this, &BrowserSidePanel::historyRequested);
  toolsLayout->addWidget(historyButton_);

  toolsLayout->addStretch(1);
  // Workspaces: one round button each, then "+" (hidden while off).
  workspacesRow_ = new QWidget(toolsWidget);
  workspacesRow_->setObjectName(QStringLiteral("sidePanelWorkspaces"));
  auto *workspacesLayout = new QHBoxLayout(workspacesRow_);
  workspacesLayout->setContentsMargins(0, 0, 0, 0);
  workspacesLayout->setSpacing(3);
  newWorkspaceButton_ = new QToolButton(workspacesRow_);
  newWorkspaceButton_->setObjectName(QStringLiteral("sidePanelNewWorkspaceButton"));
  newWorkspaceButton_->setText(QStringLiteral("+"));
  newWorkspaceButton_->setFixedSize(22, 22);
  newWorkspaceButton_->setCursor(Qt::PointingHandCursor);
  connect(newWorkspaceButton_, &QToolButton::clicked, this, &BrowserSidePanel::newWorkspaceRequested);
  workspacesLayout->addWidget(newWorkspaceButton_);
  workspacesRow_->hide();
  toolsLayout->addWidget(workspacesRow_);
  toolsLayout->addStretch(1);

  settingsButton_ = createToolBtn(BrowserIcons::icon(BrowserIcon::Settings), QStringLiteral("sidePanelSettingsBtn"));
  connect(settingsButton_, &QToolButton::clicked, this, &BrowserSidePanel::settingsRequested);
  toolsLayout->addWidget(settingsButton_);

  rootLayout->addWidget(toolsWidget);
}

void BrowserSidePanel::updateStyles() {
  // Follow the active theme (light/dark, built-in/custom DaliNira themes, and
  // installed Firefox themes) while keeping readable contrast over glass.
  const bool isLight = applicationUsesLightTheme();
  const auto theme = dalinira::theme::resolveActiveTheme(isLight);
  using Metrics = dalinira::ui::BrowserChromeMetrics;
  const auto rgba = [](const QColor &c, qreal alpha) {
    return QStringLiteral("rgba(%1,%2,%3,%4)")
        .arg(c.red())
        .arg(c.green())
        .arg(c.blue())
        .arg(QString::number(qBound(0.0, alpha, 1.0), 'f', 2));
  };
  const QColor baseBg = theme.isDefault
      ? (isLight ? QColor(0xf3, 0xf6, 0xfa) : QColor(0x09, 0x0b, 0x10))
      : theme.windowBg;
  const QColor ink = theme.isDefault
      ? (isLight ? QColor(0x1f, 0x2b, 0x38) : QColor(0xe8, 0xee, 0xf5))
      : dalinira::theme::ensureTextContrast(theme.text, baseBg, 4.5);
  const QColor muted = theme.isDefault
      ? (isLight ? QColor(0x63, 0x74, 0x87) : QColor(0x88, 0x99, 0xaa))
      : theme.mutedText;
  const QColor accent = theme.accent.isValid() ? theme.accent : QColor(0x38, 0xbd, 0xf8);
  const QColor borderCol = theme.isDefault
      ? (isLight ? QColor(0xcc, 0xd5, 0xdf) : QColor(255, 255, 255, 20))
      : theme.border;

  const QString panelBgCss = (translucentEnabled_ || wallpaperGlassEnabled_)
      ? QStringLiteral("transparent")
      : baseBg.name(QColor::HexRgb);
  const QString borderCss = theme.isDefault
      ? (isLight ? QStringLiteral("#ccd5df") : QStringLiteral("rgba(255,255,255,0.08)"))
      : rgba(borderCol, isLight ? 0.55 : 0.35);
  const QString floatingBorderCss = theme.isDefault
      ? (isLight ? QStringLiteral("#c7d1dc") : QStringLiteral("rgba(255,255,255,0.12)"))
      : rgba(accent, isLight ? 0.38 : 0.42);
  const QString hoverBg = theme.isDefault
      ? (isLight ? QStringLiteral("rgba(25,70,110,0.10)") : QStringLiteral("rgba(255,255,255,0.10)"))
      : rgba(accent, isLight ? 0.14 : 0.20);
  const QString pressedBg = theme.isDefault
      ? (isLight ? QStringLiteral("rgba(25,70,110,0.16)") : QStringLiteral("rgba(255,255,255,0.16)"))
      : rgba(accent, isLight ? 0.22 : 0.30);
  const QString rowHoverBg = theme.isDefault
      ? (isLight ? QStringLiteral("rgba(0,0,0,0.05)") : QStringLiteral("rgba(255,255,255,0.07)"))
      : rgba(accent, isLight ? 0.10 : 0.14);
  const QString selectedBg = theme.isDefault
      ? (isLight ? QStringLiteral("rgba(24,115,209,0.18)") : QStringLiteral("rgba(100,181,246,0.22)"))
      : rgba(accent, isLight ? 0.22 : 0.28);
  const QString focusBorder = accent.name(QColor::HexRgb);
  const QString disabledColor = isLight ? QStringLiteral("#8f9ba8") : QStringLiteral("#5b5b66");

  setStyleSheet(QStringLiteral(
      "#browserSidePanel { background-color:%1; border-left:1px solid %2; border-right:1px solid %2; }"
      "#browserSidePanel[floatingCard=\"true\"] { border:1px solid %3; border-radius:12px; }"
      "#sidePanelTopBar QToolButton, #sidePanelNavigation QToolButton, #sidePanelActions QToolButton {"
      "  color:%4; background:transparent; border:none; border-radius:%5px; padding:0;"
      "  min-width:%6px; max-width:%6px; min-height:%6px; max-height:%6px; font-size:16px; font-weight:bold; }"
      "#sidePanelTopBar QToolButton:hover, #sidePanelNavigation QToolButton:hover, #sidePanelActions QToolButton:hover { background:%7; }"
      "#sidePanelTopBar QToolButton:pressed, #sidePanelNavigation QToolButton:pressed, #sidePanelActions QToolButton:pressed { background:%8; }"
      "#sidePanelTopBar QToolButton:checked, #sidePanelNavigation QToolButton:checked, #sidePanelActions QToolButton:checked { background:%9; }"
      "#sidePanelTopBar QToolButton:disabled, #sidePanelNavigation QToolButton:disabled, #sidePanelActions QToolButton:disabled { color:%10; }"
      "#sidePanelTopBar QToolButton:focus, #sidePanelNavigation QToolButton:focus, #sidePanelActions QToolButton:focus { border:1px solid %11; }"
      "#sidePanelTabTitle { color:%4; font-weight:500; }"
      "#sidePanelTabTitle[sleeping=\"true\"] { color:%12; font-style:italic; }"
      "#sidePanelTabsHeader { color:%12; font-size:11px; letter-spacing:0.5px; }"
      "#sidePanelNewTabButton, #sidePanelTabClose {"
      "  background:transparent; color:%12; border:none; border-radius:6px; font-size:13px; }"
      "#sidePanelNewTabButton:hover, #sidePanelTabClose:hover { background:%7; color:%4; }"
      "#sidePanelNewTabButton:focus, #sidePanelTabClose:focus { border:1px solid %11; }"
      "#sidePanelTabList { background:transparent; border:none; color:%4; outline:none; padding:0; }"
      "#sidePanelTabList:focus { border:1px solid %11; border-radius:8px; }"
      "#sidePanelTabList::item { height:32px; padding:0 4px; border-radius:8px; margin:1px 2px; }"
      "#sidePanelTabList::item:hover { background:%13; }"
      "#sidePanelTabList::item:selected { background:%9; }"
      "QToolButton#sidePanelBookmarksBtn, QToolButton#sidePanelHistoryBtn, QToolButton#sidePanelSettingsBtn {"
      "  background:transparent; border:none; border-radius:6px; }"
      "QToolButton#sidePanelBookmarksBtn:hover, QToolButton#sidePanelHistoryBtn:hover,"
      "QToolButton#sidePanelSettingsBtn:hover { background:%7; }")
      .arg(panelBgCss, borderCss, floatingBorderCss, ink.name(QColor::HexRgb),
           QString::number(Metrics::hoverRadius), QString::number(Metrics::sidePanelButtonSize),
           hoverBg, pressedBg, selectedBg, disabledColor, focusBorder,
           muted.name(QColor::HexRgb), rowHoverBg) +
      (desktop_tabs::squareTabsChosen() ? QStringLiteral("#sidePanelTabList::item { border-radius:0; }") : QString()));
  quickAccess_->refreshAppearance();
  backdropCacheKey_.clear();
  updatePinButton();
  for (QToolButton *button : std::as_const(workspaceButtons_)) styleWorkspaceButton(button);
  update();
}

void BrowserSidePanel::styleWorkspaceButton(QToolButton *button) const {
  // The active ring contrasts with the panel: white on the dark glass, the
  // title ink on the light panel (white vanished there).
  const bool dark = isDarkAppearance(currentAppearanceTheme());
  const QColor color = button->property("workspaceColor").value<QColor>();
  const QString ring = dark ? QStringLiteral("#ffffff") : QStringLiteral("#1f2b38");
  const QString hover = dark ? QStringLiteral("rgba(255,255,255,0.55)") : QStringLiteral("rgba(31,43,56,0.45)");
  button->setStyleSheet(QStringLiteral(
      "QToolButton { background:%1; color:#0b1722; border-radius:11px; font-weight:600; border:2px solid %2; }"
      "QToolButton:hover { border-color:%3; }")
      .arg(color.name(), button->isChecked() ? ring : QStringLiteral("transparent"), hover));
}

void BrowserSidePanel::refreshAppearance() { updateStyles(); }

void BrowserSidePanel::retranslateUi() {
  setAccessibleName(I18n::text(QStringLiteral("onboarding.side_panel_title")));
  tabList_->setAccessibleName(I18n::text(QStringLiteral("onboarding.side_panel_tabs")));
  newTabButton_->setAccessibleName(I18n::text(QStringLiteral("menu.new_tab")));
  tabsHeader_->setText(I18n::text(QStringLiteral("onboarding.side_panel_tabs")));
  newTabButton_->setToolTip(I18n::text(QStringLiteral("menu.new_tab")));
  bookmarksButton_->setToolTip(I18n::text(QStringLiteral("bookmark.open_manager")));
  historyButton_->setToolTip(I18n::text(QStringLiteral("menu.history")));
  settingsButton_->setToolTip(I18n::text(QStringLiteral("menu.settings")));
  for (QToolButton *button : {bookmarksButton_, historyButton_, settingsButton_})
    button->setAccessibleName(button->toolTip());
  newWorkspaceButton_->setToolTip(I18n::text(QStringLiteral("workspaces.new")));
  newWorkspaceButton_->setAccessibleName(newWorkspaceButton_->toolTip());
  updatePinButton();
}

void BrowserSidePanel::setWorkspaces(const QList<SidePanelWorkspaceInfo> &workspaces) {
  // A click may rebuild the row from inside its own button: deleted later.
  for (QToolButton *button : std::as_const(workspaceButtons_)) {
    button->hide();
    button->deleteLater();
  }
  workspaceButtons_.clear();
  auto *layout = qobject_cast<QHBoxLayout *>(workspacesRow_->layout());
  for (const SidePanelWorkspaceInfo &workspace : workspaces) {
    auto *button = new QToolButton(workspacesRow_);
    button->setObjectName(QStringLiteral("sidePanelWorkspaceButton"));
    button->setProperty("workspaceId", workspace.id);
    button->setText(workspace.icon);
    button->setToolTip(workspace.name);
    button->setAccessibleName(workspace.name);
    button->setCheckable(true);
    button->setChecked(workspace.active);
    button->setFixedSize(22, 22);
    button->setCursor(Qt::PointingHandCursor);
    button->setContextMenuPolicy(Qt::CustomContextMenu);
    // The workspace's color; the active one outlined (styleWorkspaceButton).
    button->setProperty("workspaceColor", workspace.color.isValid() ? workspace.color : QColor(QStringLiteral("#37adff")));
    styleWorkspaceButton(button);
    const QUuid id = workspace.id;
    connect(button, &QToolButton::clicked, this, [this, id] { emit workspaceActivated(id); });
    connect(button, &QToolButton::customContextMenuRequested, this, [this, button, id](const QPoint &pos) {
      emit workspaceContextMenuRequested(id, button->mapToGlobal(pos));
    });
    layout->insertWidget(layout->indexOf(newWorkspaceButton_), button);
    workspaceButtons_.append(button);
  }
  workspacesRow_->setVisible(!workspaces.isEmpty());
}

void BrowserSidePanel::setChromeControls(const QList<QWidget *> &leading, const QList<QWidget *> &trailing) {
  for (QWidget *control : std::as_const(chromeControls_)) {
    topLayout_->removeWidget(control);
    navigationLayout_->removeWidget(control);
  }
  chromeControls_.clear();
  // Keep both rows usable at the panel's 180px minimum width.
  int index = 0;
  for (QWidget *control : leading) {
    navigationLayout_->insertWidget(index++, control);
    chromeControls_.append(control);
  }
  for (QWidget *control : trailing) {
    topLayout_->addWidget(control);
    chromeControls_.append(control);
  }
  for (QWidget *control : std::as_const(chromeControls_)) control->show();
  navigationRow_->setVisible(!leading.isEmpty());
}

QRect BrowserSidePanel::windowDragArea() const {
  if (!topBar_ || topBar_->isHidden()) return {};
  return QRect(0, 0, width(), topBar_->geometry().bottom() + 1);
}

void BrowserSidePanel::setAddressControl(QWidget *address) {
  while (auto *item = addressLayout_->takeAt(0)) delete item;
  if (address) {
    addressLayout_->addWidget(address);
    address->show();
  }
  addressRow_->setVisible(address != nullptr);
}

void BrowserSidePanel::setFeatureControls(const QList<QWidget *> &controls) {
  for (const auto &control : std::as_const(featureControls_))
    if (control) control->removeEventFilter(this);
  featureControls_.clear();
  while (auto *item = featureLayout_->takeAt(0)) delete item;
  for (QWidget *control : controls) {
    const bool hidden = control->isHidden();
    control->setParent(featureRow_);
    control->setVisible(!hidden); // Zoom/translation retain their contextual visibility.
    featureControls_.append(control);
    control->installEventFilter(this);
  }
  reflowFeatureControls();
  featureRow_->setVisible(!controls.isEmpty());
}

void BrowserSidePanel::reflowFeatureControls() {
  while (auto *item = featureLayout_->takeAt(0)) delete item;
  int index = 0;
  for (const auto &control : std::as_const(featureControls_)) {
    if (!control || control->isHidden()) continue;
    featureLayout_->addWidget(control, index / 5, index % 5, Qt::AlignLeft);
    ++index;
  }
}

// The hover card for a tab row: the window's own card (TabHoverCard), driven
// by the same signals and delay as the horizontal tab strip, so a side tab
// shows the same state and memory lines.
bool BrowserSidePanel::tabRowEvent(QWidget *row, QEvent *event) {
  switch (event->type()) {
    case QEvent::Enter:
      hoverRow_ = row;
      if (hoverCardActive_) emitTabHover();  // moving between rows keeps the card
      else hoverTimer_->start(400);
      break;
    case QEvent::Leave:
      if (hoverRow_ == row) endTabHover();
      break;
    case QEvent::ToolTip:
      // The card carries the title; a tooltip next to it would only repeat it.
      if (hoverCardActive_ && hoverRow_ == row) return true;
      break;
    default:
      break;
  }
  return false;
}

void BrowserSidePanel::emitTabHover() {
  if (!hoverRow_ || !tabList_) return;
  for (int i = 0; i < tabList_->count(); ++i) {
    if (tabList_->itemWidget(tabList_->item(i)) != hoverRow_) continue;
    const int index = tabIndexForRow(i);
    if (index < 0) return;
    hoverCardActive_ = true;
    emit tabHovered(index, QCursor::pos(), QRect(hoverRow_->mapToGlobal(QPoint(0, 0)), hoverRow_->size()));
    return;
  }
}

void BrowserSidePanel::endTabHover() {
  hoverRow_.clear();
  hoverResume_ = {};
  hoverTimer_->stop();
  emit tabHoverLeave();
  // The next row entered within a moment still shows its card at once.
  QTimer::singleShot(150, this, [this] {
    if (!hoverRow_) hoverCardActive_ = false;
  });
}

// The rows are rebuilt under a resting pointer (title, favicon, loading
// updates): Qt may deliver no Enter to the new row, so the hover is carried
// over without a leave (no card flicker) and resumed once the rows are laid out.
void BrowserSidePanel::suspendTabHoverForRebuild() {
  int index = -1;
  qulonglong id = 0;
  for (int i = 0; i < tabList_->count(); ++i) {
    if (tabList_->itemWidget(tabList_->item(i)) != hoverRow_) continue;
    index = i;
    id = tabList_->item(i)->data(Qt::UserRole).toULongLong();
    break;
  }
  if (index < 0) {
    endTabHover();
    return;
  }
  if (!hoverResume_.queued) {
    hoverResume_ = {true, hoverCardActive_, id, index, hoverTimer_->remainingTime()};
    QTimer::singleShot(0, this, &BrowserSidePanel::resumeTabHover);
  }
  hoverRow_.clear();
  hoverTimer_->stop();
}

void BrowserSidePanel::resumeTabHover() {
  if (!hoverResume_.queued) return;  // the hover ended meanwhile (drag, hide, leave)
  const HoverResume resume = std::exchange(hoverResume_, {});
  if (hoverRow_) return;  // a real Enter already took the new row
  QWidget *row = nullptr;
  qulonglong id = 0;
  int index = -1;
  if (isVisible() && tabList_) {
    tabList_->settleLayout();
    const QPoint local = tabList_->viewport()->mapFromGlobal(QCursor::pos());
    if (tabList_->viewport()->rect().contains(local)) {
      if (QListWidgetItem *item = tabList_->itemAt(local)) {
        row = tabList_->itemWidget(item);
        index = tabList_->row(item);
        id = item->data(Qt::UserRole).toULongLong();
      }
    }
  }
  if (!row) {
    endTabHover();  // the pointer is no longer on a tab: the card goes
    return;
  }
  // Same tab: by identity where the caller gave one (ids are 0 for plain
  // title lists, which only have the position).
  const bool sameTab = resume.id != 0 ? id == resume.id : index == resume.index;
  hoverRow_ = row;
  if (resume.showing && sameTab) {
    emitTabHover();  // same card, updated title and anchor, no leave
  } else if (resume.showing) {
    // A different tab is under the pointer now: a fresh hover of that row.
    emit tabHoverLeave();
    hoverCardActive_ = false;
    hoverTimer_->start(400);
  } else {
    hoverTimer_->start(sameTab && resume.remainingMs >= 0 ? resume.remainingMs : 400);
  }
}

bool BrowserSidePanel::eventFilter(QObject *watched, QEvent *event) {
  if (watched->objectName() == QLatin1String("sidePanelTabRow"))
    return tabRowEvent(static_cast<QWidget *>(watched), event);
  if (watched->objectName() == QLatin1String("sidePanelGroupHeader") && event->type() == QEvent::MouseButtonRelease &&
      static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
    auto *header = static_cast<QWidget *>(watched);
    // Only a release over the header folds it (not one after a drag away).
    if (header->rect().contains(header->mapFromGlobal(static_cast<QMouseEvent *>(event)->globalPosition().toPoint())))
      emit groupCollapseToggled(QUuid::fromString(header->property("sidePanelGroupId").toString()));
    return true;
  }
  if ((event->type() == QEvent::ShowToParent || event->type() == QEvent::HideToParent) && !featureReflowQueued_) {
    featureReflowQueued_ = true;
    QTimer::singleShot(0, this, [this] {
      featureReflowQueued_ = false;
      reflowFeatureControls();
    });
  }
  return QWidget::eventFilter(watched, event);
}

void BrowserSidePanel::setPinned(bool pinned) {
  pinned_ = pinned;
  updatePinButton();
}

void BrowserSidePanel::setPanelOnRight(bool right) {
  if (onRight_ == right) return;
  onRight_ = right;
  updatePinButton();
}

// A sidebar glyph, as Zen's toggle: a window with its side column, filled
// while the panel is pinned open.
void BrowserSidePanel::updatePinButton() {
  if (!pinButton_) return;
  const bool isLight = applicationUsesLightTheme();
  const auto theme = dalinira::theme::resolveActiveTheme(isLight);
  const QColor ink = theme.isDefault
      ? (isLight ? QColor(0x26, 0x34, 0x42) : QColor(0xe8, 0xee, 0xf5))
      : theme.text;
  QIcon icon;
  for (const int size : {18, 36}) {
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal unit = size / 18.0;
    const QRectF frame(2 * unit, 3.5 * unit, 14 * unit, 11 * unit);
    const qreal column = onRight_ ? frame.right() - 5 * unit : frame.left() + 5 * unit;
    if (pinned_) {
      const QRectF side = onRight_ ? QRectF(column, frame.top(), frame.right() - column, frame.height())
                                   : QRectF(frame.left(), frame.top(), column - frame.left(), frame.height());
      QPainterPath clip;
      clip.addRoundedRect(frame, 2.5 * unit, 2.5 * unit);
      painter.setClipPath(clip);
      painter.fillRect(side, ink);
      painter.setClipping(false);
    }
    painter.setPen(QPen(ink, 1.5 * unit));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(frame, 2.5 * unit, 2.5 * unit);
    painter.drawLine(QPointF(column, frame.top()), QPointF(column, frame.bottom()));
    painter.end();
    icon.addPixmap(pixmap);
  }
  pinButton_->setIcon(icon);
  pinButton_->setChecked(pinned_);
  const QString text = I18n::text(pinned_ ? QStringLiteral("sidepanel.unpin") : QStringLiteral("sidepanel.pin"));
  pinButton_->setToolTip(text);
  pinButton_->setAccessibleName(text);
}

void BrowserSidePanel::setNewTabBackdrop(const NewTabBackdrop &backdrop) {
  if (backdrop_ == backdrop) return;
  backdrop_ = backdrop;
  backdropCacheKey_.clear();
  update();
}

void BrowserSidePanel::setWallpaperBackdrop(const NewTabBackdrop &backdrop) {
  if (wallpaperBackdrop_ == backdrop) return;
  wallpaperBackdrop_ = backdrop;
  if (wallpaperGlassEnabled_) {
    backdropCacheKey_.clear();
    update();
  }
}

void BrowserSidePanel::setTranslucentEnabled(bool enabled) {
  if (translucentEnabled_ == enabled) return;
  translucentEnabled_ = enabled;
  updateStyles();
  liveGlass_->setActive(isGlassEnabled());
  emit glassAppearanceChanged();
}

void BrowserSidePanel::setLiveBackdropSource(LiveBackdropSource source) {
  liveGlass_->setSource(std::move(source));
}

bool BrowserSidePanel::hasLiveBackdrop() const { return liveGlass_->hasSample(); }

void BrowserSidePanel::pollLiveBackdrop() { liveGlass_->poll(); }

void BrowserSidePanel::setWallpaperGlassEnabled(bool enabled) {
  if (wallpaperGlassEnabled_ == enabled) return;
  wallpaperGlassEnabled_ = enabled;
  updateStyles();
  liveGlass_->setActive(isGlassEnabled());
  emit glassAppearanceChanged();
}

void BrowserSidePanel::setOpacityPercent(int percent) {
  const int clamped = std::clamp(percent, kMinSidePanelOpacity, kMaxSidePanelOpacity);
  if (opacityPercent_ == clamped) return;
  opacityPercent_ = clamped;
  backdropCacheKey_.clear();
  update();
  emit glassAppearanceChanged();
}

void BrowserSidePanel::setBlurPercent(int percent) {
  const int clamped = std::clamp(percent, kMinSidePanelBlur, kMaxSidePanelBlur);
  if (blurPercent_ == clamped) return;
  blurPercent_ = clamped;
  backdropCacheKey_.clear();
  update();
  emit glassAppearanceChanged();
}

// Translucent frosted-glass sidebar:
//  - When Wallpaper Glass mode is selected (first hexagon card in Customize
//    New Tab): detaches the sidebar surface from theme background colors and
//    directly reflects the active New Tab wallpaper/gradient/color behind the
//    vertical tabs with user-adjustable opacity and blur.
//  - Otherwise: follows the active DaliNira/Firefox theme (and blends the
//    active New Tab backdrop when translucentEnabled_ is on).
void BrowserSidePanel::paintEvent(QPaintEvent *event) {
  if (!translucentEnabled_ && !wallpaperGlassEnabled_) {
    QWidget::paintEvent(event);
    return;
  }
  const bool isLight = applicationUsesLightTheme();
  const auto theme = dalinira::theme::resolveActiveTheme(isLight);
  const bool floating = property("floatingCard").toBool();
  const auto &themeArt = dalinira::theme::ThemeArt::instance();
  const bool hasThemeArt = !wallpaperGlassEnabled_ && !themeArt.isEmpty();
  const NewTabBackdrop &effectiveBackdrop = backdrop_.valid
      ? backdrop_
      : (wallpaperGlassEnabled_ && wallpaperBackdrop_.valid ? wallpaperBackdrop_ : backdrop_);
  const bool hasWallpaperBackdrop = effectiveBackdrop.valid;
  // A wallpaper is laid out over the whole window once (as the New Tab page
  // shows it) and the panel draws the part it covers: sliding the panel in
  // and out only moves the source rectangle, it never rebuilds the image.
  // Theme art and gradients do not depend on where the panel is.
  QWidget *reference = window();
  const QSize imageSize = (hasWallpaperBackdrop && reference ? reference->size() : size()).expandedTo(QSize(1, 1));
  const QPoint sourceOffset = hasWallpaperBackdrop && reference ? mapTo(reference, QPoint(0, 0)) : QPoint();

  QString artKey;
  if (hasThemeArt) {
    artKey = themeArt.key();
    for (int f : themeArt.frameIndexes()) artKey += QLatin1Char(':') + QString::number(f);
  }
  const QString key = QStringLiteral("%1x%2|%3|%4|%5|%6|%7|%8|%9|%10|%11|%12|%13|%14")
      .arg(imageSize.width()).arg(imageSize.height())
      .arg(isLight).arg(wallpaperGlassEnabled_ ? QStringLiteral("wpglass") : theme.id)
      .arg(theme.windowBg.name(QColor::HexArgb))
      .arg(theme.gradientStart.name(QColor::HexArgb)).arg(theme.gradientEnd.name(QColor::HexArgb))
      .arg(opacityPercent_).arg(blurPercent_).arg(floating).arg(artKey)
      .arg(hasWallpaperBackdrop ? effectiveBackdrop.imagePath : QString())
      .arg(hasWallpaperBackdrop ? effectiveBackdrop.cssImage : QString())
      .arg(hasWallpaperBackdrop ? effectiveBackdrop.baseColor.name(QColor::HexArgb) : QString());

  if (key != backdropCacheKey_ || backdropCache_.isNull()) {
    QImage image(imageSize, QImage::Format_ARGB32_Premultiplied);
    const QColor defaultSurface = isLight ? QColor(0xea, 0xf0, 0xf7) : QColor(0x0b, 0x10, 0x1a);
    const QColor themeBase = (theme.isDefault || wallpaperGlassEnabled_) ? defaultSurface : theme.windowBg;
    image.fill(themeBase);

    bool drewWallpaperOrArt = false;
    {
      QPainter painter(&image);
      painter.setRenderHint(QPainter::SmoothPixmapTransform);
      if (hasWallpaperBackdrop) {
        const QRect fullBox = image.rect();
        image.fill(effectiveBackdrop.baseColor.isValid() ? effectiveBackdrop.baseColor : themeBase);
        QLinearGradient gradient;
        if (cssLinearGradient(effectiveBackdrop.cssImage, QRectF(fullBox), &gradient)) {
          painter.fillRect(image.rect(), gradient);
          drewWallpaperOrArt = true;
        } else if (!effectiveBackdrop.imagePath.isEmpty()) {
          // Decoded at the size actually needed (the "cover" size of the panel,
          // halved when blurred, never above the file's own size) and again only
          // when the file or that size changes, not on every rebuild.
          QImageReader reader(effectiveBackdrop.imagePath);
          const QSize fileSize = reader.size();
          QSize targetSize = fileSize;
          if (fileSize.isValid() && !fileSize.isEmpty()) {
            qreal factor = std::max(fullBox.width() / qreal(fileSize.width()), fullBox.height() / qreal(fileSize.height()));
            if (blurPercent_ > 0) factor *= 0.5;
            factor = std::min<qreal>(factor, 1.0);
            targetSize = QSize(std::max(1, qRound(fileSize.width() * factor)), std::max(1, qRound(fileSize.height() * factor)));
          }
          if (wallpaperSourcePath_ != effectiveBackdrop.imagePath || wallpaperSourceSize_ != targetSize) {
            if (targetSize.isValid() && targetSize != fileSize) reader.setScaledSize(targetSize);
            wallpaperSource_ = reader.read();
            wallpaperSourcePath_ = effectiveBackdrop.imagePath;
            wallpaperSourceSize_ = targetSize;
          }
          const QImage &source = wallpaperSource_;
          if (!source.isNull()) {
            const auto cover = [&source](const QRect &box) {
              const qreal scale = std::max(box.width() / qreal(source.width()), box.height() / qreal(source.height()));
              const QSizeF scaled(source.width() * scale, source.height() * scale);
              return QRectF(QPointF(box.center()) - QPointF(scaled.width() / 2, scaled.height() / 2), scaled);
            };
            painter.drawImage(cover(fullBox), source);
            drewWallpaperOrArt = true;
          }
        } else if (effectiveBackdrop.baseColor.isValid()) {
          drewWallpaperOrArt = true;
        }
        if (effectiveBackdrop.overlay.isValid() && effectiveBackdrop.overlay.alpha() > 0) {
          painter.fillRect(image.rect(), effectiveBackdrop.overlay);
        }
      } else if (hasThemeArt) {
        themeArt.paint(painter, image.rect());
        drewWallpaperOrArt = true;
      } else {
        // Theme-responsive ambient frosted surface when not showing a wallpaper.
        QLinearGradient bg(0, 0, 0, image.height());
        if (!theme.isDefault && !wallpaperGlassEnabled_) {
          QColor start = theme.gradientStart.isValid() ? theme.gradientStart : theme.windowBg;
          QColor end = theme.gradientEnd.isValid() ? theme.gradientEnd : theme.toolbarBg;
          if (!end.isValid()) end = start.darker(isLight ? 105 : 120);
          bg.setColorAt(0.0, start);
          bg.setColorAt(0.55, theme.toolbarBg.isValid() ? theme.toolbarBg : start);
          bg.setColorAt(1.0, end);
        } else if (isLight) {
          bg.setColorAt(0.0, QColor(0xe6, 0xee, 0xf8));
          bg.setColorAt(0.5, QColor(0xf0, 0xf5, 0xfb));
          bg.setColorAt(1.0, QColor(0xe4, 0xec, 0xf6));
        } else {
          bg.setColorAt(0.0, QColor(0x10, 0x18, 0x28));
          bg.setColorAt(0.5, QColor(0x0b, 0x10, 0x1b));
          bg.setColorAt(1.0, QColor(0x08, 0x0c, 0x14));
        }
        painter.fillRect(image.rect(), bg);
        QRadialGradient glow(QPointF(image.width() * 0.25, image.height() * 0.14),
                             std::max(image.width(), image.height()) * 0.7);
        QColor accentGlow = theme.accent.isValid() ? theme.accent : QColor(0x38, 0xbd, 0xf8);
        accentGlow.setAlpha(isLight ? 28 : 34);
        glow.setColorAt(0.0, accentGlow);
        accentGlow.setAlpha(0);
        glow.setColorAt(1.0, accentGlow);
        painter.fillRect(image.rect(), glow);
      }
    }

    QImage soft = image;
    if (drewWallpaperOrArt && blurPercent_ > 0) {
      const int divisor = std::clamp(2 + qRound((blurPercent_ / 100.0) * 22.0), 2, 24);
      const QSize small(std::max(1, image.width() / divisor), std::max(1, image.height() / divisor));
      soft = image.scaled(small, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                  .scaled(image.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }

    // Translucent frosted glass tint scaled by the user's opacity setting.
    // In Wallpaper Glass mode, keep the veil neutral (detached from theme colors)
    // so the wallpaper shines directly through at the exact chosen opacity.
    QPainter tint(&soft);
    QColor glassTint = (wallpaperGlassEnabled_ || theme.isDefault)
        ? (isLight ? QColor(246, 248, 252) : QColor(6, 10, 18))
        : theme.windowBg;
    const qreal factor = drewWallpaperOrArt ? (opacityPercent_ / 100.0) : (opacityPercent_ / 100.0) * 0.55;
    glassTint.setAlpha(std::clamp(qRound(factor * 255.0), 0, 242));
    if (glassTint.alpha() > 0) {
      tint.fillRect(soft.rect(), glassTint);
    }

    // Subtle frosted-glass top sheen.
    QLinearGradient sheen(0, 0, 0, soft.height());
    sheen.setColorAt(0.0, isLight ? QColor(255, 255, 255, 38) : QColor(255, 255, 255, 16));
    sheen.setColorAt(0.35, QColor(255, 255, 255, 0));
    sheen.setColorAt(1.0, isLight ? QColor(255, 255, 255, 14) : QColor(0, 0, 0, 18));
    tint.fillRect(soft.rect(), sheen);
    tint.end();

    backdropCache_ = QPixmap::fromImage(soft);
    backdropCacheKey_ = key;
  }

  // Live glass: the page under the panel, blurred and tinted like the
  // wallpaper; where no page lies under the panel the wallpaper shows.
  const QPixmap live = liveGlass_->render(
      [&](QPainter &p) {
        p.drawPixmap(QPoint(), backdropCache_, QRect(sourceOffset, size()).intersected(backdropCache_.rect()));
      },
      QStringLiteral("%1|%2,%3").arg(backdropCacheKey_).arg(sourceOffset.x()).arg(sourceOffset.y()),
      opacityPercent_, blurPercent_,
      dalinira::layout::LiveGlass::tint(wallpaperGlassEnabled_ || theme.isDefault, isLight, theme.windowBg),
      isLight);

  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  // The part of the cached image under the panel; while the panel slides in
  // from outside the window only its visible part has a source.
  const auto drawBackdrop = [&] {
    if (!live.isNull()) {
      painter.drawPixmap(0, 0, live);
      return;
    }
    const QRect source = QRect(sourceOffset, size()).intersected(backdropCache_.rect());
    if (source.isEmpty()) return;
    painter.drawPixmap(source.translated(-sourceOffset), backdropCache_, source);
  };
  if (floating) {
    QPainterPath clip;
    clip.addRoundedRect(QRectF(rect()), 12.0, 12.0);
    painter.setClipPath(clip);
    drawBackdrop();
    painter.setClipping(false);
    QColor border = (wallpaperGlassEnabled_ || theme.isDefault)
        ? (isLight ? QColor(0, 0, 0, 34) : QColor(255, 255, 255, 34))
        : theme.accentSoftBorder;
    if (!border.isValid()) border = isLight ? QColor(0, 0, 0, 34) : QColor(255, 255, 255, 34);
    painter.setPen(QPen(border, 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 11.5, 11.5);
  } else {
    drawBackdrop();
    QColor edgeCol = (wallpaperGlassEnabled_ || theme.isDefault)
        ? (isLight ? QColor(0, 0, 0, 30) : QColor(255, 255, 255, 26))
        : theme.border;
    if (!edgeCol.isValid()) edgeCol = isLight ? QColor(0, 0, 0, 30) : QColor(255, 255, 255, 26);
    else if (!wallpaperGlassEnabled_ && !theme.isDefault) edgeCol.setAlpha(isLight ? 90 : 72);
    painter.setPen(edgeCol);
    const int edge = onRight_ ? 0 : width() - 1;
    painter.drawLine(edge, 0, edge, height());
  }
}

bool BrowserSidePanel::event(QEvent *event) {
  // The layout controller marks the floating overlay card ("floatingCard").
  if (event->type() == QEvent::DynamicPropertyChange &&
      static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName() == "floatingCard") {
    style()->unpolish(this);
    style()->polish(this);
    updateCardShape();
  }
  if (event->type() == QEvent::Hide && (hoverRow_ || hoverResume_.queued)) endTabHover();
  return QWidget::event(event);
}

void BrowserSidePanel::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  updateCardShape();
}

// Over a Gecko page the panel is a native window, which cannot be
// translucent: its rounded corners need a window shape.
void BrowserSidePanel::updateCardShape() {
  if (property("floatingCard").toBool() && internalWinId()) {
    QPainterPath path;
    path.addRoundedRect(QRectF(rect()), 12, 12);
    setMask(QRegion(path.toFillPolygon().toPolygon()));
  } else if (!mask().isEmpty()) {
    clearMask();
  }
}

void BrowserSidePanel::setTabs(const QStringList &tabTitles, int activeIndex) {
  QVector<SidePanelTabInfo> tabs;
  tabs.reserve(tabTitles.size());
  for (const QString &title : tabTitles) tabs.push_back({0, title, QIcon(), false});
  setTabs(tabs, activeIndex);
}

void BrowserSidePanel::setQuickAccess(const QVector<SidePanelQuickAccessItem> &items) {
  quickAccess_->setItems(items);
}

void BrowserSidePanel::setBookmarks(const QVector<SidePanelBookmarkNode> &roots) {
  bookmarks_->setRoots(roots);  // shows the list when anything is saved
  bookmarksHaveRoots_ = !roots.isEmpty();
  if (!bookmarksEnabled_) bookmarks_->hide();
}

void BrowserSidePanel::setBookmarksEnabled(bool enabled) {
  bookmarksEnabled_ = enabled;
  bookmarks_->setVisible(enabled && bookmarksHaveRoots_);
}

void BrowserSidePanel::setBookmarkIcon(const QUrl &url, const QIcon &icon) {
  bookmarks_->setIconForHost(url, icon);
}

void BrowserSidePanel::setTabIcon(int index, const QIcon &icon) {
  const int listRow = rowForTabIndex(index);
  if (listRow < 0) return;
  auto *row = tabList_->itemWidget(tabList_->item(listRow));
  if (!row) return;
  if (auto *label = row->findChild<QLabel *>(QStringLiteral("sidePanelTabIcon")))
    label->setPixmap(icon.pixmap(16, 16, row->property("sleeping").toBool() ? QIcon::Disabled : QIcon::Normal));
}

// Item data: UserRole tab id, +1 title, +2 "group" on a folder header, +3 the
// row's group id (header and grouped tab), +4 the tab index, +5 hidden by the
// caller (a pinned or saved-site tab shown elsewhere).
namespace {
constexpr int kTabIdRole = Qt::UserRole;
constexpr int kTitleRole = Qt::UserRole + 1;
constexpr int kKindRole = Qt::UserRole + 2;
constexpr int kGroupRole = Qt::UserRole + 3;
constexpr int kTabIndexRole = Qt::UserRole + 4;
constexpr int kHiddenRole = Qt::UserRole + 5;
}  // namespace

void BrowserSidePanel::setTabs(const QVector<SidePanelTabInfo> &tabs, int activeIndex) {
  setTabs(tabs, activeIndex, {});
}

QWidget *BrowserSidePanel::createGroupHeader(const SidePanelGroupInfo &group, int tabCount) {
  const QString name = group.name.trimmed().isEmpty() ? I18n::text(QStringLiteral("tabgroup.unnamed")) : group.name;
  auto *header = new QWidget(tabList_);
  header->setObjectName(QStringLiteral("sidePanelGroupHeader"));
  header->setProperty("sidePanelGroupId", group.id.toString());
  header->setProperty("collapsed", group.collapsed);
  header->setCursor(Qt::PointingHandCursor);
  header->setToolTip(name);
  header->installEventFilter(this);
  auto *layout = new QHBoxLayout(header);
  layout->setContentsMargins(4, 2, 6, 2);
  layout->setSpacing(6);
  auto *arrow = new QLabel(group.collapsed ? QString::fromUtf8("▸") : QString::fromUtf8("▾"), header);
  arrow->setObjectName(QStringLiteral("sidePanelGroupArrow"));
  arrow->setFixedWidth(12);
  layout->addWidget(arrow);
  auto *dot = new QLabel(header);
  dot->setObjectName(QStringLiteral("sidePanelGroupDot"));
  dot->setFixedSize(10, 10);
  dot->setStyleSheet(QStringLiteral("background:%1; border-radius:5px;")
                         .arg(group.color.isValid() ? group.color.name() : QStringLiteral("#757b82")));
  layout->addWidget(dot);
  auto *label = new QLabel(QStringLiteral("%1 (%2)").arg(name).arg(tabCount), header);
  label->setObjectName(QStringLiteral("sidePanelGroupTitle"));
  label->setTextInteractionFlags(Qt::NoTextInteraction);
  layout->addWidget(label, 1);
  return header;
}

void BrowserSidePanel::setTabs(const QVector<SidePanelTabInfo> &tabs, int activeIndex,
                               const QVector<SidePanelGroupInfo> &groups) {
  updating_ = true;
  if (hoverRow_) suspendTabHoverForRebuild();  // the hovered row is about to be replaced
  tabList_->clear();
  groups_ = groups;
  tabRows_.clear();
  tabRows_.reserve(tabs.size());
  const auto groupInfo = [&groups](const QUuid &id) -> const SidePanelGroupInfo * {
    if (id.isNull()) return nullptr;
    for (const auto &group : groups) if (group.id == id) return &group;
    return nullptr;
  };
  for (int i = 0; i < tabs.size(); ++i) {
    const SidePanelGroupInfo *group = groupInfo(tabs[i].groupId);
    // A folder header before each run of one group's tabs.
    // A folder whose tabs are all in another workspace shows no header.
    int runLength = 0, shownInRun = 0;
    if (group && (i == 0 || tabs[i - 1].groupId != tabs[i].groupId))
      for (int j = i; j < tabs.size() && tabs[j].groupId == tabs[i].groupId; ++j) {
        ++runLength;
        if (!tabs[j].workspaceHidden) ++shownInRun;
      }
    if (group && shownInRun > 0) {
      auto *headerItem = new QListWidgetItem(tabList_);
      headerItem->setData(kKindRole, QStringLiteral("group"));
      headerItem->setData(kGroupRole, group->id.toString());
      headerItem->setFlags(headerItem->flags() & ~Qt::ItemIsSelectable);
      headerItem->setSizeHint(QSize(0, 28));
      headerItem->setData(Qt::AccessibleTextRole, group->name.trimmed().isEmpty()
                                                      ? I18n::text(QStringLiteral("tabgroup.unnamed"))
                                                      : group->name);
      tabList_->setItemWidget(headerItem, createGroupHeader(*group, runLength));
    }
    const QString title = tabs[i].title.isEmpty() ? I18n::text(QStringLiteral("menu.new_tab")) : tabs[i].title;
    // The item supplies selection geometry only. Icon and title are painted by
    // the row widget below; leaving them on the item paints both layers.
    auto *item = new QListWidgetItem(tabList_);
    item->setData(kTabIdRole, QVariant::fromValue<qulonglong>(tabs[i].id));
    item->setData(kTitleRole, title);
    item->setData(kTabIndexRole, i);
    item->setData(kHiddenRole, tabs[i].hidden);
    if (group) item->setData(kGroupRole, group->id.toString());
    item->setSizeHint(QSize(0, 32));
    item->setToolTip(title);
    tabRows_.push_back(tabList_->count() - 1);
    // Screen readers get the tab title, with its sleeping state.
    QString accessible = tabs[i].sleeping
                             ? QStringLiteral("%1 (%2)").arg(title, I18n::text(QStringLiteral("sidepanel.tab_sleeping")))
                             : title;
    if (tabs[i].containerColor.isValid() && !tabs[i].containerName.isEmpty())
      accessible += QStringLiteral(", ") + I18n::text(QStringLiteral("containers.tab_accessible")).arg(tabs[i].containerName);
    item->setData(Qt::AccessibleTextRole, accessible);
    auto *row = new QWidget(tabList_);
    row->setObjectName(QStringLiteral("sidePanelTabRow"));
    row->setProperty("sleeping", tabs[i].sleeping);
    row->setProperty("grouped", group != nullptr);
    row->installEventFilter(this);
    auto *rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(group ? 21 : 7, 2, 3, 2);  // a folder's tabs are indented
    rowLayout->setSpacing(7);
    if (tabs[i].containerColor.isValid()) {
      // The container: a short colored bar at the row's left edge (out of
      // the layout, so the row's contents do not move).
      auto *mark = new QWidget(row);
      mark->setObjectName(QStringLiteral("sidePanelTabContainerMark"));
      mark->setAttribute(Qt::WA_TransparentForMouseEvents);
      mark->setToolTip(tabs[i].containerName);
      mark->setStyleSheet(QStringLiteral("background:%1;border-radius:1px;").arg(tabs[i].containerColor.name()));
      mark->setGeometry(group ? 15 : 1, 7, 3, 18);
    }
    auto *icon = new QLabel(row);
    icon->setObjectName(QStringLiteral("sidePanelTabIcon"));
    icon->setFixedSize(18, 18);
    icon->setPixmap(tabs[i].icon.pixmap(16, 16, tabs[i].sleeping ? QIcon::Disabled : QIcon::Normal));
    rowLayout->addWidget(icon);
    auto *label = new QLabel(title, row);
    label->setObjectName(QStringLiteral("sidePanelTabTitle"));
    label->setTextInteractionFlags(Qt::NoTextInteraction);
    label->setProperty("sleeping", tabs[i].sleeping);
    if (tabs[i].sleeping) label->setToolTip(I18n::text(QStringLiteral("sidepanel.tab_sleeping")));
    rowLayout->addWidget(label, 1);
    auto *close = new QToolButton(row);
    close->setObjectName(QStringLiteral("sidePanelTabClose"));
    close->setText(QString::fromUtf8("×"));
    close->setToolTip(I18n::text(QStringLiteral("common.close")));
    close->setAccessibleName(I18n::text(QStringLiteral("sidepanel.close_tab")).arg(title));
    close->setFixedSize(22, 22);
    connect(close, &QToolButton::clicked, this, [this, item] {
      const int index = item->data(kTabIndexRole).toInt();
      if (index >= 0 && index < tabCount()) emit tabCloseRequested(index);
    });
    rowLayout->addWidget(close);
    tabList_->setItemWidget(item, row);
  }
  activeIndex_ = activeIndex;
  applyRowVisibility();
  if (const int row = rowForTabIndex(activeIndex); row >= 0) {
    tabList_->setCurrentRow(row);
    if (!tabList_->item(row)->isHidden()) tabList_->scrollToItem(tabList_->item(row));
  }
  updating_ = false;
}

void BrowserSidePanel::applyRowVisibility() {
  for (int row = 0; row < tabList_->count(); ++row) {
    QListWidgetItem *item = tabList_->item(row);
    if (item->data(kKindRole).toString() == QLatin1String("group")) continue;
    bool hidden = item->data(kHiddenRole).toBool();
    const QUuid group = QUuid::fromString(item->data(kGroupRole).toString());
    // A collapsed folder still shows its active tab.
    if (!hidden && !group.isNull() && item->data(kTabIndexRole).toInt() != activeIndex_)
      for (const auto &info : groups_)
        if (info.id == group) { hidden = info.collapsed; break; }
    item->setHidden(hidden);
  }
}

int BrowserSidePanel::tabIndexForRow(int row) const {
  if (!tabList_ || row < 0 || row >= tabList_->count()) return -1;
  const QVariant index = tabList_->item(row)->data(kTabIndexRole);
  return index.isValid() ? index.toInt() : -1;
}

int BrowserSidePanel::rowForTabIndex(int tabIndex) const {
  return tabIndex >= 0 && tabIndex < tabRows_.size() ? tabRows_[tabIndex] : -1;
}

int BrowserSidePanel::tabCount() const { return tabRows_.size(); }

QString BrowserSidePanel::tabTitle(int index) const {
  const int row = rowForTabIndex(index);
  return row >= 0 ? tabList_->item(row)->data(kTitleRole).toString() : QString();
}

void BrowserSidePanel::requestTabMove(int from, int to) {
  if (from < 0 || from >= tabCount() || to < 0 || to >= tabCount() || from == to) return;
  emit tabMoved(from, to);
}

void BrowserSidePanel::requestTabDrop(int fromTabIndex, int targetRow) {
  const int fromRow = rowForTabIndex(fromTabIndex);
  if (fromRow < 0 || targetRow < 0 || targetRow > tabList_->count() || targetRow == fromRow) return;
  const auto rowGroup = [this](int row) {
    return row < tabList_->count() ? QUuid::fromString(tabList_->item(row)->data(kGroupRole).toString()) : QUuid();
  };
  const QUuid sourceGroup = rowGroup(fromRow);
  const QUuid targetGroup = rowGroup(targetRow);
  if (!targetGroup.isNull() && targetGroup != sourceGroup) {
    emit tabGroupDropRequested(fromTabIndex, targetGroup);  // the window places it in the folder
    return;
  }
  // The tab index at the drop row (the last tab past the end).
  int target = tabCount() - 1;
  for (int row = targetRow; row < tabList_->count(); ++row)
    if (const int index = tabIndexForRow(row); index >= 0) { target = index; break; }
  if (!sourceGroup.isNull() && targetGroup.isNull()) emit tabGroupDropRequested(fromTabIndex, {});
  requestTabMove(fromTabIndex, target);
}

void BrowserSidePanel::requestTabDetach(int index, const QPoint &globalPosition) {
  if (index < 0 || index >= tabCount()) return;
  emit tabDetachRequested(index, globalPosition);
}

void BrowserSidePanel::setPageDropHandler(std::function<bool(int, QPoint)> handler) {
  pageDropHandler_ = std::move(handler);
}

void BrowserSidePanel::requestTabTransfer(BrowserSidePanel *source, int sourceIndex, int targetIndex) {
  if (!source || source == this || sourceIndex < 0 || sourceIndex >= source->tabCount()) return;
  emit tabTransferRequested(source, sourceIndex, qBound(0, targetIndex, tabCount()));
}

void BrowserSidePanel::setActiveTab(int activeIndex) {
  if (activeIndex == activeIndex_) return;
  activeIndex_ = activeIndex;
  updating_ = true;
  applyRowVisibility();  // a collapsed folder shows only its active tab
  if (const int row = rowForTabIndex(activeIndex); row >= 0) {
    tabList_->setCurrentRow(row);
    if (!tabList_->item(row)->isHidden()) tabList_->scrollToItem(tabList_->item(row));
  }
  updating_ = false;
}

} // namespace dalinira::layout
