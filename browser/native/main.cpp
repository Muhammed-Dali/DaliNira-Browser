#include <QApplication>
#include <QPainter>
#include <QPointer>
#include <QIcon>
#include <QPalette>
#include <QStyleFactory>
#include <QStyleHints>
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QThread>
#include <QTimer>
#include <QTemporaryDir>

#if defined(Q_OS_UNIX)
#include <cerrno>
#include <csignal>
#include <unistd.h>
#endif

#include "core/gio_proxy_resolver.h"
#include "browser_window.h"
#include "desktop_tabs/tab_archiver.h"
#include "audio/pipewire_audio_bridge.h"
#include "audio/pipewire_microphone_bridge.h"
#include "audio/microphone_effects_controller.h"
#include "core/application_identity.h"
#include "core/browser_icons.h"
#include "core/default_browser_integration.h"
#include "core/egl_vendor_policy.h"
#include "core/page_process_groups.h"
#include "core/power_saver.h"
#include "core/performance_diagnostics.h"
#include "core/single_instance.h"
#include "core/swap_safety.h"
#include "i18n/i18n.h"
#include "core/web_app_installer.h"
#include "webapp/web_app_quick_launcher_settings.h"
#include "desktop_tabs/tab_drag_controller.h"
#include "desktop_tabs/tab_strip_widget.h"
#include "desktop_tabs/tab_performance_manager.h"
#include "desktop_tabs/tab_swap_controller.h"
#include "engine/engine_backend.h"
#include "engine/engine_storage_manager.h"
#include "engine/engine_resolver.h"
#include "engine/engine_view.h"
#include "core/engine_settings_scope.h"
#include "core/retired_engine_migration.h"
#include "engine/display_platform.h"
#include "layout/browser_layout.h"
#include "layout/theme_catalog.h"
#include "engine/gecko/gecko_backend.h"
#include "engine/gecko/gecko_host_process.h"
#include "engine/gecko/gecko_runtime.h"
#include "engine/gecko/gecko_session.h"
#include "tor/tor_r8_live_verifier.h"
#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
#include "engine/gecko/wayland/gecko_wayland_display_watchdog.h"
#include "engine/gecko/wayland/gecko_wayland_host_connection.h"
#include "engine/gecko/wayland/gecko_wayland_page_window.h"
#endif
#include <chrono>
#include <cstdio>
#include <thread>
#include "i18n/i18n.h"
#include "desktop_tabs/tab_appearance.h"
#include "i18n/language_manager.h"
#include "i18n/widget_i18n.h"
#include "onboarding/onboarding_manager.h"
#include "onboarding/onboarding_window.h"
#include "onboarding/onboarding_adapters.h"
#include "tor/tor_binary_locator.h"
#include "core/desktop_cursor_theme.h"

namespace {

constexpr auto kDaliNiraDesktopFile = "dalinira.desktop";
constexpr auto kDefaultBrowserPromptDisabled = "browser/defaultBrowserPromptDisabled";
constexpr auto kDefaultBrowserLastPromptUtc = "browser/defaultBrowserLastPromptUtc";

void openDefaultApplicationsSettings(QWidget *parent) {
#if defined(Q_OS_LINUX)
  if (QFileInfo(QStringLiteral("/usr/bin/systemsettings")).isExecutable()
      && QProcess::startDetached(QStringLiteral("/usr/bin/systemsettings"),
                                 {QStringLiteral("kcm_componentchooser")})) {
    return;
  }
#endif
  QMessageBox::information(parent, I18n::text(QStringLiteral("app.default_browser_title")),
      I18n::text(QStringLiteral("app.default_browser_manual")));
}

void requestDefaultBrowser(QWidget *parent) {
  auto *integration = new dalinira::core::SystemDefaultBrowserIntegration(parent);
  integration->requestDefaultBrowser([parent, integration](dalinira::core::DefaultBrowserResult result) {
    integration->deleteLater();
    if (result == dalinira::core::DefaultBrowserResult::Success
        || result == dalinira::core::DefaultBrowserResult::AlreadyDefault) {
      QSettings settings;
      settings.remove(QString::fromLatin1(kDefaultBrowserPromptDisabled));
      settings.remove(QString::fromLatin1(kDefaultBrowserLastPromptUtc));
      QMessageBox::information(parent, I18n::text(QStringLiteral("app.default_browser_title")),
          I18n::text(QStringLiteral("app.default_browser_done")));
      return;
    }
    openDefaultApplicationsSettings(parent);
  });
}

void showDefaultBrowserPrompt(QWidget *parent) {
  auto *dialog = new QMessageBox(QMessageBox::Question,
      I18n::text(QStringLiteral("app.make_default_title")),
      I18n::text(QStringLiteral("app.make_default_prompt")),
      QMessageBox::NoButton, parent);
  QPushButton *makeDefault = dialog->addButton(I18n::text(QStringLiteral("app.make_default")), QMessageBox::AcceptRole);
  QPushButton *later = dialog->addButton(I18n::text(QStringLiteral("passwords.not_now")), QMessageBox::RejectRole);
  QPushButton *never = dialog->addButton(I18n::text(QStringLiteral("app.dont_ask_again")), QMessageBox::DestructiveRole);
  // Enter must never change the system's default browser: the prompt can
  // appear while the user is typing in the new window, so the keyboard
  // default is "Not now" and only a deliberate click on Make default counts.
  dialog->setDefaultButton(later);
  dialog->setEscapeButton(later);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  QObject::connect(dialog, &QMessageBox::finished, parent,
                   [parent, dialog, makeDefault, never](int) {
    QSettings settings;
    if (dialog->clickedButton() == makeDefault) {
      requestDefaultBrowser(parent);
    } else if (dialog->clickedButton() == never) {
      settings.setValue(QString::fromLatin1(kDefaultBrowserPromptDisabled), true);
    } else {
      settings.setValue(QString::fromLatin1(kDefaultBrowserLastPromptUtc),
                        QDateTime::currentDateTimeUtc());
    }
  });
  dialog->open();
}

void checkDefaultBrowser(QWidget *parent) {
#if defined(Q_OS_LINUX)
  const QSettings settings;
  if (settings.value(QString::fromLatin1(kDefaultBrowserPromptDisabled), false).toBool()) return;
  const QDateTime lastPrompt = settings.value(QString::fromLatin1(kDefaultBrowserLastPromptUtc)).toDateTime();
  if (lastPrompt.isValid() && lastPrompt.daysTo(QDateTime::currentDateTimeUtc()) < 7) return;
  if (!QFileInfo(QStringLiteral("/usr/bin/xdg-settings")).isExecutable()) {
    showDefaultBrowserPrompt(parent);
    return;
  }
  auto *check = new QProcess(parent);
  check->setProgram(QStringLiteral("/usr/bin/xdg-settings"));
  check->setArguments({QStringLiteral("get"), QStringLiteral("default-web-browser")});
  QObject::connect(check, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), parent,
                   [parent, check](int exitCode, QProcess::ExitStatus exitStatus) {
    const QString desktopFile = QString::fromUtf8(check->readAllStandardOutput()).trimmed();
    const bool alreadyDefault = exitStatus == QProcess::NormalExit && exitCode == 0
        && desktopFile == QString::fromLatin1(kDaliNiraDesktopFile);
    check->deleteLater();
    if (!alreadyDefault) showDefaultBrowserPrompt(parent);
  });
  check->start();
#else
  Q_UNUSED(parent);
#endif
}

// `dalinira-browser --check-gecko-runtime`: validates the Gecko runtime (the
// GRE) and the DaliNira Gecko host application this installation starts, with
// every check of GeckoRuntime::validate. Needs no display, so package
// installation tests can run it. Exit status: 0 usable, 1 not usable.
int checkGeckoRuntime() {
  QStringList problems;
  const auto paths = dalinira::engine::GeckoRuntime::developmentPaths();
  const auto runtime = dalinira::engine::GeckoRuntime::validate(paths, &problems);
  if (!runtime.isValid()) {
    std::printf("Gecko runtime: NOT USABLE\n");
    for (const QString &problem : std::as_const(problems)) std::printf("  %s\n", qPrintable(problem));
    return 1;
  }
  std::printf("Gecko runtime: usable (Gecko %s)\n  runtime: %s\n  host application: %s\n",
              qPrintable(runtime.milestone), qPrintable(runtime.greDirectory),
              qPrintable(runtime.hostApplicationDirectory));
  return 0;
}

int checkTorRuntime() {
  dalinira::tor::TorBinaryLocatorOptions opts;
  opts.applicationDirPath = QFileInfo(QFileInfo(QStringLiteral("/proc/self/exe")).canonicalFilePath()).absolutePath();
  opts.requireOfficialBundle = true;
  opts.allowSystemFallback = false;
  const auto runtime = dalinira::tor::locateTorBinary(opts);
  if (!runtime.ok) {
    std::fprintf(stderr, "C Tor runtime refused: %s\n", qPrintable(runtime.error));
    return 1;
  }
  std::printf("C Tor runtime verified (%s)\n", qPrintable(runtime.manifestVersion));
  return 0;
}

#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
constexpr auto kNativeWaylandFallbackVersionKey = "display/nativeWaylandFallbackVersion";
constexpr auto kNativeWaylandFallbackReasonKey = "display/nativeWaylandFallbackReason";

// Native Wayland could not present the first page: remember it for this
// version and restart once on the X11 transport. The session is saved by the
// normal quit; the replacement waits for this process (profile, Gecko host).
// The user's own display variables are restored for it (the display plan
// replaced them in this process).
bool g_applicationQuitting = false;  // a user quit is never a failed start

void relaunchOnX11(const dalinira::engine::DisplayEnvironment &original, const QString &why) {
  static bool started = false;
  if (started || g_applicationQuitting || QCoreApplication::closingDown()) return;
  started = true;
  qWarning().noquote() << "Native Wayland did not start:" << why << "- restarting on the X11 transport";
  QSettings settings;
  settings.setValue(QLatin1String(kNativeWaylandFallbackVersionKey), QStringLiteral(DALINIRA_BROWSER_VERSION));
  settings.setValue(QLatin1String(kNativeWaylandFallbackReasonKey), why.left(200));
  settings.sync();
  QStringList arguments;
  const QStringList current = QCoreApplication::arguments();
  for (int i = 1; i < current.size(); ++i) {
    if (current.at(i) == QLatin1String("--wait-for-pid")) {
      ++i;
      continue;
    }
    arguments << current.at(i);
  }
  arguments << QStringLiteral("--wait-for-pid") << QString::number(QCoreApplication::applicationPid());
  QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
  environment.insert(QStringLiteral("DALINIRA_NATIVE_WAYLAND"), QStringLiteral("0"));
  const auto restore = [&environment](const QString &name, const QByteArray &value) {
    if (value.isEmpty()) environment.remove(name);
    else environment.insert(name, QString::fromLocal8Bit(value));
  };
  restore(QStringLiteral("QT_QPA_PLATFORM"), original.qpaPlatform);
  restore(QStringLiteral("GDK_BACKEND"), original.gdkBackend);
  QProcess process;
  process.setProgram(QCoreApplication::applicationFilePath());
  process.setArguments(arguments);
  process.setProcessEnvironment(environment);
  process.setStandardOutputFile(QProcess::nullDevice());
  process.setStandardErrorFile(QProcess::nullDevice());
  if (!process.startDetached()) {
    qWarning() << "Could not restart DaliNira on X11; staying on native Wayland";
    return;  // the fallback is still recorded: the next start uses X11
  }
  qApp->quit();
}
#endif

