#include "webapp/web_app_quick_launcher.h"

#include <QApplication>
#include <QBackingStore>
#include <QCursor>
#include <QEnterEvent>
#include <QHoverEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QPixmap>
#include <QRegion>
#include <QStyle>
#include <QTimer>
#include <QTransform>
#include <QVariantAnimation>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

#if defined(DALINIRA_QUICK_LAUNCHER_XCB)
#include <xcb/xcb.h>
#endif
#if defined(DALINIRA_QUICK_LAUNCHER_XCB_SHAPE)
#include <xcb/shape.h>
#endif

namespace dalinira::webapp {

namespace {
using Gesture = WebAppQuickLauncherSettings::Gesture;
using Edge = WebAppQuickLauncherSettings::Edge;
using Style = WebAppQuickLauncherSettings::Style;
constexpr int kDragThreshold = 12;
constexpr int kAnimationMs = 150;
constexpr int kWheelAnimationMs = 300;
constexpr int kMaxQueuedWheelSteps = 3;
constexpr int kHoverDelayMs = 180;
constexpr int kX11PointerFallbackMs = 250;
constexpr int kPagerSize = 26;
constexpr int kGap = 8;
constexpr qreal kArcWidth = 50;
// The brand-gradient outline of the arc, the panel and the item rings.
constexpr qreal kOutlineWidth = 1.5;
constexpr qreal kDegreesToRadians = 3.14159265358979323846 / 180.0;
const QColor kBrandNavy(0x11, 0x1b, 0x32);

QLinearGradient brandGradient(const QRectF &bounds) {
  QLinearGradient gradient(bounds.topLeft(), bounds.bottomLeft());
  gradient.setColorAt(0.0, QColor(0xff, 0xb9, 0x00));
  gradient.setColorAt(0.24, QColor(0xff, 0x65, 0x00));
  gradient.setColorAt(0.51, QColor(0xff, 0x00, 0x4e));
  gradient.setColorAt(0.77, QColor(0xc6, 0x00, 0xed));
  gradient.setColorAt(1.0, QColor(0x71, 0x00, 0xef));
  return gradient;
}

bool isWaylandPlatform() {
  return QGuiApplication::platformName().startsWith(QLatin1String("wayland"));
}

bool isX11Composited() {
  if (QGuiApplication::platformName() != QLatin1String("xcb")) return false;
  // XWayland always composites 32-bit ARGB top-level windows.
  if (!qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")) return true;
#if defined(DALINIRA_QUICK_LAUNCHER_XCB)
  auto *x11 = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QX11Application>() : nullptr;
  xcb_connection_t *conn = x11 ? x11->connection() : nullptr;
  if (!conn) return false;
  const char name[] = "_NET_WM_CM_S0";
  const xcb_intern_atom_cookie_t atomCookie = xcb_intern_atom(conn, 1, sizeof(name) - 1, name);
  std::unique_ptr<xcb_intern_atom_reply_t, decltype(&std::free)> atomReply(
      xcb_intern_atom_reply(conn, atomCookie, nullptr), &std::free);
  if (!atomReply || atomReply->atom == XCB_ATOM_NONE) return false;
  const xcb_get_selection_owner_cookie_t ownerCookie = xcb_get_selection_owner(conn, atomReply->atom);
  std::unique_ptr<xcb_get_selection_owner_reply_t, decltype(&std::free)> ownerReply(
      xcb_get_selection_owner_reply(conn, ownerCookie, nullptr), &std::free);
  return ownerReply && ownerReply->owner != XCB_WINDOW_NONE;
#else
  return false;
#endif
}

void updateNativeStore(QWidget &widget, QEvent *event, std::unique_ptr<QBackingStore> &store) {
  if (event->type() != QEvent::WinIdChange) return;
  if (!isWaylandPlatform()) {
    // On non-composited X11 fallback, re-apply any XShape mask and schedule a
    // repaint once keepOverlayAboveNativePage() creates the native child window.
    if (widget.internalWinId()) {
      const QRegion currentMask = widget.mask();
      if (!currentMask.isEmpty()) widget.setMask(currentMask);
      widget.update();
    }
    return;
  }
  store.reset();
  auto *window = widget.internalWinId() ? widget.windowHandle() : nullptr;
  widget.setAttribute(Qt::WA_PaintOnScreen, window != nullptr);
  if (window) {
    store = std::make_unique<QBackingStore>(window);
    widget.update();
  }
}

template <class Paint>
void paintOverlay(QWidget &widget, QBackingStore *store, Paint draw) {
  if (!store) {
    QPainter painter(&widget);
    if (widget.testAttribute(Qt::WA_TranslucentBackground)) {
      painter.setCompositionMode(QPainter::CompositionMode_Source);
      painter.fillRect(widget.rect(), Qt::transparent);
      painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    }
    draw(painter);
    return;
  }
  if (!store->window()->isExposed() || widget.size().isEmpty()) return;
  // On Wayland an input mask leaves the pixels intact. Give each overlay its
  // own small alpha buffer so the embedded page shows through its corners.
  store->resize(widget.size());
  const QRegion region(widget.rect());
  store->beginPaint(region);
  {
    QPainter painter(store->paintDevice());
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(widget.rect(), Qt::transparent);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    draw(painter);
  }
  store->endPaint();
  store->flush(region);
}

QPainterPath arcShape(const QPainterPath &path) {
  QPainterPathStroker stroker;
  stroker.setWidth(kArcWidth);
  stroker.setCapStyle(Qt::RoundCap);
  return stroker.createStroke(path);
}

QRect centeredRect(const QPoint &center, int size) {
  QRect result(QPoint(), QSize(size, size));
  result.moveCenter(center);
  return result;
}

QPoint wheelItemCenter(const QPoint &center, qreal radius, qreal angle, bool leftEdge) {
  const int dx = qRound(radius * std::cos(angle * kDegreesToRadians));
  return center + QPoint(leftEdge ? dx : -dx, qRound(radius * std::sin(angle * kDegreesToRadians)));
}

QRect lerpRect(const QRect &from, const QRect &to, double t) {
  const auto mix = [t](int a, int b) { return static_cast<int>(std::lround(a + (b - a) * t)); };
  return QRect(mix(from.x(), to.x()), mix(from.y(), to.y()), mix(from.width(), to.width()),
               mix(from.height(), to.height()));
}
}  // namespace

class QuickLauncherArc final : public QWidget {
 public:
  // The arc takes the pointer over its band (and, floating, over the area it
  // encloses): the page under an open launcher must not see hover or clicks.
  explicit QuickLauncherArc(QWidget *parent, bool floating)
      : QWidget(parent, floating
                            ? (Qt::ToolTip | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint)
                            : Qt::Widget),
        floating_(floating) {
    setAttribute(Qt::WA_StyledBackground, false);
    // Composited X11/XWayland uses an override-redirect 32-bit ARGB window
    // (like TranslateBubblePopup) so curves stay smoothly anti-aliased instead
    // of 1-bit XShape-clipped. Native Wayland uses an ARGB per-widget
    // QBackingStore; non-composited X11 falls back to an opaque child + mask.
    if (floating_) {
      setAttribute(Qt::WA_TranslucentBackground);
      setAttribute(Qt::WA_ShowWithoutActivating);
#if defined(Q_OS_UNIX)
      setAttribute(Qt::WA_X11DoNotAcceptFocus);
#endif
    } else if (isWaylandPlatform()) {
      setAttribute(Qt::WA_TranslucentBackground);
      setAttribute(Qt::WA_DontCreateNativeAncestors);
    } else {
      setAttribute(Qt::WA_DontCreateNativeAncestors);
    }
  }

