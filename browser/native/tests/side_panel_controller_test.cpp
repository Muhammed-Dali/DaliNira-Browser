#include <QApplication>
#include <QFile>
#include <QHBoxLayout>
#include <QImage>
#include <QListWidget>
#include <QToolButton>
#include <algorithm>
#include <QSettings>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <iostream>
#include <utility>
#include "layout/browser_layout_controller.h"
#include "layout/browser_side_panel_controller.h"
#include "layout/live_glass.h"
#include "layout/theme_catalog.h"

#define CHECK(c) do { if (!(c)) { std::cerr << "Failed at " << __LINE__ << ": " << #c << '\n'; return 1; } } while (false)

class ScriptView : public dalinira::engine::EngineView {
 public:
  void runJavaScript(const QString &, std::function<void(const QVariant &)> callback = {}) override {
    replies.append(std::move(callback));
  }
  void reply(const QString &css) {
    auto callbacks = std::exchange(replies, {});
    for (const auto &callback : callbacks) if (callback) callback(css);
  }
  QList<std::function<void(const QVariant &)>> replies;
};

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  QTemporaryDir settings;
  CHECK(settings.isValid());
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
  app.setOrganizationName(QStringLiteral("PanelControllerTest"));
  app.setApplicationName(QStringLiteral("PanelControllerTest"));
  using namespace dalinira::layout;
  QWidget window;
  QWidget body(&window);
  QHBoxLayout bodyLayout(&body);
  BrowserSidePanel panel(&body);
  QStackedWidget pages(&body);
  bodyLayout.addWidget(&pages);
  ScriptView first, second;
  pages.addWidget(&first);
  pages.addWidget(&second);
  BrowserLayoutController layout(&window, &body, &bodyLayout, &panel, &pages);
  BrowserSidePanelController controller(&panel, &layout, [] { return QStringLiteral("/tmp/managed-panel-fixture.png"); });
  const auto settle = [] { for (int i = 0; i < 8; ++i) QApplication::processEvents(); };
  const QString css = QStringLiteral(R"css({"image":"url(managed-background)","color":"rgb(10, 20, 30)","overlay":"rgba(0, 0, 0, 0.4)"})css");

  controller.applyLayoutMode(BrowserLayoutMode::FloatingSidebar, false);
  controller.setTabs({{{1, QStringLiteral("First"), {}, false, false}, &first},
                      {{2, QStringLiteral("Second"), {}, false, true}, &second}}, 0);
  CHECK(panel.tabCount() == 2 && panel.tabTitle(1) == QLatin1String("Second"));
  controller.setActivePage({1, &first, true, false});
  controller.refreshBackdrop();
  controller.refreshBackdrop();
  settle();
  CHECK(first.replies.size() == 1 && layout.sidePanelState() == SidePanelState::Docked);

  // A late reply from the previous tab must not tint the newly selected site.
  controller.setActivePage({2, &second, false, false});
  first.reply(css);
  settle();
  CHECK(!panel.newTabBackdrop().valid);

  controller.setActivePage({2, &second, true, false});
  settle();
  second.reply(css);
  CHECK(panel.newTabBackdrop().valid && panel.newTabBackdrop().baseColor == QColor(10, 20, 30));
  CHECK(panel.newTabBackdrop().imagePath == QLatin1String("/tmp/managed-panel-fixture.png"));
  CHECK(qAbs(panel.newTabBackdrop().overlay.alphaF() - .4) < .01);

  // Even the same tab can have moved on to another document/loading state.
  controller.refreshBackdrop();
  settle();
  controller.setActivePage({2, &second, true, true});
  second.reply(css);
  settle();
  CHECK(!panel.newTabBackdrop().valid);

  controller.setActivePage({1, &first, true, false});
  settle();
  controller.applyLayoutMode(BrowserLayoutMode::Classic, false);
  first.reply(css);
  CHECK(!panel.newTabBackdrop().valid);
  CHECK(layout.currentMode() == BrowserLayoutMode::Classic);

  // A page's delayed callback may outlive its panel coordinator.
  {
    BrowserSidePanelController temporary(&panel, &layout);
    temporary.applyLayoutMode(BrowserLayoutMode::VerticalTabsRight, false);
    temporary.setActivePage({1, &first, true, false});
    settle();
    CHECK(first.replies.size() == 1);
    CHECK(BrowserSidePanelController::preferredDockedMode() == BrowserLayoutMode::VerticalTabsRight);
  }
  first.reply(css);
  CHECK(!panel.newTabBackdrop().valid);

  // The pinned grid: saved sites first (loaded when a tab is bound), then the
  // pinned tabs no saved site presents. Grid tabs have no list row.
  {
    const QUrl s1(QStringLiteral("https://saved.example/")), s2(QStringLiteral("https://idle.example/"));
    const auto grid = [&panel] {
      QList<QToolButton *> buttons;
      for (auto *button : panel.findChildren<QToolButton *>(QStringLiteral("sidePanelQuickAccessButton")))
        if (!button->isHidden()) buttons.push_back(button);
      std::sort(buttons.begin(), buttons.end(), [](QToolButton *a, QToolButton *b) {
        return a->property("quickAccessOrder").toInt() < b->property("quickAccessOrder").toInt();
      });
      return buttons;
    };
    controller.applyLayoutMode(BrowserLayoutMode::FloatingSidebar, false);
    SidePanelTabInfo t0{10, QStringLiteral("Pinned"), {}, false, false};
    t0.pinned = true;
    SidePanelTabInfo t1{11, QStringLiteral("Plain"), {}, false, false};
    SidePanelTabInfo t2{12, QStringLiteral("Saved"), {}, false, false};
    t2.pinned = true;  // pinned and bound to a saved site: shown once
    controller.setTabs({{t0, &first, {}}, {t1, &second, {}}, {t2, &second, s1}}, 1,
                       {{s1, QStringLiteral("Saved")}, {s2, QStringLiteral("Idle")}});
    settle();
    const auto buttons = grid();
    CHECK(buttons.size() == 3);
    CHECK(buttons[0]->property("quickAccessUrl").toUrl() == s1 && buttons[0]->property("quickAccessLoaded").toBool());
    CHECK(buttons[1]->property("quickAccessUrl").toUrl() == s2 && !buttons[1]->property("quickAccessLoaded").toBool());
    CHECK(buttons[2]->property("quickAccessTab").toInt() == 0 && buttons[2]->property("quickAccessLoaded").toBool());
    auto *list = panel.findChild<QListWidget *>(QStringLiteral("sidePanelTabList"));
    CHECK(list && list->count() == 3);
    CHECK(list->item(0)->isHidden() && !list->item(1)->isHidden() && list->item(2)->isHidden());
    int selected = -1;
    auto connection = QObject::connect(&panel, &BrowserSidePanel::tabSelected, [&](int i) { selected = i; });
    buttons[2]->click();
    CHECK(selected == 0);
    QObject::disconnect(connection);
    controller.applyLayoutMode(BrowserLayoutMode::Classic, false);
    settle();
    CHECK(grid().isEmpty());
  }
  // Native Gecko New Tab backdrop resolution (when runJavaScript returns empty)
  // + theme- and image-sensitive translucent frosted glass painting.
  {
    dalinira::engine::EngineView geckoLike;  // inherits no-op runJavaScript -> empty QVariant
    pages.addWidget(&geckoLike);
    const QString galleryFile = settings.filePath(QStringLiteral("gallery-fixture.png"));
    QImage vivid(64, 64, QImage::Format_ARGB32);
    vivid.fill(QColor(0xff, 0x20, 0x90));  // bright magenta
    CHECK(vivid.save(galleryFile));

    controller.setGalleryPathProvider([&](const QString &id) {
      return id == QLatin1String("user-aabbccddeeff") ? galleryFile : QString();
    });
    controller.applyLayoutMode(BrowserLayoutMode::VerticalTabsLeft, false);
    QSettings s;
    s.setValue(QStringLiteral("ui_gecko/browser/backgroundVisible"), true);
    s.setValue(QStringLiteral("ui_gecko/browser/geckoNewTab/theme"), QStringLiteral("flow"));
    s.setValue(QStringLiteral("ui_gecko/browser/backgroundSource"), QStringLiteral("dalinira-tech-network"));
    s.setValue(QStringLiteral("ui_gecko/browser/geckoNewTab/dim"), 20);
    s.sync();
    controller.setActivePage({50, &geckoLike, true, false});
    settle();
    CHECK(panel.newTabBackdrop().valid);
    CHECK(panel.newTabBackdrop().imagePath == QLatin1String(":/new-tab/dalinira/dalinira-tech-network.jpg"));
    CHECK(panel.newTabBackdrop().overlay.alpha() > 40);

    s.setValue(QStringLiteral("ui_gecko/browser/backgroundSource"), QStringLiteral("gradient-violet"));
    s.sync();
    controller.refreshBackdrop();
    settle();
    CHECK(panel.newTabBackdrop().valid && panel.newTabBackdrop().cssImage.contains(QLatin1String("#7d2fe4")));

    s.setValue(QStringLiteral("ui_gecko/browser/backgroundSource"), QStringLiteral("custom-color"));
    s.setValue(QStringLiteral("ui_gecko/browser/geckoNewTab/customColor"), QStringLiteral("#224466"));
    s.sync();
    controller.refreshBackdrop();
    settle();
    CHECK(panel.newTabBackdrop().valid && panel.newTabBackdrop().baseColor == QColor(0x22, 0x44, 0x66));

    // Vivid gallery image shines through the translucent panel, varies with opacity,
    // and adapts when switching themes or disabling translucency.
    s.setValue(QStringLiteral("ui_gecko/browser/backgroundSource"), QStringLiteral("user-aabbccddeeff"));
    s.setValue(QStringLiteral("ui_gecko/browser/geckoNewTab/dim"), 0);
    s.sync();
    controller.refreshBackdrop();
    settle();
    CHECK(panel.newTabBackdrop().valid && panel.newTabBackdrop().imagePath == galleryFile);

    window.resize(900, 600);
    body.setGeometry(0, 0, 900, 600);
    window.show();
    panel.setBackdropPageArea(&pages);
    settle();
    CHECK(panel.width() >= 180 && panel.height() >= 400);
    CHECK(!sidePanelTranslucentEnabled());  // off until the user turns it on
    CHECK(!sidePanelWallpaperGlassEnabled());
    CHECK(sidePanelOpacity() == kDefaultSidePanelOpacity);
    CHECK(sidePanelBlur() == kDefaultSidePanelBlur);
    setSidePanelOpacity(-10);
    CHECK(sidePanelOpacity() == kMinSidePanelOpacity);
    setSidePanelOpacity(140);
    CHECK(sidePanelOpacity() == kMaxSidePanelOpacity);
    setSidePanelOpacity(kDefaultSidePanelOpacity);
    setSidePanelBlur(-5);
    CHECK(sidePanelBlur() == kMinSidePanelBlur);
    setSidePanelBlur(180);
    CHECK(sidePanelBlur() == kMaxSidePanelBlur);
    setSidePanelBlur(kDefaultSidePanelBlur);

    panel.setTranslucentEnabled(true);
    panel.setOpacityPercent(25);
    settle();
    const QImage lowOpacityImg = panel.grab().toImage();
    const QColor lowPx = lowOpacityImg.pixelColor(panel.width() / 2, panel.height() - 60);
    panel.setOpacityPercent(90);
    settle();
    const QImage highOpacityImg = panel.grab().toImage();
    const QColor highPx = highOpacityImg.pixelColor(panel.width() / 2, panel.height() - 60);
    // Lower opacity lets much more of the vivid magenta image shine through
    // (smaller RGB distance to #ff2090 than at 90% opacity in both light & dark).
    const auto distToMagenta = [](const QColor &c) {
      return std::abs(c.red() - 0xff) + std::abs(c.green() - 0x20) + std::abs(c.blue() - 0x90);
    };
    CHECK(distToMagenta(lowPx) + 120 < distToMagenta(highPx));

    // Live glass: the page under the panel (here a green page) replaces the
    // wallpaper; turning the glass off stops the page's sampling.
    {
      panel.setOpacityPercent(25);
      QRect asked(0, 0, 1, 1);
      int polls = 0;
      panel.setLiveBackdropSource([&](const QRect &global, QRect *sampleGlobal) -> QImage {
        ++polls;
        asked = global;
        if (sampleGlobal) *sampleGlobal = global;
        if (global.isEmpty()) return {};
        QImage page(global.size(), QImage::Format_ARGB32_Premultiplied);
        page.fill(QColor(0x10, 0xe0, 0x30));
        return page;
      });
      settle();
      CHECK(polls > 0 && asked.size() == panel.size());
      CHECK(panel.hasLiveBackdrop());
      const QColor livePx = panel.grab().toImage().pixelColor(panel.width() / 2, panel.height() - 60);
      CHECK(livePx.green() > livePx.red() + 60 && livePx.green() > livePx.blue() + 60);
      // A page that gives no sample (X11, docked beside the page): wallpaper.
      panel.setLiveBackdropSource([&](const QRect &, QRect *sampleGlobal) -> QImage {
        if (sampleGlobal) *sampleGlobal = QRect();
        return {};
      });
      settle();
      CHECK(!panel.hasLiveBackdrop());
      CHECK(distToMagenta(panel.grab().toImage().pixelColor(panel.width() / 2, panel.height() - 60)) ==
            distToMagenta(lowPx));
      panel.setLiveBackdropSource([&](const QRect &global, QRect *) -> QImage {
        asked = global;
        return {};
      });
      panel.setTranslucentEnabled(false);
      CHECK(!panel.hasLiveBackdrop() && asked.isEmpty());
      panel.setTranslucentEnabled(true);
      panel.setLiveBackdropSource({});
      panel.setOpacityPercent(90);
      settle();
    }

    // The window controls strip: glass only while the panel's glass look is
    // on (it follows the panel's signal), the page under it shows through.
    {
      int changes = 0;
      QObject::connect(&panel, &BrowserSidePanel::glassAppearanceChanged, [&] { ++changes; });
      panel.setBlurPercent(kDefaultSidePanelBlur + 1);
      panel.setBlurPercent(kDefaultSidePanelBlur);
      CHECK(changes == 2);

      LiveGlassStrip strip(&window);
      strip.setObjectName(QStringLiteral("windowControlsStrip"));
      strip.setAttribute(Qt::WA_StyledBackground, true);
      strip.setStyleSheet(QStringLiteral("#windowControlsStrip { background-color: #ff0000; }"));
      strip.setGeometry(0, 0, 400, 40);
      QRect asked(0, 0, 1, 1);
      strip.glass()->setSource([&](const QRect &global, QRect *sampleGlobal) -> QImage {
        asked = global;
        if (sampleGlobal) *sampleGlobal = global;
        if (global.isEmpty()) return {};
        QImage page(global.size(), QImage::Format_ARGB32_Premultiplied);
        page.fill(QColor(0x10, 0xe0, 0x30));
        return page;
      });
      strip.show();
      settle();
      // Glass off: no sampling, the style-sheet colour.
      CHECK(asked.isEmpty() && !strip.glass()->hasSample());
      QColor px = strip.grab().toImage().pixelColor(200, 20);
      CHECK(px.red() > 200 && px.green() < 60);
      strip.setGlass(true, false, 25, 40);
      settle();
      CHECK(asked.size() == strip.size() && strip.glass()->hasSample());
      px = strip.grab().toImage().pixelColor(200, 20);
      CHECK(px.green() > px.red() + 60 && px.green() > px.blue() + 60);
      strip.setGlass(false, false, 25, 40);
      settle();
      CHECK(asked.isEmpty() && !strip.glass()->hasSample());
    }

    // Non-New-Tab site: Wallpaper Glass mode detaches the panel from theme colors
    // and keeps reflecting the configured New Tab wallpaper with live opacity/blur.
    controller.setActivePage({51, &geckoLike, false, false});
    settle();
    CHECK(!panel.newTabBackdrop().valid);
    CHECK(panel.wallpaperBackdrop().valid && panel.wallpaperBackdrop().imagePath == galleryFile);
    setSidePanelWallpaperGlassEnabled(true);
    CHECK(sidePanelWallpaperGlassEnabled());
    panel.setWallpaperGlassEnabled(true);
    panel.setOpacityPercent(20);
    panel.setBlurPercent(35);
    dalinira::theme::setActiveThemeId(QStringLiteral("default"));
    panel.refreshAppearance();
    settle();
    const QColor glassDefaultPx = panel.grab().toImage().pixelColor(panel.width() / 2, panel.height() - 60);
    dalinira::theme::setActiveThemeId(QStringLiteral("grad-red-orange"));
    panel.refreshAppearance();
    settle();
    const QColor glassWarmPx = panel.grab().toImage().pixelColor(panel.width() / 2, panel.height() - 60);
    // Wallpaper Glass stays vivid magenta and detached from solid theme fill.
    CHECK(distToMagenta(glassDefaultPx) < 160);
    CHECK(distToMagenta(glassWarmPx) < 160);
    const int glassThemeDiff = std::abs(glassWarmPx.red() - glassDefaultPx.red())
                             + std::abs(glassWarmPx.green() - glassDefaultPx.green())
                             + std::abs(glassWarmPx.blue() - glassDefaultPx.blue());
    CHECK(glassThemeDiff <= 12);

    // Turning Wallpaper Glass off returns the panel to following DaliNira themes.
    setSidePanelWallpaperGlassEnabled(false);
    CHECK(!sidePanelWallpaperGlassEnabled());
    panel.setWallpaperGlassEnabled(false);
    panel.setOpacityPercent(kDefaultSidePanelOpacity);
    dalinira::theme::setActiveThemeId(QStringLiteral("default"));
    panel.refreshAppearance();
    settle();
    const QColor defaultThemePx = panel.grab().toImage().pixelColor(panel.width() / 2, panel.height() - 60);
    dalinira::theme::setActiveThemeId(QStringLiteral("grad-red-orange"));
    panel.refreshAppearance();
    settle();
    const QColor warmThemePx = panel.grab().toImage().pixelColor(panel.width() / 2, panel.height() - 60);
    const int themeDiff = std::abs(warmThemePx.red() - defaultThemePx.red())
                        + std::abs(warmThemePx.green() - defaultThemePx.green())
                        + std::abs(warmThemePx.blue() - defaultThemePx.blue());
    CHECK(themeDiff > 40);
    dalinira::theme::setActiveThemeId(QStringLiteral("default"));
    panel.refreshAppearance();
  }
  std::cout << "PASS panel snapshots, coalesced backdrop requests, native Gecko wallpapers, theme translucency, stale replies and coordinator lifetime\n";
}