// Gecko could not start in this process: there is no other engine to fall
// back to. Says why (a dialog where a display works, stderr always) and ends.
int failGeckoStartup(int &argc, char **argv, const QString &reason) {
  dalinira::engine::EngineResolver::recordStartupFailure(reason);
  std::fprintf(stderr, "DaliNira cannot start: %s\n", qPrintable(reason));
  const QByteArray platform = qgetenv("QT_QPA_PLATFORM").trimmed().toLower();
  if (platform.startsWith("offscreen") || platform.startsWith("minimal")) return 1;
  QApplication app(argc, argv);
  dalinira::application_identity::apply();
  dalinira::i18n::LanguageManager::instance().initialize();
  QMessageBox::critical(nullptr, I18n::text(QStringLiteral("app.gecko_startup_failed_title")),
                        I18n::text(QStringLiteral("app.gecko_startup_failed_body")).arg(reason.toHtmlEscaped()));
  return 1;
}

}  // namespace

int main(int argc, char *argv[]) {
  // Set application and organization names early so QSettings resolves the correct configuration paths
  dalinira::application_identity::apply();
  bool forceStandaloneOnboarding = false;
  bool checkDisplayTransport = false;
  QString verifyTorLiveOutDir;
  QString verifyTorR8OutDir;
  QString verifyTorFakeBin;
  qint64 waitForProcessId = 0;
  for (int i = 1; i < argc; ++i) {
    // Package smoke test: the dynamic loader resolved every linked library.
    if (qstrcmp(argv[i], "--version") == 0) {
      std::printf("DaliNira Browser %s\n", DALINIRA_BROWSER_VERSION);
      return 0;
    }
    if (qstrcmp(argv[i], "--check-gecko-runtime") == 0) return checkGeckoRuntime();
    if (qstrcmp(argv[i], "--check-tor-runtime") == 0) return checkTorRuntime();
    if (qstrcmp(argv[i], "--check-display-transport") == 0) checkDisplayTransport = true;
    const QString arg = QString::fromLocal8Bit(argv[i]);
    if (arg.startsWith(QLatin1String("--verify-tor-r7-live="))) {
      verifyTorLiveOutDir = arg.mid(21);
    } else if (arg.startsWith(QLatin1String("--verify-tor-r8-live="))) {
      verifyTorR8OutDir = arg.mid(21);
    } else if (arg.startsWith(QLatin1String("--verify-tor-fake-bin="))) {
      verifyTorFakeBin = arg.mid(22);
    }
    if (qstrcmp(argv[i], "--onboarding") == 0) {
      forceStandaloneOnboarding = true;
    } else if (qstrcmp(argv[i], "--wait-for-pid") == 0 && i + 1 < argc) {
      waitForProcessId = QString::fromLocal8Bit(argv[++i]).toLongLong();
    }
  }
  if ((!verifyTorLiveOutDir.isEmpty() || !verifyTorR8OutDir.isEmpty()) &&
      qEnvironmentVariable("DALINIRA_GUI_NETNS") != QLatin1String("1")) {
    // r9 (test only): the same verification in the user's own session, without a network
    // namespace, only for phase r9, explicitly requested and never as root.
    const bool r9UserSession = verifyTorLiveOutDir.isEmpty() && qEnvironmentVariable("DALINIRA_TOR_R9") == QLatin1String("1") &&
                               qEnvironmentVariable("DALINIRA_R8_PHASE") == QLatin1String("r9") && ::getuid() != 0 &&
                               ::geteuid() != 0;
    if (!r9UserSession) {
      std::fprintf(stderr, "Tor r7 verification requires the isolated GUI test harness.\n");
      return 2;
    }
  }

#if defined(Q_OS_UNIX)
  if (waitForProcessId > 1) {
    QElapsedTimer waitTimer;
    waitTimer.start();
    while (::kill(static_cast<pid_t>(waitForProcessId), 0) == 0 || errno == EPERM) {
      if (waitTimer.elapsed() >= 30000) {
        qCritical() << "Previous DaliNira process did not exit; not starting a second session"
                    << waitForProcessId;
        return 1;
      }
      QThread::msleep(25);
    }
  }
#else
  Q_UNUSED(waitForProcessId);
#endif

  // Development-only override for isolated local GStreamer plugin testing
  if (qEnvironmentVariableIntValue("DALINIRA_DEV_GST_FALLBACK") == 1) {
    const QString localGstPath = QDir::homePath() + QStringLiteral("/.local/usr/lib/gstreamer-1.0");
    if (QDir(localGstPath).exists()) {
      const QByteArray currentGstPath = qgetenv("GST_PLUGIN_PATH_1_0");
      if (currentGstPath.isEmpty()) {
        qputenv("GST_PLUGIN_PATH_1_0", localGstPath.toUtf8() + ":/usr/lib/gstreamer-1.0");
      } else if (!currentGstPath.contains(localGstPath.toUtf8())) {
        qputenv("GST_PLUGIN_PATH_1_0", localGstPath.toUtf8() + ":" + currentGstPath);
      }
    }
  }

  // DaliNira runs Gecko only.
  const auto initialEngine = dalinira::engine::EngineType::Gecko;

  // Native Wayland is the default transport when it is built in: Tor tabs
  // need Qt on a native Wayland connection (their private compositor).
  // planDisplay uses it only on a Wayland session with a Wayland display, so
  // X11 sessions keep X11.
  const auto displayEnvironment = dalinira::engine::DisplayEnvironment::fromProcess();
  bool nativeWaylandPreview = false;
#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
  // On unless DALINIRA_NATIVE_WAYLAND=0 (X11 transport, XWayland on Wayland
  // sessions). A failed start falls back to X11 and a version whose start
  // failed keeps X11; =force uses native Wayland without that fallback.
  const QString nativeWaylandSwitch = qEnvironmentVariable("DALINIRA_NATIVE_WAYLAND");
  const bool nativeWaylandForced = nativeWaylandSwitch == QLatin1String("force");
  nativeWaylandPreview = nativeWaylandSwitch != QLatin1String("0");
  if (nativeWaylandPreview && !nativeWaylandForced &&
      QSettings().value(QLatin1String(kNativeWaylandFallbackVersionKey)).toString() ==
          QLatin1String(DALINIRA_BROWSER_VERSION)) {
    nativeWaylandPreview = false;
    qWarning().noquote() << "Native Wayland failed to start with this version before; using the X11 transport"
                         << "(DALINIRA_NATIVE_WAYLAND=force tries it again).";
  }
  // Native Wayland presents only frames that Gecko certifies through the
  // frame-seal protocol. A runtime built without that patch draws nothing
  // under native Wayland (blank pages), so it uses XWayland instead.
  if (nativeWaylandPreview && !nativeWaylandForced &&
      displayEnvironment.session() == dalinira::engine::DisplayServer::Wayland &&
      !dalinira::engine::GeckoRuntime::supportsWaylandFrameSeal(
          dalinira::engine::GeckoRuntime::developmentPaths().greDirectory)) {
    nativeWaylandPreview = false;
    qWarning().noquote() << "The Gecko runtime has no Wayland frame-seal support; using the X11 transport (XWayland)"
                         << "(DALINIRA_NATIVE_WAYLAND=force tries native Wayland anyway).";
  }
#endif
  const auto displayPlan = dalinira::engine::planDisplay(displayEnvironment, nativeWaylandPreview);
  if (!displayPlan.engineSupported) {
    qCritical().noquote() << "DaliNira cannot start:" << displayPlan.note;
    return 2;
  }
  if (!displayPlan.note.isEmpty()) {
    qWarning().noquote() << displayPlan.note;
    if (checkDisplayTransport) std::printf("Display plan note: %s\n", qPrintable(displayPlan.note));
  }
  // The Gecko runtime must pass every check of GeckoRuntime::validate.
  {
    QStringList problems;
    if (!dalinira::engine::GeckoRuntime::validate(dalinira::engine::GeckoRuntime::developmentPaths(), &problems).isValid()) {
      const QString reason = problems.join(QLatin1Char('\n'));
      if (!checkDisplayTransport) return failGeckoStartup(argc, argv, reason);
      qCritical().noquote() << reason;
      return 2;
    }
  }
  // The engine choice of the multi-engine releases is retired once Gecko can
  // start (a failed start keeps it): the engine the user last ran decides
  // which of their workspaces the Gecko workspace starts from (SessionStore).
  dalinira::engine::applyDisplayPlan(displayPlan);
  dalinira::engine::EngineBackend::setSelectedEngineType(initialEngine);

#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
  // Qt 6.12.1 enables Wayland reconnect whenever QT_WAYLAND_RECONNECT is set
  // (qEnvironmentVariableIsSet, even for "0"). Unset it unconditionally before
  // QApplication construction in Native Wayland mode so an embedded child
  // QWindow (QWaylandSubSurface) never enters Qt's crashing reconnect path;
  // WaylandDisplayWatchdog handles real disconnects with fail-closed teardown.
  if (displayPlan.nativeWayland) {
    const auto reconnectPolicy = dalinira::engine::wayland::disableUnsafeQtWaylandReconnect();
    if (reconnectPolicy.wasSet) {
      qInfo().noquote()
          << "Native Wayland: unset inherited QT_WAYLAND_RECONNECT="
          << reconnectPolicy.previousValue
          << "for embedded QWaylandSubSurface safety (fail-closed teardown active)";
    }
  }
#endif

  // The embedded Gecko host window is a foreign X window: keep its siblings
  // (Settings and other internal Qt pages) alien.
  QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);

  // On a hybrid Wayland system with an Intel/AMD boot GPU the UI renders on
  // that GPU, yet glvnd loads the NVIDIA EGL stack too (~37 MB). Pin glvnd to
  // Mesa for this process (the Gecko host gets the same pin) when the policy
  // allows; before any QApplication exists.
  {
    const auto pin = dalinira::egl_vendor::decideMesaPin(
        QStringLiteral("/"), QStringLiteral("/usr/share/glvnd/egl_vendor.d"),
        QProcessEnvironment::systemEnvironment(), [](const QString &manifest) {
          return dalinira::engine::GeckoHostProcess::gpuSelectionAllowed(
              QStringLiteral("__EGL_VENDOR_LIBRARY_FILENAMES"), manifest);
        });
    if (pin.apply) qputenv("__EGL_VENDOR_LIBRARY_FILENAMES", pin.manifest.toUtf8());
    qInfo().noquote() << "EGL vendor pin:" << (pin.apply ? "Mesa" : "unchanged") << "-" << pin.reason;
  }

  // GIO's proxy resolver in this process is DaliNira's decision (before
  // anything asks GIO for its default resolver).
  dalinira::network::installGioProxyResolver();
  QApplication app(argc, argv);
  // Startup barrier marks (epoch ms), off unless QT_LOGGING_RULES enables
  // dalinira.gecko.startup.info: measurement only.
  static const QLoggingCategory startupMarks("dalinira.gecko.startup", QtWarningMsg);
  qCInfo(startupMarks) << "DNG-T qapplication" << QDateTime::currentMSecsSinceEpoch();
  const auto nativeDisplay = dalinira::engine::currentDisplayConnection();
  using dalinira::engine::DisplayTransport;
  const bool useNativeWayland = displayPlan.nativeWayland && nativeDisplay.connected &&
                                nativeDisplay.transport == DisplayTransport::Wayland;
  const auto presentation = dalinira::engine::displayCapabilities(nativeDisplay);
  if (!useNativeWayland && nativeDisplay.transport != DisplayTransport::Headless && !presentation.presentation) {
    qCritical().noquote() << presentation.reason;
    return 2; // Qt's actual connection disagrees with the pre-application plan.
  }
  if (displayPlan.nativeWayland && nativeDisplay.transport == DisplayTransport::X11) {
    qputenv("GDK_BACKEND", "x11");
    constexpr auto kFallbackNote =
        "Qt could not initialize native Wayland; Gecko will use the verified Qt X11 connection.";
    qWarning("%s", kFallbackNote);
    if (checkDisplayTransport) std::printf("Display fallback: %s\n", kFallbackNote);
  }
  bool useNativeWaylandGpu = false;
  // GPU rendering is the default in GPU builds: software WebRender plus the
  // per-frame SHM copies made scrolling heavy. DALINIRA_NATIVE_WAYLAND_GPU=0
  // forces software; =1 requires the GPU (no fallback, for diagnostics);
  // unset uses the GPU when it can and falls back to software otherwise.
  bool nativeWaylandGpuFallback = false;