  void setPath(const QPainterPath &path, const QPoint &originOffset = QPoint()) {
    panelMode_ = false;
    const QPainterPath shape = arcShape(path);
    QRect bounds = shape.boundingRect().toAlignedRect();
    if (floating_ || isWaylandPlatform()) bounds = bounds.adjusted(-2, -2, 2, 2);
    const QRect targetGeometry = bounds.translated(originOffset);
    const QPainterPath local = path.translated(-bounds.topLeft());
    if (geometry() == targetGeometry && path_ == local) return;
    setGeometry(targetGeometry);
    path_ = local;
    const QRegion band(shape.translated(-bounds.topLeft()).toFillPolygon().toPolygon(), Qt::WindingFill);
    if (!floating_) {
      setMask(band);
    } else {
      // The band plus what it encloses (a ring's disc, an arc's segment):
      // the pointer inside the open launcher stays off the page.
      QPainterPath enclosed = local;
      enclosed.closeSubpath();
      enclosed.setFillRule(Qt::WindingFill);
      setInputRegion(band.united(QRegion(enclosed.toFillPolygon().toPolygon(), Qt::WindingFill)));
    }
    update();
  }

  void setPanel(const QRect &panelRect, const QPoint &originOffset = QPoint()) {
    panelMode_ = true;
    QRect bounds = panelRect;
    if (floating_ || isWaylandPlatform()) bounds = bounds.adjusted(-2, -2, 2, 2);
    const QRect targetGeometry = bounds.translated(originOffset);
    const QRect localPanel = panelRect.translated(-bounds.topLeft());
    if (geometry() == targetGeometry && panelRect_ == localPanel) return;
    setGeometry(targetGeometry);
    panelRect_ = localPanel;
    QPainterPath shape;
    shape.addRoundedRect(QRectF(localPanel), 20.0, 20.0);
    const QRegion panel(shape.toFillPolygon().toPolygon(), Qt::WindingFill);
    if (!floating_) setMask(panel);
    else setInputRegion(panel);
    update();
  }

 protected:
  bool event(QEvent *event) override {
    if (!floating_) updateNativeStore(*this, event, nativeStore_);
    const bool result = QWidget::event(event);
    if (floating_ && (event->type() == QEvent::Show || event->type() == QEvent::WinIdChange)) {
      applyInputRegion();
      // Mapping the window may reset its input shape: set it again after.
      QTimer::singleShot(0, this, [this] { applyInputRegion(); });
    }
    return result;
  }

  void paintEvent(QPaintEvent *) override {
    paintOverlay(*this, nativeStore_.get(), [this](QPainter &painter) {
      if (!testAttribute(Qt::WA_TranslucentBackground)) {
        painter.fillRect(rect(), brandGradient(rect()));
      }
      painter.setRenderHint(QPainter::Antialiasing);
      if (panelMode_) {
        const QRectF r = QRectF(panelRect_).adjusted(1.5, 1.5, -1.5, -1.5);
        QPainterPath outer;
        outer.addRoundedRect(r, 18.0, 18.0);
        painter.fillPath(outer, kBrandNavy);
        painter.setPen(QPen(QBrush(brandGradient(r)), kOutlineWidth));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(outer);
      } else {
        // The brand outline sits just inside the (aliased) widget mask, so the
        // mask never clips it into a jagged edge.
        painter.setPen(QPen(QBrush(brandGradient(rect())), kArcWidth - 1, Qt::SolidLine, Qt::RoundCap));
        painter.drawPath(path_);
        painter.setPen(QPen(QBrush(kBrandNavy), kArcWidth - 1 - 2 * kOutlineWidth, Qt::SolidLine,
                            Qt::RoundCap));
        painter.drawPath(path_);
      }
    });
  }

 private:
  void setInputRegion(const QRegion &region) {
    if (inputRegion_ == region) return;
    inputRegion_ = region;
    applyInputRegion();
  }

  // Floating (composited X11): an input-only X shape, so the ARGB window keeps
  // its anti-aliased edges while only the launcher's area takes the pointer.
  void applyInputRegion() {
    if (!floating_ || !internalWinId()) return;
#if defined(DALINIRA_QUICK_LAUNCHER_XCB_SHAPE)
    auto *x11 = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QX11Application>() : nullptr;
    xcb_connection_t *conn = x11 ? x11->connection() : nullptr;
    if (!conn) return;
    QList<xcb_rectangle_t> rects;
    rects.reserve(inputRegion_.rectCount());
    for (const QRect &r : inputRegion_)
      rects.push_back({static_cast<int16_t>(r.x()), static_cast<int16_t>(r.y()),
                       static_cast<uint16_t>(r.width()), static_cast<uint16_t>(r.height())});
    xcb_shape_rectangles(conn, XCB_SHAPE_SO_SET, XCB_SHAPE_SK_INPUT, XCB_CLIP_ORDERING_UNSORTED,
                         static_cast<xcb_window_t>(internalWinId()), 0, 0,
                         static_cast<uint32_t>(rects.size()), rects.constData());
    xcb_flush(conn);
#else
    // Without the X Shape extension headers: a bounding mask (aliased edges).
    if (mask() != inputRegion_) setMask(inputRegion_);
#endif
  }

  QPainterPath path_;
  QRect panelRect_;
  QRegion inputRegion_;
  bool panelMode_ = false;
  std::unique_ptr<QBackingStore> nativeStore_;
  bool floating_ = false;
};

// ---------------------------------------------------------------- orb

QuickLauncherOrb::QuickLauncherOrb(QWidget *parent, bool brandRing, bool floating)
    : QAbstractButton(parent), brandRing_(brandRing), floating_(floating) {
  if (floating_) {
    setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
#if defined(Q_OS_UNIX)
    setAttribute(Qt::WA_X11DoNotAcceptFocus);
#endif
  } else if (isWaylandPlatform()) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_DontCreateNativeAncestors);
  } else {
    setAttribute(Qt::WA_DontCreateNativeAncestors);
  }
  setAttribute(Qt::WA_StyledBackground, false);
  setAttribute(Qt::WA_Hover);
  setCursor(Qt::PointingHandCursor);
  setFocusPolicy(floating_ ? Qt::NoFocus : Qt::TabFocus);
}

QuickLauncherOrb::~QuickLauncherOrb() = default;

bool QuickLauncherOrb::event(QEvent *event) {
  if ((event->type() == QEvent::EnabledChange && !isEnabled()) || event->type() == QEvent::Hide)
    pointerDown_ = false;
  if (event->type() == QEvent::Hide && hovered_) {
    // A hidden button gets no Leave.
    hovered_ = false;
    emit hoverChanged(false);
  }
  if (!floating_) updateNativeStore(*this, event, nativeStore_);
  return QAbstractButton::event(event);
}

void QuickLauncherOrb::setHighlighted(bool highlighted) {
  if (highlighted_ == highlighted) return;
  highlighted_ = highlighted;
  update();
}

void QuickLauncherOrb::setHandle(bool handle) {
  if (handle_ == handle) return;
  handle_ = handle;
  updateShape();
  update();
}

QPainterPath QuickLauncherOrb::shapePath() const {
  QPainterPath path;
  const QRectF r(rect());
  if (handle_ || width() < height() - 4) {
    const double radius = std::min(r.width(), r.height()) / 2.0;
    path.addRoundedRect(r, radius, radius);
  } else {
    path.addEllipse(r);
  }
  return path;
}

bool QuickLauncherOrb::containsPoint(const QPoint &localPos) const {
  if (!rect().contains(localPos)) return false;
  if (!mask().isEmpty()) return mask().contains(localPos);
  return shapePath().contains(QPointF(localPos));
}

void QuickLauncherOrb::updateShape() {
  if (floating_ || isWaylandPlatform()) {
    if (!mask().isEmpty()) clearMask();
    return;
  }
  if (width() <= 0 || height() <= 0) {
    if (!mask().isEmpty()) clearMask();
    return;
  }
  const QRegion shape(shapePath().toFillPolygon().toPolygon());
  if (mask() != shape) setMask(shape);
}

void QuickLauncherOrb::resizeEvent(QResizeEvent *event) {
  QAbstractButton::resizeEvent(event);
  updateShape();
}

void QuickLauncherOrb::paintEvent(QPaintEvent *) {
  paintOverlay(*this, nativeStore_.get(), [this](QPainter &painter) {
    if (!testAttribute(Qt::WA_TranslucentBackground)) {
      // Fill the masked rect with the orb's outer color so non-composited X11
      // native child windows never bleed system palette or uninitialized pixels.
      painter.fillRect(rect(), brandRing_ ? QBrush(brandGradient(rect())) : QBrush(kBrandNavy));
    }
    paintOrb(painter);
  });
}

