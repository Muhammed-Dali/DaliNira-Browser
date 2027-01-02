// The experimental Gecko engine in DaliNira's real BrowserWindow, off screen:
// GeckoBackend starts gecko_fake_host (the host side of the Gecko IPC, see
// gecko_adapter_test.cpp) from a test runtime, headless. No display, no GPU,
// no real Gecko; every file goes to a temporary directory.
//
// Checks: tabs bind host tabs (the host's first tab included), DaliNira's New
// Tab page, tab switching selects the host tab, navigation waits for the
// asynchronous host tab, a page-opened tab, closing a tab and the guarded
// close of a page with unsaved changes (cancelled, then confirmed), crash and
// recovery, one window, the keyboard (browser shortcuts typed into a page
// reach the window's actions exactly once and only for the visible active tab,
// every other key reaches the page, rebinding takes effect, the address bar
// takes the keyboard), the Gecko session file, and the exit shutdown: no host
// process left, the run directory removed, the profile kept.

#include "audio/web_audio_effects_controller.h"
// (Sound without PipeWire: inline functions of the header only.)
#ifndef DALINIRA_PIPEWIRE_TEST_HOOKS
#define DALINIRA_PIPEWIRE_TEST_HOOKS
#endif
#include "audio/pipewire_audio_bridge.h"
#include "core/simple_mode.h"
#include "audio/audio_spectrum_widget.h"
#include "downloads/local_media_delivery.h"
#include "downloads/local_media_levels.h"
#include "downloads/local_media_routing.h"
#include "downloads/media_player_tab.h"
#include "media/mpris_settings.h"
#include "newtab/gecko_new_tab_controller.h"
#include "downloads/download_toolbar_ui.h"
#include "layout/toolbar_features.h"
#include "notes/notes_panel.h"
#include "notes/notes_settings.h"
#include "notes/notes_store.h"
#include "engine/gecko/gecko_presentation_backend.h"
#include "engine/gecko/gecko_presentation_surface.h"
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDialog>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QMimeData>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QDebug>
#include <QHostAddress>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QWidgetAction>
#include <QLineEdit>
#include <QProcess>
#include <QProgressBar>
#include <QAbstractButton>
#include <QComboBox>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QNetworkCookie>
#include <QNetworkDatagram>
#include <QRegularExpression>
#include <QScrollBar>
#include <QScreen>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QWheelEvent>
#include <QWindow>
#include <QToolBar>
#include <QStackedWidget>
#include <QUdpSocket>
#include <QUrlQuery>
#include <QUuid>
#include <QtEndian>
#include <QVBoxLayout>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <functional>
#include <iostream>
#include <optional>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <xcb/xcb.h>

#include "browser_window.h"
#include "core/site_protection_service.h"
#include "core/browser_policy.h"
#include "core/browser_profile_service.h"
#include "core/workspace_registry.h"
#include "core/keyboard_shortcut_service.h"
#include "core/omnibox_permission_chip.h"
#include "core/site_permission_prompt_bubble.h"
#include "core/site_controls_bubble.h"
#include "core/web_app_installer.h"
#include "desktop_tabs/find_bar_widget.h"
#include "desktop_tabs/tab_drag_controller.h"
#include "desktop_tabs/tab_group_popup.h"
#include "desktop_tabs/tab_manager.h"
#include "desktop_tabs/tab_performance_manager.h"
#include "desktop_tabs/tab_strip_widget.h"
#include "engine/engine_backend.h"
#include "engine/engine_storage_manager.h"
#include "engine/gecko/gecko_backend.h"
#include "engine/gecko/gecko_engine_view.h"
#include "engine/gecko/gecko_ipc_server.h"
#include "engine/gecko/gecko_session.h"
#include "passwords/credential_vault.h"
#include "passwords/credential_vault_manager.h"
#include "passwords/vault_unlock_dialog.h"
#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
#include "engine/gecko/wayland/gecko_wayland_host_connection.h"
#include "engine/gecko/wayland/gecko_wayland_page_window.h"
#endif
#include "core/adult_content_protection.h"
#include "engine/gecko/gecko_shortcut_router.h"
#include "i18n/i18n.h"
#include "i18n/language_manager.h"
#include "i18n/widget_i18n.h"
#include "layout/browser_layout_controller.h"
#include "layout/bookmark_bar_controller.h"
#include "layout/browser_side_panel.h"
#include "layout/theme_catalog.h"
#include "newtab/gecko_new_tab_controller.h"
#include "newtab/new_tab_background_store.h"
#include "newtab/new_tab_html.h"
#include "security_baseline.h"
#include "session/session_store.h"
#include "audio/microphone_level_probe.h"
#include "core/media_permission_prompt_bubble.h"
#include "media/camera_preview_source.h"
#include "webapp/web_app_quick_launcher_settings.h"
#include "tiling/tile_controller.h"
#include "tiling/tile_layout.h"
#include "tiling/tiling_settings.h"

#include <QKeyEvent>

// Camera C2: the media prompt's preview and level sources, recorded; no
// camera or microphone is opened by the test.
namespace {
QStringList c2DeviceCalls;
class C2FakeFrames final : public CameraFrameSource {
public:
  void start(const QString &name) override {
    c2DeviceCalls << QStringLiteral("frames:start:") + name;
    on_ = true;
  }
  void stop() override {
    c2DeviceCalls << QStringLiteral("frames:stop");
    on_ = false;
  }
  bool running() const override { return on_; }

private:
  bool on_ = false;
};
class C2FakeLevels final : public MicrophoneLevelSource {
public:
  void start(const QString &name) override { c2DeviceCalls << QStringLiteral("levels:start:") + name; }
  void stop() override { c2DeviceCalls << QStringLiteral("levels:stop"); }
};
}  // namespace

// Marks an event as the system's own (as Qt Test does): Qt reads the held keys
// (QGuiApplication::keyboardModifiers) from such events only.
class QSpontaneKeyEvent {
public:
  static void setSpontaneous(QEvent *event) { event->setSpontaneous(); }
};
#define CHECK(condition)                                                       \
  do {                                                                         \
    if (!(condition)) {                                                        \
      std::cout << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #condition \
                << std::endl;                                                  \
      std::_Exit(1);                                                           \
    }                                                                          \
  } while (false)

namespace dalinira::engine {
class GeckoSessionTestAccess {
public:
  static QJsonObject pending(GeckoSession *session, const QString &id) {
    return session->pending_.value(id).message;
  }
  static bool hasPendingLoginFill(GeckoSession *session) {
    return std::any_of(session->pending_.cbegin(), session->pending_.cend(),
                       [](const auto &request) {
                         return request.type == QLatin1String("fill_login");
                       });
  }
  static void receive(GeckoSession *session, quint64 generation,
                      const QJsonObject &message) {
    session->receive(generation, message);
  }
  static void state(GeckoSession *session, GeckoSession::State state) {
    session->state_ = state;
  }
  static void disconnect(GeckoSession *session) { session->ipc_->shutdown(); }
  static void embeddedDisplay(GeckoSession *session, bool on,
                              const QStringList &replies) {
    session->embeddedDisplayForTesting_ = on;
    session->presentRepliesForTesting_ = replies;
  }
  // Tab tiling without a tiling host: set_tiling is recorded and completed.
  static void tiling(GeckoSession *session, bool on) { session->tilingForTesting_ = on; }
  static QList<QJsonObject> tilingSent(GeckoSession *session) { return session->tilingSentForTesting_; }
  static void rejectNextTiling(GeckoSession *session) { session->rejectNextTilingForTesting_ = true; }
};
} // namespace dalinira::engine
// For the contained New Tab checks (developer_engine_picker_gui.cpp): the
// message of a sent, still-pending request.
QJsonObject
geckoPendingMessageForTesting(dalinira::engine::GeckoSession *session,
                              const QString &id) {
  return dalinira::engine::GeckoSessionTestAccess::pending(session, id);
}

namespace {

using namespace dalinira::engine;

bool waitUntil(const std::function<bool()> &condition, int timeoutMs = 10000) {
  QElapsedTimer timer;
  timer.start();
  while (!condition()) {
    if (timer.elapsed() > timeoutMs)
      return false;
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    QThread::msleep(5);
  }
  return true;
}

bool alive(qint64 pid) {
  QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));
  if (!stat.open(QIODevice::ReadOnly))
    return false;
  const QByteArray text = stat.readAll();
  return text.mid(text.lastIndexOf(')') + 2, 1) != "Z";
}

mode_t modeOf(const QString &path) {
  struct stat st{};
  return ::lstat(QFile::encodeName(path).constData(), &st) == 0
             ? st.st_mode & 07777
             : 0;
}

QString makeFakeRuntime(const QString &dir) {
  constexpr QFile::Permissions file = QFile::ReadOwner | QFile::WriteOwner |
                                      QFile::ReadGroup | QFile::ReadOther;
  constexpr QFile::Permissions exec =
      file | QFile::ExeOwner | QFile::ExeGroup | QFile::ExeOther;
  const auto write = [](const QString &path, const QByteArray &content,
                        QFile::Permissions permissions) {
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
        out.write(content) != content.size() || !out.flush() ||
        !out.setPermissions(permissions)) {
      qCritical().noquote() << "Failed to write fake Gecko fixture" << path
                            << out.errorString();
      CHECK(false);
    }
  };
  CHECK(QDir().mkpath(dir + QStringLiteral("/modules")));
  QFile source(QStringLiteral(DALINIRA_GECKO_FAKE_HOST));
  if (!source.open(QIODevice::ReadOnly)) {
    qCritical().noquote() << "Failed to open fake Gecko host" << source.fileName()
                          << source.errorString();
    CHECK(false);
  }
  const QByteArray hostBytes = source.readAll();
  if (hostBytes.isEmpty() || source.error() != QFileDevice::NoError) {
    qCritical().noquote() << "Failed to read fake Gecko host" << source.fileName()
                          << source.errorString();
    CHECK(false);
  }
  // The runtime directory is private. Write a new named file directly so
  // this fixture does not depend on publishing Qt's unnamed temporary file.
  write(dir + QStringLiteral("/firefox"), hostBytes, exec);
  write(dir + QStringLiteral("/libxul.so"), {}, file);
  write(dir + QStringLiteral("/plugin-container"), {}, exec);
  write(dir + QStringLiteral("/platform.ini"), "[Build]\nMilestone=160.0a1\n",
        file);
  write(dir + QStringLiteral("/modules/AppConstants.sys.mjs"),
        "  NIGHTLY_BUILD: true,\n", file);
  return dir;
}

GeckoEngineView *geckoView(BrowserWindow *window, int index) {
  return index >= 0 && index < window->tabCount()
             ? qobject_cast<GeckoEngineView *>(
                   window->tabInfo(index).engineView.data())
             : nullptr;
}

QByteArray pngBytes(int size, Qt::GlobalColor color) {
  QImage image(size, size, QImage::Format_ARGB32);
  image.fill(color);
  QByteArray png;
  QBuffer buffer(&png);
  CHECK(buffer.open(QIODevice::WriteOnly) && image.save(&buffer, "PNG"));
  return png;
}

// Native GUI assertions only; no global desktop input is synthesized.
void recordNativePresentation(BrowserWindow *window, GeckoEngineView *view,
                              GeckoBackend *backend, const QString &stage) {
  CHECK(QGuiApplication::platformName() == QLatin1String("xcb"));
  const bool presentedWithFocus = waitUntil(
      [&] {
        const auto state = backend->surface()->inspect();
        return backend->surface()->isPresenting(view) &&
               view->isHostSelectionConfirmed() &&
               state.value("viewable").toBool() &&
               state.value("inputFocusOnEmbedded").toBool();
      },
      5000);
  if (!presentedWithFocus) {
    std::cout << "Native presentation failure "
              << QJsonDocument(
                     QJsonObject{
                         {"stage", stage},
                         {"tabId", view->hostTabId()},
                         {"presenting", backend->surface()->isPresenting(view)},
                         {"selectionConfirmed",
                          view->isHostSelectionConfirmed()},
                         {"windowActive", window->isActiveWindow()},
                         {"viewHasFocus", view->hasFocus()},
                         {"surface", backend->surface()->inspect()}})
                     .toJson(QJsonDocument::Compact)
                     .constData()
              << std::endl;
  }
  CHECK(presentedWithFocus);
  const auto state = backend->surface()->inspect();
  CHECK(state.value("insideQtTopLevel").toBool() &&
        !state.value("managedByWindowManager").toBool());
  CHECK(window->isActiveWindow() && view->hasFocus());
  CHECK(backend->session()->hostProcesses().size() <= 24);
  const QString evidence = qEnvironmentVariable("DALINIRA_GECKO_GUI_ROOT");
  CHECK(!evidence.isEmpty());
  QFile log(evidence + QStringLiteral("/native-presentation.jsonl"));
  CHECK(log.open(QIODevice::WriteOnly | QIODevice::Append));
  log.write(
      QJsonDocument(QJsonObject{{"stage", stage},
                                {"tabId", view->hostTabId()},
                                {"parentPid", backend->session()->hostPid()},
                                {"processCount",
                                 backend->session()->hostProcesses().size()},
                                {"surface", state}})
          .toJson(QJsonDocument::Compact) +
      '\n');
}

int indexOfHostTab(BrowserWindow *window, const QString &hostTabId) {
  for (int i = 0; i < window->tabCount(); ++i) {
    if (auto *view = geckoView(window, i);
        view && view->hostTabId() == hostTabId)
      return i;
  }
  return -1;
}

} // namespace

// M3-B6 against the real Gecko host, headless (DALINIRA_GECKO_HOST_TESTS=1):
// zoom, find, favicons, downloads and permissions in DaliNira's BrowserWindow,
// with local pages from a server in this process only.
// The host's own exit after a guarded shutdown, observed from before the
// shutdown starts: clean only with a normal exit and code 0 (a host that
// crashes while exiting still leaves no process, M3-B8 v12).
struct HostExitWatch {
  explicit HostExitWatch(GeckoSession *session)
      : connection(QObject::connect(
            session, &GeckoSession::hostExited, session,
            [this](int exitCode, QProcess::ExitStatus exitStatus) {
              ++exits;
              code = exitCode;
              status = exitStatus;
            })) {}
  ~HostExitWatch() { QObject::disconnect(connection); }
  HostExitWatch(const HostExitWatch &) = delete;
  HostExitWatch &operator=(const HostExitWatch &) = delete;
  bool clean() {
    waitUntil([&] { return exits > 0; }, 5000);
    const bool ok = exits == 1 && status == QProcess::NormalExit && code == 0;
    if (!ok)
      std::cout << "host exit after the guarded shutdown: exits " << exits
                << ", code " << code << ", "
                << (status == QProcess::NormalExit ? "normal" : "crashed")
                << std::endl;
    return ok;
  }
  QMetaObject::Connection connection;
  int exits = 0;
  int code = -1;
  QProcess::ExitStatus status = QProcess::CrashExit;
};

int runRealCore(QApplication &app, GeckoBackend *gecko, GeckoSession *session,
                BrowserProfileService &profileService, const QString &geckoData,
                const QString &downloadDir) {
  CHECK(session->supportsCoreFeatures());
  const QByteArray icon = pngBytes(16, Qt::blue);
  const QByteArray payload("dalinira gecko download\n");
  QHash<QString, int> hits;
  QString workerPolicyPhase = QStringLiteral("blocked-start");
  QList<EngineDownloadContext> downloadContexts;
  QTcpServer pages, framePages;
  CHECK(pages.listen(QHostAddress::LocalHost, 0));
  CHECK(framePages.listen(QHostAddress(QStringLiteral("127.0.0.2")),
                          pages.serverPort()));
  const QString origin =
      QStringLiteral("http://127.0.0.1:%1").arg(pages.serverPort());
  const QString otherOrigin =
      QStringLiteral("http://localhost:%1").arg(pages.serverPort());
  const QString cosmeticFrameOrigin =
      QStringLiteral("http://127.0.0.2:%1").arg(pages.serverPort());
  const auto serve = [&](QTcpServer *accepting) {
    while (QTcpSocket *socket = accepting->nextPendingConnection()) {
      auto buffer = std::make_shared<QByteArray>();
      QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket, buffer] {
        if (socket->property("websocketUpgraded").toBool()) {
          socket->readAll();
          socket->write(QByteArray::fromHex("8800"));
          socket->disconnectFromHost();
          return;
        }
        *buffer += socket->readAll();
        if (!buffer->contains("\r\n\r\n"))
          return;
        const QList<QByteArray> line =
            buffer->left(buffer->indexOf("\r\n")).split(' ');
        const QString path =
            QString::fromLatin1(line.value(1)).section(QLatin1Char('?'), 0, 0);
        ++hits[path];
        if (buffer->toLower().contains("\r\ncookie:")) {
          // Gecko treats HTTP loopback as trustworthy for Secure cookies.
          // Check the path on every transfer; Secure-cookie exclusion in
          // the Qt handoff is asserted on the native context below.
          if (buffer->contains("wrongpath="))
            ++hits[QStringLiteral("out-of-scope cookie")];
          if (buffer->toLower().contains("\r\nhost: localhost:") &&
              buffer->contains("dngsession=gecko-cookie"))
            ++hits[QStringLiteral("cross-host cookie leak")];
        }
        QByteArray type = "text/html; charset=utf-8", extra, body;
        int status = 200;
        const bool session =
            buffer->contains("\r\nCookie: dngsession=gecko-cookie") ||
            buffer->contains("; dngsession=gecko-cookie");
        if (path == QLatin1String("/icon.png")) {
          type = "image/png";
          body = icon;
        } else if (path == QLatin1String("/report.bin") && session) {
          // Only with the page's cookie: the download manager must carry it.
          type = "application/octet-stream";
          extra =
              "Content-Disposition: attachment; filename=\"report.txt\"\r\n";
          body = payload;
        } else if (path == QLatin1String("/report.bin")) {
          status = 403;
          body = "cookie required";
          ++hits[QStringLiteral("/report.bin without cookie")];
        } else if (path == QLatin1String("/redirect.bin")) {
          status = 302;
          extra = "Location: " + otherOrigin.toLatin1() +
                  "/redirect-target.bin\r\n";
        } else if (path == QLatin1String("/redirect-target.bin")) {
          type = "application/octet-stream";
          extra = "Content-Disposition: attachment; "
                  "filename=\"redirected.txt\"\r\n";
          body = payload;
        } else if (path == QLatin1String("/block-test")) {
          body = "<!doctype html><title>filter</title><script "
                 "src=/allowed.js></script><script src=/blocked.js></script>"
                 "<iframe src=/filter-frame></iframe><iframe src='" +
                 otherOrigin.toLatin1() + "/filter-frame'></iframe>";
        } else if (path == QLatin1String("/filter-frame")) {
          body = "<!doctype html><script src=/blocked.js></script><script "
                 "src=/allowed.js></script>";
        } else if (path == QLatin1String("/allowed.js") ||
                   path == QLatin1String("/blocked.js")) {
          type = "application/javascript";
          body = "document.title += ':" + path.toUtf8() + "'";
        } else if (path == QLatin1String("/cosmetic")) {
          extra = "Content-Security-Policy: default-src 'self'; style-src "
                  "'none'; script-src 'nonce-test'; frame-src "
                  "http://127.0.0.1:* http://127.0.0.2:*\r\n";
          body = "<!doctype html><title>cosmetic</title><div id=ad "
                 "class=ad>ad</div><div id=ops data-track=x "
                 "class=remove-me>ops</div><div id=listad "
                 "data-ad-cls>list</div><video id=contentVideo controls "
                 "preload=none></video>"
                 "<iframe src=/cosmetic-frame></iframe><iframe src='" +
                 cosmeticFrameOrigin.toLatin1() + "/cosmetic-frame'></iframe>" +
                 QByteArray(R"HTML(
<script nonce=test>
const mediaBaseline=getComputedStyle(contentVideo).display;
let unsafeConstructorCalls=0;
window.CSSStyleSheet=function(){unsafeConstructorCalls++;throw Error('page constructor')};
window.MutationObserver=function(){unsafeConstructorCalls++;throw Error('page constructor')};
Document.prototype.querySelectorAll=function(){unsafeConstructorCalls++;throw Error('page getter')};
let frames={},cycles=0;setInterval(()=>{cycles++;ops.setAttribute("data-track","x");ops.classList.add("remove-me")},500);addEventListener('message',e=>{if(e.data&&e.data.kind==='cosmetic')frames[e.data.host]=e.data.value});
const dyn=document.createElement('div');dyn.id='dyn';dyn.className='ad';document.body.append(dyn);
setInterval(()=>{document.title='cosmetic:'+getComputedStyle(ad).display+':'+getComputedStyle(dyn).display+':'+
(ops.hasAttribute('data-track')?ops.getAttribute('data-track'):'absent')+':'+ops.classList.contains('remove-me')+':'+JSON.stringify(frames)+':'+
'cycles:'+cycles+':list:'+getComputedStyle(listad).display+':media:'+(getComputedStyle(contentVideo).display===mediaBaseline)+':'+contentVideo.paused+':'+contentVideo.currentTime+':calls:'+unsafeConstructorCalls+':'+(typeof Services)+':'+(typeof DngCosmetics)+':'+(typeof JSWindowActorChild);},100);
</script>)HTML");
        } else if (path == QLatin1String("/cosmetic-frame")) {
          body =
              R"HTML(<!doctype html><div id=f class=frame-ad>frame</div><div id=a class=ad>ad</div>
<script>setInterval(()=>parent.postMessage({kind:'cosmetic',host:location.hostname,
value:getComputedStyle(f).display+':'+getComputedStyle(a).display},'*'),100)</script>)HTML";
        } else if (path == QLatin1String("/socket-page")) {
          body = "<!doctype html><title>socket:pending</title><script>const "
                 "s=new WebSocket('ws://127.0.0.1:" +
                 QByteArray::number(pages.serverPort()) +
                 "/socket');let "
                 "opened=false;s.onopen=()=>{opened=true;document.title='"
                 "socket:open';s.close()};s.onerror=()=>{if(!opened)document."
                 "title='socket:blocked'}</script>";
        } else if (path == QLatin1String("/socket")) {
          const auto match =
              QRegularExpression(
                  QStringLiteral("Sec-WebSocket-Key: ([^\\r\\n]+)"),
                  QRegularExpression::CaseInsensitiveOption)
                  .match(QString::fromLatin1(*buffer));
          const QByteArray accept =
              QCryptographicHash::hash(
                  match.captured(1).toLatin1() +
                      "258EAFA5-E914-47DA-95CA-C5AB0DC85B11",
                  QCryptographicHash::Sha1)
                  .toBase64();
          socket->setProperty("websocketUpgraded", true);
          socket->write(
              "HTTP/1.1 101 Switching Protocols\r\nUpgrade: "
              "websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
              accept + "\r\n\r\n");
          return;
        } else if (path == QLatin1String("/worker-page")) {
          body =
              "<!doctype html><title>worker:pending</title><script>const w=new "
              "Worker('/"
              "worker.js');w.onmessage=e=>{document.title='worker:'+e.data;w."
              "terminate()}</script>";
        } else if (path == QLatin1String("/worker.js")) {
          type = "application/javascript";
          body = "fetch('/"
                 "worker-blocked').then(()=>postMessage('allowed'),()=>"
                 "postMessage('blocked'))";
        } else if (path == QLatin1String("/worker-blocked")) {
          type = "text/plain";
          body = "worker payload";
        } else if (path == QLatin1String("/worker-policy-phase")) {
          type = "text/plain";
          extra = "Cache-Control: no-store\r\n";
          body = workerPolicyPhase.toUtf8();
        } else if (path.startsWith(QLatin1String("/worker-policy-payload/"))) {
          type = "text/plain";
          extra = "Cache-Control: no-store\r\n";
          body = "policy-payload";
        } else if (path.startsWith(QLatin1String("/worker-policy-control/"))) {
          type = "text/plain";
          extra = "Cache-Control: no-store\r\n";
          body = "control-payload";
        } else if (path == QLatin1String("/worker-policy-shared.js") ||
                   path == QLatin1String("/worker-policy-scope/worker.js")) {
          type = "application/javascript";
          extra = "Cache-Control: no-store\r\n";
          body = R"WORKER(
const workerInstance = crypto.randomUUID();
async function probe(phase, kind) {
  const query = '?phase=' + encodeURIComponent(phase);
  const decision = fetch('/worker-policy-payload/' + kind + query, {cache:'no-store'})
    .then(r => r.ok ? r.text() : 'http-error').then(v => v === 'policy-payload' ? 'allowed' : 'invalid', () => 'blocked');
  const control = fetch('/worker-policy-control/' + kind + query, {cache:'no-store'})
    .then(r => r.ok ? r.text() : 'http-error').then(v => v === 'control-payload' ? 'control' : 'invalid', () => 'control-failed');
  return {phase, instance:workerInstance, result:(await decision) + ':' + (await control)};
}
)WORKER";
          if (path == QLatin1String("/worker-policy-shared.js")) {
            body += R"WORKER(
onconnect = e => {
  const port = e.ports[0];
  port.onmessage = async e => {
    if (e.data === 'cleanup') { port.postMessage({phase:'cleanup',instance:workerInstance,result:'done'}); close(); return; }
    port.postMessage(await probe(e.data, 'shared'));
  };
  port.start();
};
)WORKER";
          } else {
            body += R"WORKER(
addEventListener('install', e => e.waitUntil(skipWaiting()));
addEventListener('activate', e => e.waitUntil(clients.claim()));
addEventListener('message', e => e.waitUntil((async () => {
  if (e.data === 'cleanup') {
    const removed = await registration.unregister();
    e.ports[0].postMessage({phase:'cleanup',instance:workerInstance,result:removed ? 'done' : 'unregister-failed'});
  } else e.ports[0].postMessage(await probe(e.data, 'service'));
})()));
)WORKER";
          }
        } else if (path == QLatin1String("/worker-policy-shared-page") ||
                   path == QLatin1String("/worker-policy-scope/page")) {
          body =
              R"PAGE(<!doctype html><title>worker-policy:starting</title><script>
(async () => {
  const kind = location.pathname.includes('/worker-policy-scope/') ? 'service' : 'shared';
  let send, last = '', timer;
  const report = data => { document.title = 'worker-policy:' + kind + ':' + data.phase + ':' + data.result + ':instance:' + data.instance; };
  try {
    if (kind === 'shared') {
      const worker = new SharedWorker('/worker-policy-shared.js', 'dng-policy');
      worker.onerror = () => { document.title = 'worker-policy:shared:worker-error'; };
      worker.port.onmessage = e => { report(e.data); if(e.data.phase === 'cleanup') worker.port.close(); };
      worker.port.start();
      send = phase => worker.port.postMessage(phase);
    } else {
      const reg = await navigator.serviceWorker.register('/worker-policy-scope/worker.js', {scope:'/worker-policy-scope/'});
      const worker = reg.active || reg.installing || reg.waiting;
      if (!worker) throw Error('no native service worker');
      if (worker.state !== 'activated') await new Promise((resolve, reject) => {
        const deadline = setTimeout(() => reject(Error('activation timeout')), 10000);
        worker.addEventListener('statechange', () => {
          if(worker.state === 'activated') { clearTimeout(deadline); resolve(); }
          else if(worker.state === 'redundant') { clearTimeout(deadline); reject(Error('redundant')); }
        });
      });
      send = phase => {
        const channel = new MessageChannel();
        channel.port1.onmessage = e => { report(e.data); channel.port1.close(); };
        worker.postMessage(phase, [channel.port2]);
      };
    }
    async function poll() {
      try {
        const response = await fetch('/worker-policy-phase', {cache:'no-store'});
        if (!response.ok) throw Error('phase endpoint');
        const phase = await response.text();
        if (phase !== last) { last = phase; send(phase); }
        if (phase !== 'cleanup') timer = setTimeout(poll, 200);
      } catch (e) { document.title = 'worker-policy:' + kind + ':phase-error'; }
    }
    poll();
    addEventListener('pagehide', () => clearTimeout(timer), {once:true});
  } catch (e) { document.title = 'worker-policy:' + kind + ':startup-error:' + e.name; }
})();
</script>)PAGE";
        } else if (path == QLatin1String("/find")) {
          extra =
              "Set-Cookie: dngsession=gecko-cookie; Path=/; HttpOnly\r\n"
              "Set-Cookie: wrongpath=not-for-report; Path=/report; HttpOnly\r\n"
              "Set-Cookie: secureonly=not-over-http; Path=/; Secure; "
              "HttpOnly\r\n";
          body = "<!doctype html><title>find</title><p>needle haystack needle "
                 "Needle</p>";
        } else if (path == QLatin1String("/zoom")) {
          body = "<!doctype "
                 "html><title>dpr:</"
                 "title><script>setInterval(()=>{document.title='dpr:'+"
                 "devicePixelRatio},50)</script>";
        } else if (path == QLatin1String("/icon")) {
          body = "<!doctype html><title>icon</title><link rel=icon "
                 "href=/icon.png><p>icon</p>";
        } else if (path == QLatin1String("/geo")) {
          body = "<!doctype "
                 "html><title>geo:</"
                 "title><script>navigator.geolocation.getCurrentPosition("
                 "()=>document.title='geo:ok',e=>document.title='geo:'+e.code,{"
                 "timeout:3000})</script>";
        } else if (path == QLatin1String("/frame")) {
          body = "<!doctype "
                 "html><title>frame:</"
                 "title><script>addEventListener('message',e=>document.title='"
                 "frame:'+e.data)"
                 "</script><iframe src='" +
                 otherOrigin.toLatin1() + "/geo-frame'></iframe>";
        } else if (path == QLatin1String("/geo-frame")) {
          body = "<!doctype "
                 "html><script>navigator.geolocation.getCurrentPosition(()=>"
                 "parent.postMessage('ok','*'),"
                 "e=>parent.postMessage('code'+e.code,'*'),{timeout:3000})</"
                 "script>";
        } else if (path == QLatin1String("/notify")) {
          body = "<!doctype html><title>notify:</title><input "
                 "id=f><script>f.focus();addEventListener('keydown',()=>"
                 "Notification.requestPermission().then(p=>document.title='"
                 "notify:'+p+':'+Notification.permission))</script>";
        } else if (path == QLatin1String("/camera")) {
          body = "<!doctype "
                 "html><title>cam:</"
                 "title><script>navigator.mediaDevices.getUserMedia({video:"
                 "true}).then("
                 "()=>document.title='cam:ok',e=>document.title='cam:'+e.name)<"
                 "/script>";
        } else if (path == QLatin1String("/blob")) {
          body = "<!doctype html><title>blob</title><a id=d "
                 "download=blob.txt>blob</a><script>"
                 "d.href=URL.createObjectURL(new Blob(['made in the "
                 "page']));d.focus()</script>";
        } else {
          status = 404;
          body = "not found";
        }
        const QByteArray head =
            "HTTP/1.1 " +
            QByteArray(status == 200   ? "200 OK"
                       : status == 302 ? "302 Found"
                       : status == 403 ? "403 Forbidden"
                                       : "404 Not Found") +
            "\r\nContent-Type: " + type + "\r\n" + extra +
            "Content-Length: " + QByteArray::number(body.size()) +
            "\r\nConnection: close\r\n\r\n";
        socket->write(line.value(0) == "HEAD" ? head : head + body);
        socket->disconnectFromHost();
      });
      QObject::connect(socket, &QTcpSocket::disconnected, socket,
                       &QObject::deleteLater);
    }
  };
  QObject::connect(&pages, &QTcpServer::newConnection, &app,
                   [&] { serve(&pages); });
  QObject::connect(&framePages, &QTcpServer::newConnection, &app,
                   [&] { serve(&framePages); });

  BrowserServices services;
  services.profileService = &profileService;
  auto *window = new BrowserWindow(services);
  window->resize(1000, 700);
  window->show();
  // As main.cpp: Gecko's downloads go to DaliNira's download manager.
  int handedOver = 0;
  QObject::connect(gecko, &GeckoBackend::downloadContextRequested, &app,
                   [&](const EngineDownloadContext &context) {
                     ++handedOver;
                     downloadContexts.append(context);
                   });
  QObject::connect(gecko, &GeckoBackend::downloadContextRequested,
                   &profileService,
                   &BrowserProfileService::handleDownloadContext);
  QStringList blocked;
  QObject::connect(
      session, &GeckoSession::downloadBlocked, &app,
      [&](const QString &, const QString &reason) { blocked << reason; });
  const auto open = [&](const QString &url) {
    const int index = window->addNewTab(QUrl(url));
    GeckoEngineView *view = geckoView(window, index);
    // The host's confirmed document (url() reports a requested URL earlier).
    CHECK(view && waitUntil(
                      [&] {
                        return !view->hostTabId().isEmpty() &&
                               session->view(view->hostTabId()) &&
                               session->view(view->hostTabId())->url() ==
                                   QUrl(url) &&
                               !view->isLoading() &&
                               session->activeTabId() == view->hostTabId();
                      },
                      30000));
    return view;
  };
  const auto key = [&](GeckoEngineView *view, const QString &name,
                       const QString &code) {
    GeckoRequest *request = session->submit(QStringLiteral("test_key"),
                                            {{"tabId", view->hostTabId()},
                                             {"key", name},
                                             {"code", code},
                                             {"modifiers", QJsonArray{}}});
    CHECK(waitUntil([&] { return request->isFinished(); }) &&
          request->status() == QLatin1String("completed"));
  };

  CHECK(session->supportsNetworkFilter());
  GeckoEngineView *filtered = open(origin + QStringLiteral("/block-test"));
  CHECK(waitUntil([&] {
    return filtered->title().contains(QStringLiteral("/allowed.js")) &&
           filtered->title().contains(QStringLiteral("/blocked.js"));
  }));
  // A session-owned tab without a widget lets this fixture hold a real
  // parent channel. No mocked provenance or arbitrary JS-eval test hook.
  GeckoRequest *created = session->createView({}, false);
  CHECK(waitUntil([&] { return created->isFinished(); }) &&
        created->status() == QLatin1String("completed"));
  GeckoSessionView *unpresented =
      session->view(created->result().value("tabId").toString());
  CHECK(unpresented);
  QList<QJsonObject> held;
  const auto watcher = QObject::connect(
      unpresented, &GeckoSessionView::networkRequested, &app,
      [&](const QJsonObject &message) {
        const QString url = message.value("url").toString();
        if (url == origin + QStringLiteral("/allowed.js") ||
            url == origin + QStringLiteral("/never-approved") ||
            url == origin + QStringLiteral("/redirect-original") ||
            url == origin + QStringLiteral("/race-old") ||
            url == origin + QStringLiteral("/cancel-load") ||
            url == origin + QStringLiteral("/retire-load"))
          held.append(message);
        else
          unpresented->answerNetwork(message.value("networkId").toString(),
                                     QStringLiteral("allow"));
      });
  const int initialHits = hits.value(QStringLiteral("/allowed.js"));
  unpresented->load(QUrl(origin + QStringLiteral("/allowed.js")));
  CHECK(waitUntil([&] { return !held.isEmpty(); }));
  const QString token = held.last().value("networkId").toString();
  CHECK(hits.value(QStringLiteral("/allowed.js")) == initialHits);
  GeckoRequest *foreign = session->view(filtered->hostTabId())
                              ->answerNetwork(token, QStringLiteral("allow"));
  CHECK(waitUntil([&] { return foreign->isFinished(); }) &&
        foreign->status() == QLatin1String("rejected"));
  GeckoRequest *unsafe = unpresented->answerNetwork(
      token, QStringLiteral("redirect"), QStringLiteral("file:///etc/passwd"));
  CHECK(waitUntil([&] { return unsafe->isFinished(); }) &&
        unsafe->status() == QLatin1String("rejected"));
  CHECK(hits.value(QStringLiteral("/allowed.js")) == initialHits);
  GeckoRequest *allow =
      unpresented->answerNetwork(token, QStringLiteral("allow"));
  CHECK(waitUntil([&] {
          return allow->isFinished() &&
                 hits.value(QStringLiteral("/allowed.js")) == initialHits + 1;
        }) &&
        allow->status() == QLatin1String("completed"));
  GeckoRequest *replay =
      unpresented->answerNetwork(token, QStringLiteral("allow"));
  CHECK(waitUntil([&] { return replay->isFinished(); }) &&
        replay->status() == QLatin1String("rejected"));
  CHECK(waitUntil([&] { return !unpresented->isLoading(); }));
  held.clear();
  unpresented->load(QUrl(origin + QStringLiteral("/redirect-original")));
  CHECK(waitUntil([&] { return !held.isEmpty(); }));
  GeckoRequest *redirect = unpresented->answerNetwork(
      held.last().value("networkId").toString(), QStringLiteral("redirect"),
      origin + QStringLiteral("/find?redirected"));
  CHECK(waitUntil([&] {
          return redirect->isFinished() &&
                 unpresented->url() ==
                     QUrl(origin + QStringLiteral("/find?redirected")) &&
                 !unpresented->isLoading();
        }) &&
        redirect->status() == QLatin1String("completed"));
  CHECK(hits.value(QStringLiteral("/redirect-original")) == 0);
  held.clear();
  unpresented->load(QUrl(origin + QStringLiteral("/race-old")));
  CHECK(waitUntil([&] { return !held.isEmpty(); }));
  const QString raced = held.last().value("networkId").toString();
  unpresented->load(QUrl(origin + QStringLiteral("/find?race-winner")));
  CHECK(waitUntil([&] {
    return unpresented->url() ==
               QUrl(origin + QStringLiteral("/find?race-winner")) &&
           !unpresented->isLoading();
  }));
  GeckoRequest *stale =
      unpresented->answerNetwork(raced, QStringLiteral("allow"));
  CHECK(waitUntil([&] { return stale->isFinished(); }) &&
        stale->status() == QLatin1String("rejected"));
  CHECK(hits.value(QStringLiteral("/race-old")) == 0);
  held.clear();
  unpresented->load(QUrl(origin + QStringLiteral("/cancel-load")));
  CHECK(waitUntil([&] { return !held.isEmpty(); }));
  const QString cancelled = held.last().value("networkId").toString();
  GeckoRequest *stop = unpresented->stop();
  CHECK(waitUntil([&] { return stop->isFinished(); }));
  GeckoRequest *afterStop =
      unpresented->answerNetwork(cancelled, QStringLiteral("allow"));
  CHECK(waitUntil([&] { return afterStop->isFinished(); }) &&
        afterStop->status() == QLatin1String("rejected"));
  CHECK(hits.value(QStringLiteral("/cancel-load")) == 0);
  held.clear();
  unpresented->load(QUrl(origin + QStringLiteral("/never-approved")));
  CHECK(waitUntil([&] { return !held.isEmpty(); }));
  const QString expired = held.last().value("networkId").toString();
  // Missing decisions cancel after five seconds; a late allow cannot revive
  // that request, nor transfer authorization to a replacement document.
  QElapsedTimer expiry;
  expiry.start();
  CHECK(waitUntil(
      [&] { return expiry.elapsed() >= 5500 && !unpresented->isLoading(); },
      10000));
  GeckoRequest *late =
      unpresented->answerNetwork(expired, QStringLiteral("allow"));
  CHECK(waitUntil([&] { return late->isFinished(); }) &&
        late->status() == QLatin1String("rejected"));
  CHECK(hits.value(QStringLiteral("/never-approved")) == 0);
  held.clear();
  unpresented->load(QUrl(origin + QStringLiteral("/retire-load")));
  CHECK(waitUntil([&] { return !held.isEmpty(); }));
  const QString retired = held.last().value("networkId").toString();
  const QString unpresentedId = unpresented->tabId();
  QObject::disconnect(watcher);
  GeckoRequest *closed = unpresented->close();
  CHECK(waitUntil([&] { return closed->isFinished(); }) &&
        closed->status() == QLatin1String("completed"));
  GeckoRequest *afterClose = session->submit(QStringLiteral("network_response"),
                                             {{"tabId", unpresentedId},
                                              {"networkId", retired},
                                              {"action", "allow"},
                                              {"redirectUrl", ""}});
  CHECK(waitUntil([&] { return afterClose->isFinished(); }) &&
        afterClose->status() == QLatin1String("rejected"));
  CHECK(hits.value(QStringLiteral("/retire-load")) == 0);
  CHECK(session->view(filtered->hostTabId()) && !filtered->isCrashed());
  std::cout << "PASS real network ownership, privileged redirect rejection, "
               "single use, deadline and orphan closure"
            << std::endl;

  // Zoom: the page's own devicePixelRatio follows Gecko's full zoom, across
  // a navigation; the window's shortcuts reset it.
  GeckoEngineView *zoom = open(origin + QStringLiteral("/zoom"));
  CHECK(waitUntil([&] { return zoom->title() == QLatin1String("dpr:1"); }));
  zoom->setZoomFactor(2.0);
  CHECK(waitUntil([&] { return zoom->title() == QLatin1String("dpr:2"); }) &&
        zoom->zoomFactor() == 2.0);
  zoom->load(QUrl(origin + QStringLiteral("/zoom?after-navigation")));
  CHECK(waitUntil([&] {
    return zoom->url().query() == QLatin1String("after-navigation") &&
           zoom->title() == QLatin1String("dpr:2");
  }));
  CHECK(window->triggerBrowserAction(QStringLiteral("zoom.reset")));
  CHECK(waitUntil([&] {
    return zoom->title() == QLatin1String("dpr:1") && zoom->zoomFactor() == 1.0;
  }));
  std::cout << "PASS real Gecko full zoom (devicePixelRatio 1 -> 2 -> 1), kept "
               "across navigation"
            << std::endl;

  // Find: Gecko's own matches and the current match's position.
  GeckoEngineView *find = open(origin + QStringLiteral("/find"));
  int active = -1, total = -1;
  QObject::connect(find, &EngineView::findResultFound, &app, [&](int a, int t) {
    active = a;
    total = t;
  });
  const auto found = [&](const QString &text, bool forward, bool caseSensitive,
                         int expectActive, int expectTotal) {
    active = total = -1;
    find->findText(text, forward, caseSensitive);
    if (!waitUntil(
            [&] { return active == expectActive && total == expectTotal; }))
      std::cout << "find " << text.toStdString() << ": " << active << "/"
                << total << std::endl;
    CHECK(active == expectActive && total == expectTotal);
  };
  found(QStringLiteral("needle"), true, false, 1, 3);
  found(QStringLiteral("needle"), true, false, 2, 3);
  found(QStringLiteral("needle"), true, false, 3, 3);
  found(QStringLiteral("needle"), true, false, 1, 3);
  found(QStringLiteral("needle"), false, false, 3, 3);
  found(QStringLiteral("Needle"), true, true, 1, 1);
  found(QStringLiteral("absent"), true, false, 0, 0);
  find->clearFind();
  std::cout
      << "PASS real Gecko find in page: counts, next/previous with wrap, case"
      << std::endl;

  // Favicons: the page's icon, decoded and scaled in the content process;
  // none without one (its /favicon.ico is missing); cleared by navigation.
  CHECK(waitUntil(
      [&] { return hits.value(QStringLiteral("/favicon.ico")) > 0; }, 15000));
  GeckoEngineView *iconView = open(origin + QStringLiteral("/icon"));
  CHECK(waitUntil([&] { return !iconView->icon().isNull(); }, 15000));
  const QImage image = iconView->icon().pixmap(32, 32).toImage();
  const QColor centre = image.pixelColor(image.width() / 2, image.height() / 2);
  CHECK(image.width() > 0 && centre.blue() > 200 && centre.red() < 60 &&
        centre.green() < 60);
  CHECK(!window->tabInfo(window->indexOfEngineView(iconView)).icon.isNull() &&
        find->icon().isNull());
  iconView->load(QUrl(origin + QStringLiteral("/find?no-icon")));
  CHECK(waitUntil([&] {
    return iconView->url().query() == QLatin1String("no-icon") &&
           iconView->icon().isNull();
  }));
  std::cout << "PASS real Gecko favicon (32x32 PNG from the content process), "
               "absent and cleared correctly"
            << std::endl;

  // Downloads: DaliNira's download manager saves the file; Gecko keeps no
  // copy; the tab stays on its page. A page-made blob: download is refused.
  GeckoEngineView *download = open(origin + QStringLiteral("/find?download"));
  download->load(QUrl(origin + QStringLiteral("/report.bin")));
  const QString saved = downloadDir + QStringLiteral("/report.txt");
  CHECK(waitUntil(
      [&] {
        QFile file(saved);
        return file.open(QIODevice::ReadOnly) && file.readAll() == payload;
      },
      30000));
  // Gecko's request and DaliNira's (with the page's HttpOnly cookie).
  CHECK(handedOver == 1 && hits.value(QStringLiteral("/report.bin")) >= 2 &&
        hits.value(QStringLiteral("/report.bin without cookie")) == 0);
  CHECK(downloadContexts.size() == 1 &&
        downloadContexts.first().cookies.size() == 1);
  CHECK(downloadContexts.first().cookies.first().name() == "dngsession" &&
        downloadContexts.first().cookies.first().isHttpOnly() &&
        downloadContexts.first().referrer.isEmpty());
  CHECK(hits.value(QStringLiteral("out-of-scope cookie")) == 0);
  if (!waitUntil([&] {
        return download->url() ==
               QUrl(origin + QStringLiteral("/find?download"));
      }))
    std::cout << "download tab url " << download->url().toString().toStdString()
              << " title " << download->title().toStdString() << std::endl;
  CHECK(download->url() == QUrl(origin + QStringLiteral("/find?download")));
  // No copy anywhere in Gecko's storage (its transfer's part file removed).
  const auto copies = [&] {
    QStringList found;
    for (QDirIterator it(geckoData, QDir::Files | QDir::Hidden | QDir::System,
                         QDirIterator::Subdirectories);
         it.hasNext();) {
      QFile file(it.next());
      if (file.size() > 0 && file.size() < 4096 &&
          file.open(QIODevice::ReadOnly) && file.readAll().contains(payload))
        found << file.fileName();
    }
    return found;
  };
  if (!waitUntil([&] { return copies().isEmpty(); }, 5000))
    std::cout << "copies: " << copies().join(' ').toStdString() << std::endl;
  CHECK(copies().isEmpty());
  // A redirect to a different host cannot receive this source host's
  // HttpOnly cookie, in either Gecko's initial transfer or Qt's refetch.
  download->load(QUrl(origin + QStringLiteral("/redirect.bin")));
  CHECK(waitUntil(
      [&] {
        QFile file(downloadDir + QStringLiteral("/redirected.txt"));
        return file.open(QIODevice::ReadOnly) && file.readAll() == payload;
      },
      30000));
  CHECK(handedOver == 2 &&
        hits.value(QStringLiteral("cross-host cookie leak")) == 0);
  CHECK(downloadContexts.last().cookies.isEmpty() &&
        downloadContexts.last().referrer.isEmpty());
  CHECK(copies().isEmpty());
  GeckoEngineView *blob = open(origin + QStringLiteral("/blob"));
  key(blob, QStringLiteral("Enter"), QStringLiteral("Enter"));
  CHECK(waitUntil(
      [&] { return blocked.contains(QStringLiteral("unsupported-scheme")); },
      15000));
  CHECK(handedOver == 2 && QDir(downloadDir).entryList(QDir::Files) ==
                               (QStringList{QStringLiteral("redirected.txt"),
                                            QStringLiteral("report.txt")}));
  std::cout << "PASS real Gecko downloads: HttpOnly cookie, path/secure scope, "
               "cross-host redirect isolation; blob refused"
            << std::endl;

  // Permissions through DaliNira's prompt.
  const auto bubble = [&] {
    return window->findChild<SitePermissionPromptBubble *>();
  };
  const auto prompting = [&] { return bubble() && bubble()->isVisible(); };
  const auto choose = [&](SitePermissionChoice choice) {
    CHECK(waitUntil(prompting, 15000));
    emit bubble() -> choiceMade(choice);
    CHECK(waitUntil([&] { return !prompting(); }));
  };
  GeckoEngineView *geo = open(origin + QStringLiteral("/geo"));
  choose(SitePermissionChoice::Dismissed);
  CHECK(waitUntil([&] {
    return geo->title() == QLatin1String("geo:1");
  })); // PERMISSION_DENIED
  geo->reload();
  choose(SitePermissionChoice::AllowThisVisit);
  const auto allowed = [&] {
    const QString t = geo->title();
    return t.startsWith(QLatin1String("geo:")) && t != QLatin1String("geo:") &&
           t != QLatin1String("geo:1");
  };
  CHECK(waitUntil(allowed, 15000));
  geo->reload();
  CHECK(waitUntil([&] { return geo->title() == QLatin1String("geo:"); }));
  CHECK(waitUntil(allowed, 15000) &&
        !prompting()); // this tab's grant: no prompt
  // A cross-origin frame never gets a prompt.
  GeckoEngineView *frame = open(origin + QStringLiteral("/frame"));
  CHECK(
      waitUntil([&] { return frame->title() == QLatin1String("frame:code1"); },
                15000) &&
      !prompting());
  // Notifications: from a user gesture; granted, or blocked and remembered.
  GeckoEngineView *notify = open(origin + QStringLiteral("/notify"));
  key(notify, QStringLiteral("a"), QStringLiteral("KeyA"));
  choose(SitePermissionChoice::AllowThisVisit);
  CHECK(waitUntil([&] {
    return notify->title() == QLatin1String("notify:granted:granted");
  }));
  GeckoEngineView *blockedNotify =
      open(otherOrigin + QStringLiteral("/notify"));
  key(blockedNotify, QStringLiteral("a"), QStringLiteral("KeyA"));
  choose(SitePermissionChoice::Block);
  // Blocked and remembered: "denied" to the page, as in other browsers.
  CHECK(waitUntil([&] {
    return blockedNotify->title() == QLatin1String("notify:denied:denied");
  }));
  blockedNotify->reload();
  CHECK(waitUntil(
      [&] { return blockedNotify->title() == QLatin1String("notify:"); }));
  key(blockedNotify, QStringLiteral("a"), QStringLiteral("KeyA"));
  CHECK(waitUntil([&] {
          return blockedNotify->title() ==
                 QLatin1String("notify:denied:denied");
        }) &&
        !prompting());
  // Camera: denied without a prompt (not offered yet).
  GeckoEngineView *camera = open(origin + QStringLiteral("/camera"));
  if (!waitUntil(
          [&] {
            return camera->title() == QLatin1String("cam:NotAllowedError");
          },
          15000))
    std::cout << "camera title: " << camera->title().toStdString() << std::endl;
  CHECK(camera->title() == QLatin1String("cam:NotAllowedError") &&
        !prompting());
  std::cout << "PASS real Gecko permissions: geolocation and notifications via "
               "DaliNira's prompt; frames and camera denied"
            << std::endl;

  // Real-Gecko reorder: native document/PID/history and another live tab
  // survive native Qt tab/stack moves. A visit permission survives too, and
  // so does a remembered site decision.
  // A tab with real history (two same-origin entries), reordered as well.
  GeckoEngineView *history = open(origin + QStringLiteral("/find?history-one"));
  const QString historyFirstDoc =
      session->view(history->hostTabId())->documentId();
  history->load(QUrl(origin + QStringLiteral("/find?history-two")));
  CHECK(waitUntil([&] {
    return history->url().query() == QLatin1String("history-two") &&
           !history->isLoading() && history->canGoBack() &&
           session->view(history->hostTabId())->documentId() != historyFirstDoc;
  }));
  const QString reordered = geo->hostTabId(), otherTab = camera->hostTabId(),
                historyTab = history->hostTabId();
  const QString doc = session->view(reordered)->documentId(),
                otherDoc = session->view(otherTab)->documentId();
  const QString historyDoc = session->view(historyTab)->documentId();
  const QUrl keptUrl = geo->url();
  const bool keptBack = geo->canGoBack();
  const qint64 keptPid = geo->contentProcessId(),
               historyPid = history->contentProcessId();
  // Process ownership: live content processes of this host's own tree.
  const auto hostOwned = [&](qint64 pid) {
    if (pid <= 0 || !alive(pid))
      return false;
    for (const auto &process : session->hostProcesses())
      if (process.pid == pid)
        return true;
    return false;
  };
  CHECK(hostOwned(keptPid) && hostOwned(historyPid));
  const int original = indexOfHostTab(window, reordered);
  window->moveTab(original, 0);
  CHECK(waitUntil([&] {
    return session->activeTabId() == reordered &&
           geo->isHostSelectionConfirmed();
  }));
  CHECK(geckoView(window, 0) == geo &&
        session->view(reordered)->documentId() == doc);
  const int historyIndex = indexOfHostTab(window, historyTab);
  window->moveTab(historyIndex, 1);
  CHECK(waitUntil([&] {
    return indexOfHostTab(window, historyTab) == 1 &&
           session->activeTabId() == historyTab &&
           history->isHostSelectionConfirmed();
  }));
  window->moveTab(0, original);
  CHECK(waitUntil([&] {
    return session->activeTabId() == reordered &&
           geo->isHostSelectionConfirmed();
  }));
  CHECK(session->view(reordered)->documentId() == doc &&
        session->view(otherTab)->documentId() == otherDoc);
  CHECK(geo->url() == keptUrl && geo->canGoBack() == keptBack &&
        geo->contentProcessId() == keptPid && hostOwned(keptPid));
  CHECK(session->view(historyTab)->documentId() == historyDoc &&
        history->canGoBack() &&
        history->url().query() == QLatin1String("history-two") &&
        history->contentProcessId() == historyPid && hostOwned(historyPid));
  geo->reload();
  CHECK(waitUntil(
      [&] {
        return session->view(reordered)->documentId() != doc && allowed();
      },
      15000));
  CHECK(!prompting());
  // The remembered block still applies to the other origin, without a prompt.
  window->switchTab(window->indexOfEngineView(blockedNotify));
  CHECK(waitUntil([&] {
    return session->activeTabId() == blockedNotify->hostTabId() &&
           blockedNotify->isHostSelectionConfirmed();
  }));
  blockedNotify->reload();
  CHECK(waitUntil(
      [&] { return blockedNotify->title() == QLatin1String("notify:"); }));
  key(blockedNotify, QStringLiteral("a"), QStringLiteral("KeyA"));
  CHECK(waitUntil([&] {
          return blockedNotify->title() ==
                 QLatin1String("notify:denied:denied");
        }) &&
        !prompting());
  // History is the tab's own: back returns to its first entry.
  window->switchTab(window->indexOfEngineView(history));
  CHECK(waitUntil([&] {
    return session->activeTabId() == historyTab &&
           history->isHostSelectionConfirmed();
  }));
  history->back();
  CHECK(waitUntil(
      [&] {
        return history->url().query() == QLatin1String("history-one") &&
               !history->isLoading() && history->canGoForward();
      },
      15000));
  std::cout
      << "PASS actual Gecko tab reorder retains document/history/process, "
         "blocker policy, visit and remembered permissions"
      << std::endl;

  // Guarded shutdown (M3-B4.1), every host process gone.
  QList<qint64> tree{session->hostPid()};
  for (const auto &process : session->hostProcesses())
    tree.append(process.pid);
  QPointer<BrowserWindow> closing(window);
  HostExitWatch hostExit(session);
  window->close();
  CHECK(waitUntil([&] { return !closing || !closing->isVisible(); }, 15000));
  CHECK(waitUntil([&] { return !session->hostIsRunning(); }, 15000));
  for (const qint64 pid : tree)
    CHECK(waitUntil([&] { return !alive(pid); }, 15000));
  if (closing)
    delete closing.data();
  EngineBackend::shutdown();
  std::cout
      << "PASS real Gecko core features; guarded shutdown, no process left"
      << std::endl;
  CHECK(hostExit.clean());
  std::cout << "PASS the host process exits cleanly after the guarded shutdown "
               "(code 0, no signal)"
            << std::endl;
  return 0;
}

// M3-B8 v12 follow-up (characterization only, not a CTest): repeated real
// host lifecycles, each started, ready, then shut down guarded, exactly as a
// window close does. Records timing, the host tree's memory, the exit, and
// whether Glean's storage in the profile was written by the shutdown (FOG
// initializes Glean in XPCOMShutdown when nothing initialized it earlier).
// Abnormal exits are counted, never retried or hidden.
qint64 treeMemoryKb(GeckoSession *session, const char *field) {
  QList<qint64> pids{session->hostPid()};
  for (const auto &process : session->hostProcesses())
    pids.append(process.pid);
  qint64 total = 0;
  for (const qint64 pid : pids) {
    QFile rollup(QStringLiteral("/proc/%1/smaps_rollup").arg(pid));
    if (!rollup.open(QIODevice::ReadOnly))
      continue;
    for (const QByteArray &line : rollup.readAll().split('\n'))
      if (line.startsWith(field))
        total +=
            line.mid(qstrlen(field)).trimmed().split(' ').value(0).toLongLong();
  }
  return total;
}

// The host's documents no longer change (no view loading, the same document
// IDs for 300 ms): a guarded shutdown names them, and refuses stale ones.
bool documentsSettled(GeckoSession *session, int timeoutMs = 10000) {
  QElapsedTimer total, stable;
  total.start();
  QStringList last;
  stable.start();
  while (total.elapsed() < timeoutMs) {
    QStringList now;
    bool loading = false;
    for (auto *item : session->views()) {
      now.append(item->tabId() + QLatin1Char('=') + item->documentId());
      loading = loading || item->documentId().isEmpty() ||
                item->snapshot().value("loading").toBool();
    }
    if (loading || now != last) {
      last = now;
      stable.restart();
    } else if (stable.elapsed() >= 300) {
      return true;
    }
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    QThread::msleep(5);
  }
  return false;
}

// Non-loopback sockets of the host's process tree (where its /proc entries
// are readable; sandboxed children are not), from the kernel's socket tables.
struct SocketWatch {
  QSet<QString> owned; // "proto local -> remote" of the tree
  int readableProcesses = 0, unreadableProcesses = 0;
  void sample(GeckoSession *session) {
    QSet<QString> inodes;
    QList<qint64> pids{session->hostPid()};
    for (const auto &process : session->hostProcesses())
      pids.append(process.pid);
    int readable = 0, unreadable = 0;
    for (const qint64 pid : pids) {
      QDir fds(QStringLiteral("/proc/%1/fd").arg(pid));
      const QStringList entries =
          fds.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System);
      if (entries.isEmpty()) {
        ++unreadable;
        continue;
      }
      ++readable;
      for (const QString &fd : entries) {
        const QString target = QFile::symLinkTarget(fds.filePath(fd));
        if (target.startsWith(QLatin1String("socket:[")))
          inodes.insert(target.mid(8).chopped(1));
        else {
          const QByteArray link = QFile::encodeName(fds.filePath(fd));
          char buffer[64] = {};
          if (::readlink(link.constData(), buffer, sizeof buffer - 1) > 8 &&
              qstrncmp(buffer, "socket:[", 8) == 0)
            inodes.insert(QString::fromLatin1(buffer + 8).chopped(1));
        }
      }
    }
    readableProcesses = std::max(readableProcesses, readable);
    unreadableProcesses = std::max(unreadableProcesses, unreadable);
    for (const char *table : {"tcp", "tcp6", "udp", "udp6"}) {
      QFile file(QStringLiteral("/proc/net/%1").arg(QLatin1String(table)));
      if (!file.open(QIODevice::ReadOnly))
        continue;
      const QList<QByteArray> lines = file.readAll().split('\n');
      for (int i = 1; i < lines.size(); ++i) {
        const QList<QByteArray> f = lines[i].simplified().split(' ');
        if (f.size() < 10 || !inodes.contains(QString::fromLatin1(f[9])))
          continue;
        const QByteArray remote = f[2];
        const QByteArray host = remote.left(remote.indexOf(':'));
        const bool unconnected = host.count('0') == host.size();
        const bool loopback4 = host.size() == 8 && host.endsWith("7F");
        const bool loopback6 = host == "00000000000000000000000001000000" ||
                               (host.startsWith("0000000000000000FFFF0000") &&
                                host.endsWith("7F"));
        if (!unconnected && !loopback4 && !loopback6)
          owned.insert(QStringLiteral("%1 %2 -> %3")
                           .arg(QLatin1String(table), QString::fromLatin1(f[1]),
                                QString::fromLatin1(remote)));
      }
    }
  }
};

int runLifecycleCharacterization(GeckoBackend *gecko, GeckoSession *session,
                                 EngineStorageManager &storage,
                                 const QString &base) {
  const bool monitorNetwork =
      qEnvironmentVariable("DALINIRA_GECKO_LIFECYCLE_MONITOR") ==
      QLatin1String("1");
  SocketWatch sockets;
  QTimer socketPoll;
  socketPoll.setInterval(10);
  QObject::connect(&socketPoll, &QTimer::timeout, [&] {
    if (session->hostIsRunning())
      sockets.sample(session);
  });
  if (monitorNetwork)
    socketPoll.start();
  const int cycles = std::clamp(
      qEnvironmentVariableIntValue("DALINIRA_GECKO_LIFECYCLE_CYCLES"), 1, 100);
  const int dwellMs = std::clamp(
      qEnvironmentVariableIntValue("DALINIRA_GECKO_LIFECYCLE_DWELL_MS"), 0,
      10000);
  const QString geckoData = storage.engineDir(EngineType::Gecko);
  const QString gleanDb =
      geckoData +
      QStringLiteral("/profile/datareporting/glean/db/data.safe.bin");
  const QString gleanDir =
      geckoData + QStringLiteral("/profile/datareporting/glean");
  // The session main() started: stopped first (guarded, once settled), so
  // every cycle is the same.
  CHECK(documentsSettled(session) && gecko->shutdownHost(10000));
  int clean = 0, abnormal = 0, unfinished = 0;
  for (int cycle = 1; cycle <= cycles; ++cycle) {
    const QFileInfo dbBefore(gleanDb);
    const qint64 dbBeforeMs =
        dbBefore.exists() ? dbBefore.lastModified().toMSecsSinceEpoch() : 0;
    // When Glean's database first changes in this cycle, as seen by polling
    // (every 10 ms, while the cycle runs) and by its own modification time.
    const qint64 cycleStart = QDateTime::currentMSecsSinceEpoch();
    qint64 dbFirstChangeSeenMs = -1;
    QTimer dbPoll;
    dbPoll.setInterval(10);
    QObject::connect(&dbPoll, &QTimer::timeout, [&] {
      const QFileInfo now(gleanDb);
      if (dbFirstChangeSeenMs < 0 && now.exists() &&
          now.lastModified().toMSecsSinceEpoch() != dbBeforeMs)
        dbFirstChangeSeenMs = QDateTime::currentMSecsSinceEpoch() - cycleStart;
    });
    dbPoll.start();
    QElapsedTimer timer;
    timer.start();
    CHECK(gecko->initialize(storage));
    const bool ready = waitUntil(
        [&] { return session->state() == GeckoSession::State::Ready; }, 30000);
    const qint64 startupMs = timer.elapsed();
    const qint64 hostPid = session->hostPid();
    waitUntil([&] { return timer.elapsed() >= startupMs + dwellMs; },
              dwellMs + 1000);
    const bool settled = ready && documentsSettled(session);
    const qint64 rssKb = treeMemoryKb(session, "Rss:"),
                 pssKb = treeMemoryKb(session, "Pss:");
    const int processes = session->hostProcesses().size() + 1;
    const bool gleanBeforeShutdown =
        QFileInfo::exists(gleanDir) && QFileInfo(gleanDb).exists() &&
        QFileInfo(gleanDb).lastModified().toMSecsSinceEpoch() > dbBeforeMs &&
        dbBeforeMs;
    HostExitWatch exit(session);
    const qint64 shutdownAt = QDateTime::currentMSecsSinceEpoch();
    timer.restart();
    GeckoRequest *request = settled ? session->shutdown() : nullptr;
    const bool answered =
        request && waitUntil([&] { return request->isFinished(); }, 15000);
    const bool acknowledged =
        answered && request->status() == QLatin1String("completed");
    const QString refusal = answered && !acknowledged
                                ? request->result().value("code").toString()
                                : QString();
    const qint64 ackMs = timer.elapsed();
    const bool exited =
        waitUntil([&] { return !session->hostIsRunning(); }, 20000);
    const qint64 exitMs = timer.elapsed();
    waitUntil([&] { return exit.exits > 0; }, 5000);
    const QJsonObject stop = session->stopHost(10000);
    dbPoll.stop();
    const qint64 shutdownRequestMs = shutdownAt - cycleStart;
    const QFileInfo dbAfter(gleanDb);
    const qint64 dbMtimeMs =
        dbAfter.exists()
            ? dbAfter.lastModified().toMSecsSinceEpoch() - cycleStart
            : -1;
    // Everything Glean keeps in the profile, and anything that looks like a
    // persistent identifier in its database.
    QJsonArray gleanFiles;
    int pendingPings = 0;
    for (QDirIterator it(gleanDir, QDir::Files | QDir::Hidden,
                         QDirIterator::Subdirectories);
         it.hasNext();) {
      const QString file = it.next();
      gleanFiles.append(QStringLiteral("%1 %2")
                            .arg(file.mid(gleanDir.size() + 1))
                            .arg(QFileInfo(file).size()));
      if (file.contains(QLatin1String("/pending_pings/")) ||
          file.contains(QLatin1String("/deletion_request/")))
        ++pendingPings;
    }
    const bool dbWrittenAtShutdown =
        dbAfter.exists() &&
        dbAfter.lastModified().toMSecsSinceEpoch() >= shutdownAt - 5;
    QByteArray db;
    if (QFile file(gleanDb); file.open(QIODevice::ReadOnly))
      db = file.readAll();
    static const QRegularExpression uuid(
        QStringLiteral("[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-"
                       "F]{4}-[0-9a-fA-F]{12}"));
    QJsonArray identifiers;
    for (auto match = uuid.globalMatch(QString::fromLatin1(db));
         match.hasNext();)
      identifiers.append(match.next().captured());
    const bool okExit = exit.exits == 1 &&
                        exit.status == QProcess::NormalExit && exit.code == 0;
    if (!ready || !acknowledged || !exited || exit.exits != 1)
      ++unfinished;
    else if (okExit)
      ++clean;
    else
      ++abnormal;
    const QJsonObject record{
        {"cycle", cycle},
        {"hostPid", hostPid},
        {"ready", ready},
        {"startupMs", startupMs},
        {"dwellMs", dwellMs},
        {"hostProcesses", processes},
        {"hostTreeRssMb", double(rssKb) / 1024.0},
        {"hostTreePssMb", double(pssKb) / 1024.0},
        {"settled", settled},
        {"shutdownAcknowledged", acknowledged},
        {"shutdownRefusal", refusal},
        {"ackMs", ackMs},
        {"exitMs", exitMs},
        {"exits", exit.exits},
        {"exitCode", exit.code},
        {"exitStatus",
         exit.status == QProcess::NormalExit ? "normal" : "crashed"},
        {"stopHow", stop.value("how")},
        {"leftoversKilled", stop.value("leftoversKilled").toArray().size()},
        {"gleanDbBeforeShutdown", gleanBeforeShutdown},
        {"gleanDbWrittenAtShutdown", dbWrittenAtShutdown},
        {"gleanDbBytes", dbAfter.exists() ? dbAfter.size() : 0},
        {"gleanDbHasInitsDuringShutdown",
         db.contains("fog.inits_during_shutdown")},
        {"fogVariant", qEnvironmentVariable("DALINIRA_GECKO_LIFECYCLE_FOG",
                                            QStringLiteral("baseline"))},
        {"shutdownRequestMs", shutdownRequestMs},
        {"gleanDbFirstChangeSeenMs", dbFirstChangeSeenMs},
        {"gleanDbMtimeMs", dbMtimeMs},
        {"gleanDbChangedBeforeShutdown",
         dbFirstChangeSeenMs >= 0 && dbFirstChangeSeenMs < shutdownRequestMs},
        {"gleanFiles", gleanFiles},
        {"gleanPendingOrDeletionPings", pendingPings},
        {"gleanDbClientIdKey", db.contains("client_id")},
        {"gleanDbUuids", identifiers},
    };
    std::cout
        << "LIFECYCLE "
        << QJsonDocument(record).toJson(QJsonDocument::Compact).constData()
        << std::endl;
  }
  // Network control (optional): one host loads an external URL, so the run's
  // network monitor must see Gecko's own lookup (and shows it can).
  if (qEnvironmentVariable("DALINIRA_GECKO_LIFECYCLE_NETCHECK") ==
      QLatin1String("1")) {
    // A local page (direct: localhost is never proxied) the monitor must see
    // resolved and connected, then a non-local one it must see sent to the
    // closed proxy only.
    QTcpServer local;
    CHECK(local.listen(QHostAddress::LocalHost, 0));
    int localRequests = 0;
    QObject::connect(&local, &QTcpServer::newConnection, [&] {
      while (QTcpSocket *client = local.nextPendingConnection()) {
        QObject::connect(
            client, &QTcpSocket::readyRead, client, [&localRequests, client] {
              if (client->readAll().startsWith("GET /control"))
                ++localRequests;
              client->write("HTTP/1.1 200 OK\r\nContent-Type: "
                            "text/html\r\nContent-Length: 34\r\nConnection: "
                            "close\r\n\r\n<title>local-control</title>ok....");
              client->disconnectFromHost();
            });
      }
    });
    CHECK(gecko->initialize(storage));
    CHECK(waitUntil(
        [&] { return session->state() == GeckoSession::State::Ready; }, 30000));
    auto *control = qobject_cast<GeckoEngineView *>(gecko->createView(nullptr));
    CHECK(control);
    control->load(QUrl(
        QStringLiteral("http://localhost:%1/control").arg(local.serverPort())));
    waitUntil(
        [&] {
          return localRequests > 0 &&
                 control->title() == QLatin1String("local-control");
        },
        10000);
    std::cout << "NETCHECK local requests " << localRequests << " title "
              << control->title().toStdString() << std::endl;
    control->load(QUrl(
        QStringLiteral("http://dalinira-proxy-check.example.org/control")));
    QElapsedTimer wait;
    wait.start();
    waitUntil([&] { return wait.elapsed() >= 3000; }, 5000);
    std::cout << "NETCHECK proxied " << control->url().toString().toStdString()
              << " title " << control->title().toStdString() << std::endl;
    CHECK(documentsSettled(session) && gecko->shutdownHost(10000));
    delete control;
  }
  socketPoll.stop();
  if (monitorNetwork) {
    std::cout << "SOCKETS "
              << QJsonDocument(
                     QJsonObject{
                         {"nonLoopbackOwned",
                          QJsonArray::fromStringList(QStringList(
                              sockets.owned.cbegin(), sockets.owned.cend()))},
                         {"readableProcessesMax", sockets.readableProcesses},
                         {"unreadableProcessesMax",
                          sockets.unreadableProcesses}})
                     .toJson(QJsonDocument::Compact)
                     .constData()
              << std::endl;
    if (const QString evidence =
            qEnvironmentVariable("DALINIRA_GECKO_EVIDENCE_ROOT");
        !evidence.isEmpty()) {
      for (QDirIterator it(base + QStringLiteral("/gecko-log"), QDir::Files);
           it.hasNext();) {
        const QString file = it.next();
        CHECK(QDir().mkpath(evidence + QStringLiteral("/gecko-log")) &&
              QFile::copy(file, evidence + QStringLiteral("/gecko-log/") +
                                    QFileInfo(file).fileName()));
      }
      for (const QString &name : {QStringLiteral("zz-experiment-monitor.js"),
                                  QStringLiteral("zz-experiment-fog.js")})
        QFile::copy(base + QStringLiteral("/host-app/defaults/preferences/") +
                        name,
                    evidence + QStringLiteral("/") + name);
      QFile::copy(storage.engineDir(EngineType::Gecko) +
                      QStringLiteral("/profile/prefs.js"),
                  evidence + QStringLiteral("/profile-prefs.js"));
    }
  }
  // The batch's Glean storage, for inspection.
  if (const QString evidence =
          qEnvironmentVariable("DALINIRA_GECKO_EVIDENCE_ROOT");
      !evidence.isEmpty())
    for (QDirIterator it(gleanDir, QDir::Files | QDir::Hidden,
                         QDirIterator::Subdirectories);
         it.hasNext();) {
      const QString file = it.next(),
                    target = evidence + QStringLiteral("/glean-storage/") +
                             file.mid(gleanDir.size() + 1);
      CHECK(QDir().mkpath(QFileInfo(target).path()) &&
            QFile::copy(file, target));
    }
  QFile hostLog(geckoData + QStringLiteral("/host-output.log"));
  int fogLines = 0;
  if (hostLog.open(QIODevice::ReadOnly))
    for (const QByteArray &line : hostLog.readAll().split('\n'))
      if (line.contains("glean") || line.contains("Glean") ||
          line.contains("FOG") || line.contains("fog")) {
        if (++fogLines <= 20)
          std::cout << "HOST-LOG " << line.left(300).constData() << std::endl;
      }
  std::cout << "LIFECYCLE-SUMMARY "
            << QJsonDocument(QJsonObject{{"cycles", cycles},
                                         {"clean", clean},
                                         {"abnormal", abnormal},
                                         {"unfinished", unfinished},
                                         {"hostLogFogLines", fogLines}})
                   .toJson(QJsonDocument::Compact)
                   .constData()
            << std::endl;
  EngineBackend::shutdown();
  return 0;
}

// --proxy-containment: every name Gecko resolves maps to 127.0.0.1
// (network.dns.forceResolve, set in main()), so nothing can leave the machine
// whatever the proxy code does. A direct connection to a test name lands on
// the sink, which records it (an HTTP request line, or a TLS ClientHello with
// its server name). Plain-HTTP proxy requests reach the recorder, which notes
// the request line and resets the connection; the TLS proxy is a closed
// loopback port (a dead proxy).
struct EgressFixture {
  static constexpr const char *kDomain = "dalinira-egress.test";
  QTcpServer sink, recorder;
  quint16 deadPort = 0;
  int sinkConnections = 0;
  QList<QByteArray> sinkRequests, proxyLines;
  bool start() {
    QTcpServer reserve;
    if (!reserve.listen(QHostAddress::LocalHost, 0))
      return false;
    deadPort = reserve.serverPort();
    reserve.close();
    if (!sink.listen(QHostAddress::LocalHost, 0) ||
        !recorder.listen(QHostAddress::LocalHost, 0))
      return false;
    QObject::connect(&sink, &QTcpServer::newConnection, &sink, [this] {
      while (QTcpSocket *socket = sink.nextPendingConnection()) {
        ++sinkConnections;
        auto buffer = std::make_shared<QByteArray>();
        QObject::connect(
            socket, &QTcpSocket::readyRead, socket, [this, socket, buffer] {
              *buffer += socket->readAll();
              if (buffer->startsWith('\x16')) {
                const int length =
                    buffer->size() >= 5
                        ? (uchar(buffer->at(3)) << 8 | uchar(buffer->at(4)))
                        : 1 << 20;
                if (buffer->size() < 5 + length && buffer->size() < 65536)
                  return;
                sinkRequests.append("tls " + *buffer);
                socket->abort();
                return;
              }
              if (!buffer->contains("\r\n\r\n"))
                return;
              sinkRequests.append(buffer->left(buffer->indexOf("\r\n")));
              const QByteArray body =
                  "<!doctype html><title>egress-sink</title>direct";
              socket->write("HTTP/1.1 200 OK\r\nContent-Type: "
                            "text/html\r\nContent-Length: " +
                            QByteArray::number(body.size()) +
                            "\r\nConnection: close\r\n\r\n" + body);
              socket->disconnectFromHost();
            });
      }
    });
    QObject::connect(&recorder, &QTcpServer::newConnection, &recorder, [this] {
      while (QTcpSocket *socket = recorder.nextPendingConnection()) {
        auto buffer = std::make_shared<QByteArray>();
        QObject::connect(
            socket, &QTcpSocket::readyRead, socket, [this, socket, buffer] {
              *buffer += socket->readAll();
              if (!buffer->contains("\r\n"))
                return;
              proxyLines.append(buffer->left(buffer->indexOf("\r\n")));
              const linger reset{
                  1, 0}; // close with RST: the proxy fails mid-request
              ::setsockopt(int(socket->socketDescriptor()), SOL_SOCKET,
                           SO_LINGER, &reset, sizeof reset);
              socket->abort();
            });
      }
    });
    return true;
  }
  QString host(const char *label) const {
    return QStringLiteral("%1.%2").arg(QLatin1String(label),
                                       QLatin1String(kDomain));
  }
  QString url(const char *scheme, const char *label, const char *path) const {
    return QStringLiteral("%1://%2:%3%4")
        .arg(QLatin1String(scheme), host(label))
        .arg(sink.serverPort())
        .arg(QLatin1String(path));
  }
  bool sinkSaw(const QByteArray &needle) const {
    return std::any_of(sinkRequests.cbegin(), sinkRequests.cend(),
                       [&](const QByteArray &r) { return r.contains(needle); });
  }
  bool sinkSawTls(const char *label) const {
    const QByteArray name = host(label).toLatin1();
    return std::any_of(sinkRequests.cbegin(), sinkRequests.cend(),
                       [&](const QByteArray &r) {
                         return r.startsWith("tls ") && r.contains(name);
                       });
  }
  bool proxySaw(const QString &line) const {
    return std::any_of(
        proxyLines.cbegin(), proxyLines.cend(),
        [&](const QByteArray &l) { return l.startsWith(line.toLatin1()); });
  }
};

// Every socket Gecko opened, from its own log (nsSocketTransport::Init, all
// processes): "host:port" by the proxy it went through ("" = direct).
QMultiHash<QString, QString> geckoSocketInits(const QString &logDir) {
  static const QRegularExpression init(
      QStringLiteral("nsSocketTransport::Init \\[this=\\S+ host=(\\S+):(\\d+) "
                     "origin=\\S+ proxy=(\\S*):(\\d+)\\]"));
  QMultiHash<QString, QString> byProxy;
  for (QDirIterator it(logDir, QDir::Files); it.hasNext();) {
    QFile file(it.next());
    if (!file.open(QIODevice::ReadOnly))
      continue;
    for (const QByteArray &line : file.readAll().split('\n'))
      if (line.contains("nsSocketTransport::Init [")) {
        const auto match = init.match(QString::fromLatin1(line));
        if (!match.hasMatch())
          continue;
        const QString proxy =
            match.captured(3).isEmpty()
                ? QString()
                : match.captured(3) + QLatin1Char(':') + match.captured(4);
        byProxy.insert(proxy, match.captured(1) + QLatin1Char(':') +
                                  match.captured(2));
      }
  }
  return byProxy;
}

// Step 1 of the Remote Settings containment: with a proxy configured, no
// host-originated request (Remote Settings, a system channel asking to bypass
// the proxy or to "be conservative") nor a tab request goes DIRECT when the
// proxy fails. Variants: "pinned" (the production prefs), "control-bypass" /
// "control-failover" (one pin turned back off, so the fixture must see that
// escape: proof it can) and "direct" (no proxy: direct networking still works).
int runProxyContainment(GeckoBackend *gecko, GeckoSession *session,
                        BrowserProfileService &profileService,
                        EgressFixture &egress, const QString &variant,
                        const QString &logDir) {
  const bool direct = variant == QLatin1String("direct");
  const bool bypassControl = variant == QLatin1String("control-bypass");
  const bool failoverControl = variant == QLatin1String("control-failover");
  const QString deadProxy = QStringLiteral("127.0.0.1:%1").arg(egress.deadPort);
  const QString rsTarget = QStringLiteral("%1:%2")
                               .arg(egress.host("remote-settings"))
                               .arg(egress.sink.serverPort());
  SocketWatch sockets;
  QTimer socketPoll;
  socketPoll.setInterval(10);
  QObject::connect(&socketPoll, &QTimer::timeout, [&] {
    if (session->hostIsRunning())
      sockets.sample(session);
  });
  socketPoll.start();
  const auto request = [&](const QString &url, bool bypassProxy,
                           bool beConservative) {
    GeckoRequest *r = session->submit(QStringLiteral("test_network"),
                                      {{"url", url},
                                       {"bypassProxy", bypassProxy},
                                       {"beConservative", beConservative}},
                                      30000);
    CHECK(waitUntil([&] { return r->isFinished(); }, 35000));
    if (r->status() != QLatin1String("completed"))
      std::cout << QJsonDocument(r->result()).toJson().constData() << std::endl;
    CHECK(r->status() == QLatin1String("completed"));
    const QJsonObject data = r->result().value("data").toObject();
    std::cout << "REQUEST " << url.toStdString()
              << " bypassProxy=" << bypassProxy
              << " beConservative=" << beConservative << " "
              << QJsonDocument(data).toJson(QJsonDocument::Compact).constData()
              << std::endl;
    return data;
  };
  const auto pause = [](int ms) {
    QElapsedTimer t;
    t.start();
    waitUntil([&] { return t.elapsed() >= ms; }, ms + 1000);
  };

  // The host's effective prefs: the isolation is on, and the pins are the
  // production ones (dng-host.js) unless a control turned one back off.
  const QJsonObject plain =
      request(egress.url("http", "service", "/plain"), false, false);
  const QJsonObject prefs = plain.value("prefs").toObject();
  CHECK(prefs.value("forceResolve") == QLatin1String("127.0.0.1") &&
        prefs.value("trrMode").toInt() == 5);
  CHECK(prefs.value("proxyType").toInt() == (direct ? 0 : 1));
  CHECK(prefs.value("allowBypass") == QJsonValue(bypassControl) &&
        prefs.value("failoverDirect") == QJsonValue(failoverControl));
  std::cout << "PASS isolation active (every name resolves to 127.0.0.1, no "
               "DNS over HTTPS); allow_bypass "
            << bypassControl << ", failover_direct " << failoverControl
            << std::endl;

  // Remote Settings, started by Gecko itself at host startup (its server is
  // a test name): through the dead TLS proxy only, unless a control lets the
  // escape happen; with no proxy, directly.
  if (direct) {
    CHECK(
        waitUntil([&] { return egress.sinkSawTls("remote-settings"); }, 20000));
    std::cout << "PASS no proxy: Gecko's Remote Settings connects directly"
              << std::endl;
  } else {
    CHECK(waitUntil(
        [&] {
          return geckoSocketInits(logDir).values(deadProxy).contains(rsTarget);
        },
        20000));
    if (bypassControl || failoverControl) {
      CHECK(waitUntil([&] { return egress.sinkSawTls("remote-settings"); },
                      20000));
      std::cout << "PASS control: with "
                << (bypassControl ? "allow_bypass" : "failover_direct")
                << " on, Remote Settings goes direct after the dead proxy (the "
                   "fixture sees the escape)"
                << std::endl;
    } else {
      pause(3000);
      CHECK(!egress.sinkSawTls("remote-settings") &&
            !geckoSocketInits(logDir).values(QString()).contains(rsTarget));
      std::cout
          << "PASS Remote Settings tried only the dead proxy; no direct attempt"
          << std::endl;
    }
  }

  // A plain host-originated request.
  if (direct) {
    CHECK(plain.value("succeeded").toBool() &&
          plain.value("httpStatus").toInt() == 200 &&
          egress.sinkSaw("GET /plain "));
  } else {
    CHECK(!plain.value("succeeded").toBool() &&
          plain.value("proxy") == QLatin1String("http") &&
          egress.proxySaw(QStringLiteral("GET %1 ").arg(
              egress.url("http", "service", "/plain"))) &&
          !egress.sinkSaw("/plain"));
  }
  // An explicit bypass request: ignored unless allow_bypass is on.
  const QJsonObject bypass =
      request(egress.url("http", "service", "/bypass"), true, false);
  CHECK(bypass.value("bypassAccepted").toBool() == bypassControl &&
        bypass.value("bypassRefused").toBool() == !bypassControl);
  if (bypassControl || direct) {
    CHECK(bypass.value("succeeded").toBool() && egress.sinkSaw("GET /bypass "));
    if (bypassControl)
      CHECK(!egress.proxySaw(QStringLiteral("GET %1 ").arg(
          egress.url("http", "service", "/bypass"))));
  } else {
    CHECK(!bypass.value("succeeded").toBool() &&
          egress.proxySaw(QStringLiteral("GET %1 ").arg(
              egress.url("http", "service", "/bypass"))) &&
          !egress.sinkSaw("/bypass"));
  }
  // A "be conservative" request (as Remote Settings makes them) meeting the
  // dead proxy: no DIRECT failover unless failover_direct is on.
  const QJsonObject conservative =
      request(egress.url("https", "service", "/conservative"), false, true);
  if (failoverControl || direct) {
    CHECK(waitUntil([&] { return egress.sinkSawTls("service"); }, 5000));
  } else {
    CHECK(!conservative.value("succeeded").toBool() &&
          conservative.value("status") == QLatin1String("0x804b0048") &&
          !egress.sinkSawTls("service")); // NS_ERROR_PROXY_CONNECTION_REFUSED
  }
  std::cout << "PASS host-originated requests (plain, explicit bypass, "
               "be-conservative): "
            << (direct          ? "direct with no proxy"
                : bypassControl ? "only the bypass escapes (control)"
                : failoverControl
                    ? "only the be-conservative failover escapes (control)"
                    : "proxy only, none went direct")
            << std::endl;

  // A tab request: through the proxy in every proxied variant.
  BrowserServices services;
  services.profileService = &profileService;
  auto *window = new BrowserWindow(services);
  window->resize(1000, 700);
  window->show();
  const QString page = egress.url("http", "page", "/tab");
  const int index = window->addNewTab(QUrl(page));
  if (direct) {
    CHECK(waitUntil(
        [&] {
          auto *view = geckoView(window, index);
          return view && view->title() == QLatin1String("egress-sink");
        },
        20000));
    CHECK(egress.sinkSaw("GET /tab "));
  } else {
    CHECK(waitUntil(
        [&] { return egress.proxySaw(QStringLiteral("GET %1 ").arg(page)); },
        20000));
    pause(2000);
    CHECK(!egress.sinkSaw("/tab") && !egress.sinkSawTls("page"));
  }
  std::cout << "PASS tab request "
            << (direct ? "loads directly with no proxy"
                       : "only through the proxy")
            << std::endl;

  // Guarded shutdown; then everything Gecko connected, by its own log and by
  // the kernel's socket tables.
  pause(1000);
  QList<qint64> tree{session->hostPid()};
  for (const auto &process : session->hostProcesses())
    tree.append(process.pid);
  QPointer<BrowserWindow> closing(window);
  HostExitWatch hostExit(session);
  window->close();
  CHECK(waitUntil([&] { return !closing || !closing->isVisible(); }, 15000));
  CHECK(waitUntil([&] { return !session->hostIsRunning(); }, 15000));
  for (const qint64 pid : tree)
    CHECK(waitUntil([&] { return !alive(pid); }, 15000));
  if (closing)
    delete closing.data();
  EngineBackend::shutdown();
  socketPoll.stop();
  const auto inits = geckoSocketInits(logDir);
  QStringList directHosts, proxiedHosts;
  for (auto it = inits.cbegin(); it != inits.cend(); ++it) {
    const QString host = it.value().section(QLatin1Char(':'), 0, -2);
    if (host == QLatin1String("127.0.0.1") ||
        host == QLatin1String("localhost") || host == QLatin1String("::1"))
      continue;
    (it.key().isEmpty() ? directHosts : proxiedHosts).append(it.value());
  }
  directHosts.removeDuplicates();
  proxiedHosts.removeDuplicates();
  QJsonArray sinkLog, proxyLog;
  for (const QByteArray &r : egress.sinkRequests)
    sinkLog.append(
        QString::fromLatin1(r.startsWith("tls ") ? QByteArray("tls") : r));
  for (const QByteArray &l : egress.proxyLines)
    proxyLog.append(QString::fromLatin1(l));
  std::cout
      << "EGRESS "
      << QJsonDocument(
             QJsonObject{
                 {"variant", variant},
                 {"directNonLocal", QJsonArray::fromStringList(directHosts)},
                 {"proxiedNonLocal", QJsonArray::fromStringList(proxiedHosts)},
                 {"sinkConnections", egress.sinkConnections},
                 {"sinkRequests", sinkLog},
                 {"proxyRequestLines", proxyLog},
                 {"kernelNonLoopbackSockets",
                  QJsonArray::fromStringList(QStringList(
                      sockets.owned.cbegin(), sockets.owned.cend()))},
                 {"readableProcessesMax", sockets.readableProcesses}})
             .toJson(QJsonDocument::Compact)
             .constData()
      << std::endl;
  // Gecko's log must have seen the sockets at all, and the kernel never a
  // non-loopback one (forceResolve held).
  CHECK(!inits.isEmpty() && sockets.readableProcesses >= 1 &&
        sockets.owned.isEmpty());
  const QStringList escapes =
      bypassControl || failoverControl
          ? QStringList{egress.host("remote-settings"), egress.host("service")}
          : QStringList();
  for (const QString &target : directHosts) {
    const QString host = target.section(QLatin1Char(':'), 0, -2);
    CHECK(direct ? host.endsWith(QLatin1String(".") +
                                 QLatin1String(EgressFixture::kDomain))
                 : escapes.contains(host));
  }
  if (!direct && !bypassControl && !failoverControl)
    CHECK(directHosts.isEmpty() && egress.sinkConnections == 0);
  std::cout << "PASS Gecko's own socket log and the kernel agree: "
            << (direct ? "direct only to the test names"
                : directHosts.isEmpty()
                    ? "no direct non-local connection"
                    : "direct only for the control's escape")
            << "; no non-loopback socket" << std::endl;
  CHECK(hostExit.clean());
  std::cout << "PASS the host process exits cleanly after the guarded shutdown "
               "(code 0, no signal)"
            << std::endl;
  std::cout << "=== GECKO PROXY CONTAINMENT (" << variant.toStdString()
            << ") PASSED ===" << std::endl;
  return 0;
}

QByteArray proxyType(const QString &variant) {
  if (variant == QLatin1String("direct") || variant == QLatin1String("adult"))
    return "0";
  if (variant.startsWith(QLatin1String("system-")))
    return "5";
  if (variant.startsWith(QLatin1String("pac-")))
    return "2";
  return "1";
}

// Security baseline (Phase A) for the Gecko host, with the Step 1 isolation
// (every name resolves to 127.0.0.1): the system proxy from the environment
// or KDE, PAC, and WebRTC. Statuses per security_baseline.h; known failures
// are confirmed in the Gecko source (see the audit report).
int runGeckoProxyBaseline(GeckoBackend *gecko, GeckoSession *session,
                          BrowserProfileService &profileService,
                          EgressFixture &egress, const QString &variant,
                          const QString &logDir) {
  using security_baseline::Expect;
  security_baseline::Recorder rec(QStringLiteral("gecko-") + variant);
  SocketWatch sockets;
  QTimer socketPoll;
  socketPoll.setInterval(10);
  QObject::connect(&socketPoll, &QTimer::timeout, [&] {
    if (session->hostIsRunning())
      sockets.sample(session);
  });
  socketPoll.start();
  const auto request = [&](const QString &url) {
    GeckoRequest *r = session->submit(
        QStringLiteral("test_network"),
        {{"url", url}, {"bypassProxy", false}, {"beConservative", false}},
        30000);
    CHECK(waitUntil([&] { return r->isFinished(); }, 35000));
    const QJsonObject data = r->result().value("data").toObject();
    std::cout << "REQUEST " << url.toStdString() << ' '
              << QJsonDocument(data).toJson(QJsonDocument::Compact).constData()
              << std::endl;
    return data;
  };
  const auto pause = [](int ms) {
    QElapsedTimer t;
    t.start();
    waitUntil([&] { return t.elapsed() >= ms; }, ms + 1000);
  };
  const QJsonObject first =
      request(egress.url("http", "service", "/service-http"));
  const QJsonObject prefs = first.value("prefs").toObject();
  CHECK(prefs.value("forceResolve") == QLatin1String("127.0.0.1") &&
        prefs.value("trrMode").toInt() == 5 &&
        prefs.value("proxyType").toInt() == proxyType(variant).toInt() &&
        prefs.value("allowBypass") == QJsonValue(false) &&
        prefs.value("failoverDirect") == QJsonValue(false));
  std::cout << "PASS isolation active; production pins; network.proxy.type "
            << proxyType(variant).constData() << std::endl;
  request(egress.url("https", "service", "/service-https"));
  request(egress.url("http", "page", "/page-http"));
  pause(3000); // Remote Settings at startup, and anything still in flight
  const bool dHttp = egress.sinkSaw("GET /service-http "),
             dHttps = egress.sinkSawTls("service"),
             dPage = egress.sinkSaw("GET /page-http "),
             dRs = egress.sinkSawTls("remote-settings");
  const bool pHttp = egress.proxySaw(QStringLiteral("GET %1 ").arg(
      egress.url("http", "service", "/service-http")));
  const QString id = QStringLiteral("GECKO-") + variant.toUpper();
  const QString facts =
      QStringLiteral("direct: service-http %1, service-https %2, page-http %3, "
                     "remote-settings %4; proxied service-http %5")
          .arg(dHttp)
          .arg(dHttps)
          .arg(dPage)
          .arg(dRs)
          .arg(pHttp);
  if (variant == QLatin1String("system-env-http")) {
    rec.record(id + QStringLiteral("-HTTP-USES-PROXY"), Expect::Pass,
               pHttp && !dHttp, QStringLiteral("env http_proxy is used"),
               facts);
    rec.record(
        id + QStringLiteral("-HTTPS-NO-DIRECT"), Expect::Pass, !dHttps && !dRs,
        QStringLiteral(
            "dead env https_proxy: no direct https (Remote Settings included)"),
        facts);
  } else if (variant == QLatin1String("system-env-no-proxy")) {
    rec.record(id + QStringLiteral("-EXEMPT-DIRECT"), Expect::Pass, dHttp,
               QStringLiteral("the no_proxy host goes direct (as configured)"),
               facts);
    rec.record(id + QStringLiteral("-OTHERS-PROXIED"), Expect::Pass,
               !dPage && !dRs,
               QStringLiteral("other hosts stay on the proxies"), facts);
  } else if (variant == QLatin1String("pac-direct")) {
    rec.record(
        id, Expect::Limitation, dHttp || dPage,
        QStringLiteral(
            "PAC \"PROXY dead; DIRECT\": Gecko follows the PAC's DIRECT"),
        facts);
  } else if (variant == QLatin1String("webrtc")) {
    // A local page (localhost is never proxied) gathers ICE against a STUN
    // name; forceResolve sends it to a UDP socket here.
    QUdpSocket stun;
    CHECK(stun.bind(QHostAddress::LocalHost, 0));
    int datagrams = 0;
    QObject::connect(&stun, &QUdpSocket::readyRead, &stun, [&] {
      while (stun.hasPendingDatagrams()) {
        stun.receiveDatagram();
        ++datagrams;
      }
    });
    QTcpServer pages;
    CHECK(pages.listen(QHostAddress::LocalHost, 0));
    const QByteArray html =
        "<!doctype "
        "html><title>webrtc</"
        "title><script>window.onerror=m=>{document.title='error:'+m;};let "
        "n=0;const pc=new RTCPeerConnection({iceServers:[{urls:'stun:stun." +
        QByteArray(EgressFixture::kDomain) + ":" +
        QByteArray::number(stun.localPort()) +
        "'}]});pc.createDataChannel('probe');pc.onicecandidate=e=>{if(e."
        "candidate){n++;document.title='cand:'+n;}else "
        "document.title='done:'+n;};"
        "pc.createOffer().then(o=>pc.setLocalDescription(o)).catch(e=>{"
        "document.title='error:'+e;});</script>";
    QObject::connect(&pages, &QTcpServer::newConnection, &pages, [&] {
      while (QTcpSocket *socket = pages.nextPendingConnection())
        QObject::connect(
            socket, &QTcpSocket::readyRead, socket, [socket, html] {
              socket->readAll();
              socket->write("HTTP/1.1 200 OK\r\nContent-Type: "
                            "text/html\r\nContent-Length: " +
                            QByteArray::number(html.size()) +
                            "\r\nConnection: close\r\n\r\n" + html);
              socket->disconnectFromHost();
            });
    });
    BrowserServices services;
    services.profileService = &profileService;
    auto *window = new BrowserWindow(services);
    window->resize(1000, 700);
    window->show();
    const int index = window->addNewTab(QUrl(
        QStringLiteral("http://localhost:%1/webrtc").arg(pages.serverPort())));
    waitUntil(
        [&] {
          auto *v = geckoView(window, index);
          return v && (v->title().startsWith(QLatin1String("done:")) ||
                       v->title().startsWith(QLatin1String("error:")));
        },
        20000);
    pause(1500);
    const QString title = geckoView(window, index)
                              ? geckoView(window, index)->title()
                              : QString();
    const int candidates =
        title.section(QLatin1Char(':'), 1).toInt(); // "cand:N" or "done:N"
    const QString detail =
        QStringLiteral("%1; STUN datagrams %2").arg(title).arg(datagrams);
    if (datagrams > 0) {
      rec.record(
          id + QStringLiteral("-UDP-NO-DIRECT"), Expect::KnownFail, false,
          QStringLiteral("manual proxy configured: WebRTC sends no UDP outside "
                         "it (ice.proxy_only_if_behind_proxy=false)"),
          detail);
    } else if (title == QLatin1String("webrtc")) {
      // createOffer() waits for an answer to "PeerConnection:request"
      // (dom/media/PeerConnection.sys.mjs); Firefox's browser WebRTC actor
      // gives it, the DaliNira host has no such responder.
      rec.record(id + QStringLiteral("-PEERCONNECTION-STALLS"),
                 Expect::Limitation, candidates == 0,
                 QStringLiteral("WebRTC peer connections never start in the "
                                "host (no PeerConnection:request responder)"),
                 detail);
      rec.untested(
          id + QStringLiteral("-UDP-NO-DIRECT"),
          QStringLiteral(
              "manual proxy configured: WebRTC sends no UDP outside it"),
          QStringLiteral(
              "WebRTC does not start in the host; "
              "ice.proxy_only_if_behind_proxy=false would apply once it does"));
    } else if (candidates > 0)
      rec.record(id + QStringLiteral("-UDP-NO-DIRECT"), Expect::KnownFail, true,
                 QStringLiteral(
                     "manual proxy configured: WebRTC sends no UDP outside it"),
                 detail);
    else
      rec.untested(
          id + QStringLiteral("-UDP-NO-DIRECT"),
          QStringLiteral(
              "manual proxy configured: WebRTC sends no UDP outside it"),
          QStringLiteral("no ICE candidate gathered (%1)").arg(detail));
    QPointer<BrowserWindow> closing(window);
    window->close();
    waitUntil([&] { return !closing || !closing->isVisible(); }, 15000);
    if (closing)
      delete closing.data();
  } else {
    // system-env-socks5, system-env-https-scheme, system-kde-only,
    // pac-unreachable.
    rec.record(id + QStringLiteral("-NO-DIRECT"), Expect::KnownFail,
               !dHttp && !dHttps && !dPage,
               QStringLiteral("the configured proxy is not usable by Gecko: no "
                              "direct connection"),
               facts);
  }
  socketPoll.stop();
  CHECK(sockets.owned.isEmpty()); // forceResolve held: nothing but loopback
  std::cout << "EGRESS "
            << QJsonDocument(egress.sinkRequests.isEmpty()
                                 ? QJsonObject{}
                                 : QJsonObject{{"sinkConnections",
                                                egress.sinkConnections}})
                   .toJson(QJsonDocument::Compact)
                   .constData()
            << std::endl;
  Q_UNUSED(logDir);
  HostExitWatch hostExit(session);
  CHECK(documentsSettled(session) && gecko->shutdownHost(10000));
  CHECK(hostExit.clean());
  EngineBackend::shutdown();
  return rec.finish();
}

// Adult-content blocking under Gecko: DaliNira's BrowserWindow with the real
// host, fixture names resolved to a local site (forceResolve). Every "on" case
// is paired with its "off" run, the positive control: a case whose page is
// not reached even with protection off is UNTESTED, never a pass.
int runGeckoAdult(GeckoBackend *gecko, GeckoSession *session,
                  BrowserProfileService &profileService,
                  const QString &geckoData) {
  using security_baseline::Expect;
  security_baseline::Recorder rec(QStringLiteral("gecko-adult"));
  QTcpServer site;
  CHECK(site.listen(QHostAddress::LocalHost, 0));
  QStringList hits;
  const quint16 port = site.serverPort();
  const auto url = [&](const char *label, const QString &path) {
    return QStringLiteral("http://%1.%2:%3%4")
        .arg(QLatin1String(label), QLatin1String(EgressFixture::kDomain))
        .arg(port)
        .arg(path);
  };
  QObject::connect(&site, &QTcpServer::newConnection, &site, [&] {
    while (QTcpSocket *socket = site.nextPendingConnection()) {
      auto buffer = std::make_shared<QByteArray>();
      QObject::connect(
          socket, &QTcpSocket::readyRead, socket, [&, socket, buffer] {
            *buffer += socket->readAll();
            if (!buffer->contains("\r\n\r\n"))
              return;
            const QString target = QString::fromLatin1(
                buffer->left(buffer->indexOf("\r\n")).split(' ').value(1));
            const QString path = target.section(
                QLatin1Char('?'), 0,
                0); // the fixture ignores the cache-busting query
            QString host;
            for (const QByteArray &h : buffer->split('\n'))
              if (h.toLower().startsWith("host:"))
                host = QString::fromLatin1(h.mid(5).trimmed())
                           .section(QLatin1Char(':'), 0, 0);
            hits << host + QLatin1Char(' ') + target;
            const auto html = [](const QByteArray &body) {
              return "HTTP/1.1 200 OK\r\nContent-Type: "
                     "text/html\r\nCache-Control: "
                     "no-store\r\nContent-Length: " +
                     QByteArray::number(body.size()) +
                     "\r\nConnection: close\r\n\r\n" + body;
            };
            const QByteArray adult = url("adult", QString()).toLatin1();
            QByteArray reply;
            if (host.startsWith(QLatin1String("adult."))) {
              reply =
                  path == QLatin1String("/file.bin")
                      ? QByteArray(
                            "HTTP/1.1 200 OK\r\nContent-Type: "
                            "application/octet-stream\r\nContent-Disposition: "
                            "attachment; filename=file.bin\r\n"
                            "Content-Length: 4\r\nConnection: "
                            "close\r\n\r\nDATA")
                      : html(
                            "<!doctype html><title>adult-fixture</title>adult");
            } else if (path == QLatin1String("/redirect")) {
              reply =
                  "HTTP/1.1 302 Found\r\nLocation: " + adult +
                  "/redirect-landing\r\nCache-Control: "
                  "no-store\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            } else if (path == QLatin1String("/link")) {
              reply = html(
                  "<!doctype html><title>safe-link</title><a id=a href='" +
                  adult +
                  "/link-landing'>x</"
                  "a><script>document.getElementById('a').click()</script>");
            } else if (path == QLatin1String("/iframe")) {
              reply = html(
                  "<!doctype html><title>safe-iframe</title><iframe src='" +
                  adult + "/frame'></iframe>");
            } else if (path == QLatin1String("/popup")) {
              reply = html(
                  "<!doctype html><title>safe-popup</title><a id=a "
                  "target=_blank href='" +
                  adult +
                  "/popup-landing'>x</"
                  "a><script>document.getElementById('a').click()</script>");
            } else if (path == QLatin1String("/download")) {
              reply = html(
                  "<!doctype html><title>safe-download</title><a id=a download "
                  "href='" +
                  adult +
                  "/file.bin'>x</"
                  "a><script>document.getElementById('a').click()</script>");
            } else {
              reply = html("<!doctype html><title>safe-fixture</title>safe");
            }
            socket->write(reply);
            socket->disconnectFromHost();
          });
    }
  });
  const QString adultHost =
      QStringLiteral("adult.") + QLatin1String(EgressFixture::kDomain);
  dalinira::core::AdultContentProtectionService::instance().addDomain(
      adultHost);
  rec.record(
      QStringLiteral("GECKO-ADULT-LIST-FIXTURE"), Expect::Pass,
      dalinira::core::AdultContentProtectionService::instance().isBlockedHost(
          adultHost),
      QStringLiteral("the fixture domain is on the blocklist"));
  BrowserServices services;
  services.profileService = &profileService;
  auto *window = new BrowserWindow(services);
  window->resize(1000, 700);
  window->show();
  const auto pause = [](int ms) {
    QElapsedTimer t;
    t.start();
    waitUntil([&] { return t.elapsed() >= ms; }, ms + 1000);
  };
  int serial = 0;
  // One run: returns whether the adult page was requested.
  const auto reach = [&](const QString &start, const QString &adultPath,
                         bool enabled, bool typed) {
    profileService.setAdultContentProtectionEnabled(enabled);
    const QString path = adultPath + QStringLiteral("?r=%1").arg(
                                         ++serial); // never a cached answer
    const int before = hits.size();
    if (typed)
      window->navigateFromUserInput(url("adult", path));
    else
      window->addNewTab(
          QUrl(url("safe", start + QStringLiteral("?r=%1").arg(serial))));
    const QString needle = adultHost + QLatin1Char(' ') + adultPath;
    waitUntil(
        [&] {
          for (int i = before; i < hits.size(); ++i)
            if (hits[i].startsWith(needle))
              return true;
          return false;
        },
        8000);
    pause(800);
    QStringList tabs;
    for (const auto &tab : window->allTabs())
      tabs << tab.url.toString();
    QStringList titles;
    for (int i = 0; i < window->tabCount(); ++i)
      if (auto *v = geckoView(window, i))
        titles << v->title();
    std::cout << "ADULT-RUN " << (enabled ? "on " : "off ")
              << adultPath.toStdString() << " hits="
              << hits.mid(before).join(QLatin1Char(',')).toStdString()
              << " titles=" << titles.join(QLatin1Char('|')).toStdString()
              << std::endl;
    for (int i = before; i < hits.size(); ++i)
      if (hits[i].startsWith(needle))
        return true;
    return false;
  };
  window->addNewTab(QUrl(url("safe", QStringLiteral("/home"))));
  CHECK(waitUntil(
      [&] {
        return hits.contains(QStringLiteral("safe.") +
                             QLatin1String(EgressFixture::kDomain) +
                             QStringLiteral(" /home"));
      },
      20000));
  struct Case {
    const char *id, *what, *start, *adultPath;
    bool typed;
    Expect expect;
  };
  const Case cases[] = {
      {"TYPED", "a typed adult URL is blocked", "", "/typed", true,
       Expect::Pass},
      {"LINK", "a link to an adult page is blocked", "/link", "/link-landing",
       false, Expect::KnownFail},
      {"REDIRECT", "a redirect to an adult page is blocked", "/redirect",
       "/redirect-landing", false, Expect::KnownFail},
      {"IFRAME", "an adult iframe is blocked", "/iframe", "/frame", false,
       Expect::KnownFail},
      {"POPUP", "an adult popup is blocked", "/popup", "/popup-landing", false,
       Expect::KnownFail},
      {"DOWNLOAD", "a download from an adult host is blocked", "/download",
       "/file.bin", false, Expect::KnownFail},
  };
  for (const Case &c : cases) {
    const bool on = reach(QLatin1String(c.start), QLatin1String(c.adultPath),
                          true, c.typed);
    const bool off = reach(QLatin1String(c.start), QLatin1String(c.adultPath),
                           false, c.typed);
    const QString id =
        QStringLiteral("GECKO-ADULT-%1").arg(QLatin1String(c.id));
    rec.record(
        id + QStringLiteral("-OFF-CONTROL"), Expect::Pass, off,
        QStringLiteral("off: the adult page is reached (positive control)"));
    if (!off)
      rec.untested(
          id, QLatin1String(c.what),
          QStringLiteral("the positive control did not reach the page"));
    else
      rec.record(id, c.expect, !on,
                 QStringLiteral("Gecko, on: %1").arg(QLatin1String(c.what)),
                 QStringLiteral("adult request %1 with protection on")
                     .arg(on ? "sent" : "not sent"));
  }
  QPointer<BrowserWindow> closing(window);
  HostExitWatch hostExit(session);
  window->close();
  CHECK(waitUntil([&] { return !closing || !closing->isVisible(); }, 15000));
  CHECK(waitUntil([&] { return !session->hostIsRunning(); }, 15000));
  if (closing)
    delete closing.data();
  if (const QString evidence =
          qEnvironmentVariable("DALINIRA_GECKO_EVIDENCE_ROOT");
      !evidence.isEmpty())
    QFile::copy(geckoData + QStringLiteral("/host-output.log"),
                evidence + QStringLiteral("/host-output.log"));
  CHECK(hostExit.clean());
  EngineBackend::shutdown();
  Q_UNUSED(gecko);
  return rec.finish();
}

// The Gecko page's keyboard after a late surface attach (the v10 X11 focus
// race): a fake presentation backend decides when the host's window is found,
// whether it is mapped, and whether the page holds the X keyboard. Each case
// starts a late attach again on the same surface (the page's window went
// away). The keyboard goes to the page once, only to a focused view of the
// active window, never twice, and never for a stale surface.
class FakePresentation : public GeckoPresentationBackend {
public:
  explicit FakePresentation(QObject *owner) : GeckoPresentationBackend(owner) {
    last = this;
  }
  static inline FakePresentation *last = nullptr;
  static inline bool available = false; // the host's window can be found
  static inline bool viewable = true;
  static inline int handoffs =
      0; // focusEmbedded calls that gave the page the keyboard
  static inline int attaches = 0;
  static inline bool pageHasKeyboard = false;
  static inline bool topLevelKeyboard =
      false; // the window's own top level has the keyboard
  static inline bool otherApplicationHasKeyboard =
      false; // the platform keyboard left the window
  static inline std::function<void()>
      onAttach; // runs inside the attach, before the surface continues
  bool isUsable(QString *) const override { return true; }
  QWidget *attach(qint64, const QString &, QWidget *parent,
                  QString *why) override {
    if (!available) {
      if (why)
        *why = QStringLiteral("not found yet");
      return nullptr;
    }
    attached_ = true;
    ++attaches;
    topLevel = parent->window();
    auto *container = new QWidget(parent);
    container_ = container;
    if (onAttach)
      onAttach();
    return container;
  }
  void forget() override { attached_ = false; }
  bool hasSurface() const override { return attached_; }
  bool ownsKeyboardFocus() const override { return pageHasKeyboard; }
  bool focusEmbedded() override {
    if (!attached_ || !viewable)
      return false;
    ++handoffs;
    pageHasKeyboard = true;
    topLevelKeyboard = false;
    return true;
  }
  // DaliNira's own return: the X11 embedder never reports it as lost.
  void focusQt(QWidget *) override {
    pageHasKeyboard = false;
    topLevelKeyboard = true;
  }
  bool topLevelHasKeyboard() const override {
    return attached_ && topLevelKeyboard;
  }
  bool keyboardInTopLevel() const override {
    return !otherApplicationHasKeyboard;
  }
  // The window manager's activation, handled by Qt (X11 v11): the keyboard
  // goes from the page to its own top level, and the embedder reports it.
  void reclaim() {
    pageHasKeyboard = false;
    topLevelKeyboard = true;
    report();
  }
  void report(QWidget *to = nullptr) {
    emit embeddedFocusReturnedToTopLevel(to ? to : topLevel.data());
  }
  // Qt finished mapping the page's native window (X11 MapNotify).
  void becameViewable() {
    viewable = true;
    emit embeddedViewable();
  }
  QPointer<QWidget> topLevel;
  bool keepBelowOverlay(QWidget *) override { return false; }
  void synchronizePresentation(QWidget *container) override {
    CHECK(container && container == container_ && container->isVisible());
    ++synchronizations;
    synchronizedParent = container->parentWidget();
  }
  int synchronizations = 0;
  int geometryRetries = 0;
  void retryGeometry() override { ++geometryRetries; }
  static inline int tabSwitchHolds = 0; // holdForTabSwitch calls
  void holdForTabSwitch() override { ++tabSwitchHolds; }
  void refuseGeometry() {
    emit embeddedGeometryRefused(QStringLiteral("fixture size fight"));
  }
  QPointer<QWidget> synchronizedParent;
  QPointer<QWidget> container_;
  QJsonObject inspect(QWidget *, QWidget *) const override {
    return {{QStringLiteral("insideQtTopLevel"), attached_}};
  }
  void gone() {
    attached_ = false;
    emit embeddedGone(QStringLiteral("test: the page's window went away"));
  }
  bool attached_ = false;
};

// The page as the real backends embed it: a native window in Qt's own window
// container, which goes away with forget().
class FakeWindowPresentation final : public FakePresentation {
public:
  using FakePresentation::FakePresentation;
  QWidget *attach(qint64 pid, const QString &title, QWidget *parent,
                  QString *why) override {
    if (!FakePresentation::attach(pid, title, parent, why)) return nullptr;
    delete container_;
    page = new QWindow;
    container_ = QWidget::createWindowContainer(page, parent);
    return container_;
  }
  void forget() override {
    FakePresentation::forget();
    delete page;
  }
  QPointer<QWindow> page;
};

// Closing DaliNira: the last window has let go of the page's container, the
// event loop has ended, and only then the page's window is reported gone.
// Nothing may be left for ~QApplication, which crashes on a container
// without its window.
int runCloseAfterPageGone(GeckoBackend *gecko, GeckoSession *session) {
  const auto containers = [] {
    int count = 0;
    for (const QWidget *widget : QApplication::allWidgets())
      count += widget->inherits("QWindowContainer");
    return count;
  };
  FakePresentation::available = true;
  auto top = std::make_unique<QWidget>();
  auto *layout = new QVBoxLayout(top.get());
  auto *view = qobject_cast<GeckoEngineView *>(gecko->createView(top.get()));
  CHECK(view);
  layout->addWidget(view);
  top->resize(800, 600);
  top->show();
  view->setEngineActive(true);
  CHECK(waitUntil([&] { return gecko->surface()->isPresenting(view); }));
  CHECK(containers() == 1);
  QPointer<QWidget> container = FakePresentation::last->container_;

  bool allowed = false;
  bool answered = true;
  CHECK(waitUntil([&] {
    // A page that just changed refuses the first close: asked again.
    if (!allowed && answered) {
      answered = false;
      gecko->requestShutdown(top.get(), [&](bool result) {
        answered = true;
        allowed = result;
      });
    }
    return allowed;
  }));
  CHECK(top->close());
  CHECK(container && !container->parentWidget());
  CHECK(gecko->shutdownHost(10000) && !session->hostIsRunning());

  FakePresentation::last->gone();  // no event loop runs after this
  top.reset();
  EngineBackend::shutdown();
  CHECK(!container && containers() == 0);
  std::cout << "PASS closing leaves no page container behind" << std::endl;
  return 0;
}

int runFocusHandoff(QApplication &app, GeckoBackend *gecko,
                    GeckoSession *session) {
  Q_UNUSED(app);
  CHECK(FakePresentation::last &&
        session->state() == GeckoSession::State::Ready);
  GeckoPresentationSurface *surface = gecko->surface();
  QWidget top;
  auto *layout = new QVBoxLayout(&top);
  auto *other = new QLineEdit(&top);
  layout->addWidget(other);
  auto *view = qobject_cast<GeckoEngineView *>(gecko->createView(&top));
  CHECK(view);
  layout->addWidget(view);
  top.resize(800, 600);
  top.show();
  top.activateWindow();
  CHECK(waitUntil([&] { return top.isActiveWindow(); }));
  QWidget elsewhere; // another window of the application
  elsewhere.resize(200, 100);
  const auto pump = [] {
    for (int i = 0; i < 20; ++i)
      QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
  };
  // A new late attach: the page's window went away; the view presents again
  // and the surface looks for the page while it is not found.
  const auto awaitingPage = [&] {
    FakePresentation::onAttach = nullptr;
    FakePresentation::available = false;
    FakePresentation::pageHasKeyboard = false;
    if (FakePresentation::last->attached_)
      FakePresentation::last->gone();
    pump();
    view->setEngineActive(true);
    pump();
    CHECK(!surface->isPresenting(view));
    FakePresentation::handoffs = 0;
    FakePresentation::attaches = 0;
  };
  const auto pageFound = [&] {
    FakePresentation::available = true;
    CHECK(waitUntil([&] { return surface->isPresenting(view); }, 5000));
    pump();
  };

  // 1. Focus before attach (v10): the view took Qt's focus while its page
  // was still being found; when it is found, the page gets the keyboard once.
  view->setEngineActive(true);
  awaitingPage();
  view->setFocus();
  CHECK(waitUntil([&] { return view->hasFocus(); }));
  pump();
  CHECK(FakePresentation::handoffs == 0); // nothing presented yet: refused
  pageFound();
  CHECK(FakePresentation::handoffs == 1 && FakePresentation::pageHasKeyboard);
  pump();
  CHECK(FakePresentation::handoffs == 1);
  std::cout
      << "PASS focus before a late attach: the page gets the keyboard once"
      << std::endl;

  // 2. Attach before focus: the attach hands nothing over; the view's own
  // focus-in does, once (no second hand-off from the attach).
  awaitingPage();
  other->setFocus();
  CHECK(waitUntil([&] { return other->hasFocus(); }));
  pageFound();
  CHECK(FakePresentation::handoffs == 0 && !FakePresentation::pageHasKeyboard);
  view->setFocus();
  CHECK(waitUntil([&] { return FakePresentation::handoffs == 1; }));
  pump();
  CHECK(FakePresentation::handoffs == 1 && FakePresentation::pageHasKeyboard);
  std::cout << "PASS attach before focus: no hand-off from the attach, one "
               "from the focus"
            << std::endl;

  // 3. Focus lost between the queued hand-off and its turn: none. (The
  // attach posts the focus change before the surface queues its hand-off;
  // posted events run in order.)
  awaitingPage();
  view->setFocus();
  CHECK(waitUntil([&] { return view->hasFocus(); }));
  FakePresentation::onAttach = [&] {
    QMetaObject::invokeMethod(
        other, [other] { other->setFocus(); }, Qt::QueuedConnection);
  };
  pageFound();
  CHECK(other->hasFocus() && FakePresentation::handoffs == 0 &&
        !FakePresentation::pageHasKeyboard);
  std::cout << "PASS focus lost before the queued hand-off: none" << std::endl;

  // 4. The window not active: no hand-off (never another window's keyboard);
  // once it is active again, the view's focus-in gives it, once.
  awaitingPage();
  view->setFocus();
  CHECK(waitUntil([&] { return view->hasFocus(); }));
  elsewhere.show();
  elsewhere.activateWindow();
  CHECK(waitUntil(
      [&] { return elsewhere.isActiveWindow() && !top.isActiveWindow(); }));
  pageFound();
  CHECK(FakePresentation::handoffs == 0 && !FakePresentation::pageHasKeyboard);
  top.activateWindow();
  CHECK(waitUntil([&] { return top.isActiveWindow() && view->hasFocus(); }));
  CHECK(waitUntil([&] { return FakePresentation::handoffs == 1; }));
  pump();
  CHECK(FakePresentation::handoffs == 1);
  elsewhere.hide();
  std::cout << "PASS window not active: no hand-off; once active again, one"
            << std::endl;

  // 5. A stale surface: the page's window goes away before the queued turn.
  awaitingPage();
  view->setFocus();
  CHECK(waitUntil([&] { return view->hasFocus(); }));
  FakePresentation::onAttach = [&] {
    QMetaObject::invokeMethod(
        FakePresentation::last, [] { FakePresentation::last->gone(); },
        Qt::QueuedConnection);
  };
  FakePresentation::available = true;
  CHECK(waitUntil(
      [&] {
        return FakePresentation::attaches == 1 &&
               !FakePresentation::last->attached_;
      },
      5000));
  pump();
  CHECK(FakePresentation::handoffs == 0 && !surface->isPresenting(view));
  std::cout << "PASS a surface gone before its queued hand-off: none"
            << std::endl;

  // 6. The page holds the keyboard already: no second hand-off.
  awaitingPage();
  view->setFocus();
  CHECK(waitUntil([&] { return view->hasFocus(); }));
  FakePresentation::onAttach = [] { FakePresentation::pageHasKeyboard = true; };
  pageFound();
  CHECK(FakePresentation::handoffs == 0 && FakePresentation::pageHasKeyboard);
  std::cout << "PASS the page already holds the keyboard: no duplicate hand-off"
            << std::endl;

  // Keyboard recovery (X11 v11): the page lost the keyboard to its own top
  // level, not at DaliNira's request, while the view kept Qt's focus.
  FakePresentation::onAttach = nullptr;
  const auto recovery = [&] {
    return surface->inspect().value("keyboardRecovery").toObject();
  };
  const auto last = [&] { return recovery().value("last").toString(); };
  // The page has the keyboard after a Qt focus change to its view.
  const auto pageFocused = [&] {
    top.activateWindow();
    CHECK(waitUntil([&] { return top.isActiveWindow(); }));
    other->setFocus();
    CHECK(waitUntil([&] {
      return other->hasFocus() && !FakePresentation::pageHasKeyboard;
    }));
    view->setFocus();
    CHECK(waitUntil(
        [&] { return view->hasFocus() && FakePresentation::pageHasKeyboard; }));
    pump();
    FakePresentation::handoffs = 0;
  };
  const auto before = [](auto change) {
    QMetaObject::invokeMethod(qApp, change, Qt::QueuedConnection);
  };
  auto *fake = FakePresentation::last;

  // 7. Lost to the same window's top level: recovered once.
  pageFocused();
  int recovered = recovery().value("recovered").toInt();
  fake->reclaim();
  CHECK(!FakePresentation::pageHasKeyboard &&
        FakePresentation::handoffs == 0); // one turn later, not now
  pump();
  CHECK(FakePresentation::handoffs == 1 && FakePresentation::pageHasKeyboard &&
        view->hasFocus() && last() == "done" &&
        recovery().value("recovered").toInt() == recovered + 1);
  std::cout << "PASS the page's keyboard lost to its own top level comes back "
               "once, a turn later"
            << std::endl;

  // 8. Taken back again with no focus change: not recovered again (no
  // oscillation), recorded; a real focus change makes recovery possible again.
  const int declined = recovery().value("declinedRepeated").toInt();
  fake->reclaim();
  pump();
  fake->reclaim();
  pump();
  CHECK(FakePresentation::handoffs == 1 && !FakePresentation::pageHasKeyboard &&
        FakePresentation::topLevelKeyboard &&
        recovery().value("declinedRepeated").toInt() == declined + 2 &&
        !recovery().value("available").toBool());
  pageFocused();
  fake->reclaim();
  pump();
  CHECK(FakePresentation::handoffs == 1 && FakePresentation::pageHasKeyboard &&
        last() == "done");
  std::cout << "PASS taken back again: no second recovery, recorded; a new "
               "focus change allows one again"
            << std::endl;

  // 9. Duplicate reports in one turn: one recovery.
  pageFocused();
  fake->reclaim();
  fake->report();
  fake->report();
  pump();
  CHECK(FakePresentation::handoffs == 1 && FakePresentation::pageHasKeyboard);
  std::cout << "PASS duplicate reports: one recovery" << std::endl;

  // 10. Another window's top level (the report and its destination must be
  // this window's): none.
  pageFocused();
  FakePresentation::pageHasKeyboard = false;
  FakePresentation::topLevelKeyboard = true;
  fake->report(&elsewhere);
  pump();
  CHECK(FakePresentation::handoffs == 0 &&
        last() == "not queued: another window");
  std::cout << "PASS lost to another window's top level: no recovery"
            << std::endl;

  // 11. Legitimate focus owners: the address bar (before the report, or
  // between the report and its turn), a menu, a dialog: none.
  pageFocused();
  other->setFocus(); // DaliNira returns the keyboard to Qt
  CHECK(waitUntil([&] { return other->hasFocus(); }) &&
        !FakePresentation::pageHasKeyboard);
  fake->report();
  pump();
  CHECK(FakePresentation::handoffs == 0 && other->hasFocus() &&
        last() == "not queued: view not focused");
  pageFocused();
  before([other] { other->setFocus(); });
  fake->reclaim();
  pump();
  CHECK(FakePresentation::handoffs == 0 && other->hasFocus() &&
        last().startsWith("skipped"));
  pageFocused();
  QMenu menu(&top);
  menu.addAction(QStringLiteral("Menu"));
  menu.popup(top.mapToGlobal(QPoint(10, 10)));
  CHECK(waitUntil([&] { return QApplication::activePopupWidget() == &menu; }));
  FakePresentation::pageHasKeyboard = false;
  FakePresentation::topLevelKeyboard = true;
  fake->report();
  pump();
  CHECK(FakePresentation::handoffs == 0 && !FakePresentation::pageHasKeyboard);
  menu.close();
  CHECK(waitUntil([&] { return !QApplication::activePopupWidget(); }));
  pageFocused();
  QDialog dialog(&top);
  dialog.resize(200, 100);
  dialog.setModal(true);
  dialog.show();
  dialog.activateWindow();
  CHECK(waitUntil([&] { return dialog.isActiveWindow(); }));
  FakePresentation::pageHasKeyboard = false;
  FakePresentation::topLevelKeyboard = true;
  fake->report();
  pump();
  CHECK(FakePresentation::handoffs == 0 && !FakePresentation::pageHasKeyboard);
  dialog.close();
  std::cout
      << "PASS the address bar, a menu or a dialog has the focus: no recovery"
      << std::endl;

  // 12. Another window or application: the window was deactivated, or the
  // keyboard left the window between the report and its turn: none.
  pageFocused();
  elsewhere.show();
  elsewhere.activateWindow();
  CHECK(waitUntil(
      [&] { return elsewhere.isActiveWindow() && !top.isActiveWindow(); }));
  FakePresentation::handoffs = 0;
  FakePresentation::pageHasKeyboard = false;
  FakePresentation::topLevelKeyboard = true;
  fake->report();
  pump();
  CHECK(FakePresentation::handoffs == 0 && !FakePresentation::pageHasKeyboard);
  elsewhere.hide();
  pageFocused();
  before([] {
    FakePresentation::topLevelKeyboard = false;
  }); // another application took it
  fake->reclaim();
  pump();
  CHECK(FakePresentation::handoffs == 0 && !FakePresentation::pageHasKeyboard &&
        last() == "skipped: the keyboard left the window");
  std::cout
      << "PASS another window or application has the keyboard: no recovery"
      << std::endl;

  // 13. Another tab between the report and its turn: none.
  auto *second = qobject_cast<GeckoEngineView *>(gecko->createView(&top));
  CHECK(second);
  layout->addWidget(second);
  second->show();
  pageFocused();
  before([view, second] {
    view->setEngineActive(false);
    second->setEngineActive(true);
  });
  fake->reclaim();
  pump();
  CHECK(FakePresentation::handoffs == 0 && last() == "skipped: another view");
  second->setEngineActive(false);
  surface->release(second);
  delete second;
  view->setEngineActive(true);
  pump();
  CHECK(surface->isPresenting(view));
  std::cout << "PASS another tab before the recovery's turn: none" << std::endl;

  // First presentation can be unmapped by the pending stack/sidebar layout.
  // Recover the selected page next turn without a tab round-trip or focus.
  pageFocused();
  const int syncBefore = fake->synchronizations;
  const int handoffsBefore = FakePresentation::handoffs;
  fake->container_->hide();
  CHECK(waitUntil([&] {
    return fake->container_->isVisible() && fake->synchronizations > syncBefore;
  }));
  CHECK(surface->isPresenting(view) && fake->synchronizedParent == view &&
        FakePresentation::handoffs == handoffsBefore);
  std::cout << "PASS first presentation hidden by pending layout is restored "
               "without switching or focus"
            << std::endl;

  // A pending completion must resolve the current selection, never the tab
  // that scheduled it. A hidden window must remain hidden.
  auto *replacement = qobject_cast<GeckoEngineView *>(gecko->createView(&top));
  CHECK(replacement);
  layout->addWidget(replacement);
  replacement->show();
  surface->present(view);
  view->setEngineActive(false);
  replacement->setEngineActive(true);
  fake->container_->hide();
  pump();
  CHECK(surface->isPresenting(replacement) && fake->container_->isVisible() &&
        fake->synchronizedParent == replacement);
  surface->present(replacement);
  const int hiddenSyncBefore = fake->synchronizations;
  top.hide();
  pump();
  CHECK(!fake->container_->isVisible() &&
        fake->synchronizations == hiddenSyncBefore);
  top.show();
  pump();
  CHECK(fake->container_->isVisible());
  QApplication::setActiveWindow(
      &top); // restore the offscreen fixture's activation after hide/show
  replacement->setEngineActive(false);
  surface->release(replacement);
  delete replacement;
  view->setEngineActive(true);
  pump();
  std::cout << "PASS pending presentation follows the selected tab and never "
               "reveals a hidden window"
            << std::endl;

  // 14. A stale surface: the page's window went away before the turn: none.
  pageFocused();
  before([fake] { fake->gone(); });
  fake->reclaim();
  pump();
  CHECK(FakePresentation::handoffs == 0 && !surface->isPresenting(view));
  std::cout << "PASS a surface gone before the recovery's turn: none"
            << std::endl;

  // A bound surface can outlive readiness. No native presentation/focus or
  // activate_tab request may run while the session is starting/stopping.
  awaitingPage();
  pageFound();
  view->setFocus();
  for (auto state :
       {GeckoSession::State::Starting, GeckoSession::State::Stopping}) {
    view->setEngineActive(false);
    pump();
    int premature = 0;
    const auto refused = QObject::connect(
        session, &GeckoSession::requestFinished, &top,
        [&](const QString &, const QString &, const QJsonObject &result) {
          if (result.value("code") == QLatin1String("session-not-ready"))
            ++premature;
        });
    GeckoSessionTestAccess::state(session, state);
    CHECK(!session->cancelStartup()); // observed documents never use startup
                                      // cancellation
    FakePresentation::handoffs = 0;
    view->setEngineActive(true);
    surface->present(view);
    surface->focusPage(view);
    pump();
    CHECK(premature == 0 && FakePresentation::handoffs == 0);
    QObject::disconnect(refused);
    GeckoSessionTestAccess::state(session, GeckoSession::State::Ready);
    view->setEngineActive(false);
    view->setEngineActive(true);
    pump();
  }
  std::cout << "PASS readiness revocation: no premature activation, mapping or "
               "keyboard handoff"
            << std::endl;

  // Late-viewable page window (restored start, product order): the view has
  // Qt's focus before Qt has mapped the page's native window, so the
  // hand-off is refused and kept pending (inspect().pendingPageFocus).
  const auto pendingFocus = [&] {
    return surface->inspect()
        .value(QStringLiteral("pendingPageFocus"))
        .toBool();
  };
  const auto lateViewable = [&] {
    awaitingPage();
    FakePresentation::viewable = false;
    top.activateWindow();
    CHECK(waitUntil([&] { return top.isActiveWindow(); }));
    view->setFocus();
    CHECK(waitUntil([&] { return view->hasFocus(); }));
    pageFound();
    pump();
    CHECK(FakePresentation::handoffs == 0 &&
          !FakePresentation::pageHasKeyboard && pendingFocus());
    return 0;
  };

  // 15. Completed exactly once, on the backend's viewable report.
  CHECK(lateViewable() == 0);
  FakePresentation::last->becameViewable();
  pump();
  CHECK(FakePresentation::handoffs == 1 && FakePresentation::pageHasKeyboard &&
        !pendingFocus());
  FakePresentation::last->becameViewable(); // a later re-map: nothing pending
  pump();
  CHECK(FakePresentation::handoffs == 1);
  std::cout << "PASS late-viewable page window: the pending hand-off completes "
               "exactly once"
            << std::endl;

  // 16. Focus away (address bar) and back before the window is viewable: the
  // stale request is cancelled on the way away; only the fresh request from
  // the view's new focus-in completes, once.
  CHECK(lateViewable() == 0);
  other->setFocus();
  CHECK(waitUntil([&] { return other->hasFocus(); }));
  CHECK(!pendingFocus());
  view->setFocus();
  CHECK(waitUntil([&] { return view->hasFocus(); }));
  pump();
  CHECK(pendingFocus()); // the fresh request
  FakePresentation::last->becameViewable();
  pump();
  CHECK(FakePresentation::handoffs == 1 && FakePresentation::pageHasKeyboard);
  std::cout << "PASS focus away and back: the stale request is cancelled, the "
               "fresh one completes once"
            << std::endl;

  // 17. A menu opens and closes before the window is viewable (Qt's focus
  // widget never changes): the request is dropped, never completed later.
  CHECK(lateViewable() == 0);
  {
    QMenu popupMenu(&top);
    popupMenu.addAction(QStringLiteral("Menu"));
    popupMenu.popup(top.mapToGlobal(QPoint(10, 10)));
    CHECK(waitUntil(
        [&] { return QApplication::activePopupWidget() == &popupMenu; }));
    CHECK(!pendingFocus());
    FakePresentation::last->becameViewable(); // viewable while the menu is open
    pump();
    CHECK(FakePresentation::handoffs == 0);
    popupMenu.close();
    CHECK(waitUntil([&] { return !QApplication::activePopupWidget(); }));
  }
  // Closing the menu gives the view Qt's focus-in again: that is a fresh
  // request (the window is viewable by now), completed once by itself.
  pump();
  CHECK(view->hasFocus() && FakePresentation::handoffs <= 1 && !pendingFocus());
  const int afterMenu = FakePresentation::handoffs;
  FakePresentation::last->becameViewable(); // nothing stale is left to complete
  pump();
  CHECK(FakePresentation::handoffs == afterMenu);
  std::cout << "PASS a menu opened before the window became viewable: the "
               "request is dropped (none while open)"
            << std::endl;

  // 18. A modal dialog opens before the window is viewable: no hand-off.
  CHECK(lateViewable() == 0);
  {
    QDialog modal(&top);
    modal.resize(200, 100);
    modal.setModal(true);
    modal.show();
    modal.activateWindow();
    CHECK(waitUntil([&] { return modal.isActiveWindow(); }));
    CHECK(!pendingFocus());
    FakePresentation::last->becameViewable();
    pump();
    CHECK(FakePresentation::handoffs == 0 &&
          !FakePresentation::pageHasKeyboard);
    modal.close();
  }
  std::cout << "PASS a modal dialog opened before the window became viewable: "
               "no hand-off"
            << std::endl;

  // 19. Another top-level window of the application becomes active: none.
  CHECK(lateViewable() == 0);
  elsewhere.show();
  elsewhere.activateWindow();
  CHECK(waitUntil(
      [&] { return elsewhere.isActiveWindow() && !top.isActiveWindow(); }));
  CHECK(!pendingFocus());
  FakePresentation::last->becameViewable();
  pump();
  CHECK(FakePresentation::handoffs == 0 && !FakePresentation::pageHasKeyboard);
  elsewhere.hide();
  top.activateWindow();
  CHECK(waitUntil([&] { return top.isActiveWindow(); }));
  std::cout << "PASS another window of the application active: no hand-off"
            << std::endl;

  // 20. The application becomes inactive (another application): the request
  // is dropped; and another application holding the platform keyboard while
  // Qt has not yet noticed it blocks a completion too.
  CHECK(lateViewable() == 0);
  emit qApp->applicationStateChanged(Qt::ApplicationInactive);
  CHECK(!pendingFocus());
  FakePresentation::last->becameViewable();
  pump();
  CHECK(FakePresentation::handoffs == 0);
  CHECK(lateViewable() == 0);
  FakePresentation::otherApplicationHasKeyboard = true;
  FakePresentation::last->becameViewable();
  pump();
  CHECK(FakePresentation::handoffs == 0 && !FakePresentation::pageHasKeyboard);
  FakePresentation::otherApplicationHasKeyboard = false;
  std::cout << "PASS application inactive / another application's keyboard: no "
               "hand-off"
            << std::endl;

  // 21. Two surfaces: one surface's viewable report never completes the
  // other's pending request.
  CHECK(lateViewable() == 0);
  {
    FakePresentation *first = FakePresentation::last;
    GeckoPresentationSurface secondSurface(session);
    FakePresentation *second = FakePresentation::last;
    FakePresentation::last = first;
    CHECK(second && second != first);
    second->becameViewable();
    pump();
    CHECK(FakePresentation::handoffs == 0 && pendingFocus());
    first->becameViewable();
    pump();
    CHECK(FakePresentation::handoffs == 1);
  }
  std::cout << "PASS another surface's viewable report: the request stays with "
               "its own surface"
            << std::endl;

  // 22. embedded-display-v1: the hand-off waits for Gecko's present_window
  // acknowledgement. Rejected first: explicit, visible failure, no page, no
  // keyboard; the next presentation attempt retries, and its acknowledgement
  // completes the pending hand-off (no viewable report needed).
  GeckoSessionTestAccess::embeddedDisplay(session, true,
                                          {QStringLiteral("rejected")});
  FakePresentation::viewable = true;
  awaitingPage();
  view->setFocus();
  CHECK(waitUntil([&] { return view->hasFocus(); }));
  pageFound();
  CHECK(waitUntil([&] { return surface->presentationFailed(); }));
  pump();
  CHECK(FakePresentation::handoffs == 0 && !pendingFocus() &&
        surface->status().contains(QStringLiteral("could not be shown")));
  GeckoSessionTestAccess::embeddedDisplay(session, true,
                                          {QStringLiteral("completed")});
  view->setEngineActive(false);
  pump();
  view->setEngineActive(true);
  CHECK(waitUntil([&] {
    return surface->inspect().value(QStringLiteral("displayShown")).toBool();
  }));
  pump();
  CHECK(!surface->presentationFailed() && surface->status().isEmpty());
  CHECK(FakePresentation::handoffs == 1 && FakePresentation::pageHasKeyboard);
  GeckoSessionTestAccess::embeddedDisplay(session, false, {});
  std::cout
      << "PASS present_window rejected: visible failure, retried on the next "
         "presentation; its acknowledgement hands the keyboard over once"
      << std::endl;

  // Geometry refusal and controller retry must reset the backend episode as
  // well as the status; a persistent client is reported again, never silent.
  auto *geometryBackend = FakePresentation::last;
  const int retries = geometryBackend->geometryRetries;
  geometryBackend->refuseGeometry();
  CHECK(surface->presentationFailed() &&
        surface->status().contains(QStringLiteral("could not keep its size")));
  CHECK(surface->present(view));
  CHECK(geometryBackend->geometryRetries == retries + 1 &&
        !surface->presentationFailed());
  geometryBackend->refuseGeometry();
  CHECK(surface->presentationFailed() && !surface->status().isEmpty());
  CHECK(surface->present(view));
  CHECK(geometryBackend->geometryRetries == retries + 2);
  std::cout << "PASS geometry retry resets the backend episode; repeated "
               "refusal remains visible"
            << std::endl;

  // Closing an internal page (Ses Efektleri) shows a Gecko tab that is not
  // the host's active tab: the shared page surface still holds the last
  // presented tab's frame (YouTube), so the backend must hold it back before
  // the surface is shown, not only once activate_tab is sent.
  auto *neighbour = qobject_cast<GeckoEngineView *>(gecko->createView(&top));
  CHECK(neighbour);
  layout->addWidget(neighbour);
  const auto hostActive = [&] {
    return session->supportsMultiWindow()
               ? session->activeTabId(surface->hostWindowId().isEmpty()
                                          ? session->primaryWindowId()
                                          : surface->hostWindowId())
               : session->activeTabId();
  };
  neighbour->hide();
  view->show();
  view->setEngineActive(true);
  CHECK(waitUntil([&] {
    return !view->sessionTabId().isEmpty() && hostActive() == view->sessionTabId();
  }));
  pump();
  view->setEngineActive(false);  // an internal page is the current tab
  view->hide();
  pump();
  CHECK(waitUntil([&] { return !neighbour->sessionTabId().isEmpty(); }));
  pump();
  CHECK(hostActive() != neighbour->sessionTabId());
  const int holdsBefore = FakePresentation::tabSwitchHolds;
  neighbour->show();
  neighbour->setEngineActive(true);  // the internal tab closed; its neighbour shows
  CHECK(FakePresentation::tabSwitchHolds == holdsBefore + 1);
  CHECK(waitUntil([&] { return hostActive() == neighbour->sessionTabId(); }));
  pump();
  const int holdsAfterSwitch = FakePresentation::tabSwitchHolds;
  CHECK(surface->present(neighbour));  // the host's active tab again: nothing held
  CHECK(FakePresentation::tabSwitchHolds == holdsAfterSwitch);
  std::cout << "PASS a tab shown after an internal page holds the previous "
               "tab's frame before the surface is shown"
            << std::endl;
  neighbour->setEngineActive(false);
  surface->release(neighbour);
  delete neighbour;

  FakePresentation::onAttach = nullptr;
  surface->release(view);
  delete view;
  const bool stopped = gecko->shutdownHost(10000);
  CHECK(stopped);
  EngineBackend::shutdown();
  std::cout << "=== ALL GECKO FOCUS HANDOFF TESTS PASSED ===" << std::endl;
  return 0;
}

// M3-B8 Phase 1e: Gecko tabs in DaliNira's own tab drag gestures, driven
// through the real TabDragController (press, moves, release, Escape) and the
// delegates main.cpp installs, on real BrowserWindows and the real host,
// headless. The gesture carries a stand-in; the live tab stays in its window
// until the drop, then moves once, confirmed by the host. Reorder, detach,
// reattach, drop home, cancel, refused and failed drops, repeated drags and
// lifecycle races never duplicate, lose or silently close a tab.
int runRealDrag(QApplication &app, GeckoBackend *gecko, GeckoSession *session,
                BrowserProfileService &profileService) {
  using dalinira::desktop_tabs::DragState;
  using dalinira::desktop_tabs::TabDragController;
  using dalinira::desktop_tabs::TabStripWidget;
  CHECK(session->supportsTabMove());
  QTcpServer pages;
  CHECK(pages.listen(QHostAddress::LocalHost, 0));
  const QString origin =
      QStringLiteral("http://127.0.0.1:%1").arg(pages.serverPort());
  const QString otherOrigin =
      QStringLiteral("http://localhost:%1").arg(pages.serverPort());
  QObject::connect(&pages, &QTcpServer::newConnection, &app, [&] {
    while (QTcpSocket *socket = pages.nextPendingConnection()) {
      QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket] {
        const QUrl url(
            QString::fromLatin1(socket->readAll().split(' ').value(1)));
        const QByteArray name = QUrlQuery(url)
                                    .queryItemValue(QStringLiteral("name"))
                                    .toHtmlEscaped()
                                    .toUtf8();
        QByteArray body = "<!doctype html><meta charset=utf-8><title>" + name +
                          "</title><h1>" + name + "</h1>";
        if (url.path() == QLatin1String("/live"))
          body =
              "<!doctype html><meta charset=utf-8><title>live</title><script>"
              "const "
              "tok=Math.random().toString(36).slice(2,8);document.title='"
              "live:" +
              name + ":'+tok</script>";
        if (url.path() == QLatin1String("/dirty"))
          body += "<script>addEventListener('beforeunload',e=>{e."
                  "preventDefault();e.returnValue=''})</script>";
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html; "
                      "charset=utf-8\r\nConnection: close\r\nContent-Length: " +
                      QByteArray::number(body.size()) + "\r\n\r\n" + body);
        socket->disconnectFromHost();
      });
      QObject::connect(socket, &QTcpSocket::disconnected, socket,
                       &QObject::deleteLater);
    }
  });
  auto *blocker = profileService.siteProtection();
  CHECK(blocker);
  blocker->settings()->setHttpsByDefault(false);
  bool discard = false;
  int asked = 0;
  gecko->setDiscardConfirmation([&](QWidget *, const QString &) {
    ++asked;
    return discard;
  });
  int moves = 0;
  QObject::connect(session, &GeckoSession::viewMoved, &app, [&] { ++moves; });
  const auto result = [&](GeckoRequest *request) {
    CHECK(request && waitUntil([&] { return request->isFinished(); }, 30000));
    CHECK(request->status() == QStringLiteral("completed"));
    return request->result();
  };
  const auto pump = [] {
    for (int i = 0; i < 10; ++i)
      QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
  };
  TabManager tabManager(&app);
  tabManager.performanceManager()->setPolicyMode(
      dalinira::PerformancePolicyMode::Off);
  BrowserServices services;
  services.profileService = &profileService;
  services.tabManager = &tabManager;
  BrowserWindow::installTabDragDelegates();
  TabDragController &drag = TabDragController::instance();
  const auto host = [&](GeckoEngineView *view) {
    return session->view(view->hostTabId());
  };
  const auto open = [&](BrowserWindow *window, const QString &url) {
    GeckoEngineView *view = geckoView(window, window->addNewTab(QUrl(url)));
    CHECK(view && waitUntil(
                      [&] {
                        return host(view) && host(view)->url() == QUrl(url) &&
                               !view->isLoading() &&
                               !host(view)->documentId().isEmpty();
                      },
                      30000));
    return view;
  };
  const auto settledIn = [&](GeckoEngineView *view, BrowserWindow *window) {
    return window->indexOfEngineView(view) >= 0 && view->window() == window &&
           host(view) &&
           host(view)->windowId() == gecko->hostWindowFor(window) &&
           !window->hasPendingTabTransfer();
  };
  const auto proxies = [](BrowserWindow *window) {
    int n = 0;
    for (int i = 0; i < window->tabCount(); ++i)
      n += window->tabInfo(i).isTransferProxy ? 1 : 0;
    return n;
  };
  const auto makeWindow = [&](const QPoint &at) {
    auto *window = BrowserWindow::createWindow(services);
    window->setGeometry(QRect(at, QSize(900, 600)));
    window->show();
    pump();
    return window;
  };
  // The gesture, as the tab strip reports it to the controller.
  const auto press = [&](BrowserWindow *window, int index) {
    TabStripWidget *strip = window->tabStrip();
    CHECK(strip && index >= 0 && index < strip->count());
    const QRect rect = strip->tabRect(index);
    const QPoint offset(rect.width() / 2, rect.height() / 2);
    const QPoint global = strip->mapToGlobal(rect.topLeft() + offset);
    drag.handleMousePress(window, strip, index, global, offset,
                          window->mapFromGlobal(global));
    CHECK(drag.isActive() && drag.state() == DragState::Pressed);
    drag.handleMouseMove(global + QPoint(20, 2));
    pump();
    CHECK(drag.state() == DragState::DraggingInStrip);
    return global;
  };
  const auto detachPoint = [&](BrowserWindow *window, const QPoint &from) {
    TabStripWidget *strip = window->tabStrip();
    const int y = strip->height() +
                  strip->layoutModel().metrics().verticalDetachThreshold + 40;
    return strip->mapToGlobal(QPoint(strip->mapFromGlobal(from).x(), y));
  };
  const auto stripPoint = [&](BrowserWindow *window, int x) {
    TabStripWidget *strip = window->tabStrip();
    return strip->mapToGlobal(QPoint(x, strip->height() / 2));
  };
  const auto move = [&](const QPoint &to) {
    drag.handleMouseMove(to);
    pump();
  };
  const auto release = [&](const QPoint &at) {
    drag.handleMouseRelease(at);
    pump();
    CHECK(!drag.isActive());
  };
  const auto shell = [&]() {
    return qobject_cast<BrowserWindow *>(drag.session().currentWindow());
  };
  // Closed: a drag's capture shell is closed, not deleted (as for every
  // engine).
  const auto gone = [&](const QPointer<BrowserWindow> &window) {
    return !window ||
           (!window->isVisible() && !window->hasPendingTabTransfer());
  };

  BrowserWindow *a = makeWindow(QPoint(0, 0));
  BrowserWindow *b = makeWindow(QPoint(1000, 0));
  GeckoEngineView *g1 = open(a, origin + QStringLiteral("/live?name=one"));
  GeckoEngineView *g2 = open(a, otherOrigin + QStringLiteral("/page?name=Two"));
  GeckoEngineView *g3 = open(a, origin + QStringLiteral("/page?name=Three"));
  open(b, otherOrigin + QStringLiteral("/page?name=Bee"));
  const QString token = g1->title();
  const QString g1Document = host(g1)->documentId();
  const qint64 g1Pid = g1->contentProcessId();
  CHECK(a->tabCount() == 3 && b->tabCount() == 1 &&
        a->canDragTabToAnotherWindow(a->tabInfo(0).id));
  std::cout << "PASS fixture: two windows, Gecko tabs, the real drag "
               "controller and DaliNira's delegates"
            << std::endl;

  // 0. The v9 X11 sequence, deterministically: a window with [Alpha, Beta];
  // Beta dragged out to a new window, then that window's only tab dragged
  // back onto the first strip along v9's path (x = 60, then 50). The drop
  // position decides the index: Beta becomes the first tab, so selecting
  // index 0 selects Beta (the v9 test's assumption was Alpha). Selecting
  // Alpha by its view makes the host select Alpha in its window.
  {
    BrowserWindow *w = makeWindow(QPoint(0, 700));
    GeckoEngineView *alpha =
        open(w, origin + QStringLiteral("/page?name=Alpha"));
    GeckoEngineView *beta =
        open(w, otherOrigin + QStringLiteral("/page?name=Beta"));
    CHECK(w->indexOfEngineView(alpha) == 0 && w->indexOfEngineView(beta) == 1);
    const QString betaDocument = host(beta)->documentId();
    const QPoint start = press(w, 1);
    move(detachPoint(w, start));
    QPointer<BrowserWindow> out(shell());
    const QPoint drop = detachPoint(w, start) + QPoint(160, 120);
    move(drop);
    release(drop);
    CHECK(waitUntil([&] { return out && settledIn(beta, out); }, 20000) &&
          w->tabCount() == 1);
    const QPoint back = press(out, 0);
    move(detachPoint(out, back));
    move(stripPoint(w, 60));
    move(stripPoint(w, 50));
    CHECK(drag.state() == DragState::DraggingInTargetStrip);
    release(stripPoint(w, 50));
    CHECK(waitUntil([&] { return settledIn(beta, w); }, 20000) &&
          host(beta)->documentId() == betaDocument);
    CHECK(w->indexOfEngineView(beta) == 0 && w->indexOfEngineView(alpha) == 1);
    const QString windowId = gecko->hostWindowFor(w);
    w->switchTab(0);
    CHECK(waitUntil([&] {
      return w->currentEngineView() == beta &&
             session->activeTabId(windowId) == beta->hostTabId() &&
             beta->isHostSelectionConfirmed();
    }));
    w->switchTab(w->indexOfEngineView(alpha));
    CHECK(waitUntil([&] {
      return w->currentEngineView() == alpha &&
             session->activeTabId(windowId) == alpha->hostTabId() &&
             alpha->isHostSelectionConfirmed();
    }));
    std::cout << "PASS the v9 sequence: a drop at the strip's left edge makes "
                 "Beta the first tab; Alpha, selected by its view, "
                 "is selected in the host"
              << std::endl;
    QPointer<BrowserWindow> done(w);
    w->close();
    CHECK(waitUntil([&] { return gone(done); }, 20000));
  }

  // 1. Reorder in the strip: local, synchronous, no move in the host.
  {
    const int before = moves;
    const QPoint start = press(a, 2);
    move(stripPoint(a, 10));
    release(stripPoint(a, 10));
    CHECK(a->indexOfEngineView(g3) == 0 && a->indexOfEngineView(g1) == 1 &&
          a->indexOfEngineView(g2) == 2);
    CHECK(settledIn(g3, a) && moves == before && proxies(a) == 0);
    Q_UNUSED(start);
    std::cout << "PASS reorder in the strip: the same live tabs, no host move"
              << std::endl;
  }

  // 2. Detach into a new window: a stand-in follows the gesture; the live
  // tab moves on the drop, confirmed by the host, into that window.
  BrowserWindow *c = nullptr;
  {
    const int index = a->indexOfEngineView(g1);
    const uint64_t g1Id = a->tabInfo(index).id;
    a->grantTabSessionPermission(g1Id, origin, QStringLiteral("notifications"));
    const QUuid record = a->tabInfo(index).uuid;
    const QPoint start = press(a, index);
    move(detachPoint(a, start));
    CHECK(drag.state() == DragState::DraggingDetachedWindow ||
          drag.state() == DragState::SearchingAttachTarget);
    c = shell();
    CHECK(c && c != a && c->tabCount() == 1 && proxies(c) == 1);
    // The live tab has not moved yet: it is still in its window, whole.
    CHECK(settledIn(g1, a) && a->tabCount() == 3 &&
          host(g1)->documentId() == g1Document);
    const QPoint drop = detachPoint(a, start) + QPoint(300, 200);
    move(drop);
    release(drop);
    CHECK(waitUntil([&] { return settledIn(g1, c); }, 20000));
    CHECK(c->tabCount() == 1 && geckoView(c, 0) == g1 && proxies(c) == 0 &&
          a->tabCount() == 2 && a->indexOfEngineView(g1) < 0);
    CHECK(host(g1)->documentId() == g1Document &&
          g1->contentProcessId() == g1Pid && g1->title() == token);
    CHECK(!c->property("daliniraDragCaptureShell").toBool() &&
          gecko->surfaceFor(g1)->hostWindowId() == gecko->hostWindowFor(c));
    // The tab's native state came with it: visit permission, blocker
    // statistics, its tab manager record (the same identity), one New Tab
    // controller.
    CHECK(c->hasTabSessionPermission(g1Id, origin,
                                     QStringLiteral("notifications")) &&
          !a->hasTabSessionPermission(g1Id, origin,
                                      QStringLiteral("notifications")));
    CHECK(c->tabInfo(0).uuid == record && tabManager.record(record) &&
          tabManager.record(record)->ownerWindow == c);
    CHECK(g1->findChildren<GeckoNewTabController *>(QString(),
                                                    Qt::FindDirectChildrenOnly)
              .size() == 1);
    std::cout << "PASS detach by drag: a stand-in follows the gesture, the "
                 "same live tab moves on the drop"
              << std::endl;
  }

  // 3. Reattach by drag into an existing window. The tab is c's only tab, so
  // the gesture drags c itself, which steps aside while the stand-in is in b.
  {
    const int bTabs = b->tabCount();
    const QPoint start = press(c, 0);
    move(detachPoint(c, start));
    // The window itself is dragged (detached, searching for a target).
    CHECK((drag.state() == DragState::DraggingDetachedWindow ||
           drag.state() == DragState::SearchingAttachTarget) &&
          drag.session().isMovingLastTab());
    move(stripPoint(b, 40));
    CHECK(drag.state() == DragState::DraggingInTargetStrip && proxies(b) == 1 &&
          b->tabCount() == bTabs + 1);
    CHECK(settledIn(g1, c) && !c->isVisible());
    move(stripPoint(b, 30));
    QPointer<BrowserWindow> emptied(c);
    release(stripPoint(b, 30));
    CHECK(waitUntil([&] { return settledIn(g1, b); }, 20000));
    const QString cWindow = gecko->hostWindowFor(c);
    CHECK(waitUntil(
        [&] { return gone(emptied) && !session->isWindowOpen(cWindow); },
        15000));
    CHECK(proxies(b) == 0 && b->tabCount() == bTabs + 1 &&
          host(g1)->documentId() == g1Document &&
          g1->contentProcessId() == g1Pid);
    CHECK(b->indexOfEngineView(g1) == 0 &&
          qobject_cast<GeckoEngineView *>(b->currentEngineView()) == g1);
    // Its shortcuts now run in its new window only.
    CHECK(waitUntil([&] {
      return g1->isHostSelectionConfirmed() &&
             !gecko->shortcutRouter()->hostShortcuts().isEmpty();
    }));
    const int aTabs = a->tabCount(), bNow = b->tabCount();
    result(session->submit(
        QStringLiteral("test_key"),
        {{"tabId", g1->hostTabId()},
         {"key", "t"},
         {"code", "KeyT"},
         {"modifiers", QJsonArray{QStringLiteral("Control")}}}));
    CHECK(waitUntil([&] { return b->tabCount() == bNow + 1; }));
    pump();
    CHECK(a->tabCount() == aTabs);
    b->switchTab(b->indexOfEngineView(
        g1)); // the new tab stays (its own document is still being set up)
    std::cout << "PASS reattach by drag into an existing window, at the drop "
                 "position; the emptied window closed"
              << std::endl;
    c = nullptr;
  }

  // 4. Cancel (Escape) while detached, and after attaching elsewhere: the
  // stand-in goes, the live tab never left, nothing moved.
  for (const bool attached : {false, true}) {
    const int before = moves, bTabs = b->tabCount();
    const int index = a->indexOfEngineView(g2);
    const QPoint start = press(a, index);
    move(detachPoint(a, start));
    QPointer<BrowserWindow> detached(shell());
    CHECK(detached && proxies(detached) == 1);
    if (attached) {
      move(stripPoint(b, 40));
      CHECK(drag.state() == DragState::DraggingInTargetStrip &&
            proxies(b) == 1);
    }
    drag.handleCancel();
    pump();
    CHECK(!drag.isActive() && waitUntil(
                                  [&] {
                                    return gone(detached) &&
                                           (!detached ||
                                            detached->tabCount() == 0);
                                  },
                                  5000));
    if (!(proxies(b) == 0 && b->tabCount() == bTabs &&
          a->indexOfEngineView(g2) == index && settledIn(g2, a) &&
          moves == before))
      std::cout << "cancel attached=" << attached
                << " proxies(b)=" << proxies(b) << " bTabs " << b->tabCount()
                << "/" << bTabs << " g2 at " << a->indexOfEngineView(g2) << "/"
                << index << " settled " << settledIn(g2, a) << " moves "
                << moves << "/" << before << " a tabs " << a->tabCount()
                << " proxies(a)=" << proxies(a) << std::endl;
    CHECK(proxies(b) == 0 && b->tabCount() == bTabs &&
          a->indexOfEngineView(g2) == index && settledIn(g2, a) &&
          moves == before);
    std::cout << "PASS cancel "
              << (attached ? "after attaching to another window"
                           : "while detached")
              << ": the stand-in goes, the live tab stays where it was"
              << std::endl;
  }

  // 5. Dropped back into its own window: no move, the tab takes the drop
  // position.
  {
    const int before = moves;
    const QPoint start = press(a, a->indexOfEngineView(g2));
    move(detachPoint(a, start));
    QPointer<BrowserWindow> detached(shell());
    move(stripPoint(a, 10));
    CHECK(drag.state() == DragState::DraggingInTargetStrip && proxies(a) == 0);
    release(stripPoint(a, 10));
    CHECK(waitUntil([&] { return gone(detached); }, 5000));
    CHECK(a->indexOfEngineView(g2) == 0 && settledIn(g2, a) &&
          moves == before && a->tabCount() == 2);
    std::cout
        << "PASS dropped back into its own window: no move, the drop position"
        << std::endl;
  }

  // 6. A refused drop (the host's move fails): the stand-in goes, the window
  // opened for it closes, the live tab is whole where it was.
  {
    const int before = moves;
    result(
        session->submit(QStringLiteral("test_move_fault"),
                        {{"tabId", g2->hostTabId()}, {"fault", "skip-swap"}}));
    const int index = a->indexOfEngineView(g2);
    const QPoint start = press(a, index);
    move(detachPoint(a, start));
    QPointer<BrowserWindow> detached(shell());
    const QPoint drop = detachPoint(a, start) + QPoint(200, 100);
    move(drop);
    release(drop);
    CHECK(waitUntil(
        [&] { return gone(detached) && !a->hasPendingTabTransfer(); }, 20000));
    CHECK(a->indexOfEngineView(g2) == index && settledIn(g2, a) &&
          moves == before);
    std::cout << "PASS a refused drop: the stand-in and its window go, the "
                 "live tab stays whole"
              << std::endl;
  }

  // 7. A tab that cannot move (crashed) is dragged: no window opens, the
  // gesture stays in the strip; after recovery it can.
  {
    const qint64 victim = g3->contentProcessId();
    CHECK(::kill(static_cast<pid_t>(victim), SIGKILL) == 0);
    CHECK(waitUntil([&] { return g3->isCrashed(); }));
    const int index = a->indexOfEngineView(g3);
    CHECK(!a->canDragTabToAnotherWindow(a->tabInfo(index).id));
    const QPoint start = press(a, index);
    move(detachPoint(a, start));
    CHECK(drag.state() == DragState::DraggingInStrip && shell() == a);
    release(detachPoint(a, start));
    CHECK(a->indexOfEngineView(g3) >= 0 && settledIn(g3, a));
    g3->reload();
    CHECK(waitUntil(
        [&] {
          return !g3->isCrashed() && g3->contentProcessId() > 0 &&
                 !g3->isLoading();
        },
        20000));
    std::cout
        << "PASS a crashed tab's drag opens no window and stays in the strip"
        << std::endl;
  }

  // 8. Repeated drags: while a drop's move is pending, the tab cannot be
  // dragged out again, and its stand-in can be neither dragged nor closed.
  BrowserWindow *d = nullptr;
  {
    const int index = a->indexOfEngineView(g2);
    const QPoint start = press(a, index);
    move(detachPoint(a, start));
    d = shell();
    const QPoint drop = detachPoint(a, start) + QPoint(250, 150);
    move(drop);
    release(drop);
    // At once, before the host answered.
    const uint64_t g2Id = a->tabInfo(a->indexOfEngineView(g2)).id;
    CHECK(a->hasPendingTabTransfer() && !a->canDragTabToAnotherWindow(g2Id));
    CHECK(d && proxies(d) == 1 &&
          !d->canDragTabToAnotherWindow(d->tabInfo(0).id));
    d->closeTab(0);
    CHECK(proxies(d) == 1);
    const QPoint again = press(a, a->indexOfEngineView(g2));
    move(detachPoint(a, again));
    CHECK(drag.state() == DragState::DraggingInStrip);
    release(detachPoint(a, again));
    CHECK(waitUntil([&] { return settledIn(g2, d); }, 20000) &&
          proxies(d) == 0 && d->tabCount() == 1);
    std::cout << "PASS a pending drop: no second drag of the tab, its stand-in "
                 "is neither dragged nor closed"
              << std::endl;
  }

  // 9. The source window closed while a drop's move is pending: it waits,
  // then closes (guarded); the tab lives on in the drop window.
  {
    GeckoEngineView *g4 = open(d, origin + QStringLiteral("/page?name=Four"));
    const int index = d->indexOfEngineView(g4);
    const QPoint start = press(d, index);
    move(detachPoint(d, start));
    QPointer<BrowserWindow> e(shell());
    const QPoint drop = detachPoint(d, start) + QPoint(200, 120);
    move(drop);
    release(drop);
    QPointer<BrowserWindow> closing(d);
    d->close();
    CHECK(closing && closing->isVisible());
    CHECK(waitUntil([&] { return e && settledIn(g4, e); }, 20000));
    CHECK(waitUntil([&] { return gone(closing); }, 20000) &&
          !session->view(g2->hostTabId()));
    std::cout << "PASS the source window closed during a pending drop waits "
                 "for it; the dropped tab lives on"
              << std::endl;
    d = e;
  }

  // 9b. The drop window closed while the move is pending: it waits for the
  // move, then closes (guarded) with the arrived tab; no display window left.
  {
    GeckoEngineView *g6 = open(a, origin + QStringLiteral("/page?name=Six"));
    const QPoint start = press(a, a->indexOfEngineView(g6));
    move(detachPoint(a, start));
    QPointer<BrowserWindow> target(shell());
    const QPoint drop = detachPoint(a, start) + QPoint(240, 160);
    move(drop);
    const QString g6Tab = g6->hostTabId();
    release(drop);
    CHECK(target && target->hasPendingTabTransfer());
    const QString targetWindow = gecko->hostWindowFor(target);
    target->close();
    CHECK(target && target->isVisible());
    CHECK(waitUntil(
        [&] {
          return gone(target) && !session->view(g6Tab) &&
                 !session->isWindowOpen(targetWindow);
        },
        20000));
    CHECK(!a->hasPendingTabTransfer() && a->indexOfEngineView(g6) < 0);
    std::cout << "PASS the drop window closed during the move waits for it, "
                 "then closes with the arrived tab"
              << std::endl;
  }

  // 10. A crash right after the drop: the tab ends whole in exactly one
  // window, its stand-in gone; it recovers there.
  {
    GeckoEngineView *g5 =
        open(a, otherOrigin + QStringLiteral("/page?name=Five"));
    const QPoint start = press(a, a->indexOfEngineView(g5));
    move(detachPoint(a, start));
    QPointer<BrowserWindow> f(shell());
    const QPoint drop = detachPoint(a, start) + QPoint(220, 140);
    move(drop);
    const qint64 victim = g5->contentProcessId();
    release(drop);
    CHECK(::kill(static_cast<pid_t>(victim), SIGKILL) == 0);
    CHECK(waitUntil(
        [&] {
          return !a->hasPendingTabTransfer() &&
                 (!f || !f->hasPendingTabTransfer());
        },
        20000));
    BrowserWindow *holder = a->indexOfEngineView(g5) >= 0 ? a : f.data();
    CHECK(holder && settledIn(g5, holder) &&
          (a->indexOfEngineView(g5) >= 0) !=
              (f && f->indexOfEngineView(g5) >= 0));
    CHECK(proxies(a) == 0 && (!f || proxies(f) == 0));
    CHECK(waitUntil([&] { return g5->isCrashed(); }));
    g5->reload();
    CHECK(waitUntil(
        [&] { return !g5->isCrashed() && g5->contentProcessId() > 0; }, 20000));
    std::cout << "PASS a crash right after the drop leaves the tab whole in "
                 "one window ("
              << (holder == a ? "stayed" : "moved") << "); it recovers there"
              << std::endl;
    // Fewer windows and pages for the rest (the runner's memory budget).
    if (f && f != a && f->isVisible()) {
      f->close();
      CHECK(waitUntil([&] { return gone(f); }, 20000));
    }
    if (d && d->isVisible()) {
      QPointer<BrowserWindow> done(d);
      d->close();
      CHECK(waitUntil([&] { return gone(done); }, 20000));
      d = nullptr;
    }
  }

  // 12. The whole path from DaliNira's own tab strip: its mouse events (as
  // the X server would deliver them) start the gesture (its thresholds,
  // dragInitiated, the window's controller call); detach and drop.
  {
    GeckoEngineView *g7 =
        open(a, otherOrigin + QStringLiteral("/page?name=Seven"));
    const QString document = host(g7)->documentId();
    TabStripWidget *strip = a->tabStrip();
    const auto mouse = [&](QEvent::Type type, const QPoint &global,
                           Qt::MouseButtons buttons) {
      QWidget *receiver = QWidget::mouseGrabber()
                              ? QWidget::mouseGrabber()
                              : static_cast<QWidget *>(strip);
      QMouseEvent event(type, receiver->mapFromGlobal(global), global,
                        Qt::LeftButton, buttons, Qt::NoModifier);
      QApplication::sendEvent(receiver, &event);
      pump();
    };
    const QPoint start =
        strip->mapToGlobal(strip->tabRect(a->indexOfEngineView(g7)).center());
    mouse(QEvent::MouseButtonPress, start, Qt::LeftButton);
    for (int step = 1; step <= 4; ++step)
      mouse(QEvent::MouseMove, start + QPoint(8 * step, 1), Qt::LeftButton);
    CHECK(drag.isActive());
    const QPoint out = detachPoint(a, start);
    for (int step = 1; step <= 6; ++step)
      mouse(QEvent::MouseMove,
            start + QPoint(32, 4) + (out - start - QPoint(32, 4)) * step / 6,
            Qt::LeftButton);
    QPointer<BrowserWindow> carried(shell());
    CHECK(carried && carried != a && proxies(carried) == 1 && settledIn(g7, a));
    mouse(QEvent::MouseButtonRelease, out + QPoint(100, 80), Qt::NoButton);
    CHECK(!drag.isActive() && !QWidget::mouseGrabber());
    CHECK(waitUntil([&] { return carried && settledIn(g7, carried); }, 20000) &&
          host(g7)->documentId() == document && proxies(carried) == 0);
    std::cout << "PASS the gesture from the tab strip's own mouse events: "
                 "detach and drop move the live tab once"
              << std::endl;
    carried->close();
    CHECK(waitUntil([&] { return gone(carried); }, 20000));
  }

  // 11. An unsaved page dragged into another window keeps its guarded close.
  {
    GeckoEngineView *dirty =
        open(a, origin + QStringLiteral("/dirty?name=Dirty"));
    CHECK(waitUntil([&] { return host(dirty)->hasBeforeUnload(); }));
    const QPoint start = press(a, a->indexOfEngineView(dirty));
    move(detachPoint(a, start));
    move(stripPoint(b, 40));
    release(stripPoint(b, 40));
    CHECK(waitUntil([&] { return settledIn(dirty, b); }, 20000));
    discard = false;
    asked = 0;
    QPointer<BrowserWindow> guarded(b);
    b->close();
    CHECK(waitUntil([&] { return asked == 1; }));
    pump();
    CHECK(guarded && guarded->isVisible() && settledIn(dirty, b));
    discard = true;
    b->close();
    CHECK(waitUntil([&] { return !guarded; }, 20000));
    std::cout << "PASS an unsaved page dragged into another window keeps its "
                 "guarded close"
              << std::endl;
  }

  // The rest closes with the session: guarded shutdown, no process left.
  QList<qint64> tree{session->hostPid()};
  for (const auto &process : session->hostProcesses())
    tree.append(process.pid);
  for (BrowserWindow *window : {a}) {
    QPointer<BrowserWindow> closing(window);
    if (closing)
      closing->close();
    CHECK(waitUntil([&] { return !closing || !closing->isVisible(); }, 20000));
  }
  HostExitWatch hostExit(session);
  for (const auto &top : QApplication::topLevelWidgets())
    if (auto *window = qobject_cast<BrowserWindow *>(top);
        window && window->isVisible())
      window->close();
  CHECK(waitUntil([&] { return !session->hostIsRunning(); }, 20000));
  for (const qint64 pid : tree)
    CHECK(waitUntil([&] { return !alive(pid); }, 15000));
  EngineBackend::shutdown();
  std::cout << "PASS the last window closes with the session; guarded "
               "shutdown, no process left"
            << std::endl;
  CHECK(hostExit.clean());
  std::cout << "PASS the host process exits cleanly after the guarded shutdown "
               "(code 0, no signal)"
            << std::endl;
  std::cout << "=== ALL GECKO TAB DRAG TESTS PASSED ===" << std::endl;
  return 0;
}

// M3-B8 Phase 1d: live Gecko tab transfer in DaliNira's windows, on the real
// host, headless. The same GeckoEngineView moves only after the host confirmed
// the move: detach to a new window, reattach to an existing one, with the
// live document, history, session storage, zoom, visit permissions, blocker
// statistics, tab management and the window's wiring (policy, New Tab,
// shortcuts, find) following it. Refused, failed and racing moves leave the
// tab whole in exactly one window; guarded close still applies.
int runRealTransfer(QApplication &app, GeckoBackend *gecko,
                    GeckoSession *session,
                    BrowserProfileService &profileService) {
  CHECK(session->supportsMultiWindow() && session->supportsTabMove());
  QTcpServer pages;
  CHECK(pages.listen(QHostAddress::LocalHost, 0));
  const QString origin =
      QStringLiteral("http://127.0.0.1:%1").arg(pages.serverPort());
  const QString otherOrigin =
      QStringLiteral("http://localhost:%1").arg(pages.serverPort());
  QList<QPointer<QTcpSocket>> held;
  QObject::connect(&pages, &QTcpServer::newConnection, &app, [&] {
    while (QTcpSocket *socket = pages.nextPendingConnection()) {
      held.append(socket);
      QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket] {
        const QByteArray request = socket->readAll();
        const QUrl url(QString::fromLatin1(request.split(' ').value(1)));
        const QByteArray name = QUrlQuery(url)
                                    .queryItemValue(QStringLiteral("name"))
                                    .toHtmlEscaped()
                                    .toUtf8();
        if (url.path() == QLatin1String("/slow")) { // never finishes loading
          socket->write(
              "HTTP/1.1 200 OK\r\nContent-Type: text/html; "
              "charset=utf-8\r\n\r\n<!doctype html><title>slow</title>");
          socket->flush();
          return;
        }
        QByteArray body = "<!doctype html><meta charset=utf-8><title>" + name +
                          "</title><h1>" + name + "</h1>";
        if (url.path() == QLatin1String("/dirty"))
          body += "<script>addEventListener('beforeunload',e=>{e."
                  "preventDefault();e.returnValue=''})</script>";
        // One live document: its token, keys and the tab's session storage
        // ("live:NAME:TOKEN:KEYS:sSTORED").
        if (url.path() == QLatin1String("/live"))
          body = "<!doctype html><meta "
                 "charset=utf-8><title>live</title><p>findme findme</p><script>"
                 "const "
                 "stored=sessionStorage.getItem('k')||'new';sessionStorage."
                 "setItem('k','" +
                 name +
                 "');"
                 "const tok=Math.random().toString(36).slice(2,8);let n=0;"
                 "const show=()=>document.title='live:" +
                 name +
                 ":'+tok+':'+n+':s'+stored;"
                 "addEventListener('keydown',e=>{if(!['Control','Shift','Alt']."
                 "includes(e.key)){n++;show()}},true);show()</script>";
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html; "
                      "charset=utf-8\r\nConnection: close\r\nContent-Length: " +
                      QByteArray::number(body.size()) + "\r\n\r\n" + body);
        socket->disconnectFromHost();
      });
    }
  });
  auto *blocker = profileService.siteProtection();
  CHECK(blocker);
  blocker->settings()->setHttpsByDefault(false);
  bool discard = false;
  int asked = 0;
  gecko->setDiscardConfirmation([&](QWidget *, const QString &) {
    ++asked;
    return discard;
  });
  int doubleAnswers =
      0; // a policy request answered twice (duplicated handlers)
  QObject::connect(
      session, &GeckoSession::eventReceived, &app,
      [&](const QJsonObject &event) {
        if (event.value("type") == QLatin1String("error") &&
            (event.value("code") == QLatin1String("unknown-network-request") ||
             event.value("code") == QLatin1String("unknown-cosmetic-request")))
          ++doubleAnswers;
      });
  const auto result = [&](GeckoRequest *request,
                          const QString &status = QStringLiteral("completed")) {
    CHECK(request && waitUntil([&] { return request->isFinished(); }, 30000));
    if (request->status() != status)
      std::cout << request->status().toStdString() << " "
                << QJsonDocument(request->result())
                       .toJson(QJsonDocument::Compact)
                       .constData()
                << std::endl;
    CHECK(request->status() == status);
    return request->result();
  };
  const auto refused = [&](GeckoRequest *request) {
    return result(request, QStringLiteral("rejected")).value("code").toString();
  };
  const auto live = [](GeckoEngineView *view) {
    return view->title().split(QLatin1Char(':'));
  };
  const auto hostOwned = [&](qint64 pid) {
    if (pid <= 0 || !alive(pid))
      return false;
    for (const auto &process : session->hostProcesses())
      if (process.pid == pid)
        return true;
    return false;
  };
  const auto host = [&](GeckoEngineView *view) {
    return session->view(view->hostTabId());
  };
  const auto settledDocument = [&](GeckoEngineView *view) {
    return waitUntil(
        [&] {
          return host(view) && !host(view)->documentId().isEmpty() &&
                 !view->isLoading();
        },
        15000);
  };
  const auto key = [&](GeckoEngineView *view, const QString &text,
                       const QStringList &modifiers = {}) {
    result(session->submit(
        QStringLiteral("test_key"),
        {{"tabId", view->hostTabId()},
         {"key", text},
         {"code", "Key" + text.toUpper()},
         {"modifiers", QJsonArray::fromStringList(modifiers)}}));
  };
  TabManager tabManager(&app);
  tabManager.performanceManager()->setPolicyMode(
      dalinira::PerformancePolicyMode::Off);
  BrowserServices services;
  services.profileService = &profileService;
  services.tabManager = &tabManager;
  const auto open = [&](BrowserWindow *window, const QString &url) {
    GeckoEngineView *view = geckoView(window, window->addNewTab(QUrl(url)));
    CHECK(view && waitUntil(
                      [&] {
                        return host(view) && host(view)->url() == QUrl(url) &&
                               !view->isLoading() &&
                               view->contentProcessId() > 0;
                      },
                      30000));
    return view;
  };
  const auto ownerOf = [&](GeckoEngineView *view) -> QObject * {
    for (const auto &record : tabManager.recordsFor(view->window()))
      if (record.content == view)
        return view->window();
    return nullptr;
  };
  // The view is in exactly `window`, its host tab in that window's display.
  const auto settledIn = [&](GeckoEngineView *view, BrowserWindow *window) {
    return window->indexOfEngineView(view) >= 0 && view->window() == window &&
           host(view) &&
           host(view)->windowId() == gecko->hostWindowFor(window) &&
           !window->hasPendingTabTransfer();
  };
  const auto controllers = [](GeckoEngineView *view) {
    return view
        ->findChildren<GeckoNewTabController *>(QString(),
                                                Qt::FindDirectChildrenOnly)
        .size();
  };

  auto *a = new BrowserWindow(services);
  a->setAttribute(Qt::WA_DeleteOnClose);
  a->resize(1000, 700);
  a->show();
  GeckoEngineView *a1 = open(a, origin + QStringLiteral("/live?name=one"));
  a1->load(QUrl(origin + QStringLiteral("/live?name=two")));
  CHECK(waitUntil([&] {
    return a1->title().startsWith(QLatin1String("live:two:")) &&
           a1->canGoBack() && !a1->isLoading();
  }));
  a1->reload(); // the tab's session storage, seen by its next document
  CHECK(waitUntil([&] {
    return live(a1).value(4) == QStringLiteral("stwo") && !a1->isLoading();
  }));
  a1->setZoomFactor(1.5);
  CHECK(waitUntil([&] { return qAbs(a1->zoomFactor() - 1.5) < 0.01; }));
  key(a1, QStringLiteral("x"));
  CHECK(waitUntil([&] { return live(a1).value(3) == QStringLiteral("1"); }));
  GeckoEngineView *a2 =
      open(a, otherOrigin + QStringLiteral("/page?name=Beta"));
  a->switchTab(a->indexOfEngineView(a1));
  CHECK(waitUntil([&] { return a1->isHostSelectionConfirmed(); }));
  CHECK(settledDocument(a1));
  const uint64_t a1Id = a->tabInfo(a->indexOfEngineView(a1)).id;
  a->grantTabSessionPermission(a1Id, origin, QStringLiteral("geolocation"));
  const QString tabId = a1->hostTabId(), document = host(a1)->documentId(),
                token = live(a1).value(2);
  const qint64 pid = a1->contentProcessId();
  int found = 0;
  QObject::connect(a1, &dalinira::engine::EngineView::findResultFound, &app,
                   [&](int, int total) { found = total; });
  a1->findText(QStringLiteral("findme"));
  CHECK(waitUntil([&] { return found == 2; }));
  // Phase 1e: a Gecko tab is also draggable (the gesture carries a stand-in).
  CHECK(controllers(a1) == 1 && a->canMoveTabToAnotherWindow(a1Id) &&
        a->canDragTabToAnotherWindow(a1Id));
  std::cout << "PASS fixture: a live tab with history, session storage, zoom, "
               "keys, a visit permission and find"
            << std::endl;

  // Detach to a new window (the tab menu's "Move to new window").
  BrowserWindow *b = BrowserWindow::createWindow(services);
  b->show();
  CHECK(a->transferTabTo(a1Id, b, 0));
  // Not moved before the host confirmed it; no second move meanwhile.
  CHECK(a->indexOfEngineView(a1) >= 0 && a->hasPendingTabTransfer() &&
        b->hasPendingTabTransfer());
  CHECK(!a->canMoveTabToAnotherWindow(a1Id) && !a->transferTabTo(a1Id, b, 0));
  CHECK(waitUntil([&] { return settledIn(a1, b); }, 20000));
  CHECK(b->tabCount() == 1 && geckoView(b, 0) == a1 && a->tabCount() == 1 &&
        a->indexOfEngineView(a1) < 0);
  CHECK(a1->hostTabId() == tabId && host(a1)->documentId() == document &&
        a1->contentProcessId() == pid && hostOwned(pid));
  CHECK(live(a1).value(2) == token &&
        live(a1).value(4) == QStringLiteral("stwo") && a1->canGoBack() &&
        qAbs(a1->zoomFactor() - 1.5) < 0.01);
  CHECK(gecko->surfaceFor(a1)->hostWindowId() == gecko->hostWindowFor(b) &&
        !gecko->surface()->isPresenting(a1));
  CHECK(
      !a->hasTabSessionPermission(a1Id, origin,
                                  QStringLiteral("geolocation")) &&
      b->hasTabSessionPermission(a1Id, origin, QStringLiteral("geolocation")));
  CHECK(ownerOf(a1) == b && controllers(a1) == 1);
  // Live in its new window: keys, history, find (started over), shortcuts.
  CHECK(waitUntil([&] { return a1->isHostSelectionConfirmed(); }));
  key(a1, QStringLiteral("y"));
  CHECK(waitUntil([&] {
    return live(a1).value(3) == QStringLiteral("2") &&
           live(a1).value(2) == token;
  }));
  found = -1;
  a1->findText(QStringLiteral("findme"));
  CHECK(waitUntil([&] { return found == 2; }));
  CHECK(waitUntil(
      [&] { return !gecko->shortcutRouter()->hostShortcuts().isEmpty(); }));
  const int bTabs = b->tabCount(), aTabs = a->tabCount();
  key(a1, QStringLiteral("t"), {QStringLiteral("Control")});
  CHECK(waitUntil([&] { return b->tabCount() == bTabs + 1; }));
  for (int i = 0; i < 40; ++i)
    QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
  CHECK(a->tabCount() == aTabs && b->tabCount() == bTabs + 1);
  b->switchTab(b->indexOfEngineView(a1));
  CHECK(waitUntil([&] { return a1->isHostSelectionConfirmed(); }));
  a1->back();
  CHECK(waitUntil([&] {
    return a1->title().startsWith(QLatin1String("live:one:")) &&
           !a1->isLoading();
  }));
  a1->forward();
  CHECK(waitUntil([&] {
    return a1->title().startsWith(QLatin1String("live:two:")) &&
           !a1->isLoading();
  }));
  CHECK(doubleAnswers == 0);
  std::cout
      << "PASS detach: the same live view, document, process, history, session "
         "storage, zoom, permission, blocker stats and tab record in the new "
         "window; keys, find, shortcuts and history work there"
      << std::endl;

  // Reattach to the existing window, at a given position.
  CHECK(settledDocument(a1));
  const QString document2 = host(a1)->documentId();
  CHECK(b->transferTabTo(a1Id, a, 0));
  CHECK(waitUntil([&] { return settledIn(a1, a); }, 20000));
  CHECK(
      a->indexOfEngineView(a1) == 0 && host(a1)->documentId() == document2 &&
      a1->contentProcessId() == pid &&
      a->hasTabSessionPermission(a1Id, origin, QStringLiteral("geolocation")) &&
      ownerOf(a1) == a && controllers(a1) == 1);
  CHECK(b->tabCount() == 1);
  std::cout << "PASS reattach: back in the first window at the asked position, "
               "the same live document"
            << std::endl;

  // Refused and failed moves leave the tab whole where it was; a window
  // opened only for the move closes again.
  const auto refusedMove = [&](GeckoEngineView *view, const char *what) {
    BrowserWindow *target = BrowserWindow::createWindow(services);
    target->show();
    QPointer<BrowserWindow> empty(target);
    const uint64_t id = a->tabInfo(a->indexOfEngineView(view)).id;
    const QString before = host(view)->documentId();
    if (!a->transferTabTo(id, target, 0)) {
      target->close();
    }
    CHECK(waitUntil([&] { return !empty; }, 20000));
    CHECK(settledIn(view, a) && host(view)->documentId() == before);
    std::cout << "PASS refused (" << what
              << "): the tab stays whole in its window; the empty window closed"
              << std::endl;
  };
  result(session->submit(QStringLiteral("test_move_fault"),
                         {{"tabId", a1->hostTabId()}, {"fault", "skip-swap"}}));
  refusedMove(a1, "failed swap");
  a2->load(QUrl(otherOrigin + QStringLiteral("/slow")));
  CHECK(waitUntil([&] { return a2->isLoading(); }));
  refusedMove(a2, "loading");
  a2->stop();
  CHECK(waitUntil([&] { return !a2->isLoading(); }));
  a2->load(
      QUrl(otherOrigin +
           QStringLiteral("/page?name=Beta2"))); // not the never-ending page
  CHECK(waitUntil(
      [&] {
        return host(a2)->url().query() == QLatin1String("name=Beta2") &&
               !a2->isLoading();
      },
      15000));
  // A New Tab document still being set up: refused by the host (the Phase 1c
  // gap).
  QString newTabMove;
  GeckoRequest *busyMove = nullptr;
  const auto watch = QObject::connect(
      session, &GeckoSession::requestSent, &app, [&](const QString &id) {
        const QJsonObject sent = GeckoSessionTestAccess::pending(session, id);
        if (busyMove ||
            sent.value("type") != QLatin1String("load_internal_page"))
          return;
        newTabMove = sent.value("tabId").toString();
        busyMove = session->submit(QStringLiteral("move_tab"),
                                   {{"tabId", newTabMove},
                                    {"windowId", gecko->hostWindowFor(b)},
                                    {"documentId", sent.value("documentId")},
                                    {"activate", true}});
      });
  GeckoEngineView *newTab =
      geckoView(a, a->addNewTab(QUrl(QStringLiteral("dalinira://newtab/"))));
  CHECK(newTab && waitUntil([&] { return busyMove != nullptr; }, 30000));
  QObject::disconnect(watch);
  CHECK(refused(busyMove) == QStringLiteral("tab-busy") &&
        session->view(newTabMove)->windowId() == gecko->hostWindowFor(a));
  CHECK(waitUntil(
      [&] {
        return host(newTab) && host(newTab)->snapshot().value("internalPage") ==
                                   QLatin1String("newtab");
      },
      30000));
  std::cout << "PASS refused by the host: a New Tab "
               "document being set up"
            << std::endl;
  // A New Tab page moves as it is: the same internal document and instance,
  // one New Tab controller, now acting for its new window.
  CHECK(settledDocument(newTab));
  const QString instance =
      host(newTab)->snapshot().value("internalInstance").toString();
  const QString newTabDocument = host(newTab)->documentId();
  const uint64_t newTabId = a->tabInfo(a->indexOfEngineView(newTab)).id;
  CHECK(!instance.isEmpty() && a->transferTabTo(newTabId, b, 0) &&
        waitUntil([&] { return settledIn(newTab, b); }, 20000));
  CHECK(host(newTab)->snapshot().value("internalPage") ==
            QLatin1String("newtab") &&
        host(newTab)->snapshot().value("internalInstance").toString() ==
            instance &&
        host(newTab)->documentId() == newTabDocument &&
        newTab->url() == QUrl(QStringLiteral("dalinira://newtab/")) &&
        controllers(newTab) == 1 && ownerOf(newTab) == b);
  std::cout << "PASS a New Tab page moves with its internal document; one "
               "controller follows it"
            << std::endl;

  // A crashed tab cannot move; it recovers where it is.
  const qint64 victim = a2->contentProcessId();
  CHECK(::kill(static_cast<pid_t>(victim), SIGKILL) == 0);
  const uint64_t a2Id = a->tabInfo(a->indexOfEngineView(a2)).id;
  CHECK(waitUntil([&] { return a2->isCrashed(); }) &&
        !a->canMoveTabToAnotherWindow(a2Id));
  a2->reload();
  CHECK(waitUntil(
      [&] {
        return !a2->isCrashed() && a2->contentProcessId() > 0 &&
               a2->contentProcessId() != victim;
      },
      20000));
  CHECK(waitUntil([&] { return a->canMoveTabToAnotherWindow(a2Id); }, 15000));
  // A crash racing a move: the tab ends whole in exactly one window.
  CHECK(settledDocument(a2));
  const qint64 racing = a2->contentProcessId();
  CHECK(a->transferTabTo(a2Id, b, 1));
  CHECK(::kill(static_cast<pid_t>(racing), SIGKILL) == 0);
  CHECK(waitUntil(
      [&] {
        return !a->hasPendingTabTransfer() && !b->hasPendingTabTransfer();
      },
      20000));
  BrowserWindow *holder = a->indexOfEngineView(a2) >= 0 ? a : b;
  CHECK((a->indexOfEngineView(a2) >= 0) != (b->indexOfEngineView(a2) >= 0) &&
        settledIn(a2, holder));
  CHECK(waitUntil([&] { return a2->isCrashed(); }));
  a2->reload();
  CHECK(waitUntil(
      [&] { return !a2->isCrashed() && a2->contentProcessId() > 0; }, 20000));
  std::cout << "PASS a crashed tab is not moved; a crash racing a move leaves "
               "it whole in one window ("
            << (holder == a ? "stayed" : "moved") << "), and it recovers there"
            << std::endl;
  if (holder == b) {
    CHECK(settledDocument(a2));
    CHECK(b->transferTabTo(a2Id, a, 1) &&
          waitUntil([&] { return settledIn(a2, a); }, 20000));
  }

  // The source window asked to close during a move: it waits for the move,
  // then closes (guarded) while the moved tab lives on in the other window.
  BrowserWindow *c = BrowserWindow::createWindow(services);
  c->show();
  GeckoEngineView *c1 = open(c, origin + QStringLiteral("/page?name=Gamma"));
  GeckoEngineView *c2 =
      open(c, otherOrigin + QStringLiteral("/page?name=Delta"));
  CHECK(settledDocument(c2));
  const uint64_t c2Id = c->tabInfo(c->indexOfEngineView(c2)).id;
  const QString cWindow = gecko->hostWindowFor(c);
  QPointer<BrowserWindow> closingSource(c);
  CHECK(c->transferTabTo(c2Id, b, 0));
  c->close();
  CHECK(closingSource && closingSource->isVisible());
  CHECK(waitUntil([&] { return !closingSource; }, 20000));
  CHECK(settledIn(c2, b) && !session->isWindowOpen(cWindow) &&
        !session->view(c1->hostTabId()));
  std::cout << "PASS a source window closed during a move waits for it, then "
               "closes; the moved tab lives on"
            << std::endl;

  // The destination window asked to close during a move: it waits for the
  // move, then closes (guarded) with the moved tab; no display window is left.
  {
    BrowserWindow *d = BrowserWindow::createWindow(services);
    d->show();
    GeckoEngineView *moving =
        open(a, origin + QStringLiteral("/page?name=Epsilon"));
    CHECK(settledDocument(moving));
    const uint64_t movingId = a->tabInfo(a->indexOfEngineView(moving)).id;
    const QString movingTab = moving->hostTabId();
    QPointer<BrowserWindow> closingTarget(d);
    CHECK(a->transferTabTo(movingId, d, 0));
    d->close();
    CHECK(closingTarget && closingTarget->isVisible());
    CHECK(waitUntil([&] { return !closingTarget; }, 20000));
    CHECK(waitUntil([&] { return !session->view(movingTab); }, 10000));
    CHECK(!a->hasPendingTabTransfer() && session->windowIds().size() == 2);
    std::cout << "PASS a destination window closed during a move waits for it, "
                 "then closes with the moved tab; no display window left"
              << std::endl;
  }

  // Guarded close follows a moved unsaved page.
  GeckoEngineView *dirty =
      open(a, origin + QStringLiteral("/dirty?name=Dirty"));
  CHECK(waitUntil([&] { return host(dirty)->hasBeforeUnload(); }) &&
        settledDocument(dirty));
  const uint64_t dirtyId = a->tabInfo(a->indexOfEngineView(dirty)).id;
  CHECK(a->transferTabTo(dirtyId, b, 0) &&
        waitUntil([&] { return settledIn(dirty, b); }, 20000));
  discard = false;
  asked = 0;
  QPointer<BrowserWindow> guarded(b);
  b->close();
  CHECK(waitUntil([&] { return asked == 1; }));
  for (int i = 0; i < 40; ++i)
    QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
  CHECK(guarded && guarded->isVisible() && settledIn(dirty, b));
  discard = true;
  asked = 0;
  b->close();
  CHECK(waitUntil([&] { return !guarded; }, 20000) && asked == 1);
  CHECK(session->windowIds() == QStringList{gecko->hostWindowFor(a)});
  CHECK(doubleAnswers == 0);
  std::cout << "PASS a moved unsaved page keeps its window's guarded close "
               "(refused, then confirmed)"
            << std::endl;

  // The last window: guarded shutdown, no process left.
  QList<qint64> tree{session->hostPid()};
  for (const auto &process : session->hostProcesses())
    tree.append(process.pid);
  QPointer<BrowserWindow> last(a);
  HostExitWatch hostExit(session);
  a->close();
  CHECK(waitUntil([&] { return !last || !last->isVisible(); }, 15000));
  CHECK(waitUntil([&] { return !session->hostIsRunning(); }, 15000));
  for (const qint64 pid : tree)
    CHECK(waitUntil([&] { return !alive(pid); }, 15000));
  for (const auto &socket : held)
    if (socket)
      socket->abort();
  if (last)
    delete last.data();
  EngineBackend::shutdown();
  std::cout << "PASS the last window closes with the session; guarded "
               "shutdown, no process left"
            << std::endl;
  CHECK(hostExit.clean());
  std::cout << "PASS the host process exits cleanly after the guarded shutdown "
               "(code 0, no signal)"
            << std::endl;
  std::cout << "=== ALL GECKO TAB TRANSFER TESTS PASSED ===" << std::endl;
  return 0;
}

// M3-B8 Phase 1b: several DaliNira windows on one real Gecko host
// (multi-window-v1), headless. Every browser window has its own host display
// window, with an identity DaliNira issued, its own selected tab, geometry
// reports, popups and shortcuts; closing one window is guarded and leaves
// the others alone; the last window shuts the session down. Forged, stale
// and duplicated window requests are refused and change nothing.
int runRealMultiWindow(QApplication &app, GeckoBackend *gecko,
                       GeckoSession *session,
                       BrowserProfileService &profileService) {
  CHECK(session->supportsMultiWindow());
  const QString primary = session->primaryWindowId();
  CHECK(GeckoIpcServer::isValidWindowId(primary) &&
        session->windowIds() == QStringList{primary});
  QTcpServer pages;
  CHECK(pages.listen(QHostAddress::LocalHost, 0));
  const QString origin =
      QStringLiteral("http://127.0.0.1:%1").arg(pages.serverPort());
  const QString otherOrigin =
      QStringLiteral("http://localhost:%1").arg(pages.serverPort());
  QObject::connect(&pages, &QTcpServer::newConnection, &app, [&] {
    while (QTcpSocket *socket = pages.nextPendingConnection()) {
      QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket] {
        const QByteArray request = socket->readAll();
        const QUrl url(QString::fromLatin1(request.split(' ').value(1)));
        const QByteArray name = QUrlQuery(url)
                                    .queryItemValue(QStringLiteral("name"))
                                    .toHtmlEscaped()
                                    .toUtf8();
        QByteArray body = "<!doctype html><meta charset=utf-8><title>" + name +
                          "</title><h1>" + name + "</h1>";
        if (url.path() == QLatin1String("/dirty"))
          body += "<script>addEventListener('beforeunload',e=>{e."
                  "preventDefault();e.returnValue=''})</script>";
        if (url.path() == QLatin1String("/opener"))
          body =
              "<!doctype html><title>opener</title><a id=pop "
              "href=/page?name=popup target=_blank>pop</a>"
              "<script>pop.focus();addEventListener('focus',()=>pop.focus());"
              "setInterval(()=>document.title='opener:'+(document."
              "activeElement===pop),50)</script>";
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html; "
                      "charset=utf-8\r\nConnection: close\r\nContent-Length: " +
                      QByteArray::number(body.size()) + "\r\n\r\n" + body);
        socket->disconnectFromHost();
      });
      QObject::connect(socket, &QTcpSocket::disconnected, socket,
                       &QObject::deleteLater);
    }
  });
  const auto page = [&](const QString &base, const QString &path,
                        const QString &name) {
    return QStringLiteral("%1%2?name=%3").arg(base, path, name);
  };
  auto *blocker = profileService.siteProtection();
  CHECK(blocker);
  blocker->settings()->setHttpsByDefault(false);
  bool discard = false;
  int asked = 0;
  gecko->setDiscardConfirmation([&](QWidget *, const QString &) {
    ++asked;
    return discard;
  });
  QList<QJsonObject> geometry, focus;
  QObject::connect(session, &GeckoSession::eventReceived, &app,
                   [&](const QJsonObject &event) {
                     if (event.value("type") == QLatin1String("geometry"))
                       geometry.append(event);
                     if (event.value("type") == QLatin1String("focus"))
                       focus.append(event);
                   });
  const auto result = [&](GeckoRequest *request,
                          const QString &status = QStringLiteral("completed")) {
    CHECK(request && waitUntil([&] { return request->isFinished(); }, 30000));
    if (request->status() != status)
      std::cout << request->status().toStdString() << " "
                << QJsonDocument(request->result())
                       .toJson(QJsonDocument::Compact)
                       .constData()
                << std::endl;
    CHECK(request->status() == status);
    return request->result();
  };
  const auto refused = [&](GeckoRequest *request) {
    return result(request, QStringLiteral("rejected")).value("code").toString();
  };
  const auto windowFacts = [&] {
    return result(session->submit(QStringLiteral("test_windows")))
        .value("data")
        .toObject();
  };
  const auto display = [&](const QJsonObject &facts, const QString &windowId) {
    for (const QJsonValue &value : facts.value("displays").toArray())
      if (value.toObject().value("windowId").toString() == windowId)
        return value.toObject();
    return QJsonObject{};
  };
  const auto hostOwned = [&](qint64 pid) {
    if (pid <= 0 || !alive(pid))
      return false;
    for (const auto &process : session->hostProcesses())
      if (process.pid == pid)
        return true;
    return false;
  };
  const auto sandboxed = [](qint64 pid) {
    QFile status(QStringLiteral("/proc/%1/status").arg(pid));
    if (!status.open(QIODevice::ReadOnly))
      return false;
    const QByteArray text = status.readAll();
    return text.contains("\nSeccomp:\t2\n") &&
           text.contains("\nNoNewPrivs:\t1\n");
  };
  const auto loadedIn = [&](GeckoEngineView *view, const QString &url) {
    return view &&
           waitUntil(
               [&] {
                 return !view->hostTabId().isEmpty() &&
                        session->view(view->hostTabId()) &&
                        session->view(view->hostTabId())->url() == QUrl(url) &&
                        !view->isLoading() && view->contentProcessId() > 0;
               },
               30000);
  };
  const auto open = [&](BrowserWindow *window, const QString &url) {
    GeckoEngineView *view = geckoView(window, window->addNewTab(QUrl(url)));
    CHECK(loadedIn(view, url));
    return view;
  };
  const auto current = [](BrowserWindow *window) {
    return qobject_cast<GeckoEngineView *>(window->currentEngineView());
  };
  const auto selected = [&](BrowserWindow *window, GeckoEngineView *view,
                            const QString &windowId) {
    return waitUntil(
        [&] {
          return current(window) == view &&
                 session->activeTabId(windowId) == view->hostTabId() &&
                 view->isHostSelectionConfirmed();
        },
        15000);
  };
  BrowserServices services;
  services.profileService = &profileService;

  // The first browser window shows the host's first display window.
  auto *a = new BrowserWindow(services);
  a->resize(1000, 700);
  a->show();
  GeckoEngineView *a1 =
      open(a, page(origin, QStringLiteral("/page"), QStringLiteral("A1")));
  CHECK(gecko->hostWindowFor(a) == primary &&
        session->view(a1->hostTabId())->windowId() == primary);
  CHECK(gecko->surfaceFor(a1) == gecko->surface());

  // A second browser window: a new display window with an identity DaliNira
  // issued, its own surface, and its tab in it.
  BrowserWindow *b = a->openNewWindow(
      QUrl(page(otherOrigin, QStringLiteral("/page"), QStringLiteral("B1"))));
  CHECK(b && b != a && b->tabCount() == 1);
  GeckoEngineView *b1 = geckoView(b, 0);
  CHECK(loadedIn(
      b1, page(otherOrigin, QStringLiteral("/page"), QStringLiteral("B1"))));
  const QString second = gecko->hostWindowFor(b);
  CHECK(GeckoIpcServer::isValidWindowId(second) && second != primary &&
        session->windowIds() == (QStringList{primary, second}));
  CHECK(session->windowTag(second).size() == 32 &&
        session->windowTag(second) != session->windowTag(primary));
  CHECK(session->view(b1->hostTabId())->windowId() == second &&
        session->activeTabId(second) == b1->hostTabId());
  CHECK(gecko->surfaceFor(b1) != gecko->surfaceFor(a1) &&
        gecko->surfaceFor(b1)->hostWindowId() == second);
  QJsonObject facts = windowFacts();
  const QString displayUri =
      QStringLiteral("chrome://dng/content/display.xhtml");
  CHECK(facts.value("topLevelWindows").toArray().size() == 2);
  for (const QJsonValue &window : facts.value("topLevelWindows").toArray())
    CHECK(window.toObject().value("documentURI").toString() == displayUri);
  for (const QString &windowId : {primary, second}) {
    const QJsonObject shown = display(facts, windowId);
    CHECK(shown.value("documentURI").toString() == displayUri &&
          shown.value("tag").toString() == session->windowTag(windowId));
    CHECK(shown.value("title").toString() ==
          QStringLiteral("DNG-HOST ") + session->windowTag(windowId));
    CHECK(shown.value("closeRequestRefused").toBool() &&
          shown.value("browserDOMWindow").toBool());
  }
  CHECK(display(facts, primary).value("tabs").toArray() ==
        QJsonArray{a1->hostTabId()});
  CHECK(display(facts, second).value("tabs").toArray() ==
        QJsonArray{b1->hostTabId()});
  CHECK(a1->contentProcessId() != b1->contentProcessId() &&
        hostOwned(a1->contentProcessId()) && hostOwned(b1->contentProcessId()));
  CHECK(sandboxed(a1->contentProcessId()) && sandboxed(b1->contentProcessId()));
  std::cout << "PASS a second window: its own display window (DaliNira-issued "
               "id and tag), surface, tab and sandboxed process"
            << std::endl;

  // Selection is per window: switching tabs in one window leaves the other's.
  const QString a1Document = session->view(a1->hostTabId())->documentId();
  const QString b1Document = session->view(b1->hostTabId())->documentId();
  GeckoEngineView *a2 =
      open(a, page(origin, QStringLiteral("/page"), QStringLiteral("A2")));
  CHECK(selected(a, a2, primary));
  CHECK(session->activeTabId(second) == b1->hostTabId() &&
        session->view(b1->hostTabId())->isEngineActive());
  a->switchTab(a->indexOfEngineView(a1));
  CHECK(selected(a, a1, primary));
  CHECK(session->activeTabId(second) == b1->hostTabId() &&
        session->view(b1->hostTabId())->isEngineActive() &&
        !session->view(a2->hostTabId())->isEngineActive());
  facts = windowFacts();
  CHECK(display(facts, primary).value("activeTabId").toString() ==
            a1->hostTabId() &&
        display(facts, primary).value("visibleTabs").toArray() ==
            QJsonArray{a1->hostTabId()});
  CHECK(display(facts, second).value("activeTabId").toString() ==
            b1->hostTabId() &&
        display(facts, second).value("visibleTabs").toArray() ==
            QJsonArray{b1->hostTabId()});
  CHECK(session->view(a1->hostTabId())->documentId() == a1Document &&
        session->view(b1->hostTabId())->documentId() == b1Document);
  const auto reported = [&](const QList<QJsonObject> &events,
                            const QString &windowId) {
    return std::any_of(
        events.cbegin(), events.cend(),
        [&](const QJsonObject &e) { return e.value("windowId") == windowId; });
  };
  CHECK(waitUntil([&] {
    return reported(geometry, primary) && reported(geometry, second);
  }));
  for (const QJsonObject &event : geometry + focus)
    CHECK(event.value("windowId") == primary ||
          event.value("windowId") == second);
  std::cout << "PASS selection, visibility and geometry are per window; "
               "documents unchanged"
            << std::endl;

  // A page in the second window opens a tab: it opens there, next to its
  // opener.
  const QString opener = origin + QStringLiteral("/opener");
  b1->load(QUrl(opener));
  CHECK(waitUntil([&] { return b1->title() == QLatin1String("opener:true"); },
                  15000));
  const int aTabs = a->tabCount(), bTabs = b->tabCount();
  result(session->submit(QStringLiteral("test_key"),
                         {{"tabId", b1->hostTabId()},
                          {"key", "Enter"},
                          {"code", "Enter"},
                          {"modifiers", QJsonArray{}}}));
  CHECK(waitUntil([&] { return b->tabCount() == bTabs + 1; }, 15000));
  GeckoEngineView *popup = geckoView(b, b->tabCount() - 1);
  CHECK(waitUntil(
      [&] {
        return popup && !popup->hostTabId().isEmpty() &&
               popup->title() == QLatin1String("popup");
      },
      15000));
  CHECK(session->view(popup->hostTabId())->windowId() == second &&
        a->tabCount() == aTabs);
  CHECK(display(windowFacts(), second)
            .value("tabs")
            .toArray()
            .contains(popup->hostTabId()));
  std::cout << "PASS a page-opened tab opens in its opener's window"
            << std::endl;

  // A browser shortcut typed into the second window's page runs there only.
  CHECK(waitUntil(
      [&] { return !gecko->shortcutRouter()->hostShortcuts().isEmpty(); }));
  GeckoEngineView *typing = current(b);
  CHECK(typing && selected(b, typing, second));
  const int aBefore = a->tabCount(), bBefore = b->tabCount();
  result(
      session->submit(QStringLiteral("test_key"),
                      {{"tabId", typing->hostTabId()},
                       {"key", "t"},
                       {"code", "KeyT"},
                       {"modifiers", QJsonArray{QStringLiteral("Control")}}}));
  CHECK(waitUntil([&] { return b->tabCount() == bBefore + 1; }));
  for (int i = 0; i < 40; ++i)
    QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
  CHECK(a->tabCount() == aBefore && b->tabCount() == bBefore + 1);
  CHECK(current(b) == typing);
  GeckoEngineView *fromShortcut = geckoView(b, bBefore);
  CHECK(
      fromShortcut &&
      waitUntil([&] { return !fromShortcut->hostTabId().isEmpty(); }, 15000) &&
      session->view(fromShortcut->hostTabId())->windowId() == second);
  b->switchTab(bBefore);
  CHECK(selected(b, fromShortcut, second));
  // Its New Tab document replaced the empty one (the baseline below is the
  // committed document).
  CHECK(waitUntil(
      [&] {
        return session->view(fromShortcut->hostTabId())
                       ->snapshot()
                       .value("internalPage") == QLatin1String("newtab") &&
               !fromShortcut->isLoading();
      },
      15000));
  // A key for a tab that is not its window's selected one is refused.
  CHECK(refused(session->submit(QStringLiteral("test_key"),
                                {{"tabId", b1->hostTabId()},
                                 {"key", "a"},
                                 {"code", "KeyA"},
                                 {"modifiers", QJsonArray{}}})) ==
        QStringLiteral("invalid-argument"));
  std::cout << "PASS keyboard: shortcuts reach the window they were typed in"
            << std::endl;

  // Forged, stale and duplicated window requests: refused, nothing changes.
  const QString unused = QStringLiteral("win-") + QString(32, QLatin1Char('e'));
  const QJsonObject aDocuments = session->documentSnapshot(primary);
  QJsonObject bDocuments = session->documentSnapshot(second);
  CHECK(aDocuments.size() == 2 && bDocuments.size() == 3);
  CHECK(refused(session->submit(
            QStringLiteral("create_window"),
            {{"windowId", second}, {"tag", QString(32, QLatin1Char('e'))}})) ==
        QStringLiteral("duplicate-window"));
  CHECK(refused(session->submit(
            QStringLiteral("create_window"),
            {{"windowId", unused}, {"tag", session->windowTag(primary)}})) ==
        QStringLiteral("duplicate-window"));
  CHECK(refused(session->submit(QStringLiteral("create_window"),
                                {{"windowId", "win-XYZ"},
                                 {"tag", QString(32, QLatin1Char('e'))}})) ==
        QStringLiteral("invalid-argument"));
  CHECK(refused(session->submit(QStringLiteral("create_window"),
                                {{"windowId", unused},
                                 {"tag", QString(32, QLatin1Char('e'))},
                                 {"url", origin}})) ==
        QStringLiteral("invalid-argument"));
  CHECK(refused(session->submit(
            QStringLiteral("close_window"),
            {{"windowId", unused}, {"documents", QJsonObject{}}})) ==
        QStringLiteral("unknown-window"));
  CHECK(refused(session->closeWindow(second, true,
                                     QJsonObject{{b1->hostTabId(), "1"}})) ==
        QStringLiteral("stale-document"));
  CHECK(refused(session->createView({}, false, unused)) ==
        QStringLiteral("unknown-window"));
  CHECK(session->windowIds() == (QStringList{primary, second}) &&
        session->documentSnapshot(primary) == aDocuments &&
        session->documentSnapshot(second) == bDocuments &&
        windowFacts().value("displays").toArray().size() == 2);
  std::cout << "PASS forged, duplicated, malformed and stale window requests "
               "refused; nothing changed"
            << std::endl;

  // Closing the second window, guarded: an unsaved page needs confirmation.
  GeckoEngineView *dirty = fromShortcut;
  const QString dirtyUrl =
      page(origin, QStringLiteral("/dirty"), QStringLiteral("Dirty"));
  dirty->load(QUrl(dirtyUrl));
  CHECK(loadedIn(dirty, dirtyUrl) && waitUntil([&] {
          return session->view(dirty->hostTabId())->hasBeforeUnload();
        }));
  bDocuments = session->documentSnapshot(second);
  const QStringList bTabIds = bDocuments.keys();
  discard = false;
  asked = 0;
  QPointer<BrowserWindow> closing(b);
  b->close();
  CHECK(waitUntil([&] { return asked == 1; }));
  for (int i = 0; i < 40; ++i)
    QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
  CHECK(closing && closing->isVisible() && session->isWindowOpen(second) &&
        session->documentSnapshot(second) == bDocuments);
  CHECK(session->documentSnapshot(primary) == aDocuments);
  std::cout << "PASS closing a window with an unsaved page: refused without "
               "confirmation, everything kept"
            << std::endl;
  discard = true;
  asked = 0;
  b->close();
  CHECK(waitUntil([&] { return !closing; }, 15000) && asked == 1);
  CHECK(!session->isWindowOpen(second) &&
        session->windowIds() == QStringList{primary});
  for (const QString &tab : bTabIds)
    CHECK(!session->view(tab));
  CHECK(session->documentSnapshot(primary) == aDocuments &&
        hostOwned(a1->contentProcessId()) && hostOwned(a2->contentProcessId()));
  facts = windowFacts();
  CHECK(facts.value("displays").toArray().size() == 1 &&
        facts.value("topLevelWindows").toArray().size() == 1 &&
        display(facts, primary).value("tabs").toArray().size() == 2);
  // The closed window's identity is never used again.
  CHECK(refused(session->createView({}, false, second)) ==
        QStringLiteral("unknown-window"));
  CHECK(refused(session->submit(
            QStringLiteral("create_window"),
            {{"windowId", second}, {"tag", QString(32, QLatin1Char('d'))}})) ==
        QStringLiteral("duplicate-window"));
  GeckoEngineView *a3 =
      open(a, page(origin, QStringLiteral("/page"), QStringLiteral("A3")));
  CHECK(session->view(a3->hostTabId())->windowId() == primary);
  std::cout << "PASS a confirmed close closes that window and its tabs only; "
               "the other window keeps its documents and processes"
            << std::endl;

  // A browser window closed before its display window opened: the display
  // window is closed as soon as it opens.
  QStringList opened, closed;
  QObject::connect(session, &GeckoSession::windowOpened, &app,
                   [&](const QString &id) { opened.append(id); });
  QObject::connect(session, &GeckoSession::windowClosed, &app,
                   [&](const QString &id) { closed.append(id); });
  BrowserWindow *c = a->openNewWindow(
      QUrl(page(origin, QStringLiteral("/page"), QStringLiteral("C"))));
  CHECK(c && c != a);
  const QString pending = gecko->hostWindowFor(c);
  CHECK(GeckoIpcServer::isValidWindowId(pending) && pending != primary &&
        pending != second && !session->isWindowOpen(pending));
  QPointer<BrowserWindow> early(c);
  c->close();
  CHECK(waitUntil([&] { return !early; }, 5000));
  if (!waitUntil(
          [&] { return opened.contains(pending) && closed.contains(pending); },
          20000))
    std::cout << "pending " << pending.toStdString() << " opened "
              << opened.join(',').toStdString() << " closed "
              << closed.join(',').toStdString() << " open "
              << session->windowIds().join(',').toStdString() << " early "
              << (early ? "alive" : "gone") << std::endl;
  CHECK(opened.contains(pending) && closed.contains(pending));
  CHECK(session->windowIds() == QStringList{primary} &&
        windowFacts().value("displays").toArray().size() == 1);
  CHECK(session->documentSnapshot(primary).size() == 3);
  std::cout << "PASS a display window nobody shows any more is closed"
            << std::endl;

  // The host keeps at most 8 display windows.
  QStringList extra;
  for (int i = 0; i < 7; ++i) {
    QString windowId;
    result(session->createWindow(&windowId));
    CHECK(session->isWindowOpen(windowId));
    extra.append(windowId);
  }
  QString overflow;
  CHECK(refused(session->createWindow(&overflow)) ==
        QStringLiteral("window-limit"));
  CHECK(GeckoIpcServer::isValidWindowId(overflow) &&
        !session->isWindowOpen(overflow) && session->windowIds().size() == 8);
  for (const QString &windowId : extra)
    result(session->closeWindow(windowId));
  CHECK(session->windowIds() == QStringList{primary} &&
        windowFacts().value("displays").toArray().size() == 1);
  std::cout << "PASS at most 8 display windows" << std::endl;

  // The last window only closes with the session: guarded shutdown, no process
  // left.
  CHECK(refused(session->closeWindow(primary)) ==
        QStringLiteral("last-window"));
  QList<qint64> tree{session->hostPid()};
  for (const auto &process : session->hostProcesses())
    tree.append(process.pid);
  QPointer<BrowserWindow> last(a);
  HostExitWatch hostExit(session);
  a->close();
  CHECK(waitUntil([&] { return !last || !last->isVisible(); }, 15000));
  CHECK(waitUntil([&] { return !session->hostIsRunning(); }, 15000));
  for (const qint64 pid : tree)
    CHECK(waitUntil([&] { return !alive(pid); }, 15000));
  if (last)
    delete last.data();
  EngineBackend::shutdown();
  std::cout << "PASS the last window closes with the session; guarded "
               "shutdown, no process left"
            << std::endl;
  CHECK(hostExit.clean());
  std::cout << "PASS the host process exits cleanly after the guarded shutdown "
               "(code 0, no signal)"
            << std::endl;
  std::cout << "=== ALL GECKO MULTI-WINDOW TESTS PASSED ===" << std::endl;
  return 0;
}

int runPickerSocksFixtureTool(int argc, char **argv);
int runGeckoSettingsOffscreenCheck(int argc, char **argv);
std::unique_ptr<QObject> startIsolatedNewTabSecurityPages(QString *endpoint);

// Containers step 1: a window tab keeps the container it was opened in —
// through creation (never taking the window's spare container-0 tab),
// duplicate, reopen-closed, a page-opened tab and the session file.
// The notes panel in the window (three layouts, sites, a private window) and
// what simple mode does to it: rows, buttons, workspaces, tile groups.
int runSimpleNotes(BrowserProfileService &profile, GeckoSession *session, const QString &base) {
  using dalinira::core::SimpleMode;
  using dalinira::layout::BrowserLayoutMode;
  using dalinira::notes::NotesPanel;
  using dalinira::notes::NotesSettings;
  TabManager tabs;
  SessionStore store(base + QStringLiteral("/simple-session.json"));
  BrowserServices services;
  services.profileService = &profile;
  services.tabManager = &tabs;
  services.sessionStore = &store;
  GeckoSessionTestAccess::tiling(session, true);
  BrowserWindow browser(services);
  browser.resize(1200, 800);
  browser.show();
  const auto drain = [] {
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
  };
  const auto panel = [](BrowserWindow &window) { return window.findChild<NotesPanel *>(); };
  // The visible rows of the main menu, by object name or text.
  const auto menuRows = [&](BrowserWindow &window) {
    QStringList rows;
    QTimer::singleShot(0, &window, [&] {
      auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      CHECK(menu);
      for (auto *action : menu->actions())
        if (action->isVisible() && !action->isSeparator()) {
          rows.append(action->objectName().isEmpty() ? action->text().section(QLatin1Char('\t'), 0, 0) : action->objectName());
          if (action->objectName() == QLatin1String("notesAction")) CHECK(!action->icon().isNull());
        }
      menu->close();
    });
    window.showMainMenu();
    return rows;
  };
  const int a = browser.addNewTab(QUrl(QStringLiteral("https://a.fake.test/")), -1, false, {}, true);
  const int b = browser.addNewTab(QUrl(QStringLiteral("https://b.fake.test/x")), -1, false, {}, true);
  const uint64_t idA = browser.tabInfo(a).id, idB = browser.tabInfo(b).id;
  const auto indexOf = [&](uint64_t id) { return browser.findIndexByTabId(id); };
  const auto documentIs = [&](uint64_t id, const char *host) {
    auto *view = qobject_cast<GeckoEngineView *>(browser.tabInfo(indexOf(id)).engineView.data());
    return view && view->documentUrl().host() == QLatin1String(host);
  };
  CHECK(waitUntil([&] { return documentIs(idA, "a.fake.test") && documentIs(idB, "b.fake.test"); }));

  // Off: no row, no panel, the shortcut (none assigned) does nothing.
  CHECK(!NotesSettings::instance().enabled());
  CHECK(!menuRows(browser).contains(QStringLiteral("notesAction")));
  CHECK(!menuRows(browser).contains(QStringLiteral("newTorTabAction")));
  browser.triggerBrowserAction(QStringLiteral("dalinira.notes"));
  CHECK(!panel(browser));
  auto *shortcut = browser.shortcutForAction(QStringLiteral("dalinira.notes"));
  CHECK(!shortcut || shortcut->key().isEmpty());
  NotesSettings::instance().setEnabled(true);
  CHECK(menuRows(browser).contains(QStringLiteral("notesAction")));
  std::cout << "PASS notes are off by default; on, the menu has their row" << std::endl;

  // Every layout: beside the page, never over it.
  auto *pages = browser.findChild<QStackedWidget *>(QStringLiteral("pageStack"));
  CHECK(pages);
  for (const auto mode : {BrowserLayoutMode::Classic, BrowserLayoutMode::VerticalTabsLeft,
                          BrowserLayoutMode::VerticalTabsRight, BrowserLayoutMode::FloatingSidebar}) {
    browser.applyLayoutMode(mode);
    drain();
    const int width = pages->width();
    browser.toggleNotesPanel();
    drain();
    CHECK(waitUntil([&] { return panel(browser) && panel(browser)->isVisible() && pages->width() < width; }));
    const QRect page(pages->mapTo(&browser, QPoint()), pages->size());
    const QRect notes(panel(browser)->mapTo(&browser, QPoint()), panel(browser)->size());
    CHECK(!page.intersects(notes) && notes.left() > page.left() && browser.rect().contains(notes));
    CHECK(notes.height() == page.height());
    browser.toggleNotesPanel();
    CHECK(!panel(browser));
    CHECK(waitUntil([&] { return pages->width() == width; }));
  }
  browser.applyLayoutMode(BrowserLayoutMode::VerticalTabsLeft);
  drain();
  std::cout << "PASS the panel stands beside the page in every layout and is gone when closed" << std::endl;

  // The site's own notes follow the tab; the file is private.
  browser.switchTab(indexOf(idA));
  browser.toggleNotesPanel();
  const auto write = [&](BrowserWindow &window, const QString &text) {
    panel(window)->addNote();
    QPlainTextEdit *empty = nullptr;
    for (auto *editor : panel(window)->findChildren<QPlainTextEdit *>())
      if (editor->isVisibleTo(panel(window)) && editor->toPlainText().isEmpty()) empty = editor;
    CHECK(empty);
    empty->setPlainText(text);
  };
  const auto texts = [&](BrowserWindow &window) {
    QStringList shown;
    for (auto *editor : panel(window)->findChildren<QPlainTextEdit *>())
      if (editor->isVisibleTo(panel(window))) shown.append(editor->toPlainText());
    return shown;
  };
  CHECK(panel(browser)->section() == NotesPanel::Section::Site);
  write(browser, QStringLiteral("a notu"));
  browser.switchTab(indexOf(idB));
  CHECK(texts(browser).isEmpty());
  write(browser, QStringLiteral("b notu"));
  browser.switchTab(indexOf(idA));
  CHECK(texts(browser) == QStringList{QStringLiteral("a notu")});
  const QString file = profile.profilePath() + QStringLiteral("/notes.json");
  browser.toggleNotesPanel();
  CHECK(QFile::permissions(file).testFlag(QFile::ReadOwner) &&
        !(QFile::permissions(file) & (QFile::ReadGroup | QFile::ReadOther | QFile::WriteGroup | QFile::WriteOther)));
  browser.toggleNotesPanel();
  CHECK(texts(browser) == QStringList{QStringLiteral("a notu")});
  std::cout << "PASS a site's notes are there again when its tab is" << std::endl;

  // A private window: said, empty, never written.
  {
    BrowserProfileService hiddenProfile(base + QStringLiteral("/private"), nullptr, nullptr, true);
    TabManager hiddenTabs;
    BrowserServices hiddenServices;
    hiddenServices.profileService = &hiddenProfile;
    hiddenServices.tabManager = &hiddenTabs;
    BrowserWindow hidden(hiddenServices);
    hidden.show();
    hidden.addNewTab(QUrl(QStringLiteral("https://a.fake.test/")), -1, false, {}, true);
    hidden.toggleNotesPanel();
    CHECK(panel(hidden));
    CHECK(!panel(hidden)->store()->isPersistent() && texts(hidden).isEmpty());
    auto *notice = panel(hidden)->findChild<QLabel *>(QStringLiteral("notesPrivacy"));
    CHECK(notice && notice->isVisibleTo(panel(hidden)));
    panel(hidden)->setSection(NotesPanel::Section::General);
    CHECK(texts(hidden).isEmpty());
    write(hidden, QStringLiteral("gizli-metin"));
    hidden.toggleNotesPanel();
    hidden.toggleNotesPanel();
    panel(hidden)->setSection(NotesPanel::Section::General);
    CHECK(texts(hidden) == QStringList{QStringLiteral("gizli-metin")});  // while the window is open
    hidden.toggleNotesPanel();
  }
  for (QDirIterator it(base, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories); it.hasNext();) {
    QFile written(it.next());
    if (written.open(QIODevice::ReadOnly)) CHECK(!written.readAll().contains("gizli-metin"));
  }
  std::cout << "PASS a private window's notes are never written" << std::endl;

  // Simple mode, with two workspaces and a tile group.
  auto *registry = profile.workspaces();
  registry->setEnabled(true);
  const QUuid work = registry->add(QStringLiteral("Work"), QString(), QStringLiteral("blue"), 0)->id;
  CHECK(!work.isNull());
  browser.switchWorkspace(work);
  const int w = browser.addNewTab(QUrl(QStringLiteral("https://w.fake.test/")), -1, false, {}, true);
  const uint64_t idW = browser.tabInfo(w).id;
  CHECK(browser.tabWorkspace(indexOf(idW)) == work && browser.tabWorkspace(indexOf(idA)) != work);
  auto *tiles = browser.tileController();
  const int t = browser.addNewTab(QUrl(QStringLiteral("https://t.fake.test/")), -1, false, {}, true);
  const uint64_t idT = browser.tabInfo(t).id;
  CHECK(waitUntil([&] { return documentIs(idW, "w.fake.test") && documentIs(idT, "t.fake.test"); }));
  const auto group = tiles->tile({idW, idT}, dalinira::tiling::TileLayout::Rows);
  CHECK(group);
  browser.switchTab(indexOf(idT));
  const int count = browser.tabCount();
  int workTabs = 0;  // the new workspace has its own New Tab, too
  for (int i = 0; i < count; ++i) workTabs += browser.tabWorkspace(i) == work ? 1 : 0;
  CHECK(workTabs >= 2 && workTabs < count);
  const QUuid workspaceA = browser.tabWorkspace(indexOf(idA));
  using namespace dalinira::layout;
  const auto buttonShown = [&](const char *name) {
    auto *button = browser.findChild<QWidget *>(QLatin1String(name));
    return button && !button->isHidden();
  };
  const bool downloadsShown = buttonShown("mediaDownloadButton");
  SimpleMode::setEnabled(true);
  drain();
  CHECK(!panel(browser));  // notes are an extra
  CHECK(!browser.workspacesActive() && browser.tabCount() == count);
  for (int i = 0; i < browser.tabCount(); ++i) CHECK(!browser.tabStrip()->isTabHidden(i));
  CHECK(tiles->groups().isEmpty());
  for (const char *key : {"pulse", "passwords", "tor"}) CHECK(!isToolbarFeatureVisible(QLatin1String(key)));
  CHECK(buttonShown("mediaDownloadButton") == downloadsShown);
  const QStringList rows = menuRows(browser);
  std::cout << "  rows: " << rows.join(QStringLiteral(" | ")).toStdString() << std::endl;
  for (const char *extra : {"notesAction", "mediaPlayerAction", "translatePageAction", "fillPasswordAction", "printPdfAction"})
    CHECK(!rows.contains(QLatin1String(extra)));
  for (const char *basic : {"newWindowAction", "newIncognitoWindowAction", "newTorTabAction", "printPageAction"})
    CHECK(rows.contains(QLatin1String(basic)));
  for (const char *basic : {"menu.new_tab", "menu.history", "menu.bookmarks", "menu.downloads", "menu.settings", "menu.exit"})
    CHECK(rows.contains(I18n::text(QLatin1String(basic))));
  // One extra by hand.
  NotesSettings::instance().setEnabled(true);
  CHECK(menuRows(browser).contains(QStringLiteral("notesAction")));
  // Saved now (and lost in a crash after that): workspace and tiles are in it.
  CHECK(store.save(tabs, &browser, browser.currentEngineScope()));
  {
    int inWork = 0, tiled = 0;
    for (const SavedTab &saved : store.load(browser.currentEngineScope())) {
      if (saved.workspaceId == work) ++inWork;
      if (saved.tileGroupId == *group) ++tiled;
    }
    CHECK(inWork == workTabs && tiled == 2);
  }
  // Started again in simple mode, then switched off: all of it is back.
  {
    TabManager laterTabs;
    BrowserServices laterServices = services;
    laterServices.tabManager = &laterTabs;
    laterServices.sessionStore = nullptr;
    BrowserWindow later(laterServices);
    later.show();
    later.restoreSession(store.load(browser.currentEngineScope()));
    CHECK(later.tabCount() == count && later.tileController()->groups().isEmpty());
    SimpleMode::setEnabled(false);
    drain();
    CHECK(later.tileController()->groups().size() == 1 && later.workspacesActive());
    CHECK(later.tileController()->groups().first().layout == dalinira::tiling::TileLayout::Rows);
    int inWork = 0;
    for (int i = 0; i < later.tabCount(); ++i) inWork += later.tabWorkspace(i) == work ? 1 : 0;
    CHECK(inWork == workTabs);
  }
  // The window that went through it: the same tab on screen, in its workspace.
  CHECK(browser.workspacesActive() && browser.activeWorkspace() == work);
  CHECK(browser.tabStrip()->currentIndex() == indexOf(idT) && !browser.tabStrip()->isTabHidden(indexOf(idT)));
  CHECK(browser.tabWorkspace(indexOf(idA)) == workspaceA && browser.tabCount() == count);
  CHECK(tiles->group(*group) && tiles->group(*group)->tabIds == QVector<quint64>({idW, idT}));
  CHECK(isToolbarFeatureVisible(QStringLiteral("tor")) && NotesSettings::instance().enabled());
  browser.toggleNotesPanel();
  browser.switchTab(indexOf(idA));
  CHECK(texts(browser) == QStringList{QStringLiteral("a notu")});
  // A tile that is closed in the meantime ends the waiting group.
  SimpleMode::setEnabled(true);
  browser.closeTab(indexOf(idW));
  CHECK(waitUntil([&] { return indexOf(idW) < 0; }));
  SimpleMode::setEnabled(false);
  CHECK(tiles->groups().isEmpty() && indexOf(idT) >= 0);
  registry->setEnabled(false);
  NotesSettings::instance().setEnabled(false);
  CHECK(!panel(browser));
  std::cout << "PASS simple mode hides the extras and loses no tab, workspace, tile group or note" << std::endl;
  browser.close();
  CHECK(waitUntil([&] { return !session->hostIsRunning(); }));
  EngineBackend::shutdown();
  std::cout << "=== SIMPLE MODE AND NOTES PASSED ===" << std::endl;
  return 0;
}

// Tab tiling, Task 5: starting and ending tiling from the tab strip
// (Ctrl+click selection), the tab context menu and the toolbar button.
int runTilingUi(BrowserProfileService &profile, GeckoSession *session, const QString &base) {
  using namespace dalinira::tiling;
  TabManager tabs;
  SessionStore store(base + QStringLiteral("/tiling-ui-session.json"));
  BrowserServices services;
  services.profileService = &profile;
  services.tabManager = &tabs;
  services.sessionStore = &store;
  GeckoSessionTestAccess::tiling(session, true);
  BrowserWindow browser(services);
  browser.resize(1200, 800);
  browser.show();
  TileController *tiles = browser.tileController();
  auto *strip = browser.tabStrip();
  CHECK(tiles && tiles->isAvailable() && strip);
  const auto indexOf = [&](uint64_t id) { return browser.findIndexByTabId(id); };
  QVector<uint64_t> ids;
  for (int i = 0; i < 5; ++i) {
    const int index = browser.addNewTab(QUrl(QStringLiteral("https://t%1.fake.test/").arg(i)), -1, false, {}, true);
    CHECK(index >= 0);
    ids.push_back(browser.tabInfo(index).id);
  }
  const auto hostTab = [&](uint64_t id) {
    auto *view = qobject_cast<GeckoEngineView *>(browser.tabInfo(indexOf(id)).engineView.data());
    return view ? view->hostTabId() : QString();
  };
  for (uint64_t id : ids) CHECK(waitUntil([&] { return !hostTab(id).isEmpty(); }));
  const auto docOf = [&](uint64_t id) { return session->view(hostTab(id)) ? session->view(hostTab(id))->documentId() : QString(); };
  for (uint64_t id : ids) CHECK(waitUntil([&] { return !docOf(id).isEmpty(); }));
  QHash<uint64_t, QString> docs;
  for (uint64_t id : ids) docs.insert(id, docOf(id));
  const auto click = [&](uint64_t id, Qt::KeyboardModifiers mods) {
    const QPoint at = strip->tabRect(indexOf(id)).center();
    QMouseEvent press(QEvent::MouseButtonPress, at, strip->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, mods);
    QApplication::sendEvent(strip, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, at, strip->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, mods);
    QApplication::sendEvent(strip, &release);
  };
  // Runs the tab context menu of `id` and triggers the entry `key` (inside
  // the submenu `submenuKey` when given); returns whether it was there and enabled.
  const auto menuAction = [&](uint64_t id, const QString &key, const QString &submenuKey = {}) {
    bool found = false;
    QTimer::singleShot(0, [&] {
      auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      if (!menu) return;
      QList<QAction *> actions = menu->actions();
      if (!submenuKey.isEmpty()) {
        actions.clear();
        for (QAction *action : menu->actions())
          if (action->menu() && action->text() == I18n::text(submenuKey)) actions = action->menu()->actions();
      }
      QAction *hit = nullptr;
      for (QAction *action : actions)
        if (action->text() == I18n::text(key) && action->isEnabled()) hit = action;
      menu->close();
      if (hit) {
        found = true;
        hit->trigger();
      }
    });
    browser.onTabContextMenuRequested(indexOf(id), QPoint(100, 100));
    QApplication::processEvents();
    return found;
  };
  const auto sent = [&] { return GeckoSessionTestAccess::tilingSent(session); };

  // Ctrl+click selects up to 4 (5th ignored), Esc clears
  click(ids[0], Qt::NoModifier);
  for (uint64_t id : ids) click(id, Qt::ControlModifier);
  CHECK(strip->selectedTabIds() == QVector<quint64>({ids[0], ids[1], ids[2], ids[3]}));
  click(ids[1], Qt::ControlModifier);  // toggles off
  CHECK(strip->selectedTabIds() == QVector<quint64>({ids[0], ids[2], ids[3]}));
  QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
  QApplication::sendEvent(strip, &esc);
  CHECK(strip->selectedTabIds().isEmpty());
  click(ids[1], Qt::ControlModifier);
  click(ids[0], Qt::NoModifier);  // a plain click clears it
  CHECK(strip->selectedTabIds().isEmpty());
  std::cout << "PASS Ctrl+click selects up to 4 tabs; Esc and a plain click clear it" << std::endl;

  // context menu Döşe with 3 selected
  for (int i : {0, 2, 3}) click(ids[i], Qt::ControlModifier);
  qsizetype count = sent().size();
  CHECK(menuAction(ids[2], QStringLiteral("tab.context.tile")));
  CHECK(waitUntil([&] { return sent().size() > count; }));
  const auto group = tiles->groupOf(ids[0]);
  CHECK(group && tiles->group(*group)->tabIds == QVector<quint64>({ids[0], ids[2], ids[3]}));
  CHECK(sent().last().value("tiles").toArray().size() == 3 && strip->selectedTabIds().isEmpty());
  CHECK(strip->tabTileGroup(indexOf(ids[2])) == *group && strip->tabTileGroup(indexOf(ids[1])).isNull());
  std::cout << "PASS Döşe tiles the selected tabs and marks them in the strip" << std::endl;

  // toolbar button visible only while tiled
  auto *toolbarButton = browser.findChild<QToolButton *>(QStringLiteral("toolbar-tile-button"));
  CHECK(toolbarButton && waitUntil([&] { return toolbarButton->isVisible(); }));
  // the button shows how many tabs are tiled
  CHECK(toolbarButton->property("tileCount").toInt() == 3);
  std::cout << "PASS the toolbar button shows the tile count" << std::endl;

  // The active-tile frame stays on the page when the page moves in the
  // window (the bookmarks bar shows only on some tabs): its native windows
  // are placed in window coordinates, never left where the page was.
  {
    auto *pageArea = browser.findChild<QStackedWidget *>(QStringLiteral("pageStack"));
    CHECK(pageArea);
    // the top edge: its native window's place in the top-level window
    const auto frameAt = [&]() -> QPoint {
      QPoint top(-1, -1);
      for (auto *w : browser.findChildren<QWidget *>(QStringLiteral("tile-active-frame")))
        if (w->isVisible() && w->width() > w->height() && w->windowHandle() &&
            (top.y() < 0 || w->windowHandle()->position().y() < top.y()))
          top = w->windowHandle()->position();
      return top;
    };
    const auto expected = [&] { return pageArea->mapTo(&browser, tiles->activeTileRect().topLeft()); };
    CHECK(waitUntil([&] { return frameAt() == expected(); }));
    // Dividers and active-tile frame strips declare daliniraNativeOverlay so
    // GeckoPresentationSurface stacks their native windows above the page
    // subsurface on Wayland and X11 even when created before the page maps.
    for (const char *name : {"tile-divider", "tile-active-frame"}) {
      const auto strips = browser.findChildren<QWidget *>(QString::fromLatin1(name));
      CHECK(!strips.isEmpty());
      for (QWidget *w : strips) CHECK(w->property("daliniraNativeOverlay").toBool());
    }
    auto *bar = browser.bookmarkBar();
    CHECK(bar);
    const int pageTop = pageArea->mapTo(&browser, QPoint()).y();
    bar->setVisible(!bar->isVisible());
    CHECK(waitUntil([&] { return pageArea->mapTo(&browser, QPoint()).y() != pageTop; }));
    CHECK(waitUntil([&] { return frameAt() == expected(); }));
    bar->setVisible(!bar->isVisible());
    CHECK(waitUntil([&] { return pageArea->mapTo(&browser, QPoint()).y() == pageTop; }));
    CHECK(waitUntil([&] { return frameAt() == expected(); }));
    std::cout << "PASS the active-tile frame follows the page when the bookmarks bar shows or hides" << std::endl;
  }

  // layout submenu sends rows
  count = sent().size();
  CHECK(menuAction(ids[0], QStringLiteral("tile.layout.rows"), QStringLiteral("tab.context.tile_layout")));
  CHECK(waitUntil([&] { return sent().size() > count; }));
  {
    const QJsonArray t = sent().last().value("tiles").toArray();
    CHECK(t.size() == 3 && t[0].toObject().value("width").toInt() == t[1].toObject().value("width").toInt() &&
          t[0].toObject().value("y").toInt() < t[1].toObject().value("y").toInt());
    CHECK(tiles->group(*group)->layout == TileLayout::Rows);
  }
  std::cout << "PASS the layout submenu switches the group to rows" << std::endl;

  // Döşemeyi kaldır: tabs stay open, nothing reloads
  count = sent().size();
  CHECK(menuAction(ids[3], QStringLiteral("tab.context.untile")));
  CHECK(waitUntil([&] { return sent().size() > count && sent().last().value("tiles").toArray().isEmpty(); }));
  CHECK(tiles->groups().isEmpty() && browser.tabCount() == 5);
  for (uint64_t id : ids) CHECK(docOf(id) == docs.value(id));
  CHECK(waitUntil([&] { return !toolbarButton->isVisible(); }) && strip->tabTileGroup(indexOf(ids[2])).isNull());
  std::cout << "PASS Döşemeyi kaldır ends the group; all tabs open, none reloaded; toolbar button hides" << std::endl;

  // with none selected, tiles current + clicked
  browser.switchTab(indexOf(ids[4]));
  CHECK(menuAction(ids[1], QStringLiteral("tab.context.tile")));
  CHECK(waitUntil([&] { return tiles->groupOf(ids[4]).has_value(); }));
  CHECK(tiles->group(*tiles->groupOf(ids[4]))->tabIds == QVector<quint64>({ids[4], ids[1]}));
  // the toolbar menu ends it too
  CHECK(toolbarButton->menu() && waitUntil([&] { return toolbarButton->isVisible(); }));
  QAction *untileEntry = nullptr;
  for (QAction *action : toolbarButton->menu()->actions())
    if (action->text() == I18n::text(QStringLiteral("tab.context.untile"))) untileEntry = action;
  CHECK(untileEntry);
  untileEntry->trigger();
  CHECK(tiles->groups().isEmpty());
  std::cout << "PASS with no selection Döşe tiles the current and the clicked tab; the toolbar ends it" << std::endl;

  // Döşe on another tab while a group is shown adds it to that group (as
  // Vivaldi/Zen): the group grows, it is never split into a new pair.
  {
    browser.switchTab(indexOf(ids[0]));
    const auto g = tiles->tile({ids[0], ids[1]});
    CHECK(g.has_value());
    CHECK(menuAction(ids[2], QStringLiteral("tab.context.tile")));
    CHECK(tiles->groups().size() == 1 && tiles->group(*g) &&
          tiles->group(*g)->layout == TileLayout::Grid &&
          tiles->group(*g)->tabIds == QVector<quint64>({ids[0], ids[1], ids[2]}));
    CHECK(menuAction(ids[3], QStringLiteral("tab.context.tile")));
    CHECK(tiles->group(*g)->layout == TileLayout::Grid && tiles->group(*g)->tabIds.size() == 4);
    CHECK(!menuAction(ids[4], QStringLiteral("tab.context.tile")));  // full: 4 tiles
    std::cout << "PASS Döşe adds a tab to the shown group, up to 4" << std::endl;

    // Settings from a tiled New Tab opens beside it: the group stays.
    const int before = browser.tabCount();
    const int nt = browser.addNewTab(QUrl(QStringLiteral("dalinira://newtab/")), -1, false, {}, true);
    CHECK(nt >= 0);
    const uint64_t newTab = browser.tabInfo(nt).id;
    CHECK(waitUntil([&] { return !hostTab(newTab).isEmpty(); }));
    tiles->untile(*g);
    const auto g2 = tiles->tile({ids[0], newTab});
    CHECK(g2.has_value());
    browser.switchTab(indexOf(newTab));
    browser.showSettings(SettingsPage::Category::Features);
    CHECK(waitUntil([&] { return browser.tabCount() == before + 2; }));
    CHECK(indexOf(newTab) >= 0 && tiles->group(*g2) && tiles->group(*g2)->tabIds.contains(newTab));
    std::cout << "PASS Settings opened from a tiled New Tab does not replace it" << std::endl;

    // A rejected set_tiling (the host window was still resizing) is sent again.
    browser.switchTab(indexOf(ids[0]));
    const qsizetype rejectedAt = sent().size();
    GeckoSessionTestAccess::rejectNextTiling(session);
    tiles->setLayout(*g2, TileLayout::Rows);
    CHECK(waitUntil([&] { return sent().size() >= rejectedAt + 2; }));
    CHECK(sent().last().value("tiles").toArray().size() == 2);
    tiles->untile(*g2);
    std::cout << "PASS a rejected set_tiling is sent again" << std::endl;
  }

  // Side-panel drag-to-tile: in vertical side-panel layout, dragging a tab
  // from the side panel onto the page area previews a split drop zone and
  // tiles the tab where dropped instead of detaching into a new window.
  {
    browser.applyLayoutMode(dalinira::layout::BrowserLayoutMode::VerticalTabsLeft);
    QCoreApplication::processEvents();
    browser.switchTab(indexOf(ids[0]));
    auto *sideList = browser.findChild<QListWidget *>(QStringLiteral("sidePanelTabList"));
    auto *pageArea = browser.findChild<QStackedWidget *>(QStringLiteral("pageStack"));
    CHECK(sideList && pageArea && sideList->isVisible());
    const auto rowForTab = [&](uint64_t id) {
      for (int r = 0; r < sideList->count(); ++r)
        if (sideList->item(r)->data(Qt::UserRole).toULongLong() == id) return r;
      return -1;
    };
    const auto dropZoneVisible = [&] {
      int shown = 0;
      for (auto *w : browser.findChildren<QWidget *>(QStringLiteral("tile-drop-zone"))) {
        if (w->isVisible()) {
          CHECK(w->property("daliniraNativeOverlay").toBool());
          ++shown;
        }
      }
      return shown;
    };
    const auto dragSideTabToPage = [&](uint64_t tabId, const QPoint &pageLocal, bool expectZone) {
      const int row = rowForTab(tabId);
      CHECK(row >= 0);
      const QPoint startLocal = sideList->visualItemRect(sideList->item(row)).center();
      const QPoint startGlobal = sideList->viewport()->mapToGlobal(startLocal);
      const QPoint targetGlobal = pageArea->mapToGlobal(pageLocal);
      const QPoint targetInViewport = sideList->viewport()->mapFromGlobal(targetGlobal);
      QMouseEvent press(QEvent::MouseButtonPress, startLocal, startGlobal, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(sideList->viewport(), &press);
      QMouseEvent move(QEvent::MouseMove, targetInViewport, targetGlobal, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(sideList->viewport(), &move);
      QCoreApplication::processEvents();
      if (expectZone) CHECK(dropZoneVisible() == 4);
      QMouseEvent release(QEvent::MouseButtonRelease, targetInViewport, targetGlobal, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(sideList->viewport(), &release);
      QCoreApplication::processEvents();
      CHECK(dropZoneVisible() == 0);
    };
    const auto browserWindowCount = [] {
      int n = 0;
      for (QWidget *w : QApplication::topLevelWidgets())
        if (qobject_cast<BrowserWindow *>(w)) ++n;
      return n;
    };
    const int windowsBefore = browserWindowCount();
    // 1 -> 2: drag ids[1] onto the right side of the page area
    dragSideTabToPage(ids[1], QPoint(pageArea->width() - 40, pageArea->height() / 2), true);
    CHECK(waitUntil([&] { return tiles->shownGroup().has_value(); }));
    CHECK(browserWindowCount() == windowsBefore);
    {
      const TileGroup *g = tiles->group(*tiles->shownGroup());
      CHECK(g && g->layout == TileLayout::Columns && g->tabIds == QVector<quint64>({ids[0], ids[1]}));
    }
    // 2 -> 3: drag ids[2] onto the bottom-right corner -> 3-tile Grid
    dragSideTabToPage(ids[2], QPoint(pageArea->width() - 40, pageArea->height() - 30), true);
    CHECK(waitUntil([&] {
      const TileGroup *g = tiles->shownGroup() ? tiles->group(*tiles->shownGroup()) : nullptr;
      return g && g->tabIds.size() == 3;
    }));
    CHECK(browserWindowCount() == windowsBefore);
    {
      const TileGroup *g = tiles->group(*tiles->shownGroup());
      CHECK(g && g->layout == TileLayout::Grid && g->tabIds == QVector<quint64>({ids[0], ids[1], ids[2]}));
    }
    // 3 -> 4: drag ids[3] onto the bottom-left corner -> 4-tile Grid
    dragSideTabToPage(ids[3], QPoint(40, pageArea->height() - 30), true);
    CHECK(waitUntil([&] {
      const TileGroup *g = tiles->shownGroup() ? tiles->group(*tiles->shownGroup()) : nullptr;
      return g && g->tabIds.size() == 4;
    }));
    CHECK(browserWindowCount() == windowsBefore);
    {
      const TileGroup *g = tiles->group(*tiles->shownGroup());
      CHECK(g && g->layout == TileLayout::Grid && g->tabIds == QVector<quint64>({ids[0], ids[1], ids[3], ids[2]}));
    }
    // 5th tab dragged over a full 4-tile group: no zone, no detach
    dragSideTabToPage(ids[4], QPoint(40, 40), false);
    CHECK(browserWindowCount() == windowsBefore);
    tiles->untileAll();
    browser.applyLayoutMode(dalinira::layout::BrowserLayoutMode::Classic);
    QCoreApplication::processEvents();
    std::cout << "PASS side-panel drag onto page previews split zone and tiles (up to 4) without detaching" << std::endl;
  }

  // Right-click on the '+' new-tab button (both Classic strip and Side Panel)
  // opens a popup menu with "New tiled tab" that splits 2 (Columns) -> 3 (Grid)
  // -> 4 (Grid), and disables once 4 tiles are open.
  {
    const auto triggerPlusMenu = [&](auto openMenu, const QString &key) {
      bool enabledHit = false;
      QTimer::singleShot(0, [&] {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (!menu) return;
        QAction *hit = nullptr;
        for (QAction *a : menu->actions())
          if (a->text().startsWith(I18n::text(key)) && a->isEnabled()) hit = a;
        menu->close();
        if (hit) {
          enabledHit = true;
          hit->trigger();
        }
      });
      openMenu();
      QApplication::processEvents();
      return enabledHit;
    };
    const auto rightClickClassicPlus = [&] {
      const QPoint pos = strip->newTabButtonRect().center();
      QContextMenuEvent ev(QContextMenuEvent::Mouse, pos, strip->mapToGlobal(pos));
      QApplication::sendEvent(strip, &ev);
    };
    // Classic mode: 1 -> 2 (Columns)
    browser.switchTab(indexOf(ids[0]));
    CHECK(triggerPlusMenu(rightClickClassicPlus, QStringLiteral("tab.context.new_tiled_tab")));
    CHECK(tiles->shownGroup().has_value());
    {
      const TileGroup *g = tiles->group(*tiles->shownGroup());
      CHECK(g && g->tabIds.size() == 2 && g->layout == TileLayout::Columns);
    }
    // Side-panel mode: 2 -> 3 (Grid) -> 4 (Grid), then disabled at 4
    browser.applyLayoutMode(dalinira::layout::BrowserLayoutMode::VerticalTabsLeft);
    QCoreApplication::processEvents();
    auto *sidePlus = browser.findChild<QToolButton *>(QStringLiteral("sidePanelNewTabButton"));
    CHECK(sidePlus && sidePlus->isVisible());
    const auto rightClickSidePlus = [&] {
      emit sidePlus->customContextMenuRequested(sidePlus->rect().center());
    };
    CHECK(triggerPlusMenu(rightClickSidePlus, QStringLiteral("tab.context.new_tiled_tab")));
    {
      const TileGroup *g = tiles->group(*tiles->shownGroup());
      CHECK(g && g->tabIds.size() == 3 && g->layout == TileLayout::Grid);
    }
    // Keyboard shortcut action tile.new_tab (Alt+T) adds the 4th tile (Grid)
    CHECK(browser.triggerBrowserAction(QStringLiteral("tile.new_tab")));
    {
      const TileGroup *g = tiles->group(*tiles->shownGroup());
      CHECK(g && g->tabIds.size() == 4 && g->layout == TileLayout::Grid);
    }
    // Full (4 tiles): disabled in both side-panel and classic menus
    CHECK(!triggerPlusMenu(rightClickSidePlus, QStringLiteral("tab.context.new_tiled_tab")));
    tiles->untileAll();
    browser.applyLayoutMode(dalinira::layout::BrowserLayoutMode::Classic);
    QCoreApplication::processEvents();
    std::cout << "PASS right-click on '+' (Classic and Side Panel) opens New tiled tab popup (2->3->4)" << std::endl;
  }

  // Auto-hide side panel: a tiled New Tab holds nothing. Adding a New Tab
  // tile and picking tiles (as a click in a pane does) neither docks nor
  // collapses the panel; untiled, a lone New Tab docks it as before.
  {
    using dalinira::layout::SidePanelState;
    browser.applyLayoutMode(dalinira::layout::BrowserLayoutMode::FloatingSidebar);
    auto *layout = browser.layoutController();
    CHECK(layout);
    layout->setAutoHideEnabled(true);
    browser.switchTab(indexOf(ids[0]));
    QCoreApplication::processEvents();
    CHECK(!browser.isCurrentTabNewTab() && layout->sidePanelState() == SidePanelState::Collapsed);
    CHECK(browser.triggerBrowserAction(QStringLiteral("tile.new_tab")));
    QCoreApplication::processEvents();
    const auto shown = tiles->shownGroup();
    CHECK(shown && tiles->group(*shown) && tiles->group(*shown)->tabIds.size() == 2);
    const quint64 newTabTile = tiles->group(*shown)->tabIds.last();
    CHECK(newTabTile != ids[0] && browser.tabInfo(browser.tabStrip()->currentIndex()).id == newTabTile);
    CHECK(browser.isCurrentTabNewTab());
    CHECK(layout->sidePanelState() == SidePanelState::Collapsed);
    for (int round = 0; round < 2; ++round) {
      browser.switchTab(indexOf(ids[0]));
      QCoreApplication::processEvents();
      CHECK(layout->sidePanelState() == SidePanelState::Collapsed);
      browser.switchTab(indexOf(newTabTile));
      QCoreApplication::processEvents();
      CHECK(layout->sidePanelState() == SidePanelState::Collapsed);
    }
    tiles->untileAll();
    CHECK(waitUntil([&] { return layout->sidePanelState() == SidePanelState::Docked; }));
    browser.closeTab(indexOf(newTabTile));
    QCoreApplication::processEvents();
    browser.applyLayoutMode(dalinira::layout::BrowserLayoutMode::Classic);
    QCoreApplication::processEvents();
    std::cout << "PASS auto-hide panel: a tiled New Tab neither docks nor collapses it; untiled it docks" << std::endl;
  }

  // "Open link in split tab" in the page's link menu and the bookmark menu:
  // the link opens in a new tile, 1 -> 2 (Columns) -> 3 -> 4 (Grid); with 4
  // tiles the entry stays visible but disabled and opens nothing.
  struct MenuHit { bool found = false; bool enabled = false; };
  const auto popupAction = [&](auto openMenu, const QString &name, bool trigger) {
    MenuHit hit;
    bool done = false;
    QTimer::singleShot(0, [&] {
      done = true;
      auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      if (!menu) return;
      QAction *action = nullptr;
      for (QAction *a : menu->actions())
        if (a->objectName() == name) action = a;
      menu->close();
      if (!action) return;
      hit.found = true;
      hit.enabled = action->isEnabled();
      if (trigger && hit.enabled) action->trigger();
    });
    openMenu();
    for (int i = 0; i < 20 && !done; ++i) QApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    return hit;
  };
  const QString linkSplit = QStringLiteral("contextOpenLinkSplitAction");
  const QString bookmarkSplit = QStringLiteral("bookmarkOpenSplitAction");
  const auto linkMenu = [&](const QUrl &url) { return [&browser, url] { browser.showLinkContextMenu(url, {}, QPoint(200, 200)); }; };
  const auto bookmarkMenu = [&](const QUrl &url) {
    return [&browser, url] { browser.showBookmarkContextMenu(url, QStringLiteral("Split"), QPoint(210, 210)); };
  };
  {
    tiles->untileAll();
    browser.switchTab(indexOf(ids[0]));
    QCoreApplication::processEvents();
    const auto shownTiles = [&]() -> const TileGroup * {
      return tiles->shownGroup() ? tiles->group(*tiles->shownGroup()) : nullptr;
    };
    const auto newestTileShows = [&](const QUrl &url) {
      const TileGroup *g = shownTiles();
      if (!g || g->tabIds.isEmpty()) return false;
      const int index = indexOf(g->tabIds.last());
      return index >= 0 && browser.tabInfo(index).url == url &&
             browser.tabInfo(browser.tabStrip()->currentIndex()).id == g->tabIds.last();
    };
    const QUrl first(QStringLiteral("https://split1.fake.test/")), second(QStringLiteral("https://split2.fake.test/")),
        third(QStringLiteral("https://split3.fake.test/")), refused(QStringLiteral("https://split4.fake.test/"));
    const int tabsBefore = browser.tabCount();
    // 1 -> 2: the link menu pairs the link with the current page
    MenuHit hit = popupAction(linkMenu(first), linkSplit, true);
    CHECK(hit.found && hit.enabled);
    CHECK(waitUntil([&] { return newestTileShows(first); }));
    CHECK(shownTiles()->tabIds.size() == 2 && shownTiles()->tabIds.first() == ids[0] &&
          shownTiles()->layout == TileLayout::Columns && browser.tabCount() == tabsBefore + 1);
    // 2 -> 3: a bookmark joins the shown group
    hit = popupAction(bookmarkMenu(second), bookmarkSplit, true);
    CHECK(hit.found && hit.enabled);
    CHECK(waitUntil([&] { return newestTileShows(second); }));
    CHECK(shownTiles()->tabIds.size() == 3 && shownTiles()->layout == TileLayout::Grid);
    // 3 -> 4: the link menu again
    hit = popupAction(linkMenu(third), linkSplit, true);
    CHECK(hit.found && hit.enabled);
    CHECK(waitUntil([&] { return newestTileShows(third); }));
    CHECK(shownTiles()->tabIds.size() == 4 && shownTiles()->layout == TileLayout::Grid &&
          browser.tabCount() == tabsBefore + 3);
    // full: both entries disabled, nothing opens
    CHECK(!browser.canOpenInNewTile());
    hit = popupAction(linkMenu(refused), linkSplit, true);
    CHECK(hit.found && !hit.enabled);
    hit = popupAction(bookmarkMenu(refused), bookmarkSplit, true);
    CHECK(hit.found && !hit.enabled);
    CHECK(!browser.openUrlInNewTile(refused));
    QCoreApplication::processEvents();
    CHECK(browser.tabCount() == tabsBefore + 3 && shownTiles()->tabIds.size() == 4);
    // Per source tab (the New Tab page asks for its own tab): another tile of
    // the full group cannot take one; an untiled background tab can.
    const auto viewOf = [&](uint64_t id) { return browser.tabInfo(indexOf(id)).engineView.data(); };
    CHECK(!browser.canOpenInNewTile(viewOf(ids[0])));
    CHECK(browser.canOpenInNewTile(viewOf(ids[4])));
    const QVector<quint64> opened = shownTiles()->tabIds.mid(1);
    tiles->untileAll();
    for (quint64 id : opened) browser.closeTab(indexOf(id));
    CHECK(waitUntil([&] { return browser.tabCount() == tabsBefore; }));
    std::cout << "PASS Open link in split tab (link and bookmark menus) opens new tiles 2->3->4, disabled when full"
              << std::endl;
  }

  // no Döşe where tiling is unavailable (private/web app windows share this check)
  GeckoSessionTestAccess::tiling(session, false);
  CHECK(!menuAction(ids[1], QStringLiteral("tab.context.tile")));
  std::cout << "PASS no Döşe where tiling is unavailable" << std::endl;
  // ... and no "Open link in split tab" either
  CHECK(!browser.canOpenInNewTile() && !browser.openUrlInNewTile(QUrl(QStringLiteral("https://split5.fake.test/"))));
  CHECK(!popupAction(linkMenu(QUrl(QStringLiteral("https://split5.fake.test/"))), linkSplit, false).found);
  CHECK(!popupAction(bookmarkMenu(QUrl(QStringLiteral("https://split5.fake.test/"))), bookmarkSplit, false).found);
  std::cout << "PASS no Open link in split tab where tiling is unavailable" << std::endl;

  browser.close();
  CHECK(waitUntil([&] { return !session->hostIsRunning(); }));
  EngineBackend::shutdown();
  return 0;
}

// PDF viewer and page printing: a page's window.print() (or the PDF
// viewer's print button) opens DaliNira's print dialog for the shown tab
// only, and never a second one while one is open.
// 6 s of a tone far below hearing.
QByteArray quietWav() {
  constexpr int rate = 8000, seconds = 6;
  QByteArray wav;
  QDataStream out(&wav, QIODevice::WriteOnly);
  out.setByteOrder(QDataStream::LittleEndian);
  const quint32 bytes = rate * seconds * 2;
  out.writeRawData("RIFF", 4);
  out << quint32(36 + bytes);
  out.writeRawData("WAVEfmt ", 8);
  out << quint32(16) << quint16(1) << quint16(1) << quint32(rate) << quint32(rate * 2) << quint16(2) << quint16(16);
  out.writeRawData("data", 4);
  out << bytes;
  for (int i = 0; i < rate * seconds; ++i) out << qint16((i / 10) % 2 ? 12 : -12);
  return wav;
}

// --customize-layout, real Gecko: on every page of the New Tab's customization
// panel no text and control may cover each other, in every language, in narrow
// windows and with large text. The page's markup is served on loopback and
// measured in frames of several sizes; the results come back as a request.
int runCustomizeLayout(BrowserProfileService &profile, const QString &base) {
  const QStringList languages{"tr", "en", "fr", "ar"};
  QHash<QByteArray, QByteArray> pages;
  auto &i18n = dalinira::i18n::LanguageManager::instance();
  for (const QString &language : languages) {
    i18n.setLanguagePreference(language);
    pages.insert("/panel/" + language.toLatin1(),
                 newTabHtml(QStringLiteral("Google"), {}, {}, 0, true, {}, NewTabTransport::GeckoDocument).toUtf8());
  }
  i18n.setLanguagePreference(QStringLiteral("tr"));
  pages.insert("/", R"HTML(<!doctype html><meta charset="utf-8"><title>layout</title><script>
const found = [];
const round = r => [r.left, r.top, r.right, r.bottom].map(Math.round).join(',');
function visible(element) {
  for (let e = element; e; e = e.parentElement) {
    const style = e.ownerDocument.defaultView.getComputedStyle(e);
    if (style.display === 'none' || style.visibility === 'hidden' || Number(style.opacity) === 0) return false;
  }
  return true;
}
// What is seen of a rectangle inside its scrolling and clipping boxes.
function clipped(rect, element, root) {
  let {left, top, right, bottom} = rect;
  for (let e = element; e && e !== root; e = e.parentElement) {
    if (e.ownerDocument.defaultView.getComputedStyle(e).overflowX === 'visible') continue;
    const box = e.getBoundingClientRect();
    left = Math.max(left, box.left); right = Math.min(right, box.right);
    top = Math.max(top, box.top); bottom = Math.min(bottom, box.bottom);
  }
  return {left, top, right, bottom};
}
function measure(doc, root, where) {
  const items = [];
  const controls = 'button,select,.switch,input[type=range],input[type=radio],input[type=color],input[type=text]';
  for (const element of root.querySelectorAll(controls))
    if (visible(element)) items.push({element, control: true, rect: clipped(element.getBoundingClientRect(), element.parentElement, root), name: element.textContent.trim() || element.id || element.className});
  const walker = doc.createTreeWalker(root, 4);
  while (walker.nextNode()) {
    const node = walker.currentNode, element = node.parentElement;
    if (!node.data.trim() || !visible(element) || element.closest('svg,option')) continue;
    const range = doc.createRange(); range.selectNodeContents(node);
    for (const rect of range.getClientRects()) items.push({element, node, rect: clipped(rect, element, root), name: node.data.trim()});
  }
  const real = items.filter(i => i.rect.right - i.rect.left > 1 && i.rect.bottom - i.rect.top > 1);
  const report = (kind, a, b) => found.push(`${where} ${kind}: "${a.name.slice(0, 40)}" [${round(a.rect)}] / "${b.name.slice(0, 40)}" [${round(b.rect)}]`);
  const body = root.getBoundingClientRect();
  real.forEach((a, i) => {
    if (a.rect.right > body.right + 1 || a.rect.left < body.left - 1) report('outside', a, {name: 'panel', rect: body});
    // (An arrow's line is taller than the arrow.)
    const button = a.node && a.name.length > 1 && a.element.closest('button');
    if (button) {
      const b = button.getBoundingClientRect();
      if (a.rect.left < b.left - 1 || a.rect.right > b.right + 1 || a.rect.top < b.top - 2 || a.rect.bottom > b.bottom + 2)
        report('spills', a, {name: 'its button', rect: b});
    }
    for (const b of real.slice(i + 1)) {
      if (a.node && a.node === b.node || a.element.contains(b.element) && !b.node === !a.node && a.element !== b.element && a.control || a.control && a.element.contains(b.element) || b.control && b.element.contains(a.element)) continue;
      const width = Math.min(a.rect.right, b.rect.right) - Math.max(a.rect.left, b.rect.left);
      const height = Math.min(a.rect.bottom, b.rect.bottom) - Math.max(a.rect.top, b.rect.top);
      if (width > 2 && height > 3) report('covers', a, b);
    }
  });
  return real.length;
}
async function run() {
  let checked = 0, panels = 0;
  for (const language of ['tr', 'en', 'fr', 'ar']) for (const width of [1280, 700, 500, 340]) for (const scale of [1, 1.5]) {
    const frame = document.createElement('iframe');
    frame.style.cssText = `border:0;width:${width}px;height:900px`;
    frame.src = '/panel/' + language;
    await new Promise(resolve => { frame.onload = resolve; document.body.append(frame); });
    const doc = frame.contentDocument;
    doc.getElementById('customization-overlay').hidden = false;
    const modal = doc.getElementById('customization-modal');
    if (scale !== 1) {
      const sizes = [...modal.querySelectorAll('*')].map(e => [e, parseFloat(frame.contentWindow.getComputedStyle(e).fontSize)]);
      for (const [e, size] of sizes) e.style.fontSize = size * scale + 'px';
    }
    const views = [...doc.querySelectorAll('#customization-modal .category-panel')];
    const main = doc.getElementById('customize-main-view');
    const all = main ? [main, ...views] : views;
    for (const view of all) {
      for (const other of all) other.hidden = other !== view;
      doc.getElementById('customize-subpanel-view').hidden = view === main;
      // The parts of a page that open on demand are measured too.
      for (const part of view.querySelectorAll('[hidden]')) part.hidden = false;
      // A scrolled page: every row gets its place.
      const count = measure(doc, modal, `${language} ${width}px x${scale} ${view.dataset.categoryPanel || 'main'}`);
      if (count) panels++;
      checked += count;
    }
    frame.remove();
  }
  await fetch('/result', {method: 'POST', body: `${panels} ${checked}\n` + found.join('\n')});
}
addEventListener('load', () => run().catch(error => fetch('/result', {method: 'POST', body: 'ERROR ' + error + error.stack})));
</script><body>)HTML");
  QTcpServer server;
  QByteArray result;
  bool answered = false;
  CHECK(server.listen(QHostAddress::LocalHost, 0));
  QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
    while (QTcpSocket *socket = server.nextPendingConnection()) {
      auto request = std::make_shared<QByteArray>();
      QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
      QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket, request] {
        *request += socket->readAll();
        const qsizetype head = request->indexOf("\r\n\r\n");
        if (head < 0) return;
        const QByteArray target = request->split(' ').value(1);
        QByteArray body = pages.value(target);
        if (target == "/result") {
          const auto length = QRegularExpression(QStringLiteral("content-length: (\\d+)"), QRegularExpression::CaseInsensitiveOption)
                                  .match(QString::fromLatin1(request->left(head)));
          if (request->size() - head - 4 < length.captured(1).toLongLong()) return;
          result = request->mid(head + 4);
          answered = true;
        }
        socket->write((body.isEmpty() && !answered ? "HTTP/1.1 404 No" : "HTTP/1.1 200 OK") +
                      QByteArray("\r\nConnection: close\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: ") +
                      QByteArray::number(body.size()) + "\r\n\r\n" + body);
        socket->disconnectFromHost();
      });
    }
  });
  TabManager tabs;
  SessionStore store(base + QStringLiteral("/layout-session.json"));
  BrowserServices services;
  services.profileService = &profile;
  services.tabManager = &tabs;
  services.sessionStore = &store;
  BrowserWindow browser(services);
  browser.resize(1400, 1000);
  browser.show();
  CHECK(browser.addNewTab(QUrl(QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()))) >= 0);
  CHECK(waitUntil([&] { return answered; }, 90000));
  const QList<QByteArray> lines = result.split('\n');
  const QList<QByteArray> counts = lines.first().split(' ');
  for (qsizetype i = 1; i < lines.size() && i <= 400; ++i) std::cerr << lines[i].constData() << std::endl;
  std::cout << "customization panel: " << lines.first().constData() << " (pages, parts), " << lines.size() - 1 << " lines" << std::endl;
  // 4 languages, 4 widths, 2 text sizes, 7 pages.
  CHECK(counts.size() == 2 && counts[0].toInt() == 32 * 7 && counts[1].toInt() > 5000);
  CHECK(lines.size() == 2 && lines[1].isEmpty());
  std::cout << "PASS no text or control covers another on the customization pages" << std::endl;
  browser.close();
  EngineBackend::shutdown();
  return 0;
}

// --local-media-playback, real Gecko host: a file the user opens really plays,
// without another click, and its time reaches the end; with sound effects off
// and with effects that never become ready.
int runLocalMediaPlayback(BrowserProfileService &profile, GeckoSession *session, const QString &base) {
  // Without a sound server the engine refuses to play sound.
  QProcess server;
  server.start(QStringLiteral("pactl"), {"info"});
  if (!server.waitForFinished(5000) || server.exitCode() != 0) {
    std::cout << "SKIPPED no sound server" << std::endl;
    EngineBackend::shutdown();
    return 77;
  }
  const auto playing = [session](const QPointer<EngineView> &view) {
    auto *gecko = qobject_cast<GeckoEngineView *>(view.data());
    const auto *hostView = gecko ? session->view(gecko->hostTabId()) : nullptr;
    return hostView && hostView->isMediaInUse();
  };
  const QString path = base + QStringLiteral("/song.wav");
  QFile file(path);
  CHECK(file.open(QIODevice::WriteOnly) && file.write(quietWav()) > 0);
  file.close();
  TabManager tabs;
  SessionStore store(base + QStringLiteral("/playback-session.json"));
  WebAudioEffectsController effects;
  BrowserServices services;
  services.profileService = &profile;
  services.tabManager = &tabs;
  services.sessionStore = &store;
  services.audioEffects = &effects;
  BrowserWindow browser(services);
  browser.resize(1000, 700);
  browser.show();
  for (const bool on : {false, true}) {
    effects.setEnabled(on);
    const auto request = LocalMediaRouting::chosenFileRequest(path);
    CHECK(request);
    const int index = browser.openLocalMedia(*request);
    CHECK(index >= 0);
    QPointer<EngineView> view = browser.tabInfo(index).engineView;
    CHECK(waitUntil([&] { return playing(view); }, 40000));
    QElapsedTimer played;
    played.start();
    CHECK(waitUntil([&] { return !playing(view); }, 15000));
    // Six seconds of media.
    CHECK(played.elapsed() > 4500 && played.elapsed() < 9000);
    std::cout << "PASS a local file plays to its end, effects " << (on ? "on" : "off") << " (" << played.elapsed()
              << " ms after its start was reported)" << std::endl;
    browser.closeTab(index);
  }
  // Formats the engine cannot play are converted meanwhile: repackaged (TS),
  // sound only (MKV with AC-3), encoded (AVI, WMV), and music (WMA).
  const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
  if (ffmpeg.isEmpty()) std::cout << "SKIPPED conversion: no ffmpeg" << std::endl;
  const QList<std::pair<QString, QStringList>> formats{
      {"clip.ts", {"-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac"}},
      {"clip.mkv", {"-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "ac3"}},
      {"clip.avi", {"-c:v", "mpeg4", "-c:a", "libmp3lame"}},
      {"clip.wmv", {"-c:v", "wmv2", "-c:a", "wmav2"}},
      {"tune.wma", {"-vn", "-c:a", "wmav2"}}};
  for (const auto &[name, codecs] : formats) {
    if (ffmpeg.isEmpty()) break;
    const QString clip = base + QLatin1Char('/') + name;
    QProcess encoder;
    encoder.start(ffmpeg, QStringList{"-nostdin", "-v", "error", "-f", "lavfi", "-i", "testsrc=s=320x240:r=10:d=6", "-f", "lavfi",
                                      "-i", "sine=duration=6", "-af", "volume=0.001"} + codecs + QStringList{clip});
    CHECK(encoder.waitForFinished(20000) && encoder.exitCode() == 0);
    const auto request = LocalMediaRouting::chosenFileRequest(clip);
    CHECK(request);
    const int index = browser.openLocalMedia(*request);
    CHECK(index >= 0);
    QPointer<EngineView> view = browser.tabInfo(index).engineView;
    CHECK(waitUntil([&] { return playing(view); }, 20000));
    QElapsedTimer played;
    played.start();
    CHECK(waitUntil([&] { return !playing(view); }, 15000));
    std::cout << name.toStdString() << " played for " << played.elapsed() << " ms" << std::endl;
    if (played.elapsed() < 4500) {
      // The change from the file itself to its conversion may be reported as a
      // short stop.
      CHECK(waitUntil([&] { return playing(view); }, 2000));
      CHECK(waitUntil([&] { return !playing(view); }, 15000));
    }
    CHECK(played.elapsed() > 4500 && played.elapsed() < 9000);
    std::cout << "PASS " << name.toStdString() << " is converted and plays to its end" << std::endl;
    browser.closeTab(index);
  }
  browser.close();
  EngineBackend::shutdown();
  return 0;
}

// 40 inaudible seconds: ten with a bass tone only, then a high tone that comes
// and goes twice a second.
QByteArray barsWav() {
  constexpr int rate = 16000, seconds = 40;
  QByteArray wav;
  QDataStream out(&wav, QIODevice::WriteOnly);
  out.setByteOrder(QDataStream::LittleEndian);
  const quint32 bytes = rate * seconds * 2;
  out.writeRawData("RIFF", 4);
  out << quint32(36 + bytes);
  out.writeRawData("WAVEfmt ", 8);
  out << quint32(16) << quint16(1) << quint16(1) << quint32(rate) << quint32(rate * 2) << quint16(2) << quint16(16);
  out.writeRawData("data", 4);
  out << bytes;
  for (int i = 0; i < rate * seconds; ++i) {
    const double t = double(i) / rate;
    const double sound = t < 10 ? std::sin(2 * M_PI * 60 * t) : std::sin(2 * M_PI * 5000 * t) * (std::fmod(t, 0.5) < 0.25);
    out << qint16(std::lround(30 * sound));
  }
  return wav;
}

// What the player's page does, watched from inside: the rectangles of every
// picture, the requests, and the element's own time.
const char kBarsProbe[] = R"HTML(<script>(() => {
  // Without a window the engine refreshes the page about once a second only.
  if (@@OFFSCREEN@@) {
    window.requestAnimationFrame = next => setTimeout(() => next(performance.now()), 10);
    window.cancelAnimationFrame = clearTimeout;
  }
  const rects = [];
  let pictures = 0, shot = [];
  const fill = CanvasRenderingContext2D.prototype.fillRect;
  CanvasRenderingContext2D.prototype.fillRect = function(...a) {
    if (a[2] === this.canvas.width) { ++pictures; shot = rects.splice(0); } else rects.push(a);
    return fill.apply(this, a);
  };
  const get = window.fetch;
  let levels = 0;
  window.fetch = function(url, options) { if (String(url).includes('/levels')) ++levels; return get.call(this, url, options); };
  const wait = ms => new Promise(resolve => setTimeout(resolve, ms));
  const tell = async (name, value = '') => (await get('report/' + name, {method: 'POST', body: JSON.stringify(value)})).text();
  const failed = [], errors = [];
  addEventListener('error', event => errors.push(event.message + ' ' + event.lineno));
  addEventListener('unhandledrejection', event => errors.push(String(event.reason)));
  const check = (ok, what, more) => { if (!ok) failed.push(what + ' ' + JSON.stringify(more === undefined ? null : more)); };
  // The heights now: of the middle bar and of the highest other one.
  const now = () => {
    const middle = document.getElementById('bars').width / 2;
    const bars = (rects.length ? rects : shot).filter(r => r[3] > 0 && r[1] + r[3] === document.getElementById('bars').height);
    const own = bars.find(r => r[0] < middle && r[0] + r[2] > middle);
    const side = bars.filter(r => r !== own);
    const uneven = side.filter(r => !side.some(o => o[0] + o[2] === 2 * middle - r[0] && o[3] === r[3]));
    return {middle: own ? own[3] : 0, side: Math.max(0, ...side.map(r => r[3])), uneven: uneven.length};
  };
  const watch = async (ms) => {
    const from = pictures, seen = [];
    for (const end = performance.now() + ms; performance.now() < end; await wait(40)) seen.push(now());
    return {pictures: pictures - from, middle: Math.max(...seen.map(s => s.middle)), side: Math.max(...seen.map(s => s.side)),
            low: Math.min(...seen.map(s => Math.max(s.middle, s.side))), uneven: Math.max(...seen.map(s => s.uneven))};
  };
  const choose = what => document.querySelector(`#bars-menu [data-choice="${what}"]`).click();
  async function run() {
    const m = document.getElementById('media'), button = document.getElementById('c-bars-btn'), canvas = document.getElementById('bars');
    const toggle = () => choose('shown');
    const until = async (test, what, ms = 15000) => {
      for (const end = performance.now() + ms; performance.now() < end; await wait(30)) if (test()) return;
      check(false, 'waited for ' + what, {time: m.currentTime, paused: m.paused, now: now(), pictures, levels, on: document.body.className, hidden: document.hidden, canvas: [canvas.width, canvas.height], last: shot.length, errors});
    };
    const advance = async (what, factor = 1) => {
      const time = m.currentTime, at = performance.now();
      const seen = await watch(1200);
      const played = m.currentTime - time, passed = (performance.now() - at) / 1000 * factor;
      check(Math.abs(played - passed) < 0.35 * factor, what + ': the sound does not run evenly', {played, passed});
      return seen;
    };
    await until(() => m.currentTime > 1 && now().middle > 0, 'playing bars', 4000);
    if (failed.length) return;
    check(!button.hidden && button.classList.contains('active'), 'the button is not on');
    // Some fifteen seconds after its start the engine once lets everything wait
    // for two or three seconds, with and without bars.
    while (performance.now() < 22000) await wait(100);
    m.currentTime = 1;
    await until(() => m.currentTime > 1.5, 'the start');
    let seen = await advance('bass');
    check(seen.pictures > 12 && seen.middle > 20 && seen.middle > 1.2 * seen.side, 'the bass is not in the middle', seen);
    check(seen.uneven === 0, 'left and right differ', seen);
    await tell('effects-on');
    await wait(600);  // the sound takes its new way
    seen = await advance('effects on');
    check(seen.pictures > 12 && seen.low > 20, 'no bars with effects', seen);
    await tell('effects-off');
    seen = await advance('effects off');
    check(seen.pictures > 12 && seen.low > 20, 'no bars after the effects', seen);

    m.pause();
    await wait(60);
    const falling = now().middle;
    await wait(1500);
    check(falling > 0 && now().middle === 0 && now().side === 0, 'the bars do not come down', {falling, rest: now()});
    let asked = levels;
    seen = await watch(1000);
    check(seen.pictures === 0 && levels === asked, 'work while paused', seen);
    const kept = () => canvas.width * canvas.height;
    check(kept() === 1, 'memory kept while paused', kept());
    m.play();
    seen = await advance('after a pause');
    check(seen.middle > 20 && seen.pictures < 50, 'no bars after a pause', seen);

    m.currentTime = 12;
    await wait(700);
    seen = await watch(1200);
    check(seen.side > 20 && seen.side > 2 * seen.middle && seen.low < seen.side / 2, 'no beat after a jump', seen);
    m.playbackRate = 2;
    await wait(200);
    seen = await advance('double speed', 2);
    check(seen.side > 20 && seen.low < seen.side / 2, 'no beat at double speed', seen);
    m.playbackRate = 1;
    m.muted = true;
    await wait(1500);
    seen = await advance('muted');
    check(seen.pictures === 0, 'work while muted', seen);
    check(kept() === 1, 'memory kept while muted', kept());
    m.muted = false;
    seen = await advance('heard again');
    check(seen.side > 20, 'no bars after muting', seen);
    // From one answer to the next one.
    await until(() => levels > 1 && m.currentTime > 21, 'the next part', 20000);
    seen = await watch(1200);
    check(seen.side > 20 && seen.pictures > 12, 'no bars in the next part', seen);

    toggle();
    await wait(100);
    asked = levels;
    seen = await advance('switched off');
    check(seen.pictures === 0 && levels === asked && getComputedStyle(canvas).display === 'none' && kept() === 1, 'work while switched off', seen);
    m.currentTime = 2;
    await wait(500);
    check(levels === asked, 'reads while switched off');
    toggle();
    await wait(500);
    seen = await advance('switched on');
    check(seen.middle > 20, 'no bars after switching on', seen);

    await tell('hide');
    await until(() => document.hidden, 'a hidden page');
    await wait(300);
    asked = levels;
    const drawn = pictures, time = m.currentTime;
    await wait(2500);
    check(kept() === 1 && pictures === drawn && levels === asked, 'work while hidden', {pictures: pictures - drawn, levels: levels - asked});
    check(m.currentTime - time > 1.8, 'the sound stopped while hidden', m.currentTime - time);
    await tell('show');
    await until(() => !document.hidden, 'a shown page');
    await wait(400);
    seen = await watch(800);
    check(seen.pictures > 8 && seen.side + seen.middle > 20, 'no bars after coming back', seen);

    // Every style in every colour, looked at as it is drawn.
    m.currentTime = 1;
    await wait(700);
    const look = (part = 1) => {
      const height = canvas.height, width = Math.round(canvas.width * part), data = canvas.getContext('2d').getImageData(0, 0, width, height).data;
      const on = (x, y) => { const i = 4 * (y * width + x); return Math.abs(data[i] - 13) + Math.abs(data[i + 1] - 19) + Math.abs(data[i + 2] - 25) > 60; };
      const sum = [0, 0, 0];
      let lit = 0, upper = 0, mirrored = 0, folded = 0;
      for (let y = 0; y < height; ++y) for (let x = 0; x < width; x += 3) if (on(x, y)) {
        ++lit; if (y < height / 2) ++upper;
        if (on(width - 1 - x, y)) ++mirrored;
        if (on(x, Math.min(height - 1, Math.max(0, 2 * Math.round(height / 2) - 1 - y)))) ++folded;
        for (let k = 0; k < 3; ++k) sum[k] += data[4 * (y * width + x) + k];
      }
      return {lit, upper: upper / lit, mirrored: mirrored / lit, folded: folded / lit, colour: sum.map(v => Math.round(v / lit))};
    };
    for (const style of ['bars', 'led', 'turbine', 'center']) {
      choose('style/' + style);
      const colours = [];
      for (const palette of ['blue', 'traffic', 'purple', 'orange', 'white', 'rainbow']) {
        // (Chosen in the equalizer; the page hears of it.)
        await tell('palette-' + palette);
        await wait(400);
        const seen = look();
        check(seen.lit > 100, 'nothing drawn for ' + style + ' ' + palette, seen);
        check((seen.mirrored > 0.97) === (style === 'center') && (seen.folded > 0.97) === (style === 'turbine'), 'wrong shape for ' + style, seen);
        check(!colours.some(c => c.every((v, k) => Math.abs(v - seen.colour[k]) < 8)), 'the same colour twice in ' + style + ' ' + palette, [colours, seen.colour]);
        colours.push(seen.colour);
      }
      // (At one end only: all of it together always has every colour.)
      const before = look(0.1).colour;
      await wait(1700);
      const after = look(0.1).colour;
      check(before.some((v, k) => Math.abs(v - after[k]) > 25), 'the rainbow stands still in ' + style, [before, after]);
      check([...document.querySelectorAll('#bars-menu [aria-checked="true"]')].map(e => e.dataset.choice).join() === 'shown,style/' + style, 'wrong marks in the menu');
      check(!document.querySelector('#bars-menu [data-choice^="palette"]'), 'colours in the menu');
    }
    // The processor's work with and without bars, for the record.
    m.currentTime = 11;
    await wait(1500);
    await tell('cpu/start'); await wait(5000); await tell('cpu/on');
    // How long the sound needs after a jump, with and without bars.
    const jump = async to => {
      const at = performance.now();
      m.currentTime = to;
      while (!(m.currentTime > to + 0.02 && !m.seeking) && performance.now() - at < 8000) await wait(10);
      return Math.round(performance.now() - at);
    };
    const jumps = {on: [], off: []};
    for (const to of [3, 22, 7, 15]) { jumps.on.push(await jump(to)); await wait(300); }
    toggle(); m.currentTime = 11;
    await wait(1500);
    await tell('cpu/start'); await wait(5000); await tell('cpu/off');
    for (const to of [3, 22, 7, 15]) { jumps.off.push(await jump(to)); await wait(300); }
    await tell('note', jumps);
    check(m.volume === 1 && !m.muted && m.playbackRate === 1, 'the element was changed');
  }
  addEventListener('load', () => run().catch(error => failed.push('ERROR ' + error + error.stack)).then(() => tell('end', failed)));
})();</script>)HTML";

// Live sound: a beat is seen as soon as the browser plays it.
const char kLiveProbe[] = R"HTML(<script>(() => {
  if (@@OFFSCREEN@@) {
    window.requestAnimationFrame = next => setTimeout(() => next(performance.now()), 10);
    window.cancelAnimationFrame = clearTimeout;
  }
  let shot = [], highest = 0, levels = 0;
  const fill = CanvasRenderingContext2D.prototype.fillRect;
  CanvasRenderingContext2D.prototype.fillRect = function(...a) {
    if (a[2] === this.canvas.width) shot = []; else if (a[1] + a[3] === this.canvas.height) { shot.push(a[3]); highest = Math.max(...shot); }
    return fill.apply(this, a);
  };
  const get = window.fetch;
  window.fetch = function(url, options) { if (String(url).includes('/levels')) ++levels; return get.call(this, url, options); };
  const wait = ms => new Promise(resolve => setTimeout(resolve, ms));
  const tell = async (name, value = '') => (await get('report/' + name, {method: 'POST', body: JSON.stringify(value)})).text();
  const failed = [];
  const check = (ok, what, more) => { if (!ok) failed.push(what + ' ' + JSON.stringify(more === undefined ? null : more)); };
  async function run() {
    const m = document.getElementById('media'), canvas = document.getElementById('bars');
    for (let i = 0; i < 200 && !(m.currentTime > 0.5); ++i) await wait(50);
    check(m.currentTime > 0.5, 'it does not play');
    await tell('silence');
    await wait(1200);
    check(levels === 0, 'the file is read although there is live sound', levels);
    for (let i = 0; i < 8; ++i) {
      highest = 0;
      await tell('beat');
      const from = performance.now();
      let last = from, gap = 0;
      while (highest < canvas.height * 0.5 && performance.now() - from < 2000) { await wait(2); const now = performance.now(); gap = Math.max(gap, now - last); last = now; }
      check(highest >= canvas.height * 0.5, 'no beat', [highest, canvas.height]);
      await tell('seen', Math.round(gap));
      await tell('silence');
      await wait(900);
    }
    m.pause();
    await wait(1500);
    check(canvas.width === 1, 'work while paused');
    await tell('paused');
    m.play();
    await wait(700);
    await tell('off');
    await wait(1500);
    check(levels > 0 && canvas.width > 1, 'no bars from the file once the effects are off', [levels, canvas.width]);
    await tell('off-seen');
  }
  addEventListener('load', () => run().catch(error => failed.push('ERROR ' + error + error.stack)).then(() => tell('end', failed)));
})();</script>)HTML";

// The player in frames of several sizes: nothing covers anything, all of it fits.
const char kBarsSizes[] = R"HTML(<!doctype html><meta charset="utf-8"><body><script>
const failed = [];
async function run() {
  for (const [width, height] of [[1860, 960], [1000, 700], [800, 560], [620, 440], [420, 380]]) {
    const frame = document.createElement('iframe'), size = width + 'x' + height;
    frame.style.cssText = `border:0;width:${width}px;height:${height}px`;
    frame.src = 'plain';
    await new Promise(resolve => { frame.onload = resolve; document.body.append(frame); });
    const doc = frame.contentDocument;
    for (let i = 0; i < 100 && !doc.body.classList.contains('bars-on'); ++i) await new Promise(resolve => setTimeout(resolve, 50));
    const parts = [...doc.querySelectorAll('.player-top-header,.art,.title,.kind,.media-controls-bar,.external-btn,#bars')]
        .map(e => e.getBoundingClientRect()).filter(b => b.height > 0), bars = parts[parts.length - 1], view = doc.documentElement;
    for (let i = 1; i < parts.length; ++i)
      if (parts[i].top < parts[i - 1].bottom - 0.5) failed.push(`covered at ${size}: ${i} ${parts[i - 1].bottom} ${parts[i].top}`);
    // The open list: below its button, on the right, over neither the controls nor the bars.
    doc.getElementById('c-list-btn').click();
    const list = doc.getElementById('list-box').getBoundingClientRect(), open = doc.getElementById('open-btn').getBoundingClientRect();
    if (!(list.height > 60) || list.top < open.bottom || list.right > width || list.right < width - 40 || list.bottom > height) failed.push(`wrong list at ${size}: ${JSON.stringify(list)}`);
    const bar = doc.querySelector('.media-controls-bar').getBoundingClientRect();
    if (width >= 800 && bar.left < list.right && bar.right > list.left && bar.top < list.bottom && bar.bottom > list.top)
      failed.push(`the list covers the controls at ${size}`);
    if (width >= 800 && bars.top < list.bottom) failed.push(`the list covers the bars at ${size}: ${list.bottom} ${bars.top}`);
    if (doc.defaultView.getComputedStyle(doc.getElementById('list-box')).backgroundColor.indexOf('rgba') !== 0) failed.push('the list is not see-through');
    if (view.scrollHeight > height || view.scrollWidth > width) failed.push(`does not fit at ${size}: ${view.scrollWidth}x${view.scrollHeight}`);
    if (parts.length < 4 || bars.width < width * 0.85 || bars.height < 60) failed.push(`wrong bars at ${size}: ${parts.length} ${bars.width}x${bars.height}`);
    frame.remove();
  }
}
addEventListener('load', () => run().catch(error => failed.push('ERROR ' + error + error.stack))
    .then(() => fetch('report/end', {method: 'POST', body: JSON.stringify(failed)})));
</script>)HTML";

// The list, used as a person does. The browser's side adds files on request.
const char kListProbe[] = R"HTML(<script>(() => {
  // Without a window the engine refreshes the page about once a second only.
  window.requestAnimationFrame = next => setTimeout(() => next(performance.now()), 10);
  window.cancelAnimationFrame = clearTimeout;
  const get = window.fetch, posts = [], actions = {};
  window.fetch = function(url, options) { if (options && options.method === 'POST') posts.push(String(url)); return get.call(this, url, options); };
  const wait = ms => new Promise(resolve => setTimeout(resolve, ms));
  const tell = async (name, value = '') => (await get('report/' + name, {method: 'POST', body: JSON.stringify(value)})).text();
  const failed = [], errors = [];
  addEventListener('error', event => { if (event.message) errors.push(event.message + ' ' + event.lineno); });
  addEventListener('unhandledrejection', event => errors.push(String(event.reason)));
  const set = navigator.mediaSession.setActionHandler.bind(navigator.mediaSession);
  navigator.mediaSession.setActionHandler = (name, act) => { actions[name] = act; set(name, act); };
  const check = (ok, what, more) => { if (!ok) failed.push(what + ' ' + JSON.stringify(more === undefined ? null : more)); };
  const $ = id => document.getElementById(id);
  const rows = () => [...document.querySelectorAll('#list .row')];
  const titles = () => rows().map(row => row.querySelector('.row-title').textContent);
  const at = () => rows().findIndex(row => row.classList.contains('playing'));
  const status = () => ({at: at(), titles: titles(), time: $('media').currentTime, paused: $('media').paused, src: $('media').getAttribute('src'),
                         body: document.body.className, problem: [$('error').hidden, $('play-error').hidden], message: $('message').textContent, errors});
  const until = async (test, what, ms = 15000) => {
    for (const end = performance.now() + ms; performance.now() < end; await wait(30)) if (test()) return true;
    check(false, 'waited for ' + what, status());
    return false;
  };
  const m = () => $('media'), plays = n => at() === n && !m().paused && m().currentTime > 0.15;
  async function run() {
    const element = m();
    await until(() => $('downloads').textContent.length > 0, 'the downloads');
    check(document.body.classList.contains('library') && $('list-box').hidden, 'the empty page is wrong', status());
    check($('open-btn').getBoundingClientRect().right <= $('header-effects-btn').getBoundingClientRect().left, 'the Open button is not left of the effects button');
    $('open-btn').click();
    check(!$('open-menu').hidden && $('open-menu').querySelectorAll('button').length === 2, 'the Open menu is wrong');
    $('add-files').click();
    await until(() => posts.includes('add/files') && $('open-menu').hidden, 'the file dialog');
    // Ten files: the first plays, the list shows itself on the right below the button.
    await tell('add/ten');
    if (!await until(() => rows().length === 10 && plays(0), 'the first of ten')) return;
    const list = $('list-box').getBoundingClientRect();
    check(!$('list-box').hidden && list.right > innerWidth - 40 && list.top >= $('open-btn').getBoundingClientRect().bottom && list.left > innerWidth / 3,
          'the list is not below the button on the right', list);
    check(titles()[2].includes('<img') && !window.hacked && !document.querySelector('#list img, #list script'), 'a file name became markup', titles());
    check($('c-prev-btn').disabled && !$('c-next-btn').disabled && !actions.previoustrack && actions.nexttrack, 'wrong buttons at the start');
    m().volume = 0.5;
    $('c-next-btn').click();
    await until(() => plays(1), 'the next button');
    rows()[2].querySelector('.row-play').click();
    await until(() => plays(2), 'a click in the list');
    check($('title').textContent === titles()[2] && !window.hacked && !document.querySelector('#title *'), 'the title is not plain text');
    $('c-prev-btn').click();
    await until(() => plays(1), 'the previous button');
    await tell('media/next');
    await until(() => plays(2), 'the desktop\'s next button');
    await tell('media/previous');
    await until(() => plays(1), 'the desktop\'s previous button');
    check(m() === element && m().volume === 0.5, 'the sound settings changed with the song');

    // By itself to the next one.
    m().currentTime = 5.2;
    await until(() => plays(2), 'the next song by itself', 6000);
    // Adding does not interrupt.
    let time = m().currentTime, before = posts.length;
    await tell('add/more');
    await until(() => rows().length === 14 && !$('message').hidden && $('message').textContent.includes('1'), 'the added files');
    check(at() === 2 && !m().paused && m().currentTime >= time && !posts.slice(before).some(p => p.startsWith('play/')), 'adding interrupted the song', status());
    // Taken out: another one, then the one that plays.
    rows()[0].querySelector('.row-remove').click();
    await until(() => rows().length === 13 && plays(1), 'a removed song');
    const next = titles()[2];
    rows()[1].querySelector('.row-remove').click();
    await until(() => rows().length === 12 && plays(1) && titles()[1] === next, 'the song after the removed one');

    // Song, broken file, video, song: marked, passed over, and the bars only for songs.
    await tell('effects-on');
    rows()[7].querySelector('.row-play').click();
    await until(() => plays(7) && document.body.classList.contains('bars-on'), 'the last good song');
    check(m() === element, 'another element');
    m().currentTime = 5.2;
    await until(() => plays(9), 'the video after the broken file', 25000);
    check(rows()[8].classList.contains('failed') && document.body.classList.contains('video-mode') && !document.body.classList.contains('bars-on') &&
          $('c-bars-btn').hidden && getComputedStyle($('bars')).display === 'none', 'wrong page for a video', status());
    $('c-next-btn').click();
    await until(() => plays(10) && document.body.classList.contains('audio-mode') && document.body.classList.contains('bars-on') && $('bars').width > 1, 'bars after the video');
    await tell('effects-off');
    // The last one is broken too: marked, and everything stops.
    m().currentTime = 5.2;
    await until(() => rows()[11].classList.contains('failed'), 'the broken last file', 25000);
    await wait(500);
    before = posts.length;
    await wait(2500);
    check(posts.length === before && m().paused && $('c-next-btn').disabled && !actions.nexttrack && !$('error').hidden, 'no end after a broken last file', posts.slice(before));
    // Only broken files.
    await tell('clear-broken');
    await until(() => rows().length === 2 && rows().every(row => row.classList.contains('failed')), 'two broken files', 40000);
    before = posts.length;
    await wait(2500);
    check(posts.length === before, 'an endless loop', posts.slice(before));

    $('downloads-btn').click();
    check(document.body.classList.contains('library') && getComputedStyle($('list-box')).display === 'none', 'the downloads do not show');
    $('downloads-btn').click();
    check(!document.body.classList.contains('library'), 'the player does not come back');
    $('list-clear').click();
    await until(() => rows().length === 0 && document.body.classList.contains('library') && !m().getAttribute('src'), 'the empty list');
    check($('bars').width === 1, 'memory kept by an empty list');
    // Nothing but numbers of the list.
    for (const bad of ['i/1/media', 'i/9999/media', 'i/' + encodeURIComponent('/etc/passwd') + '/media', 'media?path=/etc/passwd'])
      check((await get(bad)).status === 404, 'served ' + bad);
    for (const bad of ['play/9999', 'play/' + encodeURIComponent('/etc/passwd'), 'add?path=/etc/passwd'])
      check((await get(bad, {method: 'POST', headers: {'X-DaliNira-Player': '1'}})).status === 404, 'accepted ' + bad);
    check(errors.length === 0, 'script errors', errors);
  }
  addEventListener('load', () => run().catch(error => failed.push('ERROR ' + error + error.stack)).then(() => tell('end', failed)));
})();</script>)HTML";

// Processor time of this process and everything it started, in seconds, by name.
QMap<QString, double> processorSeconds() {
  QHash<qint64, std::pair<qint64, double>> all;
  QHash<qint64, QString> names;
  for (const QString &entry : QDir(QStringLiteral("/proc")).entryList(QDir::Dirs)) {
    QFile stat(QStringLiteral("/proc/%1/stat").arg(entry));
    if (!entry.at(0).isDigit() || !stat.open(QIODevice::ReadOnly)) continue;
    const QByteArray line = stat.readAll();
    const QList<QByteArray> fields = line.mid(line.lastIndexOf(')') + 2).split(' ');
    if (fields.size() < 15) continue;
    names.insert(entry.toLongLong(), QString::fromLocal8Bit(line.mid(line.indexOf('(') + 1, line.lastIndexOf(')') - line.indexOf('(') - 1)));
    // With what its finished children used (every ffmpeg).
    all.insert(entry.toLongLong(), {fields[1].toLongLong(), (fields[11].toDouble() + fields[12].toDouble() + fields[13].toDouble() +
                                                            fields[14].toDouble()) / double(sysconf(_SC_CLK_TCK))});
  }
  QMap<QString, double> sum;
  for (auto it = all.cbegin(); it != all.cend(); ++it)
    for (qint64 pid = it.key(); pid > 1; pid = all.value(pid).first)
      if (pid == QCoreApplication::applicationPid()) { sum[names.value(it.key())] += it.value().second; break; }
  return sum;
}

// The player's own document, passed on by a server that adds a script to it;
// what the script reports goes to `act`.
class ProbedPlayer final : public QTcpServer {
 public:
  using Act = std::function<QByteArray(const QByteArray &name, const QByteArray &value)>;
  ProbedPlayer(const LocalMediaDelivery &player, const char *probe, Act act) : player_(player), probe_(probe), act_(std::move(act)) {
    CHECK(listen(QHostAddress::LocalHost, 0));
    connect(this, &QTcpServer::newConnection, this, [this] {
      while (QTcpSocket *socket = nextPendingConnection()) {
        auto request = std::make_shared<QByteArray>();
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket, request] {
          if (socket->property("answered").toBool()) return;
          *request += socket->readAll();
          const qsizetype head = request->indexOf("\r\n\r\n");
          if (head < 0) return;
          const QByteArray target = request->split(' ').value(1);
          const qsizetype report = target.indexOf("/report/");
          if (report >= 0) {
            const auto length = QRegularExpression(QStringLiteral("content-length: (\\d+)"), QRegularExpression::CaseInsensitiveOption)
                                    .match(QString::fromLatin1(request->left(head)));
            if (request->size() - head - 4 < length.captured(1).toLongLong()) return;
            socket->setProperty("answered", true);
            const QByteArray answer = act_(target.mid(report + 8), request->mid(head + 4));
            socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + QByteArray::number(answer.size()) + "\r\n\r\n" + answer);
            socket->disconnectFromHost();
            return;
          }
          socket->setProperty("answered", true);
          if (target.endsWith("/sizes")) {
            socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: text/html; charset=utf-8\r\n\r\n" + QByteArray(kBarsSizes));
            socket->disconnectFromHost();
            return;
          }
          const bool page = target.endsWith("/player");
          auto *way = new QTcpSocket(socket);
          way->setReadBufferSize(256 * 1024);
          auto document = std::make_shared<QByteArray>();
          const auto pass = [socket, way] {
            while (way->bytesAvailable() && socket->bytesToWrite() < 256 * 1024) socket->write(way->read(64 * 1024));
            if (way->state() == QAbstractSocket::UnconnectedState && !way->bytesAvailable()) socket->disconnectFromHost();
          };
          QObject::connect(way, &QTcpSocket::readyRead, socket, [=] { if (page) *document += way->readAll(); else pass(); });
          QObject::connect(socket, &QTcpSocket::bytesWritten, way, [=] { if (!page) pass(); });
          QObject::connect(way, &QTcpSocket::disconnected, socket, [=, this] {
            if (!page) { pass(); return; }
            *document += way->readAll();
            QByteArray html = document->mid(document->indexOf("\r\n\r\n") + 4);
            const bool offscreen = QGuiApplication::platformName() == QLatin1String("offscreen");
            html.replace("<style>", QByteArray(probe_).replace("@@OFFSCREEN@@", offscreen ? "true" : "false") + "<style>");
            socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " +
                          QByteArray::number(html.size()) + "\r\n\r\n" + html);
            socket->disconnectFromHost();
          });
          way->connectToHost(QHostAddress::LocalHost, player_.playerUrl().port());
          way->write(QByteArray(*request).replace(address(*this), address(player_)).replace("/plain HTTP", "/player HTTP"));
        });
      }
    });
  }
  QUrl url(const char *page = "/player") const {
    return QUrl(QString::fromLatin1("http://" + address(*this) + player_.playerUrl().path().toLatin1().replace("/player", page)));
  }

 private:
  static QByteArray address(const QTcpServer &server) { return "127.0.0.1:" + QByteArray::number(server.serverPort()); }
  const LocalMediaDelivery &player_;
  const char *probe_;
  Act act_;
};

// --player-bars, real Gecko host (--player-bars-window: in a window on the
// screen, with the sound passing DaliNira's own PipeWire effects as in the
// application; by hand only, DALINIRA_GUI_TESTS=1): the audio player's live bars. The player's
// own document is passed on by a server here that adds the probe above.
int runPlayerBars(BrowserProfileService &profile, const QString &base, dalinira::audio::PipeWireAudioBridge *bridge) {
  QProcess sound;
  sound.start(QStringLiteral("pactl"), {"info"});
  const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
  if (!sound.waitForFinished(5000) || sound.exitCode() != 0 || ffmpeg.isEmpty()) {
    std::cout << "SKIPPED no sound server or no ffmpeg" << std::endl;
    EngineBackend::shutdown();
    return 77;
  }
  const QString path = base + QStringLiteral("/bars.wav");
  QFile file(path);
  CHECK(file.open(QIODevice::WriteOnly) && file.write(barsWav()) > 0);
  file.close();

  const auto ask = [](const LocalMediaDelivery &player, const QByteArray &method, const QByteArray &name, const QByteArray &header = {}) {
    QTcpSocket socket;
    QByteArray answer;
    socket.connectToHost(QHostAddress::LocalHost, player.playerUrl().port());
    CHECK(waitUntil([&] { return socket.state() == QAbstractSocket::ConnectedState; }));
    socket.write(method + ' ' + player.playerUrl().path().toLatin1().replace("/player", (name.startsWith("levels") ? "/i/1/" : "/") + name) + " HTTP/1.1\r\nHost: 127.0.0.1:" +
                 QByteArray::number(player.playerUrl().port()) + "\r\n" + header + "\r\n");
    CHECK(waitUntil([&] { answer += socket.readAll(); return socket.state() == QAbstractSocket::UnconnectedState; }, 20000));
    return answer + socket.readAll();
  };
  const auto body = [](const QByteArray &answer) { return answer.mid(answer.indexOf("\r\n\r\n") + 4); };

  // The numbers belong to the right moment, wherever an answer starts.
  constexpr int kBars = 224, kStart = 285;  // 9.5 s
  for (const QStringList &codec : {QStringList{"bars.wav"}, {"b.mp3", "-c:a", "libmp3lame", "-q:a", "6"}, {"b.flac", "-c:a", "flac"},
                                   {"b.opus", "-c:a", "libopus"}, {"b.m4a", "-c:a", "aac"}, {"b.wma", "-c:a", "wmav2"}}) {
    const QString song = base + QLatin1Char('/') + codec.first();
    if (song != path) {
      QProcess encoder;
      encoder.start(ffmpeg, QStringList{"-nostdin", "-v", "error", "-i", path, "-af", "volume=20", "-ar", "48000"} + codec.mid(1) + QStringList{song});
      CHECK(encoder.waitForFinished(20000) && encoder.exitCode() == 0);
    }
    const auto request = LocalMediaRouting::chosenFileRequest(song);
    CHECK(request && request->playerKind == LocalMediaPlayerKind::Audio);
    LocalMediaDelivery player;
    CHECK(player.start() && player.select(player.playNow(*request)));
    const QByteArray start = body(ask(player, "GET", "levels?t=0")), jumped = body(ask(player, "GET", "levels?t=9.5"));
    CHECK(start.size() == LocalMediaLevels::kSeconds * LocalMediaLevels::kPerSecond * kBars * 2 && jumped.size() == start.size());
    const auto level = [](const QByteArray &all, int picture, int bar) {
      return qFromLittleEndian<qint16>(all.constData() + 2 * (picture * kBars + bar)) / 100.0;
    };
    const auto loudest = [&](const QByteArray &all, int picture) {
      int best = 0;
      for (int bar = 1; bar < kBars; ++bar) if (level(all, picture, bar) > level(all, picture, best)) best = bar;
      return best;
    };
    const std::vector<float> frequencies = AudioSpectrumWidget::barFrequencies();
    CHECK(std::abs(frequencies[loudest(start, 150)] - 60) < 5 && std::abs(frequencies[loudest(start, 303)] - 5000) < 400);
    int off = 0;
    for (int picture = 0; picture < 300; ++picture) {
      const int bar = loudest(start, kStart + picture);
      off += std::abs(level(start, kStart + picture, bar) - level(jumped, picture, bar)) > 3.0;
    }
    std::cout << "levels of " << codec.first().toStdString() << ": " << off << " of 300 pictures differ after a jump" << std::endl;
    CHECK(off < 15);
    CHECK(body(ask(player, "GET", "levels?t=35")).size() < 5.1 * LocalMediaLevels::kPerSecond * kBars * 2);
    // (Past the end some formats give their last moment again.)
    CHECK(body(ask(player, "GET", "levels?t=100")).size() < LocalMediaLevels::kPerSecond * kBars * 2);
    for (const char *bad : {"levels?t=", "levels?t=-1", "levels?t=nan", "levels?t=1;x", "levels"})
      CHECK(ask(player, "GET", bad).startsWith("HTTP/1.1 404"));
    CHECK(ask(player, "POST", "bars/off").startsWith("HTTP/1.1 405"));
    CHECK(ask(player, "GET", "levels?t=0", "Origin: https://evil.example\r\n").startsWith("HTTP/1.1 403"));
  }
  {
    auto request = LocalMediaRouting::chosenFileRequest(path);
    request->playerKind = LocalMediaPlayerKind::Video;
    LocalMediaDelivery video;
    CHECK(video.start() && video.select(video.playNow(*request)) && body(ask(video, "GET", "bars")).contains("\"available\":false") &&
          ask(video, "GET", "levels?t=0").startsWith("HTTP/1.1 404"));
  }
  // Songs in a video's container, with and without a cover, and a real video.
  const QString cover = base + QStringLiteral("/cover.png");
  const auto encode = [&](const QStringList &arguments) {
    QProcess encoder;
    encoder.start(ffmpeg, QStringList{"-nostdin", "-v", "error", "-y"} + arguments);
    CHECK(encoder.waitForFinished(20000) && encoder.exitCode() == 0);
  };
  encode({"-f", "lavfi", "-i", "color=red:s=320x320", "-frames:v", "1", cover});
  const QStringList withCover{"-i", path, "-i", cover, "-map", "0:a", "-map", "1:v", "-t", "3", "-c:a", "aac", "-c:v"};
  const QString songs = base + QStringLiteral("/kind-");
  encode(withCover + QStringList{"mjpeg", "-disposition:v", "attached_pic", songs + "cover.m4a"});
  encode(withCover + QStringList{"mjpeg", "-disposition:v", "attached_pic", songs + "cover.mp4"});
  encode(withCover + QStringList{"mjpeg", songs + "still.mp4"});
  encode({"-i", path, "-t", "3", "-c:a", "aac", songs + "plain.mp4"});
  encode({"-i", path, "-t", "3", "-c:a", "libopus", songs + "plain.webm"});
  encode({"-f", "lavfi", "-i", "testsrc=s=160x120:r=10", "-i", path, "-t", "3", "-c:v", "mpeg4", "-c:a", "aac", songs + "real.mp4"});
  for (const char *name : {"cover.m4a", "cover.mp4", "still.mp4", "plain.mp4", "plain.webm", "real.mp4"}) {
    LocalMediaDelivery player;
    CHECK(player.start());
    player.playlist().addPaths({songs + QLatin1String(name)});
    CHECK(waitUntil([&] { return player.playlist().items().size() == 1; }));
    const QByteArray kind = body(ask(player, "POST", "play/1", "X-DaliNira-Player: 1\r\n"));
    std::cout << name << ": " << kind.constData() << std::endl;
    const bool video = qstrcmp(name, "real.mp4") == 0;
    CHECK(kind == (video ? "video" : "audio"));
    CHECK(body(ask(player, "GET", "bars")).contains(video ? "\"available\":false" : "\"available\":true"));
    CHECK(waitUntil([&] { return player.playlist().items().first().seconds > 2; }));
    CHECK((player.playlist().items().first().request.playerKind == LocalMediaPlayerKind::Video) == video);
    if (qstrncmp(name, "cover", 5) == 0)
      CHECK(waitUntil([&] { return ask(player, "GET", "i/1/artwork").startsWith("HTTP/1.1 200"); }));
  }
  std::cout << "PASS songs with a cover in a video's container are songs" << std::endl;
  std::cout << "PASS levels at the right time in six formats; refusals; none for videos" << std::endl;

  TabManager tabs;
  SessionStore store(base + QStringLiteral("/bars-session.json"));
  WebAudioEffectsController effects;
  if (bridge) effects.attachNativePipeWireBridge(bridge);
  effects.setEnabled(false);
  BrowserServices services;
  services.profileService = &profile;
  services.tabManager = &tabs;
  services.sessionStore = &store;
  services.audioEffects = &effects;
  BrowserWindow browser(services);
  browser.resize(1000, 700);
  browser.show();

  // The first look: center bass in the equalizer's colour.
  effects.setSpectrumPalette(QStringLiteral("orange"));
  // Off until the user wants them.
  CHECK(effects.playerBarsStyle() == QLatin1String("center") && !effects.playerBarsShown());
  effects.setPlayerBarsShown(true);
  MediaPlayerTab ownTab({nullptr, &profile, &effects, false});
  CHECK(!ownTab.start().isEmpty());
  LocalMediaDelivery &player = *ownTab.delivery();
  player.audioReady = [] { return true; };
  CHECK(player.playNow(*LocalMediaRouting::chosenFileRequest(path)) == 1);
  int playerTab = -1, otherTab = -1;
  QMap<QString, double> cpu;
  std::optional<QByteArray> result;
  const auto act = [&](const QByteArray &name, const QByteArray &value) -> QByteArray {
    if (name.startsWith("effects-")) effects.setEnabled(name.endsWith("on"));
    if (name.startsWith("palette-")) effects.setSpectrumPalette(QString::fromLatin1(name.mid(8)));
    if (name == "hide") browser.switchTab(otherTab);
    if (name == "show") browser.switchTab(playerTab);
    if (name == "cpu/start") cpu = processorSeconds();
    else if (name.startsWith("cpu/")) {
      double all = 0;
      const auto used = processorSeconds();
      for (auto it = used.cbegin(); it != used.cend(); ++it) {
        const double part = (it.value() - cpu.value(it.key())) / 5 * 100;
        all += part;
        if (part >= 0.5) std::cout << "  " << it.key().toStdString() << ' ' << part << std::endl;
      }
      std::cout << "processor with bars " << name.mid(4).constData() << ": " << all << " % of one core" << std::endl;
    }
    if (name == "note") std::cout << "milliseconds until the sound goes on after a jump: " << value.constData() << std::endl;
    if (name == "end") result = value;
    return {};
  };
  ProbedPlayer server(player, kBarsProbe, act);
  otherTab = browser.addNewTab(QUrl(QStringLiteral("about:blank")));
  playerTab = browser.addNewTab(server.url());
  CHECK(playerTab >= 0 && otherTab >= 0);
  browser.switchTab(playerTab);
  CHECK(waitUntil([&] { return result.has_value(); }, 150000));
  const auto passed = [&] {
    for (const QJsonValue &line : QJsonDocument::fromJson(*result).array()) std::cerr << line.toString().toStdString() << std::endl;
    return *result == "[]";
  };
  CHECK(passed());
  CHECK(!effects.playerBarsShown() && effects.playerBarsStyle() == QLatin1String("center"));
  std::cout << "PASS live bars: playing, effects on and off, pause, jump, speed, mute, switch, hidden tab" << std::endl;
  result.reset();
  effects.setPlayerBarsShown(true);
  browser.closeTab(playerTab);
  CHECK(waitUntil([&] { return browser.tabCount() == 2; }));
  browser.addNewTab(server.url("/sizes"));
  CHECK(waitUntil([&] { return result.has_value(); }, 40000));
  CHECK(passed());
  std::cout << "PASS the page fits with its bars in windows of five sizes" << std::endl;

  const int opened = browser.openLocalMedia(*LocalMediaRouting::chosenFileRequest(path));
  CHECK(opened >= 0);
  auto *ownPlayer = browser.tabInfo(opened).content->findChild<MediaPlayerTab *>();
  CHECK(ownPlayer);
  LocalMediaDelivery &own = *ownPlayer->delivery();
  const auto look = [&] { return QJsonDocument::fromJson(body(ask(own, "GET", "bars"))).object(); };
  const QByteArray key = "X-DaliNira-Player: 1\r\n";
  for (const char *bad : {"bars/style/wave", "bars/style/", "bars/palette/white", "bars/x", "bars/style/led/x"})
    CHECK(ask(own, "POST", bad, key).startsWith("HTTP/1.1 404"));
  CHECK(look().value("styles").toArray().size() == 4 && !look().contains("palettes"));
  // Each choice is there again after a restart.
  for (const char *style : {"bars", "led", "turbine", "center"}) {
    CHECK(ask(own, "POST", QByteArray("bars/style/") + style, key).startsWith("HTTP/1.1 204"));
    CHECK(waitUntil([&] { return WebAudioEffectsController().playerBarsStyle() == QLatin1String(style); }));
  }
  // The colour is the equalizer's.
  for (const char *palette : {"blue", "traffic", "purple", "orange", "white", "rainbow"}) {
    effects.setSpectrumPalette(QLatin1String(palette));
    CHECK(look().value("palette").toString() == QLatin1String(palette) && look().value("stops").toArray().size() >= 2);
  }
  CHECK(ask(own, "POST", "bars/off", key).startsWith("HTTP/1.1 204") && !effects.playerBarsShown());
  CHECK(waitUntil([] { return !WebAudioEffectsController().playerBarsShown(); }));
  QSettings().setValue(QStringLiteral("audioEffects/web/spectrum/playerStyle"), QStringLiteral("wave"));
  CHECK(WebAudioEffectsController().playerBarsStyle() == QLatin1String("bars"));
  std::cout << "PASS every style is remembered, the colour is the equalizer's" << std::endl;
  browser.closeTab(opened);

  // The equalizer's own bars are the source: live sound, here from a test.
  if (!bridge) {
    dalinira::audio::PipeWireAudioBridge sound;
    sound.setActiveForTest(true);
    effects.attachNativePipeWireBridge(&sound);
    effects.setEnabled(true);
    effects.setPlayerBarsShown(true);
    effects.setPlayerBarsStyle(QStringLiteral("center"));
    const auto tap = effects.spectrumTap();
    CHECK(tap);
    bool loud = false;
    std::vector<float> block(2 * 480);
    QTimer writer;
    writer.setTimerType(Qt::PreciseTimer);
    QElapsedTimer clock, beat;
    clock.start();
    qint64 written = 0;
    QObject::connect(&writer, &QTimer::timeout, &writer, [&] {
      for (; written < clock.elapsed() / 10; ++written) {
        for (std::size_t i = 0; i < 480; ++i)
          block[2 * i] = block[2 * i + 1] = loud ? float(0.6 * std::sin(2 * M_PI * 50 * double(written * 480 + qint64(i)) / 48000)) : 0.0f;
        if (tap->readerCount() > 0) tap->write(block.data(), 480, 48000);
      }
    });
    writer.start(5);
    MediaPlayerTab liveTab({nullptr, &profile, &effects, false});
    CHECK(!liveTab.start().isEmpty());
    LocalMediaDelivery &live = *liveTab.delivery();
    live.audioReady = [] { return true; };
    CHECK(live.playNow(*LocalMediaRouting::chosenFileRequest(path)) == 1);
    QList<qint64> delays;
    int pausedReaders = -1, offReaders = -1, standstill = 0;
    result.reset();
    ProbedPlayer liveServer(live, kLiveProbe, [&](const QByteArray &name, const QByteArray &value) -> QByteArray {
      if (name == "silence") loud = false;
      if (name == "beat") { loud = true; beat.start(); }
      if (name == "seen") { delays << beat.elapsed(); standstill = std::max(standstill, value.toInt()); }
      if (name == "paused") pausedReaders = tap->readerCount();
      if (name == "off") effects.setEnabled(false);
      if (name == "off-seen") offReaders = tap->readerCount();
      if (name == "end") result = value;
      return {};
    });
    browser.addNewTab(liveServer.url());
    CHECK(waitUntil([&] { return result.has_value(); }, 60000));
    std::cout << "a beat is seen after (ms):";
    for (const qint64 delay : std::as_const(delays)) std::cout << ' ' << delay;
    std::cout << "; longest standstill of the page " << standstill << "; readers while paused " << pausedReaders << ", effects off " << offReaders << std::endl;
    CHECK(passed());
    std::sort(delays.begin(), delays.end());
    CHECK(delays.size() == 8 && delays[4] < 150 && pausedReaders == 0 && offReaders == 0);
    effects.setEnabled(true);
    browser.closeTab(browser.tabStrip()->currentIndex());
    CHECK(waitUntil([&] { return tap->readerCount() == 0; }));
    effects.attachNativePipeWireBridge(nullptr);
    std::cout << "PASS the bars mirror the live sound; at rest nobody listens" << std::endl;
  }
  // To look at: a file of one's own.
  if (const QString shown = qEnvironmentVariable("DALINIRA_PLAYER_BARS_FILE"); bridge && !shown.isEmpty()) {
    effects.setPlayerBarsStyle(QStringLiteral("center"));
    effects.setSpectrumPalette(QStringLiteral("traffic"));
    effects.setPlayerBarsShown(true);
    browser.showMaximized();
    effects.setEnabled(true);
    browser.showMediaPlayer();
    std::cout << "SHOWN empty" << std::endl;
    waitUntil([] { return false; }, 8000);
    auto *shownPlayer = browser.currentEngineView()->findChild<MediaPlayerTab *>();
    CHECK(shownPlayer);
    // The desktop's own dialogs, asked for by the page.
    for (const char *what : {"add/folder", "add/files"}) {
      CHECK(ask(*shownPlayer->delivery(), "POST", what, key).startsWith("HTTP/1.1 204"));
      QPointer<QFileDialog> dialog;
      CHECK(waitUntil([&] { dialog = browser.currentEngineView()->findChild<QFileDialog *>(); return dialog && dialog->isVisible(); }));
      waitUntil([] { return false; }, 2500);
      std::cout << "PASS dialog " << what << (dialog->testOption(QFileDialog::DontUseNativeDialog) ? " (Qt)" : " (desktop)") << std::endl;
      dialog->reject();
      CHECK(waitUntil([&] { return !dialog; }));
    }
    // Dropped where a file manager drops it: on the engine's own window.
    QWindow *surface = nullptr;
    for (QWindow *window : QGuiApplication::allWindows())
      if (window->inherits("dalinira::engine::wayland::GeckoWaylandPageWindow") && window->isVisible()) surface = window;
    CHECK(surface);
    const auto drop = [&](const QUrl &url) {
      QMimeData data;
      data.setUrls({url});
      const QPoint at(surface->width() / 2, surface->height() / 2);
      QDragEnterEvent enter(at, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(surface, &enter);
      QDragMoveEvent move(at, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(surface, &move);
      QDropEvent event(at, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
      if (move.isAccepted()) QApplication::sendEvent(surface, &event);
      return move.isAccepted();
    };
    CHECK(!drop(QUrl(QStringLiteral("https://evil.test/a.mp3"))) && drop(QUrl::fromLocalFile(shown)));
    const LocalMediaPlaylist &list = shownPlayer->delivery()->playlist();
    CHECK(waitUntil([&] { return !list.isAdding() && !list.items().isEmpty(); }));
    std::cout << "PASS files dropped on the page's Wayland window" << std::endl;
    waitUntil([] { return false; }, 6000);
    std::cout << "SHOWN list" << std::endl;
    waitUntil([] { return false; }, 9000);
  }
  browser.close();
  EngineBackend::shutdown();
  return 0;
}

// --- the New Tab's media card -------------------------------------------------

// A web page that plays: /name?title=…&next&live. It asks the test's server
// what to do and tells it what happens.
const char kMediaSite[] = R"HTML(<!doctype html><meta charset="utf-8"><title>site</title><script>
const name = location.pathname.slice(1), asked = new URLSearchParams(location.search), session = navigator.mediaSession;
let before = '';
const tell = what => fetch('/tell?' + name + '=' + what).catch(() => {});
const sound = new Audio();
if (asked.has('live')) {  // a stream without an end
  sound.volume = 0.002;
  const stream = new MediaSource();
  sound.src = URL.createObjectURL(stream);
  stream.addEventListener('sourceopen', async () => {
    const part = await (await fetch('/part.webm')).arrayBuffer(), buffer = stream.addSourceBuffer('video/webm; codecs="vp9,opus"');
    for (let i = 0; i < 30; ++i) {
      buffer.timestampOffset = i * 4;
      buffer.appendBuffer(part);
      await new Promise(done => buffer.addEventListener('updateend', done, {once: true}));
      if (stream.duration !== Infinity) stream.duration = Infinity;
    }
  }, {once: true});
} else {
  sound.src = '/song.wav';
  sound.loop = true;
}
const picture = document.createElement('canvas');
picture.width = 640; picture.height = 360;
const brush = picture.getContext('2d');
brush.fillStyle = asked.get('colour') || 'teal';
brush.fillRect(0, 0, 640, 360);
let cover = picture.toDataURL();
if (asked.get('colour')) {
  picture.width = picture.height = 160;
  brush.fillStyle = asked.get('colour'); brush.fillRect(0, 0, 160, 160);
  brush.fillStyle = '#ffffff66'; brush.arc(95, 70, 38, 0, 7); brush.fill();
  cover = picture.toDataURL('image/jpeg', 0.4);
}
session.metadata = new MediaMetadata({title: asked.get('title'), artist: asked.get('artist') || 'Artist of ' + name,
                                      artwork: [{src: cover, sizes: '640x360'}]});
if (asked.has('next')) for (const step of ['nexttrack', 'previoustrack']) session.setActionHandler(step, () => { tell(step); if (asked.has('stops')) sound.pause(); });
// A site that stops itself for a jump.
if (asked.has('stops')) session.setActionHandler('seekto', to => { sound.currentTime = to.seekTime; sound.pause(); });
for (const what of ['play', 'pause', 'seeked']) sound.addEventListener(what, () => { { const now = what === 'seeked' ? 'at' + Math.round(sound.currentTime) : what; if (now !== before) tell(before = now); } });
setInterval(async () => {
  const order = await (await fetch('/order?' + name)).text();
  if (order === 'play') sound.play(); else if (order === 'pause') sound.pause();
}, 150);
sound.play().catch(error => tell('refused'));
if (asked.has('leaves')) addEventListener('beforeunload', () => {});  // listens, never objects
</script><div id="movie_player"><a class="ytp-prev-button" href="/b">b</a><a class="ytp-next-button" href="/n" onclick="tell('clicked')">n</a></div>)HTML";

// The card in the New Tab's own page, with the state and the card the real tabs
// gave: every position, size, width and language.
const char kCardLayout[] = R"HTML(<!doctype html><meta charset="utf-8"><title>card</title><script>
const found = [], state = @@STATE@@, card = @@CARD@@;
let checked = 0;
const check = (ok, what) => { ++checked; if (!ok) found.push(what); };
const shows = e => e.getClientRects().length > 0 && e.ownerDocument.defaultView.getComputedStyle(e).visibility !== 'hidden';
const box = e => e.getBoundingClientRect();
const covers = (a, b) => Math.min(a.right, b.right) - Math.max(a.left, b.left) > 2 && Math.min(a.bottom, b.bottom) - Math.max(a.top, b.top) > 3;
const inside = (a, b) => a.left >= b.left - 1 && a.right <= b.right + 1 && a.top >= b.top - 1 && a.bottom <= b.bottom + 1;
const text = r => [r.left, r.top, r.right, r.bottom].map(Math.round).join(',');
async function run() {
  for (const language of ['tr', 'en', 'fr', 'ar']) {
    const frame = document.createElement('iframe');
    frame.style.cssText = 'border:0;width:1280px;height:900px';
    frame.src = '/card/' + language;
    await new Promise(done => { frame.onload = done; document.body.append(frame); });
    const view = frame.contentWindow, doc = frame.contentDocument, $ = id => doc.getElementById(id);
    // (Without a window the engine hardly refreshes the page.)
    view.requestAnimationFrame = next => view.setTimeout(() => next(view.performance.now()), 10);
    view.cancelAnimationFrame = view.clearTimeout;
    const send = (name, detail) => doc.dispatchEvent(new view.CustomEvent(name, {detail}));
    const media = (kind, data) => send('DngNewTabMedia', {kind, data});
    const set = visual => send('DngNewTabState', {...state, visual: {...state.visual, showMediaWidget: true, ...visual}});
    const root = $('media-card');
    set({});
    check(root.hidden, language + ' a card without media');
    media('card', {...card, look: @@LOOK@@});
    const title = card.sources.find(s => s.source === card.source).title;
    check(!root.hidden && $('np-title').textContent === title && !root.querySelector('script,[onerror]') && !doc.querySelector('img[src=x]'), language + ' the title as text');
    check(card.sources.length === 3 && !$('np-site').disabled, language + ' three to choose from');
    for (const width of [1600, 1280, 900, 700, 500, 340]) {
      frame.style.width = width + 'px';
      for (const widgetPosition of ['bottom', 'left', 'right']) for (const widgetSize of ['compact', 'medium', 'large']) for (const others of [false, true]) {
        set({widgetPosition, widgetSize, showDownloadsCard: others, showBookmarksWidget: others});
        view.dispatchEvent(new view.Event('resize'));
        const where = `${language} ${width}px ${widgetPosition} ${widgetSize}${others ? ' with other cards' : ''}`;
        const own = box(root);
        check(shows(root) && own.left >= -1 && own.right <= width + 1 && own.width >= 140, `${where}: card at ${text(own)}`);
        check(doc.documentElement.scrollWidth <= width, `${where}: scrolls sideways ${doc.documentElement.scrollWidth}`);
        if (widgetPosition === 'bottom' && width >= 900) check(own.width > 420 && box($('np-play')).left > box($('np-title')).left && covers({...box($('np-play')).toJSON(), left: 0, right: 9e3}, {...box(root.querySelector('.np-cover')).toJSON(), left: 0, right: 9e3}), `${where}: not wide ${text(own)}`);
        if (widgetPosition !== 'bottom') check(box($('np-play')).top >= box(root.querySelector('.np-cover')).bottom - 1, `${where}: not narrow`);
        const parts = ['np-bars', 'np-title', 'np-artist', 'np-site', 'np-previous', 'np-play', 'np-next', 'np-time', 'np-seek', 'np-length'].map($)
          .concat(root.querySelector('.np-cover')).filter(shows);
        check(parts.length === 11, `${where}: ${parts.length} parts`);
        for (const part of parts) {
          check(inside(box(part), own), `${where}: ${part.id || part.className} outside, ${text(box(part))} / ${text(own)}`);
          if (part.id === 'np-seek') check(box(part).width >= 40 && box(part).height >= 16, `${where}: the slider only ${text(box(part))}`);
          if (part.closest('.np-controls')) check(box(part).width >= 26 && box(part).height >= 26, `${where}: ${part.id} only ${box(part).width}`);
        }
        parts.forEach((a, i) => parts.slice(i + 1).forEach(b => check(!covers(box(a), box(b)), `${where}: ${a.id} covers ${b.id || b.className}`)));
        for (const other of ['search', 'shortcut-list', 'downloads-card', 'bookmarks-widget'].map($).filter(shows))
          check(!covers(own, box(other)), `${where}: covers ${other.id}, ${text(own)} / ${text(box(other))}`);
      }
    }
    frame.style.width = '1280px';
    set({});
    // The list of sources, by click; it closes again.
    $('np-site').click();
    const rows = [...$('np-list').querySelectorAll('button')];
    check(rows.length === 3 && rows.every(row => shows(row) && inside(box(row), box(root))) && rows.filter(row => row.getAttribute('aria-pressed') === 'true').length === 1, language + ' the list');
    rows[0]?.click();
    check($('np-list').hidden, language + ' the list closes');
    // Bars: every style is drawn, and gone at rest.
    const heights = new Uint8Array(448).fill(120);
    for (const style of ['bars', 'led', 'turbine', 'center']) for (const palette of ['blue', 'rainbow']) {
      media('card', {...card, look: {...@@LOOK@@, style, palette}});
      media('bars', btoa(String.fromCharCode(...heights)));
      await new Promise(done => setTimeout(done, 60));
      const canvas = $('np-bars'), data = canvas.getContext('2d').getImageData(0, 0, canvas.width, canvas.height).data;
      let lit = 0;
      for (let i = 3; i < data.length; i += 4) lit += data[i] > 100;
      check(lit > data.length / 4 * 0.15 && lit < data.length / 4 * 0.75, `${language} ${style} ${palette}: ${lit} of ${data.length / 4}`);
    }
    media('rest', null);
    await new Promise(done => setTimeout(done, 700));
    check($('np-bars').width === 1, language + ' the picture is let go');
    // Live: no time, nothing to jump in; what a site cannot do is off.
    media('card', {...card, look: null, hasPosition: false, duration: 0, canSeek: false, canNext: false, canPrevious: true});
    check(!shows($('np-progress')) && !shows($('np-bars')) && shows($('np-next')), language + ' live');
    check($('np-next').disabled && !$('np-previous').disabled && Number(view.getComputedStyle($('np-next')).opacity) < 0.5, language + ' next is off');
    // The slider: the time goes with it, a message does not pull it away, and
    // it stays where it was put until the site is there.
    const long = {...card, look: null, playing: false, hasPosition: true, canSeek: true, duration: 300, position: 20}, seek = $('np-seek');
    const does = what => seek.dispatchEvent(new view.Event(what, {bubbles: true}));
    media('card', long);
    check(!seek.disabled && seek.max === '300' && seek.value === '20' && $('np-time').textContent === '0:20' && $('np-length').textContent === '5:00' && seek.getAttribute('aria-label').length > 3, language + ' the slider at ' + seek.value);
    does('pointerdown'); seek.value = 150; does('input');
    media('card', {...long, position: 21});
    check(seek.value === '150' && $('np-time').textContent === '2:30', language + ' dragged to ' + seek.value);
    does('change');
    media('card', {...long, position: 22});
    check(seek.value === '150', language + ' put at ' + seek.value);
    media('card', {...long, position: 151});
    check(seek.value === '151', language + ' jumped to ' + seek.value);
    media('card', {...long, canSeek: false});
    check(seek.disabled && shows(seek), language + ' a slider for what cannot jump');
    // Its text on dark and light wallpapers: a colour, a gradient, a picture.
    const drawn = document.createElement('canvas');
    drawn.width = 160; drawn.height = 90;
    for (const [ground, light] of [['#101820', false], ['#f4f6f8', true], ['linear-gradient(#ffffff,#dce6f2)', true], ['linear-gradient(#1e1b4b,#4338ca)', false], ['picture #fbfbf4', true], ['picture #180a2c', false]]) {
      set({theme: 'flow', backgroundVisible: true});
      if (ground.startsWith('picture')) {
        drawn.getContext('2d').fillStyle = ground.slice(8); drawn.getContext('2d').fillRect(0, 0, 160, 90);
        doc.body.style.backgroundImage = 'url("' + drawn.toDataURL() + '")';
      } else {
        doc.body.style.backgroundImage = ground[0] === '#' ? 'none' : ground;
        doc.body.style.backgroundColor = ground[0] === '#' ? ground : '';
      }
      media('card', {...card, look: null});
      await new Promise(done => setTimeout(done, 150));
      check((root.dataset.tone === 'light') === light, `${language} text on ${ground}: ${root.dataset.tone}`);
    }
    for (const [theme, visible] of [['plain', true], ['flow', false]]) {
      set({theme, backgroundVisible: visible});
      const light = doc.documentElement.dataset.theme === 'light';
      check((root.dataset.tone === 'light') === light, `${language} text on the page's own ground (${theme}): ${root.dataset.tone}`);
    }
    // Both sliders at once, and the state's values.
    set({mediaCardOpacity: 0, mediaBarsOpacity: 100});
    check(view.getComputedStyle(root).backgroundColor.endsWith(', 0)') && view.getComputedStyle(root).backdropFilter === 'none', language + ' see-through: ' + view.getComputedStyle(root).backgroundColor);
    for (const [id, value] of [['media-card-opacity', '100'], ['media-bars-opacity', '40']]) {
      $(id).value = value;
      $(id).dispatchEvent(new view.Event('input', {bubbles: true}));
    }
    view.getComputedStyle(root).backgroundColor;
    for (const change of root.getAnimations()) change.finish();  // it does not run without a window
    check(!view.getComputedStyle(root).backgroundColor.startsWith('rgba') && $('media-card-opacity-value').textContent === '100%' && root.style.getPropertyValue('--np-bars') === '0.4', language + ' the sliders ' + view.getComputedStyle(root).backgroundColor);
    media('card', null);
    check(root.hidden, language + ' nothing plays');
    send('DngNewTabState', {...state, mediaCard: false});
    check($('media-widget-row').hidden && $('media-widget-sliders').hidden, language + ' no card in private windows');
    frame.remove();
  }
  fetch('/tell?layout=done', {method: 'POST', body: checked + '\n' + found.slice(0, 60).join('\n')});
}
addEventListener('load', () => run().catch(error => fetch('/tell?layout=done', {method: 'POST', body: '0\nERROR ' + error + error.stack})));
</script><body>)HTML";

class MediaSites final : public QTcpServer {
 public:
  MediaSites() {
    CHECK(listen(QHostAddress::LocalHost, 0));
    connect(this, &QTcpServer::newConnection, this, [this] {
      while (QTcpSocket *socket = nextPendingConnection()) {
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
          const QByteArray request = socket->property("request").toByteArray() + socket->readAll();
          socket->setProperty("request", request);
          const qsizetype head = request.indexOf("\r\n\r\n");
          if (head < 0 || socket->property("answered").toBool()) return;
          const auto length = QRegularExpression(QStringLiteral("content-length: (\\d+)"), QRegularExpression::CaseInsensitiveOption)
                                  .match(QString::fromLatin1(request.left(head)));
          if (request.size() - head - 4 < length.captured(1).toLongLong()) return;
          socket->setProperty("answered", true);
          const QByteArray target = request.split(' ').value(1), query = target.mid(target.indexOf('?') + 1);
          QByteArray body, type = "text/plain";
          if (target.startsWith("/tell?")) {
            const QByteArray site = query.left(query.indexOf('=')), what = query.mid(query.indexOf('=') + 1);
            if (site == "layout") result = request.mid(head + 4);
            told[site].append(what);
            if (what == "play" || what == "pause") playing[site] = what == "play";
          } else if (pages.contains(target)) {
            body = pages.value(target);
            type = "text/html; charset=utf-8";
          } else if (target.startsWith("/order?")) {
            body = orders.take(query);
          } else if (target == "/song.wav") {
            body = song;
            type = "audio/wav";
          } else if (target == "/part.webm") {
            QFile part(QStringLiteral(DALINIRA_FILE_ISOLATION_MEDIA));
            CHECK(part.open(QIODevice::ReadOnly));
            body = part.readAll();
            type = "video/webm";
          } else if (!target.startsWith("/favicon")) {
            body = kMediaSite;
            type = "text/html; charset=utf-8";
          }
          socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: " + type + "\r\nContent-Length: " +
                        QByteArray::number(body.size()) + "\r\n\r\n" + body);
          socket->disconnectFromHost();
        });
      }
    });
  }
  QUrl url(const QString &site, const QString &name, const QString &title, const QString &more = {}) const {
    return QUrl(QStringLiteral("http://%1.localhost:%2/%3?title=%4%5")
                    .arg(site).arg(serverPort()).arg(name, QString::fromLatin1(QUrl::toPercentEncoding(title)), more));
  }
  QMap<QByteArray, QByteArray> pages;
  QByteArray result;
  QMap<QByteArray, QList<QByteArray>> told;
  QMap<QByteArray, bool> playing;
  QMap<QByteArray, QByteArray> orders;
  QByteArray song = barsWav();
};

// --media-card, real Gecko host: sites that really play, inaudibly, in several
// tabs; what reaches the New Tab, and which tab each button reaches.
// (--media-card-window: on the screen, with real clicks; by hand only,
// DALINIRA_GUI_TESTS=1.)
int runMediaCard(BrowserProfileService &profile, GeckoSession *session, const QString &base, dalinira::audio::PipeWireAudioBridge *bridge) {
  QProcess server;
  server.start(QStringLiteral("pactl"), {"info"});
  if (!server.waitForFinished(5000) || server.exitCode() != 0) {
    std::cout << "SKIPPED no sound server" << std::endl;
    EngineBackend::shutdown();
    return 77;
  }
  const QString prefix = QStringLiteral("ui_gecko/browser/geckoNewTab/");
  // Off at first; an order from before this card is kept; both opacities stay.
  {
    QJsonObject visual = GeckoNewTabController::currentVisualState();
    CHECK(visual.value("showMediaWidget") == QJsonValue(false) && visual.value("mediaCardOpacity").toInt(-1) == 0 &&
          visual.value("mediaBarsOpacity").toInt() == 100 && visual.value("widgetOrder").toString() == QLatin1String("downloads,bookmarks,recent,sleeping,media"));
    QSettings settings;
    settings.setValue(prefix + "widgetOrder", "sleeping,recent,downloads,bookmarks");
    settings.setValue(prefix + "mediaCardOpacity", "35");  // as an INI file gives it back
    settings.setValue(prefix + "mediaBarsOpacity", "60");
    settings.sync();
    visual = GeckoNewTabController::currentVisualState();
    CHECK(visual.value("widgetOrder").toString() == QLatin1String("sleeping,recent,downloads,bookmarks,media") &&
          visual.value("mediaCardOpacity").toInt() == 35 && visual.value("mediaBarsOpacity").toInt() == 60);
    settings.setValue(prefix + "widgetOrder", "media,sleeping,recent,downloads,bookmarks");
    CHECK(GeckoNewTabController::currentVisualState().value("widgetOrder").toString() == QLatin1String("media,sleeping,recent,downloads,bookmarks"));
    settings.setValue(prefix + "widgetOrder", "sleeping,sleeping,recent,downloads");
    CHECK(GeckoNewTabController::currentVisualState().value("widgetOrder").toString() == QLatin1String("downloads,bookmarks,recent,sleeping,media"));
    for (const char *key : {"widgetOrder", "mediaCardOpacity", "mediaBarsOpacity"}) settings.remove(prefix + key);
    settings.sync();
  }
  std::cout << "PASS off by default; the old order of four cards and both opacities are kept" << std::endl;

  // The desktop's media controls are off all the time.
  dalinira::media::MprisSettings::instance().setEnabled(false);

  // What the New Tab is told.
  QJsonObject card, state;
  QString art;
  int cards = 0, bars = 0, rests = 0, refused = 0;
  QByteArray everything;
  QStringList barsTabs;
  QString mainTab;
  QObject watcher;
  QObject::connect(session, &GeckoSession::requestSent, &watcher, [&](const QString &id) {
    const QJsonObject message = dalinira::engine::GeckoSessionTestAccess::pending(session, id);
    const QString type = message.value("type").toString();
    if (qEnvironmentVariableIsSet("DALINIRA_MEDIA_CARD_LOG") && type.contains(QLatin1String("media")) && message.value("kind") != QLatin1String("bars"))
      std::cerr << "> " << QJsonDocument(message).toJson(QJsonDocument::Compact).left(700).constData() << std::endl;
    if (type == QLatin1String("load_internal_page") || type == QLatin1String("internal_state")) state = message.value("state").toObject();
    if (type != QLatin1String("internal_media")) return;
    const QString kind = message.value("kind").toString();
    if (kind != QLatin1String("bars") && kind != QLatin1String("art")) everything += QJsonDocument(QJsonArray{message.value("data")}).toJson();
    if (kind == QLatin1String("card")) { card = message.value("data").toObject(); ++cards; }
    if (kind == QLatin1String("art")) art = message.value("data").toObject().value("image").toString();
    if (kind == QLatin1String("rest")) ++rests;
    if (kind == QLatin1String("bars")) { ++bars; barsTabs << message.value("tabId").toString(); }
  });
  QObject::connect(session, &GeckoSession::eventReceived, &watcher, [&](const QJsonObject &event) {
    if (qEnvironmentVariableIsSet("DALINIRA_MEDIA_CARD_LOG") && event.value("type").toString().startsWith(QLatin1String("media-")))
      std::cerr << QJsonDocument(event).toJson(QJsonDocument::Compact).left(700).constData() << std::endl;
    if (event.value("type") == QLatin1String("error") && event.value("command") == QLatin1String("internal_media")) {
      ++refused;
      std::cerr << "refused: " << event.value("code").toString().toStdString() << std::endl;
    }
  });
  QObject::connect(session, &GeckoSession::mediaSessionChanged, &watcher, [&](const QJsonObject &report) { mainTab = report.value("tabId").toString(); });

  TabManager tabs;
  SessionStore store(base + QStringLiteral("/media-card-session.json"));
  WebAudioEffectsController effects;
  effects.setEnabled(false);
  BrowserServices services;
  services.profileService = &profile;
  services.tabManager = &tabs;
  services.sessionStore = &store;
  services.audioEffects = &effects;
  auto browserWindow = std::make_unique<BrowserWindow>(services);
  BrowserWindow &browser = *browserWindow;
  browser.resize(1300, 860);
  browser.show();
  browser.activateWindow();
  // Why the card is at rest.
  const auto why = [&](const char *when) {
    GeckoEngineView *view = qobject_cast<GeckoEngineView *>(browser.currentEngineView());
    std::cerr << when << ": front " << (view ? view->url().toString().left(40).toStdString() : "-") << ", visible " << (view && view->isVisible())
              << ", active " << (view && view->isEngineActive()) << ", document " << (view && !view->newTabInstance().isEmpty()) << ", exposed "
              << (browser.windowHandle() && browser.windowHandle()->isExposed()) << ", effects " << effects.enabled() << ", live " << !!effects.spectrumTap()
              << ", shown " << QJsonDocument(card).toJson(QJsonDocument::Compact).left(300).constData() << std::endl;
  };
  const auto idle = [](int ms) { waitUntil([] { return false; }, ms); };
  const auto set = [&](const char *key, const QVariant &value) {
    QSettings settings;
    settings.setValue(prefix + key, value);
    settings.sync();
    for (auto *controller : browser.findChildren<GeckoNewTabController *>()) controller->refreshNow();
  };
  const auto indexOf = [&](GeckoEngineView *view) {
    for (int i = 0; i < browser.tabCount(); ++i) if (geckoView(&browser, i) == view) return i;
    return -1;
  };
  const auto newTab = [&] {
    GeckoEngineView *view = geckoView(&browser, browser.addNewTab(QUrl(QStringLiteral("dalinira://newtab/"))));
    CHECK(view && waitUntil([&] { return !view->newTabInstance().isEmpty(); }, 30000));
    return view;
  };
  QPointer<GeckoEngineView> start = newTab();
  const auto show = [&](GeckoEngineView *view) { browser.switchTab(indexOf(view)); };
  const auto close = [&](GeckoEngineView *view) {
    const int count = browser.tabCount();
    browser.closeTab(indexOf(view));
    CHECK(waitUntil([&] { return browser.tabCount() == count - 1; }));
    idle(300);
    show(start);
  };
  set("showMediaWidget", true);
  idle(600);
  CHECK(cards == 0 && state.value("mediaCard") == QJsonValue(true));

  MediaSites sites;
  const auto open = [&](const QUrl &url, const char *name) {
    GeckoEngineView *view = geckoView(&browser, browser.addNewTab(url));
    CHECK(view && waitUntil([&] { return sites.playing.value(name); }, 20000));
    show(start);
    return QPointer<GeckoEngineView>(view);
  };
  const auto shown = [&] {
    for (const QJsonValue &source : card.value("sources").toArray())
      if (source.toObject().value("source") == card.value("source")) return source.toObject();
    return QJsonObject();
  };
  const auto idOf = [&](const char *site) {
    for (const QJsonValue &source : card.value("sources").toArray())
      if (source.toObject().value("site") == QString::fromLatin1(site)) return source.toObject().value("source").toString();
    return QString();
  };
  const auto shows = [&](const char *site, int count) {
    const bool right = waitUntil([&] { return shown().value("site") == QString::fromLatin1(site) && card.value("sources").toArray().size() == count; });
    if (!right) std::cerr << "shown instead of " << site << ": " << QJsonDocument(card).toJson().constData() << std::endl;
    return right;
  };
  // A button of the page, as the host passes it on.
  const auto press = [&](const char *op, const QString &source, double position = -1) {
    GeckoEngineView *view = start.data();
    QJsonObject action{{"kind", "media"}, {"op", op}, {"source", source}};
    if (position >= 0) action.insert("position", position);
    emit view->internalAction({{"type", "internal-action"}, {"tabId", view->hostTabId()}, {"instance", view->newTabInstance()}, {"revision", 1},
                               {"action", action}});
  };
  const auto nowPlaying = [&](const char *name, bool playing) { return waitUntil([&] { return sites.playing.value(name) == playing; }); };

  QWindow *surface = nullptr;
  const auto findSurface = [&] {
    surface = nullptr;
    for (QWindow *window : QGuiApplication::allWindows())
      if (window->inherits("dalinira::engine::wayland::GeckoWaylandPageWindow") && window->isVisible()) surface = window;
    CHECK(surface);
  };
  const auto mouse = [&](QEvent::Type type, const QPointF &at, bool held) {
    QMouseEvent event(type, at, surface->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                      held ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(surface, &event);
    idle(60);
  };
  const auto drag = [&](const QPointF &from, const QPointF &to) {
    mouse(QEvent::MouseMove, from, false);
    mouse(QEvent::MouseButtonPress, from, true);
    for (int i = 1; from != to && i <= 8; ++i) mouse(QEvent::MouseMove, from + (to - from) * i / 8, true);
    mouse(QEvent::MouseButtonRelease, to, false);
    idle(700);
  };

  // A real site, by hand: DALINIRA_MEDIA_CARD_LIVE="address;wait 20;next 1227 413;drag 800>1000 466;…",
  // the places read from a picture; prints what the card shows after each step.
  if (const QStringList live = qEnvironmentVariable("DALINIRA_MEDIA_CARD_LIVE").split(QLatin1Char(';'), Qt::SkipEmptyParts); bridge && !live.isEmpty()) {
    browser.showMaximized();
    set("widgetSize", "medium");
    // With the real sound effects, as in the browser: the bars of the site's own sound.
    if (qEnvironmentVariableIsSet("DALINIRA_MEDIA_CARD_LIVE_EFFECTS")) {
      effects.attachNativePipeWireBridge(bridge);
      effects.setEnabled(true);
      effects.setSpectrumStyle(QStringLiteral("center"));
      effects.setSpectrumPalette(QStringLiteral("traffic"));
    }
    GeckoEngineView *site = geckoView(&browser, browser.addNewTab(QUrl(live.first())));
    CHECK(site);
    int barsBefore = 0;
    for (qsizetype i = 1; i < live.size(); ++i) {
      const QStringList parts = live[i].split(QLatin1Char(' '));
      if (parts[0] == QLatin1String("wait")) {
        idle(parts[1].toInt() * 1000);
      } else if (parts[0] == QLatin1String("card")) {
        show(start);
        idle(2500);
      } else if (parts[0] == QLatin1String("site")) {
        show(site);
        idle(1500);
      } else if (parts[0] == QLatin1String("sleep")) {  // as in the tab's menu; a question is answered with no
        auto *gecko = qobject_cast<GeckoBackend *>(EngineBackend::instance());
        int questions = 0;
        gecko->setDiscardConfirmation([&](QWidget *, const QString &) { ++questions; return false; });
        auto *perf = tabs.performanceManager();
        const auto id = browser.tabInfo(indexOf(site)).uuid;
        QElapsedTimer waited;
        waited.start();
        waitUntil([&] { return perf->canSleepNow(id); }, 30000);  // not while it still loads, as in the menu
        std::cout << "LIVE can sleep " << perf->canSleepNow(id) << " after " << waited.elapsed() << " ms, loading " << site->isLoading()
                  << ", protected " << perf->protectedReasons(id).toInt() << ", playing " << site->isMediaPlaying() << std::endl;
        const bool asked = browser.sleepTabAt(indexOf(site));
        idle(5000);
        std::cout << "LIVE asked " << asked << ", asleep " << browser.isTabSleeping(indexOf(site)) << ", questions " << questions << ", refusal "
                  << site->lifecycleRefusal().toStdString() << std::endl;
        gecko->setDiscardConfirmation({});
      } else if (parts[0] == QLatin1String("mute")) {  // YouTube's own key for it
        findSurface();
        for (const QEvent::Type type : {QEvent::KeyPress, QEvent::KeyRelease}) {
          QKeyEvent event(type, Qt::Key_M, Qt::NoModifier, 58, 0, 0, QStringLiteral("m"));
          QCoreApplication::sendEvent(surface, &event);
        }
        idle(500);
      } else {
        findSurface();
        const QStringList way = parts[1].split(QLatin1Char('>'));
        drag(QPointF(way.first().toDouble(), parts[2].toDouble()), QPointF(way.last().toDouble(), parts[2].toDouble()));
        idle(1500);
      }
      std::cout << "LIVE " << live[i].toStdString() << ": " << (card.isEmpty() ? "no card" : card.value("playing").toBool() ? "playing" : "paused") << " previous "
                << card.value("canPrevious").toBool() << " next " << card.value("canNext").toBool() << " at " << std::round(card.value("position").toDouble()) << " of "
                << std::round(card.value("duration").toDouble()) << " \"" << shown().value("title").toString().left(50).toStdString() << "\" "
                << site->url().toString().mid(8, 60).toStdString() << " bars " << bars - barsBefore << (card.value("look").isObject() ? "" : " (no look)") << std::endl;
      barsBefore = bars;
    }
    browser.close();
    browserWindow.reset();
    EngineBackend::shutdown();
    return 0;
  }

  // On the screen: what it costs, real clicks, and pictures to look at. The
  // bars get a lively sound of the test's own; the sites stay inaudible.
  if (bridge) {
    dalinira::audio::PipeWireAudioBridge sound;
    sound.setActiveForTest(true);
    effects.attachNativePipeWireBridge(&sound);
    effects.setEnabled(true);
    effects.setSpectrumStyle(QStringLiteral("center"));
    effects.setSpectrumPalette(QStringLiteral("blue"));
    const auto tap = effects.spectrumTap();
    CHECK(tap);
    // Made beforehand: the sound's own arithmetic must not be in the figures.
    constexpr qint64 kBlocks = 500;
    std::vector<float> music(2 * 480 * kBlocks);
    for (std::size_t i = 0; i < music.size() / 2; ++i) {
      const double t = double(i) / 48000;
      double value = 0;
      for (int k = 0; k < 24; ++k)
        value += std::pow(0.88, k) * (0.55 + 0.45 * std::sin(2 * M_PI * (0.7 + 0.13 * k) * t + k)) * std::sin(2 * M_PI * 45 * std::pow(1.28, k) * t);
      music[2 * i] = music[2 * i + 1] = float(0.12 * value);
    }
    QTimer writer;
    writer.setTimerType(Qt::PreciseTimer);
    QElapsedTimer clock;
    clock.start();
    qint64 written = 0;
    QObject::connect(&writer, &QTimer::timeout, &writer, [&] {
      for (; written < clock.elapsed() / 10; ++written) {
        if (tap->readerCount() > 0) tap->write(music.data() + 2 * 480 * (written % kBlocks), 480, 48000);
      }
    });
    writer.start(5);
    browser.showMaximized();
    idle(4000);
    const auto cost = [&](const char *what) {
      idle(2500);
      const QMap<QString, double> before = processorSeconds();
      QElapsedTimer passed;
      passed.start();
      idle(8000);
      const QMap<QString, double> after = processorSeconds();
      double sum = 0;
      std::cout << "CPU " << what << ':';
      for (auto it = after.cbegin(); it != after.cend(); ++it) {
        const double share = (it.value() - before.value(it.key())) / double(passed.elapsed()) * 100000;
        sum += share;
        if (share > 0.2) std::cout << ' ' << it.key().toStdString() << ' ' << std::round(share * 10) / 10;
      }
      std::cout << " | together " << std::round(sum * 10) / 10 << " %" << std::endl;
    };
    const auto opening = [&](const char *what) {
      QList<qint64> times;
      for (int i = 0; i < 9; ++i) {
        QElapsedTimer passed;
        passed.start();
        GeckoEngineView *view = geckoView(&browser, browser.addNewTab(QUrl(QStringLiteral("dalinira://newtab/"))));
        CHECK(view && waitUntil([&] { return !view->newTabInstance().isEmpty(); }, 30000));
        times << passed.elapsed();
        idle(500);
        close(view);
      }
      std::sort(times.begin(), times.end());
      std::cout << "OPENING " << what << ": middle " << times[4] << " ms, " << times.first() << " to " << times.last() << std::endl;
    };
    const auto picture = [&](const char *name) {
      idle(1500);
      std::cout << "SHOWN " << name << std::endl;
      idle(4500);
    };
    const bool measured = !qEnvironmentVariableIsSet("DALINIRA_MEDIA_CARD_PICTURES");
    if (measured) {
      idle(25000);  // the start itself is over: extensions, lists
      set("showMediaWidget", false);
      cost("card off, no media");
      opening("card off");
      set("showMediaWidget", true);
      cost("card on, no media");
      // For comparison: any page that changes a small picture 30 times a second.
      sites.pages["/draw"] = "<!doctype html><title>draw</title><canvas id=c width=570 height=80></canvas><script>"
                             "let n=0;const p=c.getContext('2d');setInterval(()=>requestAnimationFrame(()=>{p.clearRect(0,0,570,80);"
                             "for(let i=0;i<95;++i)p.fillRect(i*6,80-(i*7+n*5)%80,4,80);++n}),33)</script>";
      GeckoEngineView *drawing = geckoView(&browser, browser.addNewTab(QUrl(QStringLiteral("http://draw.localhost:%1/draw").arg(sites.serverPort()))));
      CHECK(drawing);
      cost("an ordinary page drawing 30 times a second, no card");
      show(start);
    }
    set("showMediaWidget", true);
    QPointer<GeckoEngineView> one = open(sites.url("video", "a", QStringLiteral("Gece Yürüyüşü (Canlı Kayıt)"), "&next&artist=Deneme%20Orkestras%C4%B1&colour=slateblue"), "a");
    CHECK(shows("video.localhost", 1));
    if (measured) {
      cost("card on, playing");
      opening("card on, playing");
      set("showMediaWidget", false);
      cost("card off, the same playing");
      card = {};  // the card of before must not count
      set("showMediaWidget", true);
      CHECK(shows("video.localhost", 1));
      press("pause", idOf("video.localhost"));
      CHECK(nowPlaying("a", false));
      cost("card on, paused");
      press("play", idOf("video.localhost"));
      CHECK(nowPlaying("a", true));
    }
    QSettings().setValue(QStringLiteral("ui_gecko/browser/backgroundVisible"), true);
    QSettings().setValue(prefix + "theme", "flow");
    set("widgetSize", "medium");
    picture("one");
    QSettings().setValue(QStringLiteral("ui_gecko/browser/backgroundSource"), "custom-color");
    set("customColor", "#f4f6f8");
    picture("clear-light");
    QSettings().setValue(QStringLiteral("ui_gecko/browser/backgroundSource"), "builtin");
    QPointer<GeckoEngineView> two = open(sites.url("music", "b", QStringLiteral("Sabah Radyosu – Uzun Çalma Listesi"), "&next&colour=darkorange"), "b");
    QPointer<GeckoEngineView> three = open(sites.url("podcast", "c", QStringLiteral("Teknoloji Sohbetleri 42. Bölüm"), "&colour=seagreen"), "c");
    CHECK(shows("podcast.localhost", 3));
    // Real clicks on the engine's own window, at places read from a picture:
    // "name x y;…", a drag as "name x>x2 y", an arrow key as "name key Right".
    findSurface();
    std::cout << "page " << surface->width() << 'x' << surface->height() << " at " << surface->position().x() << ',' << surface->position().y()
              << ", window " << browser.width() << 'x' << browser.height() << std::endl;
    picture("three");
    if (qEnvironmentVariableIsSet("DALINIRA_MEDIA_CARD_CLICKS")) {
      set("mediaCardOpacity", 40);
      set("mediaBarsOpacity", 60);
    }
    for (const QString &step : qEnvironmentVariable("DALINIRA_MEDIA_CARD_CLICKS").split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
      const QStringList parts = step.split(QLatin1Char(' '));
      CHECK(parts.size() == 3);
      sites.told.clear();
      if (parts[1] == QLatin1String("key")) {
        for (const QEvent::Type type : {QEvent::KeyPress, QEvent::KeyRelease}) {
          QKeyEvent event(type, parts[2] == QLatin1String("Left") ? Qt::Key_Left : Qt::Key_Right, Qt::NoModifier, parts[2] == QLatin1String("Left") ? 113 : 114, 0, 0);
          QCoreApplication::sendEvent(surface, &event);
        }
        idle(900);
      } else {
        const QStringList way = parts[1].split(QLatin1Char('>'));
        drag(QPointF(way.first().toDouble(), parts[2].toDouble()), QPointF(way.last().toDouble(), parts[2].toDouble()));
      }
      std::cout << "CLICK " << parts[0].toStdString() << ": shown " << shown().value("site").toString().toStdString() << (card.value("playing").toBool() ? " playing" : " paused");
      for (auto it = sites.told.cbegin(); it != sites.told.cend(); ++it) std::cout << ", " << it.key().constData() << " told " << it.value().join(' ').constData();
      std::cout << ", front " << browser.currentEngineView()->url().host().toStdString() << ", card background "
                << GeckoNewTabController::currentVisualState().value("mediaCardOpacity").toInt() << " bars "
                << GeckoNewTabController::currentVisualState().value("mediaBarsOpacity").toInt() << " on "
                << GeckoNewTabController::currentVisualState().value("showMediaWidget").toBool() << std::endl;
      picture(parts[0].toUtf8().constData());
    }
    show(start);
    set("mediaCardOpacity", 70);
    set("widgetPosition", "right");
    picture("side");
    writer.stop();
    effects.setEnabled(false);
    effects.attachNativePipeWireBridge(nullptr);
    browser.close();
    browserWindow.reset();
    EngineBackend::shutdown();
    return 0;
  }

  // One source: a title that looks like a program, no steps.
  const QString evil = QStringLiteral("<script>alert(1)</script> & <img src=x onerror=alert(2)>");
  QPointer<GeckoEngineView> a = open(sites.url("video", "a", evil), "a");
  CHECK(shows("video.localhost", 1));
  CHECK(waitUntil([&] { return card.value("playing").toBool() && card.value("hasPosition").toBool() && !art.isEmpty(); }));
  CHECK(shown().value("title").toString() == evil && card.value("artist").toString() == QLatin1String("Artist of a"));
  CHECK(!card.value("canNext").toBool() && !card.value("canPrevious").toBool() && card.value("canSeek").toBool());
  CHECK(std::abs(card.value("duration").toDouble() - 40) < 0.5);
  {
    const QImage cover = QImage::fromData(QByteArray::fromBase64(art.mid(art.indexOf(',') + 1).toLatin1()), "JPEG");
    std::cout << "cover " << cover.width() << 'x' << cover.height() << ", " << art.size() << " characters" << std::endl;
    CHECK(art.startsWith(QLatin1String("data:image/jpeg;base64,")) && cover.width() == 256 && cover.height() == 144);
    CHECK(QColor(cover.pixel(128, 70)).green() > 90 && QColor(cover.pixel(128, 70)).red() < 40);
  }
  press("next", idOf("video.localhost"));
  sites.told.clear();
  idle(1500);
  press("seek", idOf("video.localhost"));  // without a place: nothing
  for (const double place : {30.0, 12.0}) {
    press("seek", idOf("video.localhost"), place);
    idle(1500);
  }
  std::cout << "put at 30 and 12: " << sites.told.value("a").join(' ').constData() << std::endl;
  CHECK(sites.told.value("a") == (QList<QByteArray>{"at30", "at12"}) && sites.playing.value("a") && card.value("playing").toBool());
  const int before = cards;
  idle(3000);
  CHECK(cards == before);  // the time goes on in the page, without messages
  std::cout << "PASS one source: title as text, cover from memory, seeking, no next where the site has none" << std::endl;

  // Turned off and on again while the same thing plays: the page is told anew.
  set("showMediaWidget", false);
  idle(600);
  card = {};
  art.clear();
  set("showMediaWidget", true);
  CHECK(shows("video.localhost", 1) && waitUntil([&] { return !art.isEmpty(); }));

  // Two: the newest start is shown; the title is short.
  QPointer<GeckoEngineView> b = open(sites.url("music", "b", QString(5000, QLatin1Char('x')), "&next"), "b");
  CHECK(shows("music.localhost", 2) && shown().value("title").toString().size() == 200);
  CHECK(waitUntil([&] { return card.value("canNext").toBool() && card.value("canPrevious").toBool(); }) && sites.playing.value("a"));
  sites.told.clear();
  press("next", card.value("source").toString());
  CHECK(waitUntil([&] { return sites.told.value("b").contains("nexttrack"); }) && sites.told.value("a").isEmpty());
  // Chosen: nothing starts or stops.
  press("select", idOf("video.localhost"));
  CHECK(shows("video.localhost", 2));
  idle(700);
  CHECK(sites.playing.value("a") && sites.playing.value("b"));
  // Paused on the card: it stays there although the other one plays; the
  // desktop's controls go to the playing one, as ever.
  press("pause", idOf("video.localhost"));
  CHECK(nowPlaying("a", false) && waitUntil([&] { return !card.value("playing").toBool(); }));
  idle(2500);
  CHECK(shows("video.localhost", 2) && sites.playing.value("b") && !sites.playing.value("a") && mainTab == b->hostTabId());
  press("play", idOf("video.localhost"));
  CHECK(nowPlaying("a", true) && waitUntil([&] { return card.value("playing").toBool(); }) && shows("video.localhost", 2));
  std::cout << "PASS two sources: choosing, pausing and playing on the card" << std::endl;

  // A site that stops itself for a jump or for the next song goes on playing;
  // paused on the card it stays paused, and a jump starts nothing.
  {
    QPointer<GeckoEngineView> s = open(sites.url("stops", "s", QStringLiteral("Stops"), "&next&stops"), "s");
    CHECK(shows("stops.localhost", 3) && waitUntil([&] { return card.value("canSeek").toBool() && card.value("canNext").toBool(); }));
    for (const char *op : {"seek", "next", "previous"}) {
      sites.told.clear();
      if (QByteArrayView(op) == "seek") press(op, idOf("stops.localhost"), 25);
      else press(op, idOf("stops.localhost"));
      CHECK(waitUntil([&] { return sites.told.value("s").contains("pause"); }) && nowPlaying("s", true));
      std::cout << op << ": " << sites.told.value("s").join(' ').constData() << std::endl;
      idle(600);
    }
    press("seek", idOf("stops.localhost"), 10);
    idle(300);
    press("pause", idOf("stops.localhost"));
    CHECK(nowPlaying("s", false));
    idle(2500);
    CHECK(!sites.playing.value("s"));
    press("seek", idOf("stops.localhost"), 20);
    idle(2500);
    CHECK(!sites.playing.value("s") && sites.playing.value("a") && sites.playing.value("b"));
    close(s);
    CHECK(waitUntil([&] { return card.value("sources").toArray().size() == 2; }));
  }
  std::cout << "PASS a site that stops itself for a jump or the next song goes on playing" << std::endl;

  // Every test page has YouTube's own buttons; an address that only looks like
  // YouTube's gets no help from them.
  {
    QPointer<GeckoEngineView> y = open(sites.url("www.youtube.com", "y", QStringLiteral("Alike")), "y");
    CHECK(shows("youtube.com.localhost", 3));
    idle(1200);
    CHECK(card.value("canSeek").toBool() && !card.value("canNext").toBool() && !card.value("canPrevious").toBool());
    press("next", idOf("youtube.com.localhost"));
    idle(700);
    CHECK(!sites.told.value("y").contains("clicked"));
    close(y);
    CHECK(waitUntil([&] { return card.value("sources").toArray().size() == 2; }));
  }
  std::cout << "PASS a site that only looks like YouTube keeps its buttons off" << std::endl;

  // A playing tab sleeps when the user says so, without a question, and the
  // card goes with it. By the clock only if the setting allows it.
  {
    auto *perf = tabs.performanceManager();
    int questions = 0;
    auto *gecko = qobject_cast<GeckoBackend *>(EngineBackend::instance());
    CHECK(perf && gecko);
    gecko->setDiscardConfirmation([&](QWidget *, const QString &) { ++questions; return false; });
    QPointer<GeckoEngineView> z = open(sites.url("sleepy", "z", QStringLiteral("Sleepy"), "&leaves"), "z");
    CHECK(shows("sleepy.localhost", 3) && waitUntil([&] { return z->isMediaPlaying() && z->isAudible() && !z->isLoading(); }, 15000));
    const auto id = browser.tabInfo(indexOf(z)).uuid;
    const auto gone = [&] { return perf->isTabDiscarded(id) && card.value("sources").toArray().size() == 2; };
    const auto again = [&] {
      show(z);  // wakes it; a page starts its sound only once it was seen
      CHECK(waitUntil([&] { return z->isMediaPlaying() && z->isAudible() && !z->isLoading(); }, 20000));
      show(start);
    };
    const bool asked = browser.sleepTabAt(indexOf(z)), slept = asked && waitUntil(gone, 10000);
    if (!slept)
      std::cerr << "asked " << asked << ", can " << perf->canSleepNow(id) << ", asleep " << perf->isTabDiscarded(id) << ", protected "
                << perf->protectedReasons(id).toInt() << ", loading " << z->isLoading() << ", refusal " << z->lifecycleRefusal().toStdString()
                << ", sources " << card.value("sources").toArray().size() << std::endl;
    CHECK(slept && questions == 0 && !z->isAudible());
    again();
    // The other tabs are pinned: those stay awake in any case.
    const auto pinOthers = [&](bool pinned) {
      for (int i = 0; i < browser.tabCount(); ++i)
        if (browser.tabInfo(i).uuid != id) perf->setTabPinned(browser.tabInfo(i).uuid, pinned);
    };
    pinOthers(true);
    const auto mode = perf->policyMode();
    const auto delay = perf->sleepAfterMs();
    perf->setSleepMediaTabs(false);
    perf->setPolicyMode(dalinira::PerformancePolicyMode::MemorySaver);
    perf->setSleepAfterMs(500);
    idle(4000);
    CHECK(!perf->isTabDiscarded(id) && !perf->isTabFrozen(id) && z->isMediaPlaying());
    perf->setSleepMediaTabs(true);
    const bool byTheClock = waitUntil(gone, 20000);
    if (!byTheClock)
      std::cerr << "by the clock: asleep " << perf->isTabDiscarded(id) << ", protected " << perf->protectedReasons(id).toInt() << ", refusal "
                << z->lifecycleRefusal().toStdString() << ", sources " << card.value("sources").toArray().size() << std::endl;
    CHECK(byTheClock && questions == 0);
    perf->setPolicyMode(mode);
    perf->setSleepAfterMs(delay);
    perf->setSleepMediaTabs(false);
    pinOthers(false);
    close(z);
  }
  std::cout << "PASS a playing tab sleeps by hand, and by the clock only if allowed" << std::endl;

  // Three, one of them live.
  QPointer<GeckoEngineView> c = open(sites.url("radio", "c", QStringLiteral("Canlı yayın"), "&live"), "c");
  CHECK(shows("radio.localhost", 3) && waitUntil([&] { return !card.value("hasPosition").toBool(); }));
  CHECK(!card.value("canSeek").toBool());
  press("select", idOf("music.localhost"));
  CHECK(shows("music.localhost", 3));
  const QJsonObject three = card;
  // Started anew by the user, in its own tab.
  show(c);
  sites.orders["c"] = "pause";
  CHECK(nowPlaying("c", false));
  sites.orders["c"] = "play";
  CHECK(nowPlaying("c", true));
  show(start);
  CHECK(shows("radio.localhost", 3));
  // Something in the background going on by itself takes nothing over.
  press("select", idOf("music.localhost"));
  CHECK(shows("music.localhost", 3));
  sites.orders["a"] = "pause";
  CHECK(nowPlaying("a", false));
  sites.orders["a"] = "play";
  CHECK(nowPlaying("a", true));
  idle(700);
  CHECK(shows("music.localhost", 3));
  // Its tab closed: another one, and its old button does nothing any more.
  const QString gone = idOf("music.localhost");
  close(b);
  CHECK(waitUntil([&] { return !shown().isEmpty() && card.value("sources").toArray().size() == 2 && idOf("music.localhost").isEmpty(); }));
  show(start);
  const QString left = card.value("source").toString();
  press("pause", gone);
  press("pause", QStringLiteral("0123456789abcdef"));
  idle(900);
  CHECK(sites.playing.value("a") && sites.playing.value("c") && card.value("source").toString() == left);
  std::cout << "PASS three sources: live, a new start, a closed tab; no command for another tab" << std::endl;

  // The title leads to the tab.
  press("raise", idOf("video.localhost"));
  CHECK(waitUntil([&] { return browser.currentEngineView() == a; }));
  show(start);

  // Another site in the same tab is another source.
  const QString radio = idOf("radio.localhost");
  c->load(sites.url("talk", "d", QStringLiteral("Söyleşi")));
  CHECK(waitUntil([&] { return !idOf("talk.localhost").isEmpty() && idOf("talk.localhost") != radio; }, 20000));

  // DaliNira's own player.
  const QString path = base + QStringLiteral("/own.wav");
  QFile file(path);
  CHECK(file.open(QIODevice::WriteOnly) && file.write(sites.song) > 0);
  file.close();
  const int own = browser.openLocalMedia(*LocalMediaRouting::chosenFileRequest(path));
  CHECK(own >= 0);
  QPointer<GeckoEngineView> player = geckoView(&browser, own);
  const QByteArray ownName = I18n::text(QStringLiteral("menu.media_player")).toUtf8();
  idle(1500);
  start = newTab();  // the player took the empty New Tab's place
  CHECK(waitUntil([&] { return shown().value("site").toString().toUtf8() == ownName; }, 15000));
  CHECK(!shown().contains("icon") && shown().value("title").toString().contains(QLatin1String("own")));
  const QUrl address = player->findChild<MediaPlayerTab *>()->delivery()->playerUrl();
  for (const QByteArray &secret : {QByteArray("127.0.0.1"), QByteArray("http"), address.path().split('/').value(1).toLatin1(), a->hostTabId().toLatin1(),
                                   player->hostTabId().toLatin1(), path.toUtf8()})
    CHECK(!secret.isEmpty() && !everything.contains(secret));
  close(player);
  CHECK(waitUntil([&] { return card.value("sources").toArray().size() == 2; }));
  std::cout << "PASS the own player is a source; no address and no tab's id reaches the page" << std::endl;

  // Private windows: no card, and their media in nobody's card.
  {
    const auto privateProfile = std::make_shared<BrowserProfileService>(base + QStringLiteral("/private-profile"), nullptr, nullptr, true);
    BrowserServices privateServices;
    privateServices.profileService = privateProfile.get();
    privateServices.privateProfileOwner = privateProfile;
    privateServices.audioEffects = &effects;
    CHECK(privateProfile->isPrivate());
    privateProfile->setAutoplayPolicy(QStringLiteral("allow"));
    auto privateWindow = std::make_unique<BrowserWindow>(privateServices);
    privateWindow->show();
    const int count = cards;
    state = {};
    GeckoEngineView *view = geckoView(privateWindow.get(), privateWindow->addNewTab(QUrl(QStringLiteral("dalinira://newtab/"))));
    CHECK(view && waitUntil([&] { return !view->newTabInstance().isEmpty(); }, 30000));
    CHECK(state.value("mediaCard") == QJsonValue(false));
    const int page = privateWindow->addNewTab(sites.url("secret", "p", QStringLiteral("Gizli")));
    CHECK(page >= 0 && waitUntil([&] { return sites.playing.value("p"); }, 20000));
    idle(1500);
    CHECK(!everything.contains("secret") && !everything.contains("Gizli") && card.value("sources").toArray().size() == 2);
    for (auto *controller : privateWindow->findChildren<GeckoNewTabController *>()) controller->refreshNow();
    Q_UNUSED(count);
    privateWindow->close();
    privateWindow.reset();
    idle(300);
    browser.activateWindow();
  }
  std::cout << "PASS private windows have no card and appear in none" << std::endl;

  // The bars: read only while they can be seen and their source plays.
  if (!bridge) {
    dalinira::audio::PipeWireAudioBridge sound;
    sound.setActiveForTest(true);
    effects.attachNativePipeWireBridge(&sound);
    effects.setEnabled(true);
    const auto tap = effects.spectrumTap();
    CHECK(tap);
    std::vector<float> block(2 * 480);
    QTimer writer;
    writer.setTimerType(Qt::PreciseTimer);
    QElapsedTimer clock;
    clock.start();
    qint64 written = 0;
    QObject::connect(&writer, &QTimer::timeout, &writer, [&] {
      for (; written < clock.elapsed() / 10; ++written) {
        for (std::size_t i = 0; i < 480; ++i) {
          const double t = double(written * 480 + qint64(i)) / 48000;
          block[2 * i] = block[2 * i + 1] = float(0.5 * std::sin(2 * M_PI * 50 * t) * (0.5 + 0.5 * std::sin(2 * M_PI * 3 * t)));
        }
        if (tap->readerCount() > 0) tap->write(block.data(), 480, 48000);
      }
    });
    writer.start(5);
    const auto listening = [&](int readers) { return waitUntil([&] { return tap->readerCount() == readers; }, 5000); };
    const auto silent = [&](const char *when) {
      const bool stopped = listening(0);
      idle(200);
      const int count = bars, told = cards;
      idle(700);
      if (!stopped || bars != count || cards != told) std::cerr << "not at rest: " << when << ' ' << tap->readerCount() << ' ' << bars - count << std::endl;
      return stopped && bars == count && cards == told;
    };
    const auto running = [&] {
      const bool on = listening(1);
      const int count = bars;
      const bool moving = on && waitUntil([&] { return bars > count + 5; }, 5000);
      if (!moving) why("no bars");
      return moving;
    };
    CHECK(card.value("playing").toBool() && running());
    CHECK(waitUntil([&] { return card.value("look").toObject().value("style").toString() == effects.spectrumStyle(); }));
    int count = bars;
    idle(3000);
    std::cout << "pictures in three seconds: " << bars - count << std::endl;
    CHECK(bars - count > 45 && bars - count <= 91);
    effects.setSpectrumStyle(QStringLiteral("led"));
    effects.setSpectrumPalette(QStringLiteral("orange"));
    CHECK(waitUntil([&] { return card.value("look").toObject().value("style") == QLatin1String("led") && card.value("look").toObject().value("palette") == QLatin1String("orange"); }));
    // Several New Tabs: only the one that is seen.
    QPointer<GeckoEngineView> second = newTab();
    CHECK(running());
    barsTabs.clear();
    idle(500);
    CHECK(!barsTabs.isEmpty() && barsTabs.count(second->hostTabId()) == barsTabs.size());
    close(second);
    CHECK(running());
    show(a);
    CHECK(silent("another tab in front"));
    show(start);
    CHECK(running());
    press("pause", card.value("source").toString());
    CHECK(silent("paused") && rests > 0);
    press("play", card.value("source").toString());
    CHECK(running());
    browser.showMinimized();
    CHECK(silent("minimised"));
    browser.showNormal();
    CHECK(running());
    set("mediaBarsOpacity", 0);
    CHECK(silent("bars see-through") && card.value("look").isNull());
    set("mediaBarsOpacity", 100);
    CHECK(running());
    QSettings().setValue(QStringLiteral("ui/reduceMotion"), true);
    set("mediaBarsOpacity", 90);
    CHECK(silent("less motion") && card.value("look").isNull());
    QSettings().remove(QStringLiteral("ui/reduceMotion"));
    set("mediaBarsOpacity", 100);
    CHECK(running());
    effects.setEnabled(false);
    CHECK(silent("effects off"));
    effects.setEnabled(true);
    CHECK(running());
    set("showMediaWidget", false);
    CHECK(silent("card off"));
    sites.orders["a"] = "pause";
    idle(1200);
    CHECK(silent("card off, something changes"));
    set("showMediaWidget", true);
    CHECK(waitUntil([&] { return card.value("sources").toArray().size() == 2; }));
    writer.stop();
    effects.attachNativePipeWireBridge(nullptr);
    std::cout << "PASS bars at most 30 a second, for the seen New Tab only; at rest nobody listens" << std::endl;
  }

  // The page itself.
  {
    QFile script(QStringLiteral(DALINIRA_NEW_TAB_SCRIPT));
    CHECK(script.open(QIODevice::ReadOnly) && three.value("sources").toArray().size() == 3);
    // As in the real page: the script runs before the content is there.
    const QByteArray code = "<!doctype html><script>" + script.readAll() + "</script>";
    auto &i18n = dalinira::i18n::LanguageManager::instance();
    for (const char *language : {"tr", "en", "fr", "ar"}) {
      i18n.setLanguagePreference(QString::fromLatin1(language));
      sites.pages.insert(QByteArray("/card/") + language,
                         code + newTabHtml(QStringLiteral("Google"), {}, {}, 0, true, {}, NewTabTransport::GeckoDocument).toUtf8());
    }
    i18n.setLanguagePreference(QStringLiteral("tr"));
    const auto json = [](const QJsonObject &object) { return QJsonDocument(object).toJson(QJsonDocument::Compact).replace("</", "<\\/"); };
    QJsonObject look = AudioSpectrumWidget::playerLook(QStringLiteral("blue"));
    look.insert("style", "bars");
    QJsonObject shownCard = three;
    shownCard.insert("hasPosition", true);
    shownCard.insert("duration", 4000);
    shownCard.insert("position", 3700);
    shownCard.insert("canBack", true);
    shownCard.insert("canForward", true);
    shownCard.insert("source", idOf("video.localhost"));
    sites.pages.insert("/layout?title=", QByteArray(kCardLayout).replace("@@STATE@@", json(state)).replace("@@CARD@@", json(shownCard)).replace("@@LOOK@@", json(look)));
    browser.resize(1700, 1000);
    CHECK(browser.addNewTab(sites.url("card", "layout", {})) >= 0);
    CHECK(waitUntil([&] { return !sites.result.isEmpty(); }, 60000));
    const QList<QByteArray> lines = sites.result.split('\n');
    for (const QByteArray &line : lines) std::cerr << line.constData() << std::endl;
    CHECK(lines.size() == 2 && lines[1].isEmpty() && lines[0].toInt() > 20000);
    std::cout << "PASS the page: three positions, three sizes, six widths, four languages; live, bars, sliders" << std::endl;
    close(qobject_cast<GeckoEngineView *>(browser.currentEngineView()));
  }

  // Nothing of it on the disk.
  QSettings().sync();
  QFile stored(QSettings().fileName());
  CHECK(stored.open(QIODevice::ReadOnly) && !stored.readAll().contains("Artist of"));
  CHECK(refused == 0);

  // The last one closed: no card.
  close(a);
  close(c);
  CHECK(waitUntil([&] { return card.isEmpty(); }));
  std::cout << "PASS nothing plays: no card" << std::endl;
  browser.close();
  browserWindow.reset();
  EngineBackend::shutdown();
  return 0;
}

// --player-list, real Gecko host: the Media Player's list, inaudibly.
int runPlayerList(BrowserProfileService &profile, GeckoSession *session, const QString &base) {
  QProcess sound;
  sound.start(QStringLiteral("pactl"), {"info"});
  const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
  if (!sound.waitForFinished(5000) || sound.exitCode() != 0 || ffmpeg.isEmpty()) {
    std::cout << "SKIPPED no sound server or no ffmpeg" << std::endl;
    EngineBackend::shutdown();
    return 77;
  }
  const auto write = [&](const QString &name, const QByteArray &bytes) {
    QFile file(base + QLatin1Char('/') + name);
    CHECK(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size());
    return file.fileName();
  };
  QStringList ten;
  for (int i = 1; i <= 10; ++i)
    ten << write(i == 3 ? QStringLiteral("<img src=x onerror=window.hacked=1><script>window.hacked=2<>.wav") : QStringLiteral("song %1.wav").arg(i), quietWav());
  // An MP3 by its first bytes, and nothing in it.
  const QByteArray noise = QByteArray::fromHex("49443303000000000000") + QByteArray(6000, 'x');
  const QString broken = write(QStringLiteral("broken.mp3"), noise), last = write(QStringLiteral("last.mp3"), noise), text = write(QStringLiteral("text.txt"), "text");
  const QString clip = base + QStringLiteral("/clip.mp4");
  QProcess encoder;
  encoder.start(ffmpeg, {"-nostdin", "-v", "error", "-f", "lavfi", "-i", "testsrc=s=320x240:r=10:d=8", "-f", "lavfi", "-i", "sine=duration=8", "-af",
                         "volume=0.001", "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac", clip});
  CHECK(encoder.waitForFinished(20000) && encoder.exitCode() == 0);

  TabManager tabs;
  SessionStore store(base + QStringLiteral("/list-session.json"));
  WebAudioEffectsController effects;
  effects.setEnabled(false);
  effects.setPlayerBarsShown(true);
  BrowserServices services;
  services.profileService = &profile;
  services.tabManager = &tabs;
  services.sessionStore = &store;
  services.audioEffects = &effects;
  BrowserWindow browser(services);
  browser.resize(1000, 700);
  browser.show();
  {
    MediaPlayerTab own({nullptr, &profile, &effects, false});
    CHECK(!own.start().isEmpty());
    LocalMediaDelivery &player = *own.delivery();
    player.audioReady = [] { return true; };
    int dialogs = 0, tab = -1;
    player.filesRequested = [&](bool folder) { dialogs += !folder; };
    std::optional<QByteArray> result;
    ProbedPlayer server(player, kListProbe, [&](const QByteArray &name, const QByteArray &value) -> QByteArray {
      if (name == "add/ten") player.playlist().addPaths(ten);
      if (name == "add/more") player.playlist().addPaths({broken, clip, text, ten[0], last});
      if (name == "clear-broken") { player.playlist().clear(); player.playlist().addPaths({broken, last}); }
      if (name.startsWith("effects-")) effects.setEnabled(name.endsWith("on"));
      if (name.startsWith("media/"))  // as MprisService passes it on
        if (auto *view = qobject_cast<GeckoEngineView *>(browser.tabInfo(tab).engineView.data()))
          session->sendMediaControlAction(view->hostTabId(), QString::fromLatin1(name.mid(6)), 0, 0);
      if (name == "end") result = value;
      return {};
    });
    tab = browser.addNewTab(server.url());
    CHECK(tab >= 0);
    CHECK(waitUntil([&] { return result.has_value(); }, 200000));
    for (const QJsonValue &line : QJsonDocument::fromJson(*result).array()) std::cerr << line.toString().toStdString() << std::endl;
    CHECK(*result == "[]" && dialogs == 1);
    for (const QString &file : std::as_const(ten)) CHECK(QFile::exists(file));
    browser.closeTab(tab);
  }
  std::cout << "PASS the list: ten files, buttons, desktop buttons, by itself, removal, mixed and broken files, names as text, numbers only" << std::endl;

  // The real tab: twenty songs leave nothing behind, and closing ends it all.
  browser.showMediaPlayer();
  auto *own = browser.currentEngineView()->findChild<MediaPlayerTab *>();
  CHECK(own);
  const QPointer<LocalMediaDelivery> player = own->delivery();
  player->playlist().addPaths(ten);
  const auto plays = [&](quint32 id) {
    auto *view = qobject_cast<GeckoEngineView *>(browser.currentEngineView());
    const auto *hostView = view ? session->view(view->hostTabId()) : nullptr;
    return player->currentId() == id && hostView && hostView->isMediaInUse();
  };
  CHECK(waitUntil([&] { return plays(1); }, 40000));
  struct Use { int processes = 0; double megabytes = 0; };
  const auto use = [] {
    Use all;
    QHash<qint64, qint64> parents;
    QHash<qint64, double> memory;
    for (const QString &entry : QDir(QStringLiteral("/proc")).entryList(QDir::Dirs)) {
      QFile status(QStringLiteral("/proc/%1/status").arg(entry));
      if (!entry.at(0).isDigit() || !status.open(QIODevice::ReadOnly)) continue;
      const QString text = QString::fromUtf8(status.readAll());
      static const QRegularExpression parent(QStringLiteral("PPid:\\s+(\\d+)")), own(QStringLiteral("RssAnon:\\s+(\\d+)"));
      parents.insert(entry.toLongLong(), parent.match(text).captured(1).toLongLong());
      // (The extensions' process loads uBlock's lists meanwhile: its memory
      // moves by hundreds of megabytes on its own, up and down.)
      const bool extensions = text.startsWith(QLatin1String("Name:\tWebExtensions\n"));
      memory.insert(entry.toLongLong(), extensions ? 0 : own.match(text).captured(1).toDouble() / 1024);
    }
    for (auto it = parents.cbegin(); it != parents.cend(); ++it)
      for (qint64 pid = it.key(); pid > 1; pid = parents.value(pid))
        if (pid == QCoreApplication::applicationPid()) { ++all.processes; all.megabytes += memory.value(it.key()); break; }
    return all;
  };
  const auto change = [&](int times) {
    for (int i = 0; i < times; ++i) {
      const quint32 id = 2 + i % 9;
      CHECK(player->playNow(player->playlist().find(id)->request) == id);
      CHECK(waitUntil([&] { return player->currentId() == id; }));
      waitUntil([] { return false; }, 350);
    }
    waitUntil([] { return false; }, 2500);
    return use();
  };
  const Use before = change(4), after = change(20), later = change(20);
  std::cout << "twenty songs: " << before.processes << " -> " << after.processes << " processes, " << before.megabytes << " -> " << after.megabytes
            << " MB of their own; twenty more: " << later.processes << ", " << later.megabytes << std::endl;
  CHECK(later.processes <= before.processes && after.megabytes < before.megabytes + 25 && later.megabytes < after.megabytes + 15);
  CHECK(player->findChildren<QTcpSocket *>().size() < 12);
  const quint16 port = player->serverPort();
  browser.closeTab(browser.tabStrip()->currentIndex());
  CHECK(waitUntil([&] { return !player; }, 20000));
  QTcpSocket gone;
  gone.connectToHost(QHostAddress::LocalHost, port);
  CHECK(waitUntil([&] { return gone.state() == QAbstractSocket::UnconnectedState; }));
  CHECK(waitUntil([] { return QProcess::execute(QStringLiteral("pgrep"), {"-P", QString::number(QCoreApplication::applicationPid()), "ffmpeg"}) == 1; }, 5000));
  std::cout << "PASS song changes leave nothing behind; closing the tab ends the server and ffmpeg" << std::endl;
  browser.close();
  EngineBackend::shutdown();
  return 0;
}

// --media-player: the Media Player tab, its files and what is kept of them.
int runMediaPlayer(BrowserProfileService &profile, GeckoSession *session, const QString &base) {
  const QString id = QStringLiteral("media-player");
  const QString folder = base + QStringLiteral("/benim-muzigim");
  CHECK(QDir().mkpath(folder));
  const auto write = [&](const char *name, const QByteArray &bytes) {
    QFile file(folder + QLatin1Char('/') + QLatin1String(name));
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() ? file.fileName() : QString();
  };
  const QString song = write("gizli-sarki.wav", quietWav()), other = write("diger.wav", quietWav()),
                text = write("not.mp3", "just text");
  CHECK(!song.isEmpty() && !other.isEmpty() && !text.isEmpty());
  TabManager tabs;
  SessionStore store(base + QStringLiteral("/player-session.json"));
  BrowserServices services;
  services.profileService = &profile;
  services.tabManager = &tabs;
  services.sessionStore = &store;
  BrowserWindow browser(services);
  browser.resize(1000, 700);
  browser.show();
  const auto count = [&](const QString &internalId) {
    int found = 0;
    for (int i = 0; i < browser.tabCount(); ++i) found += browser.tabInfo(i).internalId == internalId;
    return found;
  };
  const int first = browser.addNewTab(QUrl(QStringLiteral("https://bir.fake.test/")));
  CHECK(first >= 0);
  CHECK(browser.findChildren<MediaPlayerTab *>().isEmpty());  // nothing runs before it is opened

  // No key is assigned; a page or a command line cannot open it.
  CHECK(dalinira::KeyboardShortcutService::instance().shortcuts(QStringLiteral("dalinira.media_player")).isEmpty());
  browser.addNewTab(QUrl(QStringLiteral("dalinira://media-player")));
  CHECK(count(id) == 0);
  browser.showMediaPlayer();
  browser.switchTab(first);
  browser.showMediaPlayer();
  CHECK(count(id) == 1);
  const auto playerTab = [&] {
    for (int i = 0; i < browser.tabCount(); ++i) if (browser.tabInfo(i).internalId == id) return i;
    return -1;
  };
  QPointer<EngineView> view = browser.tabInfo(playerTab()).engineView;
  auto *player = view->findChild<MediaPlayerTab *>();
  CHECK(player && player->delivery()->playlist().items().isEmpty());
  LocalMediaPlaylist &list = player->delivery()->playlist();
  const auto files = [&] {
    QStringList names;
    for (const LocalMediaItem &item : list.items()) names << QFileInfo(item.request.path).fileName();
    return names;
  };
  const auto settled = [&](const QStringList &names) { return waitUntil([&] { return !list.isAdding() && files() == names; }); };
  auto *omnibox = browser.findChild<QLineEdit *>(QStringLiteral("omnibox"));
  if (!omnibox) for (QLineEdit *edit : browser.findChildren<QLineEdit *>()) if (edit->text() == QLatin1String("dalinira://media-player")) omnibox = edit;
  CHECK(omnibox && omnibox->text() == QLatin1String("dalinira://media-player"));
  CHECK(browser.tabInfo(playerTab()).title == I18n::text(QStringLiteral("menu.media_player")));
  std::cout << "PASS one Media Player tab, opened by the user only" << std::endl;

  // Files dropped on the page: from another application only, media only.
  const auto drop = [&](const QList<QUrl> &urls, const char *format = nullptr) {
    QMimeData data;
    data.setUrls(urls);
    if (format) data.setData(QString::fromLatin1(format), "x");
    QDragEnterEvent enter(QPoint(20, 20), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(view, &enter);
    QDropEvent event(QPointF(20, 20), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    if (enter.isAccepted()) QApplication::sendEvent(view, &event);
    return enter.isAccepted();
  };
  CHECK(!drop({QUrl(QStringLiteral("https://evil.test/a.mp3"))}) && !drop({QUrl::fromLocalFile(song)}, "text/x-moz-url") && files().isEmpty());
  CHECK(drop({QUrl::fromLocalFile(song), QUrl::fromLocalFile(text), QUrl::fromLocalFile(other)}) && settled({"gizli-sarki.wav", "diger.wav"}));
  CHECK(count(id) == 1);
  // The Downloads page and the downloads popup play in the same tab.
  LocalMediaOpenRequest downloaded;
  downloaded.path = write("inen.wav", quietWav());
  downloaded.allowedRoot = folder;
  downloaded.playerKind = LocalMediaPlayerKind::Audio;
  browser.switchTab(first);
  auto *popup = browser.findChild<DownloadPopup *>();
  CHECK(popup);
  emit popup->openLocalMediaRequested(downloaded);
  CHECK(browser.tabStrip()->currentIndex() == playerTab() && count(id) == 1 && settled({"gizli-sarki.wav", "diger.wav", "inen.wav"}));
  browser.switchTab(first);
  CHECK(browser.openLocalMedia(downloaded) == playerTab() && count(id) == 1 && files().size() == 3);
  downloaded.path = QStringLiteral("/etc/passwd");
  CHECK(browser.openLocalMedia(downloaded) == -1 && files().size() == 3);
  browser.switchTab(first);
  browser.navigateCurrentTab(QUrl(QStringLiteral("https://iki.fake.test/")));
  browser.showMediaPlayer();
  CHECK(count(id) == 1 && browser.tabInfo(playerTab()).engineView == view);
  CHECK(!browser.tabInfo(playerTab()).url.toString().contains(QStringLiteral("diger")) && browser.tabInfo(playerTab()).title == I18n::text(QStringLiteral("menu.media_player")));
  std::cout << "PASS menu, downloads and dropped files share the one tab" << std::endl;

  // Closing ends it; nothing about the files is kept. (A page without a
  // document yet cannot close.)
  const auto loaded = [&] {
    auto *gecko = qobject_cast<GeckoEngineView *>(view.data());
    const auto *hostView = gecko ? session->view(gecko->hostTabId()) : nullptr;
    return hostView && !hostView->documentId().isEmpty();
  };
  CHECK(waitUntil(loaded));
  const QPointer<LocalMediaDelivery> server = player->delivery();
  browser.closeTab(playerTab());
  // A file opened meanwhile gets a tab of its own.
  downloaded.path = other;
  const int fresh = browser.openLocalMedia(downloaded);
  CHECK(fresh >= 0 && browser.tabInfo(fresh).engineView && browser.tabInfo(fresh).engineView != view);
  const uint64_t freshId = browser.tabInfo(fresh).id;
  CHECK(waitUntil([&] { return !server && count(id) == 1 && browser.tabInfo(playerTab()).id == freshId; }));
  view = browser.tabInfo(playerTab()).engineView;
  CHECK(waitUntil(loaded));
  browser.closeTab(playerTab());
  CHECK(waitUntil([&] { return count(id) == 0; }));
  const auto kept = [&](const QString &what) {
    for (const auto &entry : profile.closedTabs()) if (entry.title.contains(what) || entry.url.host() == QLatin1String("127.0.0.1")) return true;
    return false;
  };
  CHECK(!kept(QStringLiteral("diger")) && !kept(QStringLiteral("gizli-sarki")));
  browser.showMediaPlayer();
  CHECK(count(id) == 1 && browser.currentEngineView()->findChild<MediaPlayerTab *>()->delivery()->playlist().items().isEmpty());

  // A private window's dialog leaves no trace of the folder.
  QWidget privatePage;
  privatePage.show();
  auto *privatePlayer = new MediaPlayerTab({nullptr, &profile, nullptr, true});
  CHECK(!privatePlayer->start().isEmpty());
  privatePlayer->attach(&privatePage);
  const LocalMediaPlaylist &privateList = privatePlayer->delivery()->playlist();
  for (const bool wholeFolder : {false, true}) {
    privatePlayer->delivery()->filesRequested(wholeFolder);
    QPointer<QFileDialog> dialog = privatePage.findChild<QFileDialog *>();
    CHECK(dialog && dialog->testOption(QFileDialog::DontUseNativeDialog));
    const QStringList chosen = wholeFolder ? QStringList{folder} : QStringList{song, other};
    dialog->setDirectory(wholeFolder ? base : folder);
    if (auto *names = dialog->findChild<QLineEdit *>(QStringLiteral("fileNameEdit")))
      names->setText(wholeFolder ? QStringLiteral("benim-muzigim") : QStringLiteral("\"gizli-sarki.wav\" \"diger.wav\""));
    CHECK(waitUntil([&] { return dialog->selectedFiles() == chosen; }));
    QMetaObject::invokeMethod(dialog, "accept");
    // Two files; then the folder's three songs, without the text.
    CHECK(waitUntil([&] { return !dialog && !privateList.isAdding() && privateList.items().size() == (wholeFolder ? 5 : 2); }));
  }
  QSettings(QSettings::UserScope, QStringLiteral("QtProject")).sync();
  for (const QString &root : {base, QDir::homePath(), qEnvironmentVariable("XDG_CONFIG_HOME"), qEnvironmentVariable("XDG_DATA_HOME")}) {
    if (root.isEmpty()) continue;
    for (QDirIterator it(root, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories); it.hasNext();) {
      QFile file(it.next());
      if (file.size() > 1024 * 1024 || file.fileName().startsWith(folder) || !file.open(QIODevice::ReadOnly)) continue;
      const QByteArray content = file.readAll();
      if (content.contains("benim-muzigim") || content.contains("gizli-sarki")) {
        std::cerr << "kept in " << file.fileName().toStdString() << std::endl << content.toStdString() << std::endl;
        CHECK(false);
      }
    }
  }
  std::cout << "PASS nothing about an opened file is saved" << std::endl;
  browser.close();
  EngineBackend::shutdown();
  return 0;
}

int runPrintRequest(BrowserProfileService &profile, GeckoSession *session, const QString &base) {
  TabManager tabs;
  SessionStore store(base + QStringLiteral("/print-session.json"));
  BrowserServices services;
  services.profileService = &profile;
  services.tabManager = &tabs;
  services.sessionStore = &store;
  BrowserWindow browser(services);
  browser.resize(1000, 700);
  browser.show();
  int dialogs = 0;
  bool reenter = false;
  browser.setPrintDialogForTesting([&] {
    ++dialogs;
    if (reenter) {
      reenter = false;
      // A second request while this dialog is open.
      GeckoSessionTestAccess::receive(session, session->generation(),
          {{"type", "print-requested"}, {"tabId", qobject_cast<GeckoEngineView *>(browser.currentEngineView())->hostTabId()}});
    }
  });
  const auto hostTab = [&](int index) {
    auto *view = qobject_cast<GeckoEngineView *>(browser.tabInfo(index).engineView.data());
    return view ? view->hostTabId() : QString();
  };
  const int shown = browser.addNewTab(QUrl(QStringLiteral("https://a.fake.test/")), -1, false, {}, true);
  const int hidden = browser.addNewTab(QUrl(QStringLiteral("https://b.fake.test/")), -1, false, {}, true);
  CHECK(shown >= 0 && hidden >= 0);
  CHECK(waitUntil([&] { return !hostTab(shown).isEmpty() && !hostTab(hidden).isEmpty(); }));
  browser.switchTab(shown);
  CHECK(waitUntil([&] { return browser.currentEngineView() == browser.tabInfo(shown).engineView.data(); }));
  const auto request = [&](int index) {
    GeckoSessionTestAccess::receive(session, session->generation(),
                                    {{"type", "print-requested"}, {"tabId", hostTab(index)}});
    QCoreApplication::processEvents();
  };

  request(shown);
  CHECK(waitUntil([&] { return dialogs == 1; }));
  std::cout << "PASS the shown tab's print request opens the print dialog" << std::endl;

  request(hidden);
  waitUntil([] { return false; }, 100);
  CHECK(dialogs == 1);
  std::cout << "PASS a background tab's print request is ignored" << std::endl;

  reenter = true;
  request(shown);
  waitUntil([] { return false; }, 100);
  CHECK(dialogs == 2);
  std::cout << "PASS no second print dialog while one is open" << std::endl;

  browser.close();
  CHECK(waitUntil([&] { return !session->hostIsRunning(); }));
  EngineBackend::shutdown();
  return 0;
}

// Tab tiling, Task 4: the window's tile controller against a session that
// records set_tiling (the fake host has no tiling).
int runTiling(BrowserProfileService &profile, GeckoSession *session, const QString &base) {
  using dalinira::tiling::TilingSettings;
  using namespace dalinira::tiling;
  TabManager tabs;
  SessionStore store(base + QStringLiteral("/tiling-session.json"));
  BrowserServices services;
  services.profileService = &profile;
  services.tabManager = &tabs;
  services.sessionStore = &store;
  GeckoSessionTestAccess::tiling(session, true);
  BrowserWindow browser(services);
  browser.resize(1200, 800);
  browser.show();
  TileController *tiles = browser.tileController();
  CHECK(tiles && tiles->isAvailable());
  const auto indexOf = [&](uint64_t id) { return browser.findIndexByTabId(id); };
  const auto hostTab = [&](uint64_t id) {
    auto *view = qobject_cast<GeckoEngineView *>(browser.tabInfo(indexOf(id)).engineView.data());
    return view ? view->hostTabId() : QString();
  };
  QVector<uint64_t> ids;
  for (const char *url : {"https://a.fake.test/", "https://b.fake.test/", "https://c.fake.test/", "https://d.fake.test/"}) {
    const int index = browser.addNewTab(QUrl(QString::fromLatin1(url)), -1, false, {}, true);
    CHECK(index >= 0);
    ids.push_back(browser.tabInfo(index).id);
  }
  const uint64_t a = ids[0], b = ids[1], c = ids[2], d = ids[3];
  for (uint64_t id : ids) CHECK(waitUntil([&] { return !hostTab(id).isEmpty(); }));
  const auto sent = [&] { return GeckoSessionTestAccess::tilingSent(session); };
  // The last set_tiling once a new one arrived after `count`.
  const auto next = [&](qsizetype count) {
    CHECK(waitUntil([&] { return sent().size() > count; }));
    return sent().last();
  };
  const auto rectsOf = [](const QJsonObject &m) {
    QVector<QRect> out;
    for (const QJsonValue &v : m.value("tiles").toArray()) {
      const QJsonObject t = v.toObject();
      out.push_back(QRect(t.value("x").toInt(), t.value("y").toInt(), t.value("width").toInt(), t.value("height").toInt()));
    }
    return out;
  };
  const auto tabsOf = [](const QJsonObject &m) {
    QStringList out;
    for (const QJsonValue &v : m.value("tiles").toArray()) out << v.toObject().value("tabId").toString();
    return out;
  };
  const auto expected = [&](TileLayout layout, int count, const QVector<double> &ratios = {}) {
    return computeTileRects(tiles->pageRect(), layout, count, ratios.isEmpty() ? defaultRatios(layout, count) : ratios).tiles;
  };
  const auto dividers = [&] {
    int shown = 0;
    for (QWidget *w : browser.findChildren<QWidget *>(QStringLiteral("tile-divider"))) shown += w->isVisible();
    return shown;
  };

  // At startup the group is restored before the engine is ready (no tiling
  // yet): it is sent once the session becomes ready.
  {
    browser.switchTab(browser.findIndexByTabId(a));
    GeckoSessionTestAccess::tiling(session, false);
    TileGroup early;
    early.tabIds = {c, d};
    early.activeTabId = c;
    CHECK(tiles->restoreGroup(early));
    browser.switchTab(browser.findIndexByTabId(c));
    CHECK(tiles->shownGroup().has_value());
    const qsizetype before = sent().size();
    waitUntil([] { return false; }, 300);
    CHECK(sent().size() == before);  // not sent while the engine has no tiling
    GeckoSessionTestAccess::tiling(session, true);
    emit session->ready();
    CHECK(waitUntil([&] {
      const auto all = sent();
      for (qsizetype i = before; i < all.size(); ++i)
        if (tabsOf(all[i]) == QStringList({hostTab(c), hostTab(d)})) return true;
      return false;
    }));
    for (const auto &g : tiles->groups()) tiles->untile(g.id);
    browser.switchTab(browser.findIndexByTabId(a));
  }
  std::cout << "PASS a group restored before the engine is ready is tiled once it is ready" << std::endl;

  // tile 3 tabs
  browser.switchTab(indexOf(a));
  qsizetype count = sent().size();
  const auto group = tiles->tile({a, b, c});
  CHECK(group.has_value());
  QJsonObject m = next(count);
  CHECK(tabsOf(m) == QStringList({hostTab(a), hostTab(b), hostTab(c)}));
  CHECK(rectsOf(m) == expected(TileLayout::Columns, 3));
  CHECK(m.value("activeTabId").toString() == hostTab(a));
  CHECK(waitUntil([&] { return dividers() == 2; }));
  // The Wayland page window stops waiting for single-document frame seals
  // while its window is tiled (a tiled frame carries several documents).
  CHECK(session->isTiled(QString()));
  CHECK(session->isTabTiled(hostTab(a)) && session->isTabTiled(hostTab(b)) && session->isTabTiled(hostTab(c)));
  CHECK(!session->isTabTiled(hostTab(d)));
  std::cout << "PASS tile 3 tabs: one set_tiling with the computed rects, 2 dividers" << std::endl;

  // tile-focus switches active
  count = sent().size();
  GeckoSessionTestAccess::receive(session, session->generation(),
                                  {{"type", "tile-focus"}, {"tabId", hostTab(b)}, {"windowId", ""}});
  CHECK(waitUntil([&] { return browser.tabInfo(browser.tabStrip()->currentIndex()).id == b; }));
  m = next(count);
  CHECK(m.value("activeTabId").toString() == hostTab(b) && rectsOf(m) == expected(TileLayout::Columns, 3));
  CHECK(tiles->shownGroup() == group && tiles->activeTileRect() == expected(TileLayout::Columns, 3)[1]);
  std::cout << "PASS tile-focus makes that tab current; rects unchanged" << std::endl;

  // tile.next_pane / tile.previous_pane cycle the active tile (b is slot 1)
  {
    const auto current = [&] { return browser.tabInfo(browser.tabStrip()->currentIndex()).id; };
    CHECK(browser.triggerBrowserAction(QStringLiteral("tile.next_pane")) && current() == c);
    CHECK(browser.triggerBrowserAction(QStringLiteral("tile.next_pane")) && current() == a);
    CHECK(browser.triggerBrowserAction(QStringLiteral("tile.previous_pane")) && current() == c);
    CHECK(browser.triggerBrowserAction(QStringLiteral("tile.next_pane")) && current() == a);
    CHECK(browser.triggerBrowserAction(QStringLiteral("tile.next_pane")) && current() == b);
    CHECK(tiles->shownGroup() == group);
  }
  std::cout << "PASS tile.next_pane / tile.previous_pane cycle the active tile" << std::endl;

  // popups follow the active tile: the find bar sits inside it
  browser.showFindBar();
  {
    auto *bar = browser.findChild<dalinira::desktop_tabs::FindBarWidget *>();
    CHECK(bar && waitUntil([&] { return bar->isVisible(); }));
    QWidget *area = browser.findChild<QStackedWidget *>(QStringLiteral("pageStack"));
    CHECK(area);
    const QRect tile(area->mapTo(&browser, tiles->activeTileRect().topLeft()), tiles->activeTileRect().size());
    CHECK(tile.contains(bar->geometry().topRight() - QPoint(1, 0)));
    browser.hideFindBar();
  }
  std::cout << "PASS popups follow the active tile" << std::endl;

  // leaving the group, and coming back
  count = sent().size();
  browser.switchTab(indexOf(d));
  m = next(count);
  CHECK(m.value("tiles").toArray().isEmpty() && m.value("activeTabId").toString() == hostTab(d));
  CHECK(!tiles->shownGroup().has_value() && waitUntil([&] { return dividers() == 0; }));
  CHECK(!session->isTiled(QString()));
  CHECK(!session->isTabTiled(hostTab(a)) && !session->isTabTiled(hostTab(b)) && !session->isTabTiled(hostTab(c)));
  count = sent().size();
  browser.switchTab(indexOf(c));
  m = next(count);
  CHECK(rectsOf(m).size() == 3 && m.value("activeTabId").toString() == hostTab(c));
  std::cout << "PASS leaving the group shows one page; a member brings the group back" << std::endl;

  // page area change resends tiling
  count = sent().size();
  browser.resize(1000, 700);
  CHECK(waitUntil([&] { return sent().size() > count && rectsOf(sent().last()) == expected(TileLayout::Columns, 3); }));
  std::cout << "PASS page area change resends tiling" << std::endl;

  // divider drag
  {
    const QRect first = tiles->dividerRects().value(0);
    CHECK(first.isValid());
    const int widthBefore = expected(TileLayout::Columns, 3)[0].width();
    count = sent().size();
    tiles->dragDivider(0, first.center() + QPoint(100, 0));
    m = next(count);
    const QVector<QRect> r = rectsOf(m);
    CHECK(r.size() == 3 && r[0].width() > widthBefore + 80 && r[1].width() >= kMinTileWidth);
    count = sent().size();
    tiles->dragDivider(0, QPoint(100000, 0));
    for (const QRect &rect : rectsOf(next(count))) CHECK(rect.width() >= kMinTileWidth);
  }
  std::cout << "PASS divider drag: ratios change, no tile below the minimum" << std::endl;

  // fullscreen in a tile
  count = sent().size();
  browser.setPageFullScreen(true, browser.tabInfo(indexOf(b)).engineView.data());
  CHECK(tiles->fullscreenTab() == b);
  m = next(count);
  CHECK(m.value("tiles").toArray().isEmpty() && m.value("activeTabId").toString() == hostTab(b));
  count = sent().size();
  browser.setPageFullScreen(false);
  CHECK(tiles->fullscreenTab() == 0);
  m = next(count);
  CHECK(rectsOf(m).size() == 3);
  std::cout << "PASS fullscreen in a tile fills the page; leaving restores the group" << std::endl;

  // host-closed tile re-layouts (a closed tab, whoever closed it)
  count = sent().size();
  const QString hostC = hostTab(c);
  browser.closeTab(indexOf(c));
  CHECK(waitUntil([&] { return indexOf(c) < 0; }));
  // c was the active tile: the group stays shown, b (its neighbour) active.
  CHECK(waitUntil([&] {
    return sent().size() > count && rectsOf(sent().last()) == expected(TileLayout::Columns, 2) &&
           sent().last().value("activeTabId").toString() == hostTab(b);
  }));
  m = sent().last();
  CHECK(!tabsOf(m).contains(hostC) && browser.tabInfo(browser.tabStrip()->currentIndex()).id == b);
  count = sent().size();
  browser.closeTab(indexOf(b));
  CHECK(waitUntil([&] { return indexOf(b) < 0; }));
  m = next(count);
  CHECK(m.value("tiles").toArray().isEmpty() && tiles->groups().isEmpty());
  std::cout << "PASS a closed tile re-layouts; one left ends the group" << std::endl;

  // tab leaving window leaves group (tabLeft is the one path for close, move, detach)
  {
    const auto g = tiles->tile({a, d});
    CHECK(g.has_value());
    tiles->tabLeft(d);
    CHECK(tiles->groups().isEmpty() && !tiles->groupOf(a).has_value());
  }
  std::cout << "PASS a tab leaving the window leaves its group" << std::endl;

  // setting off: a shown group ends (empty tiles), its tabs stay; no new group
  {
    auto &setting = TilingSettings::instance();
    CHECK(setting.enabled());
    CHECK(tiles->tile({a, d}).has_value());
    count = sent().size();
    const int open = browser.tabCount();
    setting.setEnabled(false);
    m = next(count);
    CHECK(m.value("tiles").toArray().isEmpty() && tiles->groups().isEmpty() && browser.tabCount() == open);
    CHECK(!tiles->isAvailable() && !tiles->tile({a, d}).has_value());
    setting.setEnabled(true);
    CHECK(tiles->isAvailable());
  }
  std::cout << "PASS the setting off ends tile groups; tabs stay open" << std::endl;

  // restore: the window's save writes its groups; a restored session shows
  // the active tab's group with every tile loaded; a group with one surviving
  // tab is dropped.
  {
    const auto g = tiles->tile({a, d}, TileLayout::Rows);
    CHECK(g.has_value());
    CHECK(store.save(tabs, &browser));
    int tiledSaved = 0;
    for (const SavedTab &tab : store.load())
      if (tab.tileGroupId == *g && tab.tileLayout == QStringLiteral("rows") && tab.tileSlot >= 0) ++tiledSaved;
    CHECK(tiledSaved == 2);
    tiles->untile(*g);

    const QUuid saved3 = QUuid::createUuid(), lonely = QUuid::createUuid();
    QVector<SavedTab> list(5);
    for (int i = 0; i < 3; ++i) {
      list[i].url = QUrl(QStringLiteral("https://r%1.fake.test/").arg(i));
      list[i].tileGroupId = saved3;
      list[i].tileSlot = 2 - i;  // saved out of order: slots sort them
      list[i].tileLayout = QStringLiteral("grid");
      list[i].tileRatios = {0.4, 0.6};
    }
    list[1].active = list[1].tileActive = true;  // slot 1
    list[3].url = QUrl(QStringLiteral("https://lonely.fake.test/"));
    list[3].tileGroupId = lonely;
    list[3].tileSlot = 0;
    list[4].url = QUrl(QStringLiteral("https://plain.fake.test/"));
    count = sent().size();
    BrowserWindow *restored = BrowserWindow::createWindow(services);
    CHECK(restored);
    restored->restoreSession(list);
    TileController *rt = restored->tileController();
    CHECK(rt && rt->groups().size() == 1);
    const TileGroup rg = rt->groups().first();
    const auto idOf = [&](int i) {
      for (int t = 0; t < restored->tabCount(); ++t)
        if (restored->tabInfo(t).url.host() == list[i].url.host() ||
            restored->tabInfo(t).deferredUrl.host() == list[i].url.host())
          return restored->tabInfo(t).id;
      return uint64_t(0);
    };
    CHECK(rg.layout == TileLayout::Grid && rg.ratios == QVector<double>({0.4, 0.6}));
    CHECK(rg.tabIds == QVector<quint64>({idOf(2), idOf(1), idOf(0)}) && rg.activeTabId == idOf(1));
    CHECK(rt->shownGroup() == rg.id && !rt->groupOf(idOf(3)).has_value());
    CHECK(waitUntil([&] { return sent().size() > count && sent().last().value("tiles").toArray().size() == 3; }));
    for (int i = 0; i < 3; ++i) CHECK(!restored->tabInfo(restored->findIndexByTabId(idOf(i))).deferredUrl.isValid());
    restored->close();
  }
  std::cout << "PASS a saved tile group is restored and shown, every tile loaded; a lone tile is dropped" << std::endl;


  // refused: one tab, five tabs, unknown tabs, the feature gone
  CHECK(!tiles->tile({a}).has_value());
  CHECK(!tiles->tile({a, 999999}).has_value());
  GeckoSessionTestAccess::tiling(session, false);
  CHECK(!tiles->isAvailable() && !tiles->tile({a, d}).has_value());
  std::cout << "PASS refused without the feature or with an invalid set" << std::endl;

  browser.close();
  CHECK(waitUntil([&] { return !session->hostIsRunning(); }));
  EngineBackend::shutdown();
  return 0;
}

// Step 3 workspaces: one window, all tabs kept, only the active workspace's
// tabs shown; opener-less new tabs in the workspace's default container.
int runWorkspaces(BrowserProfileService &profile, GeckoSession *session, const QString &base) {
  TabManager tabs;
  SessionStore store(base + QStringLiteral("/workspaces-session.json"));
  BrowserServices services;
  services.profileService = &profile;
  services.tabManager = &tabs;
  services.sessionStore = &store;
  auto *registry = profile.workspaces();
  CHECK(registry && !registry->enabled() && registry->workspaces().size() == 1);
  CHECK(session->supportsContainers());
  BrowserWindow browser(services);
  browser.show();
  browser.applyLayoutMode(dalinira::layout::BrowserLayoutMode::VerticalTabsLeft);
  const auto drain = [] {
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
  };
  // Side-panel tab rows the user can see (pinned-grid and hidden rows aside).
  const auto shownRows = [&] {
    drain();
    QSet<uint64_t> ids;
    auto *list = browser.findChild<QListWidget *>(QStringLiteral("sidePanelTabList"));
    CHECK(list);
    for (int r = 0; list && r < list->count(); ++r) {
      // Roles as browser_side_panel.cpp: UserRole = tab id, UserRole + 2 = kind.
      if (list->item(r)->isHidden() || list->item(r)->data(Qt::UserRole + 2).toString() == QLatin1String("group"))
        continue;
      const QVariant id = list->item(r)->data(Qt::UserRole);
      if (id.isValid()) ids.insert(id.toULongLong());
    }
    return ids;
  };
  const auto hidden = [&](int index) { return browser.tabStrip()->isTabHidden(index); };
  const auto indexOf = [&](uint64_t id) { return browser.findIndexByTabId(id); };

  // Off: today's browser.
  const int a = browser.addNewTab(QUrl(QStringLiteral("https://a.fake.test/")), -1, false, {}, true);
  const int b = browser.addNewTab(QUrl(QStringLiteral("https://b.fake.test/")), -1, false, {}, true);
  CHECK(a >= 0 && b >= 0 && !hidden(a) && !hidden(b));
  const uint64_t idA = browser.tabInfo(a).id, idB = browser.tabInfo(b).id;
  const int offTab = browser.openConfiguredNewTab();
  CHECK(offTab >= 0 && browser.tabContainerId(offTab) == 0 && !browser.workspacesActive());
  std::cout << "PASS workspaces off: every tab visible, new tabs uncontained" << std::endl;

  // On, and a second workspace whose default container is İş (2).
  browser.switchTab(indexOf(idB));
  CHECK(waitUntil([&] { return session->containerRegistry()->loaded() && session->containerRegistry()->find(2).has_value(); }));
  registry->setEnabled(true);
  CHECK(browser.workspacesActive());
  const QUuid general = registry->first().id;
  CHECK(browser.activeWorkspace() == general);
  const auto work = registry->add(QStringLiteral("İş"), QString(), QStringLiteral("orange"), 2);
  CHECK(work.has_value());
  browser.switchWorkspace(work->id);
  CHECK(browser.activeWorkspace() == work->id);
  CHECK(hidden(indexOf(idA)) && hidden(indexOf(idB)));
  CHECK(browser.tabStrip()->tabRect(indexOf(idA)).isEmpty());
  CHECK(!shownRows().contains(idA) && !shownRows().contains(idB));
  // The switch opened a New Tab there, in İş's container.
  const int workNew = browser.tabStrip()->currentIndex();
  CHECK(workNew >= 0 && !hidden(workNew) && browser.tabWorkspace(workNew) == work->id);
  CHECK(browser.tabContainerId(workNew) == 2);
  // The strip lays the new tab out on its next pass (slower on some runners).
  CHECK(waitUntil([&] { return browser.tabStrip()->tabAt(browser.tabStrip()->tabRect(workNew).center()) == workNew; }));
  CHECK(shownRows().contains(browser.tabInfo(workNew).id));
  const int workTab = browser.openConfiguredNewTab();
  CHECK(workTab >= 0 && browser.tabContainerId(workTab) == 2 && browser.tabWorkspace(workTab) == work->id);
  // An explicit container (here: none, as a link from an uncontained tab) wins.
  const int plainInWork = browser.addNewTab(QUrl(QStringLiteral("https://plain.fake.test/")), -1, false, {}, true, 0);
  CHECK(plainInWork >= 0 && browser.tabContainerId(plainInWork) == 0 &&
        browser.tabWorkspace(plainInWork) == work->id);
  const uint64_t idPlainInWork = browser.tabInfo(plainInWork).id;
  std::cout << "PASS switching hides the other workspace's tabs; new tabs take its container" << std::endl;

  // Back to Genel: the remembered tab, nothing re-contained.
  browser.switchWorkspace(general);
  CHECK(!hidden(indexOf(idA)) && !hidden(indexOf(idB)) && hidden(indexOf(idPlainInWork)));
  CHECK(browser.tabInfo(browser.tabStrip()->currentIndex()).id == idB);
  browser.switchWorkspace(work->id);
  browser.switchTab(indexOf(idPlainInWork));
  CHECK(browser.sleepOtherTabs(indexOf(idPlainInWork)) >= 0);
  browser.switchWorkspace(general);
  browser.switchWorkspace(work->id);
  CHECK(browser.tabContainerId(indexOf(idPlainInWork)) == 0);
  CHECK(browser.tabInfo(browser.tabStrip()->currentIndex()).id == idPlainInWork);
  std::cout << "PASS a workspace never changes a tab's container" << std::endl;

  // Restored, unloaded tabs: switching loads only the remembered one.
  {
    QVector<SavedTab> saved;
    for (const char *url : {"https://r1.fake.test/", "https://r2.fake.test/", "https://r3.fake.test/"}) {
      SavedTab tab;
      tab.url = QUrl(QString::fromLatin1(url));
      tab.title = QString::fromLatin1(url);
      saved.push_back(tab);
    }
    saved[2].active = true;
    browser.switchWorkspace(general);
    browser.restoreSession(saved);
    QVector<uint64_t> restored;
    for (int i = 0; i < browser.tabCount(); ++i)
      if (browser.tabInfo(i).url.host().startsWith(QLatin1Char('r')) ||
          browser.tabInfo(i).deferredUrl.host().startsWith(QLatin1Char('r')))
        restored.push_back(browser.tabInfo(i).id);
    CHECK(restored.size() == 3);
    browser.switchWorkspace(work->id);
    browser.switchWorkspace(general);
    int deferred = 0;
    for (uint64_t id : restored)
      if (indexOf(id) >= 0 && browser.tabInfo(indexOf(id)).deferredUrl.isValid()) ++deferred;
    CHECK(deferred == 2);
  }
  std::cout << "PASS switching loads only the remembered tab" << std::endl;

  // Off again: everything visible; on again: the assignment is kept.
  registry->setEnabled(false);
  CHECK(!browser.workspacesActive());
  for (int i = 0; i < browser.tabCount(); ++i) CHECK(!hidden(i));
  CHECK(shownRows().contains(idPlainInWork));
  registry->setEnabled(true);
  CHECK(browser.activeWorkspace() == general || browser.activeWorkspace() == work->id);
  browser.switchWorkspace(general);
  CHECK(hidden(indexOf(idPlainInWork)) && !hidden(indexOf(idA)));
  std::cout << "PASS turning workspaces off shows every tab; on again keeps the assignment" << std::endl;

  // Navigation and closing stay inside the workspace: Proje [N, C, D, E].
  const auto ready = [&](int index) {
    auto *view = qobject_cast<GeckoEngineView *>(browser.tabInfo(index).engineView.data());
    CHECK(view && waitUntil([&] { return !view->hostTabId().isEmpty(); }));
  };
  const auto project = registry->add(QStringLiteral("Proje"), QString(), QStringLiteral("green"), 2);
  CHECK(project.has_value());
  browser.switchWorkspace(project->id);
  const uint64_t idN = browser.tabInfo(browser.tabStrip()->currentIndex()).id;
  const uint64_t idC = browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://c.fake.test/")))).id;
  const uint64_t idD = browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://d.fake.test/")))).id;
  const uint64_t idE = browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://e.fake.test/")))).id;
  for (uint64_t id : {idN, idC, idD, idE}) ready(indexOf(id));
  const auto current = [&] { return browser.tabInfo(browser.tabStrip()->currentIndex()).id; };
  CHECK(current() == idE);
  CHECK(browser.triggerBrowserAction(QStringLiteral("tabs.next")) && current() == idN);
  CHECK(browser.triggerBrowserAction(QStringLiteral("tabs.previous")) && current() == idE);
  CHECK(browser.triggerBrowserAction(QStringLiteral("tabs.select_1")) && current() == idN);
  CHECK(browser.triggerBrowserAction(QStringLiteral("tabs.select_2")) && current() == idC);
  CHECK(browser.triggerBrowserAction(QStringLiteral("tabs.select_last")) && current() == idE);
  CHECK(browser.nextVisibleTab(indexOf(idE), 1) == indexOf(idN));
  std::cout << "PASS tab shortcuts count the workspace's tabs only" << std::endl;

  // "Diğer sekmeleri kapat" closes Proje's other tabs, never Genel's.
  browser.switchTab(indexOf(idE));
  browser.closeOtherTabs(indexOf(idE));
  CHECK(waitUntil([&] { return indexOf(idN) < 0 && indexOf(idC) < 0 && indexOf(idD) < 0; }));
  CHECK(indexOf(idA) >= 0 && indexOf(idB) >= 0 && indexOf(idPlainInWork) >= 0);
  // Closing the workspace's last tab: a New Tab there, the window stays.
  const int beforeLast = browser.tabCount();
  browser.closeTab(indexOf(idE));
  CHECK(waitUntil([&] { return indexOf(idE) < 0; }));
  CHECK(browser.isVisible() && browser.tabCount() == beforeLast);
  const int fresh = browser.tabStrip()->currentIndex();
  CHECK(!hidden(fresh));
  CHECK(browser.tabWorkspace(fresh) == project->id);
  CHECK(browser.tabContainerId(fresh) == 2);
  CHECK(hidden(indexOf(idA)) && hidden(indexOf(idB)));
  std::cout << "PASS closing stays inside the workspace; its last tab leaves a New Tab" << std::endl;

  // Selecting another workspace's tab (tab search, a pinned tile) switches.
  browser.switchTab(indexOf(idA));
  CHECK(browser.activeWorkspace() == general && current() == idA && !hidden(indexOf(idA)));
  std::cout << "PASS selecting a hidden tab switches to its workspace" << std::endl;

  // A popup from a hidden Genel tab joins Genel without switching.
  browser.switchWorkspace(project->id);
  const int beforePopup = browser.tabCount();
  browser.tabInfo(indexOf(idA)).engineView->load(QUrl(QStringLiteral("https://a.fake.test/open-popup")));
  CHECK(waitUntil([&] { return browser.tabCount() == beforePopup + 1; }));
  int popupIndex = -1;
  CHECK(waitUntil([&] {
    for (int i = 0; i < browser.tabCount(); ++i)
      if (browser.tabInfo(i).url == QUrl(QStringLiteral("http://fake.test/popup")) ||
          (browser.tabInfo(i).engineView && browser.tabInfo(i).engineView->url() == QUrl(QStringLiteral("http://fake.test/popup"))))
        popupIndex = i;
    return popupIndex >= 0;
  }));
  CHECK(browser.tabWorkspace(popupIndex) == general && hidden(popupIndex));
  CHECK(browser.activeWorkspace() == project->id);
  std::cout << "PASS a page-opened tab joins its opener's workspace" << std::endl;

  // A tab moved in from another window (every move and drop ends in
  // adoptTab) joins this window's active workspace, whatever it had there.
  // This fake-host mode negotiates no tab-move-v1, so adoptTab is driven
  // directly with a moved tab's record.
  {
    BrowserTabInfo moved;
    moved.id = 0x7fff0001;
    moved.title = QStringLiteral("moved");
    moved.content = new QWidget;
    moved.workspaceId = general;
    browser.adoptTab(moved, -1);
    const int at = indexOf(moved.id);
    CHECK(at >= 0 && browser.tabWorkspace(at) == project->id && !hidden(at));
    CHECK(browser.activeWorkspace() == project->id);
  }
  std::cout << "PASS a moved-in tab joins the active workspace" << std::endl;

  // Session: each tab keeps its workspace; on restore the saved active tab's
  // workspace is active and the others' tabs are hidden.
  {
    browser.switchWorkspace(project->id);
    const QUrl projectUrl(QStringLiteral("https://saved-project.fake.test/"));
    const int saving = browser.addNewTab(projectUrl);
    ready(saving);
    browser.tabInfo(saving).engineView->load(projectUrl);
    CHECK(waitUntil([&] { return browser.tabInfo(indexOf(browser.tabInfo(saving).id)).url == projectUrl; }));
    CHECK(store.save(tabs, &browser));
    const QVector<SavedTab> saved = store.load();
    int inProject = 0, inGeneral = 0;
    for (const SavedTab &tab : saved) {
      if (tab.workspaceId == project->id) ++inProject;
      if (registry->resolve(tab.workspaceId) == general) ++inGeneral;
    }
    CHECK(inProject >= 1 && inGeneral >= 1);
    BrowserWindow *restored = BrowserWindow::createWindow(services);
    CHECK(restored);
    restored->restoreSession(saved);
    CHECK(restored->activeWorkspace() == project->id);
    const int restoredCurrent = restored->tabStrip()->currentIndex();
    CHECK(restoredCurrent >= 0 && restored->tabInfo(restoredCurrent).url.host() == projectUrl.host());
    int hiddenGeneral = 0;
    for (int i = 0; i < restored->tabCount(); ++i) {
      if (restored->tabWorkspace(i) == general) {
        CHECK(restored->tabStrip()->isTabHidden(i));
        ++hiddenGeneral;
      }
    }
    CHECK(hiddenGeneral == inGeneral);
    restored->close();

    // A workspace that no longer exists, and an old session without the key:
    // the first workspace, visible.
    SessionStore oldStore(base + QStringLiteral("/workspaces-old-session.json"));
    QVector<SavedTab> old(2);
    old[0].url = QUrl(QStringLiteral("https://gone-workspace.fake.test/"));
    old[0].title = QStringLiteral("gone");
    old[0].active = true;
    old[0].workspaceId = QUuid(QStringLiteral("{00000000-0000-0000-0000-00000000beef}"));
    old[1].url = QUrl(QStringLiteral("https://old-session.fake.test/"));
    old[1].title = QStringLiteral("old");
    CHECK(oldStore.saveSavedTabs(old));
    const QVector<SavedTab> loadedOld = oldStore.load();
    CHECK(loadedOld.size() == 2 && loadedOld[0].workspaceId == old[0].workspaceId && loadedOld[1].workspaceId.isNull());
    BrowserWindow *oldWindow = BrowserWindow::createWindow(services);
    CHECK(oldWindow);
    oldWindow->restoreSession(loadedOld);
    CHECK(oldWindow->activeWorkspace() == general);
    for (int i = 0; i < oldWindow->tabCount(); ++i)
      CHECK(oldWindow->tabWorkspace(i) == general && !oldWindow->tabStrip()->isTabHidden(i));
    oldWindow->close();
  }
  std::cout << "PASS the session keeps each tab's workspace and the active one" << std::endl;

  // Switcher UI: the side panel's workspace row, the classic button and the
  // shortcuts; deleting from a button's menu moves the tabs, closes none.
  {
    browser.applyLayoutMode(dalinira::layout::BrowserLayoutMode::VerticalTabsLeft);
    const auto workspaceButtons = [&] {
      drain();
      return browser.findChildren<QToolButton *>(QStringLiteral("sidePanelWorkspaceButton"));
    };
    const auto buttonFor = [&](const QUuid &id) -> QToolButton * {
      for (auto *button : workspaceButtons())
        if (button->property("workspaceId").toUuid() == id) return button;
      return nullptr;
    };
    CHECK(workspaceButtons().size() == registry->workspaces().size());
    auto *row = browser.findChild<QWidget *>(QStringLiteral("sidePanelWorkspaces"));
    CHECK(row && !row->isHidden());
    CHECK(browser.findChild<QToolButton *>(QStringLiteral("sidePanelNewWorkspaceButton")));
    browser.switchWorkspace(general);
    QToolButton *workButton = buttonFor(work->id);
    CHECK(workButton && workButton->toolTip() == QStringLiteral("İş") && workButton->text() == QStringLiteral("İ"));
    workButton->click();
    CHECK(browser.activeWorkspace() == work->id);
    for (auto *button : workspaceButtons())
      CHECK(button->isChecked() == (button->property("workspaceId").toUuid() == work->id));
    std::cout << "PASS the side panel row switches workspaces" << std::endl;

    browser.applyLayoutMode(dalinira::layout::BrowserLayoutMode::Classic);
    auto *classic = browser.findChild<QToolButton *>(QStringLiteral("workspaceButton"));
    CHECK(classic && !classic->isHidden() && classic->text().endsWith(QStringLiteral("İş")));
    CHECK(classic->menu());
    int checkedActions = 0, workspaceActions = 0;
    for (QAction *action : classic->menu()->actions()) {
      if (action->isChecked()) ++checkedActions;
      if (action->data().toUuid() != QUuid()) ++workspaceActions;
    }
    CHECK(checkedActions == 1 && workspaceActions == registry->workspaces().size());
    browser.applyLayoutMode(dalinira::layout::BrowserLayoutMode::VerticalTabsLeft);
    CHECK(classic->isHidden());
    std::cout << "PASS the classic view's button lists the workspaces" << std::endl;

    browser.switchWorkspace(general);
    CHECK(browser.triggerBrowserAction(QStringLiteral("workspaces.next")) && browser.activeWorkspace() == work->id);
    CHECK(browser.triggerBrowserAction(QStringLiteral("workspaces.next")) && browser.activeWorkspace() == project->id);
    CHECK(browser.triggerBrowserAction(QStringLiteral("workspaces.next")) && browser.activeWorkspace() == general);
    CHECK(browser.triggerBrowserAction(QStringLiteral("workspaces.previous")) && browser.activeWorkspace() == project->id);
    std::cout << "PASS the workspace shortcuts cycle" << std::endl;

    browser.switchWorkspace(work->id);
    QVector<uint64_t> workTabs;
    for (int i = 0; i < browser.tabCount(); ++i)
      if (browser.tabWorkspace(i) == work->id) workTabs.push_back(browser.tabInfo(i).id);
    CHECK(!workTabs.isEmpty());
    const int beforeDelete = browser.tabCount();
    bool confirmed = false;
    QTimer::singleShot(0, &browser, [&] {
      auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      CHECK(menu);
      QAction *remove = menu->findChild<QAction *>(QStringLiteral("workspaceDeleteAction"));
      CHECK(remove && remove->isEnabled());
      QTimer::singleShot(0, &browser, [&] {
        auto *box = QApplication::activeModalWidget();
        CHECK(box && box->objectName() == QStringLiteral("workspaceDeleteConfirm"));
        auto *yes = box->findChild<QAbstractButton *>(QStringLiteral("workspaceDeleteConfirmButton"));
        CHECK(yes);
        confirmed = true;
        yes->click();
      });
      remove->trigger();
      menu->close();
    });
    browser.showWorkspaceMenu(work->id, browser.mapToGlobal(QPoint(20, 20)));
    CHECK(confirmed && !registry->find(work->id));
    CHECK(browser.tabCount() == beforeDelete && browser.activeWorkspace() == general);
    for (uint64_t id : workTabs)
      CHECK(indexOf(id) >= 0 && browser.tabWorkspace(indexOf(id)) == general && !hidden(indexOf(id)));
    CHECK(workspaceButtons().size() == registry->workspaces().size() && !buttonFor(work->id));
    std::cout << "PASS deleting a workspace moves its tabs to the first one, closes none" << std::endl;

    registry->setEnabled(false);
    drain();
    CHECK(row->isHidden() && classic->isHidden());
    registry->setEnabled(true);
    drain();
    CHECK(!row->isHidden());
  }

  // Closing a tab group closes its tabs in this workspace only; the group
  // stays for its tabs in another workspace. (Such a folder comes from
  // grouping while workspaces were off: on, a folder keeps one workspace.)
  {
    const auto other = registry->add(QStringLiteral("Grup"), QString(), QStringLiteral("green"), 0);
    CHECK(other);
    const QUuid here = browser.activeWorkspace();
    CHECK(here == general);
    const uint64_t shownId = browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://group-a.fake.test/")))).id;
    const QUuid group = browser.groupModel()->createGroup(QString(), QColor(QStringLiteral("#757b82")));
    browser.assignTabToGroup(shownId, group);
    browser.switchWorkspace(other->id);
    const uint64_t hiddenId = browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://group-b.fake.test/")))).id;
    registry->setEnabled(false);
    browser.assignTabToGroup(hiddenId, group);
    registry->setEnabled(true);
    CHECK(browser.activeWorkspace() == here);
    CHECK(indexOf(hiddenId) >= 0 && hidden(indexOf(hiddenId)));
    browser.closeTabGroup(group);
    drain();
    CHECK(indexOf(hiddenId) >= 0 && browser.groupModel()->hasGroup(group));
    CHECK(browser.tabInfo(indexOf(hiddenId)).groupId == std::optional<QUuid>(group));
    registry->remove(other->id);
    drain();
    std::cout << "PASS closing a group keeps its tabs in other workspaces" << std::endl;
  }

  // Settings › Workspaces and containers: the workspaces card.
  {
    browser.showSettings(SettingsPage::Category::Containers);
    auto *settings = qobject_cast<SettingsPage *>(browser.tabInfo(browser.tabStrip()->currentIndex()).content.data());
    CHECK(settings && settings->findChild<QWidget *>(QStringLiteral("workspaces-card")));
    auto *enabled = settings->findChild<QCheckBox *>(QStringLiteral("workspaces-enabled-switch"));
    auto *workspaceList = settings->findChild<QListWidget *>(QStringLiteral("workspaces-list"));
    CHECK(enabled && workspaceList && enabled->isChecked());
    CHECK(workspaceList->count() == registry->workspaces().size());
    const auto workspaceShortcutsOn = [&] {
      auto *next = browser.shortcutForAction(QStringLiteral("workspaces.next"));
      auto *previous = browser.shortcutForAction(QStringLiteral("workspaces.previous"));
      CHECK(next && previous && next->isEnabled() == previous->isEnabled());
      return next->isEnabled();
    };
    CHECK(workspaceShortcutsOn());
    enabled->click();
    CHECK(!registry->enabled() && !browser.workspacesActive());
    for (int i = 0; i < browser.tabCount(); ++i) CHECK(!hidden(i));
    // Off: Alt+PgUp/PgDn are the page's again.
    CHECK(!workspaceShortcutsOn());
    enabled->click();
    CHECK(registry->enabled() && browser.workspacesActive());
    CHECK(workspaceShortcutsOn());
    std::cout << "PASS the settings switch turns workspaces off and on" << std::endl;
  }
  // The card's editing, on a page of its own with a container list the test
  // fills (this run's host has stopped with the earlier windows; while no
  // engine runs, the container choice is Kutusuz alone).
  {
    dalinira::engine::ContainerRegistry engineContainers;
    engineContainers.replace({{1, QStringLiteral("Kişisel"), QStringLiteral("blue"), QStringLiteral("fingerprint")},
                              {2, QStringLiteral("İş"), QStringLiteral("orange"), QStringLiteral("briefcase")}});
    SettingsPage::Hooks hooks;
    hooks.containerRegistry = [&] { return &engineContainers; };
    hooks.workspaceRegistry = [&] { return registry; };
    hooks.workspaceTabCount = [&](const QUuid &id) {
      int count = 0;
      for (int i = 0; i < browser.tabCount(); ++i) count += browser.tabWorkspace(i) == id ? 1 : 0;
      return count;
    };
    SettingsPage page(&profile, hooks);
    page.setCategory(SettingsPage::Category::Containers);
    SettingsPage *settings = &page;
    auto *workspaceList = settings->findChild<QListWidget *>(QStringLiteral("workspaces-list"));
    CHECK(workspaceList);
    const int before = workspaceList->count();
    QTimer::singleShot(0, settings, [&] {
      auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
      CHECK(dialog && dialog->objectName() == QStringLiteral("workspaceNameDialog"));
      dialog->findChild<QLineEdit *>(QStringLiteral("identity-name"))->setText(QStringLiteral("Okul"));
      dialog->accept();
    });
    auto *add = settings->findChild<QPushButton *>(QStringLiteral("workspaces-add-button"));
    CHECK(add);
    add->click();
    CHECK(workspaceList->count() == before + 1);
    QUuid school;
    for (const auto &workspace : registry->workspaces())
      if (workspace.name == QStringLiteral("Okul")) school = workspace.id;
    CHECK(!school.isNull());
    drain();
    CHECK(browser.findChildren<QToolButton *>(QStringLiteral("sidePanelWorkspaceButton")).size() ==
          registry->workspaces().size());
    for (int r = 0; r < workspaceList->count(); ++r)
      if (workspaceList->item(r)->data(Qt::UserRole).toUuid() == school) workspaceList->setCurrentRow(r);
    auto *containerCombo = settings->findChild<QComboBox *>(QStringLiteral("workspaces-container-combo"));
    auto *colorCombo = settings->findChild<QComboBox *>(QStringLiteral("workspaces-color-combo"));
    auto *iconEdit = settings->findChild<QLineEdit *>(QStringLiteral("workspaces-icon-edit"));
    CHECK(containerCombo && colorCombo && iconEdit);
    CHECK(containerCombo->findData(2) >= 0 && containerCombo->findData(0) >= 0);
    containerCombo->setCurrentIndex(containerCombo->findData(2));
    CHECK(registry->find(school)->defaultContainer == 2);
    {
      // While the engine's list has not arrived: the stored container shows
      // as itself (not as Kutusuz) and cannot be changed until it does.
      dalinira::engine::ContainerRegistry notYet;
      SettingsPage::Hooks waitingHooks;
      waitingHooks.containerRegistry = [&] { return &notYet; };
      waitingHooks.workspaceRegistry = [&] { return registry; };
      SettingsPage waitingPage(&profile, waitingHooks);
      waitingPage.setCategory(SettingsPage::Category::Containers);
      auto *waitingList = waitingPage.findChild<QListWidget *>(QStringLiteral("workspaces-list"));
      auto *waitingCombo = waitingPage.findChild<QComboBox *>(QStringLiteral("workspaces-container-combo"));
      CHECK(waitingList && waitingCombo);
      for (int r = 0; r < waitingList->count(); ++r)
        if (waitingList->item(r)->data(Qt::UserRole).toUuid() == school) waitingList->setCurrentRow(r);
      CHECK(waitingCombo->currentData().toInt() == 2 && !waitingCombo->isEnabled());
      CHECK(waitingCombo->currentText() == I18n::text(QStringLiteral("settings.workspaces.container_waiting")));
      notYet.replace({{2, QStringLiteral("İş"), QStringLiteral("orange"), QStringLiteral("briefcase")}});
      CHECK(waitingCombo->isEnabled() && waitingCombo->currentData().toInt() == 2 &&
            waitingCombo->currentText() == QStringLiteral("İş"));
      CHECK(registry->find(school)->defaultContainer == 2);
    }
    std::cout << "PASS the stored container shows while the engine's list is not there" << std::endl;
    colorCombo->setCurrentIndex(colorCombo->findData(QStringLiteral("red")));
    CHECK(registry->find(school)->color == QStringLiteral("red"));
    iconEdit->setText(QStringLiteral("📚"));
    emit iconEdit->editingFinished();
    CHECK(registry->find(school)->icon == QStringLiteral("📚"));
    iconEdit->setText(QStringLiteral("ab"));
    emit iconEdit->editingFinished();
    CHECK(registry->find(school)->icon == QStringLiteral("📚") && iconEdit->text() == QStringLiteral("📚"));
    std::cout << "PASS the card adds a workspace and edits its container, color and icon" << std::endl;

    auto *remove = settings->findChild<QPushButton *>(QStringLiteral("workspaces-delete-button"));
    CHECK(remove && remove->isEnabled());
    for (const auto &workspace : registry->workspaces())
      if (workspace.id != general) registry->remove(workspace.id);
    CHECK(workspaceList->count() == 1);
    workspaceList->setCurrentRow(0);
    CHECK(!remove->isEnabled());
    std::cout << "PASS the last workspace cannot be deleted" << std::endl;
  }

  // Sideways swipes over the side panel (Settings: off by default). Events go
  // to the native window, as from the system.
  {
    browser.resize(900, 480);
    browser.switchWorkspace(general);
    for (int i = 0; i < 25; ++i)
      browser.addNewTab(QUrl(QStringLiteral("https://row%1.fake.test/").arg(i)), -1, false, {}, false);
    drain();
    auto *panel = browser.findChild<dalinira::layout::BrowserSidePanel *>();
    auto *list = browser.findChild<QListWidget *>(QStringLiteral("sidePanelTabList"));
    CHECK(panel && list && panel->isVisible() && browser.windowHandle());
    ulong stamp = 1000;
    const auto swipe = [&](QWidget *over, QPoint each, bool phases = true) {
      const QPointF global = over->mapToGlobal(QPointF(over->rect().center()));
      const auto send = [&](Qt::ScrollPhase phase, QPoint delta) {
        QWheelEvent wheel(browser.windowHandle()->mapFromGlobal(global), global, delta, delta * 12, Qt::NoButton,
                          Qt::NoModifier, phases ? phase : Qt::NoScrollPhase, false);
        wheel.setTimestamp(stamp += 8);
        QCoreApplication::sendEvent(browser.windowHandle(), &wheel);
      };
      stamp += 2000;
      if (phases) send(Qt::ScrollBegin, {});
      for (int i = 0; i < 30; ++i) send(Qt::ScrollUpdate, each);
      if (phases) {
        send(Qt::ScrollEnd, {});
        for (int i = 0; i < 30; ++i) send(Qt::ScrollMomentum, each);
      }
      drain();
    };
    const QPoint left(-15, 1), right(15, 1), up(3, -15);
    registry->setSwipeSwitch(true);
    swipe(list->viewport(), left);
    CHECK(browser.activeWorkspace() == general && browser.tabCount() > 25);  // the only workspace
    registry->setSwipeSwitch(false);

    const auto second = registry->add(QStringLiteral("Sağdaki"), QString(), QStringLiteral("green"), 0);
    const auto third = registry->add(QStringLiteral("Üçüncü"), QString(), QStringLiteral("red"), 0);
    CHECK(second && third);
    swipe(list->viewport(), left);
    CHECK(browser.activeWorkspace() == general);  // off
    std::cout << "PASS swiping does nothing while off or with one workspace" << std::endl;

    // The settings switch works at once, and is dimmed with workspaces off.
    SettingsPage::Hooks hooks;
    hooks.workspaceRegistry = [&] { return registry; };
    SettingsPage page(&profile, hooks);
    page.setCategory(SettingsPage::Category::Containers);
    auto *toggle = page.findChild<QCheckBox *>(QStringLiteral("workspaces-swipe-switch"));
    CHECK(toggle && toggle->isEnabled() && !toggle->isChecked());
    registry->setEnabled(false);
    CHECK(!toggle->isEnabled());
    registry->setEnabled(true);
    CHECK(toggle->isEnabled());
    toggle->click();
    CHECK(registry->swipeSwitch());

    swipe(list->viewport(), left);
    CHECK(browser.activeWorkspace() == second->id);  // one swipe, one workspace
    swipe(list->viewport(), left);
    CHECK(browser.activeWorkspace() == third->id);
    swipe(list->viewport(), right);
    CHECK(browser.activeWorkspace() == second->id);
    swipe(list->viewport(), right, false);  // a device without phases
    CHECK(browser.activeWorkspace() == general);
    swipe(panel, right);  // round the end, as Alt+Page Up
    CHECK(browser.activeWorkspace() == third->id);
    browser.switchWorkspace(general);
    drain();
    std::cout << "PASS a sideways swipe over the side panel switches one workspace" << std::endl;

    list->verticalScrollBar()->setValue(0);
    CHECK(list->verticalScrollBar()->maximum() > 0);
    // Every event of an up-and-down scroll still reaches the row under the
    // pointer (made-up events stop there; system ones go on to the list).
    struct WheelLog final : QObject {
      int events = 0;
      bool eventFilter(QObject *, QEvent *event) override {
        events += event->type() == QEvent::Wheel;
        return false;
      }
    } reached;
    QWidget *row = browser.childAt(list->viewport()->mapTo(&browser, list->viewport()->rect().center()));
    CHECK(row && list->isAncestorOf(row));
    row->installEventFilter(&reached);
    swipe(list->viewport(), up, false);
    CHECK(browser.activeWorkspace() == general && reached.events == 30);
    swipe(list->viewport(), up);
    CHECK(browser.activeWorkspace() == general && reached.events >= 60);
    row->removeEventFilter(&reached);
    QWheelEvent down(QPointF(5, 5), list->viewport()->mapToGlobal(QPointF(5, 5)), up, up * 12, Qt::NoButton,
                     Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(list->viewport(), &down);
    CHECK(list->verticalScrollBar()->value() > 0);
    auto *pages = browser.findChild<QWidget *>(QStringLiteral("pageStack"));
    CHECK(pages);
    swipe(pages, left);
    CHECK(browser.activeWorkspace() == general);
    std::cout << "PASS up and down still scrolls the tabs; the page is left alone" << std::endl;

    browser.applyLayoutMode(dalinira::layout::BrowserLayoutMode::Classic);
    drain();
    CHECK(browser.tabStrip()->isVisible() && !panel->isVisible());
    swipe(browser.tabStrip(), left);
    CHECK(browser.activeWorkspace() == general);
    browser.applyLayoutMode(dalinira::layout::BrowserLayoutMode::VerticalTabsLeft);
    drain();
    std::cout << "PASS the classic tab bar is left alone" << std::endl;

    // Found by the settings search; the reset page turns it off again.
    auto *search = page.findChild<QLineEdit *>(QStringLiteral("settings-search"));
    auto *sidebar = page.findChild<QListWidget *>(QStringLiteral("settings-sidebar"));
    CHECK(search && sidebar);
    search->setText(I18n::text(QStringLiteral("settings.workspaces.swipe")));
    bool found = false;
    for (int r = 0; r < sidebar->count(); ++r)
      if (!sidebar->item(r)->isHidden() &&
          sidebar->item(r)->text() == I18n::text(QStringLiteral("settings.category.containers"))) found = true;
    CHECK(found);
    page.setCategory(SettingsPage::Category::Reset);
    auto *reset = page.findChild<QPushButton *>(QStringLiteral("settings-reset-workspaces"));
    CHECK(reset);
    reset->click();
    CHECK(!registry->swipeSwitch() && !toggle->isChecked() && registry->workspaces().size() == 3);
    swipe(list->viewport(), left);
    CHECK(browser.activeWorkspace() == general);
    std::cout << "PASS the setting is found by search and turned off by reset" << std::endl;
  }

  browser.close();
  CHECK(waitUntil([&] { return !session->hostIsRunning(); }));
  EngineBackend::shutdown();
  return 0;
}

// Workspaces + containers, every surface they add, in 4 languages x 2 themes:
// PNGs for review plus the design rules (painted, LTR in Arabic, no clipped
// text, the active workspace ring and the container color visible).
//   DALINIRA_WORKSPACES_SHOTS_OUT  output directory (default: workspaces-shots)
int runWorkspacesScreenshots(BrowserProfileService &profile, GeckoSession *session, const QString &base) {
  using dalinira::desktop_tabs::TabGroupPopup;
  using dalinira::layout::BrowserLayoutMode;
  auto &language = dalinira::i18n::LanguageManager::instance();
  dalinira::i18n::installApplicationRetranslator();
  const QString outDir = qEnvironmentVariableIsSet("DALINIRA_WORKSPACES_SHOTS_OUT")
                             ? qEnvironmentVariable("DALINIRA_WORKSPACES_SHOTS_OUT")
                             : QDir::current().filePath(QStringLiteral("workspaces-shots"));
  CHECK(QDir().mkpath(outDir));
  TabManager tabs;
  SessionStore store(base + QStringLiteral("/workspaces-shots-session.json"));
  BrowserServices services;
  services.profileService = &profile;
  services.tabManager = &tabs;
  services.sessionStore = &store;
  auto *registry = profile.workspaces();
  CHECK(registry && session->supportsContainers());
  BrowserWindow browser(services);
  browser.resize(1280, 820);
  browser.show();
  browser.applyLayoutMode(BrowserLayoutMode::VerticalTabsLeft);
  const auto drain = [] {
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
  };
  const auto indexOf = [&](uint64_t id) { return browser.findIndexByTabId(id); };
  browser.addNewTab(QUrl(QStringLiteral("https://shots-start.fake.test/")));
  CHECK(waitUntil([&] { return session->containerRegistry()->loaded() && session->containerRegistry()->find(2).has_value(); }));
  registry->setEnabled(true);
  const QUuid general = registry->first().id;
  // İş is purple so the orange of container 2 is only the container's.
  const auto work = registry->add(QStringLiteral("İş"), QString(), QStringLiteral("purple"), 2);
  const auto longOne = registry->add(QStringLiteral("Kişisel projeler ve okul işleri"), QString(),
                                     QStringLiteral("green"), 0);
  CHECK(work && longOne);
  browser.switchWorkspace(general);
  // Genel: a pinned tab, a saved site, a container tab, a folder.
  const int pinned = browser.addNewTab(QUrl(QStringLiteral("https://pinned.fake.test/")));
  browser.toggleTabPin(pinned);
  CHECK(profile.addQuickAccess(QUrl(QStringLiteral("https://mail.fake.test/")), QStringLiteral("Mail"),
                               QStringLiteral("gecko")));
  const uint64_t boxed =
      browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://boxed.fake.test/")), -1, false, {}, true, 2)).id;
  CHECK(browser.tabContainerId(indexOf(boxed)) == 2);
  const uint64_t f1 = browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://folder-1.fake.test/")))).id;
  const uint64_t f2 = browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://folder-2.fake.test/")))).id;
  const QUuid folder = browser.groupModel()->createGroup(QStringLiteral("Araştırma"), QColor(QStringLiteral("#188038")));
  browser.assignTabToGroup(f1, folder);
  browser.assignTabToGroup(f2, folder);
  browser.switchTab(indexOf(boxed));
  browser.refreshSidePanelQuickAccess();
  drain();

  SettingsPage::Hooks hooks;
  hooks.containerRegistry = [&] { return session->containerRegistry(); };
  hooks.workspaceRegistry = [&] { return registry; };
  SettingsPage settings(&profile, hooks);
  settings.setCategory(SettingsPage::Category::Containers);
  settings.resize(1000, 900);
  settings.show();

  const QColor orange = dalinira::engine::ContainerRegistry::colorCode(QStringLiteral("orange"));
  const auto distance = [](const QColor &a, const QColor &b) {
    return std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue());
  };
  QString where;
  const auto expect = [&](bool ok, const QString &what) {
    if (!ok) std::cout << "  at " << where.toStdString() << ": " << what.toStdString() << std::endl;
    CHECK(ok);
  };
  int shots = 0;
  const auto save = [&](const QImage &image, const QString &surface) {
    expect(!image.isNull(), surface + QStringLiteral(" grabbed"));
    QSet<QRgb> colors;
    for (int y = 0; y < image.height(); y += 2)
      for (int x = 0; x < image.width(); x += 2) colors.insert(image.pixel(x, y));
    expect(colors.size() > 2, surface + QStringLiteral(" painted"));
    expect(image.save(QStringLiteral("%1/%2-%3.png").arg(outDir, surface, where)), surface + QStringLiteral(" saved"));
    ++shots;
  };
  const auto containerColorPixels = [&](const QImage &image) {
    int found = 0;
    for (int y = 0; y < image.height(); ++y)
      for (int x = 0; x < image.width(); ++x) {
        const QColor c = image.pixelColor(x, y);
        if (std::abs(c.red() - orange.red()) <= 8 && std::abs(c.green() - orange.green()) <= 8 &&
            std::abs(c.blue() - orange.blue()) <= 8)
          ++found;
      }
    return found;
  };
  // A button narrower than it asks for has clipped text.
  const auto fits = [&](QAbstractButton *button, const QString &surface) {
    if (!button || button->isHidden() || button->text().isEmpty()) return;  // rule is about text
    expect(button->width() >= button->sizeHint().width(),
           surface + QStringLiteral(" clips \"") + button->text() + QStringLiteral("\""));
  };
  // Runs `grab` on the next popup or modal that shows up while `open` runs.
  const auto whileOpen = [&](const std::function<void()> &open, const std::function<void(QWidget *)> &grab) {
    bool seen = false;
    int tries = 0;
    std::function<void()> poll;
    poll = [&] {
      QWidget *shown = QApplication::activePopupWidget();
      if (!shown) shown = QApplication::activeModalWidget();
      if (!shown) {
        if (++tries < 100) QTimer::singleShot(10, poll);
        return;
      }
      seen = true;
      grab(shown);
      shown->close();
    };
    QTimer::singleShot(0, poll);
    open();
    // No poll may outlive this frame: wait until it has stopped rescheduling.
    while (!seen && tries < 100) {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
      QThread::msleep(5);
    }
    drain();
    expect(seen, QStringLiteral("popup shown"));
  };

  for (const QString &lang : {QStringLiteral("tr"), QStringLiteral("en"), QStringLiteral("fr"), QStringLiteral("ar")}) {
    language.setLanguagePreference(lang);
    drain();
    for (const QString &theme : {QStringLiteral("light"), QStringLiteral("dark")}) {
      where = lang + QLatin1Char('-') + theme;
      // As Settings does: persist, then apply (the side panel reads the
      // persisted choice).
      dalinira::layout::setPersistedAppearanceTheme(dalinira::layout::appearanceThemeFromString(theme));
      BrowserWindow::applyAppearanceToAllWindows(theme);
      settings.refreshAppearance();
      browser.applyLayoutMode(BrowserLayoutMode::VerticalTabsLeft);
      drain();
      expect(QGuiApplication::layoutDirection() == Qt::LeftToRight, QStringLiteral("app LTR"));

      // 1. The side panel: grid, container stripe, workspace row.
      auto *panel = browser.findChild<dalinira::layout::BrowserSidePanel *>();
      expect(panel && panel->isVisible(), QStringLiteral("side panel shown"));
      expect(!panel->isRightToLeft(), QStringLiteral("side panel LTR"));
      const QImage panelShot = panel->grab().toImage();
      save(panelShot, QStringLiteral("side-panel"));
      expect(containerColorPixels(panelShot) >= 6, QStringLiteral("side panel shows the container color"));
      for (auto *button : panel->findChildren<QToolButton *>(QStringLiteral("sidePanelWorkspaceButton"))) {
        if (!button->isChecked()) continue;
        // The ring (left edge, middle) against the panel just left of it.
        const QPoint ring = button->mapTo(panel, QPoint(1, button->height() / 2));
        const QPoint outside = button->mapTo(panel, QPoint(-2, button->height() / 2));
        expect(distance(panelShot.pixelColor(ring), panelShot.pixelColor(outside)) >= 120,
               QStringLiteral("active workspace ring visible"));
      }

      // 4. The folder popup with "Alana taşı".
      browser.showTabGroupPopup(folder, QPoint(200, 200));
      drain();
      auto *popup = browser.findChild<TabGroupPopup *>();
      expect(popup && popup->isVisible(), QStringLiteral("folder popup shown"));
      expect(!popup->isRightToLeft(), QStringLiteral("folder popup LTR"));
      for (auto *button : popup->findChildren<QPushButton *>()) fits(button, QStringLiteral("folder popup"));
      // "Alana taşı" draws the same icon as "move to a new window": it must
      // follow the theme the same way.
      {
        auto *moveWindowIcon = popup->findChild<QLabel *>(QStringLiteral("tabGroupIconMove"));
        auto *moveWorkspaceIcon = popup->findChild<QLabel *>(QStringLiteral("tabGroupIconMoveWorkspace"));
        expect(moveWindowIcon && moveWorkspaceIcon, QStringLiteral("folder popup move icons"));
        expect(moveWindowIcon->pixmap().toImage() == moveWorkspaceIcon->pixmap().toImage(),
               QStringLiteral("workspace move icon follows the theme"));
      }
      // Its rows draw their text in labels: one narrower than its text is cut.
      for (auto *label : popup->findChildren<QLabel *>()) {
        if (label->isHidden() || label->text().isEmpty() || label->wordWrap()) continue;
        expect(label->fontMetrics().horizontalAdvance(label->text()) <= label->contentsRect().width(),
               QStringLiteral("folder popup clips \"") + label->text() + QStringLiteral("\" %1 > %2 visible=%3").arg(label->fontMetrics().horizontalAdvance(label->text())).arg(label->contentsRect().width()).arg(label->isVisible()));
      }
      save(popup->grab().toImage(), QStringLiteral("folder-popup"));
      popup->close();
      drain();

      // 5. The tab menu of the container tab.
      whileOpen([&] { browser.onTabContextMenuRequested(indexOf(boxed), QPoint(100, 100)); },
                [&](QWidget *shown) {
                  expect(!shown->isRightToLeft(), QStringLiteral("tab menu LTR"));
                  save(shown->grab().toImage(), QStringLiteral("tab-menu"));
                });

      // 6. The move question (container 2 -> a workspace without one).
      whileOpen([&] { browser.moveTabToWorkspaceInteractively(boxed, longOne->id); },
                [&](QWidget *shown) {
                  expect(shown->objectName() == QStringLiteral("workspaceMoveContainerConfirm"),
                         QStringLiteral("move question"));
                  for (auto *button : shown->findChildren<QAbstractButton *>()) fits(button, QStringLiteral("move dialog"));
                  save(shown->grab().toImage(), QStringLiteral("move-dialog"));
                });
      expect(browser.tabWorkspace(indexOf(boxed)) == general, QStringLiteral("cancelled move stays"));

      // 7. Settings: the workspaces card.
      auto *card = settings.findChild<QWidget *>(QStringLiteral("workspaces-card"));
      expect(card != nullptr, QStringLiteral("workspaces card"));
      for (auto *button : card->findChildren<QPushButton *>()) fits(button, QStringLiteral("workspaces card"));
      save(card->grab().toImage(), QStringLiteral("settings-workspaces"));

      // 2. + 3. Classic: the workspace button, its menu, a container tab.
      browser.applyLayoutMode(BrowserLayoutMode::Classic);
      drain();
      auto *classic = browser.findChild<QToolButton *>(QStringLiteral("workspaceButton"));
      expect(classic && classic->isVisible(), QStringLiteral("classic workspace button shown"));
      fits(classic, QStringLiteral("classic workspace button"));
      const QImage strip = browser.grab(QRect(0, 0, browser.width(), 120)).toImage();
      save(strip, QStringLiteral("classic-strip"));
      expect(containerColorPixels(strip) >= 6, QStringLiteral("classic strip shows the container color"));
      whileOpen([&] { classic->showMenu(); },
                [&](QWidget *shown) {
                  expect(!shown->isRightToLeft(), QStringLiteral("workspace menu LTR"));
                  save(shown->grab().toImage(), QStringLiteral("classic-workspace-menu"));
                });
    }
  }
  where = QStringLiteral("end");
  expect(shots == 7 * 4 * 2, QStringLiteral("56 screenshots"));
  dalinira::layout::setPersistedAppearanceTheme(dalinira::layout::AppearanceTheme::System);
  std::cout << "PASS workspaces screenshots: " << shots << " in " << outDir.toStdString() << std::endl;
  language.setLanguagePreference(QStringLiteral("tr"));
  settings.close();
  browser.close();
  CHECK(waitUntil([&] { return !session->hostIsRunning(); }));
  EngineBackend::shutdown();
  return 0;
}

// Step 4 of workspaces: each workspace's pinned grid (saved sites), its
// folders, and moving a tab to another workspace ("Alana taşı").
int runWorkspacesGrid(BrowserProfileService &profile, GeckoSession *session, const QString &base) {
  TabManager tabs;
  SessionStore store(base + QStringLiteral("/workspaces-grid-session.json"));
  BrowserServices services;
  services.profileService = &profile;
  services.tabManager = &tabs;
  services.sessionStore = &store;
  auto *registry = profile.workspaces();
  CHECK(registry && session->supportsContainers());
  BrowserWindow browser(services);
  browser.show();
  browser.applyLayoutMode(dalinira::layout::BrowserLayoutMode::VerticalTabsLeft);
  const auto drain = [] {
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
  };
  const auto hidden = [&](int index) { return browser.tabStrip()->isTabHidden(index); };
  const auto indexOf = [&](uint64_t id) { return browser.findIndexByTabId(id); };
  browser.addNewTab(QUrl(QStringLiteral("https://grid-start.fake.test/")));
  CHECK(waitUntil([&] { return session->containerRegistry()->loaded() && session->containerRegistry()->find(2).has_value(); }));
  registry->setEnabled(true);
  CHECK(browser.workspacesActive());
  const QUuid general = registry->first().id;
  const auto work = registry->add(QStringLiteral("İş"), QString(), QStringLiteral("orange"), 2);
  CHECK(work.has_value());
  (void)hidden;
  (void)indexOf;
  (void)drain;

  // Saved sites: untagged ones are Genel's; a tagged one shows only in its workspace.
  const QUrl mail(QStringLiteral("https://mail.fake.test/")), docs(QStringLiteral("https://docs.fake.test/"));
  CHECK(profile.addQuickAccess(mail, QStringLiteral("Mail"), QStringLiteral("gecko")));
  CHECK(profile.addQuickAccess(docs, QStringLiteral("Docs"), QStringLiteral("gecko")));
  CHECK(profile.setQuickAccessWorkspace(docs, work->id, QStringLiteral("gecko")));
  const auto gridUrls = [&] {
    QList<QUrl> urls;
    for (const auto &row : browser.refreshSidePanelQuickAccess()) urls.append(row.url);
    return urls;
  };
  CHECK(gridUrls() == QList<QUrl>{mail});
  browser.switchWorkspace(work->id);
  CHECK(gridUrls() == QList<QUrl>{docs});
  // Its site opens in its workspace's container.
  browser.activateQuickAccessSite(docs);
  const int docsTab = browser.tabStrip()->currentIndex();
  CHECK(browser.tabInfo(docsTab).quickAccessUrl == docs && browser.tabContainerId(docsTab) == 2);
  const uint64_t docsId = browser.tabInfo(docsTab).id;
  // Hidden, it stays bound: back in İş the icon goes to the same tab.
  browser.switchWorkspace(general);
  browser.refreshSidePanelQuickAccess();
  browser.switchWorkspace(work->id);
  const int before = browser.tabCount();
  browser.activateQuickAccessSite(docs);
  CHECK(browser.tabCount() == before && browser.tabInfo(browser.tabStrip()->currentIndex()).id == docsId);
  // A site of another workspace is not opened from here.
  browser.activateQuickAccessSite(mail);
  CHECK(browser.tabCount() == before);
  std::cout << "PASS each workspace's grid shows its own saved sites" << std::endl;
  // Off: every saved site, as today.
  registry->setEnabled(false);
  CHECK(gridUrls().contains(mail) && gridUrls().contains(docs));
  registry->setEnabled(true);
  // Deleting a workspace: its saved site falls to the first workspace.
  browser.switchWorkspace(general);
  const auto spare = registry->add(QStringLiteral("Geçici"), QString(), QStringLiteral("green"), 0);
  CHECK(spare && profile.setQuickAccessWorkspace(mail, spare->id, QStringLiteral("gecko")));
  CHECK(!gridUrls().contains(mail));
  registry->remove(spare->id);
  CHECK(gridUrls().contains(mail));
  std::cout << "PASS a deleted workspace's saved sites go to the first one" << std::endl;

  // A folder belongs to its tabs' workspace.
  const auto addToGroupEntries = [&](int index) {
    QStringList entries;
    QTimer::singleShot(0, [&] {
      auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      if (!menu) return;
      for (QAction *action : menu->actions())
        if (action->menu() && action->text() == I18n::text(QStringLiteral("tab.context.add_to_group")))
          for (QAction *entry : action->menu()->actions())
            if (!entry->isSeparator()) entries.append(entry->text());
      menu->close();
    });
    browser.onTabContextMenuRequested(index, QPoint(100, 100));
    return entries;
  };
  browser.switchWorkspace(general);
  const uint64_t g1 = browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://folder-g.fake.test/")))).id;
  const QUuid genelFolder = browser.groupModel()->createGroup(QStringLiteral("GenelKlasör"), QColor(QStringLiteral("#1a73e8")));
  browser.assignTabToGroup(g1, genelFolder);
  CHECK(browser.groupWorkspace(genelFolder) == general);
  browser.switchWorkspace(work->id);
  const uint64_t w1 = browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://folder-w.fake.test/")))).id;
  const uint64_t w2 = browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://folder-w2.fake.test/")))).id;
  const uint64_t w3 = browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://folder-w3.fake.test/")))).id;
  const QUuid workFolder = browser.groupModel()->createGroup(QStringLiteral("İşKlasör"), QColor(QStringLiteral("#e8710a")));
  browser.assignTabToGroup(w1, workFolder);
  CHECK(browser.groupWorkspace(workFolder) == work->id);
  // "Gruba ekle ▸" on an ungrouped İş tab lists İş's folder only.
  QStringList listed = addToGroupEntries(indexOf(w2));
  CHECK(listed.contains(QStringLiteral("İşKlasör")) && !listed.contains(QStringLiteral("GenelKlasör")));
  // Joining Genel's folder some other way takes the tab to Genel.
  browser.assignTabToGroup(w2, genelFolder);
  CHECK(browser.activeWorkspace() == work->id);
  CHECK(browser.tabWorkspace(indexOf(w2)) == general && hidden(indexOf(w2)));
  CHECK(!hidden(browser.tabStrip()->currentIndex()));
  std::cout << "PASS folders belong to a workspace" << std::endl;
  // Off: every folder is listed.
  registry->setEnabled(false);
  listed = addToGroupEntries(indexOf(w3));
  CHECK(listed.contains(QStringLiteral("İşKlasör")) && listed.contains(QStringLiteral("GenelKlasör")));
  registry->setEnabled(true);
  std::cout << "PASS with workspaces off every folder is listed" << std::endl;

  // "Alana taşı". Same container: the tab moves as it is; the current tab
  // is replaced by a shown one.
  const auto tabMenuHas = [&](int index, const QString &objectName) {
    bool found = false;
    QTimer::singleShot(0, [&] {
      auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      if (!menu) return;
      found = menu->findChild<QMenu *>(objectName) != nullptr;
      menu->close();
    });
    browser.onTabContextMenuRequested(index, QPoint(100, 100));
    return found;
  };
  const auto pageHost = [&](int index) {
    const auto &tab = browser.tabInfo(index);
    if (tab.deferredUrl.isValid()) return tab.deferredUrl.host();
    if (tab.engineView && tab.engineView->url().isValid()) return tab.engineView->url().host();
    return tab.url.host();
  };
  const auto plain = registry->add(QStringLiteral("Düz"), QString(), QStringLiteral("blue"), 0);
  CHECK(plain);
  browser.switchWorkspace(general);
  const uint64_t keepId = browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://move-a.fake.test/")))).id;
  const uint64_t moveId = browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://move-b.fake.test/")))).id;
  browser.assignTabToGroup(moveId, genelFolder);
  browser.switchTab(indexOf(moveId));
  CHECK(browser.moveTabToWorkspace(moveId, plain->id, false));
  CHECK(browser.activeWorkspace() == general && hidden(indexOf(moveId)));
  CHECK(browser.tabWorkspace(indexOf(moveId)) == plain->id && browser.tabContainerId(indexOf(moveId)) == 0);
  CHECK(!hidden(browser.tabStrip()->currentIndex()) && browser.tabInfo(browser.tabStrip()->currentIndex()).id != moveId);
  CHECK(!browser.tabInfo(indexOf(moveId)).groupId.has_value() && browser.groupModel()->hasGroup(genelFolder));
  CHECK(!browser.moveTabToWorkspace(moveId, plain->id, false));  // already there
  std::cout << "PASS a tab moves to another workspace with its container" << std::endl;

  // A saved site's tab carries its site along.
  browser.switchWorkspace(work->id);
  CHECK(browser.moveTabToWorkspace(docsId, general, false));
  CHECK(!gridUrls().contains(docs));
  browser.switchWorkspace(general);
  CHECK(gridUrls().contains(docs));
  std::cout << "PASS a saved site moves with its tab" << std::endl;

  // Different container: the menu asks; "open in" makes a new tab in İş's
  // container, and the original stays.
  const int source = indexOf(keepId);
  bool asked = false;
  QTimer::singleShot(0, [&] {
    auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
    auto *sub = menu ? menu->findChild<QMenu *>(QStringLiteral("tabMoveToWorkspaceMenu")) : nullptr;
    QAction *target = nullptr;
    if (sub)
      for (QAction *action : sub->actions())
        if (action->data().toUuid() == work->id) target = action;
    if (!target) {
      if (menu) menu->close();
      return;
    }
    QTimer::singleShot(0, [&] {
      auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
      if (!box || box->objectName() != QStringLiteral("workspaceMoveContainerConfirm")) return;
      if (auto *reopen = box->findChild<QAbstractButton *>(QStringLiteral("workspaceMoveReopenButton"))) {
        asked = true;
        reopen->click();
      }
    });
    target->trigger();
    menu->close();
  });
  const int countBefore = browser.tabCount();
  browser.onTabContextMenuRequested(source, QPoint(100, 100));
  drain();
  CHECK(asked && browser.tabCount() == countBefore + 1);
  CHECK(indexOf(keepId) >= 0 && browser.tabWorkspace(indexOf(keepId)) == general && !hidden(indexOf(keepId)));
  // The reopened tab reports its address once the host has created it.
  int reopened = -1;
  CHECK(waitUntil([&] {
    reopened = -1;
    for (int i = 0; i < browser.tabCount(); ++i)
      if (browser.tabWorkspace(i) == work->id && pageHost(i) == QStringLiteral("move-a.fake.test")) reopened = i;
    return reopened >= 0;
  }));
  CHECK(reopened >= 0 && browser.tabContainerId(reopened) == 2 && hidden(reopened));
  std::cout << "PASS a different container asks, and opening anew keeps the original" << std::endl;

  // Off: no "Alana taşı" item.
  registry->setEnabled(false);
  CHECK(!tabMenuHas(indexOf(keepId), QStringLiteral("tabMoveToWorkspaceMenu")));
  registry->setEnabled(true);
  CHECK(tabMenuHas(indexOf(keepId), QStringLiteral("tabMoveToWorkspaceMenu")));
  std::cout << "PASS the move menu shows only with workspaces on" << std::endl;

  // One saved site in several grids: each workspace gets its own owner tab.
  const auto current = [&] { return browser.tabInfo(browser.tabStrip()->currentIndex()).id; };
  browser.switchWorkspace(general);
  CHECK(gridUrls().contains(mail));
  CHECK(profile.setQuickAccessShownIn(mail, work->id, true, QStringLiteral("gecko")));
  browser.activateQuickAccessSite(mail);
  const uint64_t mailGeneral = current();
  CHECK(browser.tabInfo(indexOf(mailGeneral)).quickAccessUrl == mail);
  browser.switchWorkspace(work->id);
  CHECK(gridUrls().contains(mail));
  browser.activateQuickAccessSite(mail);
  const uint64_t mailWork = current();
  CHECK(mailWork != mailGeneral && browser.tabInfo(indexOf(mailWork)).quickAccessUrl == mail);
  CHECK(browser.tabWorkspace(indexOf(mailWork)) == work->id && hidden(indexOf(mailGeneral)));
  browser.refreshSidePanelQuickAccess();
  CHECK(browser.tabInfo(indexOf(mailGeneral)).quickAccessUrl == mail);
  CHECK(browser.tabInfo(indexOf(mailWork)).quickAccessUrl == mail);
  // Each icon goes to its own workspace's tab.
  browser.activateQuickAccessSite(mail);
  CHECK(current() == mailWork && browser.activeWorkspace() == work->id);
  // Unchecking İş releases İş's owner tab; it stays open.
  CHECK(profile.setQuickAccessShownIn(mail, work->id, false, QStringLiteral("gecko")));
  browser.refreshSidePanelQuickAccess();
  CHECK(!gridUrls().contains(mail));
  CHECK(indexOf(mailWork) >= 0 && browser.tabInfo(indexOf(mailWork)).quickAccessUrl.isEmpty());
  CHECK(browser.tabInfo(indexOf(mailGeneral)).quickAccessUrl == mail);
  // Workspaces off and on again: both owners keep their binding.
  CHECK(profile.setQuickAccessShownIn(mail, work->id, true, QStringLiteral("gecko")));
  browser.activateQuickAccessSite(mail);
  const uint64_t mailWork2 = current();
  CHECK(browser.tabInfo(indexOf(mailWork2)).quickAccessUrl == mail && browser.tabWorkspace(indexOf(mailWork2)) == work->id);
  registry->setEnabled(false);
  browser.refreshSidePanelQuickAccess();
  registry->setEnabled(true);
  browser.refreshSidePanelQuickAccess();
  CHECK(browser.tabInfo(indexOf(mailGeneral)).quickAccessUrl == mail);
  CHECK(browser.tabInfo(indexOf(mailWork2)).quickAccessUrl == mail);
  std::cout << "PASS one saved site in several grids" << std::endl;

  // The Genel owner moved to İş, which shows the site already: it arrives as
  // an ordinary tab and Genel keeps the site.
  browser.switchWorkspace(general);
  CHECK(browser.moveTabToWorkspace(mailGeneral, work->id, false));
  CHECK(browser.tabInfo(indexOf(mailGeneral)).quickAccessUrl.isEmpty());
  CHECK(browser.tabInfo(indexOf(mailWork2)).quickAccessUrl == mail);
  CHECK(gridUrls().contains(mail));
  std::cout << "PASS an owner tab moved where its site already shows arrives as an ordinary tab" << std::endl;

  // "Gösterildiği alanlar ▸": one checkable item per workspace; the last
  // checked one cannot be unchecked.
  // A bool, not the submenu: the submenu dies with the local menu.
  const auto hasShownInMenu = [&](const QUrl &site) {
    QMenu menu;
    browser.addSavedSiteWorkspacesMenu(&menu, site);
    return menu.findChild<QMenu *>(QStringLiteral("quickAccessWorkspacesMenu")) != nullptr;
  };
  {
    QMenu menu;
    browser.addSavedSiteWorkspacesMenu(&menu, docs);
    auto *sub = menu.findChild<QMenu *>(QStringLiteral("quickAccessWorkspacesMenu"));
    CHECK(sub && sub->actions().size() == registry->workspaces().size());
    QAction *generalItem = nullptr, *workItem = nullptr;
    for (QAction *action : sub->actions()) {
      CHECK(action->isCheckable());
      if (action->data().toUuid() == general) generalItem = action;
      if (action->data().toUuid() == work->id) workItem = action;
    }
    CHECK(generalItem && generalItem->isChecked() && !generalItem->isEnabled());  // docs is Genel's only
    CHECK(workItem && !workItem->isChecked());
    workItem->trigger();
    CHECK(browser.refreshSidePanelQuickAccess().size() >= 1);
    browser.switchWorkspace(work->id);
    CHECK(gridUrls().contains(docs));
    browser.switchWorkspace(general);
  }
  {
    // Shown in two now: both checked items can be unchecked.
    QMenu menu;
    browser.addSavedSiteWorkspacesMenu(&menu, docs);
    auto *sub = menu.findChild<QMenu *>(QStringLiteral("quickAccessWorkspacesMenu"));
    CHECK(sub);
    int checkedEnabled = 0;
    for (QAction *action : sub->actions()) checkedEnabled += action->isChecked() && action->isEnabled() ? 1 : 0;
    CHECK(checkedEnabled == 2);
  }
  // The owner tab's own menu has it too; off, neither does.
  CHECK(browser.tabInfo(indexOf(docsId)).quickAccessUrl == docs && !hidden(indexOf(docsId)));
  CHECK(tabMenuHas(indexOf(docsId), QStringLiteral("quickAccessWorkspacesMenu")));
  CHECK(!tabMenuHas(indexOf(keepId), QStringLiteral("quickAccessWorkspacesMenu")));  // not a saved site's tab
  registry->setEnabled(false);
  CHECK(!hasShownInMenu(docs));
  registry->setEnabled(true);
  CHECK(hasShownInMenu(docs));
  std::cout << "PASS the shown-in menu adds and removes a site's workspaces" << std::endl;

  // A whole folder moves to another workspace and stays one folder.
  browser.switchWorkspace(general);
  const QUrl folderSite(QStringLiteral("https://folder-site.fake.test/"));
  CHECK(profile.addQuickAccess(folderSite, QStringLiteral("Site"), QStringLiteral("gecko")));
  browser.activateQuickAccessSite(folderSite);
  const uint64_t fSite = current();
  CHECK(browser.tabInfo(indexOf(fSite)).quickAccessUrl == folderSite);
  const uint64_t f1 = browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://whole-1.fake.test/")))).id;
  const uint64_t f2 = browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://whole-2.fake.test/")))).id;
  const QUuid whole = browser.groupModel()->createGroup(QStringLiteral("Bütün"), QColor(QStringLiteral("#188038")));
  for (const uint64_t id : {f1, f2, fSite}) browser.assignTabToGroup(id, whole);
  browser.switchTab(indexOf(f1));
  CHECK(browser.groupWorkspace(whole) == general);
  CHECK(browser.moveGroupToWorkspace(whole, plain->id, false));
  for (const uint64_t id : {f1, f2, fSite}) {
    CHECK(browser.tabWorkspace(indexOf(id)) == plain->id && hidden(indexOf(id)));
    CHECK(browser.tabInfo(indexOf(id)).groupId == std::optional<QUuid>(whole));
  }
  CHECK(browser.groupModel()->hasGroup(whole) && browser.groupWorkspace(whole) == plain->id);
  CHECK(browser.activeWorkspace() == general && !hidden(browser.tabStrip()->currentIndex()));
  CHECK(!gridUrls().contains(folderSite));
  browser.switchWorkspace(plain->id);
  CHECK(gridUrls().contains(folderSite));
  CHECK(browser.tabInfo(indexOf(fSite)).quickAccessUrl == folderSite);
  CHECK(!browser.moveGroupToWorkspace(whole, plain->id, false));  // already there
  std::cout << "PASS a whole folder moves to another workspace" << std::endl;

  // Another container inside: the question comes once; "open again" makes a
  // copy folder in the target, the original stays.
  browser.switchWorkspace(work->id);
  const uint64_t c1 = browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://copy-1.fake.test/")))).id;
  const uint64_t c2 = browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://copy-2.fake.test/")))).id;
  CHECK(browser.tabContainerId(indexOf(c1)) == 2);
  const QUuid copied = browser.groupModel()->createGroup(QStringLiteral("Kopya"), QColor(QStringLiteral("#d93025")));
  browser.assignTabToGroup(c1, copied);
  browser.assignTabToGroup(c2, copied);
  int asks = 0, tries = 0;
  std::function<void()> answer;
  answer = [&] {
    auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
    if (!box || box->objectName() != QStringLiteral("workspaceMoveContainerConfirm")) {
      if (++tries < 50) QTimer::singleShot(10, answer);  // bounded: no ask means no box
      return;
    }
    ++asks;
    if (auto *reopen = box->findChild<QAbstractButton *>(QStringLiteral("workspaceMoveReopenButton"))) reopen->click();
  };
  QTimer::singleShot(0, answer);
  const int tabsBefore = browser.tabCount();
  browser.moveGroupToWorkspaceInteractively(copied, plain->id);
  drain();
  CHECK(asks == 1 && browser.tabCount() == tabsBefore + 2);
  for (const uint64_t id : {c1, c2}) {
    CHECK(browser.tabWorkspace(indexOf(id)) == work->id && !hidden(indexOf(id)));
    CHECK(browser.tabInfo(indexOf(id)).groupId == std::optional<QUuid>(copied));
  }
  QUuid copyFolder;
  int inCopy = 0;
  for (int i = 0; i < browser.tabCount(); ++i) {
    const auto &tab = browser.tabInfo(i);
    if (!tab.groupId || *tab.groupId == copied || *tab.groupId == whole) continue;
    if (browser.tabWorkspace(i) != plain->id) continue;
    copyFolder = *tab.groupId;
    ++inCopy;
    CHECK(browser.tabContainerId(i) == 0 && hidden(i));
  }
  CHECK(inCopy == 2 && !copyFolder.isNull());
  const auto copyInfo = browser.groupModel()->group(copyFolder);
  CHECK(copyInfo && copyInfo->name == QStringLiteral("Kopya") && copyInfo->color == QColor(QStringLiteral("#d93025")));
  std::cout << "PASS a folder with another container asks once and opens a copy" << std::endl;

  // The folder popup offers it only with workspaces on.
  const auto popupOffersMove = [&] {
    browser.showTabGroupPopup(copied, QPoint(100, 100));
    auto *popup = browser.findChild<dalinira::desktop_tabs::TabGroupPopup *>();
    bool offered = false;
    if (popup) {
      for (auto *button : popup->findChildren<QPushButton *>())
        if (button->property("tabGroupAction").toString() == QStringLiteral("moveToWorkspace"))
          offered = !button->isHidden();
      popup->close();
    }
    return offered;
  };
  CHECK(popupOffersMove());
  registry->setEnabled(false);
  CHECK(!popupOffersMove());
  registry->setEnabled(true);
  std::cout << "PASS the folder popup offers the move only with workspaces on" << std::endl;

  // The workspace list opens under the popup's row, not at the cursor.
  {
    QPoint menuAt;
    QTimer::singleShot(0, &browser, [&] {
      auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      if (!menu || menu->objectName() != QStringLiteral("groupMoveToWorkspaceMenu")) return;
      menuAt = menu->pos();
      menu->close();
    });
    browser.showGroupMoveToWorkspaceMenu(copied, QPoint(321, 234));
    CHECK(menuAt == QPoint(321, 234));

    browser.showTabGroupPopup(copied, QPoint(100, 100));
    auto *popup = browser.findChild<dalinira::desktop_tabs::TabGroupPopup *>();
    CHECK(popup);
    int asked = 0;
    QPoint askedAt;
    const auto askedConnection = QObject::connect(popup, &dalinira::desktop_tabs::TabGroupPopup::moveGroupToWorkspaceRequested,
                                                  &browser, [&](const QUuid &, const QPoint &at) {
                                                    ++asked;
                                                    askedAt = at;
                                                  });
    QPushButton *row = nullptr;
    for (auto *button : popup->findChildren<QPushButton *>())
      if (button->property("tabGroupAction").toString() == QStringLiteral("moveToWorkspace")) row = button;
    CHECK(row && !row->isHidden());
    const QPoint below = row->mapToGlobal(QPoint(0, row->height()));
    // The window's menu opens from the signal; close it as soon as it shows.
    QTimer::singleShot(0, &browser, [&] {
      if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) menu->close();
    });
    row->click();
    drain();
    QObject::disconnect(askedConnection);
    CHECK(asked == 1 && askedAt == below);
  }
  std::cout << "PASS the folder's workspace list opens under the popup row" << std::endl;

  // "Izgaraya kaydet": the tab's page becomes a saved site of this
  // workspace's grid, owned by the tab. "Izgaradan kaldır" undoes it here.
  const auto tabMenuHasAction = [&](int index, const QString &objectName) {
    bool found = false;
    QTimer::singleShot(0, [&] {
      auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      if (!menu) return;
      found = menu->findChild<QAction *>(objectName) != nullptr;
      menu->close();
    });
    browser.onTabContextMenuRequested(index, QPoint(100, 100));
    return found;
  };
  const auto savedSite = [&](const QUrl &url) {
    for (const auto &item : profile.quickAccessItems(QStringLiteral("gecko")))
      if (item.url == url) return true;
    return false;
  };
  browser.switchWorkspace(general);
  const QUrl saveMe(QStringLiteral("https://save-me.fake.test/"));
  const uint64_t s1 = browser.tabInfo(browser.addNewTab(saveMe)).id;
  CHECK(waitUntil([&] { return browser.tabActionUrl(indexOf(s1)) == saveMe; }));
  CHECK(tabMenuHasAction(indexOf(s1), QStringLiteral("tabSaveToGridAction")));
  CHECK(!tabMenuHasAction(indexOf(s1), QStringLiteral("tabRemoveFromGridAction")));
  CHECK(browser.saveTabToGrid(s1));
  CHECK(browser.tabInfo(indexOf(s1)).quickAccessUrl == saveMe && gridUrls().contains(saveMe));
  CHECK(!browser.saveTabToGrid(s1));  // already its owner
  CHECK(!tabMenuHasAction(indexOf(s1), QStringLiteral("tabSaveToGridAction")));
  CHECK(tabMenuHasAction(indexOf(s1), QStringLiteral("tabRemoveFromGridAction")));
  browser.switchWorkspace(work->id);
  CHECK(!gridUrls().contains(saveMe));
  // The same page saved from İş: one site, both grids, one owner each.
  const uint64_t s2 = browser.tabInfo(browser.addNewTab(saveMe)).id;
  CHECK(waitUntil([&] { return browser.tabActionUrl(indexOf(s2)) == saveMe; }));
  CHECK(browser.saveTabToGrid(s2));
  CHECK(gridUrls().contains(saveMe) && browser.tabInfo(indexOf(s2)).quickAccessUrl == saveMe);
  CHECK(browser.tabInfo(indexOf(s1)).quickAccessUrl == saveMe);
  // Removing in İş: İş's grid only; the tab stays open as an ordinary tab.
  CHECK(browser.removeTabFromGrid(s2));
  CHECK(!gridUrls().contains(saveMe) && indexOf(s2) >= 0 && browser.tabInfo(indexOf(s2)).quickAccessUrl.isEmpty());
  browser.switchWorkspace(general);
  CHECK(gridUrls().contains(saveMe) && browser.tabInfo(indexOf(s1)).quickAccessUrl == saveMe);
  // The last grid: the site is removed.
  CHECK(browser.removeTabFromGrid(s1));
  CHECK(!savedSite(saveMe) && indexOf(s1) >= 0 && browser.tabInfo(indexOf(s1)).quickAccessUrl.isEmpty());
  CHECK(!browser.removeTabFromGrid(s1));
  // Off: saving still works, with no workspace tag.
  registry->setEnabled(false);
  CHECK(browser.saveTabToGrid(s1));
  bool untagged = false;
  for (const auto &item : profile.quickAccessItems(QStringLiteral("gecko")))
    if (item.url == saveMe) untagged = item.workspaceIds.isEmpty();
  CHECK(untagged);
  CHECK(browser.removeTabFromGrid(s1) && !savedSite(saveMe));
  registry->setEnabled(true);
  std::cout << "PASS a tab saves its page to this workspace's grid and removes it" << std::endl;

  // A stored container the engine has not listed (yet) keeps its number;
  // it is never shown as "Kutusuz".
  {
    // The engine's list is not in yet (startup): container 7 is stored only.
    auto *containerList = session->containerRegistry();
    const auto engineList = containerList->containers();
    containerList->clear();
    const auto unlisted = registry->add(QStringLiteral("Yedi"), QString(), QStringLiteral("red"), 7);
    QString checkedText;
    int checkedId = -1;
    QTimer::singleShot(0, &browser, [&] {
      auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      if (!menu) return;
      if (auto *containers = menu->findChild<QMenu *>(QStringLiteral("workspaceContainerMenu")))
        for (QAction *choice : containers->actions())
          if (choice->isChecked()) {
            checkedText = choice->text();
            checkedId = choice->data().toInt();
          }
      menu->close();
    });
    browser.showWorkspaceMenu(unlisted->id, browser.mapToGlobal(QPoint(20, 20)));
    CHECK(checkedId == 7 && checkedText == QStringLiteral("Kutu 7"));

    browser.switchWorkspace(general);
    const uint64_t loose = browser.tabInfo(browser.addNewTab(QUrl(QStringLiteral("https://loose.fake.test/")))).id;
    CHECK(browser.tabContainerId(indexOf(loose)) == 0);
    QString question;
    int boxTries = 0;
    std::function<void()> cancel;
    cancel = [&] {
      auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
      if (!box || box->objectName() != QStringLiteral("workspaceMoveContainerConfirm")) {
        if (++boxTries < 50) QTimer::singleShot(10, cancel);
        return;
      }
      question = box->text();
      box->reject();
    };
    QTimer::singleShot(0, cancel);
    browser.moveTabToWorkspaceInteractively(loose, unlisted->id);
    drain();
    CHECK(question.contains(QStringLiteral("\"Kutu 7\"")));
    CHECK(browser.tabWorkspace(indexOf(loose)) == general);
    // Once the list is in, an id missing from it is a deleted container.
    containerList->replace(engineList);
    CHECK(browser.containerDisplayName(7) == QStringLiteral("Kutusuz"));
    CHECK(containerList->find(2) && browser.containerDisplayName(2) == containerList->find(2)->name);
    registry->remove(unlisted->id);
    browser.closeTab(indexOf(loose));
    drain();
  }
  std::cout << "PASS a stored container the engine has not listed keeps its number" << std::endl;

  // The same page anew, asked for before the host reported the address of a
  // tab that is still loading: it opens that page, not an empty tab. Nothing
  // is processed between opening the tab and copying it.
  {
    const QUrl page(QStringLiteral("https://still-loading.fake.test/page"));
    const auto loading = [&] {
      const uint64_t id = browser.tabInfo(browser.addNewTab(page)).id;
      CHECK(browser.tabActionUrl(indexOf(id)).isEmpty());  // no document yet
      return id;
    };
    const auto lastTab = [&] { return browser.tabInfo(browser.tabCount() - 1).id; };
    const auto opensPage = [&](uint64_t id, const QUuid &workspace) {
      CHECK(waitUntil([&] { return browser.tabActionUrl(indexOf(id)) == page; }));
      CHECK(browser.tabWorkspace(indexOf(id)) == workspace);
    };
    browser.switchWorkspace(general);
    CHECK(browser.moveTabToWorkspace(loading(), work->id, true));
    const uint64_t moved = lastTab();
    opensPage(moved, work->id);
    CHECK(browser.tabContainerId(indexOf(moved)) == 2);

    const uint64_t copied = browser.tabInfo(browser.duplicateTab(indexOf(loading()))).id;
    opensPage(copied, general);

    const uint64_t member = loading();
    const auto folder = browser.groupModel()->createGroup(QStringLiteral("Yükleniyor"), Qt::blue);
    browser.assignTabToGroup(member, folder);
    CHECK(browser.tabActionUrl(indexOf(member)).isEmpty());
    CHECK(browser.moveGroupToWorkspace(folder, work->id, true));
    opensPage(lastTab(), work->id);
  }
  std::cout << "PASS a page that is still loading is opened anew with its address" << std::endl;

  browser.close();
  CHECK(waitUntil([&] { return !session->hostIsRunning(); }));
  EngineBackend::shutdown();
  return 0;
}

// Ctrl, middle and Shift clicks on New Tab sites and on bookmarks: how many
// tabs open, which one stays selected and in which order they stand.
int runLinkClicks(BrowserProfileService &profile, GeckoSession *session, const QString &base) {
  using dalinira::layout::BrowserLayoutMode;
  const auto site = [](const char *name) { return QUrl(QStringLiteral("https://%1.fake.test/").arg(QLatin1String(name))); };
  CHECK(profile.addBookmark(site("bir"), QStringLiteral("Bir"), QStringLiteral("toolbar")));
  CHECK(profile.addBookmark(site("iki"), QStringLiteral("Iki"), QStringLiteral("toolbar")));
  dalinira::layout::setPersistedBookmarkBarMode(dalinira::layout::BookmarkBarMode::AlwaysShow);
  TabManager tabs;
  SessionStore store(base + QStringLiteral("/clicks-session.json"));
  BrowserServices services;
  services.profileService = &profile;
  services.tabManager = &tabs;
  services.sessionStore = &store;
  BrowserWindow browser(services);
  browser.resize(1100, 750);
  browser.show();
  const QUrl newTab(QStringLiteral("dalinira://newtab/"));
  const auto windows = [] {
    QList<BrowserWindow *> list;
    for (QWidget *widget : QApplication::topLevelWidgets())
      if (auto *window = qobject_cast<BrowserWindow *>(widget); window && window->isVisible()) list.append(window);
    return list;
  };
  // Every tab after `from`, in order.
  const auto urls = [&](int from) {
    QStringList list;
    for (int i = from; i < browser.tabCount(); ++i) list.append(browser.tabInfo(i).url.host().section('.', 0, 0));
    return list.join(',');
  };
  // Each part starts from a new New Tab at the end; n(1) is its index and the
  // tabs it opens follow at n(2), n(3), ...
  int start = 0;
  const auto n = [&](int position) { return start - 1 + position; };
  const auto startNewTab = [&](int containerId = 0) {
    start = browser.addNewTab(newTab, -1, false, {}, true, containerId);
    CHECK(start == browser.tabCount() - 1 && browser.tabStrip()->currentIndex() == start);
    return 0;
  };
  const auto controller = [&] {
    auto *found = browser.tabInfo(n(1)).engineView->findChild<GeckoNewTabController *>();
    CHECK(found);
    return found ? 0 : 1;
  };
  const auto bookmark = [&](const char *name) -> QToolButton * {
    for (auto *button : browser.findChildren<QToolButton *>(QStringLiteral("bookmarkItemButton")))
      if (button->property("dalinira-bookmark-url").toUrl() == site(name)) return button;
    return nullptr;
  };
  const auto click = [&](QWidget *target, const QPoint &at, Qt::MouseButton button, Qt::KeyboardModifiers modifiers) {
    // Qt takes the held keys from these events (QGuiApplication::keyboardModifiers).
    const QPointF global = target->mapToGlobal(QPointF(at));
    QMouseEvent press(QEvent::MouseButtonPress, at, global, button, button, modifiers);
    QSpontaneKeyEvent::setSpontaneous(&press);
    qApp->notify(target, &press);  // sendEvent() would clear the mark
    QMouseEvent release(QEvent::MouseButtonRelease, at, global, button, Qt::NoButton, modifiers);
    QSpontaneKeyEvent::setSpontaneous(&release);
    qApp->notify(target, &release);
  };
  browser.addNewTab(site("ilk"));

  const BrowserLayoutMode layouts[] = {BrowserLayoutMode::Classic, BrowserLayoutMode::VerticalTabsLeft};
  for (const BrowserLayoutMode layout : layouts) {
    browser.applyLayoutMode(layout);
    // New Tab sites and cards.
    CHECK(startNewTab() == 0 && controller() == 0);
    auto *page = browser.tabInfo(n(1)).engineView->findChild<GeckoNewTabController *>();
    page->openExternalUrl(site("uc"), QStringLiteral("new-tab"));
    page->openExternalUrl(site("iki"), QStringLiteral("new-tab"));
    page->openExternalUrl(site("bir"), QStringLiteral("new-tab"));
    CHECK(browser.tabCount() == n(5) && browser.tabStrip()->currentIndex() == n(1) && urls(n(2)) == QLatin1String("uc,iki,bir"));
    CHECK(browser.tabInfo(n(1)).url == newTab);
    // Not "New Tab" while they load.
    CHECK(browser.tabInfo(n(2)).title != I18n::text(QStringLiteral("newtab.title")));
    page->openExternalUrl(site("dort"), QStringLiteral("new-tab-active"));
    CHECK(browser.tabCount() == n(6) && browser.tabStrip()->currentIndex() == n(5) && urls(n(5)) == QLatin1String("dort"));

    // Bookmarks bar.
    CHECK(startNewTab() == 0);
    if (layout == BrowserLayoutMode::Classic) {
      QApplication::processEvents();
      CHECK(bookmark("bir") && bookmark("bir")->isVisible() && bookmark("iki"));
      click(bookmark("iki"), {6, 6}, Qt::LeftButton, Qt::ControlModifier);
      click(bookmark("bir"), {6, 6}, Qt::LeftButton, Qt::ControlModifier);
      click(bookmark("iki"), {6, 6}, Qt::MiddleButton, Qt::NoModifier);
      CHECK(browser.tabCount() == n(5) && browser.tabStrip()->currentIndex() == n(1) && urls(n(2)) == QLatin1String("iki,bir,iki"));
      click(bookmark("bir"), {6, 6}, Qt::LeftButton, Qt::ControlModifier | Qt::ShiftModifier);
      CHECK(browser.tabCount() == n(6) && browser.tabStrip()->currentIndex() == n(5) && urls(n(5)) == QLatin1String("bir"));
      browser.switchTab(n(1));
      click(bookmark("iki"), {6, 6}, Qt::MiddleButton, Qt::ShiftModifier);
      CHECK(browser.tabCount() == n(7) && browser.tabStrip()->currentIndex() == n(6));
      // Shift: a window with this one page, nothing else.
      browser.switchTab(n(1));
      const auto before = windows();
      click(bookmark("bir"), {6, 6}, Qt::LeftButton, Qt::ShiftModifier);
      CHECK(windows().size() == before.size() + 1 && browser.tabCount() == n(7) && browser.tabStrip()->currentIndex() == n(1));
      for (BrowserWindow *window : windows())
        if (!before.contains(window)) {
          CHECK(window->tabCount() == 1 && window->tabInfo(0).url == site("bir"));
          // A page the host has not created yet refuses to close.
          auto *view = qobject_cast<GeckoEngineView *>(window->tabInfo(0).engineView.data());
          CHECK(view && waitUntil([&] { return !view->hostTabId().isEmpty() && view->url() == site("bir"); }));
          window->close();
        }
      CHECK(waitUntil([&] { return windows().size() == before.size(); }));
      // A plain click stays in the tab.
      click(bookmark("bir"), {6, 6}, Qt::LeftButton, Qt::NoModifier);
      CHECK(browser.tabCount() == n(7) && browser.tabStrip()->currentIndex() == n(1) && browser.tabInfo(n(1)).url == site("bir"));
    } else {
      auto *list = browser.findChild<dalinira::layout::BrowserSidePanel *>();
      CHECK(list);
      emit list->bookmarkActivated(site("iki"), Qt::ControlModifier, false);
      emit list->bookmarkActivated(site("bir"), Qt::NoModifier, true);
      CHECK(browser.tabCount() == n(4) && browser.tabStrip()->currentIndex() == n(1) && urls(n(2)) == QLatin1String("iki,bir"));
      emit list->bookmarkActivated(site("iki"), Qt::ControlModifier | Qt::ShiftModifier, false);
      CHECK(browser.tabCount() == n(5) && browser.tabStrip()->currentIndex() == n(4));
    }
  }
  std::cout << "PASS Ctrl, middle and Shift clicks: tab count, selection and order, top bar and side panel" << std::endl;

  // In a container the New Tab's sites open in that container; in a
  // workspace they stay in it.
  browser.applyLayoutMode(BrowserLayoutMode::Classic);
  CHECK(startNewTab(2) == 0);
  auto *contained = browser.tabInfo(n(1)).engineView->findChild<GeckoNewTabController *>();
  CHECK(contained);
  contained->openExternalUrl(site("uc"), QStringLiteral("new-tab"));
  CHECK(browser.tabCount() == n(3) && browser.tabStrip()->currentIndex() == n(1) && browser.tabContainerId(n(2)) == 2);
  auto *registry = profile.workspaces();
  CHECK(registry);
  registry->setEnabled(true);
  CHECK(startNewTab() == 0);
  browser.openBookmarkUrl(site("bir"), BrowserWindow::LinkTarget::BackgroundTab);
  browser.tabInfo(n(1)).engineView->findChild<GeckoNewTabController *>()->openExternalUrl(site("iki"), QStringLiteral("new-tab"));
  CHECK(browser.tabCount() == n(4) && browser.tabStrip()->currentIndex() == n(1) && urls(n(2)) == QLatin1String("bir,iki"));
  CHECK(browser.tabWorkspace(n(2)) == browser.activeWorkspace() && browser.tabWorkspace(n(3)) == browser.activeWorkspace());
  std::cout << "PASS containers and workspaces keep background tabs where they were opened" << std::endl;

  browser.close();
  EngineBackend::shutdown();
  CHECK(waitUntil([&] { return !session->hostIsRunning(); }));
  return 0;
}

int runContainers(BrowserProfileService &profile, GeckoSession *session, const QString &base) {
  TabManager tabs;
  SessionStore store(base + QStringLiteral("/containers-session.json"));
  BrowserServices services;
  services.profileService = &profile;
  services.tabManager = &tabs;
  services.sessionStore = &store;
  BrowserWindow browser(services);
  browser.show();
  CHECK(session->supportsContainers());
  const auto hostContext = [&](int index) {
    auto *view = qobject_cast<GeckoEngineView *>(browser.tabInfo(index).engineView.data());
    CHECK(view && waitUntil([&] { return !view->hostTabId().isEmpty(); }));
    return session->view(view->hostTabId())->userContextId();
  };

  const QUrl workUrl(QStringLiteral("https://work.fake.test/inbox"));
  const int work = browser.addNewTab(workUrl, -1, false, {}, true, 2);
  CHECK(work >= 0 && hostContext(work) == 2 && browser.tabContainerId(work) == 2);
  const int plain = browser.addNewTab(QUrl(QStringLiteral("https://plain.fake.test/")), -1, false, {}, true);
  CHECK(plain >= 0 && hostContext(plain) == 0 && browser.tabContainerId(plain) == 0);
  std::cout << "PASS a container tab opens in its container; a plain tab in none" << std::endl;

  const int copy = browser.duplicateTab(work);
  CHECK(copy == work + 1 && hostContext(copy) == 2 && browser.tabContainerId(copy) == 2);
  const int before = browser.tabCount();
  browser.closeTab(copy);
  CHECK(waitUntil([&] { return browser.tabCount() == before - 1; }));
  browser.restoreLastClosedTab();
  CHECK(waitUntil([&] { return browser.tabCount() == before; }));
  CHECK(hostContext(browser.tabCount() - 1) == 2 && browser.tabContainerId(browser.tabCount() - 1) == 2);
  std::cout << "PASS duplicate and reopen-closed keep the container" << std::endl;

  const int opener = browser.findIndexByTabId(browser.tabInfo(work).id);
  browser.switchTab(opener);
  browser.tabInfo(opener).engineView->load(QUrl(QStringLiteral("https://work.fake.test/open-popup")));
  CHECK(waitUntil([&] { return browser.tabCount() == before + 1; }));
  int popup = -1;
  // The popup's address may follow its tab-created event.
  CHECK(waitUntil([&] {
    for (int i = 0; i < browser.tabCount(); ++i)
      if (browser.tabInfo(i).url == QUrl(QStringLiteral("http://fake.test/popup")) ||
          (browser.tabInfo(i).engineView && browser.tabInfo(i).engineView->url() == QUrl(QStringLiteral("http://fake.test/popup"))))
        popup = i;
    return popup >= 0;
  }));
  CHECK(popup >= 0 && hostContext(popup) == 2 && browser.tabContainerId(popup) == 2);
  std::cout << "PASS a page-opened tab inherits its opener's container" << std::endl;

  CHECK(store.save(tabs, &browser));
  int savedContainers = 0, savedPlain = 0;
  for (const SavedTab &tab : store.load()) (tab.containerId == 2 ? savedContainers : savedPlain)++;
  CHECK(savedContainers == 3 && savedPlain >= 1);
  std::cout << "PASS the session file keeps each tab's container" << std::endl;

  // Step 2: the container list reaches the window; each container tab shows
  // its color in the tab strip and in the side panel, live.
  ContainerRegistry *registry = session->containerRegistry();
  CHECK(waitUntil([&] { return registry->loaded() && registry->find(2).has_value(); }));
  CHECK(registry->find(2)->name == QStringLiteral("İş") && registry->find(1)->name == QStringLiteral("Kişisel"));
  CHECK(waitUntil([&] { return browser.tabStrip()->tabContainerColor(work) == QColor("#ff9f00"); }));
  CHECK(!browser.tabStrip()->tabContainerColor(plain).isValid());
  CHECK(session->updateContainer(2, QStringLiteral("İş"), QStringLiteral("red"), QStringLiteral("briefcase")));
  CHECK(waitUntil([&] { return browser.tabStrip()->tabContainerColor(work) == QColor("#ff613d"); }));
  // A tab restored in a container that no longer exists opens in none.
  const int gone = browser.addNewTab(QUrl(QStringLiteral("https://gone.fake.test/")), -1, false, {}, true, 9);
  CHECK(gone >= 0 && hostContext(gone) == 0);
  CHECK(waitUntil([&] { return browser.tabContainerId(gone) == 0; }) && !browser.tabStrip()->tabContainerColor(gone).isValid());
  // The side panel row of a container tab carries the mark; others do not.
  browser.applyLayoutMode(dalinira::layout::BrowserLayoutMode::VerticalTabsLeft);
  int containerTabs = 0;
  for (int i = 0; i < browser.tabCount(); ++i) containerTabs += browser.tabContainerId(i) > 0 ? 1 : 0;
  CHECK(containerTabs == 3);  // work, its reopened copy, its popup
  // Rebuilt rows of earlier refreshes wait for deferred deletion.
  const auto marks = [&] {
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    return browser.findChildren<QWidget *>(QStringLiteral("sidePanelTabContainerMark")).size();
  };
  CHECK(waitUntil([&] { return marks() == containerTabs; }));
  browser.applyLayoutMode(dalinira::layout::BrowserLayoutMode::Classic);
  std::cout << "PASS container colors on tabs, live, in the strip and the side panel; a gone container opens as none"
            << std::endl;

  // The tab menu: "open in another container" lists none + every other
  // container; choosing one opens the same page next to the tab.
  const uint64_t workId = browser.tabInfo(work).id;
  // (It opened the popup earlier: back to a plain page first.)
  browser.tabInfo(work).engineView->load(workUrl);
  CHECK(waitUntil([&] { return browser.tabInfo(browser.findIndexByTabId(workId)).engineView->url() == workUrl; }));
  const auto tabMenu = [&](int index, const QString &choose, QStringList *listed) {
    bool found = false;
    QTimer::singleShot(0, [&] {
      auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      if (!menu) return;
      if (auto *sub = menu->findChild<QMenu *>(QStringLiteral("tabOpenInContainerMenu"))) {
        found = true;
        for (QAction *action : sub->actions())
          if (!action->isSeparator()) listed->append(action->text());
        for (QAction *action : sub->actions())
          if (action->text() == choose) {
            action->trigger();
            break;
          }
      }
      menu->close();
    });
    browser.onTabContextMenuRequested(index, QPoint(100, 100));
    return found;
  };
  // A container tab's menu starts with its container (dot + name); an
  // uncontained tab's menu has no such header.
  const auto menuHeader = [&](int index) {
    QString header = QStringLiteral("<none>");
    QTimer::singleShot(0, [&] {
      auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      if (!menu) return;
      const QList<QAction *> actions = menu->actions();
      if (!actions.isEmpty() && actions.first()->objectName() == QLatin1String("tabContainerHeader")) {
        auto *widgetAction = qobject_cast<QWidgetAction *>(actions.first());
        auto *label = widgetAction && widgetAction->defaultWidget()
                          ? widgetAction->defaultWidget()->findChild<QLabel *>(QStringLiteral("tabContainerHeaderLabel"))
                          : nullptr;
        header = label ? label->text() : QStringLiteral("<no label>");
      }
      for (QAction *action : actions)
        if (action != actions.first() && action->objectName() == QLatin1String("tabContainerHeader"))
          header = QStringLiteral("<duplicate>");
      menu->close();
    });
    browser.onTabContextMenuRequested(index, QPoint(100, 100));
    return header;
  };
  CHECK(menuHeader(browser.findIndexByTabId(workId)) == QStringLiteral("İş"));
  {
    int plain = -1;
    for (int i = 0; i < browser.tabCount() && plain < 0; ++i)
      if (browser.tabContainerId(i) == 0 && browser.tabInfo(i).engineView &&
          browser.tabInfo(i).engineView->url().scheme().startsWith(QLatin1String("http")))
        plain = i;
    CHECK(plain >= 0);
    CHECK(menuHeader(plain) == QStringLiteral("<none>"));
  }
  QStringList listed;
  int count = browser.tabCount();
  CHECK(tabMenu(browser.findIndexByTabId(workId), QStringLiteral("Kişisel"), &listed));
  CHECK(listed.contains(QStringLiteral("Kutusuz")) && listed.contains(QStringLiteral("Kişisel")) &&
        !listed.contains(QStringLiteral("İş")));
  CHECK(waitUntil([&] { return browser.tabCount() == count + 1; }));
  const int personal = browser.findIndexByTabId(workId) + 1;
  CHECK(hostContext(personal) == 1 && browser.tabContainerId(personal) == 1);
  CHECK(browser.tabInfo(personal).engineView->url() == workUrl || browser.tabInfo(personal).url == workUrl);
  CHECK(browser.tabContainerId(browser.findIndexByTabId(workId)) == 2);
  std::cout << "PASS the tab menu reopens a page in another container" << std::endl;

  // The link menu on a container tab: "open link in new tab" keeps the
  // tab's container; the container submenu picks another, or none.
  const QUrl linkUrl(QStringLiteral("https://work.fake.test/link"));
  const auto linkMenu = [&]() -> QMenu * {
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    browser.showLinkContextMenu(linkUrl, {}, QPoint(200, 200));
    return browser.findChild<QMenu *>(QStringLiteral("geckoContentContextMenu"));
  };
  browser.switchTab(browser.findIndexByTabId(workId));
  QMenu *menu = linkMenu();
  CHECK(menu && menu->findChild<QMenu *>(QStringLiteral("contextOpenLinkInContainerMenu")));
  count = browser.tabCount();
  for (QAction *action : menu->actions())
    if (action->objectName() == QLatin1String("contextOpenLinkTabAction")) action->trigger();
  menu->close();
  CHECK(waitUntil([&] { return browser.tabCount() == count + 1; }));
  int linked = browser.findIndexByTabId(workId) + 1;
  CHECK(hostContext(linked) == 2 && browser.tabContainerId(linked) == 2);
  menu = linkMenu();
  CHECK(menu);
  count = browser.tabCount();
  if (auto *sub = menu->findChild<QMenu *>(QStringLiteral("contextOpenLinkInContainerMenu")))
    for (QAction *action : sub->actions())
      if (action->text() == QStringLiteral("Kutusuz")) action->trigger();
  menu->close();
  CHECK(waitUntil([&] { return browser.tabCount() == count + 1; }));
  linked = browser.findIndexByTabId(workId) + 1;
  CHECK(hostContext(linked) == 0 && browser.tabContainerId(linked) == 0);
  std::cout << "PASS the link menu keeps the tab's container or picks another" << std::endl;

  // No container submenu on an internal page.
  browser.showSettings(SettingsPage::Category::Appearance);
  const int settingsTab = browser.tabStrip()->currentIndex();
  CHECK(browser.tabInfo(settingsTab).isInternal);
  listed.clear();
  CHECK(!tabMenu(settingsTab, {}, &listed));
  browser.closeTab(settingsTab);
  std::cout << "PASS no container menu on internal pages" << std::endl;

  // Settings › Workspaces and containers, with a second window open: the
  // list, add, rename, recolor, and delete (tabs closed in every window,
  // even a page that asks before leaving; reopen-closed forgets them).
  BrowserWindow *second = BrowserWindow::createWindow(services);
  second->show();
  const int secondWork = second->addNewTab(QUrl(QStringLiteral("https://work.fake.test/second")), -1, false, {}, true, 2);
  const int secondDirty = second->addNewTab(QUrl(QStringLiteral("https://work.fake.test/dirty")), -1, false, {}, true, 2);
  CHECK(waitUntil([&] { return second->tabContainerId(secondWork) == 2 && second->tabContainerId(secondDirty) == 2; }));
  CHECK(waitUntil([&] { return second->tabStrip()->tabContainerColor(secondWork) == QColor("#ff613d"); }));
  profile.rememberClosedTab(QUrl(QStringLiteral("https://work.fake.test/closed")), QStringLiteral("closed"), 2);
  // A window with nothing but container tabs keeps a (new) tab.
  BrowserWindow *only = BrowserWindow::createWindow(services);
  only->show();
  only->addNewTab(QUrl(QStringLiteral("https://work.fake.test/only")), -1, false, {}, true, 2);
  for (int i = only->tabCount() - 1; i >= 0; --i)
    if (only->tabContainerId(i) != 2) only->closeTab(i);
  CHECK(waitUntil([&] { return only->tabCount() == 1 && only->tabContainerId(0) == 2; }));

  browser.showSettings(SettingsPage::Category::Containers);
  auto *settings = qobject_cast<SettingsPage *>(browser.tabInfo(browser.tabStrip()->currentIndex()).content.data());
  CHECK(settings);
  auto *list = settings->findChild<QListWidget *>(QStringLiteral("containers-list"));
  CHECK(list);
  // A selected row keeps its color dot visible on the selection highlight:
  // the selected icon has a light ring, the normal one is the plain color.
  CHECK(list->count() > 0);
  {
    const QIcon dot = list->item(0)->icon();
    const QColor ring = dot.pixmap(QSize(14, 14), 1.0, QIcon::Selected).toImage().pixelColor(7, 1);
    const QColor plain = dot.pixmap(QSize(14, 14), 1.0, QIcon::Normal).toImage().pixelColor(7, 7);
    CHECK(ring.alpha() > 200 && ring.lightness() > 220);
    CHECK(plain.alpha() > 200 && plain.lightness() < 220);
  }
  const auto names = [&] {
    QStringList out;
    for (int i = 0; i < list->count(); ++i) out.append(list->item(i)->text());
    return out;
  };
  const auto select = [&](const QString &name) {
    for (int i = 0; i < list->count(); ++i)
      if (list->item(i)->text() == name) list->setCurrentRow(i);
    return list->currentItem() && list->currentItem()->text() == name;
  };
  const auto button = [&](const char *name) { return settings->findChild<QPushButton *>(QString::fromLatin1(name)); };
  const auto answerName = [&](const QString &text) {
    QTimer::singleShot(0, [text] {
      if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
        dialog->findChild<QLineEdit *>(QStringLiteral("identity-name"))->setText(text);
        dialog->accept();
      }
    });
  };
  CHECK(waitUntil([&] { return names() == QStringList{QStringLiteral("Kişisel"), QStringLiteral("İş")}; }));
  answerName(QStringLiteral("Alışveriş"));
  button("containers-add-button")->click();
  CHECK(waitUntil([&] { return names().contains(QStringLiteral("Alışveriş")); }));
  int shopping = 0;
  for (const auto &c : registry->containers())
    if (c.name == QStringLiteral("Alışveriş")) shopping = c.id;
  CHECK(shopping > 2);
  CHECK(select(QStringLiteral("Alışveriş")));
  answerName(QStringLiteral("Market"));
  button("containers-rename-button")->click();
  CHECK(waitUntil([&] { return registry->find(shopping) && registry->find(shopping)->name == QStringLiteral("Market"); }));
  CHECK(waitUntil([&] { return names().contains(QStringLiteral("Market")); }));
  CHECK(select(QStringLiteral("Market")));
  auto *colors = settings->findChild<QComboBox *>(QStringLiteral("containers-color-combo"));
  CHECK(colors && colors->count() == 9);
  colors->setCurrentIndex(colors->findData(QStringLiteral("green")));
  CHECK(waitUntil([&] { return registry->find(shopping) && registry->find(shopping)->color == QStringLiteral("green"); }));
  std::cout << "PASS Settings lists, adds, renames and recolors containers" << std::endl;

  CHECK(select(QStringLiteral("İş")));
  QString asked;
  QTimer::singleShot(0, [&] {
    if (auto *box = QApplication::activeModalWidget()) {
      asked = box->findChild<QLabel *>(QStringLiteral("identity-question"))->text();
      box->findChild<QAbstractButton *>(QStringLiteral("workspaceDeleteConfirmButton"))->click();
    }
  });
  button("containers-delete-button")->click();
  CHECK(asked.contains(QStringLiteral("'İş'")));
  CHECK(waitUntil([&] { return !registry->find(2).has_value(); }));
  const auto containerTabsIn = [](BrowserWindow *window, int id) {
    int n = 0;
    for (int i = 0; i < window->tabCount(); ++i) n += window->tabContainerId(i) == id ? 1 : 0;
    return n;
  };
  CHECK(waitUntil([&] { return containerTabsIn(&browser, 2) == 0 && containerTabsIn(second, 2) == 0; }));
  CHECK(containerTabsIn(only, 2) == 0);
  CHECK(waitUntil([&] { return only->isVisible() && only->tabCount() == 1 && only->tabContainerId(0) == 0; }));
  only->close();
  for (const auto &closed : profile.closedTabs()) CHECK(closed.containerId != 2);
  CHECK(waitUntil([&] { return !names().contains(QStringLiteral("İş")); }));
  std::cout << "PASS deleting a container closes its tabs everywhere (no leave prompt) and forgets them" << std::endl;
  second->close();
  // Shut down like the other modes: the window first, then the backend.
  browser.close();
  CHECK(waitUntil([&] { return !session->hostIsRunning(); }));
  EngineBackend::shutdown();
  return 0;
}

int runWebAppNavigation(BrowserProfileService &profile, GeckoSession *session, const QString &base) {
  using dalinira::core::InstalledWebApp;
  using dalinira::core::WebAppInstaller;
  TabManager tabs;
  SessionStore store(base + QStringLiteral("/web-app-session.json"));
  BrowserServices services;
  services.profileService = &profile;
  services.tabManager = &tabs;
  services.sessionStore = &store;
  BrowserWindow browser(services);
  browser.show();
  const QUrl original(QStringLiteral("https://browser.fake.test/original"));
  CHECK(browser.addNewTab(original) >= 0);
  auto *regularView = qobject_cast<GeckoEngineView *>(browser.currentEngineView());
  CHECK(regularView && waitUntil([&] { return regularView->url() == original && !regularView->hostTabId().isEmpty(); }));

  const QUrl start(QStringLiteral("https://app.fake.test/app/start"));
  const InstalledWebApp installed{WebAppInstaller::appIdFor(start), QStringLiteral("App fixture"), start,
                                  QUrl(QStringLiteral("https://app.fake.test/app/")), {}};
  QPointer<BrowserWindow> appWindow = BrowserWindow::openWebAppWindow(services, installed);
  CHECK(appWindow && appWindow->isWebAppWindow() && appWindow->tabStrip()->isHidden());
  CHECK(BrowserWindow::openWebAppWindow(services, installed) == appWindow);
  auto *appView = qobject_cast<GeckoEngineView *>(appWindow->currentEngineView());
  CHECK(appView && waitUntil([&] { return appView->url() == start && !appView->hostTabId().isEmpty(); }));

  QHash<QString, QString> replies;
  QObject::connect(session, &GeckoSession::requestSent, &browser, [&](const QString &requestId) {
    const auto request = GeckoSessionTestAccess::pending(session, requestId);
    if (request.value("type") == QLatin1String("network_response"))
      replies.insert(request.value("networkId").toString(), request.value("action").toString());
  });
  const auto request = [&](GeckoEngineView *view, const char *target, const char *method,
                           bool activated, QChar suffix, const char *expected) {
    const QString id = QString(31, QLatin1Char('a')) + suffix;
    QJsonObject event{{"type", "network-request"},
      {"tabId", view->hostTabId()}, {"networkId", id}, {"url", target}, {"firstPartyUrl", target},
      {"destination", "document"}, {"method", method}};
    if (activated) event.insert(QStringLiteral("userNavigation"), true);
    GeckoSessionTestAccess::receive(session, session->generation(), event);
    CHECK(waitUntil([&] { return replies.contains(id); }));
    CHECK(replies.value(id) == QLatin1String(expected));
  };
  request(appView, "https://app.fake.test/app/inside", "GET", true, u'1', "allow");
  request(appView, "https://outside.fake.test/automatic", "GET", false, u'2', "block");
  request(appView, "https://outside.fake.test/form", "POST", true, u'3', "block");
  request(appView, "https://outside.fake.test/stale", "GET", true, u'f', "block");
  request(regularView, "https://outside.fake.test/ordinary", "GET", true, u'4', "allow");
  CHECK(browser.tabCount() == 1 && appWindow->tabCount() == 1);
  request(appView, "https://app.fake.test/help?from=app#anchor", "GET", true, u'5', "block");
  const QUrl forwarded(QStringLiteral("https://app.fake.test/help?from=app#anchor"));
  CHECK(waitUntil([&] { return browser.tabCount() == 2 && browser.currentTabUrl() == forwarded; }));
  CHECK(browser.tabInfo(0).engineView == regularView && regularView->url() == original);
  CHECK(appWindow->tabCount() == 1 && appView->url() == start);

  const QUrl newTab(QStringLiteral("https://outside.fake.test/new-tab"));
  appWindow->addNewTab(newTab);
  CHECK(waitUntil([&] { return browser.tabCount() == 3 && browser.currentTabUrl() == newTab; }));
  appView->load(QUrl(QStringLiteral("https://app.fake.test/app/open-popup")));
  CHECK(waitUntil([&] { return browser.tabCount() == 4 &&
      browser.currentTabUrl() == QUrl(QStringLiteral("http://fake.test/popup")); }));
  CHECK(appWindow->tabCount() == 1);
  // The session's view list can trail the tab strips by an event-loop turn
  // (seen once on a Fedora CI runner), so wait for them to agree.
  CHECK(waitUntil([&] { return session->views().size() == browser.tabCount() + appWindow->tabCount(); }));

  browser.saveSessionNow();
  const auto saved = store.load(QStringLiteral("gecko"));
  CHECK(saved.size() == browser.tabCount());
  appWindow->close();
  CHECK(waitUntil([&] { return !appWindow; }));
  CHECK(session->hostIsRunning() && session->views().size() == browser.tabCount());
  const auto after = store.load(QStringLiteral("gecko"));
  CHECK(after.size() == saved.size() && browser.tabCount() == saved.size());
  for (qsizetype i = 0; i < saved.size(); ++i)
    CHECK(after.at(i).url == saved.at(i).url && after.at(i).active == saved.at(i).active);
  CHECK(browser.tabInfo(0).engineView == regularView && regularView->url() == original);
  appWindow = BrowserWindow::openWebAppWindow(services, installed);
  CHECK(appWindow && waitUntil([&] {
    auto *view = qobject_cast<GeckoEngineView *>(appWindow->currentEngineView());
    const auto *hostView = view ? session->view(view->hostTabId()) : nullptr;
    return hostView && hostView->url() == start && !hostView->documentId().isEmpty();
  }));
  // Regression 1: Non-maximized Web App window on Wayland where a native child
  // subsurface reports bogus (0, 0) globalPosition() must NOT have its Quick
  // Access orb clicks swallowed by BrowserWindow's frameless edge-resize filter.
  appWindow->showNormal();
  appWindow->resize(960, 680);
  QCoreApplication::processEvents();
  auto *orb = appWindow->findChild<QAbstractButton *>(QStringLiteral("webAppQuickLauncherOrb"));
  auto *arc = appWindow->findChild<QWidget *>(QStringLiteral("webAppQuickLauncherArc"));
  CHECK(orb && arc);
  CHECK(waitUntil([&] { return orb->isVisible(); }));
  {
    const QPointF center(orb->width() / 2.0, orb->height() / 2.0);
    QMouseEvent press(QEvent::MouseButtonPress, center, QPointF(0, 0), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, center, QPointF(0, 0), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(orb, &press);
    QCoreApplication::sendEvent(orb, &release);
  }
  CHECK(waitUntil([&] { return arc->isVisible(); }));

  // Regression 2: Switching to a second platform inside the Quick Access window
  // and closing both windows must preserve the switched platform as lastActiveAppId
  // (never reverting to the window's initial app or main browser's active tab).
  const QUrl startB(QStringLiteral("https://second.fake.test/home"));
  const InstalledWebApp installedB{WebAppInstaller::appIdFor(startB), QStringLiteral("Second app"), startB,
                                   QUrl(QStringLiteral("https://second.fake.test/")), {}};
  CHECK(BrowserWindow::openWebAppWindow(services, installedB) == appWindow);
  CHECK(waitUntil([&] {
    auto *view = qobject_cast<GeckoEngineView *>(appWindow->currentEngineView());
    const auto *hostView = view ? session->view(view->hostTabId()) : nullptr;
    return hostView && hostView->url() == startB && !hostView->documentId().isEmpty();
  }));
  CHECK(dalinira::webapp::WebAppQuickLauncherSettings::instance().lastActiveAppId() == installedB.id);
  appWindow->close();
  CHECK(waitUntil([&] { return !appWindow; }));
  CHECK(dalinira::webapp::WebAppQuickLauncherSettings::instance().lastActiveAppId() == installedB.id);
  browser.close();
  CHECK(waitUntil([&] { return !session->hostIsRunning(); }));
  CHECK(dalinira::webapp::WebAppQuickLauncherSettings::instance().lastActiveAppId() == installedB.id);
  EngineBackend::shutdown();
  std::cout << "PASS web app same-tab routing, new tabs, content popups, session and reopen (fake Gecko host)" << std::endl;
  return 0;
}

int runWebAppManagement(QApplication &app, BrowserProfileService &profile, GeckoSession *session,
                        const QString &base) {
  using dalinira::core::WebAppInstaller;
  using dalinira::engine::WebAppManifest;
  auto &language = dalinira::i18n::LanguageManager::instance();
  dalinira::i18n::installApplicationRetranslator();
  TabManager tabs;
  SessionStore store(base + QStringLiteral("/web-app-management-session.json"));
  BrowserServices services;
  services.profileService = &profile;
  services.tabManager = &tabs;
  services.sessionStore = &store;
  BrowserWindow browser(services);
  browser.show();
  const QUrl original(QStringLiteral("https://browser.fake.test/original"));
  CHECK(browser.addNewTab(original) >= 0);
  auto *regularView = qobject_cast<GeckoEngineView *>(browser.currentEngineView());
  CHECK(regularView && waitUntil([&] { return regularView->url() == original && !regularView->hostTabId().isEmpty(); }));

  const auto manage = [&] { browser.showSettings(SettingsPage::Category::WebApps); };
  bool selectedViaMenu = false;
  QTimer::singleShot(0, &browser, [&] {
    auto *popup = qobject_cast<QMenu *>(QApplication::activePopupWidget());
    CHECK(popup);
    const QString title = I18n::text(QStringLiteral("webapp.manage.title"));
    for (auto *action : popup->actions()) {
      if (action->text() != title) continue;
      CHECK(!action->icon().isNull());
      action->trigger();
      selectedViaMenu = true;
      break;
    }
    popup->close();
  });
  browser.showMainMenu();
  CHECK(selectedViaMenu);
  auto *settings = browser.findChild<SettingsPage *>();
  CHECK(settings);
  const auto visibleButtons = [settings](const QString &name) {
    QList<QPushButton *> matches;
    for (auto *button : settings->findChildren<QPushButton *>(name))
      if (button->isVisibleTo(settings)) matches.append(button);
    return matches;
  };
  const QString openName = QStringLiteral("settings-web-app-open");
  const QString removeName = QStringLiteral("settings-web-app-remove");
  CHECK(visibleButtons(openName).isEmpty());
  const auto empty = settings->findChild<QLabel *>(QStringLiteral("settings-site-empty"));
  CHECK(empty && empty->text() == I18n::text(QStringLiteral("webapp.manage.empty")));
  language.setLanguagePreference(QStringLiteral("fr"));
  CHECK(waitUntil([&] {
    const auto emptyLabels = settings->findChildren<QLabel *>(QStringLiteral("settings-site-empty"));
    return std::any_of(emptyLabels.cbegin(), emptyLabels.cend(), [settings](const QLabel *label) {
      return label->isVisibleTo(settings) &&
          label->text() == QStringLiteral("Vous n’avez encore installé aucune application web.");
    });
  }));
  language.setLanguagePreference(QStringLiteral("tr"));

  const QString appsPath = WebAppInstaller::defaultApplicationsDirectory();
  CHECK(appsPath.startsWith(qEnvironmentVariable("XDG_DATA_HOME") + QLatin1Char('/')));
  const WebAppInstaller installer(profile.profilePath(), appsPath, QStringLiteral("/usr/bin/dalinira-browser"));
  const QUrl start(QStringLiteral("https://youtube.fake.test/app/start"));
  const QUrl anotherStart(QStringLiteral("https://github.fake.test/app/"));
  QImage image(128, 128, QImage::Format_ARGB32);
  image.fill(Qt::red);
  const auto install = [&](const QString &name, const QUrl &url) {
    return installer.install(WebAppManifest{true, name, url, {}, url.resolved(QUrl("icon.png")), {}}, image);
  };
  const auto installed = install(QStringLiteral("Close"), start);
  CHECK(installed && installer.installedApps().size() == 1);
  manage();
  CHECK(waitUntil([&] { return visibleButtons(openName).size() == 1; }));
  const auto another = install(QStringLiteral("GitHub fixture"), anotherStart);
  CHECK(another && installer.installedApps().size() == 2);
  manage();
  CHECK(waitUntil([&] { return visibleButtons(openName).size() == 2; }));
  const auto buttonFor = [&](const QString &name, const QString &id) -> QPushButton * {
    for (auto *button : visibleButtons(name))
      if (button->parentWidget()->property("webAppId") == id) return button;
    return nullptr;
  };
  auto *open = buttonFor(openName, installed->id);
  CHECK(open && open->isEnabled());
  QStringList labels;
  for (auto *label : open->parentWidget()->findChildren<QLabel *>()) labels.append(label->text());
  CHECK(labels.contains(installed->name) &&
        labels.contains(I18n::text(QStringLiteral("webapp.manage.start_url")).arg(start.toDisplayString())) &&
        labels.contains(I18n::text(QStringLiteral("webapp.manage.origin")).arg(QStringLiteral("https://youtube.fake.test"))));
  CHECK(labels.size() == 5);  // icon, name, start address, origin and installation date
  for (const auto &locale : language.supportedLanguages()) {
    language.setLanguagePreference(locale.code);
    CHECK(waitUntil([&] { return buttonFor(openName, installed->id) && buttonFor(removeName, installed->id); }));
    open = buttonFor(openName, installed->id);
    auto *remove = buttonFor(removeName, installed->id);
    CHECK(open && remove && open->text() == I18n::text(QStringLiteral("webapp.manage.open")) &&
          remove->text() == I18n::text(QStringLiteral("common.remove")));
    auto *row = open->parentWidget();
    CHECK(row->isRightToLeft() == locale.isRtl() && !settings->isRightToLeft());
    CHECK(row->findChild<QLabel *>(QStringLiteral("settings-row-title"))->text() == QStringLiteral("Close"));
    const QString address = locale.isRtl() ? QChar(0x2066) + start.toDisplayString() + QChar(0x2069)
                                           : start.toDisplayString();
    const auto descriptions = row->findChildren<QLabel *>(QStringLiteral("settings-row-description"));
    CHECK(std::any_of(descriptions.cbegin(), descriptions.cend(), [&](const QLabel *label) {
      return label->text() == I18n::text(QStringLiteral("webapp.manage.start_url")).arg(address);
    }));
  }
  language.setLanguagePreference(QStringLiteral("tr"));
  CHECK(waitUntil([&] { return buttonFor(openName, installed->id); }));
  open = buttonFor(openName, installed->id);
  CHECK(open);

  const auto colorful = std::find_if(dalinira::theme::builtinThemes().cbegin(),
      dalinira::theme::builtinThemes().cend(), [](const auto &theme) { return theme.category == QLatin1String("colorful"); });
  CHECK(colorful != dalinira::theme::builtinThemes().cend());
  dalinira::theme::ThemeDefinition custom;
  custom.name = QStringLiteral("PWA fixture theme");
  custom.accent = QStringLiteral("#9b37da");
  const QString customId = dalinira::theme::saveCustomTheme(custom);
  CHECK(!customId.isEmpty());
  for (const QString &themeId : {QStringLiteral("default"), colorful->id, customId}) {
    CHECK(dalinira::theme::setActiveThemeId(themeId));
    for (const auto mode : {dalinira::layout::AppearanceTheme::Light, dalinira::layout::AppearanceTheme::Dark}) {
      dalinira::layout::applyApplicationTheme(&app, mode);
      dalinira::theme::applyActiveThemeToApplicationPalette(&app);
      settings->refreshAppearance();
      const auto theme = dalinira::theme::resolveActiveTheme(dalinira::layout::applicationUsesLightTheme());
      CHECK(theme.isLight == (mode == dalinira::layout::AppearanceTheme::Light) &&
            settings->styleSheet().contains(theme.accent.name()) && open->isVisibleTo(settings));
    }
  }

  browser.saveSessionNow();
  const auto saved = store.load(QStringLiteral("gecko"));
  const int tabCount = browser.tabCount();
  CHECK(std::any_of(saved.cbegin(), saved.cend(), [&](const SavedTab &tab) { return tab.url == original; }));
  const qint64 hostPid = session->hostPid();
  const auto webAppWindows = [] {
    QList<BrowserWindow *> result;
    for (auto *widget : QApplication::topLevelWidgets()) {
      auto *window = qobject_cast<BrowserWindow *>(widget);
      if (window && window->isWebAppWindow()) result.append(window);
    }
    return result;
  };
  open->click();
  CHECK(waitUntil([&] { return webAppWindows().size() == 1 && webAppWindows().front()->currentTabUrl() == start; }));
  QPointer<BrowserWindow> appWindow = webAppWindows().front();
  CHECK(!appWindow->windowIcon().isNull() && session->hostPid() == hostPid);
  appWindow->showMinimized();
  CHECK(appWindow->isMinimized());
  open->click();
  CHECK(webAppWindows() == QList<BrowserWindow *>{appWindow} && !appWindow->isMinimized());

  const auto remove = [&](bool accept) {
    auto *button = buttonFor(removeName, installed->id);
    CHECK(button);
    QTimer::singleShot(0, settings, [&, accept] {
      auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
      CHECK(dialog && dialog->text().contains(installed->name) && !dialog->iconPixmap().isNull());
      auto *cancel = dialog->defaultButton();
      CHECK(cancel && dialog->buttonRole(cancel) == QMessageBox::RejectRole && dialog->escapeButton() == cancel);
      if (!accept) {
        language.setLanguagePreference(QStringLiteral("ar"));
        CHECK(dialog->isRightToLeft() && dialog->windowTitle() == I18n::text(QStringLiteral("webapp.manage.remove_title")) &&
              dialog->text() == I18n::text(QStringLiteral("webapp.manage.remove_confirm"))
                                      .arg(QChar(0x2068) + installed->name + QChar(0x2069)) &&
              cancel->text() == I18n::text(QStringLiteral("common.cancel")));
        cancel->click();
        return;
      }
      for (auto *choice : dialog->buttons()) {
        if (dialog->buttonRole(choice) == QMessageBox::DestructiveRole) {
          choice->click();
          return;
        }
      }
      CHECK(false);
    });
    button->click();
  };
  remove(false);
  language.setLanguagePreference(QStringLiteral("tr"));
  CHECK(installer.find(installed->id) && waitUntil([&] { return visibleButtons(openName).size() == 2; }));
  remove(true);
  CHECK(!installer.find(installed->id) && installer.find(another->id));
  CHECK(waitUntil([&] { return visibleButtons(openName).size() == 1; }));
  CHECK(appWindow && appWindow->isVisible() && appWindow->currentTabUrl() == start);
  CHECK(waitUntil([&] {
    auto *view = qobject_cast<GeckoEngineView *>(appWindow->currentEngineView());
    const auto *hostView = view ? session->view(view->hostTabId()) : nullptr;
    return hostView && hostView->url() == start && !hostView->documentId().isEmpty();
  }));
  appWindow->close();
  CHECK(waitUntil([&] { return !appWindow; }));
  const auto after = store.load(QStringLiteral("gecko"));
  CHECK(browser.tabCount() == tabCount && regularView->url() == original && session->hostPid() == hostPid);
  CHECK(after.size() == saved.size());
  for (qsizetype i = 0; i < saved.size(); ++i)
    CHECK(after.at(i).url == saved.at(i).url && after.at(i).active == saved.at(i).active);
  browser.close();
  CHECK(waitUntil([&] { return !session->hostIsRunning(); }));
  EngineBackend::shutdown();
  std::cout << "PASS web app management: menu, list, themes, open/raise, cancel/remove and session (fake Gecko host)" << std::endl;
  return 0;
}

int runWebAppPrompt(BrowserProfileService &profile, GeckoSession *session, const QString &base) {
  using dalinira::core::WebAppInstaller;
  auto &language = dalinira::i18n::LanguageManager::instance();
  dalinira::i18n::installApplicationRetranslator();
  BrowserServices services;
  TabManager tabs;
  SessionStore store(base + QStringLiteral("/web-app-prompt-session.json"));
  services.profileService = &profile;
  services.tabManager = &tabs;
  services.sessionStore = &store;
  BrowserWindow browser(services);
  browser.show();
  const QUrl start("https://prompt.fake.test/app/start");
  const QUrl failure("https://prompt.fake.test/app/failure");
  const QUrl other("https://browser.fake.test/other");
  const int regularTab = browser.addNewTab(start);
  CHECK(regularTab >= 0);
  auto *action = browser.findChild<QAction *>(QStringLiteral("installAppAction"));
  const auto isAction = [&](const char *key) {
    return action && action->isVisible() && action->toolTip() == I18n::text(QString::fromLatin1(key));
  };
  const auto installState = [&] { return isAction("webapp.install_action"); };
  const auto openState = [&] { return isAction("webapp.open_action"); };
  CHECK(session->supportsWebApp() && waitUntil(installState));
  const auto installerIcon = action->icon().pixmap(16, 16).toImage();
  CHECK(!installerIcon.isNull());
  const QString appsPath = WebAppInstaller::defaultApplicationsDirectory();
  CHECK(appsPath.startsWith(qEnvironmentVariable("XDG_DATA_HOME") + QLatin1Char('/')));
  const WebAppInstaller installer(profile.profilePath(), appsPath, QStringLiteral("/usr/bin/dalinira-browser"));
  CHECK(installer.installedApps().isEmpty());
  int iconRequests = 0;
  int iconReplies = 0;
  QObject::connect(session, &GeckoSession::requestSent, &browser, [&](const QString &id) {
    if (GeckoSessionTestAccess::pending(session, id).value("type") == QLatin1String("web_app_icon")) ++iconRequests;
  });
  QObject::connect(session, &GeckoSession::eventReceived, &browser, [&](const QJsonObject &message) {
    if (message.value("command") == QLatin1String("web_app_icon")) ++iconReplies;
  });
  auto *omnibox = browser.findChild<QLineEdit *>(QStringLiteral("omnibox"));
  CHECK(omnibox);
  QToolButton *anchor = nullptr;
  for (auto *button : omnibox->findChildren<QToolButton *>())
    if (button->defaultAction() == action) anchor = button;
  CHECK(anchor && waitUntil([&] { return anchor->isVisible(); }));
  const auto prompt = [&]() -> QDialog * {
    anchor->click();
    auto *popup = qobject_cast<QDialog *>(QApplication::activePopupWidget());
    CHECK(popup && popup->objectName() == QLatin1String("webAppPopup") && !popup->isModal());
    return popup;
  };
  const auto label = [](QDialog *popup, const QString &name) {
    auto *text = popup->findChild<QLabel *>(name);
    CHECK(text && text->textFormat() == Qt::PlainText);
    return text->text();
  };
  const auto button = [](QDialog *popup, const QString &name) {
    auto *item = popup->findChild<QPushButton *>(name);
    CHECK(item);
    return item;
  };
  const auto confirm = [&](QDialog *popup) { return button(popup, QStringLiteral("webAppConfirm")); };
  const auto cancel = [&](QDialog *popup) { return button(popup, QStringLiteral("webAppCancel")); };
  QPointer<QDialog> popup = prompt();
  const QRect anchorRect(anchor->mapToGlobal(QPoint()), anchor->size());
  CHECK(anchor->screen()->availableGeometry().contains(popup->geometry()) &&
        popup->geometry().right() == anchorRect.right() && popup->geometry().top() > anchorRect.bottom());
  CHECK(label(popup, QStringLiteral("webAppTitle")) == I18n::text(QStringLiteral("webapp.install_title")) &&
        label(popup, QStringLiteral("webAppName")) == QLatin1String("Close") &&
        label(popup, QStringLiteral("webAppHost")) == start.host() &&
        label(popup, QStringLiteral("webAppHint")) == I18n::text(QStringLiteral("webapp.install_description")));
  CHECK(popup->focusWidget() == cancel(popup));
  QKeyEvent tab(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
  for (const auto &locale : language.supportedLanguages()) {
    language.setLanguagePreference(locale.code);
    CHECK(popup && popup->isVisible() && installState() && popup->isRightToLeft() == locale.isRtl());
    CHECK(!browser.isRightToLeft() && popup->windowTitle() == I18n::text(QStringLiteral("webapp.install_title")) &&
          popup->accessibleName() == popup->windowTitle());
    CHECK(label(popup, QStringLiteral("webAppHint")) == I18n::text(QStringLiteral("webapp.install_description")) &&
          label(popup, QStringLiteral("webAppName")) == QStringLiteral("Close"));
    auto *host = popup->findChild<QLabel *>(QStringLiteral("webAppHost"));
    CHECK(host && !host->isRightToLeft() && host->text() == start.host());
    if (locale.isRtl()) {
      QCoreApplication::processEvents();
      CHECK(anchor->screen()->availableGeometry().contains(popup->geometry()) && confirm(popup)->x() < cancel(popup)->x());
      QApplication::sendEvent(cancel(popup), &tab);
      CHECK(popup->focusWidget() == confirm(popup));
      cancel(popup)->setFocus();
    }
  }
  language.setLanguagePreference(QStringLiteral("tr"));
  QApplication::sendEvent(cancel(popup), &tab);
  CHECK(popup->focusWidget() == confirm(popup));
  const auto colorful = std::find_if(dalinira::theme::builtinThemes().cbegin(),
      dalinira::theme::builtinThemes().cend(), [](const auto &theme) { return theme.category == QLatin1String("colorful"); });
  CHECK(colorful != dalinira::theme::builtinThemes().cend());
  dalinira::theme::ThemeDefinition custom;
  custom.name = QStringLiteral("Prompt fixture");
  custom.accent = QStringLiteral("#9b37da");
  const QString customId = dalinira::theme::saveCustomTheme(custom);
  CHECK(!customId.isEmpty());
  for (const QString &id : {QStringLiteral("default"), colorful->id, customId}) {
    CHECK(dalinira::theme::setActiveThemeId(id));
    for (const QString &mode : {QStringLiteral("light"), QStringLiteral("dark")}) {
      BrowserWindow::applyAppearanceToAllWindows(mode);
      const auto theme = dalinira::theme::resolveActiveTheme(dalinira::layout::applicationUsesLightTheme());
      CHECK(popup && popup->isVisible() && popup->styleSheet().contains(theme.accent.name()) &&
            popup->styleSheet().contains(theme.text.name()));
    }
  }
  QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
  QApplication::sendEvent(popup, &escape);
  CHECK(waitUntil([&] { return !popup; }) && installState());
  popup = prompt();
  QMouseEvent outside(QEvent::MouseButtonPress, QPoint(-5, -5), popup->mapToGlobal(QPoint(-5, -5)),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(popup, &outside);
  CHECK(waitUntil([&] { return !popup; }));
  popup = prompt();
  cancel(popup)->click();
  CHECK(waitUntil([&] { return !popup; }) && iconRequests == 0 && installer.installedApps().isEmpty());

  popup = prompt();
  button(popup, QStringLiteral("webAppLearnMore"))->click();
  auto *settings = browser.findChild<SettingsPage *>();
  CHECK(settings && waitUntil([&] { return !popup && settings->isVisible() && !action->isVisible(); }));
  browser.switchTab(regularTab);
  CHECK(waitUntil(installState));
  // Force a failed disk write even when the browser has a fallback favicon.
  CHECK(QDir().mkpath(QFileInfo(appsPath).absolutePath()));
  QFile obstructedApplications(appsPath);
  CHECK(obstructedApplications.open(QIODevice::WriteOnly | QIODevice::NewOnly));
  obstructedApplications.close();
  browser.navigateCurrentTab(failure);
  CHECK(waitUntil([&] { return browser.currentTabUrl() == failure && installState(); }));
  popup = prompt();
  confirm(popup)->click();
  CHECK(waitUntil([&] { return iconReplies == 1; }));
  CHECK(waitUntil([&] { return popup && confirm(popup)->isEnabled(); }));
  CHECK(label(popup, QStringLiteral("webAppFeedback")) == I18n::text(QStringLiteral("webapp.install_failed")).arg(QStringLiteral("Close")) &&
        installState() && installer.installedApps().isEmpty());
  language.setLanguagePreference(QStringLiteral("ar"));
  CHECK(popup && label(popup, QStringLiteral("webAppFeedback")) ==
        I18n::text(QStringLiteral("webapp.install_failed")).arg(QChar(0x2068) + QStringLiteral("Close") + QChar(0x2069)) &&
        confirm(popup)->text() == I18n::text(QStringLiteral("common.retry")) && iconRequests == 1);
  language.setLanguagePreference(QStringLiteral("tr"));
  cancel(popup)->click();
  CHECK(waitUntil([&] { return !popup; }));
  CHECK(obstructedApplications.remove());

  browser.navigateCurrentTab(start);
  CHECK(waitUntil([&] { return browser.currentTabUrl() == start && installState(); }));
  popup = prompt();
  confirm(popup)->click();
  CHECK(!confirm(popup)->isEnabled());
  auto *progress = popup->findChild<QProgressBar *>(QStringLiteral("webAppInstallProgress"));
  CHECK(progress && progress->isVisible() && progress->minimum() == 0 && progress->maximum() == 0 &&
        !progress->isTextVisible() && label(popup, QStringLiteral("webAppTitle")) == I18n::text(QStringLiteral("webapp.installing")));
  browser.resize(browser.width() + 20, browser.height());
  CHECK(waitUntil([&] { return popup && popup->geometry().right() == anchor->mapToGlobal(anchor->rect().topRight()).x(); }));
  confirm(popup)->click();
  CHECK(waitUntil([&] { return iconRequests == 2; }));
  const int secondTab = browser.addNewTab(other);
  CHECK(secondTab >= 0);
  browser.switchTab(regularTab);
  CHECK(waitUntil([&] { return !popup && installState() && iconReplies == 2; }));
  CHECK(iconRequests == 2 && installer.installedApps().isEmpty());

  popup = prompt();
  confirm(popup)->click();
  CHECK(waitUntil([&] { return iconRequests == 3; }));
  browser.navigateCurrentTab(other);
  CHECK(waitUntil([&] { return !popup && !action->isVisible() && iconReplies == 3; }) &&
        installer.installedApps().isEmpty());
  browser.navigateCurrentTab(start);
  CHECK(waitUntil(installState));
  popup = prompt();
  confirm(popup)->click();
  language.setLanguagePreference(QStringLiteral("fr"));
  CHECK(popup && !confirm(popup)->isEnabled() && label(popup, QStringLiteral("webAppTitle")) ==
        QStringLiteral("Installation de l’application…") &&
        popup->findChild<QProgressBar *>(QStringLiteral("webAppInstallProgress"))->accessibleName() ==
        QStringLiteral("Installation de l’application…"));
  const auto success = [&] {
    return popup && popup->isVisible() && openState() &&
        label(popup, QStringLiteral("webAppTitle")) == I18n::text(QStringLiteral("webapp.install_success"));
  };
  CHECK(waitUntil(success));
  const auto installed = installer.installedApps();
  CHECK(installed.size() == 1 && iconRequests == 4 && action->icon().pixmap(16, 16).toImage() != installerIcon);
  CHECK(label(popup, QStringLiteral("webAppTitle")) == QStringLiteral("Installation réussie"));
  language.setLanguagePreference(QStringLiteral("ar"));
  CHECK(success() && popup->isRightToLeft() && label(popup, QStringLiteral("webAppName")) == QStringLiteral("Close") &&
        installer.find(installed.first().id)->name == QStringLiteral("Close") && iconRequests == 4);
  CHECK(cancel(popup)->text() == I18n::text(QStringLiteral("common.close")) &&
        confirm(popup)->text() == I18n::text(QStringLiteral("webapp.open_tab_in_app")));
  cancel(popup)->click();
  language.setLanguagePreference(QStringLiteral("tr"));
  CHECK(waitUntil([&] { return !popup; }) && openState() && browser.currentTabUrl() == start);

  const auto appWindows = [] {
    QList<BrowserWindow *> windows;
    for (auto *widget : QApplication::topLevelWidgets())
      if (auto *window = qobject_cast<BrowserWindow *>(widget); window && window->isWebAppWindow())
        windows.append(window);
    return windows;
  };
  const auto hostPid = session->hostPid();
  const int tabCount = browser.tabCount();
  const auto sourceTabId = browser.tabInfo(regularTab).id;
  const auto remainingTabId = browser.tabInfo(secondTab).id;
  popup = prompt();
  CHECK(label(popup, QStringLiteral("webAppTitle")) == I18n::text(QStringLiteral("webapp.open_title")) &&
        !popup->findChild<QPushButton *>(QStringLiteral("webAppLearnMore")));
  language.setLanguagePreference(QStringLiteral("en"));
  CHECK(popup && openState() && popup->windowTitle() == QStringLiteral("Open with") &&
        confirm(popup)->text() == QStringLiteral("Open"));
  language.setLanguagePreference(QStringLiteral("tr"));
  confirm(popup)->click();
  CHECK(waitUntil([&] {
    return !popup && appWindows().size() == 1 && appWindows().first()->currentTabUrl() == start &&
        browser.findIndexByTabId(sourceTabId) < 0;
  }));
  CHECK(browser.tabCount() == tabCount - 1 && session->hostPid() == hostPid);
  QPointer<BrowserWindow> appWindow = appWindows().first();
  const int remainingIndex = browser.findIndexByTabId(remainingTabId);
  CHECK(remainingIndex >= 0);
  browser.switchTab(remainingIndex);
  browser.navigateCurrentTab(start);
  CHECK(waitUntil([&] { return browser.currentTabUrl() == start && openState(); }));
  appWindow->showMinimized();
  popup = prompt();
  confirm(popup)->click();
  CHECK(waitUntil([&] { return !popup && appWindows() == QList<BrowserWindow *>{appWindow} && !appWindow->isMinimized(); }));
  CHECK(browser.tabCount() == tabCount - 1 && browser.findIndexByTabId(remainingTabId) >= 0);
  browser.saveSessionNow();
  const auto saved = store.load(QStringLiteral("gecko"));
  CHECK(!saved.isEmpty());
  appWindow->close();
  CHECK(waitUntil([&] { return !appWindow; }));
  CHECK(session->hostPid() == hostPid && browser.tabCount() == tabCount - 1 &&
        browser.findIndexByTabId(remainingTabId) >= 0);
  const auto after = store.load(QStringLiteral("gecko"));
  CHECK(saved.size() == after.size());
  for (qsizetype i = 0; i < saved.size(); ++i)
    CHECK(saved[i].url == after[i].url && saved[i].active == after[i].active);

  // Keep a second browser tab for the remaining multi-tab reopen scenarios.
  CHECK(browser.addNewTab(other) >= 0);
  CHECK(browser.tabCount() == tabCount);
  browser.switchTab(browser.findIndexByTabId(remainingTabId));
  BrowserWindow removalWindow(services);
  removalWindow.show();
  removalWindow.showSettings(SettingsPage::Category::WebApps);
  auto *remove = removalWindow.findChild<QPushButton *>(QStringLiteral("settings-web-app-remove"));
  CHECK(remove && openState());
  QTimer::singleShot(0, &removalWindow, [] {
    auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
    CHECK(dialog);
    for (auto *choice : dialog->buttons())
      if (dialog->buttonRole(choice) == QMessageBox::DestructiveRole) return choice->click();
    CHECK(false);
  });
  remove->click();
  CHECK(waitUntil(installState) && installer.installedApps().isEmpty());
  // The synthetic host has a shared display without multi-window shutdown.
  // Keep both browser windows alive while exercising subsequent app opens.

  const QUrl failedReopen("https://prompt.fake.test/app/reopen-fails");
  browser.navigateCurrentTab(failedReopen);
  CHECK(waitUntil([&] { return browser.currentTabUrl() == failedReopen && installState(); }));
  popup = prompt();
  confirm(popup)->click();
  CHECK(waitUntil(success));
  QPointer<EngineView> failedSource = browser.currentEngineView();
  bool failedLoadReported = false;
  QObject::connect(session, &GeckoSession::eventReceived, &browser, [&](const QJsonObject &message) {
    if (message.value("type") == QLatin1String("progress") && message.value("phase") == QLatin1String("stop") &&
        message.value("status") == QLatin1String("0x80004005")) failedLoadReported = true;
  });
  CHECK(confirm(popup)->isEnabled());
  confirm(popup)->click();
  CHECK(waitUntil([&] { return !popup; }));
  CHECK(waitUntil([&] { return appWindows().size() == 1 && appWindows().first()->currentTabUrl() == failedReopen; }));
  CHECK(waitUntil([&] { return failedLoadReported; }));
  appWindow = appWindows().first();
  appWindow->close();
  CHECK(waitUntil([&] { return !appWindow; }) && failedSource && browser.currentEngineView() == failedSource &&
        browser.currentTabUrl() == failedReopen && browser.tabCount() == tabCount);
  const auto failedInstall = installer.installedApps();
  CHECK(failedInstall.size() == 1 && installer.uninstall(failedInstall.first()));
  const QUrl watch("https://prompt.fake.test/app/watch?video=42");
  browser.navigateCurrentTab(watch);
  CHECK(waitUntil([&] { return browser.currentTabUrl() == watch && installState(); }));
  popup = prompt();
  confirm(popup)->click();
  CHECK(waitUntil(success));
  confirm(popup)->click();
  CHECK(waitUntil([&] { return !failedSource && appWindows().size() == 1 && appWindows().first()->currentTabUrl() == watch; }));
  CHECK(browser.isVisible() && browser.tabCount() == tabCount - 1 && session->hostPid() == hostPid);
  appWindow = appWindows().first();
  appWindow->close();
  CHECK(waitUntil([&] { return !appWindow; }));
  const auto watchInstall = installer.installedApps();
  CHECK(watchInstall.size() == 1 && installer.uninstall(watchInstall.first()));
  BrowserWindow lastTabWindow(services);
  lastTabWindow.show();
  CHECK(lastTabWindow.addNewTab(watch) == 0);
  auto *lastAction = lastTabWindow.findChild<QAction *>(QStringLiteral("installAppAction"));
  CHECK(waitUntil([&] { return lastAction && lastAction->isVisible(); }));
  lastAction->trigger();
  popup = qobject_cast<QDialog *>(QApplication::activePopupWidget());
  CHECK(popup);
  confirm(popup)->click();
  CHECK(waitUntil([&] { return popup && lastAction->toolTip() == I18n::text(QStringLiteral("webapp.open_action")) &&
      label(popup, QStringLiteral("webAppTitle")) == I18n::text(QStringLiteral("webapp.install_success")); }));
  QPointer<EngineView> lastSource = lastTabWindow.currentEngineView();
  confirm(popup)->click();
  CHECK(waitUntil([&] { return !lastSource && appWindows().size() == 1; }) &&
        lastTabWindow.isVisible() && lastTabWindow.tabCount() == 1 && lastTabWindow.currentTabUrl() != watch);
  appWindow = appWindows().first();
  appWindow->close();
  CHECK(waitUntil([&] { return !appWindow; }));
  lastTabWindow.close();
  removalWindow.close();
  browser.close();
  CHECK(waitUntil([&] { return !session->hostIsRunning(); }));
  EngineBackend::shutdown();
  std::cout << "PASS web app prompt, progress, verified installation, safe reopen, source retention and removal (fake host)"
            << std::endl;
  return 0;
}

int runUboHandoff(QApplication &app, GeckoBackend *gecko, GeckoSession *session,
                  BrowserProfileService &profileService, const QString &base) {
  std::cout << "=== uBlock Origin and independent site protection ===" << std::endl;
  auto *siteProtection = profileService.siteProtection();
  CHECK(siteProtection);
  siteProtection->settings()->setProtectionEnabled(true);

  const QString adultHost = QStringLiteral("adult-handoff.fake.test");
  dalinira::core::AdultContentProtectionService::instance().addDomain(
      adultHost);
  CHECK(dalinira::core::AdultContentProtectionService::instance().isBlockedHost(
      adultHost));
  profileService.setAdultContentProtectionEnabled(true);

  QList<QJsonObject> sentMessages;
  QObject::connect(
      session, &GeckoSession::requestSent, &app, [&](const QString &id) {
        sentMessages.append(GeckoSessionTestAccess::pending(session, id));
      });

  TabManager tabManager(&app);
  tabManager.performanceManager()->setPolicyMode(
      dalinira::PerformancePolicyMode::Off);
  SessionStore sessionStore(base + QStringLiteral("/ubo-handoff-session.json"));
  BrowserServices services;
  services.profileService = &profileService;
  services.tabManager = &tabManager;
  services.sessionStore = &sessionStore;
  auto window = std::make_unique<BrowserWindow>(services);
  window->show();
  window->addNewTab(QUrl(QStringLiteral("about:blank")));
  CHECK(waitUntil(
      [&] {
        auto *view =
            qobject_cast<GeckoEngineView *>(window->currentEngineView());
        return view && !view->hostTabId().isEmpty();
      },
      15000));

  // 1. Bundled Mozilla-signed uBlock Origin starts active automatically.
  CHECK(waitUntil([&] { return gecko->session()->extensionRegistry()->isEnabled(QStringLiteral("uBlock0@raymondhill.net")); }, 45000));
  auto *button =
      window->findChild<QToolButton *>(QStringLiteral("extensionActionButton"));
  CHECK(button &&
        waitUntil([&] { return button->isVisible() && button->isEnabled(); },
                  15000));
  auto *view = qobject_cast<GeckoEngineView *>(window->currentEngineView());
  CHECK(view);
  const QString tabId = view->hostTabId();


  const auto askNetwork = [&](const QString &id, const QString &url,
                              const QString &firstParty,
                              const QString &destination) -> QJsonObject {
    const int mark = sentMessages.size();
    GeckoSessionTestAccess::receive(session, session->generation(),
                                    {{"type", "network-request"},
                                     {"tabId", tabId},
                                     {"networkId", id},
                                     {"url", url},
                                     {"firstPartyUrl", firstParty},
                                     {"destination", destination},
                                     {"method", "GET"}});
    QJsonObject reply;
    CHECK(waitUntil(
        [&] {
          for (int i = mark; i < sentMessages.size(); ++i) {
            if (sentMessages[i].value("type") ==
                    QLatin1String("network_response") &&
                sentMessages[i].value("networkId") == id) {
              reply = sentMessages[i];
              return true;
            }
          }
          return false;
        },
        5000));
    return reply;
  };
  const auto askWorker = [&](const QString &id, const QString &url,
                             const QString &firstParty) -> QJsonObject {
    const int mark = sentMessages.size();
    GeckoSessionTestAccess::receive(session, session->generation(),
                                    {{"type", "worker-network-request"},
                                     {"networkId", id},
                                     {"url", url},
                                     {"firstPartyUrl", firstParty},
                                     {"destination", "script"},
                                     {"method", "GET"}});
    QJsonObject reply;
    CHECK(waitUntil(
        [&] {
          for (int i = mark; i < sentMessages.size(); ++i) {
            if (sentMessages[i].value("type") ==
                    QLatin1String("worker_network_response") &&
                sentMessages[i].value("networkId") == id) {
              reply = sentMessages[i];
              return true;
            }
          }
          return false;
        },
        5000));
    return reply;
  };
  CHECK(askNetwork(QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa1"),
                   QStringLiteral("https://ad-handoff.test/script.js"),
                   QStringLiteral("https://handoff.test/"),
                   QStringLiteral("script"))
            .value("action") == QLatin1String("allow"));
  CHECK(askWorker(QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa2"),
                  QStringLiteral("https://ad-handoff.test/worker.js"),
                  QStringLiteral("https://handoff.test/"))
            .value("action") == QLatin1String("allow"));
  CHECK(askNetwork(QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa3"),
                   QStringLiteral("https://") + adultHost + QStringLiteral("/"),
                   QStringLiteral("https://") + adultHost + QStringLiteral("/"),
                   QStringLiteral("document"))
            .value("action") == QLatin1String("block"));
  CHECK(askNetwork(
            QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa4"),
            QStringLiteral("https://") + adultHost + QStringLiteral("/embed"),
            QStringLiteral("https://handoff.test/"), QStringLiteral("iframe"))
            .value("action") == QLatin1String("block"));

  // Privacy controls remain active and configurable while uBO is active.
  SiteProtectionPolicy privacySite =
      siteProtection->settings()->sitePolicy(QStringLiteral("privacy-handoff.test"));
  privacySite.blockFingerprinting = true;
  privacySite.blockScripts = true;
  const int privacyMark = sentMessages.size();
  siteProtection->settings()->setSitePolicy(QStringLiteral("privacy-handoff.test"),
                                     privacySite);
  CHECK(waitUntil(
      [&] {
        for (int i = privacyMark; i < sentMessages.size(); ++i) {
          if (sentMessages[i].value("type") ==
              QLatin1String("set_privacy_policy")) {
            const auto strict = sentMessages[i].value("strictSites").toArray();
            const auto scripts =
                sentMessages[i].value("scriptBlockSites").toArray();
            if (strict.contains(QStringLiteral("privacy-handoff.test")) &&
                scripts.contains(QStringLiteral("privacy-handoff.test")))
              return true;
          }
        }
        return false;
      },
      5000));
  CHECK(siteProtection->settings()->protectionEnabled());
  std::cout << "PASS adult content and per-site privacy controls with uBO active." << std::endl;

  auto *disableReq = session->submit(
      QStringLiteral("test_ubo_ui"),
      {{QStringLiteral("operation"), QStringLiteral("disable")}});
  CHECK(disableReq &&
        waitUntil([&] { return disableReq->isFinished(); }, 15000) &&
        disableReq->status() == QLatin1String("completed"));
  CHECK(waitUntil([&] { return !gecko->session()->extensionRegistry()->isEnabled(QStringLiteral("uBlock0@raymondhill.net")); }, 10000));
  CHECK(askNetwork(QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa5"),
                   QStringLiteral("https://ad-handoff.test/script.js"),
                   QStringLiteral("https://handoff.test/"),
                   QStringLiteral("script"))
            .value("action") == QLatin1String("allow"));
  CHECK(askWorker(QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa6"),
                  QStringLiteral("https://ad-handoff.test/worker.js"),
                  QStringLiteral("https://handoff.test/"))
            .value("action") == QLatin1String("allow"));
  CHECK(askNetwork(QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa7"),
                   QStringLiteral("https://") + adultHost + QStringLiteral("/"),
                   QStringLiteral("https://") + adultHost + QStringLiteral("/"),
                   QStringLiteral("document"))
            .value("action") == QLatin1String("block"));
  CHECK(siteProtection->settings()->sitePolicy(QStringLiteral("privacy-handoff.test")).blockScripts);
  std::cout << "PASS no native ad decision when uBO is disabled." << std::endl;

  bool decided = false;
  gecko->requestShutdown(window.get(), [&](bool) { decided = true; });
  CHECK(waitUntil([&] { return decided; }, 10000));
  CHECK(gecko->shutdownHost(10000));
  window->close();
  window.reset();
  EngineBackend::shutdown();
  std::cout << "=== UBO HANDOFF TEST PASSED ===" << std::endl;
  return 0;
}

#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
int runWaylandStartup(
    QApplication &app, GeckoBackend *gecko, GeckoSession *session,
    BrowserProfileService &profileService,
    const std::shared_ptr<dalinira::engine::wayland::GeckoWaylandHostConnection>
        &transport,
    const QString &base) {
  std::cout << "=== WAYLAND STARTUP (real BrowserWindow + "
               "SoftwareWaylandPrototype + restoreSession + static page + resize + background tabs) ==="
            << std::endl;
  // Local 100% static HTTP server (no JS timers, no animations).
  QTcpServer staticServer;
  CHECK(staticServer.listen(QHostAddress::LocalHost, 0));
  QObject::connect(&staticServer, &QTcpServer::newConnection, &app, [&] {
    while (auto *sock = staticServer.nextPendingConnection()) {
      QObject::connect(sock, &QTcpSocket::readyRead, sock, [sock] {
        const QByteArray req = sock->readAll();
        const QByteArray body = req.contains("GET /page2 ")
            ? QByteArray("<!doctype html><html><head><title>Static2</title></head><body style='background:#123456'>Static Page 2</body></html>")
            : QByteArray("<!doctype html><html><head><title>Static1</title></head><body style='background:#224466'>Static Page 1</body></html>");
        sock->write("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " +
                    QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
        sock->disconnectFromHost();
      });
      QObject::connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
    }
  });
  const QUrl staticUrl1(QStringLiteral("http://127.0.0.1:%1/page1").arg(staticServer.serverPort()));
  const QUrl staticUrl2(QStringLiteral("http://127.0.0.1:%1/page2").arg(staticServer.serverPort()));

  TabManager tabManager;
  SessionStore sessionStore(base +
                            QStringLiteral("/wayland-startup-session.json"));
  BrowserServices services;
  services.profileService = &profileService;
  services.tabManager = &tabManager;
  services.sessionStore = &sessionStore;

  auto window = std::make_unique<BrowserWindow>(services);
  window->resize(1200, 760);
  // Restore a 2-tab session (1 active + 1 background) — triggers background
  // create_tab(activate=false) and background load_url right after startup.
  QVector<SavedTab> saved(2);
  saved[0].url = QUrl(QStringLiteral("dalinira://newtab"));
  saved[0].active = true;
  saved[1].url = staticUrl2;
  saved[1].active = false;
  window->restoreSession(saved);
  window->show();
  window->activateWindow();

  auto *view = qobject_cast<GeckoEngineView *>(window->currentEngineView());
  CHECK(view);
  auto *surface = gecko->surfaceFor(view);
  CHECK(surface);
  auto printDiag = [&](const char *label) {
    std::cout
        << "DIAG " << label
        << " viewUrl=" << view->url().toString().toStdString() << " docId="
        << (session->view(view->hostTabId())
                ? session->view(view->hostTabId())->documentId().toStdString()
                : "")
        << " loading="
        << (session->view(view->hostTabId())
                ? session->view(view->hostTabId())->isLoading()
                : false)
        << " surface="
        << QJsonDocument(surface->inspect())
               .toJson(QJsonDocument::Compact)
               .toStdString()
        << " comp="
        << QJsonDocument(transport->compositor()->counters())
               .toJson(QJsonDocument::Compact)
               .toStdString()
        << std::endl;
  };

  QElapsedTimer watch;
  watch.start();
  bool failed = false;
  while (watch.elapsed() < 18000) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    QThread::msleep(50);
    const QJsonObject st = surface->inspect();
    if (st.value("displayShowFailed").toBool() || st.value("stale").toBool()) {
      printDiag("FAILED");
      failed = true;
      break;
    }
    if (st.value("gate").toString() == QLatin1String("open") &&
        !st.value("awaitingContentReady").toBool() &&
        st.value("framesPresented").toInt() >= 1 &&
        view->url().toString().startsWith(QLatin1String("dalinira://newtab")) &&
        watch.elapsed() > 2500) {
      break;
    }
  }
  printDiag("AFTER_RESTORE_NEWTAB");
  CHECK(!failed);
  CHECK(!surface->inspect().value("displayShowFailed").toBool());
  CHECK(!surface->inspect().value("awaitingContentReady").toBool());
  CHECK(surface->inspect().value("gate").toString() == QLatin1String("open"));

  // Navigate to a 100% static HTTP page (no JS timers, no animations).
  view->load(staticUrl1);
  const bool static1Ok = waitUntil([&] {
    const auto st = surface->inspect();
    return !st.value("displayShowFailed").toBool() && !st.value("stale").toBool() &&
           !st.value("awaitingContentReady").toBool() &&
           view->title() == QLatin1String("Static1");
  }, 16000);
  if (!static1Ok) {
    std::cout << "STATIC1_TITLE=" << view->title().toStdString() << std::endl;
    printDiag("STATIC1_TIMEOUT");
  }
  CHECK(static1Ok);
  // Background tab create + close + idempotent activate_tab + no-history back
  // must NEVER arm a stranded empty-document fence on the active static page.
  auto *bgCreate = session->submit(QStringLiteral("create_tab"),
                                   {{QStringLiteral("url"), staticUrl2.toString()},
                                    {QStringLiteral("activate"), false},
                                    {QStringLiteral("windowId"), session->primaryWindowId()}});
  CHECK(bgCreate && waitUntil([&] { return bgCreate->isFinished(); }, 5000));
  const QString bgTabId = bgCreate->result().value(QStringLiteral("tabId")).toString();
  CHECK(!bgTabId.isEmpty());
  CHECK(!surface->inspect().value("awaitingContentReady").toBool());
  auto *noopActivate = session->submit(QStringLiteral("activate_tab"),
                                       {{QStringLiteral("tabId"), view->hostTabId()}});
  CHECK(noopActivate && waitUntil([&] { return noopActivate->isFinished(); }, 5000));
  CHECK(!surface->inspect().value("awaitingContentReady").toBool());
  auto *bgClose = session->submit(QStringLiteral("close_tab"),
                                  {{QStringLiteral("tabId"), bgTabId},
                                   {QStringLiteral("documentId"), session->view(bgTabId)->documentId()}});
  CHECK(bgClose && waitUntil([&] { return bgClose->isFinished(); }, 5000));
  CHECK(!surface->inspect().value("awaitingContentReady").toBool());
  std::cout << "PASS Wayland static page: background create/close and idempotent activate_tab do not strand fence" << std::endl;

  // Now simulate a desktop window resize on the 100% static page (5s resize fence).
  window->resize(1340, 820);
  QElapsedTimer resizeWatch;
  resizeWatch.start();
  while (resizeWatch.elapsed() < 8000) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    QThread::msleep(50);
    const QJsonObject st = surface->inspect();
    if (st.value("displayShowFailed").toBool() || st.value("stale").toBool()) {
      printDiag("RESIZE_FAILED");
      failed = true;
      break;
    }
    if (!st.value("awaitingContentReady").toBool() &&
        resizeWatch.elapsed() > 1500)
      break;
  }
  printDiag("AFTER_RESIZE");
  CHECK(!failed);
  CHECK(!surface->inspect().value("displayShowFailed").toBool());
  CHECK(!surface->inspect().value("awaitingContentReady").toBool());

  // Switch to the restored 2nd static tab and verify the real tab-switch fence lifts.
  window->switchTab(1);
  CHECK(waitUntil([&] {
    const auto st = surface->inspect();
    auto *cur = qobject_cast<GeckoEngineView *>(window->currentEngineView());
    return !st.value("displayShowFailed").toBool() && !st.value("stale").toBool() &&
           !st.value("awaitingContentReady").toBool() &&
           cur && cur->title() == QLatin1String("Static2");
  }, 10000));
  std::cout << "PASS Wayland tab switch to static page certified cleanly" << std::endl;

  bool decided = false;
  gecko->requestShutdown(window.get(), [&](bool) { decided = true; });
  CHECK(waitUntil([&] { return decided; }, 10000));
  CHECK(gecko->shutdownHost(10000));
  window->close();
  window.reset();
  EngineBackend::shutdown();
  std::cout << "=== WAYLAND STARTUP TEST PASSED ===" << std::endl;
  return 0;
}
#endif

int main(int argc, char *argv[]) {
  if (argc > 1 &&
      (QString::fromLocal8Bit(argv[1]).startsWith(
           QLatin1String("--picker-socks-")) ||
       QString::fromLocal8Bit(argv[1]) ==
           QLatin1String("--gecko-newtab-parity") ||
       QString::fromLocal8Bit(argv[1]) ==
           QLatin1String("--gecko-newtab-load") ||
       QString::fromLocal8Bit(argv[1]) ==
           QLatin1String("--gecko-context-menu") ||
       QString::fromLocal8Bit(argv[1]) ==
           QLatin1String("--gecko-page-operations") ||
       QString::fromLocal8Bit(argv[1]) ==
           QLatin1String("--gecko-translation-data") ||
       QString::fromLocal8Bit(argv[1]) ==
           QLatin1String("--gecko-audio-probe") ||
       QString::fromLocal8Bit(argv[1]) ==
           QLatin1String("--gecko-audio-operations") ||
       QString::fromLocal8Bit(argv[1]) == QLatin1String("--gecko-audio-live") ||
       QString::fromLocal8Bit(argv[1]) ==
           QLatin1String("--gecko-cookie-banners") ||
       QString::fromLocal8Bit(argv[1]) ==
           QLatin1String("--gecko-network-resilience") ||
       QString::fromLocal8Bit(argv[1]) == QLatin1String("--gecko-page-tools") ||
       QString::fromLocal8Bit(argv[1]) == QLatin1String("--gecko-navigation") ||
       QString::fromLocal8Bit(argv[1]) ==
           QLatin1String("--gecko-navigation-x11") ||
       QString::fromLocal8Bit(argv[1]) ==
           QLatin1String("--gecko-page-tools-x11") ||
       QString::fromLocal8Bit(argv[1]) ==
           QLatin1String("--gecko-private-windows") ||
       QString::fromLocal8Bit(argv[1]) ==
           QLatin1String("--gecko-translation-production") ||
       QString::fromLocal8Bit(argv[1]) == QLatin1String("--gecko-lifecycle") ||
       QString::fromLocal8Bit(argv[1]) ==
           QLatin1String("--gecko-lifecycle-races") ||
       QString::fromLocal8Bit(argv[1]) ==
           QLatin1String("--gecko-lifecycle-production") ||
       QString::fromLocal8Bit(argv[1]) ==
           QLatin1String("--gecko-context-menu-x11") ||
       QString::fromLocal8Bit(argv[1]) ==
           QLatin1String("--gecko-standard-fonts") ||
       QString::fromLocal8Bit(argv[1]) ==
           QLatin1String("--gecko-privacy-reset")))
    return runPickerSocksFixtureTool(argc, argv);
  if (argc > 1 && QString::fromLocal8Bit(argv[1]) ==
                      QLatin1String("--gecko-settings-offscreen-check"))
    return runGeckoSettingsOffscreenCheck(argc, argv);
  const bool startupCancellation =
      argc > 1 && QString::fromLocal8Bit(argv[1]) ==
                      QLatin1String("--startup-cancellation");
  const bool firstPresentation =
      argc > 1 && QString::fromLocal8Bit(argv[1]) ==
                      QLatin1String("--first-presentation-x11");
  const bool guiNewTab =
      firstPresentation || (argc > 1 && QString::fromLocal8Bit(argv[1]) ==
                                            QLatin1String("--newtab-x11"));
  const bool guiCore = argc > 1 && QString::fromLocal8Bit(argv[1]) ==
                                       QLatin1String("--core-x11");
  const bool gui = guiNewTab || guiCore;
  if (gui && qEnvironmentVariable("DALINIRA_GUI_TESTS") != QLatin1String("1"))
    return 77;
  if (!guiNewTab && argc > 1 &&
      QString::fromLocal8Bit(argv[1]) == QLatin1String("--real-newtab") &&
      qEnvironmentVariable("DALINIRA_GECKO_HOST_TESTS") != QLatin1String("1"))
    return 77;
  const bool realMultiWindow =
      argc > 1 &&
      QString::fromLocal8Bit(argv[1]) == QLatin1String("--real-multiwindow");
  const bool realTransfer = argc > 1 && QString::fromLocal8Bit(argv[1]) ==
                                            QLatin1String("--real-transfer");
  const bool realDrag = argc > 1 && QString::fromLocal8Bit(argv[1]) ==
                                        QLatin1String("--real-drag");
  const bool focusHandoff = argc > 1 && QString::fromLocal8Bit(argv[1]) ==
                                            QLatin1String("--focus-handoff");
  const bool uboHandoff = argc > 1 && QString::fromLocal8Bit(argv[1]) ==
                                          QLatin1String("--ubo-handoff");
  const bool waylandStartup =
      argc > 1 &&
      QString::fromLocal8Bit(argv[1]) == QLatin1String("--wayland-startup");
  const bool lifecycle =
      argc > 1 && QString::fromLocal8Bit(argv[1]) ==
                      QLatin1String("--lifecycle-characterization");
  // --adult-content uses the same isolated private host copy (variant "adult").
  const bool adultContent = argc > 1 && QString::fromLocal8Bit(argv[1]) ==
                                            QLatin1String("--adult-content");
  const bool proxyContainment =
      adultContent || (argc > 2 && QString::fromLocal8Bit(argv[1]) ==
                                       QLatin1String("--proxy-containment"));
  const QString proxyVariant = adultContent ? QStringLiteral("adult")
                               : proxyContainment
                                   ? QString::fromLocal8Bit(argv[2])
                                   : QString();
  const bool realCore = guiCore ||
                        realMultiWindow || realTransfer || realDrag ||
                        (argc > 1 && QString::fromLocal8Bit(argv[1]) ==
                                         QLatin1String("--real-core"));
  if ((realCore || lifecycle || proxyContainment || uboHandoff ||
       waylandStartup) &&
      !gui &&
      qEnvironmentVariable("DALINIRA_GECKO_HOST_TESTS") != QLatin1String("1"))
    return 77;
  const bool mediaCardWindow = argc > 1 && QString::fromLocal8Bit(argv[1]) == QLatin1String("--media-card-window");
  const bool playerBarsWindow = mediaCardWindow || argc > 1 && QString::fromLocal8Bit(argv[1]) == QLatin1String("--player-bars-window");
  if (playerBarsWindow && qEnvironmentVariable("DALINIRA_GUI_TESTS") != QLatin1String("1")) return 77;
  if (!gui)
    qputenv("QT_QPA_PLATFORM", playerBarsWindow ? "wayland" : "offscreen");
  // As main.cpp: only the selected engine runs in the process.
  EngineBackend::setSelectedEngineType(EngineType::Gecko);
  QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
  QApplication app(argc, argv);
  const bool webAppNavigation = !gui && app.arguments().contains(QStringLiteral("--web-app-navigation"));
  const bool containersMode = !gui && app.arguments().contains(QStringLiteral("--containers"));
  const bool mediaPlayerMode = !gui && app.arguments().contains(QStringLiteral("--media-player"));
  const bool playbackMode = !gui && app.arguments().contains(QStringLiteral("--local-media-playback"));
  const bool layoutMode = !gui && app.arguments().contains(QStringLiteral("--customize-layout"));
  const bool playerListMode = !gui && app.arguments().contains(QStringLiteral("--player-list"));
  const bool mediaCardMode = !gui && (mediaCardWindow || app.arguments().contains(QStringLiteral("--media-card")));
  const bool playerBarsMode = playerListMode || mediaCardMode || !gui && (playerBarsWindow || app.arguments().contains(QStringLiteral("--player-bars")));
  if ((playbackMode || layoutMode || playerBarsMode) && GeckoRuntime::developmentPaths().greDirectory.isEmpty()) return 77;
  const bool linkClicksMode = !gui && app.arguments().contains(QStringLiteral("--link-clicks"));
  const bool workspacesMode = !gui && app.arguments().contains(QStringLiteral("--workspaces"));
  const bool workspacesGridMode = !gui && app.arguments().contains(QStringLiteral("--workspaces-grid"));
  const bool workspacesShotsMode = !gui && app.arguments().contains(QStringLiteral("--workspaces-screenshots"));
  const bool tilingMode = !gui && app.arguments().mid(1) == QStringList{QStringLiteral("--tiling")};
  const bool simpleNotesMode = !gui && app.arguments().mid(1) == QStringList{QStringLiteral("--simple-notes")};
  const bool tilingUiMode = !gui && app.arguments().mid(1) == QStringList{QStringLiteral("--tiling-ui")};
  const bool closeAfterPageGone = !gui && app.arguments().mid(1) == QStringList{QStringLiteral("--close-after-page-gone")};
  const bool printRequestMode = !gui && app.arguments().mid(1) == QStringList{QStringLiteral("--print-request")};
  const bool webAppManagement = !gui && app.arguments().mid(1) == QStringList{QStringLiteral("--web-app-management")};
  const bool webAppPrompt = !gui && app.arguments().mid(1) == QStringList{QStringLiteral("--web-app-prompt")};
  if (firstPresentation)
    CHECK(qgetenv("DALINIRA_SEALED_FIRST_PRESENTATION") == "1" &&
          !QFileInfo::exists(QStringLiteral("/dev/dri")));
  if (gui)
    CHECK(QGuiApplication::platformName() == QLatin1String("xcb"));
  QTemporaryDir root(QDir::tempPath() + QStringLiteral("/gc-XXXXXX"));
  CHECK(root.isValid());
  const QString base = QFileInfo(root.path()).canonicalFilePath();
  QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope,
                     base + QStringLiteral("/settings"));
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                     base + QStringLiteral("/settings"));
  app.setOrganizationName(QStringLiteral("DaliNiraTest"));
  app.setApplicationName(QStringLiteral("GeckoBrowserWindowTest"));
  const bool containedSecurity =
      app.arguments().contains(QStringLiteral("--security-fixture")) &&
      (qgetenv("DALINIRA_PICKER_CONTAINMENT") == "landlock" ||
       qgetenv("DALINIRA_PICKER_CONTAINMENT") == "namespaces");
  // This test deliberately kills its verified host parent. Keep orphaned
  // descendants owned by this worker, rather than escaping to its supervisor.
  if (containedSecurity)
    CHECK(::prctl(PR_SET_CHILD_SUBREAPER, 1, 0, 0, 0) == 0);
  const QString dataDir = base + QStringLiteral("/data");
  CHECK(QDir().mkpath(dataDir));
  CHECK(QDir().mkpath(base + QStringLiteral("/ipc")) &&
        ::chmod(QFile::encodeName(base + QStringLiteral("/ipc")).constData(),
                0700) == 0);
  std::cout << (gui ? "=== GECKO NATIVE BROWSERWINDOW VALIDATION (real X11 "
                      "display, real Gecko) ==="
                    : "=== GECKO IN BROWSERWINDOW (off screen) ===")
            << std::endl;

  // --real-core: DaliNira's real download manager, policy and preferences.
  const QString downloadDir = base + QStringLiteral("/downloads");
  BrowserPolicy policy;
  if (realCore) {
    CHECK(QDir().mkpath(downloadDir));
    QSettings preferences(dataDir + QStringLiteral("/browser-preferences.ini"),
                          QSettings::IniFormat);
    preferences.setValue(QStringLiteral("downloads/askLocation"), false);
    preferences.setValue(QStringLiteral("downloads/directory"), downloadDir);
    preferences.sync();
    QString policyError;
    policy = BrowserPolicy::load(
        qEnvironmentVariable("DALINIRA_TEST_BROWSER_POLICY",
                             QStringLiteral(DALINIRA_BROWSER_POLICY_PATH)),
        &policyError);
    CHECK(policy.allowsDownloadPrompt());
  }
  BrowserProfileService profileService(dataDir, realCore ? &policy : nullptr,
                                       &app);
  // There the player comes from an ordinary address, which may not start sound.
  if (playerBarsMode) profileService.setAutoplayPolicy(QStringLiteral("allow"));
  EngineStorageManager storage(dataDir);
  GeckoBackend::Config config;
  const bool realNewTab =
      guiNewTab || app.arguments().contains(QStringLiteral("--real-newtab"));
  if (realCore && (!gui || guiCore)) {
    // A private copy of the built host package, plus one test-only default:
    // fake media devices, so a camera request reaches the host's own denial
    // instead of failing for want of a device. The real package is unchanged.
    const QString source = qEnvironmentVariable(
                      "DALINIRA_GECKO_HOST_APP",
                      QStringLiteral(DALINIRA_GECKO_HOST_APP_DIR)),
                  copy = base + QStringLiteral("/host-app");
    for (QDirIterator it(source, QDir::Files, QDirIterator::Subdirectories);
         it.hasNext();) {
      const QString file = it.next(), target = copy + file.mid(source.size());
      CHECK(QDir().mkpath(QFileInfo(target).path()) &&
            QFile::copy(file, target));
    }
    QFile prefs(copy +
                QStringLiteral("/defaults/preferences/zz-test-media.js"));
    CHECK(prefs.open(QIODevice::WriteOnly) &&
          prefs.write("pref(\"media.navigator.streams.fake\", true);\n") > 0);
    prefs.close();
    qputenv("DALINIRA_GECKO_HOST_APP", QFile::encodeName(copy));
  }
  // M3-B8 FOG experiment (--lifecycle-characterization only): a private copy
  // of the built host package whose only addition is an experiment pref file
  // (FOG initialized at startup). No telemetry pref is set or changed; the
  // real package is unchanged.
  const QString fogVariant =
      qEnvironmentVariable("DALINIRA_GECKO_LIFECYCLE_FOG");
  const bool monitorNetwork =
      lifecycle && qEnvironmentVariable("DALINIRA_GECKO_LIFECYCLE_MONITOR") ==
                       QLatin1String("1");
  const QString experimentCopy = base + QStringLiteral("/host-app");
  if (lifecycle && (!fogVariant.isEmpty() || monitorNetwork)) {
    const QString source = QStringLiteral(DALINIRA_GECKO_HOST_APP_DIR);
    for (QDirIterator it(source, QDir::Files, QDirIterator::Subdirectories);
         it.hasNext();) {
      const QString file = it.next(),
                    target = experimentCopy + file.mid(source.size());
      CHECK(QDir().mkpath(QFileInfo(target).path()) &&
            QFile::copy(file, target));
    }
    qputenv("DALINIRA_GECKO_HOST_APP", QFile::encodeName(experimentCopy));
  }
  // Network monitoring (experiment copy only): Gecko's own logs of every name
  // resolution, socket and HTTP transaction (and FOG/Glean), and every
  // non-local HTTP(S) request sent to a closed local proxy port, with no
  // direct fallback, so it is recorded and cannot leave the machine. Logging
  // and proxy prefs only; no telemetry pref.
  if (monitorNetwork) {
    CHECK(QDir().mkpath(base + QStringLiteral("/gecko-log")));
    QFile prefs(
        experimentCopy +
        QStringLiteral("/defaults/preferences/zz-experiment-monitor.js"));
    CHECK(prefs.open(QIODevice::WriteOnly));
    prefs.write("pref(\"logging.config.LOG_FILE\", \"" +
                QFile::encodeName(base + QStringLiteral("/gecko-log/gecko")) +
                "\");\n"
                "pref(\"logging.config.add_timestamp\", true);\n"
                "pref(\"logging.nsHostResolver\", 5);\n"
                "pref(\"logging.nsSocketTransport\", 5);\n"
                "pref(\"logging.nsHttp\", 3);\n"
                "pref(\"logging.fog\", 5);\n"
                "pref(\"logging.glean\", 5);\n"
                "pref(\"logging.glean_core\", 5);\n"
                "pref(\"logging.fog_control\", 5);\n"
                "pref(\"network.proxy.type\", 1);\n"
                "pref(\"network.proxy.http\", \"127.0.0.1\");\n"
                "pref(\"network.proxy.http_port\", 9);\n"
                "pref(\"network.proxy.ssl\", \"127.0.0.1\");\n"
                "pref(\"network.proxy.ssl_port\", 9);\n"
                "pref(\"network.proxy.share_proxy_settings\", true);\n"
                "pref(\"network.proxy.failover_direct\", false);\n"
                "pref(\"network.proxy.no_proxies_on\", \"\");\n");
    prefs.close();
  }
  if (lifecycle && !fogVariant.isEmpty()) {
    CHECK(fogVariant == QLatin1String("startup") ||
          fogVariant == QLatin1String("startup-no-internal-pings"));
    const QString copy = experimentCopy;
    QFile prefs(copy +
                QStringLiteral("/defaults/preferences/zz-experiment-fog.js"));
    const QByteArray noInternal =
        fogVariant == QLatin1String("startup-no-internal-pings") ? "true"
                                                                 : "false";
    CHECK(
        prefs.open(QIODevice::WriteOnly) &&
        prefs.write("pref(\"dalinira.experiment.fog.initAtStartup\", true);\n"
                    "pref(\"dalinira.experiment.fog.disableInternalPings\", " +
                    noInternal + ");\n") > 0);
    prefs.close();
  }
  // --proxy-containment: a private copy of the built host package whose
  // dng-host.js is the real one with a test block appended (later lines win).
  // The block isolates Gecko from the network (every name resolves to
  // 127.0.0.1, no DNS over HTTPS) before anything else, configures the
  // proxies, points Remote Settings at a test name, logs every socket and, in
  // a control variant, turns one pin back off. The real package is unchanged.
  std::unique_ptr<EgressFixture> egress;
  if (proxyContainment) {
    // Security baseline (Phase A) variants: system proxy from the environment
    // or KDE, PAC, WebRTC, and adult content.
    CHECK(QStringList({"pinned", "control-bypass", "control-failover", "direct",
                       "system-env-http", "system-env-socks5",
                       "system-env-https-scheme", "system-env-no-proxy",
                       "system-kde-only", "pac-direct", "pac-unreachable",
                       "webrtc", "adult"})
              .contains(proxyVariant));
    egress = std::make_unique<EgressFixture>();
    CHECK(egress->start());
    const QString source = QStringLiteral(DALINIRA_GECKO_HOST_APP_DIR),
                  copy = base + QStringLiteral("/host-app");
    for (QDirIterator it(source, QDir::Files, QDirIterator::Subdirectories);
         it.hasNext();) {
      const QString file = it.next(), target = copy + file.mid(source.size());
      CHECK(QDir().mkpath(QFileInfo(target).path()) &&
            QFile::copy(file, target));
    }
    QFile real(source + QStringLiteral("/defaults/preferences/dng-host.js"));
    CHECK(real.open(QIODevice::ReadOnly));
    const QByteArray production = real.readAll();
    CHECK(
        production.contains("pref(\"network.proxy.allow_bypass\", false);") &&
        production.contains("pref(\"network.proxy.failover_direct\", false);"));
    const QByteArray port = QByteArray::number(egress->sink.serverPort());
    QByteArray block =
        "\n// --- test only (--proxy-containment " + proxyVariant.toLatin1() +
        ") ---\n"
        "pref(\"network.dns.forceResolve\", \"127.0.0.1\");\n"
        "pref(\"network.trr.mode\", 5);\n"
        "pref(\"network.proxy.type\", " +
        proxyType(proxyVariant) +
        ");\n"
        "pref(\"network.proxy.share_proxy_settings\", false);\n"
        "pref(\"network.proxy.http\", \"127.0.0.1\");\n"
        "pref(\"network.proxy.http_port\", " +
        QByteArray::number(egress->recorder.serverPort()) +
        ");\n"
        "pref(\"network.proxy.ssl\", \"127.0.0.1\");\n"
        "pref(\"network.proxy.ssl_port\", " +
        QByteArray::number(egress->deadPort) +
        ");\n"
        "pref(\"network.proxy.no_proxies_on\", \"\");\n"
        "pref(\"services.settings.server\", \"https://remote-settings." +
        QByteArray(EgressFixture::kDomain) + ":" + port +
        "/v1\");\n"
        "pref(\"logging.config.LOG_FILE\", \"" +
        QFile::encodeName(base + QStringLiteral("/gecko-log/gecko")) +
        "\");\n"
        "pref(\"logging.config.sync\", true);\n"
        "pref(\"logging.nsSocketTransport\", 1);\n";
    if (proxyVariant == QLatin1String("control-bypass"))
      block += "pref(\"network.proxy.allow_bypass\", true);\n";
    if (proxyVariant == QLatin1String("control-failover"))
      block += "pref(\"network.proxy.failover_direct\", true);\n";
    const QByteArray recorder =
        "http://127.0.0.1:" + QByteArray::number(egress->recorder.serverPort());
    const QByteArray dead = "127.0.0.1:" + QByteArray::number(egress->deadPort);
    for (const char *name :
         {"http_proxy", "https_proxy", "all_proxy", "no_proxy", "HTTP_PROXY",
          "HTTPS_PROXY", "ALL_PROXY", "NO_PROXY"})
      qunsetenv(name);
    if (proxyVariant == QLatin1String("system-env-http") ||
        proxyVariant == QLatin1String("system-env-no-proxy")) {
      qputenv("http_proxy", recorder);
      qputenv("https_proxy", "http://" + dead);
      if (proxyVariant == QLatin1String("system-env-no-proxy"))
        qputenv("no_proxy", "service." + QByteArray(EgressFixture::kDomain));
    }
    if (proxyVariant == QLatin1String("system-env-socks5"))
      qputenv("all_proxy", "socks5://" + dead);
    if (proxyVariant == QLatin1String("system-env-https-scheme")) {
      qputenv("http_proxy", "https://" + dead);
      qputenv("https_proxy", "https://" + dead);
    }
    if (proxyVariant == QLatin1String("system-kde-only")) {
      // A Plasma session whose proxy is set in KDE System Settings only.
      qputenv("XDG_CURRENT_DESKTOP", "KDE");
      qputenv("KDE_SESSION_VERSION", "6");
      qputenv("KDE_FULL_SESSION", "true");
      // This variant runs uncontained: never write the user's real KDE
      // settings. The Gecko host inherits this private configuration home.
      qputenv("XDG_CONFIG_HOME",
              QFile::encodeName(base + QStringLiteral("/xdg-config")));
      const QString config = QStandardPaths::writableLocation(
          QStandardPaths::GenericConfigLocation);
      CHECK(config.startsWith(base));
      CHECK(QDir().mkpath(config));
      QFile kde(config + QStringLiteral("/kioslaverc"));
      CHECK(kde.open(QIODevice::WriteOnly) &&
            kde.write("[Proxy Settings]\nProxyType=1\nhttpProxy=http://" +
                      dead + "\nhttpsProxy=http://" + dead + "\n") > 0);
    }
    if (proxyVariant == QLatin1String("pac-direct")) {
      QFile pac(base + QStringLiteral("/proxy.pac"));
      CHECK(pac.open(QIODevice::WriteOnly) &&
            pac.write("function FindProxyForURL(u, h) { return \"PROXY " +
                      dead + "; DIRECT\"; }\n") > 0);
      block +=
          "pref(\"network.proxy.autoconfig_url\", \"" +
          QUrl::fromLocalFile(base + QStringLiteral("/proxy.pac")).toEncoded() +
          "\");\n";
    }
    if (proxyVariant == QLatin1String("pac-unreachable"))
      block += "pref(\"network.proxy.autoconfig_url\", \"http://" + dead +
               "/proxy.pac\");\n";
    // WebRTC: host candidates by address, so no mDNS (multicast) is announced.
    if (proxyVariant == QLatin1String("webrtc"))
      block += "pref(\"media.peerconnection.ice.obfuscate_host_addresses\", "
               "false);\n";
    // Adult content: let a page-opened popup reach the navigation, not Gecko's
    // popup blocker.
    if (proxyVariant == QLatin1String("adult"))
      block += "pref(\"dom.disable_open_during_load\", false);\n";
    QFile prefs(copy + QStringLiteral("/defaults/preferences/dng-host.js"));
    CHECK(prefs.open(QIODevice::ReadWrite) && prefs.readAll() == production &&
          prefs.write(block) == block.size());
    prefs.close();
    CHECK(QDir().mkpath(base + QStringLiteral("/gecko-log")));
    qputenv("DALINIRA_GECKO_HOST_APP", QFile::encodeName(copy));
  }
  config.runtime =
      realNewTab || realCore || lifecycle || proxyContainment || uboHandoff ||
              waylandStartup || playbackMode || playerBarsMode || layoutMode
          ? GeckoRuntime::developmentPaths()
          : GeckoRuntimePaths{makeFakeRuntime(base + QStringLiteral("/gre")),
                              QStringLiteral(DALINIRA_GECKO_HOST_APP_DIR)};
  config.ipcRoot = base + QStringLiteral("/ipc");
  config.display = gui ? GeckoHostProcess::Display::X11
                       : GeckoHostProcess::Display::Headless;
#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
  std::shared_ptr<dalinira::engine::wayland::GeckoWaylandHostConnection>
      waylandTransport;
  if (playerBarsWindow) {
    dalinira::engine::wayland::GeckoWaylandHostConnection::Config connection;
    connection.privateRoot = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    connection.gpuFallbackToSoftware = true;
    config.display = GeckoHostProcess::Display::IntelGpuWaylandPrototype;
    config.nativeDisplay = std::make_shared<dalinira::engine::wayland::GeckoWaylandHostConnection>(std::move(connection));
  }
  if (waylandStartup) {
    const QString wlRoot = base + QStringLiteral("/wl");
    CHECK(QDir().mkpath(wlRoot) &&
          ::chmod(QFile::encodeName(wlRoot).constData(), 0700) == 0);
    waylandTransport =
        std::make_shared<dalinira::engine::wayland::GeckoWaylandHostConnection>(
            wlRoot, dalinira::engine::wayland::GeckoWaylandHostConnection::
                        Mode::OffscreenSyntheticFixture);
    config.display = GeckoHostProcess::Display::SoftwareWaylandPrototype;
    config.nativeDisplay = waylandTransport;
  }
#endif
  if (firstPresentation ||
      app.arguments().contains(QStringLiteral("--sealed-software-display"))) {
    CHECK(gui);
    config.display = GeckoHostProcess::Display::SoftwareX11;
  }
  dalinira::audio::PipeWireAudioBridge *soundBridge = nullptr;
  if (playerBarsWindow) {
    soundBridge = new dalinira::audio::PipeWireAudioBridge(&app);
    CHECK(soundBridge->start());
    config.audioSinkName = soundBridge->sinkName();
  }
  config.testInput = true; // "test_key": keys typed into the fake host's page
  if (!gui) {
    auto unsupportedConfig = config;
    unsupportedConfig.display = GeckoHostProcess::Display::X11;
    unsupportedConfig.dataDirectory =
        base + QStringLiteral("/unsupported-display");
    GeckoBackend unsupported(unsupportedConfig);
    CHECK(!unsupported.initialize(storage));
    CHECK(!unsupported.session()->hostIsRunning());
    CHECK(!QFileInfo::exists(unsupportedConfig.dataDirectory));
    std::cout << "PASS unsupported actual display fails before Gecko "
                 "profile/host creation"
              << std::endl;
  }
  // --focus-handoff: the surface's presentation backend is a fake.
  if (closeAfterPageGone)
    GeckoPresentationSurface::setBackendFactoryForTesting(
        [](QObject *owner) { return new FakeWindowPresentation(owner); });
  if (focusHandoff)
    GeckoPresentationSurface::setBackendFactoryForTesting(
        [](QObject *owner) { return new FakePresentation(owner); });
  auto ownedBackend = std::make_unique<GeckoBackend>(config, &app);
  GeckoBackend *gecko = ownedBackend.get();
  bool discard = false;
  int asked = 0;
  gecko->setDiscardConfirmation([&](QWidget *, const QString &) {
    ++asked;
    return discard;
  });
  const bool initialized = gecko->initialize(storage);
  if (!initialized)
    std::cout << gecko->lastError().toStdString() << std::endl;
  CHECK(initialized);
  EngineBackend::registerBackend(EngineType::Gecko, std::move(ownedBackend));
  GeckoSession *session = gecko->session();
  if (startupCancellation) {
    CHECK(session->state() == GeckoSession::State::Starting &&
          session->views().isEmpty());
    TabManager startupTabs;
    SessionStore startupStore(base + QStringLiteral("/startup-session.json"));
    QVector<SavedTab> saved;
    for (int index = 0; index < 3; ++index) {
      SavedTab item;
      item.url = QUrl(QStringLiteral("https://saved.example/%1").arg(index));
      item.active = index == 1;
      saved.append(item);
    }
    QString saveError;
    if (!startupStore.saveSavedTabs(saved, {}, &saveError)) {
      std::cerr << "Failed to seed the startup session: " << saveError.toStdString() << std::endl;
      CHECK(false);
    }
    BrowserServices services;
    services.profileService = &profileService;
    services.tabManager = &startupTabs;
    services.sessionStore = &startupStore;
    auto window = std::make_unique<BrowserWindow>(services);
    window->restoreSession(startupStore.load());
    window->show();
    bool answered = false, allowed = false;
    gecko->requestShutdown(window.get(), [&](bool result) {
      answered = true;
      allowed = result;
    });
    CHECK(answered && allowed && !session->hostIsRunning() &&
          session->state() == GeckoSession::State::Stopped);
    for (int i = 0; i < 5; ++i)
      QApplication::processEvents();
    CHECK(session->views().isEmpty() && !session->hostIsRunning());
    CHECK(window->close());
    const auto preserved = startupStore.load();
    CHECK(preserved.size() == saved.size());
    for (int index = 0; index < saved.size(); ++index)
      CHECK(preserved[index].url == saved[index].url);
    window.reset();
    EngineBackend::shutdown();
    std::cout << "PASS startup cancellation: host stopped, no delayed tab "
                 "creation or surface resurrection"
              << std::endl;
    return 0;
  }
  CHECK(waitUntil(
      [&] { return session->state() == GeckoSession::State::Ready; }));
  const QString geckoData = storage.engineDir(EngineType::Gecko);
  CHECK((modeOf(geckoData) & 0022) == 0 &&
        modeOf(geckoData + QStringLiteral("/runtime")) == 0700 &&
        modeOf(geckoData + QStringLiteral("/profile")) == 0700 &&
        modeOf(geckoData + QStringLiteral("/host-output.log")) == 0600);
  {
    // The expected version comes from the runtime under test (its
    // platform.ini), read independently of the backend.
    QSettings platform(config.runtime.greDirectory +
                           QStringLiteral("/platform.ini"),
                       QSettings::IniFormat);
    const QString expectedMilestone =
        platform.value(QStringLiteral("Build/Milestone")).toString().trimmed();
    CHECK(QRegularExpression(
              QStringLiteral("^\\d+\\.\\d+(\\.\\d+)?([a-z]+\\d*)?$"))
              .match(expectedMilestone)
              .hasMatch());
    CHECK(gecko->versionString() ==
          QStringLiteral("Gecko ") + expectedMilestone);
  }
  {
    // A private page exists exactly when private display windows were
    // negotiated.
    std::unique_ptr<EngineView> ephemeral(gecko->createEphemeralView(nullptr));
    auto *privatePage = qobject_cast<GeckoEngineView *>(ephemeral.get());
    CHECK(session->supportsPrivateWindows()
              ? privatePage && privatePage->isPrivateBrowsing()
              : !ephemeral);
  }
  std::cout << "PASS backend started; private Gecko storage" << std::endl;
  if (webAppNavigation)
    return runWebAppNavigation(profileService, session, base);
  if (mediaPlayerMode)
    return runMediaPlayer(profileService, session, base);
  if (layoutMode) return runCustomizeLayout(profileService, base);
  if (mediaCardMode) return runMediaCard(profileService, session, base, soundBridge);
  if (playerListMode) return runPlayerList(profileService, session, base);
  if (playerBarsMode) return runPlayerBars(profileService, base, soundBridge);
  if (playbackMode)
    return runLocalMediaPlayback(profileService, session, base);
  if (linkClicksMode)
    return runLinkClicks(profileService, session, base);
  if (containersMode)
    return runContainers(profileService, session, base);
  if (workspacesMode)
    return runWorkspaces(profileService, session, base);
  if (workspacesGridMode)
    return runWorkspacesGrid(profileService, session, base);
  if (printRequestMode)
    return runPrintRequest(profileService, session, base);
  if (simpleNotesMode)
    return runSimpleNotes(profileService, session, base);
  if (tilingUiMode)
    return runTilingUi(profileService, session, base);
  if (tilingMode)
    return runTiling(profileService, session, base);
  if (workspacesShotsMode)
    return runWorkspacesScreenshots(profileService, session, base);
  if (webAppManagement)
    return runWebAppManagement(app, profileService, session, base);
  if (webAppPrompt)
    return runWebAppPrompt(profileService, session, base);
  if (closeAfterPageGone)
    return runCloseAfterPageGone(gecko, session);
  if (focusHandoff)
    return runFocusHandoff(app, gecko, session);
  if (uboHandoff)
    return runUboHandoff(app, gecko, session, profileService, base);
#ifdef DALINIRA_NATIVE_WAYLAND_PREVIEW
  if (waylandStartup)
    return runWaylandStartup(app, gecko, session, profileService,
                             waylandTransport, base);
#endif
  if (lifecycle)
    return runLifecycleCharacterization(gecko, session, storage, base);
  if (proxyContainment) {
    const bool stepOne =
        QStringList({"pinned", "control-bypass", "control-failover", "direct"})
            .contains(proxyVariant);
    const int code =
        stepOne ? runProxyContainment(gecko, session, profileService, *egress,
                                      proxyVariant,
                                      base + QStringLiteral("/gecko-log"))
        : proxyVariant == QLatin1String("adult")
            ? runGeckoAdult(gecko, session, profileService,
                            storage.engineDir(EngineType::Gecko))
            : runGeckoProxyBaseline(gecko, session, profileService, *egress,
                                    proxyVariant,
                                    base + QStringLiteral("/gecko-log"));
    if (const QString evidence =
            qEnvironmentVariable("DALINIRA_GECKO_EVIDENCE_ROOT");
        !evidence.isEmpty()) {
      QFile::copy(
          base + QStringLiteral("/host-app/defaults/preferences/dng-host.js"),
          evidence + QStringLiteral("/dng-host.js"));
      for (QDirIterator it(base + QStringLiteral("/gecko-log"), QDir::Files);
           it.hasNext();) {
        const QString file = it.next();
        CHECK(QDir().mkpath(evidence + QStringLiteral("/gecko-log")) &&
              QFile::copy(file, evidence + QStringLiteral("/gecko-log/") +
                                    QFileInfo(file).fileName()));
      }
    }
    return code;
  }
  if (realMultiWindow)
    return runRealMultiWindow(app, gecko, session, profileService);
  if (realTransfer)
    return runRealTransfer(app, gecko, session, profileService);
  if (realDrag)
    return runRealDrag(app, gecko, session, profileService);
  if (realCore)
    return runRealCore(app, gecko, session, profileService, geckoData,
                       downloadDir);

  if (realNewTab) {
    CHECK(session->supportsInternalDocuments());
    const auto result = [&](GeckoRequest *request) {
      CHECK(waitUntil([&] { return request->isFinished(); }));
      if (request->status() != QLatin1String("completed"))
        std::cout << QJsonDocument(request->result()).toJson().constData()
                  << std::endl;
      CHECK(request->status() == QLatin1String("completed"));
      return request->result();
    };
    QJsonObject securityEvidence;
    QTcpServer pages;
    QString endpoint;
    std::unique_ptr<QObject> isolatedPages;
    if (app.arguments().contains(QStringLiteral("--security-fixture")) &&
        (qgetenv("DALINIRA_PICKER_CONTAINMENT") == "landlock" ||
         qgetenv("DALINIRA_PICKER_CONTAINMENT") == "namespaces")) {
      isolatedPages = startIsolatedNewTabSecurityPages(&endpoint);
      CHECK(isolatedPages);
    } else {
      CHECK(pages.listen(QHostAddress::LocalHost, 0));
      QObject::connect(&pages, &QTcpServer::newConnection, &app, [&] {
        while (auto *socket = pages.nextPendingConnection())
          QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket] {
            const QByteArray request = socket->readAll();
            QByteArray body = "<!doctype html><title>Native New Tab "
                              "Destination</title><h1>native navigation</h1>";
            if (request.contains("/dirty"))
              body += "<script>addEventListener('beforeunload',e=>{e."
                      "preventDefault();e.returnValue='unsaved';});</script>";
            if (request.contains("frames=1"))
              body += "<iframe src=\"/frame\"></iframe><iframe "
                      "src=\"http://localhost:" +
                      QByteArray::number(socket->localPort()) +
                      "/frame\"></iframe>";
            socket->write("HTTP/1.1 200 OK\r\nContent-Type: "
                          "text/html\r\nContent-Length: " +
                          QByteArray::number(body.size()) +
                          "\r\nConnection: close\r\n\r\n" + body);
            socket->disconnectFromHost();
          });
      });
      endpoint = QStringLiteral("http://127.0.0.1:%1/").arg(pages.serverPort());
    }
    CHECK(profileService.saveCustomSearchEngine(
        QStringLiteral("NativeLocal"),
        endpoint + QStringLiteral("search?q=%s")));
    profileService.setSearchEngine(QStringLiteral("NativeLocal"));
    QSettings settings;
    settings.setValue(QStringLiteral("ui_gecko/browser/topSitesSource"),
                      QStringLiteral("custom"));
    if (firstPresentation) {
      settings.setValue(QStringLiteral("ui_gecko/browser/backgroundVisible"),
                        true);
      settings.setValue(QStringLiteral("ui_gecko/browser/backgroundSource"),
                        QStringLiteral("solid-ember"));
    }
    settings.setValue(
        QStringLiteral("ui_gecko/browser/customShortcuts"),
        QJsonDocument(QJsonArray{QJsonObject{{"name", "Local speed dial"},
                                             {"url", endpoint + "site"}}})
            .toJson(QJsonDocument::Compact));
    BrowserServices services;
    services.profileService = &profileService;
    auto *window = new BrowserWindow(services);
    window->show();
    window->activateWindow();
    window->resize(1000, 700);
    int nativeActions = 0;
    QJsonObject lastAction;
    QObject::connect(session, &GeckoSession::eventReceived, window,
                     [&](const QJsonObject &event) {
                       if (event.value("type") ==
                           QLatin1String("internal-action")) {
                         ++nativeActions;
                         lastAction = event;
                       }
                       if (event.value("type") == QLatin1String("error"))
                         std::cout << "Native rejected command "
                                   << QJsonDocument(event)
                                          .toJson(QJsonDocument::Compact)
                                          .constData()
                                   << std::endl;
                     });
    QJsonObject nativeState;
    QString nativeBundle;
    QObject::connect(
        session, &GeckoSession::requestSent, window, [&](const QString &id) {
          const auto m = GeckoSessionTestAccess::pending(session, id);
          if (m.value("type") == QLatin1String("load_internal_page"))
            nativeBundle = m.value("bundleId").toString();
          if (m.value("type") == QLatin1String("load_internal_page") ||
              m.value("type") == QLatin1String("internal_state"))
            nativeState = m.value("state").toObject();
        });
    const int first =
        window->addNewTab(QUrl(QStringLiteral("dalinira://newtab/")));
    CHECK(waitUntil(
        [&] {
          return geckoView(window, first) &&
                 geckoView(window, first)->url() ==
                     QUrl(QStringLiteral("dalinira://newtab/")) &&
                 session->view(geckoView(window, first)->hostTabId()) &&
                 !session->view(geckoView(window, first)->hostTabId())
                      ->snapshot()
                      .value("internalInstance")
                      .toString()
                      .isEmpty();
        },
        30000));
    auto *view = geckoView(window, first);
    const QString tab = view->hostTabId();
    auto operation = [&](const QString &name) {
      return result(session->submit(QStringLiteral("test_newtab"),
                                    {{"tabId", tab}, {"operation", name}}))
          .value("data")
          .toObject();
    };
    const auto facts = operation(QStringLiteral("inspect"));
    CHECK(facts.value("query").toBool() && facts.value("items").toInt() == 1 &&
          facts.value("images").toInt() > 2 &&
          facts.value("content").toBool() && !facts.value("system").toBool() &&
          facts.value("Services") == QLatin1String("undefined"));
    std::cout << "PASS real shared New Tab DOM/assets and unprivileged content"
              << std::endl;
    CHECK(waitUntil([&] {
      return !facts.value("title").toString().isEmpty() &&
             facts.value("title").toString() == view->title();
    }));
    if (!guiNewTab) {
      const auto image = operation(QStringLiteral("render"));
      CHECK(image.value("width").toInt() > 0 &&
            image.value("height").toInt() > 0);
      const QString evidence =
          qEnvironmentVariable("DALINIRA_GECKO_EVIDENCE_ROOT");
      if (!evidence.isEmpty())
        CHECK(QFile::copy(session->runDirectory() +
                              QStringLiteral("/newtab/newtab-render.png"),
                          evidence + QStringLiteral("/newtab-render.png")));
      std::cout << "PASS actual headless Gecko raster "
                << image.value("width").toInt() << "x"
                << image.value("height").toInt() << std::endl;
    }
    if (firstPresentation) {
      const QString evidence = qEnvironmentVariable("DALINIRA_GECKO_GUI_ROOT");
      CHECK(!evidence.isEmpty());
      for (bool autoHide : {false, true}) {
        window->applyLayoutMode(
            dalinira::layout::BrowserLayoutMode::FloatingSidebar);
        window->layoutController()->setAutoHideEnabled(autoHide);
        for (int round = 0; round < 3; ++round) {
          auto *site =
              qobject_cast<GeckoEngineView *>(window->currentEngineView());
          site->load(QUrl(endpoint + QStringLiteral("site")));
          CHECK(waitUntil(
              [&] {
                return site->url() == QUrl(endpoint + QStringLiteral("site")) &&
                       !site->isLoading();
              },
              15000));
          auto *panel =
              window->findChild<dalinira::layout::BrowserSidePanel *>();
          CHECK(panel);
          window->layoutController()->revealForKeyboard();
          auto *plus = panel->findChild<QToolButton *>(
              QStringLiteral("sidePanelNewTabButton"));
          CHECK(plus && waitUntil([&] {
                  return panel->isVisible() && plus->isVisible();
                }));
          QCursor::setPos(plus->mapToGlobal(plus->rect().center()));
          window->layoutController()->updatePanelForPointer(QCursor::pos());
          plus->click();
          auto *fresh =
              qobject_cast<GeckoEngineView *>(window->currentEngineView());
          CHECK(fresh && fresh != site);
          CHECK(waitUntil(
              [&] {
                auto *host = session->view(fresh->hostTabId());
                return host &&
                       host->snapshot().value("internalPage") ==
                           QLatin1String("newtab") &&
                       fresh->isHostSelectionConfirmed();
              },
              15000));
          // Check the first presentation, before any tab round-trip. Compare
          // on-screen pixels with Gecko's own raster of this same document.
          const auto raster = result(session->submit(
              QStringLiteral("test_newtab"),
              {{"tabId", fresh->hostTabId()}, {"operation", "render"}}));
          Q_UNUSED(raster);
          const QImage expected(session->runDirectory() +
                                QStringLiteral("/newtab/newtab-render.png"));
          CHECK(!expected.isNull());
          CHECK(waitUntil(
              [&] {
                const QImage screen = window->screen()->grabWindow(0).toImage();
                for (const QPointF fraction :
                     {QPointF(.5, .7), QPointF(.7, .8), QPointF(.8, .6)}) {
                  const QPoint local(qRound(fresh->width() * fraction.x()),
                                     qRound(fresh->height() * fraction.y()));
                  const QColor actual =
                      screen.pixelColor(fresh->mapToGlobal(local) -
                                        window->screen()->geometry().topLeft());
                  const QColor wanted = expected.pixelColor(
                      qRound(expected.width() * fraction.x()),
                      qRound(expected.height() * fraction.y()));
                  if (actual == QColor(18, 24, 32))
                    return false; // the empty Qt view, never a presented page
                  if (qAbs(actual.red() - wanted.red()) +
                          qAbs(actual.green() - wanted.green()) +
                          qAbs(actual.blue() - wanted.blue()) >
                      6)
                    return false;
                }
                return true;
              },
              5000));
          CHECK(window->screen()
                    ->grabWindow(window->winId())
                    .save(evidence + QStringLiteral("/first-%1-%2.png")
                                         .arg(autoHide)
                                         .arg(round)));
          std::cout << "PASS real Gecko first New Tab pixels, auto-hide="
                    << autoHide << " round=" << round << std::endl;
        }
      }
      const QUrl pinnedUrl(endpoint + QStringLiteral("site"));
      CHECK(profileService.addQuickAccess(
          pinnedUrl, QStringLiteral("Pinned site"), QStringLiteral("gecko")));
      QCoreApplication::processEvents();
      QToolButton *pinButton = nullptr;
      for (auto *button : window->findChildren<QToolButton *>(
               QStringLiteral("sidePanelQuickAccessButton")))
        if (button->property("quickAccessUrl").toUrl() == pinnedUrl)
          pinButton = button;
      CHECK(pinButton);
      const int beforePinClick = window->tabCount();
      window->layoutController()->revealForKeyboard();
      pinButton->click();
      auto *pinnedView =
          qobject_cast<GeckoEngineView *>(window->currentEngineView());
      CHECK(pinnedView &&
            waitUntil([&] { return pinnedView->isHostSelectionConfirmed(); }));
      const auto siteVisible = [&] {
        const auto screen = window->screen()->grabWindow(0).toImage();
        const QPoint sample = pinnedView->mapToGlobal(
            QPoint(pinnedView->width() * 3 / 4, pinnedView->height() * 3 / 4));
        const auto color =
            screen.pixelColor(sample - window->screen()->geometry().topLeft());
        return color.red() > 240 && color.green() > 240 && color.blue() > 240;
      };
      CHECK(waitUntil(siteVisible, 5000));
      const QUrl detail(endpoint + QStringLiteral("site?detail=42"));
      pinnedView->load(detail);
      CHECK(waitUntil([&] {
        return pinnedView->url() == detail && !pinnedView->isLoading();
      }));
      for (int repeat = 0; repeat < 3; ++repeat) {
        auto *newTab = geckoView(window, window->tabCount() - 1);
        window->switchTab(window->tabCount() - 1);
        CHECK(waitUntil([&] { return newTab->isHostSelectionConfirmed(); }));
        window->layoutController()->revealForKeyboard();
        pinButton->click();
        CHECK(waitUntil([&] {
          return pinnedView->isHostSelectionConfirmed() && siteVisible();
        }));
        CHECK(window->currentEngineView() == pinnedView &&
              pinnedView->url() == detail &&
              window->tabCount() == beforePinClick);
      }
      CHECK(window->screen()
                ->grabWindow(window->winId())
                .save(evidence + QStringLiteral("/pinned-site.png")));
      std::cout << "PASS real Gecko pinned site first pixels, in-place "
                   "navigation and repeated activation without another tab"
                << std::endl;
      const QUrl lazyUrl(endpoint + QStringLiteral("pinned-only"));
      CHECK(profileService.addQuickAccess(lazyUrl,
                                          QStringLiteral("Lazy pinned site"),
                                          QStringLiteral("gecko")));
      QToolButton *lazyButton = nullptr;
      for (auto *button : window->findChildren<QToolButton *>(
               QStringLiteral("sidePanelQuickAccessButton")))
        if (button->property("quickAccessUrl").toUrl() == lazyUrl)
          lazyButton = button;
      CHECK(lazyButton && !lazyButton->property("quickAccessLoaded").toBool());
      const int beforeLazy = window->tabCount();
      window->layoutController()->revealForKeyboard();
      lazyButton->click();
      pinnedView = qobject_cast<GeckoEngineView *>(window->currentEngineView());
      CHECK(pinnedView && window->tabCount() == beforeLazy + 1);
      CHECK(waitUntil(
          [&] {
            return pinnedView->isHostSelectionConfirmed() &&
                   !pinnedView->isLoading() && siteVisible();
          },
          15000));
      lazyButton->click();
      CHECK(window->currentEngineView() == pinnedView &&
            window->tabCount() == beforeLazy + 1);
      CHECK(
          window->screen()
              ->grabWindow(window->winId())
              .save(evidence + QStringLiteral("/pinned-site-first-open.png")));
      std::cout << "PASS real Gecko unopened pin loads in its fixed row and "
                   "reuses the same page"
                << std::endl;
      bool answered = false;
      gecko->requestShutdown(window, [&](bool allowed) {
        CHECK(allowed);
        answered = true;
      });
      CHECK(waitUntil([&] { return answered; }) && gecko->shutdownHost(10000));
      delete window;
      EngineBackend::shutdown();
      return 0;
    }
    const int initialTabs = window->tabCount();
    const QString initialDocument = session->view(tab)->documentId();
    for (const QString &bundle :
         {QStringLiteral("../profile/prefs"), QString(32, QLatin1Char('f'))}) {
      auto *bad = session->view(tab)->loadNewTab(bundle, nativeState);
      CHECK(waitUntil([&] { return bad->isFinished(); }));
      CHECK(bad->status() == QLatin1String("rejected") &&
            session->view(tab)->documentId() == initialDocument);
    }
    // Native resolver rejects malformed, oversized, injected and symlinked
    // bundles before replacing a live document. These fixture files stay in
    // this run.
    const auto rejectBundle = [&](const QString &id) {
      auto *r = session->view(tab)->loadNewTab(id, nativeState);
      CHECK(waitUntil([&] { return r->isFinished(); }));
      CHECK(r->status() == QLatin1String("rejected") &&
            session->view(tab)->documentId() == initialDocument);
    };
    const QList<QByteArray> malformed = {
        QByteArray("{"), QByteArray("\xff"), QByteArray("{}"),
        QByteArray("{\"version\":2,\"html\":\"\",\"sha256\":\"bad\"}")};
    int fixture = 1;
    for (const auto &bytes : malformed) {
      const QString id =
          QStringLiteral("%1").arg(fixture++, 32, 16, QLatin1Char('0'));
      QFile f(session->runDirectory() + "/newtab/" + id + ".json");
      CHECK(f.open(QIODevice::WriteOnly) &&
            f.setPermissions(QFile::ReadOwner | QFile::WriteOwner));
      CHECK(f.write(bytes) == bytes.size());
      f.close();
      rejectBundle(id);
    }
    for (const QByteArray &html :
         {QByteArray("<script>bad</script>"),
          QByteArray("<img onerror='bad' src='data:image/png;base64,AA=='>"),
          QByteArray("<img src='file:///etc/passwd'>"),
          QByteArray("<iframe src='https://example.com'>"),
          QByteArray("<meta http-equiv='refresh' "
                     "content='0;url=file:///etc/passwd'>")}) {
      const QString id =
          QStringLiteral("%1").arg(fixture++, 32, 16, QLatin1Char('0'));
      QFile f(session->runDirectory() + "/newtab/" + id + ".json");
      CHECK(f.open(QIODevice::WriteOnly) &&
            f.setPermissions(QFile::ReadOwner | QFile::WriteOwner));
      const QByteArray bytes =
          QJsonDocument(
              QJsonObject{{"version", 1},
                          {"html", QString::fromUtf8(html)},
                          {"sha256", QString::fromLatin1(
                                         QCryptographicHash::hash(
                                             html, QCryptographicHash::Sha256)
                                             .toHex())}})
              .toJson();
      CHECK(f.write(bytes) == bytes.size());
      f.close();
      rejectBundle(id);
    }
    const QString largeId = QString(32, QLatin1Char('d'));
    {
      QFile f(session->runDirectory() + "/newtab/" + largeId + ".json");
      CHECK(f.open(QIODevice::WriteOnly) &&
            f.setPermissions(QFile::ReadOwner | QFile::WriteOwner) &&
            f.resize(16 * 1024 * 1024 + 1));
    }
    rejectBundle(largeId);
    const QString linkId = QString(32, QLatin1Char('c'));
    CHECK(QFile::link(session->runDirectory() + "/newtab/" + nativeBundle +
                          ".json",
                      session->runDirectory() + "/newtab/" + linkId + ".json"));
    rejectBundle(linkId);
    for (const auto &url :
         {QStringLiteral("about:dalinira-newtab"),
          QStringLiteral("chrome://global/content/"),
          QStringLiteral("resource://gre/modules/Services.sys.mjs"),
          QStringLiteral("file:///etc/passwd"),
          QStringLiteral("javascript:alert(1)"),
          QStringLiteral("data:text/html,bad")}) {
      auto *r = session->view(tab)->load(QUrl(url));
      CHECK(waitUntil([&] { return r->isFinished(); }));
      CHECK(r->status() == QLatin1String("rejected") &&
            session->view(tab)->documentId() == initialDocument);
    }
    auto *stale = session->submit(QStringLiteral("load_internal_page"),
                                  {{"tabId", tab},
                                   {"documentId", "stale"},
                                   {"page", "newtab"},
                                   {"bundleId", QString(32, QLatin1Char('e'))},
                                   {"state", nativeState}});
    CHECK(waitUntil([&] { return stale->isFinished(); }) &&
          stale->status() == QLatin1String("rejected"));
    std::cout << "PASS malformed/traversal descriptors and stale documents "
                 "retain the live tab"
              << std::endl;
    if (app.arguments().contains(QStringLiteral("--security-fixture"))) {
      CHECK(waitUntil([&] {
        return !operation(QStringLiteral("inspect"))
                    .value("security")
                    .toString()
                    .isEmpty();
      }));
      const auto report =
          QJsonDocument::fromJson(operation(QStringLiteral("inspect"))
                                      .value("security")
                                      .toString()
                                      .toUtf8())
              .object();
      securityEvidence.insert("pageProbes", report);
      std::cout
          << "SECURITY-REPORT "
          << QJsonDocument(report).toJson(QJsonDocument::Compact).constData()
          << std::endl;
      CHECK(report.value("evalBlocked").toBool() &&
            report.value("injectionBlocked").toBool() &&
            report.value("networkBlocked").toBool() &&
            report.value("fileBlocked").toBool() &&
            report.value("trustedImmutable").toBool() &&
            report.value("noPageAPIs").toBool());
      CHECK(report.value("cspDirectives")
                .toArray()
                .contains(QStringLiteral("connect-src")));
      std::cout << "CSP violation directives "
                << QJsonDocument(report.value("cspDirectives").toArray())
                       .toJson(QJsonDocument::Compact)
                       .constData()
                << std::endl;
      CHECK(nativeActions == 0 &&
            session->view(tab)->documentId() == initialDocument &&
            view->url() == QUrl(QStringLiteral("dalinira://newtab/")));
      std::cout << "PASS production actor rejects page synthetic "
                   "click/key/submit/message requests; CSP blocks "
                   "injection/eval/network/file"
                << std::endl;
    }
    if (guiNewTab) {
      CHECK(waitUntil([&] {
        return gecko->surface()->isPresenting(view) &&
               gecko->surface()->inspect().value("viewable").toBool();
      }));
      // Keyboard focus. The window must be the active one for Qt to give focus.
      window->activateWindow();
      if (!waitUntil([&] { return window->isActiveWindow(); }, 5000)) {
        std::cout << "the test window did not become the active window (window "
                     "manager focus policy)"
                  << std::endl;
        CHECK(window->isActiveWindow());
      }
      const auto pageHasKeyboard = [&] {
        return gecko->surface()
            ->inspect()
            .value("inputFocusOnEmbedded")
            .toBool();
      };
      const QString topLevel =
          QStringLiteral("0x%1").arg(window->winId(), 0, 16);
      auto *omnibox = window->findChild<QLineEdit *>(QStringLiteral("omnibox"));
      CHECK(omnibox);
      const auto qtHasKeyboard = [&] {
        return omnibox->hasFocus() &&
               gecko->surface()->inspect().value("inputFocus").toString() ==
                   topLevel;
      };
      // Past Qt's 100 ms focus-in delay: the page holding the keyboard must
      // not deactivate the window (M3-B5 X11 regression).
      const auto dwell = [] {
        QElapsedTimer t;
        t.start();
        waitUntil([&] { return t.elapsed() >= 400; });
      };
      CHECK(window->triggerBrowserAction(
          QStringLiteral("navigation.focus_address")));
      CHECK(waitUntil(qtHasKeyboard, 5000));
      view->setFocus();
      CHECK(waitUntil(pageHasKeyboard, 5000));
      dwell();
      CHECK(pageHasKeyboard() && window->isActiveWindow() && view->hasFocus());
      CHECK(window->triggerBrowserAction(
          QStringLiteral("navigation.focus_address")));
      CHECK(waitUntil(qtHasKeyboard, 5000));
      view->setFocus();
      CHECK(waitUntil(pageHasKeyboard, 5000));
      dwell();
      CHECK(pageHasKeyboard() && window->isActiveWindow());
      // Ctrl+L typed into the page: the address bar takes the keyboard.
      CHECK(waitUntil(
          [&] { return !gecko->shortcutRouter()->hostShortcuts().isEmpty(); }));
      result(session->submit(QStringLiteral("test_key"),
                             {{"tabId", tab},
                              {"key", "l"},
                              {"code", "KeyL"},
                              {"modifiers", QJsonArray{"Control"}}}));
      CHECK(waitUntil(qtHasKeyboard, 5000));
      view->setFocus();
      CHECK(waitUntil(pageHasKeyboard, 5000));
      std::cout << "PASS the page and the address bar take the X11 keyboard in "
                   "turn, also after the page held it"
                << std::endl;
      const QString evidence = qEnvironmentVariable("DALINIRA_GECKO_GUI_ROOT");
      CHECK(!evidence.isEmpty());
      CHECK(window->screen()
                ->grabWindow(window->winId())
                .save(evidence + QStringLiteral("/newtab.png")));
      const auto security = operation(QStringLiteral("security"));
      QFile facts(evidence + QStringLiteral("/runtime.json"));
      CHECK(facts.open(QIODevice::WriteOnly));
      facts.write(QJsonDocument(security).toJson());
      facts.close();
      CHECK(security.value("runtime")
                .toObject()
                .value("sandbox")
                .toObject()
                .value("effectiveContentSandboxLevel")
                .toInt() == 6);
      CHECK(security.value("runtime")
                .toObject()
                .value("app")
                .toObject()
                .value("fissionAutostart")
                .toBool());
      CHECK(security.value("runtime")
                .toObject()
                .value("graphics")
                .toObject()
                .value("windowLayerManagerType") == QLatin1String("WebRender"));
      CHECK(security.value("graphics")
                .toObject()
                .value("features")
                .toObject()
                .value("hwCompositing")
                .toObject()
                .value("status") == QLatin1String("available"));
    }
    const auto key = [&](const QString &text, const QString &code) {
      if (text == QLatin1String("Enter")) {
        const auto ready = operation(QStringLiteral("inspect"));
        if (!ready.value("actionReady").toBool())
          std::cout
              << "Waiting for native action readiness "
              << QJsonDocument(ready).toJson(QJsonDocument::Compact).constData()
              << std::endl;
        CHECK(waitUntil([&] {
          return operation(QStringLiteral("inspect"))
              .value("actionReady")
              .toBool();
        }));
      }
      return result(session->submit(QStringLiteral("test_key"),
                                    {{"tabId", tab},
                                     {"key", text},
                                     {"code", code},
                                     {"modifiers", QJsonArray{}}}));
    };
    // The shared design hides speed-dial tiles while search has focus or a
    // nonempty draft. Exercise the visible tile before entering that draft;
    // moving focus to the visible customize button leaves search mode.
    CHECK(operation(QStringLiteral("inspect"))
              .value("queryValue")
              .toString()
              .isEmpty());
    CHECK(
        operation(QStringLiteral("focus-customize")).value("focused").toBool());
    CHECK(operation(QStringLiteral("focus-first-site"))
              .value("focused")
              .toBool());
    key(QStringLiteral("Enter"), QStringLiteral("Enter"));
    CHECK(waitUntil([&] {
      return view->url() == QUrl(endpoint + QStringLiteral("site"));
    }));
    CHECK(window->tabCount() == initialTabs && view->hostTabId() == tab);
    std::cout << "PASS speed dial navigates the source tab; native history "
                 "returns New Tab"
              << std::endl;
    view->back();
    CHECK(waitUntil([&] {
      return session->view(tab)->snapshot().value("internalPage") ==
             QLatin1String("newtab");
    }));
    if (!guiNewTab) {
      CHECK(operation(QStringLiteral("inspect"))
                .value("queryValue")
                .toString()
                .isEmpty());
      CHECK(operation(QStringLiteral("focus-customize"))
                .value("focused")
                .toBool());
      const auto type = [&](const QString &text) {
        for (const QChar c : text) {
          QString code;
          if (c.isLetter())
            code = QStringLiteral("Key") + c.toUpper();
          else if (c.isDigit())
            code = QStringLiteral("Digit") + c;
          key(QString(c), code);
        }
      };
      const auto count = [&] {
        return QJsonDocument::fromJson(
                   QSettings()
                       .value(
                           QStringLiteral("ui_gecko/browser/customShortcuts"))
                       .toByteArray())
            .array()
            .size();
      };
      CHECK(operation(QStringLiteral("focus-add")).value("focused").toBool());
      key(QStringLiteral("Enter"), QStringLiteral("Enter"));
      CHECK(operation(QStringLiteral("focus-shortcut-name"))
                .value("focused")
                .toBool());
      type(QStringLiteral("Extra"));
      CHECK(operation(QStringLiteral("focus-shortcut-url"))
                .value("focused")
                .toBool());
      type(endpoint + QStringLiteral("extra"));
      key(QStringLiteral("Enter"), QStringLiteral("Enter"));
      CHECK(waitUntil([&] {
        return count() == 2 &&
               operation(QStringLiteral("inspect")).value("items").toInt() == 2;
      }));
      CHECK(operation(QStringLiteral("focus-last-more"))
                .value("focused")
                .toBool());
      key(QStringLiteral("Enter"), QStringLiteral("Enter"));
      CHECK(operation(QStringLiteral("focus-shortcut-edit"))
                .value("focused")
                .toBool());
      key(QStringLiteral("Enter"), QStringLiteral("Enter"));
      CHECK(operation(QStringLiteral("focus-shortcut-name"))
                .value("focused")
                .toBool());
      result(session->submit(QStringLiteral("test_key"),
                             {{"tabId", tab},
                              {"key", "a"},
                              {"code", "KeyA"},
                              {"modifiers", QJsonArray{"Control"}}}));
      type(QStringLiteral("Edited"));
      key(QStringLiteral("Enter"), QStringLiteral("Enter"));
      CHECK(waitUntil([&] {
        const auto entries =
            QJsonDocument::fromJson(
                QSettings()
                    .value(QStringLiteral("ui_gecko/browser/customShortcuts"))
                    .toByteArray())
                .array();
        return entries.size() == 2 && entries.last().toObject().value("name") ==
                                          QLatin1String("Edited");
      }));
      CHECK(operation(QStringLiteral("focus-last-more"))
                .value("focused")
                .toBool());
      key(QStringLiteral("Enter"), QStringLiteral("Enter"));
      CHECK(operation(QStringLiteral("focus-shortcut-remove"))
                .value("focused")
                .toBool());
      key(QStringLiteral("Enter"), QStringLiteral("Enter"));
      CHECK(waitUntil([&] {
        return count() == 1 &&
               operation(QStringLiteral("inspect")).value("items").toInt() == 1;
      }));
      CHECK(operation(QStringLiteral("inspect"))
                .value("queryValue")
                .toString()
                .isEmpty());
      std::cout << "PASS native shortcut add/edit/remove persists only Gecko "
                   "UI data and preserves the empty search draft"
                << std::endl;

      // Ctrl+Click on a shortcut opens a background tab while staying on New Tab.
      CHECK(waitUntil([&] {
        return operation(QStringLiteral("inspect")).value("actionReady").toBool();
      }));
      const int tabsBeforeCtrl = window->tabCount();
      CHECK(operation(QStringLiteral("ctrl-click-first-site"))
                .value("clicked")
                .toBool());
      CHECK(waitUntil([&] {
        return window->tabCount() == tabsBeforeCtrl + 1 &&
               window->tabStrip()->currentIndex() == 0 &&
               session->view(tab)->snapshot().value("internalPage") ==
                   QLatin1String("newtab");
      }));
      const QUrl expectedShortcutUrl = window->tabInfo(tabsBeforeCtrl).url;
      CHECK(expectedShortcutUrl.isValid() && !expectedShortcutUrl.isEmpty());

      // Right-click on a shortcut opens the context menu with link actions:
      // "Open link in new tab" opens another background tab, "Copy link address" copies URL.
      CHECK(waitUntil([&] {
        return operation(QStringLiteral("inspect")).value("actionReady").toBool();
      }));
      const QJsonObject ctxOpen =
          operation(QStringLiteral("contextmenu-first-site"));
      CHECK(ctxOpen.value("opened").toBool() &&
            ctxOpen.value("focusedId").toString() ==
                QLatin1String("shortcut-menu-open-tab"));
      key(QStringLiteral("Enter"), QStringLiteral("Enter"));
      CHECK(waitUntil([&] {
        return window->tabCount() == tabsBeforeCtrl + 2 &&
               window->tabStrip()->currentIndex() == 0;
      }));

      CHECK(waitUntil([&] {
        return operation(QStringLiteral("inspect")).value("actionReady").toBool();
      }));
      QGuiApplication::clipboard()->clear();
      CHECK(operation(QStringLiteral("contextmenu-first-site"))
                .value("opened")
                .toBool());
      CHECK(operation(QStringLiteral("focus-shortcut-copy-link"))
                .value("focused")
                .toBool());
      key(QStringLiteral("Enter"), QStringLiteral("Enter"));
      CHECK(waitUntil([&] {
        return QUrl(QGuiApplication::clipboard()->text()) == expectedShortcutUrl;
      }));

      while (window->tabCount() > tabsBeforeCtrl)
        window->closeTab(window->tabCount() - 1);
      CHECK(waitUntil([&] {
        return window->tabCount() == tabsBeforeCtrl &&
               window->tabStrip()->currentIndex() == 0 &&
               session->view(tab)->snapshot().value("internalPage") ==
                   QLatin1String("newtab");
      }));
      std::cout << "PASS New Tab shortcut Ctrl+Click opens background tab and "
                   "right-click context menu opens tab / copies link"
                << std::endl;
    }
    CHECK(operation(QStringLiteral("focus-search")).value("focused").toBool());
    key(QStringLiteral("a"), QStringLiteral("KeyA"));
    key(QStringLiteral("&"), QStringLiteral("Digit7"));
    key(QStringLiteral("b"), QStringLiteral("KeyB"));
    key(QStringLiteral("Enter"), QStringLiteral("Enter"));
    CHECK(waitUntil(
        [&] {
          return view->url().toString().startsWith(endpoint +
                                                   QStringLiteral("search?"));
        },
        10000));
    CHECK(QUrlQuery(view->url()).queryItemValue(QStringLiteral("q")) ==
          QStringLiteral("a&b"));
    std::cout
        << "PASS native search uses configured custom provider with encoding"
        << std::endl;
    view->back();
    CHECK(waitUntil([&] {
      return session->view(tab)->snapshot().value("internalPage") ==
             QLatin1String("newtab");
    }));
    CHECK(operation(QStringLiteral("inspect")).value("queryValue") ==
          QLatin1String("a&b"));
    CHECK(!operation(QStringLiteral("focus-first-site"))
               .value("focused")
               .toBool());
    view->forward();
    CHECK(waitUntil([&] {
      return view->url().toString().startsWith(endpoint +
                                               QStringLiteral("search?"));
    }));
    view->back();
    CHECK(waitUntil([&] {
      return session->view(tab)->snapshot().value("internalPage") ==
             QLatin1String("newtab");
    }));
    const QString beforeStop = session->view(tab)->documentId();
    result(session->view(tab)->stop());
    CHECK(session->view(tab)->documentId() == beforeStop &&
          operation(QStringLiteral("inspect")).value("queryValue") ==
              QLatin1String("a&b"));
    std::cout << "PASS real forward/back/stop preserve internal document state "
                 "and draft"
              << std::endl;
    const QString beforeReload = session->view(tab)->documentId();
    view->reload();
    CHECK(waitUntil([&] {
      return session->view(tab)->documentId() != beforeReload &&
             session->view(tab)->snapshot().value("internalPage") ==
                 QLatin1String("newtab");
    }));
    CHECK(operation(QStringLiteral("inspect")).value("queryValue") ==
          QLatin1String("a&b"));
    CHECK(
        operation(QStringLiteral("focus-customize")).value("focused").toBool());
    key(QStringLiteral("Enter"), QStringLiteral("Enter"));
    CHECK(operation(QStringLiteral("focus-theme")).value("focused").toBool());
    key(QStringLiteral("Enter"), QStringLiteral("Enter"));
    CHECK(waitUntil([&] {
      QSettings s;
      return s.value(QStringLiteral("ui_gecko/browser/geckoNewTab/theme"))
                 .toString() == QLatin1String("flow");
    }));
    CHECK(operation(QStringLiteral("inspect")).value("queryValue") ==
          QLatin1String("a&b"));
    CHECK(operation(QStringLiteral("focus-close-customize"))
              .value("focused")
              .toBool());
    key(QStringLiteral("Enter"), QStringLiteral("Enter"));
    std::cout << "PASS revisioned appearance commit preserves the query draft; "
                 "real reload creates a new document"
              << std::endl;
    for (const auto &provider :
         {QStringLiteral("Bing"), QStringLiteral("Brave Search"),
          QStringLiteral("UnknownProvider")}) {
      QSettings persisted(dataDir + QStringLiteral("/browser-preferences.ini"),
                          QSettings::IniFormat);
      persisted.setValue(QStringLiteral("browser/searchEngine"), provider);
      persisted.sync();
      CHECK(waitUntil([&] {
        return nativeState.value("providerId") == provider &&
               session->view(tab)->snapshot().value("internalRevision") ==
                   nativeState.value("revision");
      }));
      const int before = nativeActions;
      CHECK(
          operation(QStringLiteral("focus-search")).value("focused").toBool());
      key(QStringLiteral("Enter"), QStringLiteral("Enter"));
      CHECK(waitUntil([&] { return nativeActions > before; }));
      CHECK(view->url() == QUrl(QStringLiteral("dalinira://newtab/")) &&
            profileService.configuredSearchEngineId() == provider);
    }
    profileService.setSearchEngine(QStringLiteral("NativeLocal"));
    CHECK(waitUntil([&] {
      return nativeState.value("providerId") == QLatin1String("NativeLocal") &&
             session->view(tab)->snapshot().value("internalRevision") ==
                 nativeState.value("revision");
    }));
    std::cout << "PASS unsupported Bing/Brave/unknown configuration rejects "
                 "search without provider substitution"
              << std::endl;
    const QString stable = session->view(tab)->documentId();
    const int second =
        window->addNewTab(QUrl(QStringLiteral("dalinira://newtab/")));
    CHECK(waitUntil([&] {
      auto *v = geckoView(window, second);
      return v && session->view(v->hostTabId()) &&
             session->view(v->hostTabId())->snapshot().value("internalPage") ==
                 QLatin1String("newtab") &&
             session->activeTabId() == v->hostTabId() &&
             v->isHostSelectionConfirmed();
    }));
    const QString secondTab = geckoView(window, second)->hostTabId(),
                  secondDoc = session->view(secondTab)->documentId();
    for (int i = 0; i < (guiNewTab ? 2 : 8); i++) {
      window->switchTab(i % 2 ? second : first);
    }
    window->switchTab(first);
    CHECK(waitUntil([&] {
      return session->activeTabId() == tab && view->isHostSelectionConfirmed();
    }));
    CHECK(session->view(tab)->documentId() == stable &&
          session->view(secondTab)->documentId() == secondDoc &&
          operation(QStringLiteral("inspect")).value("queryValue") ==
              QLatin1String("a&b"));
    std::cout << "PASS normal New Tab activation and rapid last-click "
                 "switching retain both documents"
              << std::endl;
    if (!guiNewTab) {
      // The collector observes real native input, but the hidden Qt window must
      // not commit it. A later selection invalidates that exact proposal.
      window->hide();
      const int before = nativeActions;
      CHECK(
          operation(QStringLiteral("focus-search")).value("focused").toBool());
      key(QStringLiteral("Enter"), QStringLiteral("Enter"));
      CHECK(waitUntil([&] { return nativeActions > before; }));
      const auto proposal = lastAction;
      window->show();
      window->activateWindow();
      window->switchTab(second);
      CHECK(waitUntil([&] {
        return session->activeTabId() == secondTab &&
               geckoView(window, second)->isHostSelectionConfirmed();
      }));
      auto *staleCommit = session->view(tab)->commitNewTabAction(
          proposal, {{"kind", "navigate"},
                     {"url", endpoint + QStringLiteral("should-not-load")}});
      CHECK(waitUntil([&] { return staleCommit->isFinished(); }));
      CHECK(staleCommit->status() == QLatin1String("rejected") &&
            session->view(tab)->documentId() == stable);
      window->switchTab(first);
      CHECK(waitUntil([&] {
        return session->activeTabId() == tab &&
               view->isHostSelectionConfirmed();
      }));
      std::cout << "PASS hidden Qt source rejects native action and selection "
                   "cancels its delayed commit"
                << std::endl;
    }
    if (!guiNewTab &&
        !app.arguments().contains(QStringLiteral("--security-fixture"))) {
      // Ctrl+T from a live New Tab, then Ctrl+W: exactly that tab closes, both
      // once its New Tab document is bound and as soon as it is the active host
      // tab (its document may still be replacing about:blank).
      QStringList closeReplies;
      auto closeWatch = QObject::connect(
          session, &GeckoSession::requestFinished, window,
          [&](const QString &, const QString &status,
              const QJsonObject &reply) {
            if (reply.value("command") == QLatin1String("close_tab"))
              closeReplies << status + QLatin1Char(' ') +
                                  QString::fromUtf8(QJsonDocument(reply).toJson(
                                      QJsonDocument::Compact));
          });
      const auto shortcut = [&](const QString &tabId, const QString &k,
                                const QString &code) {
        result(session->submit(QStringLiteral("test_key"),
                               {{"tabId", tabId},
                                {"key", k},
                                {"code", code},
                                {"modifiers", QJsonArray{"Control"}}}));
      };
      CHECK(waitUntil(
          [&] { return !gecko->shortcutRouter()->hostShortcuts().isEmpty(); }));
      for (const bool waitForDocument : {true, false, false, false}) {
        const int before = window->tabCount();
        closeReplies.clear();
        shortcut(tab, QStringLiteral("t"), QStringLiteral("KeyT"));
        CHECK(waitUntil([&] { return window->tabCount() == before + 1; }));
        CHECK(window->currentEngineView() == view);
        auto *created = geckoView(window, before);
        CHECK(created && created != view);
        window->switchTab(before);
        CHECK(waitUntil(
            [&] {
              return !created->hostTabId().isEmpty() &&
                     session->activeTabId() == created->hostTabId() &&
                     (!waitForDocument ||
                      (session->view(created->hostTabId())
                               ->snapshot()
                               .value("internalPage") ==
                           QLatin1String("newtab") &&
                       created->isHostSelectionConfirmed()));
            },
            30000));
        shortcut(created->hostTabId(), QStringLiteral("w"),
                 QStringLiteral("KeyW"));
        if (!waitUntil([&] { return window->tabCount() == before; }))
          std::cout << "Ctrl+W left the tab open; close_tab replies: "
                    << closeReplies.join(QStringLiteral("; ")).toStdString()
                    << std::endl;
        CHECK(window->tabCount() == before &&
              geckoView(window, first) == view &&
              session->view(tab)->documentId() == stable);
        window->switchTab(first);
        CHECK(waitUntil([&] {
          return session->activeTabId() == tab &&
                 view->isHostSelectionConfirmed();
        }));
      }
      QObject::disconnect(closeWatch);
      std::cout << "PASS Ctrl+T then Ctrl+W from a Gecko New Tab closes "
                   "exactly that tab, bound or still loading"
                << std::endl;
    }
    if (app.arguments().contains(QStringLiteral("--security-fixture"))) {
      // This native fixture deliberately has no QWidget. Give its private
      // session-owned tab the same shared network policy as a BrowserWindow;
      // do not disable filtering to get the iframe rejection checks to pass.
      auto *fixtureProtection = profileService.siteProtection();
      const auto fixtureRoute = QObject::connect(
          session, &GeckoSession::viewCreated, window,
          [fixtureProtection, window](GeckoSessionView *foreign,
                                const QString &source) {
            if (source != QLatin1String("security-fixture"))
              return;
            QObject::connect(
                foreign, &GeckoSessionView::networkRequested, window,
                [fixtureProtection, foreign](const QJsonObject &request) {
                  const auto verdict = fixtureProtection->decideRequest(
                      QUrl(request.value("url").toString()),
                      QUrl(request.value("firstPartyUrl").toString()),
                      request.value("destination").toString(),
                      request.value("method").toString());
                  foreign->answerNetwork(request.value("networkId").toString(),
                      verdict.block ? QStringLiteral("block") : verdict.redirect.isEmpty()
                          ? QStringLiteral("allow") : QStringLiteral("redirect"),
                      verdict.redirect.toString(QUrl::FullyEncoded));
                });
          });
      const auto native = operation(QStringLiteral("fixture-security"));
      securityEvidence.insert("nativeProbes", native);
      QObject::disconnect(fixtureRoute);
      std::cout
          << "Native security facts "
          << QJsonDocument(native).toJson(QJsonDocument::Compact).constData()
          << std::endl;
      for (const auto &name :
           {"nativePrincipal", "nativeBinding", "replayRejected",
            "crossTabRejected", "staleInstanceRejected",
            "staleActivationRejected", "staleRevisionRejected",
            "remoteRejected", "framesRejected", "staleWindowGlobalRejected",
            "latePresentedRejected", "reloadedBound"})
        CHECK(native.value(QLatin1String(name)).toBool());
      CHECK(waitUntil([&] {
        return session->view(tab)->documentId() ==
               native.value("documentId").toString();
      }));
      std::cout << "PASS actual native sender/principal/top-level binding, "
                   "foreign and stale actor rejection"
                << std::endl;
      auto *background = session->view(secondTab);
      auto *older = background->loadNewTab(nativeBundle, nativeState);
      auto *newer =
          background->load(QUrl(endpoint + QStringLiteral("race-winner")));
      result(newer);
      CHECK(waitUntil([&] {
        return older->isFinished() &&
               background->url() ==
                   QUrl(endpoint + QStringLiteral("race-winner"));
      }));
      CHECK(older->status() == QLatin1String("rejected"));
      const QString raceDocument = background->documentId();
      auto *cancelled = background->loadNewTab(nativeBundle, nativeState);
      auto cancelSent = QObject::connect(session, &GeckoSession::requestSent,
                                         window, [&](const QString &id) {
                                           if (id == cancelled->id())
                                             cancelled->cancel();
                                         });
      CHECK(waitUntil([&] { return cancelled->isFinished(); }));
      QObject::disconnect(cancelSent);
      CHECK(cancelled->status() == QLatin1String("cancelled") &&
            operation(QStringLiteral("fixture-idle")).value("idle").toBool());
      CHECK(background->documentId() == raceDocument &&
            background->url() ==
                QUrl(endpoint + QStringLiteral("race-winner")));
      std::cout << "PASS delayed native bundle reads cannot replace newer "
                   "navigation or a cancelled document"
                << std::endl;
    }
    if (guiNewTab) {
      const QString evidence = qEnvironmentVariable("DALINIRA_GECKO_GUI_ROOT");
      CHECK(window->screen()
                ->grabWindow(window->winId())
                .save(evidence + QStringLiteral("/two-tabs.png")));
    }
    auto *secondView = geckoView(window, second);
    secondView->load(QUrl(endpoint + QStringLiteral("dirty")));
    CHECK(
        waitUntil([&] { return session->view(secondTab)->hasBeforeUnload(); }));
    const QString dirtyDocument = session->view(secondTab)->documentId();
    // Gecko's rule: a beforeunload listener blocks only after real user
    // interaction with the document. Try to give the dirty page activation; the
    // activation facts exist only on the host's "navigation" fixture page, so
    // on this plain page the probe cannot confirm it (headless tier) and the
    // new rule is asserted.
    auto *gesture = session->submit(QStringLiteral("test_key"),
                                    {{"tabId", secondTab},
                                     {"key", "x"},
                                     {"code", "KeyX"},
                                     {"modifiers", QJsonArray{}}});
    CHECK(waitUntil([&] { return gesture->isFinished(); }));
    bool activated = false;
    waitUntil(
        [&] {
          auto *probe =
              session->submit(QStringLiteral("test_page_operation"),
                              {{"tabId", secondTab},
                               {"documentId", dirtyDocument},
                               {"case", QStringLiteral("navigation-inspect")}});
          if (!waitUntil([&] { return probe->isFinished(); }, 1000) ||
              probe->status() != QLatin1String("completed"))
            return true;
          activated = probe->result()
                          .value("data")
                          .toObject()
                          .value("facts")
                          .toObject()
                          .value("sticky")
                          .toBool();
          return activated;
        },
        3000);
    auto *blocked =
        session->view(secondTab)->loadNewTab(nativeBundle, nativeState);
    CHECK(waitUntil([&] { return blocked->isFinished(); }));
    const bool documentChanged =
        session->view(secondTab) &&
        session->view(secondTab)->documentId() != dirtyDocument;
    const bool blockedByGecko =
        blocked->status() == QLatin1String("rejected") &&
        blocked->result().value("code") ==
            QLatin1String("beforeunload-navigation-blocked");
    std::cout << "BEFOREUNLOAD-STEP activated=" << activated
              << " blockedByGecko=" << blockedByGecko
              << " status=" << blocked->status().toStdString() << " code="
              << blocked->result().value("code").toString().toStdString()
              << " documentChanged=" << documentChanged << std::endl;
    if (activated)
      CHECK(blockedByGecko);
    if (blockedByGecko) {
      CHECK(blocked->status() == QLatin1String("rejected") &&
            blocked->result().value("code") ==
                QLatin1String("beforeunload-navigation-blocked") &&
            session->view(secondTab)->documentId() == dirtyDocument);
      QElapsedTimer blockedSettle;
      blockedSettle.start();
      waitUntil([&] { return blockedSettle.elapsed() > 300; }, 1000);
      CHECK(session->view(secondTab) &&
            session->view(secondTab)->documentId() == dirtyDocument);
      std::cout << "PASS dirty document with user input blocks internal-page "
                   "navigation"
                << std::endl;
      const int beforeAsk = asked;
      window->closeTab(second);
      CHECK(waitUntil([&] { return asked > beforeAsk; }));
      CHECK(session->view(secondTab) &&
            session->view(secondTab)->documentId() == dirtyDocument &&
            session->hostIsRunning());
      discard = true;
      window->closeTab(second);
      CHECK(waitUntil([&] { return session->view(secondTab) == nullptr; }));
      discard = false;
      std::cout
          << "PASS named internal load cannot bypass native beforeunload; "
             "denied close retains document, confirmed close is exact"
          << std::endl;
    } else {
      CHECK(blocked->status() == QLatin1String("completed") &&
            blocked->result().value("code") !=
                QLatin1String("beforeunload-navigation-blocked"));
      // The new document and state arrive asynchronously after the command ack.
      const bool settled = waitUntil([&] {
        auto *v = session->view(secondTab);
        return v && v->documentId() != dirtyDocument &&
               v->snapshot().value("internalPage") == QLatin1String("newtab");
      });
      std::cout << "BEFOREUNLOAD-STEP settled documentChanged="
                << (session->view(secondTab) &&
                    session->view(secondTab)->documentId() != dirtyDocument)
                << " internalPage="
                << (session->view(secondTab) ? session->view(secondTab)
                                                   ->snapshot()
                                                   .value("internalPage")
                                                   .toString()
                                                   .toStdString()
                                             : std::string())
                << std::endl;
      CHECK(settled);
      std::cout << "PASS unactivated beforeunload listener does not block "
                   "(Gecko rule)"
                << std::endl;
      std::cout
          << "UNTESTED activated beforeunload block needs real input (X11 tier)"
          << std::endl;
      // The tab now shows New Tab, so there is no unsaved document to guard: a
      // plain close is exact.
      const int beforeAsk = asked;
      window->closeTab(second);
      CHECK(waitUntil([&] { return session->view(secondTab) == nullptr; }) &&
            asked == beforeAsk && session->hostIsRunning());
      std::cout << "PASS closing the New Tab left by the unblocked navigation "
                   "is exact without a prompt"
                << std::endl;
    }

    CHECK(session->hostIsRunning() &&
          (app.arguments().contains(QStringLiteral("--security-fixture")) ||
           session->view(tab)->documentId() == stable));
    // Deliberate content SIGKILL targets only a verified descendant of this
    // host. Recovery is explicit, with the original logical tab ID and a new
    // document.
    if (!guiNewTab) {
      const qint64 content = view->contentProcessId(),
                   parent = session->hostPid();
      bool owned = false;
      for (const auto &process : session->hostProcesses())
        if (process.pid == content)
          owned = true;
      CHECK(owned && content > 0 && content != parent);
      const QString lost = session->view(tab)->documentId();
      CHECK(::kill(static_cast<pid_t>(content), SIGKILL) == 0);
      CHECK(waitUntil([&] { return view->isCrashed(); }));
      bool recovered = false;
      auto recoveredEvent = QObject::connect(
          session, &GeckoSession::eventReceived, window,
          [&](const QJsonObject &event) {
            if (event.value("type") == QLatin1String("recovered") &&
                event.value("tabId").toString() == tab)
              recovered = true;
          });
      view->reload();
      CHECK(waitUntil(
          [&] {
            return recovered && !view->isCrashed() &&
                   session->view(tab)->documentId() != lost &&
                   session->view(tab)->snapshot().value("internalPage") ==
                       QLatin1String("newtab");
          },
          30000));
      QObject::disconnect(recoveredEvent);
      CHECK(view->url() == QUrl(QStringLiteral("dalinira://newtab/")));
      CHECK(session->hostPid() == parent && view->hostTabId() == tab &&
            operation(QStringLiteral("inspect")).value("content").toBool());
      std::cout << "PASS explicit internal-document content recovery retains "
                   "tab ID and host parent"
                << std::endl;
    }
    // M3-B4.1 window close: the window stays until the host acknowledged the
    // guarded shutdown (Stopping); the host then exits with its processes.
    QPointer<BrowserWindow> closingWindow(window);
    QList<qint64> closingTree{session->hostPid()};
    for (const auto &process : session->hostProcesses())
      closingTree.append(process.pid);
    HostExitWatch hostExit(session);
    window->close();
    CHECK(closingWindow && closingWindow->isVisible());
    CHECK(waitUntil(
        [&] { return !closingWindow || !closingWindow->isVisible(); }, 10000));
    CHECK(session->state() == GeckoSession::State::Stopping ||
          !session->hostIsRunning());
    CHECK(waitUntil([&] { return !session->hostIsRunning(); }, 10000));
    for (const qint64 pid : closingTree)
      CHECK(waitUntil([&] { return !alive(pid); }, 15000));
    std::cout << "PASS window close waits for the acknowledged guarded host "
                 "shutdown; every host process exits"
              << std::endl;
    CHECK(hostExit.clean());
    std::cout << "PASS the host process exits cleanly after the guarded "
                 "shutdown (code 0, no signal)"
              << std::endl;
    if (closingWindow)
      delete closingWindow.data();
    if (!guiNewTab) {
      CHECK(gecko->initialize(storage));
      CHECK(waitUntil(
          [&] { return session->state() == GeckoSession::State::Ready; }));
      auto *restartWindow = new BrowserWindow(services);
      restartWindow->show();
      restartWindow->activateWindow();
      const int index =
          restartWindow->addNewTab(QUrl(QStringLiteral("dalinira://newtab/")));
      CHECK(waitUntil(
          [&] {
            auto *v = geckoView(restartWindow, index);
            return v && session->view(v->hostTabId()) &&
                   session->view(v->hostTabId())
                           ->snapshot()
                           .value("internalPage") == QLatin1String("newtab");
          },
          30000));
      auto *old = session->view(geckoView(restartWindow, index)->hostTabId());
      const quint64 generation = session->generation();
      const qint64 ownedParent = session->hostPid();
      QList<qint64> crashChildren;
      if (containedSecurity)
        for (const auto &process : session->hostProcesses())
          if (process.pid != ownedParent)
            crashChildren.append(process.pid);
      CHECK(ownedParent > 0 && session->hostIsRunning() &&
            ::kill(static_cast<pid_t>(ownedParent), SIGKILL) == 0);
      CHECK(waitUntil([&] {
        return !session->hostIsRunning() &&
               old->lifecycleState() == GeckoSessionView::State::Lost;
      }));
      if (containedSecurity)
        CHECK(waitUntil(
            [&] {
              for (const qint64 pid : crashChildren) {
                int status = 0;
                const pid_t reaped =
                    ::waitpid(static_cast<pid_t>(pid), &status, WNOHANG);
                if (reaped == 0)
                  return false;
                if (reaped < 0 && errno != ECHILD)
                  return false;
                if (alive(pid))
                  return false;
              }
              return true;
            },
            10000));
      CHECK(gecko->initialize(storage));
      CHECK(waitUntil([&] {
        return session->state() == GeckoSession::State::Ready &&
               session->view(session->activeTabId()) &&
               !session->view(session->activeTabId())->documentId().isEmpty();
      }));
      CHECK(session->generation() > generation &&
            session->views().size() == 1 &&
            session->views()
                .first()
                ->snapshot()
                .value("internalPage")
                .isUndefined());
      auto *oldClose = old->close();
      CHECK(waitUntil([&] { return oldClose->isFinished(); }));
      CHECK(oldClose->status() == QLatin1String("rejected"));
      HostExitWatch restartExit(session);
      result(session->shutdown());
      CHECK(waitUntil([&] { return !session->hostIsRunning(); }));
      delete restartWindow;
      std::cout << "PASS real native parent crash/restart loses session "
                   "explicitly; stale view cannot close replacement"
                << std::endl;
      CHECK(restartExit.clean());
      std::cout << "PASS the restarted host exits cleanly after its guarded "
                   "shutdown (code 0, no signal)"
                << std::endl;
    }
    EngineBackend::shutdown();
    if (app.arguments().contains(QStringLiteral("--security-fixture")) &&
        !qEnvironmentVariable("DALINIRA_PICKER_EVIDENCE").isEmpty()) {
      securityEvidence.insert("passed", true);
      QFile report(qEnvironmentVariable("DALINIRA_PICKER_EVIDENCE") +
                   QStringLiteral("/newtab-security.json"));
      CHECK(report.open(QIODevice::WriteOnly));
      report.write(QJsonDocument(securityEvidence).toJson());
    }
    std::cout << "PASS native New Tab guarded window shutdown" << std::endl;
    return 0;
  }

  // The host's names of DaliNira's shortcuts; every default binding has one.
  using Router = GeckoShortcutRouter;
  const auto keys = [](QKeyCombination combination) {
    return QKeySequence(combination);
  };
  CHECK(Router::hostShortcut(keys(Qt::CTRL | Qt::Key_T)) ==
        QStringLiteral("Ctrl+T"));
  CHECK(Router::hostShortcut(keys(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab)) ==
        QStringLiteral("Ctrl+Shift+Tab"));
  CHECK(Router::hostShortcut(keys(Qt::CTRL | Qt::Key_Backtab)) ==
        QStringLiteral("Ctrl+Shift+Tab"));
  CHECK(Router::hostShortcut(keys(Qt::ALT | Qt::Key_Left)) ==
        QStringLiteral("Alt+ArrowLeft"));
  CHECK(Router::hostShortcut(keys(Qt::CTRL | Qt::Key_PageDown)) ==
        QStringLiteral("Ctrl+PageDown"));
  CHECK(Router::hostShortcut(keys(Qt::CTRL | Qt::Key_Plus)) ==
        QStringLiteral("Ctrl++"));
  CHECK(Router::hostShortcut(keys(Qt::CTRL | Qt::SHIFT | Qt::Key_Equal)) ==
        QStringLiteral("Ctrl+="));
  CHECK(Router::hostShortcut(keys(Qt::SHIFT | Qt::Key_F3)) ==
        QStringLiteral("Shift+F3"));
  CHECK(Router::hostShortcut(keys(QKeyCombination(Qt::Key_F5))) ==
        QStringLiteral("F5"));
  for (const QKeySequence &none :
       {keys(Qt::CTRL | Qt::Key_C), keys(Qt::META | Qt::Key_T),
        keys(Qt::CTRL | Qt::ALT | Qt::Key_Q),
        keys(Qt::CTRL | Qt::Key_Odiaeresis), keys(QKeyCombination(Qt::Key_T)),
        QKeySequence()})
    CHECK(Router::hostShortcut(none).isEmpty());
  Router *router = gecko->shortcutRouter();
  CHECK(waitUntil([&] { return !router->hostShortcuts().isEmpty(); }));
  auto &shortcutService = dalinira::KeyboardShortcutService::instance();
  for (const auto &definition : dalinira::KeyboardShortcutService::registry()) {
    for (const QKeySequence &sequence :
         shortcutService.shortcuts(definition.id))
      CHECK(router->hostShortcuts().contains(Router::hostShortcut(sequence)));
  }
  std::cout
      << "PASS every browser shortcut has a host name and is given to the host"
      << std::endl;

  TabManager tabManager(&app);
  tabManager.performanceManager()->setPolicyMode(
      dalinira::PerformancePolicyMode::Off);
  SessionStore sessionStore(dataDir, QStringLiteral("gecko"));
  BrowserServices services;
  services.profileService = &profileService;
  services.tabManager = &tabManager;
  services.sessionStore = &sessionStore;
  auto *window = new BrowserWindow(services);
  window->resize(1000, 700);
  window->show();
  CHECK(window->currentEngineScope() == QStringLiteral("gecko"));

  // The first tab shows the host's own first tab, then loads.
  window->addNewTab(QUrl(QStringLiteral("http://fake.test/a")));
  GeckoEngineView *a = geckoView(window, 0);
  CHECK(a);
  CHECK(waitUntil([&] {
    return !a->hostTabId().isEmpty() &&
           a->documentUrl() == QUrl(QStringLiteral("http://fake.test/a"));
  }));
  CHECK(session->views().size() == 1);
  // M3-B7: the bookmark editor targets the committed Gecko document.
  const QUrl bookmarked = a->url();
  const auto pinsBefore = profileService.quickAccess(QStringLiteral("gecko"));
  const auto bookmarkEditor = [&] {
    auto *dialog = window->findChild<QDialog *>(QStringLiteral("bookmarkEditorDialog"));
    CHECK(dialog && dialog->isVisible());
    auto *url = dialog->findChild<QLineEdit *>(QStringLiteral("bookmarkUrl"));
    CHECK(url && QUrl(url->text()) == bookmarked);
    return dialog;
  };
  CHECK(!profileService.isBookmarked(bookmarked));
  CHECK(window->triggerBrowserAction(QStringLiteral("bookmarks.add_current")));
  auto *save = bookmarkEditor()->findChild<QPushButton *>(QStringLiteral("bookmarkSave"));
  CHECK(save && save->isVisible() && save->isEnabled());
  CHECK(!profileService.isBookmarked(bookmarked));
  save->click();
  CHECK(profileService.isBookmarked(bookmarked));
  CHECK(profileService.quickAccess(QStringLiteral("gecko")) == pinsBefore);
  QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  // Retired scope arguments now resolve to Gecko. Inspect the actual legacy
  // stores to prove that this action wrote only the current workspace.
  {
    QSettings stored(dataDir + QStringLiteral("/browser-preferences.ini"),
                     QSettings::IniFormat);
    stored.sync();
    CHECK(!stored.contains(QStringLiteral("newtab/chromium/quickAccess")) &&
          !stored.contains(QStringLiteral("newtab/webkit/quickAccess")));
  }
  const QUrl refused(QStringLiteral("file:///not-a-gecko-navigation"));
  window->navigateCurrentTab(refused);
  CHECK(a->url() == bookmarked);
  window->toggleCurrentBookmark();
  auto *remove = bookmarkEditor()->findChild<QPushButton *>(QStringLiteral("bookmarkRemove"));
  CHECK(remove && remove->isVisible() && remove->isEnabled());
  remove->click();
  CHECK(!profileService.isBookmarked(bookmarked) && !profileService.isBookmarked(refused));
  CHECK(profileService.quickAccess(QStringLiteral("gecko")) == pinsBefore);
  QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(window->tabCount() == 1 && session->views().size() == 1);
  CHECK(window->triggerBrowserAction(QStringLiteral("tabs.duplicate")));
  CHECK(window->tabCount() == 2);
  GeckoEngineView *copy = geckoView(window, 1);
  CHECK(copy && waitUntil([&] { return copy->documentUrl() == bookmarked; }));
  CHECK(copy->hostTabId() != a->hostTabId() && a->documentUrl() == bookmarked);
  CHECK(window->triggerBrowserAction(QStringLiteral("tabs.close")));
  CHECK(waitUntil(
      [&] { return window->tabCount() == 1 && session->views().size() == 1; }));
  CHECK(geckoView(window, 0) == a && a->documentUrl() == bookmarked);

  std::cout << "PASS Gecko bookmark editor saves and removes the committed "
               "document while preserving Quick Access"
            << std::endl;
  // A legacy host without internal-document-v1 retains an empty tab,
  // reports unsupported, and never claims a native internal-document binding.
  window->addNewTab(QUrl(QStringLiteral("dalinira://newtab/")));
  GeckoEngineView *b = geckoView(window, 1);
  CHECK(b && waitUntil([&] { return !b->hostTabId().isEmpty(); }));
  CHECK(waitUntil([&] {
    return b->status().contains(QStringLiteral("does not support"));
  }));
  CHECK(!session->supportsInternalDocuments() &&
        b->hostTabId() != a->hostTabId() && b->url().isEmpty() &&
        session->views().size() == 2);
  // Selecting a tab selects its host tab.
  window->switchTab(0);
  CHECK(waitUntil([&] { return session->activeTabId() == a->hostTabId(); }));
  window->switchTab(1);
  CHECK(waitUntil([&] { return session->activeTabId() == b->hostTabId(); }));
  std::cout << "PASS tabs bind host tabs; switching selects them" << std::endl;

  // Navigation before the host tab exists waits for it, in order.
  window->addNewTab(QUrl(QStringLiteral("http://fake.test/q1")));
  GeckoEngineView *c = geckoView(window, 2);
  CHECK(c && c->hostTabId().isEmpty());
  c->load(QUrl(QStringLiteral("http://fake.test/q2")));
  c->load(QUrl(QStringLiteral("http://fake.test/q3")));
  CHECK(waitUntil([&] {
    return c->url() == QUrl(QStringLiteral("http://fake.test/q3")) &&
           !c->isLoading();
  }));
  CHECK(waitUntil([&] { return c->canGoBack(); }));
  CHECK(waitUntil([&] {
    return window->tabInfo(2).url ==
           QUrl(QStringLiteral("http://fake.test/q3"));
  }));
  c->back();
  CHECK(waitUntil(
      [&] { return c->url() == QUrl(QStringLiteral("http://fake.test/q2")); }));
  std::cout << "PASS queued navigation and history" << std::endl;

  // B1: what Gecko lacks is disabled (saying why), hidden or refused, never
  // a silent no-op. Tab c (a web page) is the current tab.
  {
    using dalinira::engine::EngineCapability;
    CHECK(window->tabStrip()->currentIndex() == 2 &&
          window->currentEngineView() == c);
    for (const EngineCapability capability :
         {EngineCapability::Print, EngineCapability::PrintToPdf,
          EngineCapability::PageSave, EngineCapability::Translation,
          EngineCapability::DevTools, EngineCapability::PrivateProfile,
          EngineCapability::Downloads})
      CHECK(!window->currentEngineSupports(capability));
    CHECK(window->currentEngineSupports(EngineCapability::Navigation));
    struct Item {
      bool enabled;
      QString toolTip;
    };
    const auto menuItems = [&](const std::function<void()> &open) {
      auto items = std::make_shared<QHash<QString, Item>>();
      auto inspected = std::make_shared<bool>(false);
      QTimer::singleShot(50, window, [items, inspected] {
        if (auto *menu =
                qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
          for (QAction *action : menu->actions())
            if (!action->objectName().isEmpty())
              items->insert(action->objectName(),
                            {action->isEnabled(), action->toolTip()});
          menu->close();
        }
        *inspected = true;
      });
      open();
      CHECK(waitUntil([&] { return *inspected; }));
      return *items;
    };
    const QString why = I18n::text(QStringLiteral("common.unavailable_engine"));
    const auto unavailable = [&](const QHash<QString, Item> &items,
                                 const QString &name) {
      return items.contains(name) && !items.value(name).enabled &&
             items.value(name).toolTip == why;
    };
    const auto page =
        menuItems([&] { window->showPageContextMenu(QPoint(100, 100)); });
    CHECK(unavailable(page, QStringLiteral("contextPrintAction")) &&
          unavailable(page, QStringLiteral("contextSavePageAction")) &&
          unavailable(page, QStringLiteral("contextTranslatePageAction")) &&
          !page.contains(QStringLiteral("contextInspectAction")));
    const auto main = menuItems([&] { window->showMainMenu(); });
    CHECK(unavailable(main, QStringLiteral("printPageAction")) &&
          unavailable(main, QStringLiteral("printPdfAction")) &&
          unavailable(main, QStringLiteral("savePageAction")) &&
          unavailable(main, QStringLiteral("translatePageAction")));
    const auto link = menuItems([&] {
      window->showLinkContextMenu(
          QUrl(QStringLiteral("http://fake.test/linked")),
          QStringLiteral("Link"), QPoint(100, 100));
    });
    CHECK(unavailable(link, QStringLiteral("contextSaveLinkAction")) &&
          !link.contains(QStringLiteral("contextOpenLinkIncognitoAction")) &&
          !link.contains(QStringLiteral("contextInspectAction")));
    // The shortcut paths (Ctrl+P, Ctrl+S, Save as PDF) open no dialog for a
    // file the engine would never write; Translate opens no bubble.
    bool dialogShown = false;
    QTimer guard;
    QObject::connect(&guard, &QTimer::timeout, window, [&] {
      if (QWidget *modal = QApplication::activeModalWidget()) {
        dialogShown = true;
        modal->close();
      }
    });
    guard.start(20);
    window->printCurrentPage();
    window->printCurrentPageToPdf();
    window->saveCurrentPage();
    window->showTranslatePopup();
    for (int i = 0; i < 20; ++i)
      QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    guard.stop();
    CHECK(!dialogShown && !QApplication::activePopupWidget());
    for (QWidget *widget : window->findChildren<QWidget *>())
      CHECK(!(widget->inherits("TranslateBubblePopup") && widget->isVisible()));
    // Sleep: tab a is in the background; Gecko has no sleeping yet.
    auto *perf = tabManager.performanceManager();
    CHECK(!perf->canSleepNow(window->tabInfo(0).uuid) &&
          !window->sleepTabAt(0) && !window->isTabSleeping(0));
    CHECK(perf->metadata(window->tabInfo(0).uuid).lifecycleState ==
          dalinira::TabLifecycleState::Active);
  }
  std::cout << "PASS B1: Gecko's missing "
               "print/PDF/save/translate/devtools/private/download/sleep are "
               "disabled or refused"
            << std::endl;

  // Unlike the old timer-closed menu probes, keep popups open across host
  // events. These verify Qt lifetime semantics, not foreign-window X11 grabs.
  {
    QTimer watchdog;
    watchdog.setSingleShot(true);
    QObject::connect(&watchdog, &QTimer::timeout, window, [] {
      if (auto *popup = QApplication::activePopupWidget())
        popup->close();
    });
    watchdog.start(1000);
    window->showPageContextMenu(c->mapToGlobal(QPoint(40, 30)));
    CHECK(watchdog.isActive()); // no nested exec waiting for the watchdog
    watchdog.stop();
    QPointer<QMenu> first =
        qobject_cast<QMenu *>(QApplication::activePopupWidget());
    CHECK(first && first->isVisible());
    window->showSelectionContextMenu(QStringLiteral("lifecycle selection"),
                                     c->mapToGlobal(QPoint(70, 60)));
    QPointer<QMenu> second =
        qobject_cast<QMenu *>(QApplication::activePopupWidget());
    CHECK(second && second != first && (!first || !first->isVisible()));
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(second, &escape);
    CHECK(!second || !second->isVisible());

    window->showSelectionContextMenu(QStringLiteral("copied by menu"),
                                     c->mapToGlobal(QPoint(70, 60)));
    QPointer<QMenu> actionMenu =
        qobject_cast<QMenu *>(QApplication::activePopupWidget());
    CHECK(actionMenu && !actionMenu->actions().isEmpty());
    actionMenu->setActiveAction(actionMenu->actions().first());
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(actionMenu, &enter);
    CHECK(QGuiApplication::clipboard()->text() ==
          QLatin1String("copied by menu"));
    CHECK(!actionMenu || !actionMenu->isVisible());

    window->showPageContextMenu(c->mapToGlobal(QPoint(40, 30)));
    QPointer<QMenu> switching =
        qobject_cast<QMenu *>(QApplication::activePopupWidget());
    window->switchTab(0);
    CHECK(switching && !switching->isVisible());
    window->switchTab(2);
    CHECK(waitUntil([&] { return session->activeTabId() == c->hostTabId(); }));
    window->showPageContextMenu(c->mapToGlobal(QPoint(40, 30)));
    QPointer<QMenu> navigating =
        qobject_cast<QMenu *>(QApplication::activePopupWidget());
    c->reload();
    CHECK(waitUntil([&] { return !navigating || !navigating->isVisible(); }));
    CHECK(waitUntil([&] { return !c->isLoading(); }));
    std::cout << "PASS Gecko menu lifetime: asynchronous replacement, Escape, "
                 "action, tab switch and navigation"
              << std::endl;
  }

  // context-menu-v1: the host's right-click reports open this window's own
  // native menus, only for the shown tab's current document; a menu's links
  // go through the address bar's Adult Protection check on Gecko.
  {
    using dalinira::engine::EngineView;
    CHECK(session->supportsContextMenu());
    CHECK(window->tabStrip()->currentIndex() == 2 &&
          window->currentEngineView() == c);
    struct Seen {
      QString kind;
      QUrl url;
      QString text;
      QPoint pos;
    };
    QList<Seen> seen;
    for (GeckoEngineView *view : {a, c}) {
      QObject::connect(
          view, &EngineView::linkContextMenuRequested, window,
          [&](const QUrl &url, const QString &text, const QPoint &pos) {
            seen.append({"link", url, text, pos});
          });
      QObject::connect(view, &EngineView::selectionContextMenuRequested, window,
                       [&](const QString &text, const QPoint &pos) {
                         seen.append({"selection", {}, text, pos});
                       });
      QObject::connect(
          view, &EngineView::pageContextMenuRequested, window,
          [&](const QPoint &pos) { seen.append({"page", {}, {}, pos}); });
    }
    // Every native menu that opens is recorded and closed (one action may be
    // chosen first).
    QList<QStringList> menus;
    QString choose;
    QTimer closer;
    closer.setInterval(20);
    QObject::connect(&closer, &QTimer::timeout, window, [&] {
      auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      if (!menu)
        return;
      QStringList names;
      QAction *chosen = nullptr;
      for (QAction *action : menu->actions()) {
        names << (action->objectName().isEmpty() ? action->text()
                                                 : action->objectName());
        if (!choose.isEmpty() && action->text().startsWith(choose))
          chosen = action;
      }
      menus.append(names);
      choose.clear();
      menu->close();
      if (chosen)
        chosen->trigger();
    });
    closer.start();
    const auto report = [&](GeckoEngineView *view, const QJsonObject &fields) {
      GeckoRequest *request =
          session->submit(QStringLiteral("test_context_menu"),
                          {{"tabId", view->hostTabId()}, {"event", fields}});
      return waitUntil(
          [&] { return request->status() == QLatin1String("completed"); });
    };
    const auto quiet = [&](int seenBefore, int menusBefore) {
      QElapsedTimer settle;
      settle.start();
      waitUntil([&] { return settle.elapsed() >= 300; });
      return seen.size() == seenBefore && menus.size() == menusBefore;
    };

    CHECK(report(c, {{"kind", "page"}, {"x", 40}, {"y", 30}}));
    CHECK(waitUntil([&] { return seen.size() == 1 && menus.size() == 1; }));
    CHECK(seen.last().kind == QLatin1String("page") &&
          seen.last().pos == c->mapToGlobal(QPoint(40, 30)));
    CHECK(menus.last().contains(QStringLiteral("contextSavePageAction")) &&
          menus.last().contains(QStringLiteral("contextTranslatePageAction")));
    CHECK(report(c, {{"kind", "link"},
                     {"linkUrl", "https://fake.test/linked?x=1"},
                     {"linkText", "Linked page"},
                     {"x", 5},
                     {"y", 6}}));
    CHECK(waitUntil([&] { return seen.size() == 2 && menus.size() == 2; }));
    CHECK(seen.last().kind == QLatin1String("link") &&
          seen.last().url ==
              QUrl(QStringLiteral("https://fake.test/linked?x=1")) &&
          seen.last().text == QLatin1String("Linked page") &&
          seen.last().pos == c->mapToGlobal(QPoint(5, 6)));
    CHECK(menus.last().contains(QStringLiteral("contextSaveLinkAction")));
    CHECK(report(c, {{"kind", "selection"},
                     {"selectionText", "  chosen words "},
                     {"x", 7},
                     {"y", 8}}));
    CHECK(waitUntil([&] { return seen.size() == 3 && menus.size() == 3; }));
    CHECK(seen.last().kind == QLatin1String("selection") &&
          seen.last().text == QLatin1String("chosen words"));
    // A position outside the view is kept inside it.
    CHECK(report(c, {{"kind", "page"}, {"x", 65535}, {"y", 65535}}));
    CHECK(waitUntil([&] { return seen.size() == 4 && menus.size() == 4; }) &&
          seen.last().pos == c->mapToGlobal(QPoint(qMax(0, c->width() - 1),
                                                   qMax(0, c->height() - 1))));
    std::cout << "PASS context menus: page, link and selection reports open "
                 "the window's native menus"
              << std::endl;

    // Never the wrong tab or document: another tab's report, a stale document
    // (after a navigation), a closed tab.
    int seenBefore = seen.size(), menusBefore = menus.size();
    CHECK(report(
        c, {{"tabId", a->hostTabId()},
            {"documentId", session->view(a->hostTabId())->documentId()}}));
    CHECK(quiet(seenBefore, menusBefore));
    const QString previousDocument =
        session->view(c->hostTabId())->documentId();
    c->load(QUrl(QStringLiteral("http://fake.test/after-menu")));
    CHECK(waitUntil([&] {
      return session->view(c->hostTabId())->documentId() != previousDocument &&
             !c->isLoading();
    }));
    CHECK(report(c, {{"documentId", previousDocument}}));
    CHECK(quiet(seenBefore, menusBefore));
    CHECK(report(c, {{"documentId", "123456789"}}));
    CHECK(quiet(seenBefore, menusBefore));
    window->addNewTab(QUrl(QStringLiteral("http://fake.test/menu-closing")));
    GeckoEngineView *d = geckoView(window, window->tabCount() - 1);
    CHECK(d && waitUntil([&] {
            return !d->hostTabId().isEmpty() && !d->isLoading();
          }));
    const QString closedHostTab = d->hostTabId();
    window->closeTab(window->tabCount() - 1);
    CHECK(waitUntil([&] { return !session->view(closedHostTab); }));
    GeckoRequest *afterClose =
        session->submit(QStringLiteral("test_context_menu"),
                        {{"tabId", closedHostTab}, {"event", QJsonObject{}}});
    CHECK(waitUntil([&] {
      return afterClose->status() != QLatin1String("sent") &&
             afterClose->status() != QLatin1String("queued");
    }));
    CHECK(afterClose->status() != QLatin1String("completed") &&
          quiet(seenBefore, menusBefore));
    window->switchTab(indexOfHostTab(window, c->hostTabId()));
    CHECK(waitUntil([&] {
      return window->currentEngineView() == c &&
             session->activeTabId() == c->hostTabId();
    }));
    std::cout << "PASS context menus: other tab, stale document and closed tab "
                 "open nothing"
              << std::endl;

    // "Open link in new tab": a safe link opens; a blocked one opens the
    // blocked page, and Gecko is never asked for it.
    QSet<quint64> baseTabs;
    for (const auto &tab : window->allTabs())
      baseTabs.insert(tab.id);
    const qsizetype baseViews = session->views().size();
    const QString adultHost = QStringLiteral("adult-menu.fake.test");
    // Off by default for a new profile since 2026-12-20: this checks the
    // blocking itself, so the protection is turned on.
    profileService.setAdultContentProtectionEnabled(true);
    dalinira::core::AdultContentProtectionService::instance().addDomain(
        adultHost);
    CHECK(
        dalinira::core::AdultContentProtectionService::instance().isBlockedHost(
            adultHost));
    const QString openTab = I18n::text(QStringLiteral("context.open_link_tab"));
    // The new tab's URL, or an invalid one when no tab opened.
    const auto openFromMenu = [&](const QString &link) {
      // The menu belongs to the shown tab: an opened link selects its new tab.
      window->switchTab(indexOfHostTab(window, c->hostTabId()));
      if (!waitUntil([&] {
            return window->currentEngineView() == c &&
                   session->activeTabId() == c->hostTabId();
          }))
        return QUrl(QStringLiteral("invalid:not-shown"));
      QSet<quint64> before;
      for (const auto &tab : window->allTabs())
        before.insert(tab.id);
      choose = openTab;
      if (!report(c, {{"kind", "link"}, {"linkUrl", link}, {"linkText", "x"}}))
        return QUrl(QStringLiteral("invalid:no-report"));
      if (!waitUntil([&] { return window->tabCount() == before.size() + 1; }))
        return QUrl(QStringLiteral("invalid:no-tab"));
      QElapsedTimer settle;
      settle.start();
      waitUntil([&] { return settle.elapsed() >= 500; });
      for (const auto &tab : window->allTabs())
        if (!before.contains(tab.id))
          return tab.url; // inserted next to the current tab
      return QUrl(QStringLiteral("invalid:not-found"));
    };
    CHECK(openFromMenu(QStringLiteral("http://fake.test/opened-from-menu")) ==
          QUrl(QStringLiteral("http://fake.test/opened-from-menu")));
    // As a typed blocked address on Gecko: the blocked page, never a host load.
    const QUrl blockedTab = openFromMenu(QStringLiteral("https://") +
                                         adultHost + QStringLiteral("/page"));
    std::cout << "context menu: blocked link opened as "
              << blockedTab.toString().toStdString() << std::endl;
    CHECK(blockedTab.scheme() != QLatin1String("invalid") &&
          blockedTab.host() != adultHost);
    CHECK(blockedTab == QUrl(QStringLiteral("dalinira://blocked/adult")) ||
          blockedTab.isEmpty());
    for (GeckoSessionView *view : session->views())
      CHECK(!view->url().host().contains(adultHost));
    closer.stop();
    for (int i = window->tabCount() - 1; i >= 0; --i)
      if (!baseTabs.contains(window->allTabs().at(i).id))
        window->closeTab(i);
    CHECK(waitUntil([&] { return session->views().size() == baseViews; }));
    std::cout
        << "PASS context menus: opened links keep Adult Protection on Gecko"
        << std::endl;
    window->switchTab(indexOfHostTab(window, c->hostTabId()));
    CHECK(waitUntil([&] {
      return window->currentEngineView() == c &&
             session->activeTabId() == c->hostTabId();
    }));
  }

  // A page-opened tab becomes a tab of this window, bound to that host tab.
  const int beforePopup = window->tabCount();
  a->load(QUrl(QStringLiteral("http://fake.test/open-popup")));
  CHECK(waitUntil([&] { return window->tabCount() == beforePopup + 1; }));
  GeckoEngineView *popup = geckoView(window, window->tabCount() - 1);
  CHECK(popup && waitUntil([&] {
          return popup->url() == QUrl(QStringLiteral("http://fake.test/popup"));
        }));
  const QString popupHostTab = popup->hostTabId();
  CHECK(session->views().size() == 4);
  // Closing a clean tab closes its host tab.
  window->closeTab(indexOfHostTab(window, popupHostTab));
  CHECK(waitUntil([&] {
    return window->tabCount() == beforePopup && !session->view(popupHostTab);
  }));
  std::cout << "PASS page-opened tab adopted; closing a tab closes its host tab"
            << std::endl;

  // Unsaved changes: the user decides; cancelled keeps the tab and its page.
  c->load(QUrl(QStringLiteral("http://fake.test/dirty")));
  CHECK(waitUntil([&] {
    return session->view(c->hostTabId()) &&
           session->view(c->hostTabId())->hasBeforeUnload();
  }));
  const QString dirtyHostTab = c->hostTabId();
  const int tabsBefore = window->tabCount();
  window->closeTab(indexOfHostTab(window, dirtyHostTab));
  CHECK(waitUntil([&] { return asked == 1; }));
  QThread::msleep(100);
  QCoreApplication::processEvents();
  CHECK(window->tabCount() == tabsBefore && session->view(dirtyHostTab) &&
        indexOfHostTab(window, dirtyHostTab) >= 0);
  discard = true;
  window->closeTab(indexOfHostTab(window, dirtyHostTab));
  CHECK(waitUntil([&] {
    return asked == 2 && window->tabCount() == tabsBefore - 1 &&
           !session->view(dirtyHostTab);
  }));
  std::cout << "PASS guarded close: cancelled, then confirmed" << std::endl;

  // A content process crash: the tab says so; reload recovers the page.
  const qint64 victim = b->contentProcessId();
  CHECK(victim > 0);
  const int bIndex = indexOfHostTab(window, b->hostTabId());
  CHECK(::kill(static_cast<pid_t>(victim), SIGKILL) == 0);
  CHECK(waitUntil([&] { return b->isCrashed(); }));
  CHECK(waitUntil([&] {
    return window->tabInfo(bIndex).title ==
           dalinira::i18n::I18n::text(QStringLiteral("tab.process_terminated"));
  }));
  b->reload();
  CHECK(waitUntil([&] {
    return !b->isCrashed() && b->contentProcessId() > 0 &&
           b->contentProcessId() != victim;
  }));
  std::cout << "PASS crash shown; reload recovers" << std::endl;

  // Reorder must retain the actual live logical view/document, not recreate it.
  const QString reorderTab = b->hostTabId();
  const QString reorderDocument = session->view(reorderTab)->documentId();
  const int reorderFrom = indexOfHostTab(window, reorderTab);
  window->moveTab(reorderFrom, 0);
  CHECK(indexOfHostTab(window, reorderTab) == 0 && geckoView(window, 0) == b);
  CHECK(session->view(reorderTab)->documentId() == reorderDocument);
  window->moveTab(0, reorderFrom);
  CHECK(session->view(reorderTab)->documentId() == reorderDocument);
  // An unknown drag ID must not resolve through the current-tab fallback into
  // moving Gecko into another top-level, even though the ID itself is absent.
  auto *transferDestination = new BrowserWindow(services);
  const int sourceCount = window->tabCount(),
            destinationCount = transferDestination->tabCount();
  CHECK(!window->transferTabTo(0, transferDestination, -1));
  CHECK(window->tabCount() == sourceCount &&
        transferDestination->tabCount() == destinationCount);
  CHECK(session->view(reorderTab)->documentId() == reorderDocument);
  delete transferDestination;
  std::cout << "PASS Gecko reorder preserves native identity; stale transfer "
               "fallback retains ownership"
            << std::endl;

  // One window: Gecko tabs stay in it; a new window is a new tab here.
  CHECK(!window->canMoveTabToAnotherWindow(window->tabInfo(0).id));
  const int beforeNewWindow = window->tabCount();
  CHECK(window->openNewWindow(
            QUrl(QStringLiteral("http://fake.test/window"))) == window);
  CHECK(window->tabCount() == beforeNewWindow + 1);
  std::cout << "PASS one window" << std::endl;

  // The keyboard. "test_key" types into the host's active tab as a keyboard
  // would; a browser shortcut runs the window's action once, any other key
  // reaches the page (whose title lists what it received).
  const auto finished = [](GeckoRequest *request) {
    CHECK(waitUntil([&] { return request->isFinished(); }));
    return request->status();
  };
  const auto type = [&](const QString &key, const QStringList &modifiers) {
    CHECK(finished(session->submit(
              QStringLiteral("test_key"),
              {{QStringLiteral("tabId"), session->activeTabId()},
               {QStringLiteral("key"), key},
               {QStringLiteral("code"), QString()},
               {QStringLiteral("modifiers"),
                QJsonArray::fromStringList(modifiers)}})) ==
          QStringLiteral("completed"));
  };
  const auto settle = [] {
    // Room for a second (wrong) action to run.
    for (int i = 0; i < 20; ++i) {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
      QThread::msleep(5);
    }
  };
  const auto current = [&] {
    return qobject_cast<GeckoEngineView *>(window->currentEngineView());
  };
  const auto hostActive = [&](GeckoEngineView *view) {
    return waitUntil([&] {
      return view && current() == view &&
             session->activeTabId() == view->hostTabId();
    });
  };
  const QStringList ctrl{QStringLiteral("Control")};
  window->activateWindow();
  window->switchTab(indexOfHostTab(window, a->hostTabId()));
  CHECK(hostActive(a));

  // Ctrl+T: one more tab each time, in this window; the page stays selected.
  int tabs = window->tabCount();
  for (int added = 1; added <= 2; ++added) {
    type(QStringLiteral("t"), ctrl);
    CHECK(waitUntil([&] { return window->tabCount() == tabs + added; }));
    settle();
    CHECK(window->tabCount() == tabs + added && hostActive(a));
  }
  // Ctrl+W on each new tab closes it (and only it).
  for (int added = 2; added >= 1; --added) {
    window->switchTab(tabs + added - 1);
    GeckoEngineView *opened = current();
    CHECK(opened && opened != a &&
          waitUntil([&] { return !opened->hostTabId().isEmpty(); }) &&
          hostActive(opened));
    type(QStringLiteral("w"), ctrl);
    CHECK(waitUntil([&] { return window->tabCount() == tabs + added - 1; }));
    settle();
    CHECK(window->tabCount() == tabs + added - 1 &&
          indexOfHostTab(window, a->hostTabId()) >= 0);
  }
  std::cout << "PASS Ctrl+T and Ctrl+W from the page: one action each"
            << std::endl;

  // Ctrl+Tab and Ctrl+Shift+Tab go to the next and previous tab.
  window->switchTab(indexOfHostTab(window, a->hostTabId()));
  CHECK(hostActive(a));
  const int aIndex = indexOfHostTab(window, a->hostTabId());
  GeckoEngineView *next = geckoView(window, (aIndex + 1) % window->tabCount());
  type(QStringLiteral("Tab"), ctrl);
  CHECK(hostActive(next));
  type(QStringLiteral("Tab"),
       {QStringLiteral("Control"), QStringLiteral("Shift")});
  CHECK(hostActive(a));
  std::cout << "PASS Ctrl+Tab and Ctrl+Shift+Tab from the page" << std::endl;

  // Ctrl+R reloads the page; Alt+Left goes back.
  int reloads = 0;
  QObject::connect(
      session, &GeckoSession::requestFinished, &app,
      [&](const QString &, const QString &, const QJsonObject &reply) {
        if (reply.value(QStringLiteral("command")).toString() ==
            QLatin1String("reload"))
          ++reloads;
      });
  // (The fake host's one content process crashed every tab above: recover this
  // one.)
  if (a->isCrashed())
    a->reload();
  CHECK(waitUntil([&] { return !a->isCrashed(); }));
  type(QStringLiteral("r"), ctrl);
  CHECK(waitUntil([&] { return reloads == 1; }));
  const QUrl beforeA2 = a->url();
  a->load(QUrl(QStringLiteral("http://fake.test/a2")));
  CHECK(waitUntil([&] {
    return a->url() == QUrl(QStringLiteral("http://fake.test/a2")) &&
           a->canGoBack();
  }));
  type(QStringLiteral("ArrowLeft"), {QStringLiteral("Alt")});
  CHECK(waitUntil([&] { return a->url() == beforeA2; }));
  settle();
  CHECK(reloads == 1);
  std::cout << "PASS Ctrl+R and Alt+Left from the page" << std::endl;

  // History that grows without a URL change still reaches the toolbar.
  {
    auto *back = window->findChild<QToolButton *>(QStringLiteral("backBtn"));
    CHECK(back && window->currentEngineView() == a);
    for (int i = 0; i < 8 && a->canGoBack(); ++i) {
      const QUrl before = a->url();
      a->back();
      CHECK(waitUntil([&] { return a->url() != before; }));
    }
    CHECK(waitUntil([&] { return !a->canGoBack() && !back->isEnabled(); }));
    const QUrl start = a->url();
    session->submit(QStringLiteral("test_history_entry"),
                    {{"tabId", a->hostTabId()}});
    CHECK(waitUntil([&] { return a->canGoBack() && back->isEnabled(); }));
    CHECK(a->url() == start);
    std::cout
        << "PASS history-only state changes update the toolbar's Back button"
        << std::endl;
  }

  // Other keys are the page's: text and the reserved editing keys.
  type(QStringLiteral("c"), ctrl);
  type(QStringLiteral("x"), {});
  CHECK(
      waitUntil([&] { return a->title() == QStringLiteral("keys:Ctrl+C,X"); }));
  CHECK(window->tabCount() == tabs);
  // Ctrl+L: the address bar takes the keyboard; the page gets it back.
  auto *omnibox = window->findChild<QLineEdit *>(QStringLiteral("omnibox"));
  CHECK(omnibox);
  a->setFocus();
  CHECK(waitUntil([&] { return a->hasFocus(); }));
  type(QStringLiteral("l"), ctrl);
  CHECK(waitUntil([&] { return omnibox->hasFocus(); }));
  a->setFocus();
  CHECK(waitUntil([&] { return a->hasFocus(); }));
  std::cout << "PASS page keys stay the page's; Ctrl+L focuses the address bar"
            << std::endl;

  // Reports for a tab that is not the visible active one are dropped (a key
  // pressed just before a tab switch); so are reports while the window is
  // hidden.
  GeckoEngineView *background = next;
  CHECK(background != a && session->activeTabId() == a->hostTabId());
  int sentBackground = 0;
  QObject::connect(session, &GeckoSession::shortcutPressed, &app,
                   [&] { ++sentBackground; });
  background->load(
      QUrl(QStringLiteral("http://fake.test/shortcut-from-background")));
  CHECK(waitUntil([&] { return sentBackground == 1; }));
  settle();
  CHECK(window->tabCount() == tabs);
  window->hide();
  type(QStringLiteral("t"), ctrl);
  CHECK(waitUntil([&] { return sentBackground == 2; }));
  settle();
  CHECK(window->tabCount() == tabs);
  window->show();
  window->activateWindow();
  std::cout << "PASS shortcuts of a background tab or hidden window are dropped"
            << std::endl;

  // Rebinding takes effect at once: the old key goes to the page, the new one
  // works.
  int published = 0;
  QObject::connect(router, &GeckoShortcutRouter::shortcutsPublished, &app,
                   [&] { ++published; });
  CHECK(shortcutService
            .setShortcut(QStringLiteral("tabs.new"),
                         keys(Qt::CTRL | Qt::SHIFT | Qt::Key_Y))
            .ok());
  CHECK(waitUntil([&] { return published == 1; }));
  CHECK(!router->hostShortcuts().contains(QStringLiteral("Ctrl+T")) &&
        router->hostShortcuts().contains(QStringLiteral("Ctrl+Shift+Y")));
  type(QStringLiteral("t"), ctrl);
  CHECK(waitUntil(
      [&] { return a->title() == QStringLiteral("keys:Ctrl+C,X,Ctrl+T"); }));
  CHECK(window->tabCount() == tabs);
  type(QStringLiteral("Y"),
       {QStringLiteral("Control"), QStringLiteral("Shift")});
  CHECK(waitUntil([&] { return window->tabCount() == tabs + 1; }));
  settle();
  CHECK(window->tabCount() == tabs + 1);
  CHECK(current() == a);
  window->switchTab(tabs);
  GeckoEngineView *rebound = current();
  CHECK(rebound && waitUntil([&] { return !rebound->hostTabId().isEmpty(); }) &&
        hostActive(rebound));
  type(QStringLiteral("w"), ctrl);
  CHECK(waitUntil([&] { return window->tabCount() == tabs; }));
  shortcutService.resetShortcut(QStringLiteral("tabs.new"));
  CHECK(waitUntil([&] {
    return published == 2 &&
           router->hostShortcuts().contains(QStringLiteral("Ctrl+T"));
  }));
  std::cout << "PASS rebinding takes effect in the page at once" << std::endl;

  // M3-B6 (fake host): zoom, find, favicons, permissions and downloads, as
  // BrowserWindow and the session see them. Host events are injected exactly
  // as the IPC server delivers validated events.
  {
    CHECK(session->supportsCoreFeatures());
    window->addNewTab(
        QUrl(QStringLiteral("http://fake.test/alpha-beta-alpha-gamma")));
    GeckoEngineView *core = current();
    CHECK(core && waitUntil([&] {
            return !core->hostTabId().isEmpty() &&
                   !session->view(core->hostTabId())->documentId().isEmpty();
          }) &&
          hostActive(core));
    const QString coreTab = core->hostTabId();
    const auto inject = [&](QJsonObject event) {
      if (!event.contains("tabId"))
        event.insert("tabId", coreTab);
      GeckoSessionTestAccess::receive(session, session->generation(), event);
    };
    const auto document = [&] { return session->view(coreTab)->documentId(); };
    QList<QJsonObject> replies;
    QJsonObject lastFind;
    auto replyWatch = QObject::connect(
        session, &GeckoSession::requestFinished, &app,
        [&](const QString &, const QString &status, const QJsonObject &reply) {
          QJsonObject r = reply;
          r.insert("status", status);
          replies.append(r);
        });
    auto sentWatch = QObject::connect(
        session, &GeckoSession::requestSent, &app, [&](const QString &id) {
          const auto m = GeckoSessionTestAccess::pending(session, id);
          if (m.value("type") == QLatin1String("find"))
            lastFind = m;
        });
    const auto reply = [&](const char *command) {
      for (auto it = replies.crbegin(); it != replies.crend(); ++it)
        if (it->value("command") == QLatin1String(command))
          return *it;
      return QJsonObject{};
    };

    // Zoom: the window's shortcuts reach Gecko through the host; per tab;
    // clamped to Gecko's range; the host's applied factor wins.
    CHECK(window->triggerBrowserAction(QStringLiteral("zoom.in")));
    CHECK(waitUntil([&] {
      return std::abs(reply("set_zoom").value("zoom").toDouble() - 1.1) < 1e-9;
    }));
    CHECK(std::abs(core->zoomFactor() - 1.1) < 1e-9);
    core->setZoomFactor(12.0);
    CHECK(waitUntil([&] {
            return reply("set_zoom").value("zoom").toDouble() == 5.0;
          }) &&
          core->zoomFactor() == 5.0);
    core->setZoomFactor(0.01);
    CHECK(waitUntil([&] {
            return reply("set_zoom").value("zoom").toDouble() == 0.3;
          }) &&
          core->zoomFactor() == 0.3);
    CHECK(window->triggerBrowserAction(QStringLiteral("zoom.reset")));
    CHECK(waitUntil([&] {
            return reply("set_zoom").value("zoom").toDouble() == 1.0;
          }) &&
          core->zoomFactor() == 1.0);
    CHECK(a->zoomFactor() == 1.0);
    std::cout << "PASS zoom shortcuts reach Gecko per tab, clamped to 30-500 %"
              << std::endl;

    // Find: next/previous wrap; a result of an older search or another
    // document is ignored.
    int findActive = -1, findTotal = -1;
    auto findWatch = QObject::connect(core, &EngineView::findResultFound, &app,
                                      [&](int active, int total) {
                                        findActive = active;
                                        findTotal = total;
                                      });
    core->findText(QStringLiteral("alpha"), true, false);
    CHECK(waitUntil([&] { return findActive == 1 && findTotal == 2; }) &&
          !lastFind.value("again").toBool());
    core->findText(QStringLiteral("alpha"), true, false);
    CHECK(waitUntil([&] { return findActive == 2 && findTotal == 2; }) &&
          lastFind.value("again").toBool());
    core->findText(QStringLiteral("alpha"), true, false);
    CHECK(waitUntil([&] { return findActive == 1; }));
    core->findText(QStringLiteral("alpha"), false, false);
    CHECK(waitUntil([&] { return findActive == 2; }) &&
          lastFind.value("backwards").toBool());
    core->findText(QStringLiteral("zeta"), true, false);
    CHECK(waitUntil([&] { return findActive == 0 && findTotal == 0; }));
    findActive = findTotal = -1;
    const qint64 latest = lastFind.value("findSequence").toInteger();
    inject({{"type", "find-result"},
            {"documentId", document()},
            {"findSequence", latest - 1},
            {"current", 1},
            {"total", 9},
            {"found", true}});
    inject({{"type", "find-result"},
            {"documentId", "other-document"},
            {"findSequence", latest},
            {"current", 1},
            {"total", 9},
            {"found", true}});
    settle();
    CHECK(findActive == -1 && findTotal == -1);
    core->clearFind();
    CHECK(waitUntil([&] {
      return reply("find_clear").value("status") == QLatin1String("completed");
    }));
    inject({{"type", "find-result"},
            {"documentId", document()},
            {"findSequence", latest},
            {"current", 1},
            {"total", 9},
            {"found", true}});
    settle();
    CHECK(findActive == -1);
    QObject::disconnect(findWatch);
    std::cout << "PASS find next/previous through Gecko; stale and cleared "
                 "results ignored"
              << std::endl;

    // Favicons: only for the current document (or the next one, if it
    // arrived first); PNG within 64x64 only; a new document starts without.
    const QByteArray blue = pngBytes(16, Qt::blue);
    const auto favicon = [&](const QString &documentId, const QByteArray &png) {
      inject({{"type", "favicon"},
              {"documentId", documentId},
              {"png", QString::fromLatin1(png.toBase64())}});
    };
    favicon(QStringLiteral("another-document"), blue);
    settle();
    CHECK(core->icon().isNull());
    favicon(document(), pngBytes(100, Qt::red));
    favicon(document(), QByteArray("GIF89a") + QByteArray(64, '\0'));
    settle();
    CHECK(core->icon().isNull());
    favicon(document(), blue);
    CHECK(waitUntil([&] { return !core->icon().isNull(); }));
    const int coreIndex = window->indexOfEngineView(core);
    CHECK(coreIndex >= 0 && !window->tabInfo(coreIndex).icon.isNull());
    const qint64 shown = core->icon().cacheKey();
    favicon(QStringLiteral("previous-document"), pngBytes(16, Qt::green));
    settle();
    CHECK(core->icon().cacheKey() == shown);
    // Reported before the document's own state: shown once the state arrives.
    QJsonObject next = session->view(coreTab)->snapshot();
    next.insert("documentId", "next-document");
    favicon(QStringLiteral("next-document"), pngBytes(16, Qt::yellow));
    settle();
    CHECK(core->icon().cacheKey() == shown);
    inject(next);
    CHECK(waitUntil([&] {
      return !core->icon().isNull() && core->icon().cacheKey() != shown;
    }));
    core->load(
        QUrl(QStringLiteral("http://fake.test/alpha-beta-alpha-gamma-2")));
    CHECK(waitUntil([&] {
      return document() != QLatin1String("next-document") &&
             core->icon().isNull();
    }));
    std::cout << "PASS favicons bound to their document; stale, oversized and "
                 "non-PNG icons ignored"
              << std::endl;

    // Permissions: profile rules and per-tab session grants first, else
    // DaliNira's prompt for the requesting tab only; unsupported kinds denied.
    const auto bubble = [&] {
      return window->findChild<SitePermissionPromptBubble *>();
    };
    const auto prompting = [&] { return bubble() && bubble()->isVisible(); };
    const auto answers = [&] {
      int n = 0;
      for (const auto &r : replies)
        n += r.value("command") == QLatin1String("permission_response");
      return n;
    };
    const auto ask = [&](GeckoEngineView *view, const QString &kind,
                         const QString &origin) {
      const QString id = QUuid::createUuid().toString(QUuid::Id128);
      inject({{"type", "permission-request"},
              {"tabId", view->hostTabId()},
              {"documentId", session->view(view->hostTabId())->documentId()},
              {"permissionId", id},
              {"kind", kind},
              {"origin", origin}});
      return id;
    };
    // Camera C2: camera and microphone requests get the media prompt.
    C2FakeFrames c2Frames;
    C2FakeLevels c2Levels;
    window->setMediaPromptSourcesForTesting(&c2Frames, &c2Levels);
    const auto mediaBubble = [&] { return window->mediaPromptForTesting(); };
    const auto mediaPrompting = [&] { return mediaBubble() && mediaBubble()->isVisible(); };
    const auto anyPrompting = [&] { return prompting() || mediaPrompting(); };
    const auto mediaChoose = [&](bool allow, RememberDuration duration) {
      CHECK(mediaPrompting());
      mediaBubble()->setRememberForTest(duration);
      if (allow) mediaBubble()->clickAllowForTest();
      else mediaBubble()->clickBlockForTest();
    };
    const auto mediaDismiss = [&] {
      CHECK(mediaPrompting());
      QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
      QApplication::sendEvent(mediaBubble(), &esc);
    };
    const auto askMedia = [&](GeckoEngineView *view, const QString &kind, const QString &origin,
                              const QStringList &cameras, const QStringList &microphones) {
      const QString id = QUuid::createUuid().toString(QUuid::Id128);
      inject({{"type", "permission-request"},
              {"tabId", view->hostTabId()},
              {"documentId", session->view(view->hostTabId())->documentId()},
              {"permissionId", id},
              {"kind", kind},
              {"origin", origin},
              {"cameras", QJsonArray::fromStringList(cameras)},
              {"microphones", QJsonArray::fromStringList(microphones)}});
      return id;
    };
    int answered = answers();
    ask(core, QStringLiteral("geolocation"),
        QStringLiteral("https://maps.example"));
    CHECK(waitUntil(prompting) && answers() == answered);
    // Over a Gecko page (a foreign X window on X11) the prompt and the find
    // bar are native windows, marked to stay above the page.
    CHECK(bubble()->internalWinId() &&
          bubble()->property("daliniraNativeOverlay").toBool());
    CHECK(window->triggerBrowserAction(QStringLiteral("find.open")));
    auto *findBar =
        window->findChild<dalinira::desktop_tabs::FindBarWidget *>();
    CHECK(findBar && findBar->isVisible() && findBar->internalWinId() &&
          findBar->property("daliniraNativeOverlay").toBool());
    // Headless ordering/lifetime checks complement (not replace) the native
    // X11 sibling assertion. Stale presentation must not select an old view.
    for (int i = 0; i < 4; ++i) {
      window->switchTab(indexOfHostTab(window, a->hostTabId()));
      window->switchTab(window->indexOfEngineView(core));
    }
    CHECK(hostActive(core) &&
          waitUntil([&] { return core->isHostSelectionConfirmed(); }));
    CHECK(!gecko->surface()->present(a)); // inactive, stale presentation
    CHECK(findBar->isVisible() && prompting());
    window->hideFindBar();
    CHECK(!findBar->isVisible());
    emit bubble() -> choiceMade(SitePermissionChoice::AllowThisVisit);
    CHECK(waitUntil([&] { return answers() == answered + 1; }) &&
          reply("permission_response").value("granted").toBool() &&
          !reply("permission_response").value("remembered").toBool());
    CHECK(!prompting());
    ask(core, QStringLiteral("geolocation"),
        QStringLiteral("https://maps.example"));
    CHECK(waitUntil([&] { return answers() == answered + 2; }) &&
          reply("permission_response").value("granted").toBool() &&
          !prompting());
    ask(core, QStringLiteral("notifications"),
        QStringLiteral("https://news.example"));
    CHECK(waitUntil(prompting));
    emit bubble() -> choiceMade(SitePermissionChoice::Block);
    CHECK(waitUntil([&] { return answers() == answered + 3; }) &&
          !reply("permission_response").value("granted").toBool() &&
          reply("permission_response").value("remembered").toBool());
    CHECK(profileService.evaluatePermissionPolicy(
              QUrl(QStringLiteral("https://news.example")),
              SitePermission::PermissionType::Notifications) ==
          BrowserProfileService::OriginPolicyResult::Deny);
    ask(core, QStringLiteral("notifications"),
        QStringLiteral("https://news.example"));
    CHECK(waitUntil([&] { return answers() == answered + 4; }) &&
          !reply("permission_response").value("granted").toBool() &&
          reply("permission_response").value("remembered").toBool() &&
          !prompting());
    // Camera C1: the camera is asked for now; dismissing the prompt denies
    // without a rule.
    ask(core, QStringLiteral("camera"), QStringLiteral("https://cam.example"));
    CHECK(waitUntil(mediaPrompting) && !prompting() && answers() == answered + 4);
    mediaDismiss();
    CHECK(waitUntil([&] { return answers() == answered + 5; }) &&
          !reply("permission_response").value("granted").toBool() &&
          !reply("permission_response").value("remembered").toBool());
    // Another tab's request waits until that tab is selected; a request the
    // host withdrew (its document is gone) closes the prompt unanswered.
    window->switchTab(indexOfHostTab(window, a->hostTabId()));
    CHECK(hostActive(a));
    const QString waiting = ask(core, QStringLiteral("geolocation"),
                                QStringLiteral("https://elsewhere.example"));
    settle();
    CHECK(!prompting());
    window->switchTab(window->indexOfEngineView(core));
    CHECK(hostActive(core) && waitUntil(prompting));
    inject({{"type", "permission-cancelled"}, {"permissionId", waiting}});
    CHECK(waitUntil([&] { return !prompting(); }));
    settle();
    CHECK(answers() == answered + 5);
    ask(core, QStringLiteral("geolocation"),
        QStringLiteral("https://dismissed.example"));
    CHECK(waitUntil(prompting));
    emit bubble() -> choiceMade(SitePermissionChoice::Dismissed);
    CHECK(waitUntil([&] { return answers() == answered + 6; }) &&
          !reply("permission_response").value("granted").toBool() &&
          !reply("permission_response").value("remembered").toBool());
    CHECK(profileService.evaluatePermissionPolicy(
              QUrl(QStringLiteral("https://dismissed.example")),
              SitePermission::PermissionType::Geolocation) ==
          BrowserProfileService::OriginPolicyResult::Prompt);
    const QString stalePermission =
        ask(core, QStringLiteral("notifications"),
            QStringLiteral("https://stale.example"));
    CHECK(waitUntil(prompting));
    QJsonObject replacement = session->view(coreTab)->snapshot();
    replacement.insert("documentId", "replacement-permission-document");
    inject(replacement);
    CHECK(!core->hasCurrentPermission(stalePermission) && !prompting());
    emit bubble() -> choiceMade(SitePermissionChoice::AlwaysAllow);
    CHECK(profileService.evaluatePermissionPolicy(
              QUrl(QStringLiteral("https://stale.example")),
              SitePermission::PermissionType::Notifications) ==
          BrowserProfileService::OriginPolicyResult::Prompt);
    // A request already stale when received cannot even open a prompt.
    const QString staleId = QUuid::createUuid().toString(QUuid::Id128);
    inject({{"type", "permission-request"},
            {"documentId", "previous-document"},
            {"permissionId", staleId},
            {"kind", "notifications"},
            {"origin", "https://stale.example"}});
    settle();
    CHECK(!prompting() && !core->hasCurrentPermission(staleId));
    std::cout << "PASS stale permission documents cancel UI authority without "
                 "persisting a rule"
              << std::endl;
    // Restore an authoritative fake-host document after the explicit
    // identity injection; closing must still use the real native identity.
    core->load(QUrl(QStringLiteral("http://fake.test/permissions-complete")));
    CHECK(waitUntil([&] {
      return document() != QLatin1String("replacement-permission-document") &&
             !core->isLoading();
    }));

    // Meeting microphone (A1): DaliNira's prompt decides, the answer is
    // remembered as the profile's microphone rule, and the tab's capture
    // state drives its microphone indicator.
    answered = answers();
    ask(core, QStringLiteral("microphone"), QStringLiteral("https://meet.example"));
    CHECK(waitUntil(mediaPrompting));
    mediaChoose(true, RememberDuration::Forever);
    CHECK(waitUntil([&] { return answers() == answered + 1; }) &&
          reply("permission_response").value("granted").toBool() &&
          reply("permission_response").value("remembered").toBool());
    CHECK(profileService.evaluatePermissionPolicy(
              QUrl(QStringLiteral("https://meet.example")),
              SitePermission::PermissionType::MediaAudioCapture) ==
          BrowserProfileService::OriginPolicyResult::Allow);
    ask(core, QStringLiteral("microphone"), QStringLiteral("https://meet.example"));
    CHECK(waitUntil([&] { return answers() == answered + 2; }) &&
          reply("permission_response").value("granted").toBool() && !anyPrompting());
    const int micTabIndex = window->indexOfEngineView(core);
    CHECK(!window->tabActiveMicrophoneForTesting(micTabIndex));
    inject({{"type", "media-capture"}, {"tabId", core->hostTabId()}, {"microphone", true}, {"camera", false}});
    CHECK(waitUntil([&] { return window->tabActiveMicrophoneForTesting(micTabIndex); }));
    // As in Chrome, switching the microphone off in the site controls ends
    // the tab's running capture at once (host command stop_capture).
    const auto stops = [&] {
      int n = 0;
      for (const auto &r : replies) n += r.value("command") == QLatin1String("stop_capture");
      return n;
    };
    const int stopped = stops();
    window->toggleSiteControlsBubble();
    auto *siteControls = window->siteControlsBubble();
    CHECK(siteControls && siteControls->isMicrophoneRowVisible() && siteControls->microphoneSwitchEnabled());
    if (siteControls) siteControls->setMicrophoneSwitch(false);
    CHECK(waitUntil([&] { return stops() == stopped + 1; }));
    CHECK(reply("stop_capture").value("tabId").toString() == core->hostTabId());
    // The host reports the capture ended; "İzni sıfırla" then leaves no rule
    // and no capture, yet the row keeps its place while the bubble is open
    // (it used to vanish and slide "Çerezler" under the pointer).
    inject({{"type", "media-capture"}, {"tabId", core->hostTabId()}, {"microphone", false}, {"camera", false}});
    CHECK(waitUntil([&] { return !window->tabActiveMicrophoneForTesting(micTabIndex); }));
    if (siteControls) siteControls->triggerMicrophoneReset();
    CHECK(siteControls && siteControls->isMicrophoneRowVisible() &&
          siteControls->microphoneRowSubtitle() == QStringLiteral("Sor"));
    window->dismissSiteControlsBubble();
    window->toggleSiteControlsBubble();
    CHECK(siteControls && !siteControls->isMicrophoneRowVisible());  // reopened: nothing to show
    window->dismissSiteControlsBubble();
    CHECK(waitUntil([&] { return !window->tabActiveMicrophoneForTesting(micTabIndex); }));
    std::cout << "PASS Gecko microphone: prompt, remembered rule and capture indicator"
              << std::endl;

    // Camera C1: the camera alone, or with the microphone, is one question;
    // a combined answer is kept as both the camera and the microphone rule.
    {
      using Type = SitePermission::PermissionType;
      using Policy = BrowserProfileService::OriginPolicyResult;
      const auto policy = [&](const char *origin, Type type) {
        return profileService.evaluatePermissionPolicy(QUrl(QString::fromLatin1(origin)), type);
      };
      auto *chip = window->permissionChipForTesting();
      answered = answers();
      ask(core, QStringLiteral("camera"), QStringLiteral("https://cam-only.example"));
      CHECK(waitUntil(mediaPrompting) && chip && chip->mode() == OmniboxPermissionChip::Mode::Asking &&
            chip->text() == QStringLiteral("Kamera kullanılsın mı?"));
      mediaChoose(true, RememberDuration::Forever);
      CHECK(waitUntil([&] { return answers() == answered + 1; }) &&
            reply("permission_response").value("granted").toBool() &&
            reply("permission_response").value("remembered").toBool());
      CHECK(policy("https://cam-only.example", Type::MediaVideoCapture) == Policy::Allow &&
            policy("https://cam-only.example", Type::MediaAudioCapture) == Policy::Prompt);

      // "Kamera ve mikrofon kullanılsın mı?" — always allow writes both keys.
      ask(core, QStringLiteral("camera-microphone"), QStringLiteral("https://call.example"));
      CHECK(waitUntil(mediaPrompting) && chip &&
            chip->text() == QStringLiteral("Kamera ve mikrofon kullanılsın mı?"));
      mediaChoose(true, RememberDuration::Forever);
      CHECK(waitUntil([&] { return answers() == answered + 2; }) &&
            reply("permission_response").value("granted").toBool());
      CHECK(profileService.allowedOrigins(QStringLiteral("camera")).contains(QStringLiteral("https://call.example")) &&
            profileService.allowedOrigins(QStringLiteral("microphone")).contains(QStringLiteral("https://call.example")) &&
            profileService.allowedOrigins(QStringLiteral("cameraMicrophone")).isEmpty());
      ask(core, QStringLiteral("camera-microphone"), QStringLiteral("https://call.example"));
      CHECK(waitUntil([&] { return answers() == answered + 3; }) &&
            reply("permission_response").value("granted").toBool() && !anyPrompting());

      // "Yalnız bu sefer" on a combined request covers a later microphone-only
      // or camera-only request of the same tab and site (Review Focus 2).
      ask(core, QStringLiteral("camera-microphone"), QStringLiteral("https://visit.example"));
      CHECK(waitUntil(mediaPrompting));
      mediaChoose(true, RememberDuration::UntilClosed);
      CHECK(waitUntil([&] { return answers() == answered + 4; }) &&
            reply("permission_response").value("granted").toBool() &&
            !reply("permission_response").value("remembered").toBool());
      CHECK(policy("https://visit.example", Type::MediaVideoCapture) == Policy::Prompt);
      ask(core, QStringLiteral("microphone"), QStringLiteral("https://visit.example"));
      CHECK(waitUntil([&] { return answers() == answered + 5; }) &&
            reply("permission_response").value("granted").toBool() && !anyPrompting());
      ask(core, QStringLiteral("camera"), QStringLiteral("https://visit.example"));
      CHECK(waitUntil([&] { return answers() == answered + 6; }) &&
            reply("permission_response").value("granted").toBool() && !anyPrompting());

      // One half blocked: the combined request is denied whole, without a
      // prompt (Review Focus 1).
      profileService.addSitePermissionRule(QStringLiteral("camera"), QStringLiteral("https://half.example"), true);
      profileService.addSitePermissionRule(QStringLiteral("microphone"), QStringLiteral("https://half.example"), false);
      ask(core, QStringLiteral("camera-microphone"), QStringLiteral("https://half.example"));
      CHECK(waitUntil([&] { return answers() == answered + 7; }) &&
            !reply("permission_response").value("granted").toBool() && !anyPrompting());

      // Blocking a combined request blocks both.
      ask(core, QStringLiteral("camera-microphone"), QStringLiteral("https://nope.example"));
      CHECK(waitUntil(mediaPrompting));
      mediaChoose(false, RememberDuration::Forever);
      CHECK(waitUntil([&] { return answers() == answered + 8; }) &&
            !reply("permission_response").value("granted").toBool());
      CHECK(policy("https://nope.example", Type::MediaVideoCapture) == Policy::Deny &&
            policy("https://nope.example", Type::MediaAudioCapture) == Policy::Deny);

      // The host's capture state drives the camera indicator and chip.
      const int camTabIndex = window->indexOfEngineView(core);
      inject({{"type", "media-capture"}, {"tabId", core->hostTabId()}, {"microphone", false}, {"camera", true}});
      CHECK(waitUntil([&] { return window->tabActiveCameraForTesting(camTabIndex); }) &&
            !window->tabActiveMicrophoneForTesting(camTabIndex));
      CHECK(chip && chip->mode() == OmniboxPermissionChip::Mode::InUse &&
            chip->text() == QStringLiteral("Kamera kullanılıyor"));
      inject({{"type", "media-capture"}, {"tabId", core->hostTabId()}, {"microphone", true}, {"camera", true}});
      CHECK(waitUntil([&] { return window->tabActiveMicrophoneForTesting(camTabIndex); }) &&
            chip && chip->text() == QStringLiteral("Kamera ve mikrofon kullanılıyor"));
      // Switching the camera off in the site controls stops the tab's capture
      // (Gecko ends camera and microphone together; Review Focus 3).
      const int stoppedBefore = stops();
      window->toggleSiteControlsBubble();
      auto *controls = window->siteControlsBubble();
      CHECK(controls && controls->isCameraRowVisible() && controls->cameraSwitchEnabled());
      if (controls) controls->setCameraSwitch(false);
      CHECK(waitUntil([&] { return stops() == stoppedBefore + 1; }));
      window->dismissSiteControlsBubble();
      inject({{"type", "media-capture"}, {"tabId", core->hostTabId()}, {"microphone", false}, {"camera", false}});
      CHECK(waitUntil([&] { return !window->tabActiveCameraForTesting(camTabIndex); }) &&
            !window->tabActiveMicrophoneForTesting(camTabIndex) && chip &&
            chip->mode() == OmniboxPermissionChip::Mode::Hidden);
      std::cout << "PASS Gecko camera: camera and camera+microphone prompts, both-key rules, "
                   "partial block, capture indicator and stop"
                << std::endl;
    }

    // Camera C2: the media prompt — device lists, the chosen devices sent to
    // the host and remembered, timed rules, and the preview let go on a tab
    // switch.
    {
      static qint64 c2Clock = 1800000000;
      profileService.setClockForTest([] { return c2Clock; });
      const QString site = QStringLiteral("https://c2.example");
      const QStringList cams{QStringLiteral("DaliNira Test"), QStringLiteral("Cam B")};
      const QStringList mics{QStringLiteral("Mic A")};
      answered = answers();
      askMedia(core, QStringLiteral("camera-microphone"), site, cams, mics);
      CHECK(waitUntil(mediaPrompting) && !prompting());
      CHECK(mediaBubble()->selectedCamera() == QLatin1String("DaliNira Test") &&
            mediaBubble()->selectedMicrophone() == QLatin1String("Mic A") && mediaBubble()->rememberOptionCount() == 4);
      // The preview runs only after the click, and stops when the tab changes.
      CHECK(!c2DeviceCalls.join(' ').contains(QStringLiteral("frames:start")));
      mediaBubble()->togglePreviewForTest();
      CHECK(c2DeviceCalls.contains(QStringLiteral("frames:start:DaliNira Test")));
      window->switchTab(indexOfHostTab(window, a->hostTabId()));
      CHECK(waitUntil([&] { return !mediaPrompting(); }) && c2DeviceCalls.last() != QLatin1String("frames:start:DaliNira Test") &&
            c2DeviceCalls.lastIndexOf(QStringLiteral("frames:stop")) >
                c2DeviceCalls.lastIndexOf(QStringLiteral("frames:start:DaliNira Test")) &&
            !c2Frames.running());
      window->switchTab(window->indexOfEngineView(core));
      CHECK(waitUntil(mediaPrompting) && !mediaBubble()->previewShown() && answers() == answered);
      // "24 saat": both keys allowed until then; the devices go to the host.
      mediaBubble()->selectCameraForTest(1);
      mediaChoose(true, RememberDuration::Day);
      CHECK(waitUntil([&] { return answers() == answered + 1; }) &&
            reply("permission_response").value("granted").toBool() &&
            reply("permission_response").value("remembered").toBool() &&
            reply("permission_response").value("camera").toString() == QLatin1String("Cam B") &&
            reply("permission_response").value("microphone").toString() == QLatin1String("Mic A"));
      CHECK(profileService.sitePermissionExpiry(QStringLiteral("camera"), site) == c2Clock + 86400 &&
            profileService.sitePermissionExpiry(QStringLiteral("microphone"), site) == c2Clock + 86400);
      CHECK(profileService.lastMediaDevice(QStringLiteral("camera")) == QLatin1String("Cam B") &&
            profileService.lastMediaDevice(QStringLiteral("microphone")) == QLatin1String("Mic A"));
      CHECK(!c2Frames.running());
      // Asked again: no prompt, the remembered devices.
      askMedia(core, QStringLiteral("camera-microphone"), site, cams, mics);
      CHECK(waitUntil([&] { return answers() == answered + 2; }) && !anyPrompting() &&
            reply("permission_response").value("granted").toBool() &&
            reply("permission_response").value("camera").toString() == QLatin1String("Cam B"));
      // A remembered device the request does not offer is not sent.
      askMedia(core, QStringLiteral("camera"), site, {QStringLiteral("Other")}, {});
      CHECK(waitUntil([&] { return answers() == answered + 3; }) &&
            reply("permission_response").value("granted").toBool() &&
            !reply("permission_response").contains("camera"));
      // A day later the rule has ended: asked again; "Siteyi kapatana kadar"
      // + Engelle keeps nothing.
      c2Clock += 86401;
      askMedia(core, QStringLiteral("camera-microphone"), site, cams, mics);
      CHECK(waitUntil(mediaPrompting) && mediaBubble()->selectedCamera() == QLatin1String("Cam B"));
      mediaChoose(false, RememberDuration::UntilClosed);
      CHECK(waitUntil([&] { return answers() == answered + 4; }) &&
            !reply("permission_response").value("granted").toBool() &&
            !reply("permission_response").value("remembered").toBool() &&
            !reply("permission_response").contains("camera"));
      CHECK(!profileService.deniedOrigins(QStringLiteral("camera")).contains(site) &&
            !profileService.allowedOrigins(QStringLiteral("camera")).contains(site));
      CHECK(waitUntil([&] { return !anyPrompting(); }));
      // "1 hafta" + Engelle: a timed block on both keys.
      askMedia(core, QStringLiteral("camera-microphone"), site, cams, mics);
      CHECK(waitUntil(mediaPrompting));
      mediaChoose(false, RememberDuration::Week);
      CHECK(waitUntil([&] { return answers() == answered + 5; }) &&
            !reply("permission_response").value("granted").toBool() &&
            reply("permission_response").value("remembered").toBool());
      CHECK(profileService.sitePermissionExpiry(QStringLiteral("camera"), site) == c2Clock + 604800 &&
            profileService.deniedOrigins(QStringLiteral("microphone")).contains(site));
      profileService.removeSitePermissionRule(QStringLiteral("camera"), site);
      profileService.removeSitePermissionRule(QStringLiteral("microphone"), site);
      profileService.setClockForTest({});
      std::cout << "PASS Gecko camera C2: media prompt devices reach the host and are remembered, "
                   "timed allow/block rules, preview released on tab switch"
                << std::endl;
    }

    // A view no browser window decides for denies at once.
    auto *detachedView =
        qobject_cast<GeckoEngineView *>(gecko->createView(window));
    detachedView->load(QUrl(QStringLiteral("http://fake.test/detached")));
    CHECK(waitUntil([&] {
      return !detachedView->hostTabId().isEmpty() &&
             session->view(detachedView->hostTabId()) &&
             !session->view(detachedView->hostTabId())->documentId().isEmpty();
    }));
    answered = answers();
    ask(detachedView, QStringLiteral("geolocation"),
        QStringLiteral("https://maps.example"));
    CHECK(waitUntil([&] { return answers() == answered + 1; }) &&
          !reply("permission_response").value("granted").toBool());
    std::cout << "PASS Gecko permissions: rules, tab grants and DaliNira's "
                 "prompt; unsupported or unanswered denied"
              << std::endl;

    // Downloads: handed to DaliNira's download manager; never a non-http(s)
    // URL, even past the IPC check.
    std::optional<EngineDownloadContext> handed;
    auto downloadWatch = QObject::connect(
        gecko, &GeckoBackend::downloadContextRequested, &app,
        [&](const EngineDownloadContext &context) { handed = context; });
    const QJsonObject cookie{
        {"name", "sid"}, {"value", "secret"}, {"domain", ".files.example"},
        {"path", "/"},   {"secure", true},    {"httpOnly", true}};
    inject({{"type", "download-request"},
            {"documentId", document()},
            {"url", "https://files.example/get?id=1"},
            {"referrer", "https://files.example/page"},
            {"suggestedName", "../../report.pdf"},
            {"mimeType", "application/pdf"},
            {"totalBytes", 2048},
            {"userAgent", "GeckoTest"},
            {"cookies", QJsonArray{cookie}}});
    CHECK(waitUntil([&] { return handed.has_value(); }));
    CHECK(
        handed->sourceEngine == EngineType::Gecko &&
        handed->url == QUrl(QStringLiteral("https://files.example/get?id=1")) &&
        handed->pageUrl == QUrl(QStringLiteral("https://files.example/page")) &&
        handed->referrer == "https://files.example/page" &&
        handed->mimeType == QStringLiteral("application/pdf") &&
        handed->totalBytes == 2048 && handed->userAgent == "GeckoTest" &&
        !handed->isPrivate);
    CHECK(handed->cookies.size() == 1 &&
          handed->cookies.first().name() == "sid" &&
          handed->cookies.first().isSecure() &&
          handed->cookies.first().isHttpOnly() &&
          handed->cookies.first().domain() == QStringLiteral(".files.example"));
    handed.reset();
    for (const char *url :
         {"file:///etc/passwd", "data:text/plain,x", "javascript:alert(1)"}) {
      inject({{"type", "download-request"},
              {"documentId", document()},
              {"url", url},
              {"referrer", ""},
              {"suggestedName", "x"},
              {"mimeType", ""},
              {"totalBytes", -1},
              {"userAgent", ""},
              {"cookies", QJsonArray{}}});
    }
    inject({{"type", "download-request"},
            {"tabId", QStringLiteral("tab-") + QString(32, QLatin1Char('e'))},
            {"documentId", "1"},
            {"url", "https://files.example/unknown-tab"},
            {"referrer", ""},
            {"suggestedName", "x"},
            {"mimeType", ""},
            {"totalBytes", -1},
            {"userAgent", ""},
            {"cookies", QJsonArray{}}});
    settle();
    CHECK(!handed.has_value());
    QObject::disconnect(downloadWatch);
    std::cout << "PASS Gecko downloads reach DaliNira's download manager "
                 "context; non-http(s) and unknown tabs never"
              << std::endl;

    QObject::disconnect(replyWatch);
    QObject::disconnect(sentWatch);
    const QString detachedId = detachedView->hostTabId();
    delete detachedView;
    auto *detachedClose =
        session->view(detachedId)
            ->close(false, session->view(detachedId)->documentId());
    CHECK(waitUntil([&] { return detachedClose->isFinished(); }) &&
          detachedClose->status() == QLatin1String("completed"));
    window->closeTab(window->indexOfEngineView(core));
    CHECK(waitUntil([&] { return !session->view(coreTab); }));
    window->switchTab(indexOfHostTab(window, a->hostTabId()));
    CHECK(hostActive(a));
  }

  // M3-B4.1: failed close attempts never remove a live host document.
  for (const QString &fault :
       {QStringLiteral("close-error"), QStringLiteral("close-ipc-failure"),
        QStringLiteral("close-timeout"), QStringLiteral("close-cancel"),
        QStringLiteral("close-ack-without-close"),
        QStringLiteral("close-unload-refused"),
        QStringLiteral("close-missing-tab"),
        QStringLiteral("close-missing-document"),
        QStringLiteral("close-wrong-command"),
        QStringLiteral("close-wrong-document")}) {
    window->addNewTab(
        QUrl(QStringLiteral("http://fake.test/dirty-%1").arg(fault)));
    auto *v = current();
    CHECK(v && waitUntil([&] {
            return !v->hostTabId().isEmpty() &&
                   session->view(v->hostTabId())->hasBeforeUnload();
          }));
    const QString id = v->hostTabId();
    const QString document = session->view(id)->documentId();
    int results = 0;
    auto sent = QObject::connect(
        session, &GeckoSession::requestSent, &app,
        [&](const QString &requestId) {
          const auto msg = GeckoSessionTestAccess::pending(session, requestId);
          if (fault == QLatin1String("close-cancel") &&
              msg.value("type") == "close_tab" && msg.value("tabId") == id)
            session->cancel(requestId);
        });
    v->requestClose([&](bool allowed) {
      CHECK(!allowed);
      ++results;
    });
    // A second close while unresolved is denied, without another host command.
    if (fault == QLatin1String("close-timeout")) {
      bool duplicate = true;
      v->requestClose([&](bool allowed) { duplicate = allowed; });
      CHECK(!duplicate);
    }
    CHECK(waitUntil([&] { return results == 1; }));
    QObject::disconnect(sent);
    CHECK(session->view(id) && session->view(id)->documentId() == document &&
          indexOfHostTab(window, id) >= 0);
    // No stuck pending flag: retry requires the real beforeunload decision.
    const int previousAsked = asked;
    discard = false;
    window->closeTab(indexOfHostTab(window, id));
    CHECK(waitUntil([&] { return asked == previousAsked + 1; }));
    CHECK(indexOfHostTab(window, id) >= 0 && session->view(id));
    discard = true;
    window->closeTab(indexOfHostTab(window, id));
    CHECK(waitUntil(
        [&] { return !session->view(id) && indexOfHostTab(window, id) < 0; }));
    std::cout << "PASS fail-closed " << fault.toStdString()
              << "; retry remains guarded" << std::endl;
  }

  // M3-B5 X11 Ctrl+W: the host's tab moved on to a document Qt had not yet
  // observed (the internal New Tab replacing about:blank), so the plain close
  // is refused as stale. It is sent once more only for the document the host
  // named, after Qt observed it; any other outcome keeps the tab.
  {
    discard = false;
    const auto staleSetup = [&](const QString &url) {
      window->addNewTab(QUrl(url));
      auto *v = current();
      CHECK(v && waitUntil([&] {
              return !v->hostTabId().isEmpty() &&
                     !session->view(v->hostTabId())->documentId().isEmpty();
            }));
      // Drain creation/activation state frames before injecting an earlier
      // document. Otherwise a legitimate queued activation state can restore
      // the real identity and complete the retry before the test observes it.
      CHECK(hostActive(v) &&
            waitUntil([&] { return v->isHostSelectionConfirmed(); }));
      auto *barrier = session->listViews();
      CHECK(waitUntil([&] { return barrier->isFinished(); }) &&
            barrier->status() == QLatin1String("completed"));
      return v;
    };
    const auto observe = [&](GeckoEngineView *v, const QString &documentId) {
      auto state = session->view(v->hostTabId())->snapshot();
      state.insert("documentId", documentId);
      GeckoSessionTestAccess::receive(session, session->generation(), state);
    };
    int staleReplies = 0;
    auto staleWatch = QObject::connect(
        session, &GeckoSession::requestFinished, &app,
        [&](const QString &, const QString &status, const QJsonObject &reply) {
          if (reply.value("command") == QLatin1String("close_tab") &&
              status == QLatin1String("rejected") &&
              reply.value("code") == QLatin1String("stale-document"))
            ++staleReplies;
        });

    // The race: the close names the earlier document; Qt then observes the
    // host's current one, and the retried close closes exactly that tab.
    auto *raced = staleSetup(QStringLiteral("http://fake.test/stale-retry"));
    const QString racedId = raced->hostTabId(),
                  racedDocument = session->view(racedId)->documentId();
    observe(raced, QStringLiteral("observed-earlier"));
    std::optional<bool> racedAllowed;
    raced->requestClose([&](bool allowed) { racedAllowed = allowed; });
    CHECK(waitUntil([&] { return staleReplies == 1; }));
    CHECK(!racedAllowed && session->view(racedId));
    observe(raced, racedDocument);
    CHECK(waitUntil([&] { return racedAllowed.has_value(); }));
    CHECK(*racedAllowed && !session->view(racedId));
    window->closeTab(indexOfHostTab(window, racedId));
    CHECK(waitUntil([&] { return indexOfHostTab(window, racedId) < 0; }));

    // Qt observes yet another document: no retry.
    auto *third = staleSetup(QStringLiteral("http://fake.test/stale-third"));
    const QString thirdId = third->hostTabId(),
                  thirdDocument = session->view(thirdId)->documentId();
    observe(third, QStringLiteral("observed-earlier"));
    std::optional<bool> thirdAllowed;
    third->requestClose([&](bool allowed) { thirdAllowed = allowed; });
    CHECK(waitUntil([&] { return staleReplies == 2; }));
    observe(third, QStringLiteral("another-document"));
    CHECK(waitUntil([&] { return thirdAllowed.has_value(); }));
    CHECK(!*thirdAllowed && session->view(thirdId) &&
          indexOfHostTab(window, thirdId) >= 0);
    observe(third, thirdDocument);

    // Nothing observed in time: no retry.
    auto *silent = staleSetup(QStringLiteral("http://fake.test/stale-silent"));
    const QString silentId = silent->hostTabId(),
                  silentDocument = session->view(silentId)->documentId();
    observe(silent, QStringLiteral("observed-earlier"));
    std::optional<bool> silentAllowed;
    QElapsedTimer silentTimer;
    silentTimer.start();
    silent->requestClose([&](bool allowed) { silentAllowed = allowed; });
    CHECK(waitUntil([&] { return silentAllowed.has_value(); }, 5000));
    CHECK(!*silentAllowed && silentTimer.elapsed() >= 1900 &&
          session->view(silentId) && staleReplies == 3);
    observe(silent, silentDocument);

    // The retried close keeps the beforeunload guard: unsaved changes ask, a
    // refusal keeps the exact document, and only one stale retry is sent.
    auto *guarded =
        staleSetup(QStringLiteral("http://fake.test/dirty-stale-retry"));
    const QString guardedId = guarded->hostTabId();
    CHECK(
        waitUntil([&] { return session->view(guardedId)->hasBeforeUnload(); }));
    const QString guardedDocument = session->view(guardedId)->documentId();
    observe(guarded, QStringLiteral("observed-earlier"));
    const int askedBefore = asked;
    std::optional<bool> guardedAllowed;
    guarded->requestClose([&](bool allowed) { guardedAllowed = allowed; });
    CHECK(waitUntil([&] { return staleReplies == 4; }));
    observe(guarded, guardedDocument);
    CHECK(waitUntil([&] { return guardedAllowed.has_value(); }));
    CHECK(!*guardedAllowed && asked == askedBefore + 1 && staleReplies == 4 &&
          session->view(guardedId) &&
          session->view(guardedId)->documentId() == guardedDocument);
    QObject::disconnect(staleWatch);
    for (const QString &id : {thirdId, silentId, guardedId}) {
      discard = true;
      window->closeTab(indexOfHostTab(window, id));
      CHECK(waitUntil([&] {
        return !session->view(id) && indexOfHostTab(window, id) < 0;
      }));
    }
    discard = false;
    std::cout << "PASS a stale plain close is retried once for the observed "
                 "current document; otherwise the tab stays"
              << std::endl;
  }

  // Confirmation binds to the requesting document, not a later one.
  window->addNewTab(
      QUrl(QStringLiteral("http://fake.test/dirty-stale-confirmation")));
  auto *staleView = current();
  CHECK(staleView && waitUntil([&] {
          return !staleView->hostTabId().isEmpty() &&
                 session->view(staleView->hostTabId())->hasBeforeUnload();
        }));
  const QString staleId = staleView->hostTabId();
  const auto original = session->view(staleId)->snapshot();
  const quint64 generation = session->generation();
  gecko->setDiscardConfirmation([&](QWidget *, const QString &) {
    auto changed = original;
    changed.insert("documentId", "replacement-document");
    GeckoSessionTestAccess::receive(session, generation, changed);
    return true;
  });
  bool staleDone = false;
  staleView->requestClose([&](bool allowed) {
    CHECK(!allowed);
    staleDone = true;
  });
  CHECK(waitUntil([&] { return staleDone; }));
  CHECK(session->view(staleId));
  GeckoSessionTestAccess::receive(session, generation, original);
  // Destroying a widget in a nested confirmation does not dereference it or
  // discard the host document. Its tab remains session-owned (not
  // spare/reused).
  auto *detached = qobject_cast<GeckoEngineView *>(gecko->createView(window));
  detached->load(QUrl(QStringLiteral("http://fake.test/dirty-destroy")));
  CHECK(waitUntil([&] {
    return !detached->hostTabId().isEmpty() &&
           session->view(detached->hostTabId())->hasBeforeUnload();
  }));
  const QString detachedId = detached->hostTabId();
  QPointer<GeckoEngineView> detachedGuard(detached);
  bool detachedCallback = false;
  gecko->setDiscardConfirmation([&](QWidget *widget, const QString &) {
    delete widget;
    return true;
  });
  detached->requestClose([&](bool) { detachedCallback = true; });
  CHECK(waitUntil([&] { return detachedGuard.isNull(); }, 100));
  settle();
  CHECK(!detachedCallback && session->view(detachedId));
  gecko->setDiscardConfirmation([&](QWidget *, const QString &) {
    ++asked;
    return discard;
  });
  discard = true;
  window->closeTab(indexOfHostTab(window, staleId));
  CHECK(waitUntil([&] { return !session->view(staleId); }));
  std::cout << "PASS document-bound confirmation and destroyed-widget retention"
            << std::endl;

  // Destruction before asynchronous creation neither force-closes nor reuses
  // the resulting host document.
  QPointer<EngineView> unbound(gecko->createView(window));
  unbound->load(QUrl(QStringLiteral("http://fake.test/dirty-orphan")));
  auto disposeOnSend = QObject::connect(
      session, &GeckoSession::requestSent, &app, [&](const QString &id) {
        const auto msg = GeckoSessionTestAccess::pending(session, id);
        if (msg.value("type") == "create_tab" &&
            msg.value("url") == "http://fake.test/dirty-orphan")
          delete unbound.data();
      });
  CHECK(waitUntil([&] { return unbound.isNull(); }));
  QObject::disconnect(disposeOnSend);
  CHECK(waitUntil([&] {
    for (auto *v : session->views())
      if (v->url() == QUrl("http://fake.test/dirty-orphan"))
        return v->hasBeforeUnload();
    return false;
  }));
  CHECK(session->state() == GeckoSession::State::Ready);
  std::cout
      << "PASS asynchronous widget disposal retains the newly created document"
      << std::endl;

  auto *cancelledCreation =
      qobject_cast<GeckoEngineView *>(gecko->createView(window));
  cancelledCreation->load(QUrl("http://fake.test/dirty-late-creation"));
  auto cancelCreation = QObject::connect(
      session, &GeckoSession::requestSent, &app, [&](const QString &id) {
        if (GeckoSessionTestAccess::pending(session, id).value("url") ==
            "http://fake.test/dirty-late-creation")
          session->cancel(id);
      });
  QString lateId;
  CHECK(waitUntil([&] {
    for (auto *v : session->views())
      if (v->url() == QUrl("http://fake.test/dirty-late-creation")) {
        lateId = v->tabId();
        return true;
      }
    return false;
  }));
  QObject::disconnect(cancelCreation);
  CHECK(cancelledCreation->hostTabId().isEmpty());
  delete cancelledCreation;
  auto *fresh = qobject_cast<GeckoEngineView *>(gecko->createView(window));
  CHECK(waitUntil([&] { return !fresh->hostTabId().isEmpty(); }));
  CHECK(fresh->hostTabId() != lateId &&
        session->view(lateId)->hasBeforeUnload());
  delete fresh;
  CHECK(session->view(lateId));
  std::cout << "PASS cancelled late creation retained and not recycled into a "
               "different widget"
            << std::endl;

  // A stale/forged shutdown acknowledgement cannot authorize cleanup.
  GeckoSessionTestAccess::receive(session, generation,
                                  {{"type", "ack"},
                                   {"command", "shutdown"},
                                   {"requestId", "nobody-sent-this"}});
  CHECK(session->state() == GeckoSession::State::Ready);
  discard = false;
  bool shutdownAnswered = false;
  gecko->requestShutdown(window, [&](bool allowed) {
    CHECK(!allowed);
    shutdownAnswered = true;
  });
  CHECK(waitUntil([&] { return shutdownAnswered; }));
  CHECK(session->hostPid() > 0 && session->view(detachedId));
  window->close();
  settle();
  CHECK(window->isVisible() && session->state() == GeckoSession::State::Ready);
  QEvent quit(QEvent::Quit);
  QCoreApplication::sendEvent(&app, &quit);
  settle();
  CHECK(session->state() == GeckoSession::State::Ready && window->isVisible());
  const int asksBeforeQuit = asked;
  bool guardedLoopStayedAlive = false;
  QTimer::singleShot(0, &app, &QCoreApplication::quit);
  QTimer::singleShot(300, &app, [&] {
    guardedLoopStayedAlive = true;
    app.exit(7);
  });
  CHECK(app.exec() == 7 && guardedLoopStayedAlive && asked > asksBeforeQuit);
  CHECK(window->isVisible() && session->state() == GeckoSession::State::Ready);
  discard = true;
  std::cout
      << "PASS shutdown/window/application quit denial keeps the live session"
      << std::endl;

  // Password autofill (login-fill-v1): vault unlock/re-auth consent, exact
  // HTTPS origin + documentId binding, and TOCTOU abort on navigation.
  {
    auto *vault = profileService.credentialVault();
    CHECK(vault &&
          gecko->supportsCapability(EngineCapability::PasswordAutofill));
    const QString master = QStringLiteral("StrongMaster#2026!");
    CHECK(vault->create(master));
    CHECK(vault->save({QStringLiteral("https://fake.test"),
                       QStringLiteral("alice@example.test"),
                       QStringLiteral("VaultSecret#99"),
                       {}}));
    vault->lock();
    CHECK(vault->isLocked());

    const QUrl loginUrl(QStringLiteral("https://fake.test/login"));
    const QLatin1String filledTitle("keys:filled:https://fake.test");
    // Attach each action to the dialog shown by this invocation. A timer
    // queued before an invocation that opens no dialog can reach a later one.
    struct DialogObserver : QObject {
      BrowserWindow *window = nullptr;
      std::function<void(VaultUnlockDialog &)> action;
      bool shown = false;
      bool handled = false;

      bool eventFilter(QObject *object, QEvent *event) override {
        if (shown || event->type() != QEvent::Show) return false;
        auto *dialog = qobject_cast<VaultUnlockDialog *>(object);
        if (!dialog || dialog->parentWidget() != window) return false;
        shown = true;
        QTimer::singleShot(0, dialog, [this, dialog] {
          CHECK(dialog->isVisible());
          handled = true;
          action(*dialog);
        });
        return false;
      }
    };
    const auto invokeFill = [&](std::function<void(VaultUnlockDialog &)> action) {
      DialogObserver observer;
      observer.window = window;
      observer.action = std::move(action);
      app.installEventFilter(&observer);
      window->fillCurrentPageFromVault();
      app.removeEventFilter(&observer);
      CHECK(observer.shown == observer.handled);
      return observer.shown;
    };
    int loginRequestsSent = 0;
    const auto loginWatch = QObject::connect(
        session, &GeckoSession::requestSent, &app, [&](const QString &id) {
          if (GeckoSessionTestAccess::pending(session, id).value("type") ==
              QLatin1String("fill_login"))
            ++loginRequestsSent;
        });
    const auto checkNoFill = [&](GeckoEngineView *view) {
      CHECK(!GeckoSessionTestAccess::hasPendingLoginFill(session));
      CHECK(loginRequestsSent == 0);
      CHECK(view->title() != filledTitle);
    };

    window->addNewTab(QUrl(QStringLiteral("http://fake.test/login")));
    auto *fillView = current();
    CHECK(fillView && waitUntil([&] {
            return !fillView->hostTabId().isEmpty() && !fillView->isLoading() &&
                   fillView->url() ==
                       QUrl(QStringLiteral("http://fake.test/login"));
          }));
    const bool dialogOpenedOnHttp =
        invokeFill([](VaultUnlockDialog &dialog) { dialog.reject(); });
    CHECK(!dialogOpenedOnHttp);
    checkNoFill(fillView);

    fillView->load(loginUrl);
    CHECK(waitUntil([&] {
      return !fillView->isLoading() &&
             fillView->documentUrl() == loginUrl &&
             !fillView->documentId().isEmpty();
    }));
    CHECK(hostActive(fillView));

    // 1. User cancels VaultUnlockDialog -> no fill.
    const bool cancelSawDialog = invokeFill([](VaultUnlockDialog &dialog) {
      CHECK(dialog.purpose() ==
            VaultUnlockDialog::Purpose::ReauthenticateForAutofill);
      CHECK(dialog.canonicalOrigin() == QLatin1String("https://fake.test"));
      dialog.reject();
    });
    CHECK(cancelSawDialog);
    checkNoFill(fillView);

    // 2. TOCTOU: document changes while VaultUnlockDialog is open -> fill
    // aborted even after unlock.
    const QString originalDocument = fillView->documentId();
    QString replacementDocument;
    bool toctouAccepted = false;
    const bool toctouSawDialog = invokeFill([&](VaultUnlockDialog &dialog) {
      CHECK(fillView->documentId() == originalDocument);
      // Navigate the fake host as well as the view. Injecting only a view
      // snapshot leaves queued host updates free to restore the old ID.
      fillView->load(loginUrl);
      CHECK(waitUntil([&] {
        return !fillView->isLoading() && fillView->documentUrl() == loginUrl &&
               !fillView->documentId().isEmpty() &&
               fillView->documentId() != originalDocument;
      }));
      replacementDocument = fillView->documentId();
      CHECK(dialog.isVisible());
      QObject::connect(&dialog, &QDialog::accepted, &dialog,
                       [&] { toctouAccepted = true; });
      dialog.passwordInput()->setText(master);
      dialog.attemptUnlock();
    });
    CHECK(toctouSawDialog);
    CHECK(toctouAccepted);
    CHECK(!replacementDocument.isEmpty());
    CHECK(fillView->documentId() == replacementDocument);
    checkNoFill(fillView);

    // 3. The TOCTOU step unlocked the vault, which opens the
    // re-authentication window; lock it (as auto-lock would) so the user
    // consents & verifies the master password again on the matching active
    // HTTPS document -> fill succeeds.
    vault->lock();
    CHECK(vault->isLocked());
    const bool unlockedSawDialog = invokeFill([&](VaultUnlockDialog &dialog) {
      CHECK(dialog.canonicalOrigin() == QLatin1String("https://fake.test"));
      CHECK(fillView->documentId() == replacementDocument);
      dialog.passwordInput()->setText(master);
      dialog.attemptUnlock();
    });
    CHECK(unlockedSawDialog);
    CHECK(waitUntil([&] { return fillView->title() == filledTitle; }));
    CHECK(loginRequestsSent == 1);

    // 4. Within the re-authentication window (the vault's auto-lock time)
    // the unlocked vault fills again without asking.
    const bool windowSawDialog = invokeFill([](VaultUnlockDialog &dialog) { dialog.reject(); });
    CHECK(!windowSawDialog);
    CHECK(waitUntil([&] { return loginRequestsSent == 2; }));
    QObject::disconnect(loginWatch);

    const QString fillTabId = fillView->hostTabId();
    window->closeTab(indexOfHostTab(window, fillTabId));
    CHECK(waitUntil([&] {
      return !session->view(fillTabId) && indexOfHostTab(window, fillTabId) < 0;
    }));
    std::cout << "PASS BrowserWindow password autofill: HTTPS-only, "
                 "VaultUnlockDialog consent, TOCTOU abort, and verified fill"
              << std::endl;
  }

  // A New Tab refresh (background changes included) never replaces a web page.
  {
    // The controller refreshes while the tab opens; watch from before it exists.
    QStringList internalLoadTabs;
    const auto internalWatch = QObject::connect(
        session, &GeckoSession::requestSent, &app, [&](const QString &id) {
          const QJsonObject sent = GeckoSessionTestAccess::pending(session, id);
          if (sent.value("type") == QLatin1String("load_internal_page"))
            internalLoadTabs.append(sent.value("tabId").toString());
        });
    GeckoEngineView *webView =
        geckoView(window, window->addNewTab(QUrl(QStringLiteral("http://fake.test/"))));
    CHECK(webView);
    const auto webHost = [&] { return session->view(webView->hostTabId()); };
    CHECK(waitUntil(
        [&] {
          return webHost() &&
                 webHost()->url() == QUrl(QStringLiteral("http://fake.test/")) &&
                 !webView->isLoading() && !webHost()->documentId().isEmpty();
        },
        30000));
    const QString webTabId = webView->hostTabId();
    // A tab that is ready; the profile then gains a New Tab gallery image, which
    // the tab's controller sees as a changed background on its next refresh.
    settle();
    const QString bgPng = dataDir + QStringLiteral("/refresh-gallery.png");
    QImage bg(64, 64, QImage::Format_RGB32);
    bg.fill(Qt::darkCyan);
    CHECK(bg.save(bgPng, "PNG"));
    CHECK(profileService.newTabBackgroundStore() &&
          profileService.newTabBackgroundStore()->importGalleryImage(bgPng).ok());
    for (int i = 0; i < 4; ++i) {
      emit profileService.historyChanged();
      settle();
    }
    QObject::disconnect(internalWatch);
    const int internalLoads = internalLoadTabs.count(webTabId);
    CHECK(internalLoads == 0);
    // This host has no internal documents: a New Tab prepared for the web tab
    // would have left that refusal as the tab's status.
    CHECK(!webView->status().contains(QStringLiteral("does not support")));
    CHECK(webHost() && webHost()->url() == QUrl(QStringLiteral("http://fake.test/")));
    std::cout << "PASS a New Tab refresh never replaces a web page" << std::endl;
    window->closeTab(window->indexOfEngineView(webView));
    CHECK(waitUntil([&] { return !session->view(webTabId); }));
  }

  // The Gecko workspace's session file only.
  window->saveSessionNow();
  QFile sessionFile(dataDir +
                    QStringLiteral("/session/gecko/tabs.session.json"));
  CHECK(sessionFile.open(QIODevice::ReadOnly) &&
        sessionFile.readAll().contains("http://fake.test/"));
  CHECK(!QFileInfo::exists(dataDir + QStringLiteral("/session/chromium")) &&
        !QFileInfo::exists(dataDir + QStringLiteral("/session/webkit")));
  std::cout << "PASS the Gecko session file only" << std::endl;

  // Exit, as main.cpp: the host first, then the window, then the backend.
  QList<qint64> tree{session->hostPid()};
  for (const auto &process : session->hostProcesses())
    tree.append(process.pid);
  const QString runDirectory = session->runDirectory();
  CHECK(QFileInfo(runDirectory).isDir());
  CHECK(gecko->shutdownHost(5000));
  for (const qint64 pid : tree)
    CHECK(waitUntil([&] { return !alive(pid); }));
  CHECK(!QFileInfo::exists(runDirectory));
  CHECK(QDir(geckoData + QStringLiteral("/runtime"))
            .entryList(QDir::NoDotAndDotDot | QDir::AllEntries)
            .isEmpty());
  CHECK(QDir(base + QStringLiteral("/ipc"))
            .entryList(QDir::NoDotAndDotDot | QDir::AllEntries)
            .isEmpty());
  CHECK(QFileInfo(geckoData + QStringLiteral("/profile/user.js")).isFile());
  // No host, no shortcuts: nothing of the old set is acted on.
  CHECK(router->hostShortcuts().isEmpty());
  delete window;
  // Real transport loss and host death: deny while the live parent remains;
  // permit disposal only after it has definitively exited. A new launch cannot
  // make old widget/request identities target its tabs.
  {
    auto extraConfig = config;
    extraConfig.dataDirectory = base + QStringLiteral("/extra-gecko");
    GeckoBackend extra(extraConfig, &app);
    extra.setDiscardConfirmation(
        [](QWidget *, const QString &) { return false; });
    CHECK(extra.initialize(storage));
    auto *extraSession = extra.session();
    CHECK(waitUntil(
        [&] { return extraSession->state() == GeckoSession::State::Ready; }));
    auto *v = qobject_cast<GeckoEngineView *>(extra.createView(nullptr));
    v->load(QUrl("http://fake.test/dirty-close-timeout"));
    CHECK(waitUntil([&] {
      return !v->hostTabId().isEmpty() &&
             extraSession->view(v->hostTabId())->hasBeforeUnload();
    }));
    bool answered = false;
    auto disconnectOnClose = QObject::connect(
        extraSession, &GeckoSession::requestSent, &app, [&](const QString &id) {
          if (GeckoSessionTestAccess::pending(extraSession, id).value("type") ==
              "close_tab")
            GeckoSessionTestAccess::disconnect(extraSession);
        });
    v->requestClose([&](bool allowed) {
      CHECK(!allowed);
      answered = true;
    });
    CHECK(waitUntil([&] { return answered; }));
    QObject::disconnect(disconnectOnClose);
    CHECK(waitUntil([&] { return !extraSession->hostIsRunning(); }));
    bool ceased = false;
    v->requestClose([&](bool allowed) { ceased = allowed; });
    CHECK(ceased && extra.shutdownHost(1000));
    const quint64 oldGeneration = extraSession->generation();
    CHECK(extra.initialize(storage));
    CHECK(waitUntil(
        [&] { return extraSession->state() == GeckoSession::State::Ready; }));
    GeckoSessionTestAccess::receive(extraSession, oldGeneration,
                                    {{"type", "ack"},
                                     {"command", "shutdown"},
                                     {"requestId", "stale-generation"}});
    CHECK(extraSession->state() == GeckoSession::State::Ready);
    bool oldAllowed = true;
    bool oldAnswered = false;
    v->requestClose([&](bool allowed) {
      oldAllowed = allowed;
      oldAnswered = true;
    });
    CHECK(waitUntil([&] { return oldAnswered; }) && !oldAllowed);
    delete v;
    auto *live = qobject_cast<GeckoEngineView *>(extra.createView(nullptr));
    live->load(QUrl("http://fake.test/dirty-host-crash"));
    CHECK(waitUntil([&] {
      return !live->hostTabId().isEmpty() &&
             extraSession->view(live->hostTabId())->hasBeforeUnload();
    }));
    const qint64 ownedHost = extraSession->hostPid();
    CHECK(ownedHost > 0 && ::kill(static_cast<pid_t>(ownedHost), SIGKILL) == 0);
    CHECK(waitUntil([&] { return !extraSession->hostIsRunning(); }));
    bool deadAllowed = false;
    live->requestClose([&](bool allowed) { deadAllowed = allowed; });
    CHECK(deadAllowed && extra.shutdownHost(1000));
    delete live;
    std::cout << "PASS IPC failure, definitive host death, and stale session "
                 "generation"
              << std::endl;
  }
  // Shutdown hang regression: the user-approved guarded shutdown completed, the
  // IPC is then gone while the host process is still exiting. The exit path
  // must stop the host (true), not report "not approved". Without an approved
  // shutdown, a lost IPC with a live host is still refused. Note: the fake host
  // exits at once after the ack, so this does not model the lingering process
  // (hostIsRunning is already false); it guards the fast-exit path only.
  {
    auto lateConfig = config;
    lateConfig.dataDirectory = base + QStringLiteral("/late-gecko");
    GeckoBackend late(lateConfig, &app);
    CHECK(late.initialize(storage));
    auto *lateSession = late.session();
    CHECK(waitUntil([&] { return lateSession->state() == GeckoSession::State::Ready; }));
    bool decided = false;
    bool allowed = false;
    late.requestShutdown(nullptr, [&](bool result) {
      allowed = result;
      decided = true;
      GeckoSessionTestAccess::disconnect(lateSession);
    });
    CHECK(waitUntil([&] { return decided; }) && allowed);
    CHECK(lateSession->state() != GeckoSession::State::Ready);
    CHECK(late.shutdownHost(5000));
    CHECK(!lateSession->hostIsRunning());
    std::cout << "PASS an approved shutdown followed by IPC loss while the host "
                 "exits is not refused at exit" << std::endl;
  }
  {
    auto lostConfig = config;
    lostConfig.dataDirectory = base + QStringLiteral("/lost-gecko");
    GeckoBackend lost(lostConfig, &app);
    CHECK(lost.initialize(storage));
    auto *lostSession = lost.session();
    CHECK(waitUntil([&] { return lostSession->state() == GeckoSession::State::Ready; }));
    GeckoSessionTestAccess::disconnect(lostSession);
    if (lostSession->hostIsRunning()) {
      bool answered = false;
      bool allowed = true;
      lost.requestShutdown(nullptr, [&](bool result) { allowed = result; answered = true; });
      CHECK(waitUntil([&] { return answered; }) && !allowed);
    }
    CHECK(waitUntil([&] { return !lostSession->hostIsRunning(); }));
    CHECK(lost.shutdownHost(5000));
    std::cout << "PASS IPC loss without an approved shutdown is still refused "
                 "while the host lives" << std::endl;
  }
  // M3-B8 v12: a host that exits abnormally after acknowledging the guarded
  // shutdown. The shutdown itself behaves as before (no process left), but
  // the exit is not clean, and DaliNira warns about it.
  {
    auto abnormalConfig = config;
    abnormalConfig.dataDirectory = base + QStringLiteral("/abnormal-gecko");
    GeckoBackend abnormal(abnormalConfig, &app);
    CHECK(abnormal.initialize(storage));
    auto *abnormalSession = abnormal.session();
    CHECK(waitUntil([&] {
      return abnormalSession->state() == GeckoSession::State::Ready;
    }));
    auto *v = qobject_cast<GeckoEngineView *>(abnormal.createView(nullptr));
    v->load(QUrl(
        QStringLiteral("http://fake.test/exit-abnormally-after-shutdown")));
    CHECK(waitUntil([&] {
      return !v->hostTabId().isEmpty() &&
             abnormalSession->view(v->hostTabId()) &&
             abnormalSession->view(v->hostTabId())->url().path() ==
                 QLatin1String("/exit-abnormally-after-shutdown");
    }));
    const qint64 abnormalHost = abnormalSession->hostPid();
    static QStringList warnings;
    warnings.clear();
    const QtMessageHandler previous = qInstallMessageHandler(
        [](QtMsgType type, const QMessageLogContext &, const QString &message) {
          if (type == QtWarningMsg)
            warnings.append(message);
        });
    HostExitWatch hostExit(abnormalSession);
    const bool stopped = abnormal.shutdownHost(5000);
    qInstallMessageHandler(previous);
    CHECK(stopped && !abnormalSession->hostIsRunning() &&
          waitUntil([&] { return !alive(abnormalHost); }));
    CHECK(!hostExit.clean() && hostExit.exits == 1 && hostExit.code == 3 &&
          hostExit.status == QProcess::NormalExit);
    CHECK(std::any_of(
        warnings.cbegin(), warnings.cend(), [](const QString &warning) {
          return warning.contains(QStringLiteral(
                     "exited abnormally after acknowledging the shutdown")) &&
                 warning.contains(QStringLiteral("code 3"));
        }));
    delete v;
    std::cout << "PASS an abnormal host exit after the acknowledged shutdown "
                 "is not clean and is warned about; shutdown unchanged"
              << std::endl;
  }
  EngineBackend::shutdown();
  std::cout << "PASS exit: no host process, run directory removed, profile kept"
            << std::endl;
  std::cout << "=== ALL GECKO BROWSERWINDOW TESTS PASSED ===" << std::endl;
  return 0;
}