#if defined(DALINIRA_NATIVE_WAYLAND_PREVIEW) && defined(DALINIRA_NATIVE_WAYLAND_GPU)
  {
    const QString gpuChoice = qEnvironmentVariable("DALINIRA_NATIVE_WAYLAND_GPU");
    useNativeWaylandGpu = useNativeWayland && gpuChoice != QLatin1String("0");
    nativeWaylandGpuFallback = gpuChoice != QLatin1String("1");
  }
#endif
  const QString transportSummary =
      QStringLiteral("Display transport: Qt=%1 Gecko selected=%2")
          .arg(dalinira::engine::activeDisplayBackend(),
               useNativeWayland ? (useNativeWaylandGpu ? QStringLiteral("wayland (intel gpu stage1)")
                                                       : QStringLiteral("wayland (software preview)"))
                                : dalinira::engine::activeDisplayBackend());
  qInfo().noquote() << transportSummary;
#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
  // Chrome-style window dragging by the tab on Wayland needs the compositor's
  // xdg_toplevel_drag_v1 (KWin 6.1+, recent Mutter/wlroots).
  if (QGuiApplication::platformName().startsWith(QLatin1String("wayland")) &&
      qEnvironmentVariable("DALINIRA_TAB_WINDOW_DRAG") != QLatin1String("0")) {
    const bool follow = dalinira::engine::wayland::qtWaylandHasGlobal("xdg_toplevel_drag_manager_v1");
    dalinira::desktop_tabs::TabDragController::instance().setWaylandWindowFollowDrag(follow);
    qInfo().noquote() << "Tab window dragging:"
                      << (follow ? "xdg_toplevel_drag (window follows the pointer)"
                                 : "compositor move (no xdg_toplevel_drag)");
  }
#endif
  if (checkDisplayTransport) std::printf("%s\n", qPrintable(transportSummary));
  dalinira::application_identity::apply();
  app.setApplicationVersion(QStringLiteral(DALINIRA_BROWSER_VERSION));

  dalinira::engine::GeckoBackend::Config geckoConfig;
  // The desktop's pointer theme for the page (the host's GTK cannot see it),
  // followed live while DaliNira runs (connected to the backend below).
  auto *desktopCursor = new dalinira::core::DesktopCursorTheme(&app);
  if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
    desktopCursor->watch();
    geckoConfig.cursorTheme = desktopCursor->current().theme;
    geckoConfig.cursorSize = desktopCursor->current().size;
  }
#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
  // Kept for the transport check's frame counters (DNG-WAYLAND-FRAMES).
  std::shared_ptr<dalinira::engine::wayland::GeckoWaylandHostConnection> waylandConnection;
  if (useNativeWayland) {
    geckoConfig.display = useNativeWaylandGpu
                              ? dalinira::engine::GeckoHostProcess::Display::IntelGpuWaylandPrototype
                              : dalinira::engine::GeckoHostProcess::Display::SoftwareWaylandPrototype;
    dalinira::engine::wayland::GeckoWaylandHostConnection::Config connectionConfig;
    connectionConfig.privateRoot = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    connectionConfig.gpuFallbackToSoftware = nativeWaylandGpuFallback;
    waylandConnection =
        std::make_shared<dalinira::engine::wayland::GeckoWaylandHostConnection>(std::move(connectionConfig));
    geckoConfig.nativeDisplay = waylandConnection;
  }