void QuickLauncherOrb::paintOrb(QPainter &painter) {
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
  const bool pill = handle_ || width() < height() - 4;
  QPainterPath path;
  if (pill) {
    const double radius = std::min(r.width(), r.height()) / 2.0;
    path.addRoundedRect(r, radius, radius);
  } else {
    path.addEllipse(r);
  }
  // A hovered platform item shows the brand ring around its icon instead of
  // a lighter fill; the orb and the paging buttons (already ringed) lighten.
  const bool hoverRing = hovered_ && !brandRing_ && !pill;
  const QColor fill = isDown() || (hovered_ && brandRing_) ? kBrandNavy.lighter(124)
                    : highlighted_ ? kBrandNavy.lighter(115) : kBrandNavy;
  const bool ringed = brandRing_ || highlighted_ || hoverRing;
  if (ringed) {
    painter.fillPath(path, brandGradient(r));
    if (!pill && r.width() > 6) {
      const qreal inset = 0.5 + (width() < 32 ? 1.25 : kOutlineWidth);
      painter.setBrush(fill);
      painter.setPen(Qt::NoPen);
      painter.drawEllipse(r.adjusted(inset, inset, -inset, -inset));
    }
  } else {
    painter.fillPath(path, fill);
  }
  if (hasFocus() || !ringed) {
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(hasFocus() ? QColor(0xff, 0xd7, 0x69) : QColor(0x35, 0x42, 0x5f),
                        hasFocus() ? 2.0 : 1.0));
    painter.drawPath(path);
  }
  if (!pill && !icon().isNull() && width() > 16) {
    const int side = width() * 3 / 5;
    const QRect iconRect = centeredRect(rect().center(), side);
    QPixmap pixmap = icon().pixmap(iconRect.size(), devicePixelRatioF());
    if (symbolicIcon_ && !pixmap.isNull()) {
      QPainter tint(&pixmap);
      tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
      tint.fillRect(QRectF(QPointF(), pixmap.deviceIndependentSize()),
                    isEnabled() ? QColor(0xf6, 0xf8, 0xff) : QColor(0x82, 0x8e, 0xa9));
    }
    painter.drawPixmap(iconRect, pixmap);
  }
}

void QuickLauncherOrb::enterEvent(QEnterEvent *event) {
  const bool changed = !hovered_;
  hovered_ = true;
  update();
  QAbstractButton::enterEvent(event);
  if (changed) emit hoverChanged(true);
}

void QuickLauncherOrb::leaveEvent(QEvent *event) {
  const bool changed = hovered_;
  hovered_ = false;
  update();
  QAbstractButton::leaveEvent(event);
  if (changed) emit hoverChanged(false);
}

void QuickLauncherOrb::keyPressEvent(QKeyEvent *event) {
  if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
    if (!event->isAutoRepeat()) click();
    event->accept();
    return;
  }
  QAbstractButton::keyPressEvent(event);
}

void QuickLauncherOrb::mousePressEvent(QMouseEvent *event) {
  if (event->button() == Qt::LeftButton && isEnabled()) {
    pointerDown_ = true;
    emit pointerPressed(event->position().toPoint());
  }
  event->accept();
}

void QuickLauncherOrb::mouseMoveEvent(QMouseEvent *event) {
  if (event->buttons() & Qt::LeftButton) emit pointerDragged(event->position().toPoint());
  event->accept();
}

void QuickLauncherOrb::mouseReleaseEvent(QMouseEvent *event) {
  if (event->button() == Qt::LeftButton && pointerDown_) {
    pointerDown_ = false;
    emit pointerReleased(event->position().toPoint());
  }
  event->accept();
}

// ---------------------------------------------------------------- launcher

WebAppQuickLauncher::WebAppQuickLauncher(QWidget *host, QWidget *area, QObject *parent)
    : QObject(parent), host_(host), area_(area), useFloatingOverlay_(isX11Composited()) {
  arc_ = new QuickLauncherArc(host, useFloatingOverlay_);
  arc_->setObjectName(QStringLiteral("webAppQuickLauncherArc"));
  arc_->hide();
  orb_ = new QuickLauncherOrb(host, true, useFloatingOverlay_);
  orb_->setSymbolicIcon(true);
  orb_->setObjectName(QStringLiteral("webAppQuickLauncherOrb"));
  orb_->hide();
  previous_ = new QuickLauncherOrb(host, true, useFloatingOverlay_);
  next_ = new QuickLauncherOrb(host, true, useFloatingOverlay_);
  previous_->setObjectName(QStringLiteral("webAppQuickLauncherPrevious"));
  next_->setObjectName(QStringLiteral("webAppQuickLauncherNext"));
  // Tooltips and accessible names come from setPageToolTips() (localized).
  for (auto *button : {previous_, next_}) {
    button->setSymbolicIcon(true);
    button->hide();
    connect(button, &QuickLauncherOrb::pointerReleased, button, [button](const QPoint &localPos) {
      if (button->rect().adjusted(-6, -6, 6, 6).contains(localPos)) button->click();
    });
  }
  connect(previous_, &QAbstractButton::clicked, this, [this] { changePage(-1); });
  connect(next_, &QAbstractButton::clicked, this, [this] { changePage(1); });

  hideTimer_ = new QTimer(this);
  hideTimer_->setSingleShot(true);
  connect(hideTimer_, &QTimer::timeout, this, [this] {
    if (pressActive_ || wheelDirection_ || !behavior_.autoHide || fullscreenHandle_) return;
    const QPoint pos = currentPointerHostPos();
    if (pointerOverButtonsHost(pos) || (state_ == State::Near && pointerNearEdgeHost(pos))) return;
    setState(State::Idle);
  });

  hoverTimer_ = new QTimer(this);
  hoverTimer_->setSingleShot(true);
  hoverTimer_->setInterval(kHoverDelayMs);
  connect(hoverTimer_, &QTimer::timeout, this, [this] {
    const QPoint pos = currentPointerHostPos();
    if (!pressActive_ && !hoverSuppressed_ && QGuiApplication::mouseButtons() == Qt::NoButton &&
        (pointerNearEdgeHost(pos) || pointerHitsButtonHost(pos))) expand();
  });

  // Native Wayland delivers the embedded page's pointer events through its
  // QWindow. The foreign X11 child can miss those events.
  pollTimer_ = new QTimer(this);
  pollTimer_->setInterval(kX11PointerFallbackMs);
  connect(pollTimer_, &QTimer::timeout, this, [this] {
    if (QGuiApplication::mouseButtons() == Qt::NoButton) updatePointer(QCursor::pos());
  });

  animation_ = new QVariantAnimation(this);
  animation_->setDuration(kAnimationMs);
  animation_->setEasingCurve(QEasingCurve::OutCubic);

  wheelAnimation_ = new QVariantAnimation(this);
  wheelAnimation_->setDuration(kWheelAnimationMs);
  wheelAnimation_->setStartValue(0.0);
  wheelAnimation_->setEndValue(1.0);
  wheelAnimation_->setEasingCurve(QEasingCurve::InOutCubic);
  connect(wheelAnimation_, &QVariantAnimation::valueChanged, this,
          [this](const QVariant &value) { paintWheelStep(value.toReal()); });
  connect(wheelAnimation_, &QVariantAnimation::finished, this, &WebAppQuickLauncher::finishWheelStep);

  connect(orb_, &QuickLauncherOrb::pointerPressed, this, [this](const QPoint &localPos) {
    pressActive_ = true;
    dragging_ = false;
    openedByDrag_ = false;
    pressHostPos_ = widgetToHost(orb_, localPos);
    lastHostPos_ = pressHostPos_;
    hasLastHostPos_ = true;
    pressFraction_ = fraction_;
    hideTimer_->stop();
    hoverTimer_->stop();
  });
  connect(orb_, &QuickLauncherOrb::pointerDragged, this, [this](const QPoint &localPos) {
    if (!pressActive_) return;
    const QPoint hostPos = widgetToHost(orb_, localPos);
    lastHostPos_ = hostPos;
    hasLastHostPos_ = true;
    const QPoint delta = hostPos - pressHostPos_;
    const int inward = behavior_.edge == Edge::Left ? delta.x() : -delta.x();
    if (openedByDrag_) return;
    if (!dragging_ && behavior_.gesture == Gesture::Drag && state_ != State::Expanded &&
        inward >= 16 && inward >= std::abs(delta.y())) {
      openedByDrag_ = true;
      expand();
      return;
    }
    if (!dragging_ && (std::abs(delta.y()) < kDragThreshold || std::abs(delta.y()) < std::abs(delta.x()))) return;
    dragging_ = true;
    const QRect area = areaRect();
    const int travel = std::max(1, area.height() - kOrbSize - 2 * kEdgeMargin);
    setVerticalFraction(pressFraction_ + static_cast<double>(delta.y()) / travel);
  });
  connect(orb_, &QuickLauncherOrb::pointerReleased, this, [this](const QPoint &localPos) {
    if (!pressActive_) return;
    pressActive_ = false;
    const QPoint hostPos = widgetToHost(orb_, localPos);
    if (dragging_) {
      dragging_ = false;
      emit verticalFractionChanged(fraction_);
      updatePointerHost(hostPos);
      return;
    }
    const bool clickOpens = behavior_.gesture != Gesture::Drag || state_ == State::Expanded;
    if (!openedByDrag_ && clickOpens && orb_->rect().adjusted(-6, -6, 6, 6).contains(localPos)) orb_->click();
    updatePointerHost(hostPos);
  });
  connect(orb_, &QAbstractButton::clicked, this, [this] {
    if (state_ == State::Expanded) collapse();
    else expand();
  });

  qApp->installEventFilter(this);
  if (area_) area_->installEventFilter(this);
  if (host_) host_->installEventFilter(this);
  applyState(false);
  syncPointerFallback();
}