#endif
  if (checkDisplayTransport) {
    QTemporaryDir profile;
    if (!profile.isValid() || !nativeDisplay.connected) return 2;
    geckoConfig.dataDirectory = profile.filePath(QStringLiteral("gecko"));
    dalinira::engine::EngineStorageManager smokeStorage(profile.path());
    dalinira::engine::GeckoBackend backend(std::move(geckoConfig), &app);
    if (!backend.initialize(smokeStorage)) {
      qCritical().noquote() << backend.lastError();
      return 2;
    }
    auto *session = backend.session();
    const auto settled = [session] {
      if (session->state() != dalinira::engine::GeckoSession::State::Ready || session->views().isEmpty())
        return false;
      for (const auto *view : session->views())
        if (view->documentId().isEmpty()) return false;
      return true;
    };
    QEventLoop loop;
    const auto check = [&] {
      if (settled()) loop.quit();
    };
    QTimer::singleShot(20000, &loop, &QEventLoop::quit);
    QObject::connect(session, &dalinira::engine::GeckoSession::ready, &loop, check);
    QObject::connect(session, &dalinira::engine::GeckoSession::viewCreated, &loop,
                     [&](dalinira::engine::GeckoSessionView *view) {
      QObject::connect(view, &dalinira::engine::GeckoSessionView::documentChanged, &loop, check);
      check();
    });
    for (auto *view : session->views())
      QObject::connect(view, &dalinira::engine::GeckoSessionView::documentChanged, &loop, check);
    if (!settled()) loop.exec();
    const bool ready = settled();
    qInfo().noquote() << "Gecko display startup:" << (ready ? "authenticated" : "unavailable");
    std::printf("Gecko display startup: %s\n", ready ? "authenticated" : "unavailable");
#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
    // Native Wayland: which buffers the page actually committed (diagnostics
    // only; the check's result is unchanged). The first paint is a commit.
    if (waylandConnection) {
      QEventLoop frames;
      QTimer::singleShot(2000, &frames, &QEventLoop::quit);
      frames.exec();
      const QJsonObject c = waylandConnection->compositor()->counters();
      QJsonObject f;
      for (const char *key : {"admitted", "glxtestAdmitted", "dmabufOffered", "dmabufBuffers", "dmabufQtBuffers",
                              "dmabufCommits", "shmCommits", "unsupportedCommits", "oversizedBuffers", "lastRefusal",
                              "glDirectFrames", "glComposedFrames", "glFailedFrames", "glLastWhy", "glComposeReasons"})
        f.insert(QLatin1String(key), c.value(QLatin1String(key)));
      const QByteArray line = "DNG-WAYLAND-FRAMES " + QJsonDocument(f).toJson(QJsonDocument::Compact);
      qInfo("%s", line.constData());
      std::printf("%s\n", line.constData());
    }
#endif
    const bool clean = backend.shutdownHost(10000);
    QFile hostOutput(backend.dataDirectory() + QStringLiteral("/host-output.log"));
    if (hostOutput.open(QIODevice::ReadOnly)) {
      while (!hostOutput.atEnd()) {
        const auto line = hostOutput.readLine().trimmed();
        if (line.startsWith("DNG-DISPLAY ")) {
          qInfo("%s", line.constData());
          std::printf("%s\n", line.constData());
        }
      }
    }
    std::fflush(stdout);
    return ready && clean ? 0 : 2;
  }
  const QString retiredEngineChoice = dalinira::engine::EngineResolver::retireStoredEngineChoice();
  const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
  QDir().mkpath(dataDir);
  // Owner-only before the Gecko host (below) creates its profile and run
  // directories in it, as BrowserProfileService also enforces later.
  QFile::setPermissions(dataDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);

  // One DaliNira per data directory: its Gecko profile cannot be opened
  // twice. A later launch (a link from another application, the desktop
  // entry) hands its pages to the running process and exits before it would
  // start a second Gecko host.
  const QList<QUrl> launchUrls = dalinira::core::SingleInstance::urlsFromArguments(QCoreApplication::arguments());
  // An installed web app's launcher (--app-id=<id>) opens that app in its own
  // window; an unknown or invalid id opens nothing.
  const QString launchAppId = dalinira::core::SingleInstance::appIdFromArguments(QCoreApplication::arguments());
  dalinira::core::SingleInstance singleInstance;
  if (!forceStandaloneOnboarding) {
    const QString instanceSocket = dalinira::core::SingleInstance::socketPath(dataDir);
    const dalinira::core::SingleInstance::Request launchRequest{launchUrls, launchAppId};
    if (dalinira::core::SingleInstance::forward(instanceSocket, launchRequest)) {
      qInfo() << "DaliNira is already running: the launch request was handed to it";
      return 0;
    }
    if (!singleInstance.listen(instanceSocket)) {
      // A process that started at the same moment won the socket.
      if (dalinira::core::SingleInstance::forward(instanceSocket, launchRequest)) return 0;
      qWarning() << "DaliNira could not receive later launches at" << instanceSocket;
    }
  }
  // Gecko's engine-scoped settings in place before anything (interface
  // language, theme, profile, blocker) reads them; a retired engine's are
  // saved to its own store first (core/engine_settings_scope.h).
  dalinira::core::EngineSettingsScope::activateApplication(initialEngine, dataDir);
  auto *powerSaver = new dalinira::PowerSaver(&app);
  // Installations from before Gecko became the default ran Chromium without
  // storing that choice.
  const QString lastEngine = retiredEngineChoice.isEmpty() ? QStringLiteral("chromium") : retiredEngineChoice;
  // A user who last ran Chromium or WebKit keeps that workspace's New Tab and
  // interface data as Gecko's starting point (copy-only, once).
  {
    const auto seeded = dalinira::core::RetiredEngineMigration::seedGecko(lastEngine, QSettings().fileName(), dataDir);
    if (seeded.interfaceKeys || seeded.newTabKeys || seeded.background)
      qInfo().noquote() << "Gecko workspace data seeded from" << lastEngine << ":" << seeded.interfaceKeys
                        << "interface keys," << seeded.newTabKeys << "New Tab keys, background" << seeded.background;
  }

  // Moving the memory of sleeping tabs to zram needs every page process in a
  // group of its own, inside a scope that DaliNira and all its later children
  // belong to: before the audio bridge and the Gecko host start. Off by default,
  // and never a reason not to start.
  std::unique_ptr<dalinira::PageProcessGroups> pageProcessGroups;
  if (QSettings().value(QStringLiteral("performance/compressSleepingTabs"), false).toBool()) {
    const auto swap = dalinira::currentSwapSafety();
    if (swap != dalinira::SwapSafety::NoSwap && swap != dalinira::SwapSafety::NoZram) {
      QString reason;
      pageProcessGroups = dalinira::PageProcessGroups::create(&reason);
      if (!pageProcessGroups) qWarning().noquote() << "The memory of sleeping tabs is not compressed:" << reason;
    }
  }

  // The Gecko host starts as soon as its display connection, data directory
  // and engine settings are known: its own start-up (seconds on a new
  // profile) overlaps the interface, policy and profile set-up below instead
  // of following it. It needs none of them; it is registered, connected to
  // the profile and given its cookie policy below, before the event loop can
  // deliver its readiness.
  // Start DaliNira's private PipeWire DSP bridge before Gecko spawns so normal
  // Gecko audio (including DRM/Widevine sites like Spotify and Netflix) routes
  // cleanly through DaliNira's Audio Effects without affecting other OS apps.
  dalinira::audio::PipeWireAudioBridge *pipeWireAudio = nullptr;
  if (!forceStandaloneOnboarding &&
      QGuiApplication::platformName() != QLatin1String("offscreen") &&
      !qEnvironmentVariableIsSet("DALINIRA_DISABLE_PIPEWIRE_AUDIO")) {
    auto *bridge = new dalinira::audio::PipeWireAudioBridge(&app);
    if (bridge->start()) {
      pipeWireAudio = bridge;
      geckoConfig.audioSinkName = bridge->sinkName();
      // shutdown(), not stop(): a reconnect pending after a PipeWire
      // restart must not start again during teardown.
      QObject::connect(&app, &QCoreApplication::aboutToQuit, bridge,
                       &dalinira::audio::PipeWireAudioBridge::shutdown);
    } else {
      qInfo().noquote() << "[DaliNira PipeWire] Native DSP unavailable; using Web Audio fallback:"
                        << bridge->lastError();
      bridge->deleteLater();
    }
  }
  // Meeting microphone A2: DaliNira's noise-suppressed virtual microphone.
  // The setting (off by default) decides whether it exists; the host learns
  // its name now and prefers it whenever it is present.
  dalinira::audio::PipeWireMicrophoneBridge *microphoneBridge = nullptr;
  if (pipeWireAudio) {
    microphoneBridge = new dalinira::audio::PipeWireMicrophoneBridge(&app);
    geckoConfig.microphoneName = dalinira::audio::PipeWireMicrophoneBridge::sourceDescription();
    // Shut down only after the Gecko host has exited (end of main), never on
    // aboutToQuit: a page still recording holds the source with DONT_MOVE,
    // and removing it under a live host raced the host's own shutdown.
  }
  auto *microphoneEffects = new dalinira::audio::MicrophoneEffectsController(microphoneBridge, &app);

  geckoConfig.pageSwap = pageProcessGroups != nullptr;
  dalinira::engine::EngineStorageManager engineStorage(dataDir);
  qCInfo(startupMarks) << "DNG-T host-spawn-begin" << QDateTime::currentMSecsSinceEpoch();
  auto geckoBackend = std::make_unique<dalinira::engine::GeckoBackend>(std::move(geckoConfig), &app);
  // Moves the memory of lightly sleeping tabs to zram; null unless the feature
  // is on. Declared after the groups, so that its worker ends before they go;
  // connected before the host starts, because a page process must enter its
  // group within milliseconds of its birth.
  std::unique_ptr<dalinira::TabSwapController> tabSwap;
  if (pageProcessGroups) {
    using dalinira::TabSwapController;
    using dalinira::engine::GeckoSession;
    auto *session = geckoBackend->session();
    tabSwap = std::make_unique<TabSwapController>(TabSwapController::backendFor(
        pageProcessGroups.get(),
        [session = QPointer<GeckoSession>(session)](std::function<void(QList<qint64>)> done) {
          if (session) session->requestSwappableProcesses(std::move(done));
          else done({});
        }));
    auto *swap = tabSwap.get();
    QObject::connect(session, &GeckoSession::contentProcessStarted, swap, &TabSwapController::onProcessStarted);
    QObject::connect(session, &GeckoSession::contentProcessGone, swap, &TabSwapController::onProcessGone);
    // hostExited also covers a host that was stopped on purpose.
    QObject::connect(session, &GeckoSession::disconnected, swap, &TabSwapController::onSessionLost);
    QObject::connect(session, &GeckoSession::hostExited, swap, &TabSwapController::onSessionLost);
  }
  // The host starts now and is ready later; its tabs wait for it.
  if (!geckoBackend->initialize(engineStorage))
    qWarning().noquote() << "The Gecko host did not start:" << geckoBackend->lastError();

  // Initialize central i18n / multi-language system
  dalinira::i18n::LanguageManager::instance().initialize();
  // A live language switch refreshes every open window without recreating tabs.
  dalinira::i18n::installApplicationRetranslator();

  const QIcon appIcon = BrowserIcons::appIcon();
  if (!appIcon.isNull()) {
    app.setWindowIcon(appIcon);
  }

  app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
  // A worn Firefox theme decides light or dark from the start.
  dalinira::theme::syncFirefoxThemeAppearance();
  dalinira::layout::applyApplicationTheme(
      &app, dalinira::layout::currentAppearanceTheme());
  dalinira::theme::applyActiveThemeToApplicationPalette(&app);
  dalinira::layout::installMenuAppearance(&app);
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
  if (auto *hints = QGuiApplication::styleHints()) {
    QObject::connect(hints, &QStyleHints::colorSchemeChanged, &app, [](Qt::ColorScheme) {
      if (dalinira::layout::currentAppearanceTheme() == dalinira::layout::AppearanceTheme::System) {
        BrowserWindow::applyAppearanceToAllWindows(QStringLiteral("system"));
      }
    });
  }