WebAppQuickLauncher::~WebAppQuickLauncher() {
  if (qApp) qApp->removeEventFilter(this);
}

void WebAppQuickLauncher::setItems(const QVector<Item> &items) {
  resetWheel();
  animation_->stop();
  for (const auto *button : std::as_const(itemButtons_)) {
    homeRects_.remove(button);
    hoverGrowth_.remove(button);
  }
  qDeleteAll(itemButtons_);
  itemButtons_.clear();
  items_ = items;
  firstItem_ = 0;
  pageCapacity_ = 0;
  for (const Item &item : items_) {
    auto *button = new QuickLauncherOrb(host_, false, useFloatingOverlay_);
    button->setObjectName(QStringLiteral("webAppQuickLauncherItem_") + item.id);
    button->setIcon(item.icon);
    button->setSymbolicIcon(item.symbolicIcon);
    button->setHighlighted(item.highlighted);
    button->setToolTip(item.toolTip);
    button->setAccessibleName(item.toolTip);
    button->hide();
    connect(button, &QuickLauncherOrb::pointerReleased, button, [button](const QPoint &localPos) {
      if (button->rect().adjusted(-6, -6, 6, 6).contains(localPos)) button->click();
    });
    connect(button, &QuickLauncherOrb::hoverChanged, this,
            [this, button](bool hovered) { setItemHovered(button, hovered); });
    connect(button, &QAbstractButton::clicked, this, [this, id = item.id, button] {
      if (state_ != State::Expanded || wheelDirection_ || !button->isVisible()) return;
      if (button->hasFocus()) orb_->setFocus(Qt::OtherFocusReason);
      collapse();
      emit itemTriggered(id, button);
    });
    itemButtons_.push_back(button);
  }
  applyState(false);
}

void WebAppQuickLauncher::setMainIcons(const QIcon &openIcon, const QIcon &closeIcon) {
  openIcon_ = openIcon;
  closeIcon_ = closeIcon;
  applyState(false);
}

void WebAppQuickLauncher::setMainToolTips(const QString &open, const QString &close) {
  openToolTip_ = open;
  closeToolTip_ = close;
  applyState(false);
}

void WebAppQuickLauncher::setPageToolTips(const QString &previous, const QString &next) {
  previous_->setToolTip(previous);
  previous_->setAccessibleName(previous);
  next_->setToolTip(next);
  next_->setAccessibleName(next);
}

void WebAppQuickLauncher::setOverlayHook(std::function<void(QWidget *)> hook) {
  overlayHook_ = std::move(hook);
  applyState(false);
}

void WebAppQuickLauncher::setSuspended(bool suspended) {
  if (suspended_ == suspended) return;
  suspended_ = suspended;
  state_ = restingState();
  if (suspended_) {
    firstItem_ = 0;
    hideTimer_->stop();
    hoverTimer_->stop();
    pressActive_ = false;
  }
  applyState(false);
  syncPointerFallback();
}

void WebAppQuickLauncher::setBehavior(const WebAppQuickLauncherSettings::Behavior &behavior, bool fullscreenHandle) {
  if (behavior_ == behavior && fullscreenHandle_ == fullscreenHandle) return;
  behavior_ = behavior;
  fullscreenHandle_ = fullscreenHandle;
  hideTimer_->stop();
  hoverTimer_->stop();
  pressActive_ = false;
  hoverSuppressed_ = false;
  orb_->setEnabled(!fullscreenHandle_);
  state_ = restingState();
  applyState(false);
  syncPointerFallback();
}

void WebAppQuickLauncher::setVerticalFraction(double fraction) {
  const double next = std::isfinite(fraction) ? std::clamp(fraction, 0.0, 1.0) : 0.5;
  if (fraction_ == next) return;
  fraction_ = next;
  if (animation_->state() == QAbstractAnimation::Running) animation_->stop();
  applyState(false);
}

void WebAppQuickLauncher::expand() {
  if (suspended_ || fullscreenHandle_ || fanLayout().items.isEmpty()) return;
  setState(State::Expanded);
}

void WebAppQuickLauncher::collapse() {
  if (state_ != State::Expanded) return;
  hoverSuppressed_ = true;
  const QPoint pos = currentPointerHostPos();
  setState(pointerNearEdgeHost(pos) || pointerOverButtonsHost(pos) ? State::Near : restingState());
}

QuickLauncherOrb *WebAppQuickLauncher::itemButton(const QString &id) const {
  for (int i = 0; i < items_.size(); ++i)
    if (items_.at(i).id == id) return itemButtons_.value(i);
  return nullptr;
}

QRect WebAppQuickLauncher::areaRect() const {
  if (!host_ || !area_) return {};
  return QRect(area_->mapTo(host_, QPoint(0, 0)), area_->size());
}

int WebAppQuickLauncher::centerY() const {
  const QRect area = areaRect();
  const int top = area.top() + kEdgeMargin + kOrbSize / 2;
  const int bottom = area.bottom() - kEdgeMargin - kOrbSize / 2;
  if (bottom <= top) return area.center().y();
  return top + static_cast<int>(std::lround((bottom - top) * fraction_));
}

QRect WebAppQuickLauncher::orbRect(State state) const {
  return state == State::Expanded ? fanLayout().orb : fromRightEdge(rightOrbRect(state));
}

QRect WebAppQuickLauncher::rightOrbRect(State state) const {
  const QRect area = areaRect();
  if (area.isEmpty()) return {};
  const int cy = centerY();
  const int size = std::min({kOrbSize, area.width(), area.height()});
  const int edge = std::min(kEdgeMargin, area.width() - size);
  if (state == State::Idle)
    return QRect(area.right() - std::min(kHandleWidth + 2, area.width()) + 1,
                 cy - (size - 1) / 2, std::min(kHandleWidth, area.width()), size);
  return centeredRect(QPoint(area.right() - edge - size / 2, cy), size);
}

QRect WebAppQuickLauncher::fromRightEdge(const QRect &rect) const {
  return behavior_.edge == Edge::Left && !rect.isEmpty()
      ? QStyle::visualRect(Qt::RightToLeft, areaRect(), rect) : rect;
}

WebAppQuickLauncher::State WebAppQuickLauncher::restingState() const {
  return suspended_ || fullscreenHandle_ || behavior_.autoHide ? State::Idle : State::Near;
}

QRect WebAppQuickLauncher::itemRect(int index) const {
  if (index < 0 || index >= items_.size()) return {};
  const auto layout = fanLayout();
  return layout.items.value(wrappedItem(index - firstItem_));
}