#endif

  // Load browser policy
  QString policyError;
  const QString installedPolicyPath = dalinira::application_identity::applicationDirectory() + QStringLiteral("/browser_policy.json");
  const QString policyPath = QFileInfo::exists(installedPolicyPath)
      ? installedPolicyPath
      : QStringLiteral(DALINIRA_BROWSER_POLICY_PATH);
  const BrowserPolicy policy = BrowserPolicy::load(policyPath, &policyError);

  // Initialize Core Services
  BrowserProfileService profileService(dataDir, &policy, &app);

  {
    // DaliNira's download manager asks where to save and fetches.
    QObject::connect(geckoBackend.get(), &dalinira::engine::GeckoBackend::downloadContextRequested,
                     &profileService, &BrowserProfileService::handleDownloadContext);
    auto *geckoPtr = geckoBackend.get();
    dalinira::engine::EngineBackend::registerBackend(dalinira::engine::EngineType::Gecko, std::move(geckoBackend));
    geckoPtr->bindTrackerStats(profileService.trackerStats());
    QObject::connect(desktopCursor, &dalinira::core::DesktopCursorTheme::changed, geckoPtr,
                     &dalinira::engine::GeckoBackend::setCursorTheme);
    profileService.applyEngineCookiePolicy();  // the profile's cookie setting, enforced by Gecko

    // Live-applicable Gecko preferences (DoH, JS, images, popups, autoplay, EME,
    // mixed content, fullscreen, spellcheck, accept-language) stay in sync with
    // user.js without restarting Gecko.
    const QString prefsIni = dataDir + QStringLiteral("/browser-preferences.ini");
    // Which extensions are pinned to the toolbar is the profile's
    // ("extensions/pinned" in its browser-preferences.ini).
    if (auto *session = geckoPtr->session())
      session->extensionRegistry()->attachPinnedStore(prefsIni);
    const auto pushLiveGeckoPrefs = [geckoPtr, powerSaver, &profileService, prefsIni] {
      const QSettings appSettings;
      const QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
      bool envProxy = false;
      for (const char *var : {"http_proxy", "https_proxy", "all_proxy", "HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY"}) {
        if (!env.value(QString::fromLatin1(var)).trimmed().isEmpty()) {
          envProxy = true;
          break;
        }
      }
      QJsonObject live = dalinira::engine::GeckoHostProcess::livePreferencesFor(prefsIni, &appSettings, envProxy);
      // Shown over a page that waits for the ad blocker (blocker-wait.js).
      for (const char *key : {"title", "detail", "open"})
        live.insert(QStringLiteral("dalinira.blockerwait.") + QLatin1String(key),
                    I18n::text(QStringLiteral("blocker_wait.") + QLatin1String(key)));
      live.insert(QStringLiteral("dalinira.blockerwait.light"), dalinira::desktop_tabs::tabsUseLightTheme());
      live.insert(QStringLiteral("dalinira.power.saving"), powerSaver->isActive());
      geckoPtr->setLivePreferences(live);
      const bool useStrictFp = profileService.etpMode() == QLatin1String("strict") ||
                               profileService.isStrictResistFingerprintingEnabled() ||
                               (profileService.etpMode() == QLatin1String("custom") &&
                                profileService.etpCustomSuspectedFingerprinters() == QLatin1String("all"));
      geckoPtr->setFingerprintingProfile(useStrictFp ? QStringLiteral("strict") : QStringLiteral("standard"));
    };
    pushLiveGeckoPrefs();
    QObject::connect(&profileService, &BrowserProfileService::contentSettingsChanged, geckoPtr, pushLiveGeckoPrefs);
    QObject::connect(powerSaver, &dalinira::PowerSaver::activeChanged, geckoPtr, pushLiveGeckoPrefs);
    QObject::connect(&dalinira::i18n::LanguageManager::instance(), &dalinira::i18n::LanguageManager::languageChanged, geckoPtr, pushLiveGeckoPrefs);
    QObject::connect(&profileService, &BrowserProfileService::secureDnsChanged, geckoPtr, pushLiveGeckoPrefs);
    QObject::connect(&profileService, &BrowserProfileService::trackingProtectionChanged, geckoPtr, pushLiveGeckoPrefs);
  }

  TabManager tabManager(&app);
  tabManager.performanceManager()->setPowerSaving(powerSaver->isActive());
  QObject::connect(powerSaver, &dalinira::PowerSaver::activeChanged, tabManager.performanceManager(),
                   &dalinira::TabPerformanceManager::setPowerSaving);
  if (tabSwap) {
    using dalinira::TabPerformanceManager;
    auto *swap = tabSwap.get();
    auto *performance = tabManager.performanceManager();
    QObject::connect(performance, &TabPerformanceManager::tabFrozen, swap, [swap, &tabManager](TabManager::TabId id) {
      const auto *record = tabManager.record(id);
      swap->onTabFrozen(id, record && record->lifecycle ? record->lifecycle->rendererProcessId() : 0);
    });
    // A click on a sleeping tab: tabActivated comes at once, tabResumed only
    // when the host has answered. Waking without a click has only the latter,
    // and a page the host woke by itself only the notice that it is active.
    QObject::connect(&tabManager, &TabManager::tabActivated, swap, &dalinira::TabSwapController::onTabAwake);
    QObject::connect(performance, &TabPerformanceManager::tabResumed, swap, &dalinira::TabSwapController::onTabAwake);
    QObject::connect(performance, &TabPerformanceManager::tabRestored, swap, &dalinira::TabSwapController::onTabAwake);
    QObject::connect(performance, &TabPerformanceManager::tabLifecycleStateChanged, swap,
                     [swap](TabManager::TabId id, dalinira::TabLifecycleState state) {
      if (state == dalinira::TabLifecycleState::Active) swap->onTabAwake(id);
    });
    // Full sleep wakes the page to save it; a refusal may leave it asleep.
    QObject::connect(performance, &TabPerformanceManager::tabAboutToSleep, swap, &dalinira::TabSwapController::pause);
    QObject::connect(performance, &TabPerformanceManager::tabDiscarded, swap, &dalinira::TabSwapController::onTabGone);
    QObject::connect(&tabManager, &TabManager::tabRemoved, swap, &dalinira::TabSwapController::onTabGone);
  }
  const QString initialEngineScope = dalinira::engine::engineKey(initialEngine);
  // The first start after the update to Gecko-only carries over the open tabs
  // of the engine the user last ran when Gecko has no workspace yet.
  if (SessionStore::seedGeckoWorkspaceIfNeeded(dataDir, lastEngine))
    qInfo().noquote() << "Gecko workspace seeded from the" << lastEngine << "workspace";
  SessionStore sessionStore(dataDir, initialEngineScope);
  auto *audioEffects = new WebAudioEffectsController(&app);
  if (pipeWireAudio && pipeWireAudio->isActive()) {
    audioEffects->attachNativePipeWireBridge(pipeWireAudio);
  }
  {
    audioEffects->setMicrophoneEffects(microphoneEffects);
  }
  auto *songFinderSettings = new SongFinderSettings(&app);
  auto *songRecognition = new SongRecognitionService(songFinderSettings, &app);
  auto *mediaDownload = new MediaDownloadService(dataDir, &app);
  if (qEnvironmentVariableIntValue("DALINIRA_FEATURE_DIAGNOSTICS") == 1) {
    auto *diagnostics = new PerformanceDiagnostics(
        &tabManager, audioEffects, songRecognition, &app);
    diagnostics->start();
  }

  BrowserServices services;
  services.profileService = &profileService;
  services.tabManager = &tabManager;
  services.policy = &policy;
  services.sessionStore = &sessionStore;
  services.audioEffects = audioEffects;
  services.songFinderSettings = songFinderSettings;
  services.songRecognition = songRecognition;
  services.mediaDownload = mediaDownload;
  dalinira::TabArchiver tabArchiver(&profileService, &tabManager);
  services.tabArchiver = &tabArchiver;

  // TabDragController delegates for tab dragging between windows.
  BrowserWindow::installTabDragDelegates();

  // A normal browser window as the startup opens it: with the saved session
  // (when restoring is on) or the command line's pages, else a first tab.
  const auto openBrowserWindow = [services, &policy, &sessionStore, initialEngineScope](
                                     const QList<QUrl> &urls, bool restoreWithUrls) -> BrowserWindow * {
    auto *window = new BrowserWindow(services);
    {
      QSettings settings;
      window->restoreSavedWindowGeometry(settings);
    }
    bool restored = false;
    if ((urls.isEmpty() || restoreWithUrls) && policy.allowsSessionRestore() &&
        QSettings().value(QStringLiteral("browser/restoreSession"), true).toBool()) {
      const auto savedTabs = sessionStore.load(initialEngineScope);
      if (!savedTabs.isEmpty()) {
        window->restoreSession(savedTabs);
        restored = true;
      }
    }
    if (restored) {
      for (const QUrl &url : urls) window->addNewTab(url);
    } else if (!urls.isEmpty()) {
      window->openStartupUrl(urls.first());
      for (qsizetype i = 1; i < urls.size(); ++i) window->addNewTab(urls.at(i));
    } else {
      window->ensureInitialTab();
    }
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->show();
    return window;
  };
  // A web app window that needs a browser window while none is open (the app
  // was started first, or the others were closed): its pages join the saved
  // session, which is never replaced by them alone.
  BrowserWindow::setBrowserWindowOpener([openBrowserWindow](const QList<QUrl> &urls) {
    return openBrowserWindow(urls, true);
  });
  const dalinira::core::WebAppInstaller installedApps(
      dataDir,
      QGuiApplication::platformName() == QLatin1String("offscreen")
          ? QString()
          : dalinira::core::WebAppInstaller::defaultApplicationsDirectory(),
      dalinira::core::WebAppInstaller::defaultExecutable());
  if (launchAppId.isEmpty() && QGuiApplication::platformName() != QLatin1String("offscreen")) {
    if (installedApps.installedApps().isEmpty()) {
      installedApps.removeHubLauncher();
    } else if (QFileInfo::exists(installedApps.hubDesktopFilePath())) {
      installedApps.ensureHubLauncher();
    }
  }
  const auto resolveLaunchApp = [&installedApps](const QString &requestedId) -> std::optional<dalinira::core::InstalledWebApp> {
    if (requestedId == dalinira::core::WebAppInstaller::hubAppId()) {
      const QString lastId = dalinira::webapp::WebAppQuickLauncherSettings::instance().lastActiveAppId();
      if (!lastId.isEmpty()) {
        if (const auto last = installedApps.find(lastId)) return last;
      }
      const auto all = installedApps.installedApps();
      if (!all.isEmpty()) return all.first();
      return std::nullopt;
    }
    return installedApps.find(requestedId);
  };
  std::optional<dalinira::core::InstalledWebApp> launchApp;
  if (!launchAppId.isEmpty()) {
    launchApp = resolveLaunchApp(launchAppId);
    if (!launchApp) qWarning().noquote() << "No installed web app" << launchAppId;
  }

  QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, [] {
    for (QWidget *widget : QApplication::topLevelWidgets()) {
      if (auto *bw = qobject_cast<BrowserWindow *>(widget)) {
        // A web app window is never the browser's session or window size.
        if (!bw->isMinimized() && !bw->isWebAppWindow()) {
          bw->saveSessionNow();
          QSettings settings;
          bw->saveWindowGeometry(settings);
          break;
        }
      }
    }
  });

  const bool isVerifyTorLive = !verifyTorLiveOutDir.isEmpty() || !verifyTorR8OutDir.isEmpty();
  const bool onboardingNeeded = !isVerifyTorLive && (forceStandaloneOnboarding ||
      dalinira::onboarding::OnboardingManager::shouldShow());
  if (onboardingNeeded && launchUrls.isEmpty() && !launchApp) {
    // Show ONLY the dedicated standalone setup window (like Zen Browser)
    auto *receiver = new dalinira::onboarding::ProfileDataReceiverAdapter(&profileService, &app);
    auto *searchPrivacy = new dalinira::onboarding::ProfileSearchPrivacyAdapter(&profileService, &app);
    auto *defaultIntegration = new dalinira::core::SystemDefaultBrowserIntegration(&app);

    auto *onboardingWindow = new dalinira::onboarding::OnboardingWindow(
        receiver, searchPrivacy, defaultIntegration);

    QObject::connect(onboardingWindow, &dalinira::onboarding::OnboardingWindow::onboardingFinished,
                     [services] {
      // Apply selected layout and appearance theme
      const QString preferredLayout = dalinira::onboarding::OnboardingManager::instance().selectedLayout();
      const auto layoutMode = dalinira::layout::layoutModeFromString(
          preferredLayout, dalinira::layout::BrowserLayoutMode::Classic);
      dalinira::layout::setPersistedLayoutMode(layoutMode);

      const QString preferredTheme = dalinira::onboarding::OnboardingManager::instance().selectedTheme();
      const auto theme = dalinira::layout::appearanceThemeFromString(preferredTheme);
      dalinira::layout::applyApplicationTheme(qobject_cast<QApplication *>(qApp), theme);

      // Launch main browser window now that onboarding is completed
      auto *mainWindow = new BrowserWindow(services);
      {
        QSettings settings;
        mainWindow->restoreSavedWindowGeometry(settings);
      }
      mainWindow->addNewTab(QUrl(QStringLiteral("dalinira://newtab/")));
      mainWindow->setAttribute(Qt::WA_DeleteOnClose);
      mainWindow->show();
      // No default-browser prompt on this run: setup just offered the choice
      // (or the user skipped setup); the regular check runs from next start.
    });

    QObject::connect(onboardingWindow, &dalinira::onboarding::OnboardingWindow::onboardingDismissed,
                     [&app] {
      app.quit();
    });

    onboardingWindow->setAttribute(Qt::WA_DeleteOnClose);
    onboardingWindow->show();
  } else {
    // An installed app's launcher opens only the app's window (and a browser
    // window for pages also on its command line); otherwise the normal
    // browser launch, with the command line's pages if any.
    if (launchApp) BrowserWindow::openWebAppWindow(services, *launchApp);
    if (!launchApp || !launchUrls.isEmpty()) {
      BrowserWindow *window = openBrowserWindow(launchUrls, false);
      if (!isVerifyTorLive) {
        QTimer::singleShot(1200, window, [window] { checkDefaultBrowser(window); });
      } else if (!verifyTorR8OutDir.isEmpty()) {
        // Opt-in r8 verification: real bundled C Tor (F0 offline, r8 real network).
        window->resize(1280, 800);
        QTimer::singleShot(1500, window, [window, &app, verifyTorR8OutDir] {
          dalinira::tor::runTorR8LiveVerification(window, app, verifyTorR8OutDir);
        });
      } else {
        // Opt-in r7 verification with an offline fake Tor daemon.
        window->resize(1280, 800);
        QTimer::singleShot(1500, window, [window, &app, &profileService, &sessionStore, services,
                                          initialEngineScope, verifyTorLiveOutDir, verifyTorFakeBin
#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
                                          , waylandConnection
#endif
                                          ]() mutable {
          using namespace dalinira::tor;
          QDir().mkpath(verifyTorLiveOutDir);
          QJsonObject report;
          QJsonArray failures;
          auto recCheck = [&](const QString &name, bool ok, const QString &detail = {}) {
            QJsonObject c;
            c.insert(QStringLiteral("ok"), ok);
            if (!detail.isEmpty()) c.insert(QStringLiteral("detail"), detail);
            report.insert(name, c);
            if (!ok) failures.append(name + (detail.isEmpty() ? QString() : QStringLiteral(": ") + detail));
            std::printf("[%s] %s%s\n", ok ? "PASS" : "FAIL", qPrintable(name),
                        detail.isEmpty() ? "" : qPrintable(QStringLiteral(" :: ") + detail));
            std::fflush(stdout);
          };
          auto waitFor = [](const std::function<bool()> &pred, int timeoutMs) {
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < timeoutMs) {
              QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
              if (pred()) return true;
              QThread::msleep(20);
            }
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
            return pred();
          };
          auto grabRealWindow = [](BrowserWindow *w, QWidget *overlayPopup, const QString &filePath) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
            QThread::msleep(80);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
            QPixmap shot = w->grab();
            if (overlayPopup && overlayPopup->isVisible()) {
              QPixmap popShot = overlayPopup->grab();
              QPainter p(&shot);
              const QPoint winOrigin = w->mapToGlobal(QPoint(0, 0));
              QPoint rel = overlayPopup->pos() - winOrigin;
              rel.setX(qBound(8, rel.x(), qMax(8, shot.width() - popShot.width() - 8)));
              rel.setY(qBound(8, rel.y(), qMax(8, shot.height() - popShot.height() - 8)));
              p.drawPixmap(rel, popShot);
              p.end();
            }
            const bool saved = shot.save(filePath, "PNG");
            if (saved) QFile::setPermissions(filePath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
            return saved;
          };

          // Wait for real Gecko host + Native Wayland frame commits on the real normal tab.
          auto *geckoBackend = qobject_cast<dalinira::engine::GeckoBackend *>(
              dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
          const bool geckoReady = waitFor([&]() {
            return geckoBackend && geckoBackend->session() &&
                   geckoBackend->session()->state() == dalinira::engine::GeckoSession::State::Ready;
          }, 20000);
          recCheck(QStringLiteral("normal.gecko_host_ready"), geckoReady);

          QJsonObject waylandCounters;
          bool framesPresented = false;
#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
          if (waylandConnection && waylandConnection->compositor()) {
            // A page's own content must be shown, not just any commit counted: r3 passed on
            // compositor-wide commits while Gecko's content sub-surface was dropped and the
            // page stayed fenced. A page counts once its readiness fence was certified by a
            // presented frame and no content buffer was unsupported.
            framesPresented = waitFor([&]() {
              const QJsonObject c = waylandConnection->compositor()->counters();
              for (const QJsonValue &v : c.value(QStringLiteral("pages")).toArray()) {
                const QJsonObject p = v.toObject();
                if (p.value(QStringLiteral("fencesCertified")).toInt() > 0 &&
                    !p.value(QStringLiteral("awaitingContentReady")).toBool(true) &&
                    p.value(QStringLiteral("unsupportedBuffers")).toInt() == 0)
                  return true;
              }
              return false;
            }, 15000);
            waylandCounters = waylandConnection->compositor()->counters();
          }
#endif
          report.insert(QStringLiteral("platformName"), QGuiApplication::platformName());
          report.insert(QStringLiteral("waylandCounters"), waylandCounters);
          recCheck(QStringLiteral("normal.native_wayland_active"),
                   QGuiApplication::platformName().startsWith(QLatin1String("wayland")),
                   QGuiApplication::platformName());
          recCheck(QStringLiteral("normal.gecko_frames_committed"), framesPresented,
                   QString::fromUtf8(QJsonDocument(waylandCounters).toJson(QJsonDocument::Compact)));

          // Normal DaliNira security & feature preservation (Lang vault, uBlock Origin / site protection, Tor default OFF).
          auto *tor = window->torService();
          recCheck(QStringLiteral("tor.default_off_at_startup"),
                   tor && !tor->isEnabled() && !tor->isConnected() &&
                       tor->state() == TorSessionState::Disabled &&
                       tor->controller()->sessionManager()->torPid() <= 0 &&
                       tor->ephemeralRootDirectory().isEmpty());
          recCheck(QStringLiteral("tor.toolbar_button_visible"),
                   window->torButton() && window->torButton()->isVisible());
          recCheck(QStringLiteral("tor.banner_hidden_on_normal_tab"),
                   window->torBanner() && !window->torBanner()->isVisible() && !window->isActiveTabTor());
          recCheck(QStringLiteral("normal.lang_vault_available"),
                   profileService.credentialVault() != nullptr);
          recCheck(QStringLiteral("normal.site_protection_available"),
                   profileService.siteProtection() != nullptr);

          // Screenshot 1: Real main browser window (Tor OFF, normal Gecko tab live).
          recCheck(QStringLiteral("screenshot.01_main_window"),
                   grabRealWindow(window, nullptr, verifyTorLiveOutDir + QStringLiteral("/01-main-browser-window.png")));

          // Screenshot 2: Real Tor Control Popup opened from TorToolbarButton (default OFF).
          window->torButton()->click();
          waitFor([&]() { return window->torButton()->popup() && window->torButton()->popup()->isVisible(); }, 2000);
          auto *popup = window->torButton()->popup();
          recCheck(QStringLiteral("tor.control_popup_visible_and_off"),
                   popup && popup->isVisible() && !popup->enableToggle()->isChecked() &&
                       popup->bootstrapBar()->value() == 0 &&
                       !popup->newIdentityButton()->isEnabled() &&
                       !popup->newTorTabButton()->isEnabled() &&
                       popup->anonymityNoticeLabel()->text().contains(QStringLiteral("Tor Browser")));
          // The screenshot only counts when the popup is really shown and composited into it
          // (r3: a refused Wayland popup left a byte-identical copy of screenshot 01).
          recCheck(QStringLiteral("screenshot.02_tor_control_panel"),
                   popup && popup->isVisible() &&
                       grabRealWindow(window, popup, verifyTorLiveOutDir + QStringLiteral("/02-tor-control-panel.png")));
          window->torButton()->hidePopup();

          // Fail-closed BEFORE Tor is connected: cannot open a Tor tab or fall back to direct internet.
          const int tabsBeforeFailClosed = window->tabCount();
          recCheck(QStringLiteral("tor.open_tab_refused_when_disabled"),
                   window->openTorTab(QUrl(QStringLiteral("https://blocked-when-off.invalid/"))) == -1 &&
                       window->tabCount() == tabsBeforeFailClosed);

          // Enable Tor ONLY via offline fake Tor daemon (zero real Tor network traffic).
          QTemporaryDir fakeStage;
          const QString stagedFake = fakeStage.path() + QStringLiteral("/fake-tor");
          const QString ephRoot = fakeStage.path() + QStringLiteral("/tor-runtime");
          const bool stagedOk = !verifyTorFakeBin.isEmpty() && fakeStage.isValid() &&
              QFile::copy(QFileInfo(verifyTorFakeBin).absoluteFilePath(), stagedFake) &&
              QFile::setPermissions(stagedFake, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
          recCheck(QStringLiteral("tor.offline_fake_daemon_staged"), stagedOk, verifyTorFakeBin);

          if (stagedOk && tor) {
            TorBrowserService::EnableOptions opts;
            opts.binaryOptions.explicitBinaryPath = stagedFake;
            opts.binaryOptions.allowSystemFallback = false;
            opts.binaryOptions.requireBundledManifest = false;
            opts.ephemeralRootDirectory = ephRoot;
            opts.disableNetwork = false;
            opts.allowTestEnv = true;
            opts.testEnvironment.insert(QStringLiteral("DALINIRA_FAKE_TOR_MODE"), QStringLiteral("offline-page"));
            opts.offlinePageFixture = true;

            QString enErr;
            const bool started = tor->enableTor(opts, &enErr);
            const bool connected = started && waitFor([&]() { return tor->isConnected(); }, 8000);
            recCheck(QStringLiteral("tor.offline_connected_100pct"),
                     connected && tor->bootstrapProgress() == 100 && tor->canOpenTorTab(), enErr);

            // Open a real Tor tab inside BrowserWindow alongside the real normal Gecko tab.
            const QUrl fixtureUrl(QStringLiteral("http://tor-r7.invalid/"));
            const QUrl fixtureNext(fixtureUrl.resolved(QUrl(QStringLiteral("/next"))));
            const int torIdx = window->openTorTab(fixtureUrl);
            recCheck(QStringLiteral("tor.tab_opened_and_visually_separated"),
                     torIdx >= 0 && window->isActiveTabTor() &&
                         window->tabStrip() && window->tabStrip()->isTabTor(torIdx) &&
                         !window->tabStrip()->isTabTor(0) &&
                         window->torBanner() && window->torBanner()->isVisible());

            using dalinira::engine::GeckoSession;
            const auto loaded = [&](const QUrl &url, const QString &title) {
              return window->isActiveTabTor() && window->currentEngineView() &&
                     window->currentTabUrl() == url && window->currentTabTitle() == title &&
                     !window->isCurrentTabLoading();
            };
            const QString firstTitle = QStringLiteral("Tor r7 first document");
            const QString nextTitle = QStringLiteral("Tor r7 second document");
            const bool firstLoaded = waitFor([&] { return loaded(fixtureUrl, firstTitle); }, 20000);
            recCheck(QStringLiteral("tor.real_gecko_page_over_authenticated_remote_dns_socks"), firstLoaded);
#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
            QImage sealedPage;
            QJsonObject torCounters;
            const bool sealedPixels = firstLoaded && waitFor([&] {
              auto *backend = window->torGeckoBackend();
              if (!backend) return false;
              auto *transport = dynamic_cast<dalinira::engine::wayland::GeckoWaylandHostConnection *>(
                  backend->nativeDisplay());
              if (!transport) return false;
              auto *compositor = transport->compositor();
              auto *session = backend->session();
              auto *page = compositor->page(session->generation(), session->primaryWindowId(), nullptr);
              torCounters = compositor->counters();
              if (!page || page->isAwaitingContentReady() ||
                  page->inspect().value(QStringLiteral("fencesCertified")).toInt() < 1 ||
                  torCounters.value(QStringLiteral("shmCommits")).toInt() < 1 ||
                  torCounters.value(QStringLiteral("dmabufCommits")).toInt() != 0 ||
                  compositor->clipboard() || transport->gpuDevice()) return false;
              const QImage frame = page->presentedFrame();
              if (frame.isNull()) return false;
              int matchingSamples = 0;
              for (int y = 2; y <= 8; ++y) {
                for (int x = 2; x <= 8; ++x) {
                  if (frame.pixelColor(frame.width() * x / 10, frame.height() * y / 10) == QColor(18, 134, 195))
                    ++matchingSamples;
                }
              }
              if (matchingSamples < 25) return false;
              sealedPage = frame;
              return true;
            }, 15000);
            report.insert(QStringLiteral("torWaylandCounters"), torCounters);
            const QString pagePng = verifyTorLiveOutDir + QStringLiteral("/03-tor-gecko-shm-frame.png");
            recCheck(QStringLiteral("tor.presented_sealed_shm_pixels"), sealedPixels && sealedPage.save(pagePng, "PNG") &&
                     QFile::setPermissions(pagePng, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
#else
            recCheck(QStringLiteral("tor.presented_sealed_shm_pixels"), false);
#endif

            // This Qt screenshot documents the chrome. The SHM image above proves the page.
            recCheck(QStringLiteral("screenshot.03_tor_tab_design"),
                     grabRealWindow(window, nullptr, verifyTorLiveOutDir + QStringLiteral("/03-tor-tab-visual-separation.png")));

            // Boundary 1: Omnibox/navigation from Tor tab MUST NOT open a normal tab or fall back to direct internet.
            const int countBeforeNav = window->tabCount();
            window->navigateFromUserInput(fixtureNext.toString());
            const bool nextLoaded = waitFor([&] { return loaded(fixtureNext, nextTitle); }, 10000);
            recCheck(QStringLiteral("boundary.tor_nav_never_falls_back_to_normal_tab"),
                     nextLoaded && window->tabCount() == countBeforeNav && window->isActiveTabTor());
            if (auto *view = window->currentEngineView()) view->back();
            const bool backWorked = waitFor([&] { return loaded(fixtureUrl, firstTitle); }, 10000);
            if (auto *view = window->currentEngineView()) view->forward();
            const bool forwardWorked = waitFor([&] { return loaded(fixtureNext, nextTitle); }, 10000);
            recCheck(QStringLiteral("tor.back_and_forward"), backWorked && forwardWorked);

            // Boundary 2: Tab drag/transfer across windows refused for Tor tab.
            const uint64_t torTabId = window->findTabIdByIndex(torIdx);
            auto *secondWin = new BrowserWindow(services);
            secondWin->ensureInitialTab();
            const bool canMove = window->canMoveTabToAnotherWindow(torTabId);
            const bool canDrag = window->canDragTabToAnotherWindow(torTabId);
            const bool transferred = window->transferTabTo(torTabId, secondWin, 0);
            recCheck(QStringLiteral("boundary.tor_tab_transfer_and_drag_blocked"),
                     !canMove && !canDrag && !transferred && window->findIndexByTabId(torTabId) == torIdx);
            secondWin->close();
            secondWin->deleteLater();
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

            // Boundary 3: Switching tabs (Tor -> Normal -> Tor) enforces TorIpcGuard & banner cleanly.
            window->switchTab(0);
            const bool normalTabState = !window->isActiveTabTor() && !window->torBanner()->isVisible() &&
                tor->guardQtService(window->isActiveTabTor(), TorQtService::LangPasswordVault) &&
                tor->guardQtService(window->isActiveTabTor(), TorQtService::SongRecognition);
            window->switchTab(torIdx);
            const bool torTabState = window->isActiveTabTor() && window->torBanner()->isVisible() &&
                !tor->guardQtService(window->isActiveTabTor(), TorQtService::LangPasswordVault) &&
                !tor->guardQtService(window->isActiveTabTor(), TorQtService::SongRecognition) &&
                !tor->guardQtService(window->isActiveTabTor(), TorQtService::DirectDownloadManager) &&
                !tor->guardQtService(window->isActiveTabTor(), TorQtService::TranslationService) &&
                !tor->guardQtService(window->isActiveTabTor(), TorQtService::SearchSuggestions) &&
                !tor->guardQtService(window->isActiveTabTor(), TorQtService::WebAppInstaller) &&
                !tor->guardInboundGeckoIpc(true, QJsonObject{{QStringLiteral("type"), QStringLiteral("download-request")}}).allowed &&
                !tor->guardOutboundGeckoCommand(true, QJsonObject{{QStringLiteral("type"), QStringLiteral("fill_login")}}).allowed;
            recCheck(QStringLiteral("boundary.tab_switch_and_ipc_guard_isolation"), normalTabState && torTabState);

            // Boundary 4: Session save/restore NEVER persists Tor tabs.
            window->saveSessionNow();
            const auto savedTabs = sessionStore.load(initialEngineScope);
            bool anyTorInSession = false;
            for (const auto &st : savedTabs) {
              const QString u = st.url.toString();
              if (u.contains(QLatin1String("tor-r7.invalid")) ||
                  u.contains(QLatin1String("tor-tab"))) {
                anyTorInSession = true;
              }
            }
            recCheck(QStringLiteral("boundary.session_store_excludes_tor_tabs"), !anyTorInSession,
                     QStringLiteral("savedTabs=%1").arg(savedTabs.size()));

            // Boundary 5: Closing Tor tab NEVER writes its URL to recently closed tabs history.
            window->closeTab(torIdx);
            const bool closed = waitFor([&] { return window->findIndexByTabId(torTabId) < 0; }, 5000);
            bool anyTorClosed = false;
            for (const auto &ct : profileService.closedTabs()) {
              const QString u = ct.url.toString();
              if (u.contains(QLatin1String("tor-r7.invalid"))) {
                anyTorClosed = true;
              }
            }
            recCheck(QStringLiteral("boundary.close_tor_tab_not_remembered"),
                     closed && !anyTorClosed && !window->isActiveTabTor() && !window->torBanner()->isVisible());

            const int oldIndex = window->openTorTab(fixtureUrl);
            const uint64_t oldTab = window->findTabIdByIndex(oldIndex);
            const QString oldProfile = tor->controller()->activeProfileDirectory();
            const auto identity = tor->requestNewIdentity();
            const bool cleanIdentity = waitFor([&] {
              auto *backend = window->torGeckoBackend();
              if (!backend || backend->session()->state() != GeckoSession::State::Ready ||
                  !window->currentEngineView() || window->currentEngineView()->documentId().isEmpty()) return false;
              const auto views = backend->session()->views();
              return views.size() == 1 && views.front()->url() == QUrl(QStringLiteral("about:blank"));
            }, 15000);
            recCheck(QStringLiteral("tor.new_identity_replaces_tabs_and_profile"),
                     identity.ok && identity.signalNewNymSent && identity.oldProcessVerifiedGone &&
                     identity.oldProfileWiped && cleanIdentity && oldTab && window->findIndexByTabId(oldTab) < 0 &&
                     !oldProfile.isEmpty() && !QFileInfo::exists(oldProfile));

            // Crash the fake daemon with a loaded tab and verify fail-closed teardown.
            const int torIdx2 = window->openTorTab(fixtureUrl);
            const bool activeBeforeCrash = waitFor([&] { return loaded(fixtureUrl, firstTitle); }, 15000);
            const QString activeProfile = tor->controller()->activeProfileDirectory();
            const qint64 torPid = tor->controller()->sessionManager()->torPid();
            if (torPid > 0) ::kill(static_cast<pid_t>(torPid), SIGKILL);
            const bool tripped = waitFor([&]() { return tor->isFailClosed(); }, 6000);
            const int tabsAtFail = window->tabCount();
            const int refusedNew = window->openTorTab(QUrl(QStringLiteral("https://must-fail-closed.invalid/")));
            window->navigateCurrentTab(QUrl(QStringLiteral("https://must-not-fallback.invalid/")), true);
            window->torButton()->click();
            waitFor([&]() { return popup && popup->isVisible(); }, 2000);
            recCheck(QStringLiteral("tor.fail_closed_blocks_direct_fallback"),
                     activeBeforeCrash && tripped && torIdx2 >= 0 && !tor->canOpenTorTab() && refusedNew == -1 &&
                         !window->torGeckoBackend() && !window->currentEngineView() &&
                         !activeProfile.isEmpty() && !QFileInfo::exists(activeProfile) &&
                         window->tabCount() == tabsAtFail &&
                         window->torBanner()->statusLabel()->text().contains(I18n::text(QStringLiteral("tor.banner_fail_closed"))) &&
                         popup && !popup->alertCard()->isHidden() &&
                         popup->alertLabel()->text() == I18n::text(QStringLiteral("tor.alert_fail_closed")));

            // Screenshot 4: Real Fail-Closed alert view (red TorTabBanner + red TorControlPopup alert card).
            recCheck(QStringLiteral("screenshot.04_fail_closed_alert"),
                     popup && popup->isVisible() && !popup->alertCard()->isHidden() &&
                         grabRealWindow(window, popup, verifyTorLiveOutDir + QStringLiteral("/04-tor-fail-closed-alert.png")));
            window->torButton()->hidePopup();

            // Clean shutdown of Tor mode -> 0 Tor processes and ephemeral subdirs wiped.
            tor->disableTor();
            recCheck(QStringLiteral("tor.disable_cleanup_complete"),
                     tor->state() == TorSessionState::Disabled && !tor->isEnabled() &&
                         !QDir(ephRoot + QStringLiteral("/tor-run")).exists() &&
                         !QDir(ephRoot + QStringLiteral("/tor-data")).exists() &&
                         !QDir(ephRoot + QStringLiteral("/identities")).exists());
          }

          report.insert(QStringLiteral("failures"), failures);
          report.insert(QStringLiteral("overallStatus"), failures.isEmpty() ? QStringLiteral("PASS") : QStringLiteral("FAIL"));
          const QString reportPath = verifyTorLiveOutDir + QStringLiteral("/r7-live-app-report.json");
          QFile rf(reportPath);
          if (rf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            rf.write(QJsonDocument(report).toJson(QJsonDocument::Indented));
            rf.close();
            QFile::setPermissions(reportPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
          }
          std::printf("R7 LIVE APP SUMMARY: status=%s failures=%lld\n",
                      failures.isEmpty() ? "PASS" : "FAIL", static_cast<long long>(failures.size()));
          std::fflush(stdout);
          app.exit(failures.isEmpty() ? 0 : 1);
        });
      }
    }
  }

  // A later launch's pages open as new tabs of the active (or last) normal
  // browser window, which comes to the front; without pages, that window just
  // comes to the front (opened, with the saved session, when only web app
  // windows are open). An app launch opens or raises the app's window.
  // During first-run setup only the setup window comes to the front.
  QObject::connect(&singleInstance, &dalinira::core::SingleInstance::requestReceived, &app,
                   [services, resolveLaunchApp, openBrowserWindow](const dalinira::core::SingleInstance::Request &request) {
    QWidget *setupWindow = nullptr;
    bool browserShown = false;
    for (QWidget *widget : QApplication::topLevelWidgets()) {
      if (!widget->isVisible() || widget->windowType() != Qt::Window) continue;
      if (qobject_cast<BrowserWindow *>(widget)) browserShown = true;
      else if (!setupWindow) setupWindow = widget;
    }
    const auto bringToFront = [](QWidget *window) {
      if (window->isMinimized()) window->showNormal();
      window->raise();
      window->activateWindow();
    };
    if (!browserShown) {
      if (setupWindow) bringToFront(setupWindow);
      return;
    }
    if (!request.appId.isEmpty()) {
      if (request.appId == dalinira::core::WebAppInstaller::hubAppId()) {
        for (QWidget *widget : QApplication::topLevelWidgets()) {
          auto *bw = qobject_cast<BrowserWindow *>(widget);
          if (bw && bw->isWebAppWindow() && bw->isVisible() && !bw->property("daliniraTabClosing").toBool()) {
            bringToFront(bw);
            if (request.urls.isEmpty()) return;
            break;
          }
        }
      }
      if (const auto webApp = resolveLaunchApp(request.appId)) {
        BrowserWindow::openWebAppWindow(services, *webApp);
        if (request.urls.isEmpty()) return;
      } else {
        qWarning().noquote() << "No installed web app" << request.appId;
      }
    }
    BrowserWindow *target = BrowserWindow::findBrowserWindow(services.profileService);
    if (!target) {
      target = openBrowserWindow(request.urls, true);
    } else {
      for (const QUrl &url : request.urls) target->addNewTab(url);
    }
    bringToFront(target);
  });

#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
  // Proactive real Wayland disconnect detection (wl_display_get_error + fd poll).
  // Never triggers on normal monitor unplug (screenRemoved with healthy display).
  // Runs BEFORE Qt's checkWaylandError() calls _exit(-1) without cleanup, saving
  // normal sessions (excluding Tor tabs), disabling Tor sessions/ephemeral dirs,
  // and cleanly shutting down Gecko host + private Wayland/GPU resources.
  std::unique_ptr<dalinira::engine::wayland::WaylandDisplayWatchdog> waylandWatchdog;
  std::shared_ptr<dalinira::engine::wayland::WaylandFailClosedShutdownCoordinator> waylandShutdown;
  if (useNativeWayland && waylandConnection) {
    waylandWatchdog = std::make_unique<dalinira::engine::wayland::WaylandDisplayWatchdog>(&app);
    const std::weak_ptr<dalinira::engine::wayland::GeckoWaylandHostConnection> weakConn = waylandConnection;
    dalinira::engine::wayland::WaylandFailClosedShutdownHooks hooks;
    hooks.markDisplayLost = [weakConn](const QString &reason) {
      g_applicationQuitting = true;
      qCritical().noquote() << "Outer Wayland display lost:" << reason << "- executing fail-closed shutdown";
      if (auto live = weakConn.lock()) live->markOuterDisplayLost(reason);
    };
    hooks.saveNormalSessions = [] {
      for (QWidget *widget : QApplication::topLevelWidgets()) {
        if (auto *bw = qobject_cast<BrowserWindow *>(widget)) {
          if (!bw->isMinimized() && !bw->isWebAppWindow()) {
            bw->saveSessionNow();  // SessionStore strictly excludes Tor tabs.
            QSettings settings;
            bw->saveWindowGeometry(settings);
            break;
          }
        }
      }
    };
    hooks.disableTorSessions = [] {
      for (QWidget *widget : QApplication::topLevelWidgets()) {
        if (auto *bw = qobject_cast<BrowserWindow *>(widget)) {
          if (auto *tor = bw->torService()) tor->disableTor();
        }
      }
    };
    hooks.shutdownGeckoAndTransport = [weakConn] {
      if (auto *gecko = qobject_cast<dalinira::engine::GeckoBackend *>(
              dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko))) {
        gecko->shutdownHost(3000);
      }
      if (auto live = weakConn.lock()) live->stop();
    };
    hooks.requestAppExit = [&app](int code) {
#if defined(Q_OS_UNIX)
      // Detached OS thread (independent of Qt's GUI event loop) so the 4000 ms
      // fail-safe exit genuinely fires even if the GUI event loop is wedged.
      std::thread([code] {
        std::this_thread::sleep_for(std::chrono::milliseconds(4000));
        ::_exit(code);
      }).detach();
#endif
      app.exit(code);
    };
    waylandShutdown = std::make_shared<dalinira::engine::wayland::WaylandFailClosedShutdownCoordinator>(
        std::move(hooks));
    QObject::connect(waylandWatchdog.get(), &dalinira::engine::wayland::WaylandDisplayWatchdog::displayLost, &app,
                     [waylandShutdown](const QString &reason) { waylandShutdown->trigger(reason); });
    waylandWatchdog->attachToQtWayland();
  }
  // Automatic X11 fallback (not when native Wayland was forced): the Gecko
  // host is gone before it was ready, or 15 s after it was ready a visible
  // browser window still received no page frame on the private compositor.
  if (useNativeWayland && waylandConnection && !nativeWaylandForced) {
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, [] { g_applicationQuitting = true; });
    auto *gecko = qobject_cast<dalinira::engine::GeckoBackend *>(
        dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko));
    if (auto *session = gecko ? gecko->session() : nullptr) {
      const std::weak_ptr<dalinira::engine::wayland::GeckoWaylandHostConnection> connection = waylandConnection;
      const auto checkFrames = [connection, displayEnvironment] {
        const auto live = connection.lock();
        if (!live) return;
        bool windowShown = false;
        for (QWidget *widget : QApplication::topLevelWidgets())
          if (qobject_cast<BrowserWindow *>(widget) && widget->isVisible() && !widget->isMinimized())
            windowShown = true;
        const QJsonObject c = live->compositor()->counters();
        const qint64 commits = c.value(QStringLiteral("shmCommits")).toInteger() +
                               c.value(QStringLiteral("dmabufCommits")).toInteger();
        if (windowShown && commits == 0)
          relaunchOnX11(displayEnvironment, QStringLiteral("no page frame 15 s after the Gecko host was ready"));
      };
      const auto armFrameCheck = [session, checkFrames] { QTimer::singleShot(15000, session, checkFrames); };
      if (session->state() == dalinira::engine::GeckoSession::State::Ready) {
        armFrameCheck();
      } else {
        QObject::connect(session, &dalinira::engine::GeckoSession::ready, session, armFrameCheck,
                         Qt::SingleShotConnection);
        auto everReady = std::make_shared<bool>(false);
        QObject::connect(session, &dalinira::engine::GeckoSession::ready, session, [everReady] { *everReady = true; });
        QObject::connect(session, &dalinira::engine::GeckoSession::disconnected, session,
                         [everReady, displayEnvironment](const QString &reason) {
          if (!*everReady)
            relaunchOnX11(displayEnvironment, QStringLiteral("Gecko host gone before it was ready: ") + reason);
        });
      }
    }
  }
#endif

  int exitCode = app.exec();

#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
  if (waylandShutdown && waylandShutdown->wasTriggered()) {
    // Outer Wayland display was lost: sessions were already saved (excluding
    // Tor tabs), Tor sessions/ephemeral dirs disabled, and Gecko host + private
    // Wayland/GPU resources shut down in the coordinator. Never re-enter
    // app.exec() or tear down Qt Wayland/EGL top-level proxies on a dead display.
    dalinira::engine::EngineBackend::shutdown();
    std::fflush(stdout);
    std::fflush(stderr);
#if defined(Q_OS_UNIX)
    ::_exit(exitCode != 0 ? exitCode : 1);
#else
    return exitCode != 0 ? exitCode : 1;
#endif
  }
#endif

  // Final cleanup follows guarded Gecko shutdown, never implicit discard.
  if (auto *gecko = qobject_cast<dalinira::engine::GeckoBackend *>(
          dalinira::engine::EngineBackend::backendForType(dalinira::engine::EngineType::Gecko))) {
    while (!gecko->shutdownHost(10000)) {
      // QCoreApplication::exit() bypasses Quit events. A denied/unresolved
      // Gecko shutdown must not fall through to window/backend destruction.
      qWarning() << "Gecko shutdown was not approved; keeping the browser session alive.";
      exitCode = app.exec();
    }
  }
  // Nothing is left to move; waits for at most one chunk.
  tabSwap.reset();
  // The Gecko host is gone: no page can still be recording from DaliNira's
  // virtual microphone, so it can be removed now.
  if (microphoneBridge) microphoneBridge->shutdown();

  // A Gecko page is a foreign native child window. Tear down every browser
  // window first, then the selected backend, before QApplication dismantles
  // the X11/GLib platform integration.
  // Collect the windows first: deleting one also deletes top-level widgets
  // it owns, which a raw list of top-level widgets would still hold.
  QList<QPointer<BrowserWindow>> browserWindows;
  for (QWidget *widget : QApplication::topLevelWidgets()) {
    if (auto *browserWindow = qobject_cast<BrowserWindow *>(widget)) browserWindows.append(browserWindow);
  }
  for (const QPointer<BrowserWindow> &browserWindow : std::as_const(browserWindows)) {
    delete browserWindow.data();  // null once an earlier deletion took it
  }
  dalinira::engine::EngineBackend::shutdown();
  return exitCode;
}