WebAppQuickLauncher::FanLayout WebAppQuickLauncher::fanLayout() const {
  const QRect area = areaRect();
  const QRect orb = rightOrbRect(State::Near);
  if (area.isEmpty() || items_.isEmpty()) {
    FanLayout empty;
    empty.orb = fromRightEdge(orb);
    return empty;
  }

  const auto finalizeLayout = [&](FanLayout &layout, const QRect &bounds) {
    const int dy = std::clamp(0, area.top() - bounds.top(), area.bottom() - bounds.bottom());
    layout.wheelCenter = layout.orb.center() + QPoint(0, dy);
    if (behavior_.edge == Edge::Left)
      layout.wheelCenter.setX(area.left() + area.right() - layout.wheelCenter.x() - 1);
    layout.orb = fromRightEdge(layout.orb.translated(0, dy));
    for (QRect &rect : layout.items) rect = fromRightEdge(rect.translated(0, dy));
    if (!layout.panel.isEmpty()) {
      layout.panel = fromRightEdge(layout.panel.translated(0, dy));
    } else {
      layout.arc.translate(0, dy);
      if (behavior_.edge == Edge::Left)
        layout.arc = QTransform(-1, 0, 0, 1, area.left() + area.right(), 0).map(layout.arc);
    }
    if (!layout.previous.isEmpty()) {
      layout.previous = fromRightEdge(layout.previous.translated(0, dy));
      layout.next = fromRightEdge(layout.next.translated(0, dy));
      if (behavior_.edge == Edge::Left) std::swap(layout.previous, layout.next);
    }
  };

  if (behavior_.style == Style::Vertical) {
    constexpr int kMaxVertical = 6;
    constexpr int kStep = kItemSize + 8;
    for (int count = std::min<int>(kMaxVertical, items_.size()); count > 0; --count) {
      FanLayout layout;
      layout.supportsWheel = false;
      layout.orb = orb;
      QRect bounds = orb;
      const int colCenterX = orb.left() - kGap - kItemSize / 2 - 4;
      const int totalSpan = (count - 1) * kStep;
      const int topCenterY = orb.center().y() - totalSpan / 2;
      for (int slot = 0; slot < count; ++slot) {
        const QPoint center(colCenterX, topCenterY + slot * kStep);
        layout.items.push_back(centeredRect(center, kItemSize));
        bounds = bounds.united(layout.items.back());
      }
      if (count == 1) {
        layout.arc.moveTo(colCenterX, topCenterY - 1);
        layout.arc.lineTo(colCenterX, topCenterY + 1);
      } else {
        layout.arc.moveTo(colCenterX, topCenterY);
        layout.arc.lineTo(colCenterX, topCenterY + totalSpan);
      }
      bounds = bounds.united(arcShape(layout.arc).boundingRect().toAlignedRect());
      if (count < items_.size()) {
        const int left = colCenterX - kPagerSize - kGap / 2;
        const int top = bounds.bottom() + kGap + 1;
        layout.previous = QRect(left, top, kPagerSize, kPagerSize);
        layout.next = layout.previous.translated(kPagerSize + kGap, 0);
        bounds = bounds.united(layout.previous).united(layout.next);
      }
      if (bounds.left() < area.left() || bounds.right() > area.right() || bounds.height() > area.height())
        continue;
      finalizeLayout(layout, bounds);
      return layout;
    }
  } else if (behavior_.style == Style::Radial) {
    constexpr int kMaxRadial = 8;
    for (int count = std::min<int>(kMaxRadial, items_.size()); count > 0; --count) {
      FanLayout layout;
      layout.supportsWheel = false;
      const double step = 360.0 / count;
      const double minRadius = count <= 1 ? 56.0
          : std::max<double>(62.0, ((kItemSize + 8) / (2.0 * std::sin(step * kDegreesToRadians / 2.0))));
      const int insetRight = static_cast<int>(std::ceil(minRadius + kArcWidth / 2.0 + kEdgeMargin));
      const QPoint center(area.right() - insetRight, orb.center().y());
      layout.orb = centeredRect(center, kOrbSize);
      QRect bounds = layout.orb;
      for (int slot = 0; slot < count; ++slot) {
        const double angleDeg = -90.0 + slot * step;
        const QPoint itemCenter(center.x() + qRound(minRadius * std::cos(angleDeg * kDegreesToRadians)),
                                center.y() + qRound(minRadius * std::sin(angleDeg * kDegreesToRadians)));
        layout.items.push_back(centeredRect(itemCenter, kItemSize));
        bounds = bounds.united(layout.items.back());
      }
      const QRectF ring(center.x() - minRadius, center.y() - minRadius, 2 * minRadius, 2 * minRadius);
      layout.arc.addEllipse(ring);
      bounds = bounds.united(arcShape(layout.arc).boundingRect().toAlignedRect());
      if (count < items_.size()) {
        const int left = center.x() - kPagerSize - kGap / 2;
        const int top = bounds.bottom() + kGap + 1;
        layout.previous = QRect(left, top, kPagerSize, kPagerSize);
        layout.next = layout.previous.translated(kPagerSize + kGap, 0);
        bounds = bounds.united(layout.previous).united(layout.next);
      }
      if (bounds.left() < area.left() || bounds.right() > area.right() || bounds.height() > area.height())
        continue;
      finalizeLayout(layout, bounds);
      return layout;
    }
  } else if (behavior_.style == Style::Grid) {
    constexpr int kMaxGrid = 8;
    constexpr int kCols = 2;
    constexpr int kCellGap = 8;
    constexpr int kPad = 10;
    for (int count = std::min<int>(kMaxGrid, items_.size()); count > 0; --count) {
      FanLayout layout;
      layout.supportsWheel = false;
      layout.orb = orb;
      QRect bounds = orb;
      const int cols = std::min(kCols, count);
      const int rows = (count + cols - 1) / cols;
      const int panelW = kPad * 2 + cols * kItemSize + (cols - 1) * kCellGap;
      const int panelH = kPad * 2 + rows * kItemSize + (rows - 1) * kCellGap;
      const int panelRight = orb.left() - kGap;
      const QRect panelRect(panelRight - panelW + 1, orb.center().y() - panelH / 2, panelW, panelH);
      layout.panel = panelRect;
      bounds = bounds.united(panelRect);
      for (int slot = 0; slot < count; ++slot) {
        const int col = slot % cols;
        const int row = slot / cols;
        const int x = panelRect.left() + kPad + col * (kItemSize + kCellGap);
        const int y = panelRect.top() + kPad + row * (kItemSize + kCellGap);
        layout.items.push_back(QRect(x, y, kItemSize, kItemSize));
      }
      if (count < items_.size()) {
        const int left = panelRect.center().x() - kPagerSize - kGap / 2;
        const int top = panelRect.bottom() + kGap + 1;
        layout.previous = QRect(left, top, kPagerSize, kPagerSize);
        layout.next = layout.previous.translated(kPagerSize + kGap, 0);
        bounds = bounds.united(layout.previous).united(layout.next);
      }
      if (bounds.left() < area.left() || bounds.right() > area.right() || bounds.height() > area.height())
        continue;
      finalizeLayout(layout, bounds);
      return layout;
    }
  }

  // Default / fallback: classic curved Arc fan.
  for (int count = std::min<int>(kMaxPageItems, items_.size()); count > 0; --count) {
    FanLayout layout;
    layout.orb = orb;
    QRect bounds = orb;
    const double spread = std::min(150.0, 56.0 * (count - 1));
    const double step = count == 1 ? 50.0 : spread / (count - 1);
    double radius = 54.0;
    if (count > 1) {
      const double clearance = (kItemSize + 3) * std::sqrt(2.0);
      radius = std::max<double>(kFanRadius, clearance / (2.0 * std::sin(step * kDegreesToRadians / 2.0)));
    }
    for (int slot = 0; slot < count; ++slot) {
      const QPoint center = wheelItemCenter(orb.center(), radius, step * slot - spread / 2.0, false);
      layout.items.push_back(centeredRect(center, kItemSize));
      bounds = bounds.united(layout.items.back());
    }
    const qreal arcSpan = count == 1 ? 28.0 : std::min(172.0, spread + 14.0);
    const QRectF ring(orb.center().x() - radius, orb.center().y() - radius, 2 * radius, 2 * radius);
    layout.arc.arcMoveTo(ring, 180.0 - arcSpan / 2.0);
    layout.arc.arcTo(ring, 180.0 - arcSpan / 2.0, arcSpan);
    bounds = bounds.united(arcShape(layout.arc).boundingRect().toAlignedRect());
    if (count < items_.size()) {
      const int left = orb.right() - 2 * kPagerSize - kGap + 1;
      const int top = bounds.bottom() + kGap + 1;
      layout.previous = QRect(left, top, kPagerSize, kPagerSize);
      layout.next = layout.previous.translated(kPagerSize + kGap, 0);
      bounds = bounds.united(layout.previous).united(layout.next);
    }
    if (bounds.left() < area.left() || bounds.right() > area.right() || bounds.height() > area.height())
      continue;
    layout.radius = radius;
    layout.firstAngle = -spread / 2.0;
    layout.angleStep = step;
    finalizeLayout(layout, bounds);
    return layout;
  }
  FanLayout empty;
  empty.orb = fromRightEdge(orb);
  return empty;
}

void WebAppQuickLauncher::changePage(int direction) {
  if (state_ != State::Expanded || pageCapacity_ <= 0 || items_.size() <= pageCapacity_) return;
  if (!fanLayout().supportsWheel) {
    firstItem_ = wrappedItem(firstItem_ + (direction > 0 ? 1 : -1));
    applyState(false);
    return;
  }
  queuedWheelSteps_ = std::clamp(queuedWheelSteps_ + direction, -kMaxQueuedWheelSteps, kMaxQueuedWheelSteps);
  startQueuedWheelStep();
}

int WebAppQuickLauncher::wrappedItem(int index) const {
  const int count = items_.size();
  return (index % count + count) % count;
}

void WebAppQuickLauncher::startQueuedWheelStep() {
  if (state_ != State::Expanded || !queuedWheelSteps_ || wheelDirection_ ||
      animation_->state() == QAbstractAnimation::Running) return;
  wheelLayout_ = fanLayout();
  wheelArea_ = areaRect();
  const int capacity = wheelLayout_.items.size();
  if (capacity <= 0 || capacity >= items_.size()) {
    queuedWheelSteps_ = 0;
    return;
  }
  wheelDirection_ = queuedWheelSteps_ > 0 ? 1 : -1;
  queuedWheelSteps_ -= wheelDirection_;
  hideTimer_->stop();
  const int begin = wheelDirection_ > 0 ? 0 : -1;
  for (int slot = begin; slot <= begin + capacity; ++slot) {
    auto *button = itemButtons_[wrappedItem(firstItem_ + slot)];
    button->setEnabled(false);
    wheelButtons_.push_back({button, slot});
  }
  paintWheelStep(0.0);
  wheelAnimation_->start();
}

void WebAppQuickLauncher::paintWheelStep(qreal progress) {
  if (!wheelDirection_) return;
  const qreal lastSlot = wheelLayout_.items.size() - 1;
  for (const auto &entry : wheelButtons_) {
    const qreal slot = entry.slot - wheelDirection_ * progress;
    const QPoint center = wheelItemCenter(wheelLayout_.wheelCenter, wheelLayout_.radius,
                                         wheelLayout_.firstAngle + wheelLayout_.angleStep * slot,
                                         behavior_.edge == Edge::Left);
    // Adjacent items always keep the same angular separation. Only the
    // entering and exiting items shrink at the ends of the fixed arc.
    const qreal scale = std::clamp(1.0 + 2.0 * std::min(slot, lastSlot - slot), 0.0, 1.0);
    const int margin = std::min({center.x() - wheelArea_.left(), wheelArea_.right() - center.x(),
                                 center.y() - wheelArea_.top(), wheelArea_.bottom() - center.y()});
    const int size = std::min(qRound(kItemSize * scale), 2 * margin + 1);
    if (size <= 0) {
      entry.button->hide();
      continue;
    }
    setWidgetHostGeometry(entry.button, centeredRect(center, size));
    if (entry.button->isHidden()) {
      entry.button->show();
      if (useFloatingOverlay_) entry.button->raise();
      else if (overlayHook_) overlayHook_(entry.button);
      else entry.button->raise();
    }
  }
}

void WebAppQuickLauncher::finishWheelStep() {
  if (!wheelDirection_) return;
  paintWheelStep(1.0);
  firstItem_ = wrappedItem(firstItem_ + wheelDirection_);
  for (const auto &entry : std::as_const(wheelButtons_)) entry.button->setEnabled(true);
  wheelButtons_.clear();
  wheelDirection_ = 0;
  startQueuedWheelStep();
  if (!wheelDirection_) updatePointerHost(currentPointerHostPos());
}

void WebAppQuickLauncher::resetWheel() {
  queuedWheelSteps_ = 0;
  if (!wheelDirection_) return;
  wheelAnimation_->stop();
  firstItem_ = wrappedItem(firstItem_ + wheelDirection_);
  for (const auto &entry : std::as_const(wheelButtons_)) entry.button->setEnabled(true);
  wheelButtons_.clear();
  wheelDirection_ = 0;
}

bool WebAppQuickLauncher::pointerNearEdge(const QPoint &globalPos) const {
  if (!host_) return false;
  return pointerNearEdgeHost(host_->mapFromGlobal(globalPos));
}

bool WebAppQuickLauncher::pointerNearEdgeHost(const QPoint &local) const {
  if (!host_ || !area_ || !host_->isVisible()) return false;
  const QRect area = areaRect();
  if (area.isEmpty()) return false;
  const int height = std::min(area.height(), std::max(kOrbSize + 16, area.height() * behavior_.wakeHeightPercent / 100));
  const int top = std::clamp(centerY() - height / 2, area.top(), area.bottom() - height + 1);
  const int width = std::min(area.width(), behavior_.wakeWidth);
  return fromRightEdge(QRect(area.right() - width + 1, top, width, height)).contains(local);
}

bool WebAppQuickLauncher::pointerOverButtonsHost(const QPoint &local) const {
  if (!host_) return false;
  if (state_ != State::Expanded) return pointerHitsButtonHost(local);
  // Keep the fan open while the pointer crosses between its buttons.
  QRect fan = widgetHostGeometry(orb_);
  const auto include = [&fan, this](const QuickLauncherOrb *button) {
    if (button->isVisible()) fan = fan.united(widgetHostGeometry(button));
  };
  if (wheelDirection_) {
    for (const auto &entry : wheelButtons_) include(entry.button);
  } else {
    for (int slot = 0; slot < pageCapacity_; ++slot) include(itemButtons_[wrappedItem(firstItem_ + slot)]);
  }
  for (const auto *button : {previous_, next_})
    include(button);
  return fan.adjusted(-kGap, -kGap, kGap, kGap).contains(local);
}

bool WebAppQuickLauncher::pointerHitsButtonHost(const QPoint &hostPos) const {
  const auto hits = [this, &hostPos](const QuickLauncherOrb *button) {
    if (!button->isVisible()) return false;
    const QRect rect = widgetHostGeometry(button);
    return button->containsPoint(hostPos - rect.topLeft());
  };
  if (hits(orb_)) return true;
  if (state_ != State::Expanded) return false;
  if (wheelDirection_) {
    for (const auto &entry : wheelButtons_)
      if (hits(entry.button)) return true;
  } else {
    for (int slot = 0; slot < pageCapacity_; ++slot)
      if (hits(itemButtons_[wrappedItem(firstItem_ + slot)])) return true;
  }
  return hits(previous_) || hits(next_);
}

QPoint WebAppQuickLauncher::currentPointerHostPos() const {
  if (!host_) return QPoint(-10000, -10000);
  if (isWaylandPlatform()) return hasLastHostPos_ ? lastHostPos_ : QPoint(-10000, -10000);
  return host_->mapFromGlobal(QCursor::pos());
}

QPoint WebAppQuickLauncher::widgetToHost(const QWidget *widget, const QPoint &localPos) const {
  if (!host_ || !widget) return localPos;
  if (widget == host_) return localPos;
  if (useFloatingOverlay_ && isLauncherWidget(widget))
    return widgetHostGeometry(widget).topLeft() + localPos;
  return widget->mapTo(host_, localPos);
}

std::optional<QPoint> WebAppQuickLauncher::eventToHost(QObject *watched, const QPoint &localPos) const {
  if (!host_ || !watched) return std::nullopt;
  if (auto *widget = qobject_cast<QWidget *>(watched)) {
    if (widget->window() == host_ || (useFloatingOverlay_ && isLauncherWidget(widget->window())))
      return widgetToHost(widget, localPos);
    return std::nullopt;
  }
  if (auto *window = qobject_cast<QWindow *>(watched)) {
    if (window->inherits("QWidgetWindow")) return std::nullopt;
    const QWindow *topLevel = host_->windowHandle();
    QPoint offset = localPos;
    for (const QWindow *cur = window; cur && cur != topLevel; cur = cur->parent()) {
      offset += cur->position();
      if (cur->parent() == topLevel) return offset;
    }
  }
  return std::nullopt;
}

void WebAppQuickLauncher::updatePointer(const QPoint &globalPos) {
  if (!host_) return;
  updatePointerHost(host_->mapFromGlobal(globalPos));
}

void WebAppQuickLauncher::updatePointerHost(const QPoint &hostPos) {
  lastHostPos_ = hostPos;
  hasLastHostPos_ = true;
  if (suspended_ || fullscreenHandle_ || !host_ || pressActive_) return;
  const bool over = pointerOverButtonsHost(hostPos);
  const bool near = pointerNearEdgeHost(hostPos);
  if (!near && !over) hoverSuppressed_ = false;
  if (state_ == State::Idle && (near || over)) setState(State::Near);
  if (behavior_.gesture == Gesture::Hover && state_ == State::Near && (near || over) && !hoverSuppressed_) {
    if (!hoverTimer_->isActive()) hoverTimer_->start();
  } else {
    hoverTimer_->stop();
  }
  if (!behavior_.autoHide || wheelDirection_ || state_ == State::Idle || over || (state_ == State::Near && near))
    hideTimer_->stop();
  else if (!hideTimer_->isActive()) hideTimer_->start(behavior_.idleSeconds * 1000);
}

void WebAppQuickLauncher::syncPointerFallback() {
  const bool needed = !suspended_ && !fullscreenHandle_ && host_ && host_->isVisible() &&
                      host_->isActiveWindow() && QGuiApplication::platformName() == QLatin1String("xcb");
  if (needed && !pollTimer_->isActive()) pollTimer_->start();
  else if (!needed) pollTimer_->stop();
}

void WebAppQuickLauncher::relayout() { applyState(false); }

void WebAppQuickLauncher::setState(State state) {
  if (suspended_ || fullscreenHandle_) state = State::Idle;
  hideTimer_->stop();
  if (state_ == state) return;
  if (state == State::Expanded) firstItem_ = 0;
  state_ = state;
  applyState(true);
  if (state_ == State::Expanded && behavior_.autoHide && !pointerOverButtonsHost(currentPointerHostPos()))
    hideTimer_->start(behavior_.idleSeconds * 1000);
  emit stateChanged(state_);
}

void WebAppQuickLauncher::applyState(bool animate) {
  if (!host_) return;
  resetWheel();
  animation_->stop();
  animation_->disconnect(this);
  const bool floatingAllowed = !useFloatingOverlay_ ||
      (host_->isVisible() && !host_->isMinimized() && host_->isActiveWindow() &&
       !QApplication::activePopupWidget() && !QApplication::activeModalWidget());
  const bool show = !suspended_ && floatingAllowed && area_ && area_->isVisible() && !areaRect().isEmpty();
  if (!show) {
    arc_->hide();
    orb_->hide();
    previous_->hide();
    next_->hide();
    for (auto *button : itemButtons_) button->hide();
    return;
  }

  const auto layout = fanLayout();
  const int capacity = layout.items.size();
  if (state_ == State::Expanded && capacity == 0) {
    state_ = State::Near;
    emit stateChanged(state_);
  }
  if (capacity == items_.size()) firstItem_ = 0;
  pageCapacity_ = capacity;
  const bool expanded = state_ == State::Expanded;
  orb_->setHandle(state_ == State::Idle);
  const QIcon &orbIcon = expanded ? closeIcon_ : openIcon_;
  if (orb_->icon().cacheKey() != orbIcon.cacheKey()) orb_->setIcon(orbIcon);
  orb_->setToolTip(expanded ? closeToolTip_ : openToolTip_);
  orb_->setAccessibleName(expanded ? closeToolTip_ : openToolTip_);

  struct Motion {
    QuickLauncherOrb *button;
    QRect from;
    QRect to;
    bool hideAtEnd;
  };
  const QRect orbTarget = expanded ? layout.orb : orbRect(state_);
  const QPoint origin = orbTarget.center();
  const auto tucked = [origin](const QRect &rect) {
    const QPoint offset = rect.center() - origin;
    return centeredRect(origin + offset * 0.88, std::max(1, rect.width() - 6));
  };

  const auto raise = [this](QWidget *widget) {
    if (useFloatingOverlay_) widget->raise();
    else if (overlayHook_) overlayHook_(widget);
    else widget->raise();
  };

  if (expanded) {
    if (!layout.panel.isEmpty()) arc_->setPanel(layout.panel, floatingOrigin());
    else arc_->setPath(layout.arc, floatingOrigin());
    arc_->show();
    raise(arc_);
  } else {
    arc_->hide();
  }

  QVector<Motion> motions;
  const auto showButton = [&](QuickLauncherOrb *button, const QRect &target, const QRect &entry) {
    const QRect start = animate ? (button->isVisible() ? homeHostGeometry(button) : entry) : target;
    setWidgetHostGeometry(button, start);
    button->show();
    raise(button);
    if (start != target) motions.push_back({button, start, target, false});
  };
  showButton(orb_, orbTarget, orbTarget);
  for (int i = 0; i < itemButtons_.size(); ++i) {
    auto *button = itemButtons_[i];
    const QRect target = expanded ? layout.items.value(wrappedItem(i - firstItem_)) : QRect();
    if (!target.isEmpty()) {
      showButton(button, target, tucked(target));
    } else if (!expanded && animate && button->isVisible()) {
      const QRect start = homeHostGeometry(button);
      motions.push_back({button, start, tucked(start), true});
    } else {
      button->hide();
    }
  }
  const bool paged = expanded && !layout.next.isEmpty();
  if (paged) {
    const auto direction = host_->layoutDirection();
    previous_->setIcon(host_->style()->standardIcon(direction == Qt::LeftToRight
                                   ? QStyle::SP_ArrowLeft : QStyle::SP_ArrowRight));
    next_->setIcon(host_->style()->standardIcon(direction == Qt::LeftToRight
                               ? QStyle::SP_ArrowRight : QStyle::SP_ArrowLeft));
    const bool rtl = direction == Qt::RightToLeft;
    const QRect previousRect = rtl ? layout.next : layout.previous;
    const QRect nextRect = rtl ? layout.previous : layout.next;
    showButton(previous_, previousRect, previousRect);
    showButton(next_, nextRect, nextRect);
  } else {
    previous_->hide();
    next_->hide();
  }
  if (motions.isEmpty()) return;
  animation_->setStartValue(0.0);
  animation_->setEndValue(1.0);
  connect(animation_, &QVariantAnimation::valueChanged, this,
          [this, motions](const QVariant &value) {
    for (const auto &motion : motions)
      setWidgetHostGeometry(motion.button, lerpRect(motion.from, motion.to, value.toDouble()));
  });
  connect(animation_, &QVariantAnimation::finished, this, [this, motions] {
    for (const auto &motion : motions)
      if (motion.hideAtEnd) motion.button->hide();
    startQueuedWheelStep();
  });
  animation_->start();
}

bool WebAppQuickLauncher::isLauncherWidget(const QWidget *widget) const {
  if (!widget) return false;
  if (widget == arc_ || widget == orb_ || widget == previous_ || widget == next_) return true;
  for (const auto *button : itemButtons_)
    if (widget == button) return true;
  return false;
}

QPoint WebAppQuickLauncher::floatingOrigin() const {
  return useFloatingOverlay_ && host_ ? host_->mapToGlobal(QPoint(0, 0)) : QPoint();
}

QRect WebAppQuickLauncher::widgetHostGeometry(const QWidget *widget) const {
  return useFloatingOverlay_ && host_
      ? QRect(host_->mapFromGlobal(widget->geometry().topLeft()), widget->size())
      : widget->geometry();
}

QRect WebAppQuickLauncher::homeHostGeometry(const QWidget *widget) const {
  const auto home = homeRects_.constFind(widget);
  return home != homeRects_.cend() ? *home : widgetHostGeometry(widget);
}

void WebAppQuickLauncher::setWidgetHostGeometry(QWidget *widget, const QRect &hostRect) const {
  homeRects_.insert(widget, hostRect);
  QRect rect = hostRect;
  // A hovered item grows around its centre, in proportion to its size (the
  // wheel's end items are smaller), so it stays within the arc's band.
  if (const qreal growth = hoverGrowth_.value(widget, 0.0); growth > 0.0 && !hostRect.isEmpty()) {
    const int grow = qRound(kHoverGrowth * growth * hostRect.width() / qreal(kItemSize)) / 2;
    rect = hostRect.adjusted(-grow, -grow, grow, grow);
  }
  widget->setGeometry(useFloatingOverlay_ && host_
                          ? QRect(host_->mapToGlobal(rect.topLeft()), rect.size())
                          : rect);
}

void WebAppQuickLauncher::setItemHovered(QuickLauncherOrb *button, bool hovered) {
  constexpr char kAnimation[] = "dngHoverGrowth";
  auto *animation = button->findChild<QVariantAnimation *>(QLatin1String(kAnimation),
                                                            Qt::FindDirectChildrenOnly);
  if (!animation) {
    animation = new QVariantAnimation(button);
    animation->setObjectName(QLatin1String(kAnimation));
    animation->setDuration(120);
    animation->setEasingCurve(QEasingCurve::OutCubic);
    connect(animation, &QVariantAnimation::valueChanged, this, [this, button](const QVariant &value) {
      hoverGrowth_.insert(button, value.toDouble());
      if (button->isVisible() && homeRects_.contains(button))
        setWidgetHostGeometry(button, homeRects_.value(button));
    });
  }
  // No growth while the fan pages or turns: the layout owns the geometry then.
  const bool grow = hovered && state_ == State::Expanded && !wheelDirection_;
  animation->stop();
  animation->setStartValue(hoverGrowth_.value(button, 0.0));
  animation->setEndValue(grow ? 1.0 : 0.0);
  animation->start();
}

bool WebAppQuickLauncher::belongsToHost(QObject *object) const {
  if (!host_ || !object) return false;
  if (auto *widget = qobject_cast<QWidget *>(object)) {
    if (widget->window() == host_) return true;
    if (useFloatingOverlay_ && isLauncherWidget(widget->window())) return true;
    return false;
  }
  if (auto *window = qobject_cast<QWindow *>(object)) {
    // Widget windows: their QWidget gets the same event.
    if (window->inherits("QWidgetWindow")) return false;
    const QWindow *topLevel = host_->windowHandle();
    for (const QWindow *ancestor = window->parent(); ancestor; ancestor = ancestor->parent())
      if (ancestor == topLevel) return true;
  }
  return false;
}

bool WebAppQuickLauncher::eventFilter(QObject *watched, QEvent *event) {
  if (useFloatingOverlay_ && (event->type() == QEvent::Show || event->type() == QEvent::Hide)) {
    if (auto *widget = qobject_cast<QWidget *>(watched)) {
      if (widget->isWindow() && widget != host_ && !isLauncherWidget(widget) &&
          (widget->windowType() == Qt::Popup || widget->isModal())) {
        if (event->type() == QEvent::Show) applyState(false);
        else QTimer::singleShot(0, this, [this] { applyState(false); });
      }
    }
  }
  switch (event->type()) {
    case QEvent::Resize:
    case QEvent::Move:
    case QEvent::Show:
    case QEvent::WindowStateChange:
      if (watched == area_ || watched == host_) relayout();
      if (watched == host_) syncPointerFallback();
      break;
    case QEvent::Hide:
      if (watched == area_ || watched == host_) {
        hideTimer_->stop();
        hoverTimer_->stop();
        pressActive_ = false;
        relayout();
      }
      if (watched == host_) syncPointerFallback();
      break;
    case QEvent::Enter:
      if (belongsToHost(watched) && QGuiApplication::mouseButtons() == Qt::NoButton) {
        if (const auto hostPos = eventToHost(watched, static_cast<QEnterEvent *>(event)->position().toPoint()))
          updatePointerHost(*hostPos);
        else
          updatePointerHost(currentPointerHostPos());
      }
      break;
    case QEvent::Leave:
      if (belongsToHost(watched)) {
        if (watched == host_) hasLastHostPos_ = false;
        hoverTimer_->stop();
        if (!suspended_ && !fullscreenHandle_ && behavior_.autoHide && !pressActive_ &&
            state_ != State::Idle && !hideTimer_->isActive())
          hideTimer_->start(behavior_.idleSeconds * 1000);
      }
      break;
    case QEvent::MouseMove:
    case QEvent::HoverMove:
      if (!suspended_ && belongsToHost(watched)) {
        const QPoint localPos = event->type() == QEvent::MouseMove
            ? static_cast<QMouseEvent *>(event)->position().toPoint()
            : static_cast<QHoverEvent *>(event)->position().toPoint();
        if (event->type() != QEvent::MouseMove || static_cast<QMouseEvent *>(event)->buttons() == Qt::NoButton) {
          if (const auto hostPos = eventToHost(watched, localPos))
            updatePointerHost(*hostPos);
        }
      }
      break;
    case QEvent::MouseButtonPress:
      if (belongsToHost(watched)) hoverTimer_->stop();
      if (state_ == State::Expanded && belongsToHost(watched)) {
        const QPoint localPos = static_cast<QMouseEvent *>(event)->position().toPoint();
        bool hitsLauncher = false;
        if (watched == arc_) {
          // The arc's own area (it only gets the pointer inside its shape).
          hitsLauncher = true;
        } else if (auto *orbBtn = qobject_cast<QuickLauncherOrb *>(watched); orbBtn && isLauncherWidget(orbBtn)) {
          hitsLauncher = orbBtn->isVisible() && orbBtn->rect().adjusted(-6, -6, 6, 6).contains(localPos);
        } else if (const auto hostPos = eventToHost(watched, localPos)) {
          hitsLauncher = pointerHitsButtonHost(*hostPos);
        }
        if (!hitsLauncher) collapse();
      } else if (!suspended_ && !fullscreenHandle_ && state_ != State::Expanded &&
                 static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton &&
                 qobject_cast<QWindow *>(watched) && belongsToHost(watched)) {
        const QPoint localPos = static_cast<QMouseEvent *>(event)->position().toPoint();
        if (const auto hostPos = eventToHost(watched, localPos);
            hostPos && orb_->isVisible() &&
            widgetHostGeometry(orb_).adjusted(-4, -4, 4, 4).contains(*hostPos) &&
            behavior_.gesture != Gesture::Drag) {
          expand();
          return true;
        }
      }
      break;
    case QEvent::UngrabMouse:
      if (watched == orb_ && pressActive_) {
        pressActive_ = false;
        updatePointerHost(currentPointerHostPos());
      }
      break;
    case QEvent::KeyPress:
      if (state_ == State::Expanded && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape &&
          belongsToHost(watched)) {
        collapse();
        return true;
      }
      break;
    case QEvent::WindowDeactivate:
      if (watched == host_) {
        pollTimer_->stop();
        hoverTimer_->stop();
        pressActive_ = false;
        if (behavior_.autoHide) setState(restingState());
        if (useFloatingOverlay_) applyState(false);
      }
      break;
    case QEvent::WindowActivate:
      if (watched == host_) {
        syncPointerFallback();
        if (useFloatingOverlay_) applyState(false);
      }
      break;
    default:
      break;
  }
  return QObject::eventFilter(watched, event);
}

}  // namespace dalinira::webapp
