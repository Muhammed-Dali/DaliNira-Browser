// The optional Gecko adapter (browser/native/engine/gecko) without Gecko:
//  - runtime validation, on test runtimes broken in one way each;
//  - the host launcher's environment and arguments;
//  - the IPC server's transport security, against a client in this process;
//  - the X11 embedder off xcb (it must refuse, not crash);
//  - complete sessions against gecko_fake_host, which the real launcher
//    starts from a test runtime exactly as it starts Gecko's `firefox`:
//    authentication, requests, cancellation, deadlines, stale and invalid
//    replies, beforeunload guards, content and host crashes, sequence
//    violations, restarts, guarded shutdown and process-tree cleanup;
//  - a host never outliving its parent (SIGKILL of the parent).
// Every file goes to temporary directories of this test. The real Gecko host
// is tested by browser-gecko-host (gecko_host_test.cpp).

#include <QApplication>
#include <QBuffer>
#include <QImage>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QRegularExpression>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QSettings>
#include <QXmlStreamReader>
#include <QTemporaryDir>
#include <QThread>
#include <QWidget>
#include <QtEndian>

#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <functional>
#include <memory>
#include <iostream>
#include <sys/stat.h>
#include <unistd.h>

#include "media/media_card_sources.h"
#include "engine/gecko/gecko_host_process.h"
#include "engine/gecko/gecko_ipc_server.h"
#include "engine/gecko/gecko_runtime.h"
#include "engine/gecko/gecko_session.h"
#include "engine/gecko/gecko_x11_embedder.h"

#define CHECK(condition)                                                                    \
  do {                                                                                      \
    if (!(condition)) {                                                                     \
      std::cout << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #condition << std::endl; \
      std::_Exit(1);                                                                        \
    }                                                                                       \
  } while (false)

namespace dalinira::engine {
class GeckoSessionTestAccess {
 public:
  static void receive(GeckoSession &session, quint64 generation, const QJsonObject &message) {
    session.receive(generation, message);
  }
  static GeckoIpcServer *ipc(GeckoSession &session) { return session.ipc_; }
  static QJsonObject pendingMessage(GeckoSession &session, const QString &id) {
    return session.pending_.value(id).message;
  }
  // A session that accepts (already validated) host events without a host.
  static void markReady(GeckoSession &session) { session.state_ = GeckoSession::State::Ready; }
  static void tilingForTesting(GeckoSession &session, bool on) { session.tilingForTesting_ = on; }
  static QList<QJsonObject> tilingSent(GeckoSession &session) { return session.tilingSentForTesting_; }
};
}  // namespace dalinira::engine

namespace {

using namespace dalinira::engine;
using Access = GeckoSessionTestAccess;
using View = GeckoSessionView;

bool waitUntil(const std::function<bool()> &condition, int timeoutMs = 10000) {
  QElapsedTimer timer;
  timer.start();
  while (!condition()) {
    if (timer.elapsed() > timeoutMs) return false;
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    QThread::msleep(5);
  }
  return true;
}

QJsonObject result(GeckoRequest *request, const QString &status = QStringLiteral("completed")) {
  CHECK(request);
  CHECK(waitUntil([&] { return request->isFinished(); }));
  if (request->status() != status) {
    std::cout << "request " << request->id().toStdString() << ": " << request->status().toStdString() << " "
              << QJsonDocument(request->result()).toJson(QJsonDocument::Compact).toStdString() << std::endl;
  }
  CHECK(request->status() == status);
  return request->result();
}

bool alive(qint64 pid) {
  QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));
  if (!stat.open(QIODevice::ReadOnly)) return false;
  const QByteArray text = stat.readAll();
  return text.mid(text.lastIndexOf(')') + 2, 1) != "Z";
}

bool writeFile(const QString &path, const QByteArray &content, QFile::Permissions permissions) {
  QFile file(path);
  return file.open(QIODevice::WriteOnly) && file.write(content) == content.size() && file.setPermissions(permissions);
}

constexpr QFile::Permissions kFileMode = QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther;
constexpr QFile::Permissions kExecMode = kFileMode | QFile::ExeOwner | QFile::ExeGroup | QFile::ExeOther;

// A runtime directory around gecko_fake_host, laid out like Gecko's dist/bin.
QString makeFakeRuntime(const QString &dir) {
  CHECK(QDir().mkpath(dir + QStringLiteral("/modules")));
  QFile::remove(dir + QStringLiteral("/firefox"));
  CHECK(QFile::copy(QStringLiteral(DALINIRA_GECKO_FAKE_HOST), dir + QStringLiteral("/firefox")));
  CHECK(QFile(dir + QStringLiteral("/firefox")).setPermissions(kExecMode));
  CHECK(writeFile(dir + QStringLiteral("/libxul.so"), {}, kFileMode));
  CHECK(writeFile(dir + QStringLiteral("/plugin-container"), {}, kExecMode));
  CHECK(writeFile(dir + QStringLiteral("/platform.ini"), "[Build]\nMilestone=160.0a1\n", kFileMode));
  CHECK(writeFile(dir + QStringLiteral("/modules/AppConstants.sys.mjs"), "  NIGHTLY_BUILD: true,\n", kFileMode));
  return dir;
}

QString hostApplication() { return QStringLiteral(DALINIRA_GECKO_HOST_APP_DIR); }

QString makePrivateDirectory(const QString &path) {
  CHECK(QDir().mkpath(path));
  CHECK(::chmod(QFile::encodeName(path).constData(), 0700) == 0);
  return path;
}

// ---------------------------------------------------------------------------

void checkRuntimeValidation(const QString &base) {
  const QString gre = makeFakeRuntime(base + QStringLiteral("/gre"));
  QStringList problems;
  const auto valid = GeckoRuntime::validate({gre, hostApplication()}, &problems);
  if (!problems.isEmpty()) std::cout << problems.join(QLatin1Char('\n')).toStdString() << std::endl;
  CHECK(valid.isValid() && problems.isEmpty());
  CHECK(valid.executable == QFileInfo(gre).canonicalFilePath() + QStringLiteral("/firefox"));
  CHECK(valid.milestone == QStringLiteral("160.0a1"));
  CHECK(valid.updatePolicyFile == QFileInfo(hostApplication()).canonicalFilePath() + QStringLiteral("/distribution/policies.json"));

  const auto expectProblem = [&](const char *what, const GeckoRuntimePaths &paths, const char *fragment) {
    QStringList found;
    const bool usable = GeckoRuntime::validate(paths, &found).isValid();
    const bool mentioned = found.join(QLatin1Char('\n')).contains(QString::fromLatin1(fragment));
    if (usable || !mentioned) std::cout << what << ": " << found.join(QLatin1Char('|')).toStdString() << std::endl;
    CHECK(!usable && mentioned);
  };
  expectProblem("relative", {QStringLiteral("gre"), hostApplication()}, "not an absolute path");
  expectProblem("missing", {base + QStringLiteral("/nowhere"), hostApplication()}, "does not exist");

  const QString broken = makeFakeRuntime(base + QStringLiteral("/broken"));
  QFile::remove(broken + QStringLiteral("/libxul.so"));
  expectProblem("no libxul", {broken, hostApplication()}, "libxul.so is missing");
  makeFakeRuntime(broken);
  CHECK(writeFile(broken + QStringLiteral("/modules/AppConstants.sys.mjs"), "  NIGHTLY_BUILD: false,\n", kFileMode));
  expectProblem("not nightly", {broken, hostApplication()}, "not a Nightly development build");
  makeFakeRuntime(broken);
  CHECK(QDir().mkpath(broken + QStringLiteral("/distribution")));
  CHECK(writeFile(broken + QStringLiteral("/distribution/policies.json"), "{}", kFileMode));
  expectProblem("runtime policy", {broken, hostApplication()}, "take precedence");
  CHECK(QDir(broken + QStringLiteral("/distribution")).removeRecursively());
  CHECK(writeFile(broken + QStringLiteral("/platform.ini"), "[Build]\nMilestone=161.0a1\n", kFileMode));
  expectProblem("version", {broken, hostApplication()}, "not the version the host application supports");
  makeFakeRuntime(broken);
  CHECK(::chmod(QFile::encodeName(broken).constData(), 0775) == 0);
  expectProblem("group-writable runtime", {broken, hostApplication()}, "can be changed by other users");
  CHECK(::chmod(QFile::encodeName(broken).constData(), 0755) == 0);
  CHECK(QFile(broken + QStringLiteral("/firefox")).setPermissions(kExecMode | QFile::WriteGroup));
  expectProblem("group-writable executable", {broken, hostApplication()}, "only its owner can write");
  // An executable that leads outside the runtime.
  QFile::remove(broken + QStringLiteral("/firefox"));
  CHECK(QFile::link(gre + QStringLiteral("/firefox"), broken + QStringLiteral("/firefox")));
  expectProblem("executable outside", {broken, hostApplication()}, "leads outside");

  // A dedicated ESR runtime built without updater:
  makeFakeRuntime(broken);
  CHECK(writeFile(broken + QStringLiteral("/modules/AppConstants.sys.mjs"), "  MOZ_UPDATER: false,\n", kFileMode));
  CHECK(writeFile(broken + QStringLiteral("/platform.ini"), "[Build]\nMilestone=153.7.0\n", kFileMode));
  CHECK(GeckoRuntime::validate({broken, hostApplication()}, nullptr).isValid());

  // The host application: exactly DaliNira's update policy and name.
  const QString app = base + QStringLiteral("/app");
  CHECK(QDir().mkpath(app));
  for (const QString &entry : {QStringLiteral("application.ini"), QStringLiteral("omni.ja"), QStringLiteral("distribution/policies.json")}) {
    CHECK(QDir().mkpath(QFileInfo(app + QLatin1Char('/') + entry).path()));
    QFile::remove(app + QLatin1Char('/') + entry);
    CHECK(QFile::copy(hostApplication() + QLatin1Char('/') + entry, app + QLatin1Char('/') + entry));
    CHECK(QFile(app + QLatin1Char('/') + entry).setPermissions(kFileMode));
  }
  CHECK(GeckoRuntime::validate({gre, app}, nullptr).isValid());
  CHECK(writeFile(app + QStringLiteral("/distribution/policies.json"),
                  R"({"policies":{"DisableAppUpdate":true,"Extensions":{}}})", kFileMode));
  expectProblem("extra policy", {gre, app}, "must disable application updates and nothing else");
  CHECK(QFile::remove(app + QStringLiteral("/distribution/policies.json")));
  CHECK(QFile::copy(hostApplication() + QStringLiteral("/distribution/policies.json"),
                    app + QStringLiteral("/distribution/policies.json")));
  QFile ini(app + QStringLiteral("/application.ini"));
  CHECK(ini.setPermissions(kFileMode) && ini.open(QIODevice::ReadOnly));
  QByteArray text = ini.readAll();
  ini.close();
  CHECK(writeFile(app + QStringLiteral("/application.ini"), text.replace("Name=DaliNiraGeckoHost", "Name=Other"), kFileMode));
  expectProblem("other application", {gre, app}, "is not the DaliNira Gecko Host");

  // The configured development runtime, as it is on this machine.
  const GeckoRuntimePaths development = GeckoRuntime::developmentPaths();
  QStringList developmentProblems;
  GeckoRuntime::validate(development, &developmentProblems);
  std::cout << "INFO development runtime '" << development.greDirectory.toStdString() << "': "
            << (developmentProblems.isEmpty() ? std::string("usable")
                                              : developmentProblems.join(QStringLiteral("; ")).toStdString())
            << std::endl;
  std::cout << "PASS runtime validation" << std::endl;
}

void checkLaunchEnvironment() {
  QProcessEnvironment system;
  for (const auto &[name, value] : std::initializer_list<std::pair<const char *, const char *>>{
           {"PATH", "/usr/bin"}, {"LANG", "tr_TR.UTF-8"}, {"LC_TIME", "C"}, {"DISPLAY", ":9"},
           {"XAUTHORITY", "/run/user/1000/xauth"}, {"WAYLAND_DISPLAY", "wayland-0"},
           {"DBUS_SESSION_BUS_ADDRESS", "unix:path=/run/user/1000/bus"}, {"HOME", "/home/user"},
           {"LD_PRELOAD", "/tmp/evil.so"}, {"LD_LIBRARY_PATH", "/tmp/lib"}, {"GTK_MODULES", "evil"},
           {"GIO_EXTRA_MODULES", "/tmp/gio"}, {"QT_QPA_PLATFORM", "xcb"}, {"MOZ_FORCE_DISABLE_E10S", "1"},
           {"MOZ_HEADLESS", "1"}, {"GDK_BACKEND", "wayland"}, {"XDG_CONFIG_HOME", "/home/user/.config"}}) {
    system.insert(QString::fromLatin1(name), QString::fromLatin1(value));
  }
  GeckoHostProcess::Config config;
  config.runtime.applicationIni = QStringLiteral("/app/application.ini");
  config.socketPath = QStringLiteral("/run/ipc/host.sock");
  config.tokenFile = QStringLiteral("/run/ipc/token");
  QString error;
  QProcessEnvironment x11 = GeckoHostProcess::environmentFor(system, config, QStringLiteral("/run/s1/home"), &error);
  for (const char *dropped : {"LD_PRELOAD", "LD_LIBRARY_PATH", "GTK_MODULES", "GIO_EXTRA_MODULES", "QT_QPA_PLATFORM",
                              "MOZ_FORCE_DISABLE_E10S", "MOZ_HEADLESS", "WAYLAND_DISPLAY"}) {
    CHECK(!x11.contains(QString::fromLatin1(dropped)));
  }
  for (const auto &[name, value] : std::initializer_list<std::pair<const char *, const char *>>{
           {"PATH", "/usr/bin"}, {"LANG", "tr_TR.UTF-8"}, {"LC_TIME", "C"}, {"DISPLAY", ":9"},
           {"XAUTHORITY", "/run/user/1000/xauth"}, {"DBUS_SESSION_BUS_ADDRESS", "unix:path=/run/user/1000/bus"},
           {"HOME", "/run/s1/home"}, {"XDG_CONFIG_HOME", "/run/s1/home/.config"},
           {"XDG_CACHE_HOME", "/run/s1/home/.cache"}, {"XDG_DATA_HOME", "/run/s1/home/.local/share"},
           {"XDG_STATE_HOME", "/run/s1/home/.local/state"}, {"TMPDIR", "/run/s1/tmp"}, {"GDK_BACKEND", "x11"},
           {"EGL_PLATFORM", "x11"}, {"MOZ_CRASHREPORTER_DISABLE", "1"}, {"MOZ_DISABLE_UPDATE_PROCESSING", "1"},
           {"MOZ_GDB_SLEEP", "0"}, {"DNG_IPC_SOCKET", "/run/ipc/host.sock"}, {"DNG_IPC_TOKEN_FILE", "/run/ipc/token"}}) {
    CHECK(x11.value(QString::fromLatin1(name)) == QString::fromLatin1(value));
  }
  CHECK(!x11.contains(QStringLiteral("MOZ_AVOID_OPENGL_ALTOGETHER")));
  // Linux audio mixers (PulseAudio / PipeWire) must identify the Gecko host as
  // DaliNira with the DaliNira icon, never inheriting spoofed properties.
  {
    const QString pulseProp = x11.value(QStringLiteral("PULSE_PROP"));
    const QString pulseOverride = x11.value(QStringLiteral("PULSE_PROP_OVERRIDE"));
    const QString pipeWireProps = x11.value(QStringLiteral("PIPEWIRE_PROPS"));
    CHECK(pulseProp == pulseOverride);
    CHECK(pulseOverride.contains(QStringLiteral("application.name=\"DaliNira\"")) &&
          pulseOverride.contains(QStringLiteral("application.id=\"dalinira\"")) &&
          pulseOverride.contains(QStringLiteral("application.icon_name=\"dalinira\"")) &&
          !pulseOverride.contains(QStringLiteral("firefox"), Qt::CaseInsensitive));
    CHECK(pipeWireProps.contains(QStringLiteral("application.name=\"DaliNira\"")) &&
          pipeWireProps.contains(QStringLiteral("application.id=\"dalinira\"")) &&
          pipeWireProps.contains(QStringLiteral("application.icon-name=\"dalinira\"")) &&
          !pipeWireProps.contains(QStringLiteral("firefox"), Qt::CaseInsensitive));
    QProcessEnvironment spoofed = system;
    spoofed.insert(QStringLiteral("PULSE_PROP_OVERRIDE"), QStringLiteral("application.icon_name=firefox"));
    spoofed.insert(QStringLiteral("PIPEWIRE_PROPS"), QStringLiteral("{ application.icon-name=\"firefox\" }"));
    const auto clean = GeckoHostProcess::environmentFor(spoofed, config, QStringLiteral("/run/s1/home"), &error);
    CHECK(clean.value(QStringLiteral("PULSE_PROP_OVERRIDE")) == pulseOverride &&
          clean.value(QStringLiteral("PIPEWIRE_PROPS")) == pipeWireProps);
  }

  // Opt-in resource timing diagnostics (no URLs/hosts): only DaliNira's own
  // explicit switch turns them on; the host variable is never inherited.
  {
    CHECK(!x11.contains(QStringLiteral("DNG_RESOURCE_DIAGNOSTICS")));
    const auto withSwitch = [&](const char *name, const char *value) {
      QProcessEnvironment opted = system;
      opted.insert(QString::fromLatin1(name), QString::fromLatin1(value));
      return GeckoHostProcess::environmentFor(opted, config, QStringLiteral("/run/s1/home"), &error);
    };
    CHECK(withSwitch("DALINIRA_GECKO_RESOURCE_DIAGNOSTICS", "1").value(QStringLiteral("DNG_RESOURCE_DIAGNOSTICS")) ==
          QStringLiteral("1"));
    CHECK(!withSwitch("DALINIRA_GECKO_RESOURCE_DIAGNOSTICS", "yes").contains(QStringLiteral("DNG_RESOURCE_DIAGNOSTICS")));
    CHECK(!withSwitch("DNG_RESOURCE_DIAGNOSTICS", "1").contains(QStringLiteral("DNG_RESOURCE_DIAGNOSTICS")));
  }

  // Opt-in Gecko profiler capture for a performance measurement: only with
  // DaliNira's own diagnostics switch and profile switch, written into the
  // persistent Gecko profile; inherited MOZ_PROFILER_* never reaches the host.
  {
    auto profiled = config;
    profiled.profileDirectory = QStringLiteral("/data/gecko/profile");
    QProcessEnvironment opted = system;
    opted.insert(QStringLiteral("DALINIRA_GECKO_RESOURCE_DIAGNOSTICS"), QStringLiteral("1"));
    opted.insert(QStringLiteral("DALINIRA_GECKO_PROFILE"), QStringLiteral("1"));
    const auto on = GeckoHostProcess::environmentFor(opted, profiled, QStringLiteral("/run/s1/home"), &error);
    CHECK(on.value(QStringLiteral("MOZ_PROFILER_STARTUP")) == QStringLiteral("1"));
    CHECK(on.value(QStringLiteral("MOZ_PROFILER_SHUTDOWN")) ==
          QStringLiteral("/data/gecko/profile/dng-gecko-profile.json"));
    CHECK(!on.value(QStringLiteral("MOZ_PROFILER_STARTUP_FEATURES")).isEmpty());
    // As Firefox: 128M entries (1 GiB); 16M held only ~36 s of a busy page.
    CHECK(on.value(QStringLiteral("MOZ_PROFILER_STARTUP_ENTRIES")) == QStringLiteral("134217728"));

    QProcessEnvironment noDiagnostics = opted;
    noDiagnostics.remove(QStringLiteral("DALINIRA_GECKO_RESOURCE_DIAGNOSTICS"));
    CHECK(!GeckoHostProcess::environmentFor(noDiagnostics, profiled, QStringLiteral("/run/s1/home"), &error)
               .contains(QStringLiteral("MOZ_PROFILER_STARTUP")));

    // No persistent profile: nowhere to keep the capture, so none.
    auto ephemeral = config;
    ephemeral.profileDirectory.clear();
    CHECK(!GeckoHostProcess::environmentFor(opted, ephemeral, QStringLiteral("/run/s1/home"), &error)
               .contains(QStringLiteral("MOZ_PROFILER_STARTUP")));

    QProcessEnvironment inherited = system;
    inherited.insert(QStringLiteral("MOZ_PROFILER_STARTUP"), QStringLiteral("1"));
    inherited.insert(QStringLiteral("MOZ_PROFILER_SHUTDOWN"), QStringLiteral("/tmp/x.json"));
    const auto leak = GeckoHostProcess::environmentFor(inherited, profiled, QStringLiteral("/run/s1/home"), &error);
    CHECK(!leak.contains(QStringLiteral("MOZ_PROFILER_STARTUP")) && !leak.contains(QStringLiteral("MOZ_PROFILER_SHUTDOWN")));
  }

  // The desktop's pointer theme: the host's private home hides the user's
  // GSettings, so GTK fell back to Adwaita over the page. Only DaliNira's own
  // validated value selects the private keyfile backend; the system's
  // GSETTINGS_BACKEND is never inherited.
  {
    CHECK(!x11.contains(QStringLiteral("GSETTINGS_BACKEND")));
    QProcessEnvironment inherited = system;
    inherited.insert(QStringLiteral("GSETTINGS_BACKEND"), QStringLiteral("memory"));
    CHECK(!GeckoHostProcess::environmentFor(inherited, config, QStringLiteral("/run/s1/home"), &error)
               .contains(QStringLiteral("GSETTINGS_BACKEND")));
    auto themed = config;
    themed.cursorTheme = QStringLiteral("breeze_cursors");
    themed.cursorSize = 24;
    CHECK(GeckoHostProcess::environmentFor(system, themed, QStringLiteral("/run/s1/home"), &error)
              .value(QStringLiteral("GSETTINGS_BACKEND")) == QStringLiteral("keyfile"));
    CHECK(GeckoHostProcess::cursorSettingsKeyfile(QStringLiteral("breeze_cursors"), 24) ==
          QByteArrayLiteral("[org/gnome/desktop/interface]\ncursor-theme='breeze_cursors'\ncursor-size=24\n"));
    CHECK(GeckoHostProcess::cursorSettingsKeyfile(QStringLiteral("Bibata-Modern Ice+2.0"), 0) ==
          QByteArrayLiteral("[org/gnome/desktop/interface]\ncursor-theme='Bibata-Modern Ice+2.0'\n"));
    for (const QString &bad : {QString(), QStringLiteral("../evil"), QStringLiteral(".hidden"),
                               QStringLiteral("a'\ncursor-size=999"), QStringLiteral("x/y"),
                               QString(129, QLatin1Char('a'))}) {
      CHECK(GeckoHostProcess::cursorSettingsKeyfile(bad, 24).isEmpty());
      auto rejected = config;
      rejected.cursorTheme = bad;
      CHECK(!GeckoHostProcess::environmentFor(system, rejected, QStringLiteral("/run/s1/home"), &error)
                 .contains(QStringLiteral("GSETTINGS_BACKEND")));
    }
    // An out-of-range size keeps the theme and drops only the size.
    CHECK(GeckoHostProcess::cursorSettingsKeyfile(QStringLiteral("breeze_cursors"), 4096) ==
          QByteArrayLiteral("[org/gnome/desktop/interface]\ncursor-theme='breeze_cursors'\n"));

    // Themes the user installed (~/.local/share/icons, ~/.icons) stay
    // visible to GTK despite the private HOME: XCURSOR_PATH lists the user's
    // and the system's icon directories, only with a themed host.
    CHECK(!x11.contains(QStringLiteral("XCURSOR_PATH")));
    const auto themedEnv = GeckoHostProcess::environmentFor(system, themed, QStringLiteral("/run/s1/home"), &error);
    CHECK(themedEnv.value(QStringLiteral("XCURSOR_PATH")) ==
          QStringLiteral("/home/user/.local/share/icons:/home/user/.icons:/usr/local/share/icons:"
                         "/usr/share/icons:/usr/share/pixmaps"));
    QProcessEnvironment dataDirs = system;
    dataDirs.insert(QStringLiteral("XDG_DATA_HOME"), QStringLiteral("/data/me"));
    dataDirs.insert(QStringLiteral("XDG_DATA_DIRS"), QStringLiteral("/opt/share:relative:/usr/share"));
    dataDirs.insert(QStringLiteral("XCURSOR_PATH"), QStringLiteral("/session/cursors:rel/x:/usr/share/icons"));
    CHECK(GeckoHostProcess::environmentFor(dataDirs, themed, QStringLiteral("/run/s1/home"), &error)
              .value(QStringLiteral("XCURSOR_PATH")) ==
          QStringLiteral("/session/cursors:/usr/share/icons:/data/me/icons:/home/user/.icons:/opt/share/icons:"
                         "/usr/share/pixmaps"));
    CHECK(!GeckoHostProcess::environmentFor(dataDirs, config, QStringLiteral("/run/s1/home"), &error)
               .contains(QStringLiteral("XCURSOR_PATH")));

    // A change of the desktop's theme while the host runs: the keyfile is
    // replaced whole (GTK's keyfile backend reloads it); an unsafe name
    // leaves the current one in place.
    QTemporaryDir cursorHome;
    CHECK(cursorHome.isValid());
    const QString keyfile = cursorHome.path() + QStringLiteral("/.config/glib-2.0/settings/keyfile");
    CHECK(QDir().mkpath(cursorHome.path() + QStringLiteral("/.config")));
    const auto readKeyfile = [&] {
      QFile file(keyfile);
      return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    CHECK(GeckoHostProcess::writeCursorSettings(cursorHome.path(), QStringLiteral("breeze_cursors"), 24));
    CHECK(readKeyfile() == GeckoHostProcess::cursorSettingsKeyfile(QStringLiteral("breeze_cursors"), 24));
    CHECK((QFileInfo(keyfile).permissions() & (QFile::ReadGroup | QFile::ReadOther)) == 0);
    CHECK(GeckoHostProcess::writeCursorSettings(cursorHome.path(), QStringLiteral("Breeze_Light"), 32));
    CHECK(readKeyfile() == GeckoHostProcess::cursorSettingsKeyfile(QStringLiteral("Breeze_Light"), 32));
    CHECK(!GeckoHostProcess::writeCursorSettings(cursorHome.path(), QStringLiteral("../evil"), 24));
    CHECK(readKeyfile() == GeckoHostProcess::cursorSettingsKeyfile(QStringLiteral("Breeze_Light"), 32));
    CHECK(QDir(cursorHome.path() + QStringLiteral("/.config/glib-2.0/settings"))
              .entryList(QDir::Files | QDir::Hidden) == QStringList{QStringLiteral("keyfile")});
  }

  // Test extension (tests only): never inherited from the system environment,
  // passed only with testInput, only as an absolute canonical regular .xpi file.
  {
    CHECK(!x11.contains(QStringLiteral("DNG_TEST_EXTENSION_XPI")) && !x11.contains(QStringLiteral("DNG_TEST_INPUT")));
    QProcessEnvironment inherited = system;
    inherited.insert(QStringLiteral("DNG_TEST_EXTENSION_XPI"), QStringLiteral("/tmp/x.xpi"));
    inherited.insert(QStringLiteral("DNG_TEST_INPUT"), QStringLiteral("1"));
    const auto noLeak = GeckoHostProcess::environmentFor(inherited, config, QStringLiteral("/run/s1/home"), &error);
    CHECK(!noLeak.isEmpty() && !noLeak.contains(QStringLiteral("DNG_TEST_EXTENSION_XPI")) &&
          !noLeak.contains(QStringLiteral("DNG_TEST_INPUT")));
    QTemporaryDir dir;
    const QString canonical = QFileInfo(dir.path()).canonicalFilePath();
    const QString xpi = canonical + QStringLiteral("/ublock_origin.xpi");
    QFile file(xpi);
    CHECK(file.open(QIODevice::WriteOnly) && file.write("PK\x03\x04", 4) == 4);
    file.close();
    GeckoHostProcess::Config extension = config;
    const auto launch = [&](const QString &path, bool testInput) {
      extension.testInput = testInput;
      extension.testExtensionXpi = path;
      error.clear();
      return GeckoHostProcess::environmentFor(system, extension, QStringLiteral("/run/s1/home"), &error);
    };
    const auto accepted = launch(xpi, true);
    CHECK(accepted.value(QStringLiteral("DNG_TEST_EXTENSION_XPI")) == xpi &&
          accepted.value(QStringLiteral("DNG_TEST_INPUT")) == QStringLiteral("1"));
    CHECK(launch(xpi, false).isEmpty() && error.contains(QStringLiteral("test extension")));  // only with testInput
    QFile::link(xpi, canonical + QStringLiteral("/link.xpi"));
    {
      QFile empty(canonical + QStringLiteral("/empty.xpi"));
      CHECK(empty.open(QIODevice::WriteOnly));
    }
    QFile::copy(xpi, canonical + QStringLiteral("/archive.zip"));
    QDir(canonical).mkdir(QStringLiteral("dir.xpi"));
    for (const QString &bad : {QStringLiteral("ublock_origin.xpi"), canonical + QStringLiteral("/missing.xpi"),
                               canonical + QStringLiteral("/link.xpi"), canonical + QStringLiteral("/empty.xpi"),
                               canonical + QStringLiteral("/archive.zip"), canonical + QStringLiteral("/dir.xpi"),
                               canonical + QStringLiteral("/../") + QFileInfo(canonical).fileName() +
                                   QStringLiteral("/ublock_origin.xpi")})
      CHECK(launch(bad, true).isEmpty() && error.contains(QStringLiteral("test extension")));
  }

  // GPU selection passes only with values that choose an installed driver.
  CHECK(!x11.contains(QStringLiteral("__EGL_VENDOR_LIBRARY_FILENAMES")));
  const auto gpu = [&](const char *name, const char *value) {
    QProcessEnvironment with = system;
    with.insert(QString::fromLatin1(name), QString::fromLatin1(value));
    return GeckoHostProcess::environmentFor(with, config, QStringLiteral("/run/s1/home"), &error)
               .value(QString::fromLatin1(name), QStringLiteral("<dropped>")) == QString::fromLatin1(value);
  };
  CHECK(gpu("__GLX_VENDOR_LIBRARY_NAME", "mesa") && gpu("__GLX_VENDOR_LIBRARY_NAME", "nvidia"));
  CHECK(!gpu("__GLX_VENDOR_LIBRARY_NAME", "../../tmp/evil") && !gpu("__GLX_VENDOR_LIBRARY_NAME", ""));
  CHECK(!gpu("__GLX_VENDOR_LIBRARY_NAME", "mesa\n") && !gpu("DRI_PRIME", "1\n") && !gpu("CUDA_VISIBLE_DEVICES", "0\n"));
  CHECK(!gpu("__GLX_VENDOR_LIBRARY_NAME", "mesa nvidia") && !gpu("__GLX_VENDOR_LIBRARY_NAME", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
  CHECK(gpu("DRI_PRIME", "1") && gpu("DRI_PRIME", "pci-0000_01_00_0") && !gpu("DRI_PRIME", "1; rm"));
  CHECK(gpu("__NV_PRIME_RENDER_OFFLOAD", "1") && !gpu("__NV_PRIME_RENDER_OFFLOAD", "yes"));
  CHECK(gpu("__VK_LAYER_NV_optimus", "NVIDIA_only") && !gpu("__VK_LAYER_NV_optimus", "/tmp/layer"));
  CHECK(gpu("CUDA_VISIBLE_DEVICES", "") && gpu("CUDA_VISIBLE_DEVICES", "0,1") && !gpu("CUDA_VISIBLE_DEVICES", "GPU-x"));
  for (const char *file : {"/tmp/evil.json", "egl_vendor.d/50_mesa.json", "/usr/share/glvnd/egl_vendor.d/../../../tmp/x.json",
                           "/usr/share/glvnd/egl_vendor.d/missing.json", "/usr/share/glvnd/egl_vendor.d/50_mesa.so"})
    CHECK(!gpu("__EGL_VENDOR_LIBRARY_FILENAMES", file));
  CHECK(!gpu("__EGL_VENDOR_LIBRARY_FILENAMES", "") && !gpu("__EGL_VENDOR_LIBRARY_FILENAMES", ":"));
  if (QFileInfo(QStringLiteral("/usr/share/glvnd/egl_vendor.d/50_mesa.json")).ownerId() == 0) {
    CHECK(gpu("__EGL_VENDOR_LIBRARY_FILENAMES", "/usr/share/glvnd/egl_vendor.d/50_mesa.json"));
    // Every entry must pass, and at most four.
    CHECK(!gpu("__EGL_VENDOR_LIBRARY_FILENAMES", "/usr/share/glvnd/egl_vendor.d/50_mesa.json:/tmp/evil.json"));
    CHECK(!gpu("__EGL_VENDOR_LIBRARY_FILENAMES", "/usr/share/glvnd/egl_vendor.d/50_mesa.json\n"));
    CHECK(!gpu("__EGL_VENDOR_LIBRARY_FILENAMES",
               "/usr/share/glvnd/egl_vendor.d/50_mesa.json:/usr/share/glvnd/egl_vendor.d/50_mesa.json:"
               "/usr/share/glvnd/egl_vendor.d/50_mesa.json:/usr/share/glvnd/egl_vendor.d/50_mesa.json:"
               "/usr/share/glvnd/egl_vendor.d/50_mesa.json"));
  }
  // A manifest that is a symbolic link (here to a system one) never passes.
  {
    QTemporaryDir dir;
    const QString link = dir.path() + QStringLiteral("/50_mesa.json");
    QFile::link(QStringLiteral("/usr/share/glvnd/egl_vendor.d/50_mesa.json"), link);
    CHECK(!gpu("__EGL_VENDOR_LIBRARY_FILENAMES", link.toUtf8().constData()));
  }
  for (const char *file : {"/tmp/icd.json", "/usr/share/vulkan/icd.d/../../../tmp/icd.json"})
    CHECK(!gpu("VK_DRIVER_FILES", file) && !gpu("VK_ICD_FILENAMES", file));
  if (QFileInfo(QStringLiteral("/usr/share/vulkan/icd.d/intel_icd.json")).ownerId() == 0)
    CHECK(gpu("VK_DRIVER_FILES", "/usr/share/vulkan/icd.d/intel_icd.json"));
  for (const char *dropped : {"LIBVA_DRIVERS_PATH", "__EGL_VENDOR_LIBRARY_DIRS", "VK_ADD_DRIVER_FILES", "LIBGL_DRIVERS_PATH"})
    CHECK(!gpu(dropped, "/usr/lib/dri"));

  config.display = GeckoHostProcess::Display::Headless;
  const QProcessEnvironment headless = GeckoHostProcess::environmentFor(system, config, QStringLiteral("/run/s1/home"), &error);
  CHECK(!headless.contains(QStringLiteral("DISPLAY")) && !headless.contains(QStringLiteral("XAUTHORITY")));
  CHECK(!headless.contains(QStringLiteral("WAYLAND_DISPLAY")) && !headless.contains(QStringLiteral("GDK_BACKEND")));
  CHECK(headless.value(QStringLiteral("MOZ_HEADLESS")) == QStringLiteral("1"));
  CHECK(headless.value(QStringLiteral("MOZ_AVOID_OPENGL_ALTOGETHER")) == QStringLiteral("1"));

  config.display = GeckoHostProcess::Display::SoftwareX11;
  system.insert(QStringLiteral("MOZ_HEADLESS"), QStringLiteral("1"));
  system.insert(QStringLiteral("MOZ_AVOID_OPENGL_ALTOGETHER"), QStringLiteral("0"));
  const auto softwareX11 = GeckoHostProcess::environmentFor(system, config, QStringLiteral("/run/s1/home"), &error);
  CHECK(softwareX11.value(QStringLiteral("DISPLAY")) == QStringLiteral(":9"));
  CHECK(softwareX11.value(QStringLiteral("GDK_BACKEND")) == QStringLiteral("x11"));
  CHECK(softwareX11.value(QStringLiteral("MOZ_AVOID_OPENGL_ALTOGETHER")) == QStringLiteral("1"));
  CHECK(!softwareX11.contains(QStringLiteral("MOZ_HEADLESS")));
  CHECK(!softwareX11.contains(QStringLiteral("WAYLAND_DISPLAY")));
  config.display = GeckoHostProcess::Display::X11;
  const auto ordinaryX11 = GeckoHostProcess::environmentFor(system, config, QStringLiteral("/run/s1/home"), &error);
  CHECK(!ordinaryX11.contains(QStringLiteral("MOZ_AVOID_OPENGL_ALTOGETHER")));
  system.remove(QStringLiteral("DISPLAY"));
  config.display = GeckoHostProcess::Display::SoftwareX11;
  CHECK(GeckoHostProcess::environmentFor(system, config, QStringLiteral("/run/s1/home"), &error).isEmpty());
  config.display = GeckoHostProcess::Display::X11;
  error.clear();
  CHECK(GeckoHostProcess::environmentFor(system, config, QStringLiteral("/run/s1/home"), &error).isEmpty() &&
        error.contains(QStringLiteral("X11 display")));
  CHECK(GeckoHostProcess::argumentsFor(config, QStringLiteral("/run/s1/profile")) ==
        QStringList({QStringLiteral("-app"), QStringLiteral("/app/application.ini"), QStringLiteral("--new-instance"),
                     QStringLiteral("-profile"), QStringLiteral("/run/s1/profile")}));
  {
    QTemporaryDir wlDir;
    CHECK(wlDir.isValid());
    const QString canonicalDir = QFileInfo(wlDir.path()).canonicalFilePath();
    CHECK(::chmod(QFile::encodeName(canonicalDir).constData(), 0700) == 0);
    const QString wlSocket = canonicalDir + QStringLiteral("/w");
    QLocalServer server;
    CHECK(server.listen(wlSocket));
    GeckoHostProcess::Config wlConfig = config;
    wlConfig.privateWaylandDisplay = wlSocket;
    wlConfig.display = GeckoHostProcess::Display::SoftwareWaylandPrototype;
    QProcessEnvironment wlSystem = system;
    wlSystem.insert(QStringLiteral("DISPLAY"), QStringLiteral(":9"));
    wlSystem.insert(QStringLiteral("__NV_PRIME_RENDER_OFFLOAD"), QStringLiteral("1"));
    wlSystem.insert(QStringLiteral("DRI_PRIME"), QStringLiteral("1"));
    const auto swWayland = GeckoHostProcess::environmentFor(wlSystem, wlConfig, QStringLiteral("/run/s1/home"), &error);
    CHECK(!swWayland.isEmpty());
    CHECK(swWayland.value(QStringLiteral("WAYLAND_DISPLAY")) == wlSocket);
    CHECK(swWayland.value(QStringLiteral("GDK_BACKEND")) == QStringLiteral("wayland"));
    CHECK(swWayland.value(QStringLiteral("MOZ_AVOID_OPENGL_ALTOGETHER")) == QStringLiteral("1"));
    CHECK(!swWayland.contains(QStringLiteral("DISPLAY")) && !swWayland.contains(QStringLiteral("__NV_PRIME_RENDER_OFFLOAD")));
    if (QFileInfo(QStringLiteral("/usr/share/glvnd/egl_vendor.d/50_mesa.json")).ownerId() == 0) {
      wlConfig.display = GeckoHostProcess::Display::IntelGpuWaylandPrototype;
      const auto gpuWayland = GeckoHostProcess::environmentFor(wlSystem, wlConfig, QStringLiteral("/run/s1/home"), &error);
      CHECK(!gpuWayland.isEmpty());
      CHECK(gpuWayland.value(QStringLiteral("WAYLAND_DISPLAY")) == wlSocket);
      CHECK(gpuWayland.value(QStringLiteral("GDK_BACKEND")) == QStringLiteral("wayland"));
      CHECK(gpuWayland.value(QStringLiteral("EGL_PLATFORM")) == QStringLiteral("wayland"));
      CHECK(gpuWayland.value(QStringLiteral("MOZ_ENABLE_WAYLAND")) == QStringLiteral("1"));
      CHECK(gpuWayland.value(QStringLiteral("MOZ_WEBRENDER")) == QStringLiteral("1"));
      CHECK(gpuWayland.value(QStringLiteral("__EGL_VENDOR_LIBRARY_FILENAMES")) ==
            QStringLiteral("/usr/share/glvnd/egl_vendor.d/50_mesa.json"));
      CHECK(!gpuWayland.contains(QStringLiteral("MOZ_AVOID_OPENGL_ALTOGETHER")));
      CHECK(!gpuWayland.contains(QStringLiteral("DISPLAY")) && !gpuWayland.contains(QStringLiteral("DRI_PRIME")) &&
            !gpuWayland.contains(QStringLiteral("__NV_PRIME_RENDER_OFFLOAD")));
    }
    server.close();
  }
  std::cout << "PASS launch environment" << std::endl;
}

// A client of a GeckoIpcServer in this process (its pid is the peer pid).
struct IpcClient {
  QLocalSocket socket;
  QByteArray buffer;
  explicit IpcClient(const QString &path) {
    socket.connectToServer(path);
    CHECK(socket.waitForConnected(2000));
  }
  void raw(const QByteArray &bytes) {
    socket.write(bytes);
    socket.flush();
  }
  void send(const QJsonObject &message) {
    const QByteArray payload = QJsonDocument(message).toJson(QJsonDocument::Compact);
    QByteArray frame(4, Qt::Uninitialized);
    qToBigEndian<quint32>(static_cast<quint32>(payload.size()), frame.data());
    raw(frame + payload);
  }
  QJsonObject next() {
    QJsonObject message;
    CHECK(waitUntil([&] {
      buffer += socket.readAll();
      if (buffer.size() < 4) return false;
      const quint32 length = qFromBigEndian<quint32>(buffer.constData());
      if (buffer.size() < 4 + qsizetype(length)) return false;
      message = QJsonDocument::fromJson(buffer.mid(4, length)).object();
      buffer.remove(0, 4 + length);
      return true;
    }, 3000));
    return message;
  }
};

struct IpcFixture {
  GeckoIpcServer server;
  QString closedReason;
  QString rejectedReason;
  QString token;
  explicit IpcFixture(const QString &dir) {
    QString error;
    CHECK(server.listen(dir, &error));
    server.setExpectedPeerPid(QCoreApplication::applicationPid());
    QObject::connect(&server, &GeckoIpcServer::sessionClosed, [this](const QString &why) { closedReason = why; });
    QObject::connect(&server, &GeckoIpcServer::connectionRejected, [this](const QString &why) { rejectedReason = why; });
    QFile file(server.tokenFilePath());
    CHECK(file.open(QIODevice::ReadOnly));
    token = QString::fromLatin1(file.readAll().trimmed());
  }
  QJsonObject hello(const QJsonArray &protocols = {1, 2, 3}) const {
    return {{"type", "hello"}, {"protocol", 1}, {"supportedProtocols", protocols},
            {"sessionId", QStringLiteral("0123456789abcdef0123456789abcdef")}, {"token", token},
            {"pid", QCoreApplication::applicationPid()}};
  }
  bool closed(const char *fragment) {
    return waitUntil([&] { return closedReason.contains(QString::fromLatin1(fragment)); }, 3000);
  }
};

mode_t modeOf(const QString &path) {
  struct stat st {};
  return ::lstat(QFile::encodeName(path).constData(), &st) == 0 ? st.st_mode & 07777 : 0;
}

void checkTranslationNegotiation(const QString &base) {
  for (int features = 0; features < 4; ++features) {
    IpcFixture f(base + QStringLiteral("/features%1").arg(features));
    IpcClient client(f.server.socketPath());
    auto hello = f.hello();
    QJsonArray offered;
    if (features & 1) offered.append(QStringLiteral("page-operations-v1"));
    if (features & 2) offered.append(QStringLiteral("translation-runtime-v1"));
    hello.insert(QStringLiteral("features"), offered);
    client.send(hello);
    const auto welcome = client.next();
    CHECK(f.server.supportsTranslationOperations() == (features == 3));
    CHECK(welcome.value(QStringLiteral("features")).toArray().contains(QStringLiteral("translation-runtime-v1")) == (features == 3));
    client.socket.disconnectFromServer();
    CHECK(waitUntil([&] { return !f.server.isAuthenticated(); }));
    CHECK(!f.server.supportsTranslationOperations());
  }
  std::cout << "PASS translation feature dependencies and disconnect revocation" << std::endl;
}

void checkWebAppNavigationProtocol(const QString &base) {
  // The optional activation marker is negotiated, boolean and top-level only.
  for (int mode = 0; mode < 4; ++mode) {
    IpcFixture f(base + QStringLiteral("/app-nav%1").arg(mode));
    f.server.setNetworkFilterEnabled(true);
    IpcClient client(f.server.socketPath());
    QJsonObject hello = f.hello();
    QJsonArray features{"network-filter-v1"};
    if (mode != 1) features.append(QStringLiteral("web-app-navigation-v1"));
    hello.insert("features", features);
    client.send(hello);
    const QJsonObject welcome = client.next();
    CHECK(welcome.value("features").toArray().contains(QStringLiteral("web-app-navigation-v1")) == (mode != 1));
    int received = 0;
    QObject::connect(&f.server, &GeckoIpcServer::messageReceived, [&](const QJsonObject &) { ++received; });
    client.send({{"type", "network-request"}, {"sessionId", welcome.value("sessionId")}, {"sequence", 1},
      {"tabId", QStringLiteral("tab-") + QString(32, QLatin1Char('b'))}, {"networkId", QString(32, QLatin1Char('a'))},
      {"url", "https://external.example/"}, {"firstPartyUrl", "https://external.example/"},
      {"destination", mode == 2 ? "iframe" : "document"}, {"method", "GET"},
      {"userNavigation", mode == 3 ? QJsonValue("true") : QJsonValue(true)}});
    if (mode == 0) CHECK(waitUntil([&] { return received == 1; }) && f.closedReason.isEmpty());
    else CHECK(f.closed("invalid network-request event") && received == 0);
  }
  std::cout << "PASS negotiated web app navigation activation and message validation" << std::endl;
}

void checkIpcServer(const QString &base) {
  int n = 0;
  const auto dir = [&] { return base + QStringLiteral("/i%1").arg(++n); };
  checkTranslationNegotiation(makePrivateDirectory(base + QStringLiteral("/translation")));
  {
    const QString path = dir();
    IpcFixture f(path);
    CHECK(modeOf(path) == 0700 && modeOf(f.server.tokenFilePath()) == 0600 && QFile::exists(f.server.socketPath()));
    QString error;
    GeckoIpcServer again;
    CHECK(!again.listen(path, &error));  // never reuses an existing directory
    CHECK(!f.server.send({{"type", "load_url"}}));  // nothing before authentication
    IpcClient client(f.server.socketPath());
    client.send(f.hello());
    const QJsonObject welcome = client.next();
    CHECK(welcome.value("type") == "welcome" && welcome.value("protocol") == 3 &&
          welcome.value("sessionId") == "0123456789abcdef0123456789abcdef" &&
          welcome.value("windowTag").toString() == f.server.windowTag() && f.server.isAuthenticated());
    // One session only.
    IpcClient second(f.server.socketPath());
    CHECK(waitUntil([&] { return f.rejectedReason.contains(QStringLiteral("session already exists")); }));
    // Commands carry the session id and increasing sequence numbers.
    CHECK(f.server.send({{"type", "list_tabs"}}) && f.server.send({{"type", "list_tabs"}}));
    const QJsonObject first = client.next(), next = client.next();
    CHECK(first.value("sessionId") == welcome.value("sessionId") && first.value("commandSequence") == 1 &&
          next.value("commandSequence") == 2);
    // An unknown event in sequence is ignored; an event out of sequence ends the session.
    QStringList received;
    QObject::connect(&f.server, &GeckoIpcServer::messageReceived,
                     [&](const QJsonObject &m) { received.append(m.value("type").toString()); });
    client.send({{"type", "something-new"}, {"sessionId", welcome.value("sessionId")}, {"sequence", 1}});
    client.send({{"type", "focus"}, {"reason", "x"}, {"active", true}, {"sessionId", welcome.value("sessionId")}, {"sequence", 2}});
    CHECK(waitUntil([&] { return received == QStringList{QStringLiteral("focus")}; }));
    client.send({{"type", "focus"}, {"reason", "x"}, {"active", true}, {"sessionId", welcome.value("sessionId")}, {"sequence", 2}});
    CHECK(f.closed("stale or reordered"));
    f.server.shutdown();
    CHECK(!QFileInfo::exists(f.server.socketPath()) && !QFileInfo::exists(path));
  }
  const auto authenticated = [&](IpcFixture &f, IpcClient &client) {
    client.send(f.hello());
    return client.next().value("sessionId").toString();
  };
  const auto expectEnd = [&](const char *what, const std::function<void(IpcFixture &, IpcClient &, const QString &)> &act,
                             const char *reason) {
    IpcFixture f(dir());
    IpcClient client(f.server.socketPath());
    act(f, client, authenticated(f, client));
    if (!f.closed(reason)) std::cout << what << ": '" << f.closedReason.toStdString() << "'" << std::endl;
    CHECK(f.closedReason.contains(QString::fromLatin1(reason)));
  };
  expectEnd("oversized", [](IpcFixture &, IpcClient &c, const QString &) { c.raw(QByteArray::fromHex("00010001") + "x"); },
            "invalid frame length");
  expectEnd("utf8", [](IpcFixture &, IpcClient &c, const QString &) { c.raw(QByteArray::fromHex("00000002c328")); },
            "invalid UTF-8");
  expectEnd("not json", [](IpcFixture &, IpcClient &c, const QString &) { c.raw(QByteArray::fromHex("000000025b5d")); },
            "malformed frame");
  expectEnd("other session", [](IpcFixture &, IpcClient &c, const QString &) {
    c.send({{"type", "focus"}, {"reason", "x"}, {"active", true}, {"sessionId", "ffffffffffffffffffffffffffffffff"}, {"sequence", 1}});
  }, "stale or reordered");
  expectEnd("bad tab id", [](IpcFixture &, IpcClient &c, const QString &session) {
    c.send({{"type", "tab-closed"}, {"tabId", "tab-../../x"}, {"sessionId", session}, {"sequence", 1}});
  }, "invalid tab-closed event");
  expectEnd("bad window tag", [](IpcFixture &, IpcClient &c, const QString &session) {
    c.send({{"type", "window-tagged"}, {"tag", "0000"}, {"sessionId", session}, {"sequence", 1}});
  }, "invalid window-tagged event");

  const auto expectRefused = [&](const char *what, const std::function<void(IpcFixture &, IpcClient &)> &act, const char *reason) {
    IpcFixture f(dir());
    IpcClient client(f.server.socketPath());
    act(f, client);
    if (!f.closed(reason)) std::cout << what << ": '" << f.closedReason.toStdString() << "'" << std::endl;
    CHECK(f.closedReason.contains(QString::fromLatin1(reason)) && !f.server.isAuthenticated());
  };
  expectRefused("wrong token", [](IpcFixture &f, IpcClient &c) {
    QJsonObject hello = f.hello();
    hello.insert("token", QString(64, QLatin1Char('0')));
    c.send(hello);
  }, "authentication failed");
  expectRefused("wrong pid", [](IpcFixture &f, IpcClient &c) {
    QJsonObject hello = f.hello();
    hello.insert("pid", 1);
    c.send(hello);
  }, "authentication failed");
  expectRefused("old protocol", [](IpcFixture &f, IpcClient &c) { c.send(f.hello({1, 2})); }, "does not support protocol 3");
  expectRefused("no hello", [](IpcFixture &f, IpcClient &) { f.server.setHelloTimeout(1); }, "no hello in time");
  {
    IpcFixture f(dir());
    f.server.setExpectedPeerPid(1);  // another process
    IpcClient client(f.server.socketPath());
    CHECK(waitUntil([&] { return f.rejectedReason.contains(QStringLiteral("is not the launched host")); }));
  }
  {
    QString error;
    GeckoIpcServer server;
    CHECK(!server.listen(base + QLatin1Char('/') + QString(120, QLatin1Char('x')), &error) &&
          error.contains(QStringLiteral("too long")));
  }
  std::cout << "PASS ipc transport" << std::endl;
}

// M3-B6: the core-feature events are accepted only after negotiation and
// only in their exact, bounded shapes; anything else ends the session.
void checkCoreProtocol(const QString &base) {
  QByteArray png;
  {
    QImage image(16, 16, QImage::Format_ARGB32);
    image.fill(Qt::red);
    QBuffer buffer(&png);
    CHECK(buffer.open(QIODevice::WriteOnly) && image.save(&buffer, "PNG"));
  }
  const auto valid = [](const char *type, const QJsonObject &message) {
    return GeckoIpcServer::isValidCoreEvent(QString::fromLatin1(type), message);
  };
  const auto with = [](QJsonObject message, const char *key, const QJsonValue &value) {
    message.insert(QString::fromLatin1(key), value);
    return message;
  };
  const auto without = [](QJsonObject message, const char *key) {
    message.remove(QString::fromLatin1(key));
    return message;
  };

  const QJsonObject favicon{{"documentId", "42"}, {"png", QString::fromLatin1(png.toBase64())}};
  CHECK(valid("favicon", favicon));
  CHECK(!valid("favicon", with(favicon, "unrecognized", true)));
  CHECK(!valid("favicon", with(favicon, "png", QString::fromLatin1(QByteArray("GIF89a-not-png").toBase64()))));
  CHECK(!valid("favicon", with(favicon, "png", QStringLiteral("!!!not base64"))));
  CHECK(!valid("favicon", with(favicon, "png", QString::fromLatin1((png + QByteArray(17000, 'x')).toBase64()))));
  CHECK(!valid("favicon", without(favicon, "documentId")) && !valid("favicon", with(favicon, "documentId", QString(65, '1'))));

  const QJsonObject found{{"documentId", "42"}, {"findSequence", 3}, {"current", 2}, {"total", 5}, {"found", true}};
  CHECK(valid("find-result", found) && valid("find-result", with(with(found, "current", 0), "total", 0)));
  CHECK(!valid("find-result", with(found, "current", 6)) && !valid("find-result", with(found, "total", -1)));
  CHECK(!valid("find-result", with(found, "findSequence", 0)) && !valid("find-result", with(found, "current", 1.5)));
  CHECK(!valid("find-result", without(found, "found")) && !valid("find-result", with(found, "total", 1000001)));

  const QJsonObject cookie{{"name", "sid"}, {"value", "v"}, {"domain", ".example.com"}, {"path", "/"},
                           {"secure", true}, {"httpOnly", true}};
  const QJsonObject download{{"documentId", "42"}, {"url", "https://example.com/files/a.zip"},
                             {"referrer", "https://example.com/page"}, {"suggestedName", "a.zip"},
                             {"mimeType", "application/zip"}, {"totalBytes", 1024}, {"userAgent", "Gecko"},
                             {"cookies", QJsonArray{cookie}}};
  CHECK(valid("download-request", download) && valid("download-request", with(download, "totalBytes", -1)));
  CHECK(valid("download-request", with(with(download, "referrer", ""), "suggestedName", "")));
  for (const char *url : {"file:///etc/passwd", "javascript:alert(1)", "data:text/plain,x", "blob:https://example.com/1",
                          "about:blank", "ftp://example.com/a"})
    CHECK(!valid("download-request", with(download, "url", QString::fromLatin1(url))));
  // A page chooses these: the event is kept (the session survives) and
  // GeckoBackend::downloadContext(), which starts with this check, refuses them.
  for (const char *url : {"https://", "https://user:secret@example.com/a", "https://odd!host.example/a.zip"}) {
    CHECK(valid("download-request", with(download, "url", QString::fromLatin1(url))));
    CHECK(!isGeckoPageWebUrl(QString::fromLatin1(url)));
  }
  CHECK(!valid("download-request", with(download, "referrer", "file:///home")));
  CHECK(!valid("download-request", with(download, "suggestedName", QString(256, 'a'))));
  CHECK(!valid("download-request", with(download, "totalBytes", -2)) && !valid("download-request", without(download, "cookies")));
  CHECK(!valid("download-request", with(download, "cookies", QJsonArray{with(cookie, "extra", 1)})));
  CHECK(!valid("download-request", with(download, "cookies", QJsonArray{with(cookie, "name", "")})));
  CHECK(!valid("download-request", with(download, "cookies", QJsonArray{with(cookie, "secure", "yes")})));
  QJsonArray many;
  for (int i = 0; i < 65; ++i) many.append(cookie);
  CHECK(!valid("download-request", with(download, "cookies", many)));
  CHECK(valid("download-blocked", {{"reason", "unsupported-scheme"}}) && !valid("download-blocked", {{"reason", "x"}}));

  const QString id(32, QLatin1Char('a'));
  const QJsonObject permission{{"documentId", "42"}, {"permissionId", id}, {"kind", "geolocation"},
                               {"origin", "https://maps.example.com"}};
  CHECK(valid("permission-request", permission) && valid("permission-request", with(permission, "kind", "notifications")) &&
        valid("permission-request", with(permission, "kind", "protected-content")));
  CHECK(valid("permission-request", with(permission, "origin", "http://127.0.0.1:8080")));
  // Meeting microphone (A1) and camera (C1): the microphone and the camera,
  // alone or together, are offered; screen sharing is not.
  for (const char *kind : {"microphone", "camera", "camera-microphone"})
    CHECK(valid("permission-request", with(permission, "kind", QString::fromLatin1(kind))));
  for (const char *kind : {"screen", "camera+microphone", "Camera", "midi", "persistent-storage", ""})
    CHECK(!valid("permission-request", with(permission, "kind", QString::fromLatin1(kind))));
  // The tab's capture state: exactly two booleans, microphone and camera.
  CHECK(valid("media-capture", {{"microphone", true}, {"camera", false}}) &&
        valid("media-capture", {{"microphone", false}, {"camera", true}}) &&
        valid("media-capture", {{"microphone", false}, {"camera", false}}));
  CHECK(!valid("media-capture", {}) && !valid("media-capture", {{"microphone", true}}) &&
        !valid("media-capture", {{"camera", true}}) &&
        !valid("media-capture", {{"microphone", "yes"}, {"camera", false}}) &&
        !valid("media-capture", {{"microphone", true}, {"camera", "yes"}}) &&
        !valid("media-capture", {{"microphone", 1}, {"camera", 0}}) &&
        !valid("media-capture", {{"microphone", true}, {"camera", true}, {"screen", true}}));
  CHECK(GeckoIpcServer::isCoreEvent(QStringLiteral("media-capture")));
  for (const char *origin : {"https://example.com/path", "https://example.com/?q", "https://u:p@example.com",
                             "file:///", "chrome://browser", "about:blank", "https://"})
    CHECK(!valid("permission-request", with(permission, "origin", QString::fromLatin1(origin))));
  CHECK(!valid("permission-request", with(permission, "permissionId", "../" + id.left(29))));
  // Camera C2: a media request names its cameras and microphones (at most 16
  // names each, 1..256 characters, no control characters).
  const QJsonObject media = with(permission, "kind", "camera-microphone");
  CHECK(valid("permission-request", with(with(media, "cameras", QJsonArray{"DaliNira Test"}), "microphones", QJsonArray{})));
  CHECK(valid("permission-request", with(with(permission, "kind", "microphone"), "microphones", QJsonArray{"Mic A", "Mic B"})));
  QJsonArray sixteen, seventeen;
  for (int i = 0; i < 16; ++i) sixteen.append(QStringLiteral("cam %1").arg(i));
  seventeen = sixteen;
  seventeen.append(QStringLiteral("one more"));
  CHECK(valid("permission-request", with(media, "cameras", sixteen)));
  CHECK(valid("permission-request", with(media, "cameras", QJsonArray{QString(256, QLatin1Char('x'))})));
  for (const QJsonValue &bad : {QJsonValue("DaliNira Test"), QJsonValue(QJsonArray{7}), QJsonValue(QJsonArray{""}),
                                QJsonValue(QJsonArray{QString(257, QLatin1Char('x'))}), QJsonValue(QJsonArray{"a\nb"}),
                                QJsonValue(QJsonArray{QStringLiteral("del\x7f")}), QJsonValue(seventeen)}) {
    CHECK(!valid("permission-request", with(media, "cameras", bad)));
    CHECK(!valid("permission-request", with(media, "microphones", bad)));
  }
  CHECK(!valid("permission-request", with(permission, "cameras", QJsonArray{"DaliNira Test"})));
  CHECK(!valid("permission-request", with(with(permission, "kind", "notifications"), "microphones", QJsonArray{})));
  // A host Qt cannot parse: kept (the session denies it), never fatal.
  CHECK(valid("permission-request", with(permission, "origin", "https://odd!host.example")) &&
        !isGeckoPageWebUrl(QStringLiteral("https://odd!host.example")));
  CHECK(valid("permission-cancelled", {{"permissionId", id}}) && !valid("permission-cancelled", {{"permissionId", "x"}}));
  CHECK(!valid("something-else", favicon) && !GeckoIpcServer::isCoreEvent(QStringLiteral("state")));

  // drm-v1 schema validation: strict fields, bounded strings, valid enums and origins.
  {
    const QJsonObject drmStatus{
        {"type", "drm-status"}, {"sessionId", id}, {"sequence", 1},
        {"supported", true}, {"enabled", true}, {"widevineEnabled", true},
        {"installed", true}, {"valid", true}, {"state", "installed"},
        {"version", "4.10.3050.0"}, {"availableVersion", "4.10.3050.0"},
        {"updateAvailable", false}, {"sandboxed", true}, {"lastError", ""},
        {"lastUpdated", 1700000000}, {"lastChecked", 1700000100}};
    CHECK(GeckoIpcServer::isValidDrmStatusEvent(drmStatus));
    QJsonObject badState = drmStatus;
    badState.insert("state", "compromised");
    CHECK(!GeckoIpcServer::isValidDrmStatusEvent(badState));
    QJsonObject extraField = drmStatus;
    extraField.insert("extra", true);
    CHECK(!GeckoIpcServer::isValidDrmStatusEvent(extraField));

    const QJsonObject drmEvent{
        {"type", "drm-event"}, {"tabId", QStringLiteral("tab-") + id}, {"sessionId", id}, {"sequence", 2},
        {"documentId", "42"}, {"origin", "https://www.netflix.com"},
        {"keySystem", "com.widevine.alpha"}, {"status", "api-disabled"}};
    CHECK(GeckoIpcServer::isValidDrmEvent(drmEvent));
    QJsonObject badStatus = drmEvent;
    badStatus.insert("status", "arbitrary");
    CHECK(!GeckoIpcServer::isValidDrmEvent(badStatus));
    QJsonObject badOrigin = drmEvent;
    badOrigin.insert("origin", "file:///etc/passwd");
    CHECK(!GeckoIpcServer::isValidDrmEvent(badOrigin));
  }

  // Negotiated in hello/welcome: without it a core event ends the session.
  for (const bool negotiated : {false, true}) {
    IpcFixture f(base + (negotiated ? QStringLiteral("/core-on") : QStringLiteral("/core-off")));
    IpcClient client(f.server.socketPath());
    QJsonObject hello = f.hello();
    if (negotiated) hello.insert("features", QJsonArray{"internal-document-v1", "core-features-v1", "future-feature"});
    client.send(hello);
    const QJsonObject welcome = client.next();
    CHECK(welcome.value("features").toArray().contains(QStringLiteral("core-features-v1")) == negotiated);
    CHECK(!welcome.value("features").toArray().contains(QStringLiteral("future-feature")));
    CHECK(f.server.supportsCoreFeatures() == negotiated);
    int received = 0;
    QObject::connect(&f.server, &GeckoIpcServer::messageReceived, [&](const QJsonObject &m) {
      if (m.value("type") == QLatin1String("favicon")) ++received;
    });
    QJsonObject event = favicon;
    event.insert("type", "favicon");
    event.insert("tabId", QStringLiteral("tab-") + QString(32, QLatin1Char('b')));
    event.insert("sessionId", welcome.value("sessionId"));
    event.insert("sequence", 1);
    client.send(event);
    if (!negotiated) {
      CHECK(f.closed("invalid favicon event") && received == 0);
      continue;
    }
    CHECK(waitUntil([&] { return received == 1; }) && f.closedReason.isEmpty());
    QJsonObject bad = with(with(permission, "kind", "screen"), "type", "permission-request");
    bad.insert("tabId", event.value("tabId"));
    bad.insert("sessionId", welcome.value("sessionId"));
    bad.insert("sequence", 2);
    client.send(bad);
    CHECK(f.closed("invalid permission-request event"));
  }
  // M3-B7: a distinct negotiated capability, not implied by core features.
  for (int fault = -1; fault < 7; ++fault) {
    IpcFixture f(base + QStringLiteral("/net%1").arg(fault));
    f.server.setNetworkFilterEnabled(fault != 6);
    IpcClient client(f.server.socketPath());
    QJsonObject hello = f.hello();
    if (fault != 0) hello.insert("features", QJsonArray{"network-filter-v1"});
    client.send(hello);
    const QJsonObject welcome = client.next();
    CHECK(f.server.supportsNetworkFilter() == (fault != 0 && fault != 6));
    int received = 0;
    QObject::connect(&f.server, &GeckoIpcServer::messageReceived, [&](const QJsonObject &) { ++received; });
    QJsonObject message{{"type", "network-request"}, {"sessionId", welcome.value("sessionId")}, {"sequence", 1},
      {"tabId", QStringLiteral("tab-") + QString(32, QLatin1Char('b'))}, {"networkId", QString(32, QLatin1Char('a'))},
      {"url", "https://ads.example/a.js"}, {"firstPartyUrl", "https://news.example/"},
      {"destination", "script"}, {"method", "GET"}};
    if (fault == 1) message.insert("url", "file:///etc/passwd");
    if (fault == 2) message.insert("networkId", "../wrong");
    if (fault == 3) message.insert("method", "GET\r\nInjected");
    if (fault == 4) message.insert("documentId", "claimed");
    if (fault == 5) message.insert("url", QString(8193, QLatin1Char('a')));
    client.send(message);
    if (fault == -1) {
      CHECK(waitUntil([&] { return received == 1; }) && f.closedReason.isEmpty());
      message.insert("method", "custom-method42");
      message.insert("sequence", 2);
      client.send(message);
      CHECK(waitUntil([&] { return received == 2; }) && f.closedReason.isEmpty());
    } else CHECK(f.closed("invalid network-request event") && received == 0);
  }
  // Phase C: a request no tab owns (a service or shared worker's), its own
  // negotiated capability. Its first party must be a bare web origin (the
  // worker's), it carries no tab and no document, and it is never a document.
  // A document only as the worker's own same-origin GET (navigation preload):
  // fault 9 (POST) is rejected, fault 10 is accepted.
  for (int fault = -1; fault < 11; ++fault) {
    IpcFixture f(base + QStringLiteral("/worker%1").arg(fault));
    f.server.setNetworkFilterEnabled(true);
    IpcClient client(f.server.socketPath());
    QJsonObject hello = f.hello();
    hello.insert("features", fault == 0 ? QJsonArray{"network-filter-v1"} : QJsonArray{"network-filter-v1", "network-worker-v1"});
    client.send(hello);
    const QJsonObject welcome = client.next();
    CHECK(f.server.supportsWorkerNetwork() == (fault != 0));
    int received = 0;
    QObject::connect(&f.server, &GeckoIpcServer::messageReceived, [&](const QJsonObject &) { ++received; });
    QJsonObject message{{"type", "worker-network-request"}, {"sessionId", welcome.value("sessionId")}, {"sequence", 1},
      {"networkId", QString(32, QLatin1Char('a'))}, {"url", "https://ads.example/a.js"},
      {"firstPartyUrl", "https://news.example/"}, {"destination", "empty"}, {"method", "GET"}};
    if (fault == 1) message.insert("firstPartyUrl", "https://news.example/page");   // not an origin
    if (fault == 2) message.insert("firstPartyUrl", "https://news.example/?q=1");   // not an origin
    if (fault == 3) message.insert("tabId", QStringLiteral("tab-") + QString(32, QLatin1Char('b')));  // claims a tab
    if (fault == 4) message.insert("destination", "document");                        // cross-origin document
    if (fault == 5) message.insert("url", "file:///etc/passwd");
    if (fault == 6) message.insert("firstPartyUrl", "moz-extension://abc/");
    if (fault == 7) message.insert("method", "GET\r\nInjected");
    if (fault == 8) message.insert("firstPartyUrl", "https://user@news.example/");
    if (fault == 9 || fault == 10) {
      message.insert("destination", "document");
      message.insert("url", "https://news.example/watch?v=1");
      message.insert("method", fault == 9 ? "POST" : "GET");
    }
    client.send(message);
    if (fault == -1 || fault == 10) CHECK(waitUntil([&] { return received == 1; }) && f.closedReason.isEmpty());
    else CHECK(f.closed("invalid worker-network-request event") && received == 0);
  }
  // Page-chosen URL syntax Qt rejects strictly ('|' '^' '[' or '!' in a host,
  // a bad escape) is never a protocol violation: one such request used to end
  // the session and close every Gecko tab. GeckoSession judges it instead.
  CHECK(isGeckoPageWebUrl(QStringLiteral("https://shop.example/c?e=[1]|2^3")) &&
        !isGeckoPageWebUrl(QStringLiteral("https://odd!host.example/x.gif")) &&
        !isGeckoWebUrlShape(QStringLiteral("file:///etc/passwd")) && !isGeckoWebUrlShape(QStringLiteral("https://a.example/\x01")) &&
        !isGeckoWebUrlShape(QStringLiteral("https://a.example/") + QChar(1)));
  int pageCase = 0;
  for (const char *page : {"https://shop.example/c?e=[1]|2^3#f|x", "https://odd!host.example/x.gif", "https://x.example/%zz{`}"}) {
    IpcFixture f(base + QStringLiteral("/netpage%1").arg(pageCase++));
    f.server.setNetworkFilterEnabled(true);
    IpcClient client(f.server.socketPath());
    QJsonObject hello = f.hello();
    hello.insert("features", QJsonArray{"network-filter-v1"});
    client.send(hello);
    const QJsonObject welcome = client.next();
    int received = 0;
    QObject::connect(&f.server, &GeckoIpcServer::messageReceived, [&](const QJsonObject &) { ++received; });
    const QString tab = QStringLiteral("tab-") + QString(32, QLatin1Char('b'));
    client.send(QJsonObject{{"type", "network-request"}, {"sessionId", welcome.value("sessionId")}, {"sequence", 1},
      {"tabId", tab}, {"networkId", QString(32, QLatin1Char('a'))}, {"url", page}, {"firstPartyUrl", page},
      {"destination", "image"}, {"method", "GET"}});
    CHECK(waitUntil([&] { return received == 1; }) && f.closedReason.isEmpty());
  }
  std::cout << "PASS network filter capability and strict native request event validation" << std::endl;
  std::cout << "PASS core-feature events: negotiated, exact shapes, http(s) only, bounded" << std::endl;
}

// M3-B8 Phase 1b: multi-window-v1. Only DaliNira issues window identities;
// every report naming a window must name one this session issued and the
// host opened, and a tab never leaves its window. Anything else, or a window
// report without the negotiated feature, ends the session.
struct WindowHost {
  IpcFixture f;
  IpcClient client;
  QJsonObject welcome;
  QString session;
  qint64 sequence = 0;
  QStringList received;
  WindowHost(const QString &dir, bool optIn, bool feature, bool tabMove = false, bool embedded = false, bool tiling = false,
             bool pageTools = false)
      : f(dir), client(f.server.socketPath()) {
    f.server.setMultiWindowEnabled(optIn);
    f.server.setTabMoveEnabled(tabMove);
    QObject::connect(&f.server, &GeckoIpcServer::messageReceived,
                     [this](const QJsonObject &m) { received.append(m.value("type").toString()); });
    QJsonObject hello = f.hello();
    QJsonArray features;
    if (feature) features.append(QStringLiteral("multi-window-v1"));
    if (tabMove) features.append(QStringLiteral("tab-move-v1"));
    if (embedded) features.append(QStringLiteral("embedded-display-v1"));
    if (tiling) features.append(QStringLiteral("tiling-v1"));
    if (pageTools) {
      features.append(QStringLiteral("page-operations-v1"));
      features.append(QStringLiteral("page-tools-v1"));
    }
    if (!features.isEmpty()) hello.insert("features", features);
    client.send(hello);
    welcome = client.next();
    session = welcome.value("sessionId").toString();
  }
  QString primary() const { return welcome.value("windowId").toString(); }
  void send(QJsonObject message) {
    message.insert("sessionId", session);
    message.insert("sequence", ++sequence);
    client.send(message);
  }
  // Sent, then a harmless report after it: true once that one arrived.
  bool accepted(const QJsonObject &message) {
    send(message);
    QJsonObject probe{{"type", "focus"}, {"reason", "probe"}, {"active", false}};
    if (f.server.supportsMultiWindow()) probe.insert("windowId", primary());
    const int before = received.count(QStringLiteral("focus"));
    send(probe);
    return waitUntil([&] { return received.count(QStringLiteral("focus")) > before || !f.closedReason.isEmpty(); }, 3000) &&
           f.closedReason.isEmpty() && f.server.isAuthenticated();
  }
  bool ended(const QJsonObject &message) {
    const QString type = message.value("type").toString();
    send(message);
    if (!f.closed(qPrintable(QStringLiteral("invalid %1 event").arg(type))))
      std::cout << "expected the end of the session at " << type.toStdString() << ", got '" << f.closedReason.toStdString()
                << "'" << std::endl;
    return f.closedReason == QStringLiteral("invalid %1 event").arg(type) && !f.server.isAuthenticated();
  }
};

QJsonObject tabCreated(const QString &tabId, const QString &windowId) {
  QJsonObject message{{"type", "tab-created"}, {"tabId", tabId}, {"title", ""}, {"url", "about:blank"},
                      {"loading", false}, {"active", true}, {"source", "startup"}};
  if (!windowId.isEmpty()) message.insert("windowId", windowId);
  return message;
}

// Camera C2: a media permission request carries its device names to Qt, and
// DaliNira's answer carries the chosen names back; engine-free, no host.
void checkMediaDeviceNames() {
  const QString tabId = QStringLiteral("tab-") + QString(32, QLatin1Char('c'));
  GeckoSession session;
  Access::markReady(session);
  Access::receive(session, session.generation(), tabCreated(tabId, {}));
  View *view = session.view(tabId);
  CHECK(view);
  QStringList cameras, microphones;
  QString kind;
  QObject::connect(view, &View::permissionRequested,
                   [&](const QString &, const QString &k, const QUrl &, const QString &, const QStringList &c,
                       const QStringList &m) { kind = k; cameras = c; microphones = m; });
  const QString id(32, QLatin1Char('d'));
  Access::receive(session, session.generation(),
                  {{"type", "permission-request"}, {"tabId", tabId}, {"documentId", "7"}, {"permissionId", id},
                   {"kind", "camera-microphone"}, {"origin", "https://meet.example"},
                   {"cameras", QJsonArray{"DaliNira Test", "Cam B"}}, {"microphones", QJsonArray{"Mic A"}}});
  CHECK(kind == QLatin1String("camera-microphone") && cameras == QStringList({"DaliNira Test", "Cam B"}) &&
        microphones == QStringList({"Mic A"}));
  // Without lists (geolocation, or an older host): empty.
  Access::receive(session, session.generation(),
                  {{"type", "permission-request"}, {"tabId", tabId}, {"documentId", "7"},
                   {"permissionId", QString(32, QLatin1Char('e'))}, {"kind", "geolocation"},
                   {"origin", "https://maps.example"}});
  CHECK(kind == QLatin1String("geolocation") && cameras.isEmpty() && microphones.isEmpty());
  // The answer: chosen names are sent; empty names are not.
  GeckoRequest *chosen = view->answerPermission(id, true, false, QStringLiteral("Cam B"), QStringLiteral("Mic A"));
  CHECK(chosen);
  const QJsonObject sent = Access::pendingMessage(session, chosen->id());
  CHECK(sent.value("camera").toString() == QLatin1String("Cam B") && sent.value("microphone").toString() == QLatin1String("Mic A") &&
        sent.value("grant").toBool() && !sent.value("remember").toBool());
  GeckoRequest *plain = view->answerPermission(id, false);
  CHECK(plain);
  const QJsonObject plainSent = Access::pendingMessage(session, plain->id());
  CHECK(!plainSent.contains("camera") && !plainSent.contains("microphone"));
  std::cout << "PASS media device names: permission-request lists reach Qt, the chosen names reach the answer" << std::endl;
}

// One loadStarted ... loadFinished pair per load, whichever of the host's
// top-level progress start/stop (sent at once) and its polled `loading`
// state (every 200 ms) reports the load first; engine-free, no host.
void checkLoadSignals() {
  const QString tabId = QStringLiteral("tab-") + QString(32, QLatin1Char('b'));
  GeckoSession session;
  Access::markReady(session);
  const auto send = [&](const QJsonObject &message) { Access::receive(session, session.generation(), message); };
  send(tabCreated(tabId, {}));
  View *view = session.view(tabId);
  CHECK(view);
  int started = 0;
  QList<bool> finished;
  QObject::connect(view, &View::loadStarted, [&] { ++started; });
  QObject::connect(view, &View::loadFinished, [&](bool ok) { finished.append(ok); });
  const auto progress = [&](const char *phase, bool ok = true) {
    QJsonObject message{{"type", "progress"}, {"tabId", tabId}, {"phase", phase},
                        {"value", QLatin1String(phase) == QLatin1String("stop") ? 1 : 0}};
    if (QLatin1String(phase) == QLatin1String("stop")) message.insert("ok", ok);
    send(message);
  };
  const auto state = [&](bool loading, const char *documentId = "d1") {
    send({{"type", "state"}, {"tabId", tabId}, {"url", "https://load.fake.test/"}, {"title", "Load"},
          {"loading", loading}, {"documentId", documentId}});
  };

  // gecko_fake_host's order: the start, a state that never showed `loading`, the stop.
  progress("start");
  CHECK(started == 1 && finished.isEmpty());
  state(false);
  CHECK(started == 1 && finished.isEmpty());
  progress("stop");
  CHECK(started == 1 && finished == QList<bool>{true});
  // A stop without a load in progress is no second finish.
  progress("stop");
  CHECK(finished.size() == 1);

  // The real host's order: start, the polled `loading`, a failed stop, idle state.
  progress("start");
  state(true);
  CHECK(started == 2 && finished.size() == 1);
  progress("stop", false);
  CHECK(finished == (QList<bool>{true, false}));
  state(false);
  CHECK(started == 2 && finished.size() == 2);

  // A stop around a process switch while the polled state stayed `loading`:
  // the next start restarts the spinner (it used to stay off).
  state(true, "d2");
  CHECK(started == 3);
  progress("stop");
  CHECK(finished.size() == 3);
  progress("start");
  CHECK(started == 4);
  state(true, "d3");
  CHECK(started == 4 && finished.size() == 3);
  progress("stop");
  state(false, "d3");
  CHECK(started == 4 && finished.size() == 4 && finished.last());

  // Fallback: the polled state ends a load whose stop never came (the host
  // skips the initial about:blank document's start/stop pair).
  state(true, "d4");
  CHECK(started == 5);
  state(false, "d4");
  CHECK(finished.size() == 5 && finished.last());
  progress("stop");
  CHECK(finished.size() == 5);

  // A crash ends the load without a finish from the view (the window clears
  // its loading UI); the recovered page's idle state is no finish, and the
  // next load starts afresh.
  progress("start");
  state(true, "d5");
  CHECK(started == 6);
  send({{"type", "content-crashed"}, {"tabId", tabId}});
  send({{"type", "recovered"}, {"tabId", tabId}, {"contentPid", 4242}, {"url", "https://load.fake.test/"}});
  CHECK(!view->isLoading() && finished.size() == 5);
  progress("start");
  CHECK(started == 7);
  progress("stop");
  CHECK(finished.size() == 6);
  std::cout << "PASS one loadStarted/loadFinished pair per load (progress and polled state)" << std::endl;
}

// The tab archive's facts: media in use (silent or paused too) and an open page
// dialog come with the tab's state; an older host reports neither.
void checkTabUse(const QString &base) {
  const QString tabId = QStringLiteral("tab-") + QString(32, QLatin1Char('e'));
  const QJsonObject state{{"type", "state"}, {"tabId", tabId}, {"url", "https://use.fake.test/"}, {"title", "Use"},
                          {"documentURI", "https://use.fake.test/"}, {"remoteType", "web"}, {"canGoBack", false},
                          {"canGoForward", false}, {"loading", false}, {"contentPid", 7}, {"mediaPlaying", false},
                          {"mediaAudible", false}, {"documentId", "d1"}, {"hasBeforeUnload", false}, {"crashed", false}};
  const auto with = [&](const char *key, const QJsonValue &value) {
    QJsonObject changed = state;
    changed.insert(QString::fromLatin1(key), value);
    return changed;
  };
  {
    GeckoSession session;
    Access::markReady(session);
    Access::receive(session, session.generation(), tabCreated(tabId, {}));
    View *view = session.view(tabId);
    CHECK(view);
    QList<bool> dialogs;
    QObject::connect(view, &View::dialogStateChanged, [&](bool open) { dialogs.append(open); });
    const auto receive = [&](const QJsonObject &message) { Access::receive(session, session.generation(), message); };
    receive(state);
    CHECK(!view->isMediaInUse() && !view->hasOpenDialog() && !view->hasBeforeUnload() && dialogs.isEmpty());
    receive(with("mediaInUse", true));
    CHECK(view->isMediaInUse() && !view->isMediaPlaying());
    receive(with("mediaPlaying", true));
    CHECK(view->isMediaInUse());
    receive(with("hasBeforeUnload", true));
    CHECK(view->hasBeforeUnload() && !view->isMediaInUse());
    receive(with("dialogOpen", true));
    receive(with("dialogOpen", true));
    CHECK(view->hasOpenDialog() && dialogs == QList<bool>{true});
    receive(state);
    CHECK(!view->hasOpenDialog() && dialogs == (QList<bool>{true, false}));
  }
  {
    WindowHost host(base + QStringLiteral("/tab-use"), true, true);
    CHECK(host.accepted(tabCreated(tabId, host.primary())));
    CHECK(host.accepted(state));
    QJsonObject both = with("mediaInUse", true);
    both.insert("dialogOpen", false);
    CHECK(host.accepted(both));
  }
  for (const char *key : {"mediaInUse", "dialogOpen", "blockerWait", "actionPopup"}) {
    WindowHost host(base + QStringLiteral("/bad-") + QLatin1String(key), true, true);
    CHECK(host.accepted(tabCreated(tabId, host.primary())));
    CHECK(host.ended(with(key, "yes")));
  }
  std::cout << "PASS tab use: media in use, leave warning and page dialogs" << std::endl;
}

void checkExtensionActionProtocol(const QString &base) {
  const QString tabId = QStringLiteral("tab-") + QString(32, QLatin1Char('a'));
  // Every extension has its own action: the report names it.
  const QJsonObject action{{"type", "extension-action"}, {"tabId", tabId}, {"extensionId", "uBlock0@raymondhill.net"},
                           {"visible", true}, {"enabled", true}, {"title", "uBlock Origin"}, {"badge", "123"},
                           {"foreground", QJsonArray{255, 255, 255, 255}},
                           {"background", QJsonArray{180, 0, 0, 255}}, {"icon", ""}};
  // The generic inventory entry of current hosts (optional new fields set).
  const QJsonObject entry{{"id", "other@example.org"}, {"name", "Other"}, {"version", "2.0"},
                          {"description", ""}, {"installed", true}, {"active", true}, {"enabled", true},
                          {"userDisabled", false}, {"signedState", 2}, {"signedVerified", true}, {"signed", true},
                          {"policyAllowed", true}, {"hasOptions", true}, {"canToggle", true},
                          {"canUninstall", true}, {"removable", true}, {"updateAvailable", ""},
                          {"permissions", QJsonArray{"storage"}}, {"icon", "iVBORw0KGgo="},
                          {"popupUrl", "moz-extension://1234/popup.html"},
                          {"optionsUrl", "moz-extension://1234/options.html"},
                          {"baseUrl", "moz-extension://1234/"}};
  const auto list = [](const QJsonObject &e) {
    return QJsonObject{{"type", "extensions-list"}, {"extensions", QJsonArray{e}}};
  };
  const auto with = [](QJsonObject o, const char *key, const QJsonValue &value) {
    o.insert(QString::fromLatin1(key), value);
    return o;
  };
  {
    WindowHost host(base + QStringLiteral("/valid"), true, true);
    QJsonObject created = tabCreated(tabId, host.primary());
    created.insert("source", "extension");
    created.insert("select", false);
    CHECK(host.accepted(created));
    CHECK(host.accepted(action));
    CHECK(host.received.contains(QStringLiteral("extension-action")));
    CHECK(host.accepted(with(action, "extensionId", "other@example.org")));
    CHECK(host.accepted({{"type", "extension-action"}, {"tabId", tabId}, {"extensionId", "other@example.org"},
                         {"visible", false}}));
    // Update notices and inventories for any extension id.
    CHECK(host.accepted({{"type", "extension-update"}, {"id", "other@example.org"}, {"state", "available"},
                         {"currentVersion", "2.0"}, {"availableVersion", "2.1"}}));
    CHECK(host.accepted(list(entry)));
    CHECK(host.received.contains(QStringLiteral("extensions-list")));
    // An inventory of an older host (without the new fields) is still read.
    QJsonObject older = entry;
    for (const char *key : {"enabled", "signed", "removable", "icon", "popupUrl", "optionsUrl", "baseUrl"})
      older.remove(QString::fromLatin1(key));
    CHECK(host.accepted(list(older)));
  }
  {
    WindowHost host(base + QStringLiteral("/no-extension-id"), true, true);
    CHECK(host.accepted(tabCreated(tabId, host.primary())));
    QJsonObject unnamed = action;
    unnamed.remove("extensionId");
    CHECK(host.ended(unnamed));
  }
  {
    WindowHost host(base + QStringLiteral("/empty-extension-id"), true, true);
    CHECK(host.accepted(tabCreated(tabId, host.primary())));
    CHECK(host.ended(with(action, "extensionId", "")));
  }
  {
    WindowHost host(base + QStringLiteral("/bad-update-id"), true, true);
    CHECK(host.ended({{"type", "extension-update"}, {"id", ""}, {"state", "available"}}));
  }
  {
    WindowHost host(base + QStringLiteral("/bad-update-state"), true, true);
    CHECK(host.ended({{"type", "extension-update"}, {"id", "other@example.org"}, {"state", "done"}}));
  }
  {
    WindowHost host(base + QStringLiteral("/bad-popup-url"), true, true);
    CHECK(host.ended(list(with(entry, "popupUrl", "https://example.org/popup.html"))));
  }
  {
    WindowHost host(base + QStringLiteral("/bad-icon"), true, true);
    CHECK(host.ended(list(with(entry, "icon", "not base64!"))));
  }
  {
    WindowHost host(base + QStringLiteral("/big-icon"), true, true);
    CHECK(host.ended(list(with(entry, "icon", QString(21852, QLatin1Char('A'))))));
  }
  {
    WindowHost host(base + QStringLiteral("/bad-removable"), true, true);
    CHECK(host.ended(list(with(entry, "removable", "yes"))));
  }
  {
    // Details for the extensions manager: site access, private windows,
    // automatic updates; typed and bounded.
    WindowHost host(base + QStringLiteral("/details"), true, true);
    QJsonObject details = with(entry, "origins", QJsonArray{"<all_urls>", "*://*.example.com/*"});
    details = with(details, "privateBrowsingAllowed", true);
    details = with(details, "canChangePrivateBrowsing", false);
    details = with(details, "autoUpdate", "off");
    CHECK(host.accepted(list(details)));
  }
  {
    WindowHost host(base + QStringLiteral("/bad-origins"), true, true);
    CHECK(host.ended(list(with(entry, "origins", "<all_urls>"))));
  }
  {
    WindowHost host(base + QStringLiteral("/long-origin"), true, true);
    CHECK(host.ended(list(with(entry, "origins", QJsonArray{QString(161, QLatin1Char('a'))}))));
  }
  {
    WindowHost host(base + QStringLiteral("/bad-auto-update"), true, true);
    CHECK(host.ended(list(with(entry, "autoUpdate", "sometimes"))));
  }
  {
    WindowHost host(base + QStringLiteral("/bad-private"), true, true);
    CHECK(host.ended(list(with(entry, "privateBrowsingAllowed", 1))));
  }
  {
    // The former uBlock Origin-only state event is gone: an unknown host
    // event, ignored (never forwarded) like any other.
    WindowHost host(base + QStringLiteral("/no-extension-state"), true, true);
    CHECK(host.accepted({{"type", "extension-state"}, {"id", "uBlock0@raymondhill.net"},
                         {"active", true}, {"version", "1.76.4"}}));
    CHECK(!host.received.contains(QStringLiteral("extension-state")));
  }
  {
    WindowHost host(base + QStringLiteral("/bad-tab"), true, true);
    QJsonObject created = tabCreated(tabId, host.primary());
    created.insert("source", "extension");
    CHECK(host.ended(created));
  }
  {
    WindowHost host(base + QStringLiteral("/bad-color"), true, true);
    CHECK(host.accepted(tabCreated(tabId, host.primary())));
    QJsonObject malformed = action;
    malformed.insert("foreground", QJsonArray{256, 255, 255, 255});
    CHECK(host.ended(malformed));
  }
}

// An extensions-list entry as the host sends it.
QJsonObject hostExtension(const QString &id, const QString &name, const QString &version, bool enabled = true) {
  const QString base = QStringLiteral("moz-extension://") + QString::number(qHash(id), 16) + QLatin1Char('/');
  return {{"id", id}, {"name", name}, {"version", version}, {"description", name + " description"},
          {"installed", true}, {"active", enabled}, {"enabled", enabled}, {"userDisabled", !enabled},
          {"signedState", 2}, {"signedVerified", true}, {"signed", true}, {"policyAllowed", true},
          {"hasOptions", true}, {"canToggle", true}, {"canUninstall", true}, {"removable", true},
          {"updateAvailable", ""}, {"permissions", QJsonArray{"storage", "<all_urls>"}},
          {"icon", "iVBORw0KGgo="}, {"popupUrl", enabled ? base + "popup.html" : QString()},
          {"optionsUrl", base + "options.html"}, {"baseUrl", enabled ? base : QString()}};
}

// ExtensionRegistry: one generic model for every extension, per-profile pins
// (new extensions pinned, the user's unpin kept), update offers, removal.
void checkExtensionRegistry(const QString &base) {
  const QString ubo = QStringLiteral("uBlock0@raymondhill.net");
  const QString other = QStringLiteral("other@example.org");
  const QString ini = base + QStringLiteral("/profile/browser-preferences.ini");
  CHECK(QDir().mkpath(base + QStringLiteral("/profile")));

  // The model: fields from the host, nothing specific to one extension.
  {
    ExtensionRegistry registry;
    int changes = 0;
    QStringList updated;
    QObject::connect(&registry, &ExtensionRegistry::extensionsChanged, [&] { ++changes; });
    QObject::connect(&registry, &ExtensionRegistry::extensionUpdated, [&](const QString &id) { updated.append(id); });
    registry.updateFromHost({hostExtension(ubo, "uBlock Origin", "1.76.4")});
    CHECK(changes == 1 && updated == QStringList{ubo});
    const ExtensionInfo *info = registry.find(ubo);
    CHECK(info && info->name == QLatin1String("uBlock Origin") && info->version == QLatin1String("1.76.4"));
    CHECK(info->enabled && !info->userDisabled && info->signedVerified && info->policyAllowed && info->removable);
    CHECK(info->icon == QByteArray("\x89PNG\r\n\x1a\n", 8));
    CHECK(info->popupUrl.endsWith(QLatin1String("/popup.html")) && info->hasOptions());
    CHECK(info->permissions == QStringList({"storage", "<all_urls>"}));
    // `info` points into the registry: only valid until its next update.
    const QString baseUrl = info->baseUrl;
    const QString optionsUrl = info->optionsUrl;
    CHECK(registry.findByUrl(QUrl(baseUrl + QStringLiteral("dashboard.html"))) == registry.find(ubo));
    CHECK(!registry.findByUrl(QUrl(QStringLiteral("moz-extension://unknown/x.html"))));
    CHECK(!registry.findByUrl(QUrl(QStringLiteral("https://example.org/"))));
    // Without a store pins live in memory; a new extension is pinned.
    CHECK(!registry.hasPinnedStore() && registry.isPinned(ubo) && info->pinned);
    // The same inventory again changes nothing.
    registry.updateFromHost({hostExtension(ubo, "uBlock Origin", "1.76.4")});
    CHECK(changes == 1);
    // Disabled by the user: same entry, new state.
    registry.updateFromHost({hostExtension(ubo, "uBlock Origin", "1.76.4", false)});
    CHECK(changes == 2 && !registry.isEnabled(ubo) && registry.find(ubo)->userDisabled);
    CHECK(registry.find(ubo)->baseUrl.isEmpty() && !registry.findByUrl(QUrl(optionsUrl)));
    // An entry of an older host (no "enabled"/"removable"/"signed") is read
    // from its older fields.
    QJsonObject older = hostExtension(other, "Other", "1.0");
    for (const char *key : {"enabled", "signed", "removable"}) older.remove(QString::fromLatin1(key));
    registry.updateFromHost({older});
    CHECK(registry.isEnabled(other) && registry.find(other)->removable && registry.find(other)->signedVerified);
    CHECK(!registry.contains(ubo));
    // The session ended: the inventory is unknown, pins are kept.
    registry.clear();
    CHECK(registry.extensions().isEmpty() && registry.isPinned(ubo) && registry.isPinned(other));
  }

  // Per-profile pins: existing users keep uBlock Origin pinned, new
  // extensions are pinned, an unpin survives restarts and new inventories.
  {
    ExtensionRegistry registry;
    registry.attachPinnedStore(ini);
    CHECK(registry.hasPinnedStore());
    registry.updateFromHost({hostExtension(ubo, "uBlock Origin", "1.76.4")});
    CHECK(registry.isPinned(ubo) && registry.pinnedIds() == QStringList{ubo});
    QSettings stored(ini, QSettings::IniFormat);
    CHECK(stored.value("extensions/pinned").toStringList() == QStringList{ubo});
    CHECK(stored.value("extensions/known").toStringList() == QStringList{ubo});
    QStringList pinChanges;
    QObject::connect(&registry, &ExtensionRegistry::extensionUpdated, [&](const QString &id) { pinChanges.append(id); });
    registry.setPinned(ubo, false);
    CHECK(!registry.isPinned(ubo) && !registry.find(ubo)->pinned && pinChanges == QStringList{ubo});
    stored.sync();
    CHECK(stored.value("extensions/pinned").toStringList().isEmpty());
    registry.updateFromHost({hostExtension(ubo, "uBlock Origin", "1.76.4"), hostExtension(other, "Other", "1.0")});
    CHECK(!registry.isPinned(ubo) && registry.isPinned(other) && registry.pinnedIds() == QStringList{other});
  }
  {
    // Next start: the list arrives before the profile is attached.
    ExtensionRegistry registry;
    registry.updateFromHost({hostExtension(ubo, "uBlock Origin", "1.76.4"), hostExtension(other, "Other", "1.0")});
    registry.attachPinnedStore(ini);
    CHECK(!registry.isPinned(ubo) && registry.isPinned(other));
    CHECK(!registry.find(ubo)->pinned && registry.find(other)->pinned);
    registry.setPinned(ubo, true);
    CHECK(registry.pinnedIds() == QStringList({ubo, other}));
  }
  {
    ExtensionRegistry registry;
    registry.attachPinnedStore(ini);
    registry.updateFromHost({hostExtension(other, "Other", "1.0"), hostExtension(ubo, "uBlock Origin", "1.76.4")});
    // Host order, pinned only.
    CHECK(registry.pinnedIds() == QStringList({other, ubo}));
    // Removed by the user: forgotten, so a later install is new (pinned).
    registry.setPinned(other, false);
    registry.forget(other);
    QSettings stored(ini, QSettings::IniFormat);
    CHECK(!stored.value("extensions/known").toStringList().contains(other));
    registry.updateFromHost({hostExtension(ubo, "uBlock Origin", "1.76.4")});
    CHECK(!registry.contains(other));
    registry.updateFromHost({hostExtension(ubo, "uBlock Origin", "1.76.4"), hostExtension(other, "Other", "1.1")});
    CHECK(registry.isPinned(other));
  }
  {
    // A profile from before pins existed (no keys): its extension is pinned.
    const QString legacy = base + QStringLiteral("/profile/legacy.ini");
    {
      QSettings settings(legacy, QSettings::IniFormat);
      settings.setValue("downloads/directory", "/tmp");
    }
    ExtensionRegistry registry;
    registry.attachPinnedStore(legacy);
    registry.updateFromHost({hostExtension(ubo, "uBlock Origin", "1.76.4")});
    CHECK(registry.isPinned(ubo));
    QSettings settings(legacy, QSettings::IniFormat);
    CHECK(settings.value("extensions/pinned").toStringList() == QStringList{ubo});
    CHECK(settings.value("downloads/directory").toString() == QLatin1String("/tmp"));
  }

  // Update offers for any extension, dropped once the installed version
  // reaches them (Gecko may install an update by itself).
  {
    ExtensionRegistry registry;
    registry.updateFromHost({hostExtension(other, "Other", "1.0")});
    QStringList notices;
    QObject::connect(&registry, &ExtensionRegistry::updateNotice,
                     [&](const QString &id, const QString &state, const QString &, const QString &available, const QString &) {
      notices.append(id + QLatin1Char(':') + state + QLatin1Char(':') + available);
    });
    registry.applyUpdateNotice(other, "available", "1.0", "1.2", {});
    CHECK(notices == QStringList{other + ":available:1.2"});
    CHECK(registry.find(other)->updateAvailable == QLatin1String("1.2"));
    registry.updateFromHost({hostExtension(other, "Other", "1.0")});
    CHECK(registry.find(other)->updateAvailable == QLatin1String("1.2"));
    registry.updateFromHost({hostExtension(other, "Other", "1.2")});
    CHECK(registry.find(other)->updateAvailable.isEmpty());
    registry.applyUpdateNotice(other, "available", "1.2", "1.3", {});
    registry.applyUpdateNotice(other, "installed", "1.3", {}, {});
    CHECK(registry.find(other)->updateAvailable.isEmpty() && notices.size() == 3);
  }

  // GeckoSession feeds the registry and keeps each extension's action per tab.
  {
    GeckoSession session;
    Access::markReady(session);
    auto *registry = session.extensionRegistry();
    int changes = 0;
    QObject::connect(registry, &ExtensionRegistry::extensionsChanged, [&] { ++changes; });
    QString notice;
    QObject::connect(registry, &ExtensionRegistry::updateNotice,
                     [&](const QString &id, const QString &state) { notice = id + QLatin1Char(':') + state; });
    Access::receive(session, session.generation(),
                    {{"type", "extensions-list"}, {"extensions", QJsonArray{hostExtension(ubo, "uBlock Origin", "1.76.4"),
                                                                           hostExtension(other, "Other", "1.0")}}});
    CHECK(changes == 1 && registry->extensions().size() == 2 && registry->isEnabled(ubo) && registry->isEnabled(other));
    Access::receive(session, session.generation(),
                    {{"type", "extension-update"}, {"id", other}, {"state", "available"},
                     {"currentVersion", "1.0"}, {"availableVersion", "1.1"}});
    CHECK(notice == other + ":available" && registry->find(other)->updateAvailable == QLatin1String("1.1"));
    const QString tabId = QStringLiteral("tab-") + QString(32, QLatin1Char('e'));
    Access::receive(session, session.generation(), {{"type", "tab-created"}, {"tabId", tabId}, {"title", ""},
                                                     {"url", "about:blank"}, {"loading", false}, {"active", true},
                                                     {"source", "startup"}});
    auto *view = session.view(tabId);
    CHECK(view);
    Access::receive(session, session.generation(), {{"type", "extension-action"}, {"tabId", tabId}, {"extensionId", ubo},
                                                    {"visible", true}, {"enabled", true}, {"title", "uBO"}, {"badge", "3"}});
    Access::receive(session, session.generation(), {{"type", "extension-action"}, {"tabId", tabId}, {"extensionId", other},
                                                    {"visible", true}, {"enabled", true}, {"title", "Other"}, {"badge", ""}});
    CHECK(view->extensionActions().size() == 2);
    CHECK(view->extensionAction(ubo).value("badge").toString() == QLatin1String("3"));
    CHECK(view->extensionAction(other).value("title").toString() == QLatin1String("Other"));
    Access::receive(session, session.generation(), {{"type", "extension-action"}, {"tabId", tabId}, {"extensionId", other},
                                                    {"visible", false}});
    CHECK(!view->extensionAction(other).value("visible").toBool() &&
          view->extensionAction(ubo).value("visible").toBool());
    // An empty inventory (every extension removed).
    Access::receive(session, session.generation(), {{"type", "extensions-list"}, {"extensions", QJsonArray{}}});
    CHECK(registry->extensions().isEmpty());
  }
  std::cout << "PASS extension registry: generic model, per-profile pins, update offers, session events" << std::endl;
}

// Stage 3 (addons.mozilla.org): the install consent flow, the policy mode,
// extension context menu items, page actions and sidebars, from the host's
// events to the session's commands. No host is started.
void checkExtensionStoreProtocol() {
  const QString tabId = QStringLiteral("tab-") + QString(32, QLatin1Char('d'));
  const QString requestId(32, QLatin1Char('a'));
  const QJsonObject envelope{{"type", "extension-install"}, {"sessionId", QString(32, QLatin1Char('b'))},
                             {"sequence", 7}};
  const auto event = [&](const QJsonObject &fields) {
    QJsonObject message = envelope;
    for (auto it = fields.begin(); it != fields.end(); ++it) message.insert(it.key(), it.value());
    return message;
  };
  const auto with = [](QJsonObject message, const char *key, const QJsonValue &value) {
    message.insert(QString::fromLatin1(key), value);
    return message;
  };
  const auto without = [](QJsonObject message, const char *key) {
    message.remove(QString::fromLatin1(key));
    return message;
  };

  // extension-install "confirm": exactly the consent fields, bounded.
  const QJsonObject confirm = event({{"phase", "confirm"}, {"requestId", requestId}, {"kind", "amo"},
                                     {"addonType", "extension"}, {"tabId", tabId},
                                     {"id", "addon@darkreader.org"}, {"name", "Dark Reader"}, {"version", "4.9.99"},
                                     {"description", "Dark mode"}, {"permissions", QJsonArray{"storage", "tabs"}},
                                     {"origins", QJsonArray{"<all_urls>"}}, {"installedVersion", ""},
                                     {"privateBrowsingAllowed", false}, {"tested", false}, {"support", "partial"},
                                     {"unsupported", QJsonArray{"commands"}}});
  const auto validInstall = [](const QJsonObject &m) { return GeckoIpcServer::isValidExtensionInstallEvent(m); };
  CHECK(validInstall(confirm));
  for (const char *kind : {"amo", "optional", "update"}) CHECK(validInstall(with(confirm, "kind", QString::fromLatin1(kind))));
  for (const char *support : {"full", "partial", "unknown"})
    CHECK(validInstall(with(confirm, "support", QString::fromLatin1(support))));
  // A file install is never asked over this event; unknown values end the session.
  CHECK(!validInstall(with(confirm, "kind", "file")) && !validInstall(with(confirm, "support", "none")));
  CHECK(!validInstall(with(confirm, "requestId", "abc")) && !validInstall(with(confirm, "requestId", QString(32, 'A'))));
  CHECK(!validInstall(with(confirm, "tabId", "tab-1")) && !validInstall(without(confirm, "tabId")));
  CHECK(!validInstall(with(confirm, "id", "")) && !validInstall(with(confirm, "name", QString(129, 'n'))));
  CHECK(!validInstall(with(confirm, "description", QString(257, 'd'))));
  CHECK(!validInstall(with(confirm, "permissions", QJsonArray{1})) && !validInstall(with(confirm, "origins", "x")));
  QJsonArray many;
  for (int i = 0; i < 33; ++i) many.append(QStringLiteral("p%1").arg(i));
  CHECK(!validInstall(with(confirm, "permissions", many)) && !validInstall(with(confirm, "unsupported", many)));
  CHECK(!validInstall(with(confirm, "tested", "yes")) && !validInstall(with(confirm, "privateBrowsingAllowed", 1)));
  for (const char *key : {"requestId", "kind", "addonType", "id", "name", "version", "description", "permissions",
                          "origins", "installedVersion", "privateBrowsingAllowed", "tested", "support", "unsupported"})
    CHECK(!validInstall(without(confirm, key)));
  // A Firefox theme asks too (no permissions); nothing else is an add-on type.
  const QJsonObject themeConfirm = with(with(with(confirm, "addonType", "theme"), "permissions", QJsonArray{}),
                                        "origins", QJsonArray{});
  CHECK(validInstall(themeConfirm));
  CHECK(ExtensionInstallRequest::fromHostJson(themeConfirm).isTheme());
  CHECK(!ExtensionInstallRequest::fromHostJson(confirm).isTheme());
  for (const char *type : {"dictionary", "locale", "", "THEME"})
    CHECK(!validInstall(with(confirm, "addonType", QString::fromLatin1(type))));
  CHECK(!validInstall(with(confirm, "addonType", true)));

  // extensions-list "themes": exactly the theme fields, colors as #rrggbb.
  const QJsonObject purple{{"id", "purple@example.org"}, {"name", "Purple starfield"}, {"version", "1.0"},
                           {"description", "Stars"}, {"active", true}, {"userDisabled", false},
                           {"signedVerified", true}, {"removable", true},
                           {"colors", QJsonObject{{"frame", "#1e0b3a"}, {"toolbar", "#281450"},
                                                  {"tab_background_text", "#f0e6ff"}}},
                           {"colorScheme", "dark"}, {"hasImage", true}};
  const auto validThemes = [](const QJsonValue &value) { return GeckoIpcServer::isValidThemeList(value); };
  CHECK(validThemes(QJsonValue(QJsonValue::Undefined)) && validThemes(QJsonArray{}) && validThemes(QJsonArray{purple}));
  for (const char *scheme : {"", "light", "dark"})
    CHECK(validThemes(QJsonArray{with(purple, "colorScheme", QString::fromLatin1(scheme))}));
  CHECK(!validThemes(QJsonArray{with(purple, "colorScheme", "auto")}));
  CHECK(!validThemes(QJsonObject{}) && !validThemes(QJsonArray{"x"}));
  for (const char *key : {"id", "name", "version", "description", "active", "userDisabled", "signedVerified",
                          "removable", "colors", "colorScheme", "hasImage"})
    CHECK(!validThemes(QJsonArray{without(purple, key)}));
  CHECK(!validThemes(QJsonArray{with(purple, "images", QJsonObject{{"theme_frame", "data:image/png;base64,AA"}})}));
  CHECK(!validThemes(QJsonArray{with(purple, "id", "")}) && !validThemes(QJsonArray{with(purple, "name", "")}));
  CHECK(!validThemes(QJsonArray{with(purple, "name", QString(129, 'n'))}));
  CHECK(!validThemes(QJsonArray{with(purple, "active", "yes")}));
  for (const char *color : {"#FFFFFF", "#fff", "red", "rgb(1,2,3)", "#1e0b3a0", "#1E0B3A80", "#1e0b3a0000", ""})
    CHECK(!validThemes(QJsonArray{with(purple, "colors", QJsonObject{{"frame", QString::fromLatin1(color)}})}));
  // A translucent color keeps its alpha (#rrggbbaa).
  CHECK(validThemes(QJsonArray{with(purple, "colors", QJsonObject{{"toolbar", "#1e0b3a80"}})}));
  CHECK(!validThemes(QJsonArray{with(purple, "colors", QJsonObject{{"Frame", "#000000"}})}));
  CHECK(!validThemes(QJsonArray{with(purple, "colors", QJsonObject{{"frame", 1}})}));
  QJsonObject manyColors;
  for (int i = 0; i < 33; ++i) manyColors.insert(QStringLiteral("key_%1").arg(QChar('a' + i % 26)) + QString(i / 26 + 1, 'x'), "#000000");
  CHECK(!validThemes(QJsonArray{with(purple, "colors", manyColors)}));
  QJsonArray tooMany;
  for (int i = 0; i < 17; ++i) tooMany.append(with(purple, "id", QStringLiteral("t%1@example.org").arg(i)));
  CHECK(!validThemes(tooMany));

  // The registry: the themes as reported, one worn at most.
  {
    ExtensionRegistry registry;
    int changes = 0;
    QObject::connect(&registry, &ExtensionRegistry::themesChanged, [&] { ++changes; });
    CHECK(!registry.themesKnown() && !registry.activeTheme());
    const QJsonObject other = with(with(purple, "id", "other@example.org"), "active", false);
    registry.updateThemesFromHost(QJsonArray{purple, other});
    CHECK(changes == 1 && registry.themesKnown() && registry.themes().size() == 2);
    CHECK(registry.activeTheme() && registry.activeTheme()->id == QLatin1String("purple@example.org"));
    const ThemeAddonInfo worn = *registry.activeTheme();
    CHECK(worn.colors.value(QStringLiteral("frame")) == QLatin1String("#1e0b3a") && worn.colorScheme == QLatin1String("dark") &&
          worn.hasImage && worn.removable && worn.signedVerified && worn.name == QLatin1String("Purple starfield"));
    registry.updateThemesFromHost(QJsonArray{purple, other});
    CHECK(changes == 1);  // the same list: no change
    // A second "active" theme is not believed; duplicates count once (so
    // this is the same list again).
    registry.updateThemesFromHost(QJsonArray{purple, with(other, "active", true), purple});
    CHECK(changes == 1 && registry.themes().size() == 2 && !registry.themes().at(1).active &&
          registry.activeTheme()->id == QLatin1String("purple@example.org"));
    registry.updateThemesFromHost(QJsonArray{with(purple, "active", false)});
    CHECK(changes == 2 && !registry.activeTheme() && registry.themes().size() == 1);
    // The host went away: unknown again (the worn theme is not forgotten by
    // DaliNira, see BrowserWindow::syncFirefoxThemeFromRegistry).
    registry.clear();
    CHECK(changes == 3 && !registry.themesKnown() && registry.themes().isEmpty());
    registry.clear();
    CHECK(changes == 3);
  }
  CHECK(!validInstall(with(confirm, "installUrl", "https://evil.example/x.xpi")));
  // "installed" and "failed": a tab is optional, a failure names its code.
  const QJsonObject installed = event({{"phase", "installed"}, {"id", "addon@darkreader.org"}, {"name", "Dark Reader"},
                                       {"version", "4.9.99"}});
  CHECK(validInstall(installed) && validInstall(with(installed, "tabId", tabId)) && !validInstall(with(installed, "id", "")));
  const QJsonObject failed = with(with(installed, "phase", "failed"), "code", "origin-not-allowed");
  CHECK(validInstall(failed) && validInstall(with(failed, "id", "")));  // a refusal before Gecko knew the add-on
  for (const char *code : {"unavailable", "private-window", "not-allowed", "unsupported", "unsigned", "busy", "corrupt",
                           "incompatible", "fullscreen", "failed"})
    CHECK(validInstall(with(failed, "code", QString::fromLatin1(code))));
  CHECK(!validInstall(with(failed, "code", "nope")) && !validInstall(without(failed, "code")));
  CHECK(!validInstall(with(installed, "code", "failed")) && !validInstall(with(confirm, "phase", "started")));

  // extensionMenu of a context-menu event: bounded groups and items.
  const QJsonObject leaf{{"token", "2"}, {"title", "Translate “%s”"}, {"type", "normal"}, {"checked", false},
                         {"enabled", true}, {"children", QJsonArray{}}};
  const QJsonObject parent{{"token", "1"}, {"title", "Simple Translate"}, {"type", "normal"}, {"checked", false},
                           {"enabled", true}, {"children", QJsonArray{leaf}}};
  const QJsonObject group{{"extensionId", "simple-translate@sienori"}, {"name", "Simple Translate"},
                          {"items", QJsonArray{parent}}};
  const QJsonObject menu{{"menuId", QString(32, QLatin1Char('c'))}, {"groups", QJsonArray{group}}};
  CHECK(GeckoIpcServer::isValidExtensionMenu(menu));
  const auto menuWith = [&](const QJsonArray &items) {
    return QJsonObject{{"menuId", QString(32, QLatin1Char('c'))},
                       {"groups", QJsonArray{QJsonObject{{"extensionId", "x@y"}, {"name", "X"}, {"items", items}}}}};
  };
  CHECK(!GeckoIpcServer::isValidExtensionMenu(with(menu, "menuId", "c")));
  CHECK(!GeckoIpcServer::isValidExtensionMenu(with(menu, "groups", QJsonArray{})));
  CHECK(!GeckoIpcServer::isValidExtensionMenu(menuWith({})));
  CHECK(!GeckoIpcServer::isValidExtensionMenu(menuWith({leaf, leaf})));  // duplicate token
  CHECK(!GeckoIpcServer::isValidExtensionMenu(menuWith({with(leaf, "token", "abc")})));
  CHECK(!GeckoIpcServer::isValidExtensionMenu(menuWith({with(leaf, "type", "image")})));
  CHECK(!GeckoIpcServer::isValidExtensionMenu(menuWith({with(leaf, "title", QString(129, 't'))})));
  CHECK(!GeckoIpcServer::isValidExtensionMenu(menuWith({with(leaf, "icon", "x")})));
  CHECK(!GeckoIpcServer::isValidExtensionMenu(menuWith({without(leaf, "children")})));
  // Nested at most three levels.
  QJsonObject level3 = with(leaf, "token", "3");
  QJsonObject level2 = with(with(leaf, "token", "2"), "children", QJsonArray{level3});
  QJsonObject level1 = with(with(leaf, "token", "1"), "children", QJsonArray{level2});
  CHECK(GeckoIpcServer::isValidExtensionMenu(menuWith({level1})));
  QJsonObject level4 = with(leaf, "token", "4");
  level3 = with(level3, "children", QJsonArray{level4});
  level2 = with(level2, "children", QJsonArray{level3});
  CHECK(!GeckoIpcServer::isValidExtensionMenu(menuWith({with(level1, "children", QJsonArray{level2})})));
  // At most 64 items.
  QJsonArray items;
  for (int i = 1; i <= 64; ++i) items.append(with(leaf, "token", QString::number(i)));
  CHECK(GeckoIpcServer::isValidExtensionMenu(menuWith(items)));
  items.append(with(leaf, "token", "65"));
  CHECK(!GeckoIpcServer::isValidExtensionMenu(menuWith(items)));
  // On any kind of context menu, including an edit menu.
  const QJsonObject page{{"type", "context-menu"}, {"tabId", tabId}, {"sessionId", QString(32, QLatin1Char('b'))},
                         {"sequence", 2}, {"documentId", "42"}, {"kind", "page"}, {"linkUrl", ""}, {"linkText", ""},
                         {"selectionText", ""}, {"x", 1}, {"y", 2}};
  CHECK(GeckoIpcServer::isValidContextMenuEvent(with(page, "extensionMenu", menu)));
  CHECK(!GeckoIpcServer::isValidContextMenuEvent(with(page, "extensionMenu", with(menu, "menuId", 1))));
  CHECK(!GeckoIpcServer::isValidContextMenuEvent(with(with(page, "extensionMenu", menu), "kind", "image")));
  const QJsonObject editable = with(with(with(page, "kind", "editable"), "menuId", QString(32, 'f')), "edit",
                                    QJsonObject{{"undo", false}, {"cut", false}, {"copy", false}, {"delete", false},
                                                {"selectAll", true}});
  CHECK(GeckoIpcServer::isValidContextMenuEvent(with(editable, "extensionMenu", menu), true));
  CHECK(!GeckoIpcServer::isValidContextMenuEvent(with(editable, "extensionMenu", menu), false));

  // Toolbar: a page action shows only for an extension without a visible
  // toolbar action, and keeps its kind for the click.
  {
    QHash<QString, QJsonObject> browser, page;
    storeExtensionAction(browser, page, {{"extensionId", "a@x"}, {"visible", true}, {"title", "A"}});
    storeExtensionAction(browser, page, {{"extensionId", "a@x"}, {"kind", "page"}, {"visible", true}, {"title", "A page"}});
    storeExtensionAction(browser, page, {{"extensionId", "b@x"}, {"kind", "page"}, {"visible", true}, {"title", "B"}});
    storeExtensionAction(browser, page, {{"extensionId", "c@x"}, {"kind", "browser"}, {"visible", false}});
    storeExtensionAction(browser, page, {{"extensionId", "c@x"}, {"kind", "page"}, {"visible", true}, {"title", "C"}});
    const auto merged = mergeExtensionActions(browser, page);
    CHECK(merged.size() == 3 && merged.value("a@x").value("title") == QLatin1String("A"));
    CHECK(merged.value("b@x").value("kind") == QLatin1String("page") && merged.value("c@x").value("title") == QLatin1String("C"));
    storeExtensionAction(browser, page, {{"extensionId", "b@x"}, {"kind", "page"}, {"visible", false}});
    CHECK(!mergeExtensionActions(browser, page).value("b@x").value("visible").toBool());
  }

  // The session: events reach the registry and the view; commands are exact.
  GeckoSession session;
  Access::markReady(session);
  auto *registry = session.extensionRegistry();
  Access::receive(session, session.generation(), {{"type", "tab-created"}, {"tabId", tabId}, {"title", ""},
                                                   {"url", "about:blank"}, {"loading", false}, {"active", true},
                                                   {"source", "startup"}});
  View *view = session.view(tabId);
  CHECK(view);
  QList<ExtensionInstallRequest> requests;
  QObject::connect(registry, &ExtensionRegistry::installRequested,
                   [&](const ExtensionInstallRequest &request) { requests.append(request); });
  QStringList finished;
  QObject::connect(registry, &ExtensionRegistry::installFinished,
                   [&](const QString &tab, const QString &id, const QString &, const QString &version, bool ok,
                       const QString &code) {
    finished.append(QStringList{tab, id, version, ok ? "ok" : code}.join(QLatin1Char('|')));
  });
  Access::receive(session, session.generation(), confirm);
  CHECK(requests.size() == 1);
  const ExtensionInstallRequest &request = requests.first();
  CHECK(request.requestId == requestId && request.kind == QLatin1String("amo") && request.tabId == tabId);
  CHECK(request.id == QLatin1String("addon@darkreader.org") && request.name == QLatin1String("Dark Reader"));
  CHECK(request.permissions == QStringList({"storage", "tabs"}) && request.origins == QStringList{"<all_urls>"});
  CHECK(!request.tested && request.support == QLatin1String("partial") && request.unsupported == QStringList{"commands"});
  Access::receive(session, session.generation(), with(installed, "tabId", tabId));
  Access::receive(session, session.generation(), failed);
  CHECK(finished == QStringList({tabId + "|addon@darkreader.org|4.9.99|ok", "|addon@darkreader.org|4.9.99|origin-not-allowed"}));

  GeckoRequest *answer = session.answerExtensionInstall(requestId, true, false);
  CHECK(Access::pendingMessage(session, answer->id()).value("type") == QLatin1String("extension_install_answer"));
  CHECK(Access::pendingMessage(session, answer->id()).value("installRequestId") == requestId);
  CHECK(Access::pendingMessage(session, answer->id()).value("accept").toBool());
  CHECK(!Access::pendingMessage(session, answer->id()).value("allowPrivate").toBool());
  for (const char *mode : {"tested", "signed"}) {
    for (const bool autoUpdate : {true, false}) {
      GeckoRequest *policy = session.setExtensionPolicy(QString::fromLatin1(mode), autoUpdate);
      const QJsonObject sent = Access::pendingMessage(session, policy->id());
      CHECK(sent.value("type") == QLatin1String("extension_policy") && sent.value("mode") == QLatin1String(mode) &&
            sent.value("autoUpdate").isBool() && sent.value("autoUpdate").toBool() == autoUpdate);
    }
  }
  GeckoRequest *menuClick = session.clickExtensionMenu(tabId, "42", QString(32, 'c'), "2");
  const QJsonObject clickSent = Access::pendingMessage(session, menuClick->id());
  CHECK(clickSent.value("type") == QLatin1String("extension_menu_click") && clickSent.value("tabId") == tabId &&
        clickSent.value("documentId") == QLatin1String("42") && clickSent.value("item") == QLatin1String("2"));
  GeckoRequest *pageClick = session.clickExtensionAction(tabId, "b@x", true);
  CHECK(Access::pendingMessage(session, pageClick->id()).value("kind") == QLatin1String("page"));
  GeckoRequest *browserClick = session.clickExtensionAction(tabId, "a@x");
  CHECK(!Access::pendingMessage(session, browserClick->id()).contains("kind"));  // older hosts: unchanged shape
  CHECK(!Access::pendingMessage(session, browserClick->id()).contains("topInset"));
  // Under a top bar that lies over the page the popup opens below the bar.
  GeckoRequest *insetClick = session.clickExtensionAction(tabId, "c@x", false, 120);
  CHECK(Access::pendingMessage(session, insetClick->id()).value("topInset").toInt() == 120);
  GeckoRequest *sidebar = session.setExtensionSidebar(tabId, "bw@x", true);
  CHECK(Access::pendingMessage(session, sidebar->id()).value("type") == QLatin1String("extension_sidebar") &&
        Access::pendingMessage(session, sidebar->id()).value("open").toBool());

  // Page and toolbar actions of one view, merged.
  Access::receive(session, session.generation(), {{"type", "extension-action"}, {"tabId", tabId}, {"extensionId", "mac@x"},
                                                   {"kind", "page"}, {"visible", true}, {"enabled", true},
                                                   {"title", "Containers"}, {"badge", ""}});
  CHECK(view->pageActions().size() == 1 && view->browserActions().isEmpty());
  CHECK(view->extensionAction("mac@x").value("kind") == QLatin1String("page"));

  // Sidebars: one per window; the window comes from the tab.
  QStringList sidebarChanges;
  QObject::connect(registry, &ExtensionRegistry::sidebarChanged,
                   [&](const QString &, const QString &id, bool open) { sidebarChanges.append(id + (open ? "+" : "-")); });
  Access::receive(session, session.generation(), {{"type", "extension-sidebar"}, {"tabId", tabId}, {"extensionId", "bw@x"},
                                                   {"open", true}, {"title", "Bitwarden"}});
  CHECK(registry->isSidebarOpen(view->windowId(), "bw@x"));
  Access::receive(session, session.generation(), {{"type", "extension-sidebar"}, {"tabId", tabId}, {"extensionId", "tm@x"},
                                                   {"open", true}, {"title", "Other"}});
  CHECK(!registry->isSidebarOpen(view->windowId(), "bw@x") && registry->isSidebarOpen(view->windowId(), "tm@x"));
  Access::receive(session, session.generation(), {{"type", "extension-sidebar"}, {"tabId", tabId}, {"extensionId", "tm@x"},
                                                   {"open", false}, {"title", "Other"}});
  CHECK(!registry->isSidebarOpen(view->windowId(), "tm@x") && sidebarChanges == QStringList({"bw@x+", "tm@x+", "tm@x-"}));

  // The inventory carries DaliNira's support of each extension.
  QJsonObject partly = hostExtension("addon@darkreader.org", "Dark Reader", "4.9.99");
  partly.insert("tested", false);
  partly.insert("support", "partial");
  partly.insert("unsupported", QJsonArray{"commands"});
  partly.insert("hasSidebar", false);
  QJsonObject tested = hostExtension("uBlock0@raymondhill.net", "uBlock Origin", "1.76.4");
  tested.insert("tested", true);
  tested.insert("support", "full");
  tested.insert("unsupported", QJsonArray{});
  Access::receive(session, session.generation(), {{"type", "extensions-list"}, {"extensions", QJsonArray{partly, tested}}});
  const ExtensionInfo *darkReader = registry->find("addon@darkreader.org");
  CHECK(darkReader && !darkReader->tested && darkReader->support == QLatin1String("partial") &&
        darkReader->unsupported == QStringList{"commands"});
  CHECK(registry->find("uBlock0@raymondhill.net")->tested && registry->find("uBlock0@raymondhill.net")->support == "full");
  // An older host's entry (no support fields) reads as unknown support.
  Access::receive(session, session.generation(),
                  {{"type", "extensions-list"}, {"extensions", QJsonArray{hostExtension("old@x", "Old", "1")}}});
  CHECK(registry->find("old@x")->support == QLatin1String("unknown") && !registry->find("old@x")->tested);
  std::cout << "PASS extension store: install consent events, policy and menu commands, page actions, sidebars"
            << std::endl;
}

// context-menu-v1: one exact, bounded report shape, negotiated separately.
void checkContextMenuProtocol(const QString &base) {
  const auto with = [](QJsonObject message, const char *key, const QJsonValue &value) {
    message.insert(QString::fromLatin1(key), value);
    return message;
  };
  const auto without = [](QJsonObject message, const char *key) {
    message.remove(QString::fromLatin1(key));
    return message;
  };
  const QJsonObject envelope{{"type", "context-menu"}, {"tabId", QStringLiteral("tab-") + QString(32, QLatin1Char('c'))},
                             {"sessionId", QString(32, QLatin1Char('a'))}, {"sequence", 1}};
  const auto event = [&](const QJsonObject &fields) {
    QJsonObject message = envelope;
    for (auto it = fields.begin(); it != fields.end(); ++it) message.insert(it.key(), it.value());
    return message;
  };
  const auto valid = [](const QJsonObject &message) { return GeckoIpcServer::isValidContextMenuEvent(message); };
  const QJsonObject page = event({{"documentId", "42"}, {"kind", "page"}, {"linkUrl", ""}, {"linkText", ""},
                                  {"selectionText", ""}, {"x", 12}, {"y", 34}});
  const QJsonObject link = with(with(with(page, "kind", "link"), "linkUrl", "https://example.com/a?b#c"), "linkText", "Example");
  const QJsonObject selection = with(with(page, "kind", "selection"), "selectionText", "chosen words");
  CHECK(valid(page) && valid(link) && valid(selection));
  CHECK(valid(with(link, "linkUrl", "http://127.0.0.1:8080/x")) && valid(with(link, "linkText", "")));
  CHECK(valid(with(link, "selectionText", "also selected")));  // a link wins over a selection
  CHECK(valid(with(with(page, "x", 0), "y", 65535)));
  for (const char *url : {"file:///etc/passwd", "javascript:alert(1)", "data:text/html,x", "blob:https://example.com/1",
                          "about:blank", "ftp://example.com/a", "chrome://dng/content/host.xhtml", "https://",
                          "https://user:secret@example.com/a", "https://exa mple.com/", ""})
    CHECK(!valid(with(link, "linkUrl", QString::fromLatin1(url))));
  // Page-chosen characters Qt's strict parser rejects never end the session.
  CHECK(valid(with(link, "linkUrl", "https://example.com/a|b^[c]")) && valid(with(link, "linkUrl", "https://odd!host.example/")));
  CHECK(valid(with(link, "linkUrl", QStringLiteral("https://example.com/") + QString(8192 - 20, QLatin1Char('a')))));
  CHECK(!valid(with(link, "linkUrl", QStringLiteral("https://example.com/") + QString(8192, QLatin1Char('a')))));
  CHECK(valid(with(link, "linkText", QString(1024, QLatin1Char('t')))) && !valid(with(link, "linkText", QString(1025, QLatin1Char('t')))));
  CHECK(valid(with(selection, "selectionText", QString(4096, QLatin1Char('s')))));
  CHECK(!valid(with(selection, "selectionText", QString(4097, QLatin1Char('s')))));
  // Only a link carries link fields; a selection is not blank; a page has none.
  CHECK(!valid(with(page, "linkUrl", "https://example.com/")) && !valid(with(page, "linkText", "x")));
  CHECK(!valid(with(selection, "linkUrl", "https://example.com/")) && !valid(with(selection, "selectionText", "  \n ")));
  CHECK(!valid(with(page, "selectionText", "hidden")));
  for (const char *kind : {"image", "frame", "Link", ""}) CHECK(!valid(with(page, "kind", QString::fromLatin1(kind))));
  for (const QJsonValue &bad : {QJsonValue(-1), QJsonValue(65536), QJsonValue(1.5), QJsonValue("10"), QJsonValue()})
    CHECK(!valid(with(page, "x", bad)) && !valid(with(page, "y", bad)));
  CHECK(!valid(with(page, "documentId", "")) && !valid(with(page, "documentId", QString(65, QLatin1Char('1')))));
  CHECK(!valid(with(page, "documentId", 42)) && !valid(with(page, "linkText", QJsonValue())));
  for (const char *key : {"documentId", "kind", "linkUrl", "linkText", "selectionText", "x", "y"})
    CHECK(!valid(without(page, key)));
  CHECK(!valid(with(page, "screenX", 1)) && !valid(with(page, "frame", "child")));

  // context-menu-edit-v1: a text field's edit menu, only once negotiated.
  const auto validEdit = [](const QJsonObject &message) { return GeckoIpcServer::isValidContextMenuEvent(message, true); };
  const QJsonObject flags{{"undo", true}, {"cut", false}, {"copy", false}, {"delete", false}, {"selectAll", true}};
  const QJsonObject editable = with(with(with(page, "kind", "editable"), "menuId", QString(32, QLatin1Char('f'))), "edit", flags);
  CHECK(validEdit(editable) && !valid(editable));  // never without the feature
  CHECK(validEdit(page) && validEdit(link) && validEdit(selection));
  for (const char *id : {"", "F0000000000000000000000000000000", "0123456789abcdef0123456789abcde",
                         "0123456789abcdef0123456789abcdef0"})
    CHECK(!validEdit(with(editable, "menuId", QString::fromLatin1(id))));
  CHECK(!validEdit(with(editable, "menuId", 7)) && !validEdit(without(editable, "menuId")) && !validEdit(without(editable, "edit")));
  CHECK(!validEdit(with(editable, "edit", QJsonValue(true))) && !validEdit(with(editable, "edit", QJsonArray{})));
  for (const char *key : {"undo", "cut", "copy", "delete", "selectAll"}) {
    CHECK(!validEdit(with(editable, "edit", without(flags, key))));
    CHECK(!validEdit(with(editable, "edit", with(flags, key, 1))));
  }
  CHECK(!validEdit(with(editable, "edit", with(flags, "paste", true))));  // paste is decided by the browser
  // An edit menu never carries link or selection fields; other kinds never carry edit fields.
  CHECK(!validEdit(with(editable, "linkUrl", "https://example.com/")) && !validEdit(with(editable, "linkText", "x")) &&
        !validEdit(with(editable, "selectionText", "secret")));
  CHECK(!validEdit(with(with(page, "menuId", QString(32, QLatin1Char('f'))), "edit", flags)));

  // Negotiated in hello/welcome, independently of the core features: without
  // it, or with a bad payload, a report ends the session (the host never
  // sends either).
  for (int fault = 0; fault < 4; ++fault) {
    IpcFixture f(base + QStringLiteral("/menu%1").arg(fault));
    IpcClient client(f.server.socketPath());
    QJsonObject hello = f.hello();
    if (fault != 0) hello.insert("features", QJsonArray{"core-features-v1", "context-menu-v1"});
    client.send(hello);
    const QJsonObject welcome = client.next();
    CHECK(welcome.value("features").toArray().contains(QStringLiteral("context-menu-v1")) == (fault != 0));
    CHECK(f.server.supportsContextMenu() == (fault != 0));
    int received = 0;
    QObject::connect(&f.server, &GeckoIpcServer::messageReceived, [&](const QJsonObject &m) {
      if (m.value("type") == QLatin1String("context-menu")) ++received;
    });
    QJsonObject report = fault == 2 ? with(link, "linkUrl", "javascript:alert(1)")
                       : fault == 3 ? with(page, "tabId", "tab-1") : link;
    report.insert("sessionId", welcome.value("sessionId"));
    client.send(report);
    if (fault == 1) {
      CHECK(waitUntil([&] { return received == 1; }) && f.closedReason.isEmpty());
    } else {
      CHECK(f.closed("invalid context-menu event") && received == 0);
    }
  }
  // context-menu-edit-v1 is accepted only together with context-menu-v1; an
  // editable report is valid only once it was negotiated.
  for (int mode = 0; mode < 3; ++mode) {
    IpcFixture f(base + QStringLiteral("/edit%1").arg(mode));
    IpcClient client(f.server.socketPath());
    QJsonObject hello = f.hello();
    hello.insert("features", mode == 0 ? QJsonArray{"core-features-v1", "context-menu-v1"}
                           : mode == 1 ? QJsonArray{"core-features-v1", "context-menu-edit-v1"}
                                       : QJsonArray{"core-features-v1", "context-menu-v1", "context-menu-edit-v1"});
    client.send(hello);
    const QJsonObject welcome = client.next();
    CHECK(welcome.value("features").toArray().contains(QStringLiteral("context-menu-edit-v1")) == (mode == 2));
    CHECK(f.server.supportsContextMenuEdit() == (mode == 2));
    if (mode == 1) continue;
    int received = 0;
    QObject::connect(&f.server, &GeckoIpcServer::messageReceived, [&](const QJsonObject &m) {
      if (m.value("type") == QLatin1String("context-menu")) ++received;
    });
    QJsonObject report = editable;
    report.insert("sessionId", welcome.value("sessionId"));
    client.send(report);
    if (mode == 2) {
      CHECK(waitUntil([&] { return received == 1; }) && f.closedReason.isEmpty());
    } else {
      CHECK(f.closed("invalid context-menu event") && received == 0);
    }
  }
  std::cout << "PASS context-menu-v1: report shape, bounds, link schemes and negotiation" << std::endl;
}

// The New Tab's media card: the host's two messages, and which source is shown
// and commanded.
void checkMediaCardSources() {
  using dalinira::media::MediaCardSources;
  const auto with = [](QJsonObject message, const char *key, const QJsonValue &value) {
    message.insert(QString::fromLatin1(key), value);
    return message;
  };
  const auto tab = [](char name) { return QStringLiteral("tab-") + QString(32, QLatin1Char(name)); };
  const auto source = [&](char name, bool playing, int started, const QJsonArray &keys = {"play", "pause", "seekto"}, bool position = true) {
    return QJsonObject{{"tabId", tab(name)}, {"playing", playing}, {"started", started}, {"title", QString(QLatin1Char(name))},
                       {"artist", ""}, {"origin", QStringLiteral("https://%1.example/").arg(QLatin1Char(name))}, {"artId", ""},
                       {"supportedKeys", keys}, {"hasPosition", position}, {"duration", position ? 100 : 0},
                       {"position", position ? 10 : 0}, {"playbackRate", 1}};
  };
  const auto message = [](const QJsonArray &sources) {
    return QJsonObject{{"type", "media-sources"}, {"sessionId", QString(32, QLatin1Char('a'))}, {"sequence", 1},
                       {"sources", sources}, {"reducedMotion", false}};
  };
  const auto valid = [&](const QJsonObject &one) { return MediaCardSources::isValidSourcesEvent(message({one})); };
  const QJsonObject good = source('a', true, 1);
  CHECK(valid(good) && MediaCardSources::isValidSourcesEvent(message({})));
  CHECK(!valid(with(good, "tabId", "tab-1")) && !valid(with(good, "extra", 1)) && !valid(with(good, "started", 1.5)));
  CHECK(!valid(with(good, "title", QString(5000, QLatin1Char('x')))) && !valid(with(good, "artId", "../x")));
  CHECK(!valid(with(good, "supportedKeys", QJsonArray{"eval"})) && !valid(with(good, "duration", -1)));
  CHECK(!valid(with(good, "origin", "file:///etc/passwd")));
  CHECK(!MediaCardSources::isValidSourcesEvent(with(message({good}), "reducedMotion", 1)));

  MediaCardSources card;
  QStringList commands, raised;
  QObject::connect(&card, &MediaCardSources::actionRequested, [&](const QString &id, const QString &action, double position) {
    commands << id.at(4) + QLatin1Char(':') + action + (action == QLatin1String("card_seek") ? QString::number(position) : QString());
  });
  QObject::connect(&card, &MediaCardSources::raiseRequested, [&](const QString &id) { raised << id; });
  const auto report = [&](const QJsonArray &sources) { card.apply(message(sources)); };
  const auto shown = [&](char name) { return card.shown() && card.shown()->tabId == tab(name); };
  const auto id = [&](char name) {
    for (const auto &one : card.sources()) if (one.tabId == tab(name)) return one.id;
    return QString();
  };
  // One, two, three: the newest start.
  report({source('a', true, 1)});
  CHECK(shown('a'));
  report({source('a', true, 1), source('b', true, 2)});
  CHECK(shown('b'));
  report({source('a', true, 1), source('b', true, 2), source('c', true, 3)});
  CHECK(shown('c') && card.sources().size() == 3);
  CHECK(id('a') != id('b') && !id('a').isEmpty() && !tab('a').contains(id('a')));
  // Chosen: nothing is sent to any tab.
  CHECK(card.command(id('a'), "select") && shown('a') && commands.isEmpty());
  // Paused on the card, it stays; and plays again.
  CHECK(card.command(id('a'), "pause") && commands.size() == 1 && commands.takeFirst().startsWith("a:"));
  report({source('b', true, 2), source('c', true, 3), source('a', false, 1)});
  CHECK(shown('a'));
  CHECK(card.command(id('a'), "play") && commands.size() == 1 && commands.takeFirst().startsWith("a:"));
  // A button for a source that is no longer the shown one still reaches its own.
  const QString old = id('b');
  CHECK(card.command(old, "pause") && commands.size() == 1 && commands.takeFirst().startsWith("b:"));
  CHECK(card.command(id('a'), "select"));
  // Started anew: that one.
  report({source('c', true, 4), source('b', true, 2), source('a', true, 1)});
  CHECK(shown('c'));
  // The chosen tab closed; its old id is nobody's.
  CHECK(card.command(id('b'), "select") && shown('b'));
  card.tabClosed(tab('b'));
  CHECK(shown('c') && card.sources().size() == 2);
  CHECK(!card.command(old, "pause") && !card.command("0123456789abcdef", "pause") && !card.command(id('c'), "eval") && commands.isEmpty());
  // Another site in the same tab is another source.
  const QString before = id('c');
  report({with(source('c', true, 4), "origin", "https://other.example/")});
  CHECK(!id('c').isEmpty() && id('c') != before && !card.command(before, "pause") && commands.isEmpty());
  // Between two songs it stays for a moment, paused; choosing another one then
  // costs that one nothing.
  report({with(source('c', true, 4), "origin", "https://other.example/"), source('d', true, 2)});
  CHECK(shown('c'));
  report({source('d', true, 2)});
  CHECK(shown('c') && !card.shown()->playing && card.sources().size() == 2);
  CHECK(card.command(id('d'), "select") && shown('d') && waitUntil([&] { return card.sources().size() == 1; }, 4000) && shown('d'));
  // Without next, and live.
  report({source('d', true, 5)});
  CHECK(!MediaCardSources::canStep(*card.shown(), true) && !MediaCardSources::canStep(*card.shown(), false) && MediaCardSources::canSeek(*card.shown()));
  CHECK(!card.command(id('d'), "next") && commands.isEmpty());
  // Where the slider was put, never past the end.
  CHECK(card.command(id('d'), "seek", 42) && card.command(id('d'), "seek", 5000) && card.command(id('d'), "seek", -3));
  CHECK(commands == (QStringList{"d:card_seek42", "d:card_seek100", "d:card_seek0"}) && !card.command(id('d'), "seek", qQNaN()));
  commands.clear();
  report({source('d', true, 5, {"play", "pause"})});
  CHECK(!MediaCardSources::canSeek(*card.shown()) && !card.command(id('d'), "seek", 42) && commands.isEmpty());
  report({source('d', true, 5, {"play", "pause", "seekto", "nexttrack"}, false)});
  CHECK(MediaCardSources::canStep(*card.shown(), true) && !MediaCardSources::canSeek(*card.shown()));
  CHECK(!card.command(id('d'), "seek", 42) && card.command(id('d'), "next") && commands == QStringList{"d:card_next"});
  CHECK(card.command(id('d'), "raise") && raised == QStringList{tab('d')});
  // Social networks are on no card; what else plays is shown instead.
  report({source('d', true, 5), with(source('e', true, 9), "origin", "https://www.tiktok.com/")});
  CHECK(shown('d') && card.sources().size() == 1);
  for (const char *social : {"https://x.com/", "https://m.facebook.com/", "https://old.reddit.com/", "https://www.instagram.com/", "https://tr.pinterest.com/", "https://www.pinterest.co.uk/"})
    CHECK(MediaCardSources::isSocialSite(QUrl(QString::fromLatin1(social))));
  for (const char *other : {"https://www.youtube.com/", "https://music.youtube.com/", "https://open.spotify.com/", "https://soundcloud.com/", "https://www.netflix.com/",
                            "https://www.twitch.tv/", "https://vimeo.com/", "https://notx.com/", "https://x.com.example/", "http://127.0.0.1:5000/", ""})
    CHECK(!MediaCardSources::isSocialSite(QUrl(QString::fromLatin1(other))));
  card.clear();
  CHECK(!card.shown() && card.sources().isEmpty());
  std::cout << "PASS media card: message shapes, choice of the source, commands to the right tab" << std::endl;
}

// media-session-v1: exact validated snapshot shape for Linux MPRIS2, disabled in Tor.
void checkMediaSessionProtocol(const QString &base) {
  const auto with = [](QJsonObject message, const char *key, const QJsonValue &value) {
    message.insert(QString::fromLatin1(key), value);
    return message;
  };
  const auto valid = [](const QJsonObject &message) { return GeckoIpcServer::isValidMediaSessionEvent(message); };
  const QJsonObject inactive{{"type", "media-session"}, {"sessionId", QString(32, QLatin1Char('a'))},
                             {"sequence", 1}, {"active", false}};
  const QJsonObject active{{"type", "media-session"},
                           {"sessionId", QString(32, QLatin1Char('a'))},
                           {"sequence", 2},
                           {"active", true},
                           {"tabId", QStringLiteral("tab-") + QString(32, QLatin1Char('b'))},
                           {"playbackState", "playing"},
                           {"title", "Song Title"},
                           {"artist", "Artist"},
                           {"album", ""},
                           {"url", "https://www.youtube.com/watch?v=abc123"},
                           {"artToken", QString(32, QLatin1Char('9'))},
                           {"supportedKeys", QJsonArray{"play", "pause", "nexttrack", "previoustrack", "seekto"}},
                           {"hasPosition", true},
                           {"duration", 240.5},
                           {"position", 12.25},
                           {"playbackRate", 1.0}};
  CHECK(valid(inactive) && valid(active));
  CHECK(valid(with(active, "artToken", "")) && valid(with(active, "url", "")));
  CHECK(!valid(with(inactive, "tabId", active.value("tabId"))));
  CHECK(!valid(with(active, "tabId", "tab-bad")));
  CHECK(!valid(with(active, "playbackState", "stopped")));
  CHECK(!valid(with(active, "artToken", "../etc/passwd")));
  CHECK(!valid(with(active, "url", "file:///etc/passwd")));
  CHECK(!valid(with(active, "supportedKeys", QJsonArray{"eval"})));
  CHECK(!valid(with(active, "duration", -1.0)) && !valid(with(active, "playbackRate", 0.0)));
  CHECK(!valid(with(active, "extra", 1)));

  // Negotiation: refused when embedder disables mediaSession (Tor), accepted otherwise.
  for (int mode = 0; mode < 2; ++mode) {
    IpcFixture f(base + QStringLiteral("/media-session-%1").arg(mode));
    f.server.setMediaSessionEnabled(mode == 1);
    IpcClient client(f.server.socketPath());
    QJsonObject hello = f.hello();
    hello.insert("features", QJsonArray{"media-session-v1"});
    client.send(hello);
    const QJsonObject welcome = client.next();
    CHECK(welcome.value("features").toArray().contains(QStringLiteral("media-session-v1")) == (mode == 1));
    CHECK(f.server.supportsMediaSession() == (mode == 1));
    int received = 0;
    QObject::connect(&f.server, &GeckoIpcServer::messageReceived, [&](const QJsonObject &m) {
      if (m.value("type") == QLatin1String("media-session")) ++received;
    });
    QJsonObject msg = active;
    msg.insert("sessionId", welcome.value("sessionId"));
    msg.insert("sequence", 1);
    client.send(msg);
    if (mode == 1) {
      CHECK(waitUntil([&] { return received == 1; }) && f.closedReason.isEmpty());
    } else {
      CHECK(f.closed("invalid media-session event") && received == 0);
    }
  }
  std::cout << "PASS media-session-v1: report validation and Tor/embedder negotiation" << std::endl;
}

// fullscreen-v1: one exact report shape {fullscreen}, negotiated separately.
void checkFullscreenProtocol(const QString &base) {
  const QJsonObject report{{"type", "fullscreen"}, {"tabId", QStringLiteral("tab-") + QString(32, QLatin1Char('f'))},
                           {"sessionId", QString(32, QLatin1Char('a'))}, {"sequence", 1}, {"fullscreen", true}};
  const auto with = [](QJsonObject message, const char *key, const QJsonValue &value) {
    message.insert(QString::fromLatin1(key), value);
    return message;
  };
  const auto valid = [](const QJsonObject &message) { return GeckoIpcServer::isValidFullscreenEvent(message); };
  CHECK(valid(report) && valid(with(report, "fullscreen", false)));
  for (const QJsonValue &bad : {QJsonValue(1), QJsonValue("true"), QJsonValue(), QJsonValue(QJsonArray{})})
    CHECK(!valid(with(report, "fullscreen", bad)));
  QJsonObject missing = report;
  missing.remove("fullscreen");
  CHECK(!valid(missing) && !valid(with(report, "element", "video")) && !valid(with(report, "documentId", "1")));

  // Without the feature, with a bad payload or a bad tab id, a report ends
  // the session (the host never sends one).
  for (int fault = 0; fault < 4; ++fault) {
    IpcFixture f(base + QStringLiteral("/fullscreen%1").arg(fault));
    IpcClient client(f.server.socketPath());
    QJsonObject hello = f.hello();
    if (fault != 0) hello.insert("features", QJsonArray{"core-features-v1", "fullscreen-v1"});
    client.send(hello);
    const QJsonObject welcome = client.next();
    CHECK(welcome.value("features").toArray().contains(QStringLiteral("fullscreen-v1")) == (fault != 0));
    CHECK(f.server.supportsFullscreen() == (fault != 0));
    int received = 0;
    QObject::connect(&f.server, &GeckoIpcServer::messageReceived, [&](const QJsonObject &m) {
      if (m.value("type") == QLatin1String("fullscreen")) ++received;
    });
    QJsonObject message = fault == 2 ? with(report, "fullscreen", "yes")
                        : fault == 3 ? with(report, "tabId", "tab-1") : report;
    message.insert("sessionId", welcome.value("sessionId"));
    client.send(message);
    if (fault == 1) {
      CHECK(waitUntil([&] { return received == 1; }) && f.closedReason.isEmpty());
    } else {
      CHECK(f.closed("invalid fullscreen event") && received == 0);
    }
  }
  std::cout << "PASS fullscreen-v1: report shape and negotiation" << std::endl;
}

// web-app-v1: one exact, bounded report shape, negotiated separately.
void checkWebAppProtocol(const QString &base) {
  const QJsonObject app{{"type", "web-app"}, {"tabId", QStringLiteral("tab-") + QString(32, QLatin1Char('e'))},
                        {"sessionId", QString(32, QLatin1Char('a'))}, {"sequence", 1}, {"documentId", "42"},
                        {"installable", true}, {"name", "YouTube"}, {"startUrl", "https://www.youtube.com/?feature=ytca"},
                        {"scope", "https://www.youtube.com/"}, {"iconUrl", "https://www.gstatic.com/yt/192.png"},
                        {"themeColor", "#ff0000"}};
  const auto with = [](QJsonObject message, const char *key, const QJsonValue &value) {
    message.insert(QString::fromLatin1(key), value);
    return message;
  };
  const auto valid = [](const QJsonObject &message) { return GeckoIpcServer::isValidWebAppEvent(message); };
  QJsonObject none = app;
  for (const char *key : {"name", "startUrl", "scope", "iconUrl", "themeColor"}) none.insert(QString::fromLatin1(key), "");
  none.insert("installable", false);
  CHECK(valid(app) && valid(none) && valid(with(app, "scope", "")) && valid(with(app, "themeColor", "")));
  CHECK(valid(with(with(with(app, "startUrl", "http://localhost:8080/"), "scope", ""), "iconUrl", "http://127.0.0.1/i.png")));
  // Not installable carries nothing; installable needs a name and secure URLs.
  CHECK(!valid(with(none, "name", "x")) && !valid(with(none, "startUrl", "https://a.example/")));
  CHECK(!valid(with(app, "name", "")) && !valid(with(app, "name", "   ")) && !valid(with(app, "name", QString(129, 'n'))));
  CHECK(valid(with(app, "name", QString(128, 'n'))));
  for (const char *url : {"http://www.youtube.com/", "file:///etc/passwd", "javascript:alert(1)", "https://user:pw@a.example/",
                          "https://", "data:text/html,x", ""})
    CHECK(!valid(with(app, "startUrl", QString::fromLatin1(url))) && !valid(with(app, "iconUrl", QString::fromLatin1(url))));
  CHECK(!valid(with(app, "startUrl", QStringLiteral("https://a.example/") + QString(2100, 'a'))));
  CHECK(!valid(with(app, "scope", "https://evil.example/")) && !valid(with(app, "scope", "http://www.youtube.com/")));
  for (const char *color : {"red", "#FF0000", "#ff00", "#ff000000", "rgb(1,2,3)"})
    CHECK(!valid(with(app, "themeColor", QString::fromLatin1(color))));
  CHECK(!valid(with(app, "installable", "true")) && !valid(with(app, "documentId", "")) &&
        !valid(with(app, "documentId", QString(65, '1'))) && !valid(with(app, "name", 7)));
  QJsonObject missing = app;
  missing.remove("iconUrl");
  CHECK(!valid(missing) && !valid(with(app, "manifest", "x")));
  const auto identity = with(app, "manifestId", "https://www.youtube.com/some-app");
  CHECK(!valid(identity) && GeckoIpcServer::isValidWebAppEvent(identity, true));
  CHECK(!GeckoIpcServer::isValidWebAppEvent(app, true));
  CHECK(GeckoIpcServer::isValidWebAppEvent(with(none, "manifestId", ""), true));
  CHECK(!GeckoIpcServer::isValidWebAppEvent(with(none, "manifestId", "https://www.youtube.com/id"), true));
  for (const char *badId : {"https://elsewhere.example/id", "https://www.youtube.com:8443/id", "https://user@www.youtube.com/id"})
    CHECK(!GeckoIpcServer::isValidWebAppEvent(with(app, "manifestId", QString::fromLatin1(badId)), true));

  // Without the feature, with a bad payload or a bad tab id, a report ends
  // the session (the host never sends one).
  for (int fault = 0; fault < 6; ++fault) {
    IpcFixture f(base + QStringLiteral("/webapp%1").arg(fault));
    IpcClient client(f.server.socketPath());
    QJsonObject hello = f.hello();
    if (fault != 0) {
      QJsonArray features{"core-features-v1", "web-app-v1"};
      if (fault >= 4) features.append("web-app-identity-v1");
      hello.insert("features", features);
    }
    client.send(hello);
    const QJsonObject welcome = client.next();
    CHECK(welcome.value("features").toArray().contains(QStringLiteral("web-app-v1")) == (fault != 0));
    CHECK(welcome.value("features").toArray().contains(QStringLiteral("web-app-identity-v1")) == (fault >= 4));
    CHECK(f.server.supportsWebApp() == (fault != 0));
    int received = 0;
    QObject::connect(&f.server, &GeckoIpcServer::messageReceived, [&](const QJsonObject &m) {
      if (m.value("type") == QLatin1String("web-app")) ++received;
    });
    QJsonObject message = fault == 2 ? with(app, "startUrl", "http://www.youtube.com/")
                        : fault == 3 ? with(app, "tabId", "tab-1") : fault == 4 ? identity : app;
    message.insert("sessionId", welcome.value("sessionId"));
    client.send(message);
    if (fault == 1 || fault == 4) {
      CHECK(waitUntil([&] { return received == 1; }) && f.closedReason.isEmpty());
    } else {
      CHECK(f.closed("invalid web-app event") && received == 0);
    }
  }
  std::cout << "PASS web-app-v1: report shape, bounds and negotiation" << std::endl;
}

void checkMultiWindowProtocol(const QString &base) {
  int n = 0;
  const auto dir = [&] { return base + QStringLiteral("/w%1").arg(++n); };
  const QString t1 = QStringLiteral("tab-") + QString(32, QLatin1Char('1'));
  const QString t2 = QStringLiteral("tab-") + QString(32, QLatin1Char('2'));
  const QRegularExpression windowIdPattern(QStringLiteral("^win-[0-9a-f]{32}$")), tagPattern(QStringLiteral("^[0-9a-f]{32}$"));
  const auto tagged = [](const QString &windowId, const QString &tag) {
    return QJsonObject{{"type", "window-tagged"}, {"windowId", windowId}, {"tag", tag}};
  };
  const auto closed = [](const QString &windowId, const QString &reason = QStringLiteral("closed")) {
    return QJsonObject{{"type", "window-closed"}, {"windowId", windowId}, {"reason", reason}};
  };

  // Not negotiated (no embedder opt-in, or a host without the feature): one
  // window, and no report may name a window.
  for (const auto &[optIn, feature] : {std::pair{false, true}, std::pair{true, false}}) {
    WindowHost h(dir(), optIn, feature);
    CHECK(!h.welcome.contains("windowId") && !h.welcome.value("features").toArray().contains(QStringLiteral("multi-window-v1")));
    CHECK(!h.f.server.supportsMultiWindow() && h.f.server.primaryWindowId().isEmpty() &&
          h.f.server.issueWindow().windowId.isEmpty());
    CHECK(h.accepted(tabCreated(t1, {})));
    CHECK(h.accepted({{"type", "window-tagged"}, {"tag", h.f.server.windowTag()}}));
    CHECK(h.ended({{"type", "window-tagged"}, {"tag", h.f.server.windowTag()}}));  // once
  }
  for (const QJsonObject &message : {tabCreated(t1, QStringLiteral("win-") + QString(32, QLatin1Char('a'))),
                                     QJsonObject{{"type", "window-closed"}, {"windowId", "win-" + QString(32, QLatin1Char('a'))}, {"reason", "closed"}}}) {
    WindowHost h(dir(), false, true);
    CHECK(h.ended(message));
  }
  {
    WindowHost h(dir(), false, true);
    CHECK(h.ended({{"type", "window-tagged"}, {"tag", h.f.server.windowTag()}, {"windowId", "win-" + QString(32, QLatin1Char('a'))}}));
  }

  // Embedded display activation is available only with both host support
  // and native multi-window opt-in. Old hosts never receive the new command.
  for (bool optIn : {false, true}) for (bool embedded : {false, true}) {
    WindowHost h(dir(), optIn, true, false, embedded);
    CHECK(h.f.server.supportsEmbeddedDisplay() == (optIn && embedded));
    CHECK(h.welcome.value("features").toArray().contains(QStringLiteral("embedded-display-v1")) == (optIn && embedded));
  }

  // Negotiated: the full life of a second window.
  {
    WindowHost h(dir(), true, true);
    GeckoIpcServer &server = h.f.server;
    CHECK(server.supportsMultiWindow() && h.welcome.value("features").toArray().contains(QStringLiteral("multi-window-v1")));
    CHECK(windowIdPattern.match(h.primary()).hasMatch() && server.primaryWindowId() == h.primary());
    CHECK(server.windowTag(h.primary()) == server.windowTag() && h.welcome.value("windowTag") == server.windowTag());
    CHECK(server.windowState(h.primary()) == GeckoIpcServer::WindowState::Open && !server.isWindowTagged(h.primary()));
    CHECK(h.accepted(tabCreated(t1, h.primary())) && server.windowOfTab(t1) == h.primary());
    CHECK(h.accepted(tagged(h.primary(), server.windowTag())) && server.isWindowTagged(h.primary()));
    const GeckoIpcServer::WindowIdentity second = server.issueWindow();
    CHECK(windowIdPattern.match(second.windowId).hasMatch() && tagPattern.match(second.tag).hasMatch());
    CHECK(second.windowId != h.primary() && second.tag != server.windowTag());
    CHECK(server.windowState(second.windowId) == GeckoIpcServer::WindowState::Issued && !server.isWindowTagged(second.windowId));
    CHECK(h.accepted(tagged(second.windowId, second.tag)) && server.isWindowTagged(second.windowId));
    CHECK(h.accepted(tabCreated(t2, second.windowId)) && server.windowOfTab(t2) == second.windowId);
    CHECK(h.accepted({{"type", "active-tab-changed"}, {"tabId", t2}, {"windowId", second.windowId}}));
    CHECK(h.accepted({{"type", "geometry"}, {"windowId", second.windowId}, {"innerWidth", 800}, {"innerHeight", 600},
                      {"devicePixelRatio", 1}, {"browserWidth", 800}, {"browserHeight", 600}}));
    CHECK(h.accepted({{"type", "tabs-list"}, {"activeTabId", t2},
                      {"tabs", QJsonArray{QJsonObject{{"tabId", t1}, {"windowId", h.primary()}},
                                          QJsonObject{{"tabId", t2}, {"windowId", second.windowId}}}}}));
    CHECK(h.accepted({{"type", "tab-closed"}, {"tabId", t2}}) && server.windowOfTab(t2).isEmpty());
    CHECK(h.accepted(closed(second.windowId)) && server.windowState(second.windowId) == GeckoIpcServer::WindowState::Closed);
    // Identities are unique in the session, never reused, and bounded.
    QSet<QString> ids{h.primary(), second.windowId}, tags{server.windowTag(), second.tag};
    int issued = 1;
    for (GeckoIpcServer::WindowIdentity next = server.issueWindow(); !next.windowId.isEmpty(); next = server.issueWindow()) {
      ++issued;
      ids.insert(next.windowId);
      tags.insert(next.tag);
    }
    CHECK(issued == GeckoIpcServer::kMaxIssuedWindows && ids.size() == issued + 1 && tags.size() == issued + 1);
  }

  // Forged, stale, duplicated, foreign or malformed window identities.
  const auto violation = [&](const char *what, const std::function<QJsonObject(WindowHost &)> &prepare) {
    WindowHost h(dir(), true, true);
    CHECK(h.accepted(tabCreated(t1, h.primary())));
    CHECK(h.accepted(tagged(h.primary(), h.f.server.windowTag())));
    const QJsonObject message = prepare(h);
    if (!h.ended(message)) std::cout << "not refused: " << what << std::endl;
    CHECK(!h.f.server.isAuthenticated());
  };
  const auto opened = [&](WindowHost &h) {
    const GeckoIpcServer::WindowIdentity identity = h.f.server.issueWindow();
    CHECK(h.accepted(tagged(identity.windowId, identity.tag)));
    return identity;
  };
  const QString unknown = QStringLiteral("win-") + QString(32, QLatin1Char('b'));
  violation("tab without a window", [&](WindowHost &) { return tabCreated(t2, {}); });
  violation("tab in an unknown window", [&](WindowHost &) { return tabCreated(t2, unknown); });
  violation("tab in a window not opened yet", [&](WindowHost &h) { return tabCreated(t2, h.f.server.issueWindow().windowId); });
  violation("tab announced twice", [&](WindowHost &h) { return tabCreated(t1, h.primary()); });
  violation("malformed window id", [&](WindowHost &) { return tabCreated(t2, QStringLiteral("win-XYZ")); });
  violation("window id of another type", [&](WindowHost &) {
    QJsonObject message = tabCreated(t2, {});
    message.insert("windowId", 7);
    return message;
  });
  violation("forged tag", [&](WindowHost &h) {
    return tagged(h.f.server.issueWindow().windowId, QString(32, QLatin1Char('c')));
  });
  violation("window never issued", [&](WindowHost &) { return tagged(unknown, QString(32, QLatin1Char('c'))); });
  violation("tagged twice", [&](WindowHost &h) { return tagged(h.primary(), h.f.server.windowTag()); });
  violation("extra field", [&](WindowHost &h) {
    const GeckoIpcServer::WindowIdentity identity = h.f.server.issueWindow();
    QJsonObject message = tagged(identity.windowId, identity.tag);
    message.insert("tabId", t2);
    return message;
  });
  violation("another session's window", [&](WindowHost &) {
    WindowHost other(dir(), true, true);
    const GeckoIpcServer::WindowIdentity foreign = other.f.server.issueWindow();
    return tagged(foreign.windowId, foreign.tag);
  });
  violation("a tab selected in another window", [&](WindowHost &h) {
    const GeckoIpcServer::WindowIdentity second = opened(h);
    return QJsonObject{{"type", "active-tab-changed"}, {"tabId", t1}, {"windowId", second.windowId}};
  });
  violation("a tab listed in another window", [&](WindowHost &h) {
    const GeckoIpcServer::WindowIdentity second = opened(h);
    return QJsonObject{{"type", "tabs-list"}, {"activeTabId", t1}, {"tabs", QJsonArray{QJsonObject{{"tabId", t1}, {"windowId", second.windowId}}}}};
  });
  violation("a window closed with its tabs", [&](WindowHost &h) { return closed(h.primary()); });
  violation("a window closed twice", [&](WindowHost &h) {
    const GeckoIpcServer::WindowIdentity second = opened(h);
    CHECK(h.accepted(closed(second.windowId)));
    return closed(second.windowId);
  });
  violation("a report from a closed window", [&](WindowHost &h) {
    const GeckoIpcServer::WindowIdentity second = opened(h);
    CHECK(h.accepted(closed(second.windowId)));
    return QJsonObject{{"type", "focus"}, {"windowId", second.windowId}, {"reason", "activate"}, {"active", true}};
  });
  violation("a closed window tagged again", [&](WindowHost &h) {
    const GeckoIpcServer::WindowIdentity second = opened(h);
    CHECK(h.accepted(closed(second.windowId)));
    return tagged(second.windowId, second.tag);
  });
  violation("an unknown close reason", [&](WindowHost &h) { return closed(opened(h).windowId, QStringLiteral("crashed")); });
  violation("a report without its window", [&](WindowHost &) {
    return QJsonObject{{"type", "focus"}, {"reason", "activate"}, {"active", true}};
  });
  violation("an unknown tab closed", [&](WindowHost &) { return QJsonObject{{"type", "tab-closed"}, {"tabId", t2}}; });
  std::cout << "PASS multi-window-v1 negotiation, DaliNira-issued unique identities, forged/stale/duplicated/foreign/malformed reports end the session" << std::endl;
}

void checkEmbedderWithoutXcb() {
  GeckoX11Embedder embedder;
  QString why;
  CHECK(!embedder.isUsable(&why) && why.contains(QStringLiteral("xcb")));
  why.clear();
  CHECK(!embedder.findHostWindow(QCoreApplication::applicationPid(), QStringLiteral("DNG-HOST x"), &why) && !why.isEmpty());
  QWidget parent;
  CHECK(embedder.embed({}, &parent) == nullptr && embedder.inputFocus() == 0);
  embedder.focusEmbedded();
  embedder.focusQt(&parent);
  std::cout << "PASS x11 embedder refuses without xcb" << std::endl;
}

// M3-B5 X11 regression: once the page took the keyboard, Qt deactivated the
// browser window 100 ms after the top-level's FocusOut (NotifyInferior), so
// Ctrl+L's setFocus() on the address bar changed no focus and the page kept
// the X11 keyboard. Only that FocusOut is kept from Qt.
void checkOverlayOrder() {
  // Pure decision coverage, not native-X11 evidence. Native sibling checks
  // and actual tab/overlay ordering remain in the authorized GUI tier.
  CHECK(GeckoX11Embedder::needsOverlayRestack({20, 10}, 10, 20));
  CHECK(!GeckoX11Embedder::needsOverlayRestack({10, 20}, 10, 20));
  CHECK(!GeckoX11Embedder::needsOverlayRestack({10, 20}, 10, 30));
  CHECK(!GeckoX11Embedder::needsOverlayRestack({10, 20}, 30, 20));
  CHECK(!GeckoX11Embedder::needsOverlayRestack({10, 20}, 10, 10));
  CHECK(!GeckoX11Embedder::needsOverlayRestack({}, 0, 20));
  CHECK(GeckoX11Embedder::needsOverlayRestack({40, 20, 30, 10}, 10, 20));
  CHECK(GeckoX11Embedder::needsOverlayRestack({40, 20, 30, 10}, 10, 30));
  std::cout << "PASS native overlay order decisions (missing/foreign IDs never selected)" << std::endl;
}

void checkFocusHandoffIntoEmbedded() {
  constexpr xcb_window_t top = 0x1200001, embedded = 0x3400001, other = 0x5600001, qtChild = 0x1200007;
  const auto out = [](xcb_window_t window, uint8_t detail, uint8_t mode = XCB_NOTIFY_MODE_NORMAL) {
    xcb_focus_out_event_t event {};
    event.response_type = XCB_FOCUS_OUT;
    event.event = window;
    event.detail = detail;
    event.mode = mode;
    return event;
  };
  // The page takes the keyboard: Qt's window stays active.
  CHECK(GeckoX11Embedder::isFocusMoveIntoEmbedded(out(top, XCB_NOTIFY_DETAIL_INFERIOR), top, embedded, embedded));
  CHECK(GeckoX11Embedder::isFocusMoveIntoEmbedded(out(top, XCB_NOTIFY_DETAIL_INFERIOR, XCB_NOTIFY_MODE_WHILE_GRABBED),
                                                  top, embedded, embedded));
  // Another application, the window manager, the root or no focus: Qt deactivates.
  for (const uint8_t detail : {XCB_NOTIFY_DETAIL_NONLINEAR, XCB_NOTIFY_DETAIL_NONLINEAR_VIRTUAL, XCB_NOTIFY_DETAIL_ANCESTOR,
                               XCB_NOTIFY_DETAIL_VIRTUAL, XCB_NOTIFY_DETAIL_POINTER, XCB_NOTIFY_DETAIL_POINTER_ROOT,
                               XCB_NOTIFY_DETAIL_NONE}) {
    CHECK(!GeckoX11Embedder::isFocusMoveIntoEmbedded(out(top, detail), top, embedded, embedded));
    CHECK(!GeckoX11Embedder::isFocusMoveIntoEmbedded(out(top, detail), top, embedded, other));
  }
  // Into the window but not the page (a native Qt child), or the focus has
  // already moved on by the time the event is read: Qt decides as usual.
  CHECK(!GeckoX11Embedder::isFocusMoveIntoEmbedded(out(top, XCB_NOTIFY_DETAIL_INFERIOR), top, embedded, qtChild));
  CHECK(!GeckoX11Embedder::isFocusMoveIntoEmbedded(out(top, XCB_NOTIFY_DETAIL_INFERIOR), top, embedded, other));
  CHECK(!GeckoX11Embedder::isFocusMoveIntoEmbedded(out(top, XCB_NOTIFY_DETAIL_INFERIOR), top, embedded, top));
  // Another window's FocusOut, or nothing embedded.
  CHECK(!GeckoX11Embedder::isFocusMoveIntoEmbedded(out(other, XCB_NOTIFY_DETAIL_INFERIOR), top, embedded, embedded));
  CHECK(!GeckoX11Embedder::isFocusMoveIntoEmbedded(out(embedded, XCB_NOTIFY_DETAIL_INFERIOR), top, embedded, embedded));
  CHECK(!GeckoX11Embedder::isFocusMoveIntoEmbedded(out(top, XCB_NOTIFY_DETAIL_INFERIOR), 0, embedded, embedded));
  CHECK(!GeckoX11Embedder::isFocusMoveIntoEmbedded(out(0, XCB_NOTIFY_DETAIL_INFERIOR), top, 0, 0));
  // Without xcb nothing is filtered (no embedded window).
  GeckoX11Embedder embedder;
  xcb_focus_out_event_t event = out(top, XCB_NOTIFY_DETAIL_INFERIOR);
  CHECK(!embedder.nativeEventFilter(QByteArrayLiteral("xcb_generic_event_t"), &event, nullptr));
  std::cout << "PASS focus moving into the page keeps Qt's window active; leaving it does not" << std::endl;
}

// X11 v11: the page's keyboard lost to the Qt top-level it is embedded in,
// with no grab (Qt handling the window manager's WM_TAKE_FOCUS), is the only
// FocusOut the surface may recover from.
void checkFocusReturnToTopLevel() {
  constexpr xcb_window_t top = 0x1200001, embedded = 0x3400001, other = 0x5600001, root = 0x4e4, qtChild = 0x1200007;
  const auto out = [](xcb_window_t window, uint8_t detail, uint8_t mode = XCB_NOTIFY_MODE_NORMAL) {
    xcb_focus_out_event_t event {};
    event.response_type = XCB_FOCUS_OUT;
    event.event = window;
    event.detail = detail;
    event.mode = mode;
    return event;
  };
  CHECK(GeckoX11Embedder::isFocusReturnToTopLevel(out(embedded, XCB_NOTIFY_DETAIL_ANCESTOR), embedded, top, top));
  // Grabs and ungrabs (menus, the window manager's own grabs): never.
  for (const uint8_t mode : {XCB_NOTIFY_MODE_GRAB, XCB_NOTIFY_MODE_UNGRAB, XCB_NOTIFY_MODE_WHILE_GRABBED})
    CHECK(!GeckoX11Embedder::isFocusReturnToTopLevel(out(embedded, XCB_NOTIFY_DETAIL_ANCESTOR, mode), embedded, top, top));
  // Another window or application, the root, no focus, or into the page: never.
  for (const uint8_t detail : {XCB_NOTIFY_DETAIL_NONLINEAR, XCB_NOTIFY_DETAIL_NONLINEAR_VIRTUAL, XCB_NOTIFY_DETAIL_VIRTUAL,
                               XCB_NOTIFY_DETAIL_INFERIOR, XCB_NOTIFY_DETAIL_POINTER, XCB_NOTIFY_DETAIL_POINTER_ROOT,
                               XCB_NOTIFY_DETAIL_NONE})
    CHECK(!GeckoX11Embedder::isFocusReturnToTopLevel(out(embedded, detail), embedded, top, top));
  // The destination must be this window's own top level, still focused when
  // the event is read (not the root, a native Qt child, another window, the
  // page again).
  for (const xcb_window_t focus : {root, qtChild, other, embedded, xcb_window_t(0)})
    CHECK(!GeckoX11Embedder::isFocusReturnToTopLevel(out(embedded, XCB_NOTIFY_DETAIL_ANCESTOR), embedded, top, focus));
  // Another window's FocusOut, or nothing embedded.
  CHECK(!GeckoX11Embedder::isFocusReturnToTopLevel(out(other, XCB_NOTIFY_DETAIL_ANCESTOR), embedded, top, top));
  CHECK(!GeckoX11Embedder::isFocusReturnToTopLevel(out(top, XCB_NOTIFY_DETAIL_ANCESTOR), embedded, top, top));
  CHECK(!GeckoX11Embedder::isFocusReturnToTopLevel(out(embedded, XCB_NOTIFY_DETAIL_ANCESTOR), 0, top, top));
  CHECK(!GeckoX11Embedder::isFocusReturnToTopLevel(out(embedded, XCB_NOTIFY_DETAIL_ANCESTOR), embedded, 0, 0));
  std::cout << "PASS only the page's keyboard lost to its own top level, with no grab, is recoverable" << std::endl;
}

// ---------------------------------------------------------------------------

struct Paths {
  QString gre;
  QString runtimeRoot;
  QString ipcRoot;
};

GeckoSession::Config sessionConfig(const Paths &paths) {
  GeckoSession::Config config;
  config.runtime = {paths.gre, hostApplication()};
  config.runtimeRoot = paths.runtimeRoot;
  config.ipcRoot = paths.ipcRoot;
  config.display = GeckoHostProcess::Display::Headless;
  return config;
}

void startReady(GeckoSession &session, const Paths &paths) {
  QString error;
  if (!session.start(sessionConfig(paths), &error)) std::cout << error.toStdString() << std::endl;
  CHECK(session.hostPid() > 0);
  CHECK(waitUntil([&] { return session.state() == GeckoSession::State::Ready; }));
}

void loaded(View *view, const QString &fragment) {
  CHECK(view);
  CHECK(waitUntil([&] { return view->url().toString().contains(fragment) && !view->isLoading(); }));
}

QJsonObject launchReport(const GeckoSession &session) {
  QFile file(session.runDirectory() + QStringLiteral("/profile/fake-host-report.json"));
  CHECK(waitUntil([&] { return file.exists(); }));
  CHECK(file.open(QIODevice::ReadOnly));
  return QJsonDocument::fromJson(file.readAll()).object();
}

void checkSessionRefusals(const QString &base, const Paths &paths) {
  GeckoSession session;
  QString error;
  GeckoSession::Config config = sessionConfig(paths);
  config.runtime.greDirectory = base + QStringLiteral("/nowhere");
  CHECK(!session.start(config, &error) && error.contains(QStringLiteral("does not exist")) && session.hostPid() == 0);
  // A runtime root reached through a symlink, or writable by others.
  const QString link = base + QStringLiteral("/root-link");
  CHECK(QFile::link(paths.runtimeRoot, link));
  config = sessionConfig(paths);
  config.runtimeRoot = link;
  CHECK(!session.start(config, &error) && session.hostPid() == 0);
  const QString open = base + QStringLiteral("/open-root");
  CHECK(QDir().mkpath(open) && ::chmod(QFile::encodeName(open).constData(), 0777) == 0);
  config.runtimeRoot = open;
  CHECK(!session.start(config, &error) && session.hostPid() == 0);
  config = sessionConfig(paths);
  config.ipcRoot = open;
  CHECK(!session.start(config, &error) && session.hostPid() == 0);
  CHECK(QDir(paths.runtimeRoot).entryList(QDir::NoDotAndDotDot | QDir::AllEntries).isEmpty());
  std::cout << "PASS session refuses unsafe paths before launching" << std::endl;
}

void checkSession(const Paths &paths) {
  qputenv("DALINIRA_TEST_NOT_FOR_GECKO", "1");
  GeckoSession session;
  startReady(session, paths);
  CHECK(session.protocol() == 3 && session.views().size() == 1);
  CHECK(Access::ipc(session)->tokenFileConsumed());
  CHECK(modeOf(session.runDirectory()) == 0700);
  CHECK(session.supportsCapability(EngineCapability::Navigation) && !session.supportsCapability(EngineCapability::JavaScript) &&
        !session.supportsCapability(EngineCapability::PrivateProfile) &&
        session.supportsLoginFill() && session.supportsCapability(EngineCapability::PasswordAutofill));
  QWidget surface, other;
  CHECK(session.claimPresentation(&surface) && !session.claimPresentation(&other));

  // What the launcher gave the host.
  const QJsonObject report = launchReport(session);
  const QJsonObject env = report.value("environment").toObject();
  const QString run = session.runDirectory();
  CHECK(report.value("arguments").toArray().toVariantList() ==
        QVariantList({"-app", QFileInfo(hostApplication()).canonicalFilePath() + "/application.ini", "--new-instance",
                      "-profile", run + "/profile"}));
  CHECK(env.value("HOME") == run + "/home" && env.value("TMPDIR") == run + "/tmp" &&
        env.value("XDG_CONFIG_HOME") == run + "/home/.config" && env.value("MOZ_HEADLESS") == "1");
  CHECK(!env.contains("DALINIRA_TEST_NOT_FOR_GECKO") && !env.contains("QT_QPA_PLATFORM") &&
        !env.contains("LD_PRELOAD") && !env.contains("LD_LIBRARY_PATH"));
  CHECK(report.value("coreSoft").toInteger() == 0 && report.value("coreHard").toInteger() == 0);
  CHECK(report.value("deathSignal").toInt() == SIGTERM);
  CHECK(report.value("workingDirectory") == run);
  // Only the standard streams were inherited: /dev/null and the log. (The
  // descriptor that listed /proc/self/fd is already closed: no target.)
  QStringList inherited;
  for (const auto &target : report.value("descriptors").toArray()) {
    if (!target.toString().isEmpty() && !target.toString().startsWith(QLatin1String("/proc/")))
      inherited.append(target.toString());
  }
  CHECK(inherited == QStringList({"/dev/null", run + "/host-output.log", run + "/host-output.log"}));
  const QString userJs = report.value("userJs").toString();
  CHECK(userJs.contains("browser.policies.alternatePath") &&
        userJs.contains(QFileInfo(hostApplication()).canonicalFilePath() + "/distribution/policies.json") &&
        userJs.contains("toolkit.policies.perUserDir\", false"));
  CHECK(modeOf(run + "/profile/user.js") == 0600 && modeOf(run + "/profile") == 0700 && modeOf(run + "/home") == 0700);

  // A foreign client of the same user is refused; the session goes on.
  {
    QLocalSocket foreign;
    foreign.connectToServer(Access::ipc(session)->socketPath());
    CHECK(waitUntil([&] { return foreign.state() == QLocalSocket::UnconnectedState; }));
    CHECK(session.state() == GeckoSession::State::Ready);
  }
  CHECK(session.stopHost(0).value("how") == "refused-live-session" && session.state() == GeckoSession::State::Ready);

  // Views, activation and history.
  View *alpha = session.view(session.activeTabId());
  result(alpha->load(QUrl(QStringLiteral("http://fake.test/alpha"))));
  loaded(alpha, "alpha");
  const QString alphaDocument = alpha->documentId();
  View *beta = session.view(result(session.createView(QUrl(QStringLiteral("http://fake.test/beta")), false))
                                .value("tabId").toString());
  loaded(beta, "beta");
  CHECK(alpha != beta && session.activeTabId() == alpha->tabId() && beta->lifecycleState() == View::State::Inactive);
  for (int i = 0; i < 12; ++i) {
    beta->setEngineActive(true);
    alpha->setEngineActive(true);
  }
  CHECK(waitUntil([&] { return session.activeTabId() == alpha->tabId() && alpha->isEngineActive(); }));
  CHECK(alpha->documentId() == alphaDocument);
  CHECK(result(alpha->setEngineActive(false), "rejected").value("code") == "unsupported-independent-surface");
  {
    GeckoRequest *directFill = session.submit(
        QStringLiteral("fill_login"),
        {{"tabId", alpha->tabId()}, {"documentId", alphaDocument}, {"origin", "https://fake.test"},
         {"username", "alice"}, {"password", "secret-direct"}});
    const QJsonObject directPending = Access::pendingMessage(session, directFill->id());
    CHECK(!directPending.contains(QStringLiteral("username")) && !directPending.contains(QStringLiteral("password")));
    CHECK(result(directFill, "rejected").value("code") == "invalid-argument");

    result(alpha->load(QUrl(QStringLiteral("https://fake.test/login"))));
    loaded(alpha, "login");
    const QString loginDoc = alpha->documentId();
    GeckoRequest *fillReq = alpha->fillLogin(
        loginDoc, QStringLiteral("https://fake.test"), QStringLiteral("alice"), QStringLiteral("secret-pass"));
    const QJsonObject redactedPending = Access::pendingMessage(session, fillReq->id());
    CHECK(!redactedPending.contains(QStringLiteral("username")) && !redactedPending.contains(QStringLiteral("password")));
    const QJsonObject fillReply = result(fillReq);
    CHECK(fillReply.value("data").toObject().value("documentId").toString() == loginDoc &&
          fillReply.value("data").toObject().value("filled").toBool());
    CHECK(!QJsonDocument(fillReply).toJson(QJsonDocument::Compact).contains("secret-pass"));
    CHECK(waitUntil([&] { return alpha->title() == QLatin1String("keys:filled:https://fake.test"); }));

    CHECK(result(alpha->fillLogin(QStringLiteral("stale-doc"), QStringLiteral("https://fake.test"),
                                  QStringLiteral("alice"), QStringLiteral("secret-pass")),
                 "rejected").value("code") == "stale-document");
    CHECK(result(alpha->fillLogin(loginDoc, QStringLiteral("http://fake.test"),
                                  QStringLiteral("alice"), QStringLiteral("secret-pass")),
                 "rejected").value("code") == "invalid-argument");
    CHECK(result(beta->fillLogin(beta->documentId(), QStringLiteral("https://fake.test"),
                                 QStringLiteral("alice"), QStringLiteral("secret-pass")),
                 "rejected").value("code") == "stale-document");

    result(alpha->load(QUrl(QStringLiteral("https://fake.test/no-login-form"))));
    loaded(alpha, "no-login-form");
    CHECK(result(alpha->fillLogin(alpha->documentId(), QStringLiteral("https://fake.test"),
                                  QStringLiteral("alice"), QStringLiteral("secret-pass")),
                 "rejected").value("code") == "login-form-not-found");
    result(alpha->load(QUrl(QStringLiteral("http://fake.test/alpha"))));
    loaded(alpha, "alpha");
  }
  result(beta->load(QUrl(QStringLiteral("http://fake.test/page2"))));
  loaded(beta, "page2");
  result(beta->back());
  loaded(beta, "beta");
  CHECK(waitUntil([&] { return beta->canGoForward(); }));

  // Cancellation: queued (never sent) and sent (may have applied, completes once).
  const int viewCount = session.views().size();
  GeckoRequest *queued = session.createView();
  int queuedFinished = 0;
  QObject::connect(queued, &GeckoRequest::finished, [&] { ++queuedFinished; });
  queued->cancel();
  CHECK(!result(queued, "cancelled").value("mayHaveApplied").toBool());
  QThread::msleep(100);
  QCoreApplication::processEvents();
  CHECK(session.views().size() == viewCount && queuedFinished == 1);
  GeckoRequest *sent = session.listViews();
  int sentFinished = 0;
  const auto cancelOnSend = QObject::connect(&session, &GeckoSession::requestSent, [&](const QString &id) {
    if (id == sent->id()) sent->cancel();
  });
  QObject::connect(sent, &GeckoRequest::finished, [&] { ++sentFinished; });
  CHECK(result(sent, "cancelled").value("mayHaveApplied").toBool());
  QObject::disconnect(cancelOnSend);
  QThread::msleep(100);
  QCoreApplication::processEvents();
  CHECK(sentFinished == 1);

  // Deadlines: before dispatch nothing was sent; after it, it may have applied.
  CHECK(!result(session.submit(QStringLiteral("list_tabs"), {}, 0), "timed-out").value("mayHaveApplied").toBool());
  GeckoRequest *silent = session.submit(QStringLiteral("load_url"),
                                        {{"tabId", beta->tabId()}, {"url", "http://fake.test/silent"}}, 300);
  CHECK(result(silent, "timed-out").value("mayHaveApplied").toBool());

  // A reply nobody waits for is dropped; a reply to another command is refused.
  result(beta->load(QUrl(QStringLiteral("http://fake.test/stale"))));
  loaded(beta, "stale");
  CHECK(result(beta->load(QUrl(QStringLiteral("http://fake.test/wrong-command"))), "rejected").value("code") == "invalid-reply");
  CHECK(session.state() == GeckoSession::State::Ready);

  // Unsaved documents: nothing is closed or navigated away without a
  // confirmation bound to the very document.
  result(alpha->load(QUrl(QStringLiteral("http://fake.test/dirty"))));
  CHECK(waitUntil([&] { return alpha->hasBeforeUnload(); }));
  const QString dirtyDocument = alpha->documentId();
  CHECK(result(alpha->close(), "rejected").value("code") == "beforeunload-confirmation-required");
  CHECK(result(alpha->load(QUrl(QStringLiteral("http://fake.test/page2"))), "rejected").value("code") ==
        "beforeunload-navigation-blocked");
  CHECK(result(alpha->close(true, QStringLiteral("other-document")), "rejected").value("code") == "stale-document");
  CHECK(alpha->documentId() == dirtyDocument && alpha->lifecycleState() != View::State::Closed);
  result(alpha->close(true, dirtyDocument));
  CHECK(waitUntil([&] { return alpha->lifecycleState() == View::State::Closed; }));
  CHECK(session.view(beta->tabId()) == beta);
  CHECK(result(alpha->reload(), "rejected").value("code") == "invalid-view-or-request-limit");

  // A content process crash: the document is lost until explicitly recovered.
  const qint64 victim = beta->contentProcessId();
  bool owned = false;
  for (const auto &process : session.hostProcesses()) owned = owned || process.pid == victim;
  CHECK(victim > 0 && owned);
  int losses = 0;
  QObject::connect(beta, &View::stateLost, [&] { ++losses; });
  const QString crashedId = beta->tabId();
  CHECK(::kill(static_cast<pid_t>(victim), SIGKILL) == 0);
  CHECK(waitUntil([&] { return beta->lifecycleState() == View::State::Crashed && losses > 0; }));
  CHECK(beta->contentProcessId() == 0 && beta->tabId() == crashedId);
  CHECK(result(beta->reload(), "rejected").value("code") == "recovery-required");
  result(beta->recoverDocument());
  CHECK(waitUntil([&] { return beta->lifecycleState() != View::State::Crashed && beta->contentProcessId() > 0; }));
  CHECK(beta->tabId() == crashedId && beta->contentProcessId() != victim);

  // Events of an earlier generation change nothing.
  const QString selected = session.activeTabId();
  Access::receive(session, session.generation() - 1, {{"type", "active-tab-changed"}, {"tabId", crashedId}});
  CHECK(session.activeTabId() == selected);

  // An event out of sequence ends the session: every view and request is lost.
  const quint64 firstGeneration = session.generation();
  int sessionLosses = 0;
  QObject::connect(&session, &GeckoSession::sessionStateLost, [&] { ++sessionLosses; });
  GeckoRequest *broken = beta->load(QUrl(QStringLiteral("http://fake.test/break-sequence")));
  CHECK(waitUntil([&] { return session.state() == GeckoSession::State::Disconnected; }));
  result(broken, "disconnected");
  CHECK(beta->lifecycleState() == View::State::Lost && sessionLosses == 1 && !session.lostSessionSnapshot().isEmpty());
  CHECK(result(beta->reload(), "rejected").value("code") == "session-not-ready");
  const qint64 oldHost = session.hostPid();
  const auto cleanup = session.stopHost(3000);
  CHECK(cleanup.value("leftoversKilled").toArray().isEmpty());
  CHECK(waitUntil([&] { return !alive(oldHost); }));

  // A restart is a new, empty session; nothing of the old one applies.
  startReady(session, paths);
  CHECK(session.generation() > firstGeneration && session.views().size() == 1 && session.activeTabId() != crashedId);
  Access::receive(session, firstGeneration, {{"type", "active-tab-changed"}, {"tabId", crashedId}});
  CHECK(session.activeTabId() != crashedId);

  // The host dies: the session is lost, its content process dies with it.
  const qint64 host = session.hostPid();
  qint64 content = 0;
  for (const auto &process : session.hostProcesses()) content = process.pid;
  CHECK(content > 0);
  bool exited = false;
  QObject::connect(&session, &GeckoSession::hostExited, [&] { exited = true; });
  CHECK(::kill(static_cast<pid_t>(host), SIGKILL) == 0);
  CHECK(waitUntil([&] { return exited && session.state() == GeckoSession::State::Disconnected; }));
  CHECK(waitUntil([&] { return !alive(content); }));
  session.stopHost(1000);

  // Guarded shutdown, then nothing of the host is left.
  startReady(session, paths);
  View *last = session.view(session.activeTabId());
  result(last->load(QUrl(QStringLiteral("http://fake.test/dirty"))));
  CHECK(waitUntil([&] { return last->hasBeforeUnload(); }));
  CHECK(result(session.shutdown(), "rejected").value("code") == "beforeunload-confirmation-required");
  CHECK(session.state() == GeckoSession::State::Ready);
  QList<qint64> tree{session.hostPid()};
  for (const auto &process : session.hostProcesses()) tree.append(process.pid);
  result(session.shutdown(true, session.documentSnapshot()));
  const auto final = session.stopHost(3000);
  CHECK(final.value("leftoversKilled").toArray().isEmpty());
  for (const qint64 pid : tree) CHECK(waitUntil([&] { return !alive(pid); }));
  session.releasePresentation(&surface);
  std::cout << "PASS session lifecycle against the fake host" << std::endl;
}

// containers-v1: a tab's container (Gecko user context) is negotiated, sent
// with create_tab only when asked for, reported back by tab-created, kept by
// the session view for the tab's life, and never silently downgraded.
void checkContainersChangedEvent(const QString &base);

// PDF viewer and page printing (page-tools-v1): print-requested names a tab
// the host announced; nothing else, and only once page tools were negotiated.
void checkPrintRequestProtocol(const QString &base) {
  const QString tabA = QStringLiteral("tab-") + QString(32, QLatin1Char('a'));
  const QString tabZ = QStringLiteral("tab-") + QString(32, QLatin1Char('f'));
  {
    WindowHost h(base + QStringLiteral("/print-ok"), true, true, false, false, false, true);
    CHECK(h.f.server.supportsPageTools());
    CHECK(h.accepted(tabCreated(tabA, h.primary())));
    CHECK(h.accepted({{"type", "print-requested"}, {"tabId", tabA}}));
    CHECK(h.received.count(QStringLiteral("print-requested")) == 1);
  }
  {
    WindowHost h(base + QStringLiteral("/print-unknown-tab"), true, true, false, false, false, true);
    CHECK(h.accepted(tabCreated(tabA, h.primary())));
    CHECK(h.ended({{"type", "print-requested"}, {"tabId", tabZ}}));
  }
  {
    WindowHost h(base + QStringLiteral("/print-extra"), true, true, false, false, false, true);
    CHECK(h.accepted(tabCreated(tabA, h.primary())));
    CHECK(h.ended({{"type", "print-requested"}, {"tabId", tabA}, {"windowId", h.primary()}}));
  }
  {
    WindowHost h(base + QStringLiteral("/print-unnegotiated"), true, true);
    CHECK(h.accepted(tabCreated(tabA, h.primary())));
    CHECK(h.ended({{"type", "print-requested"}, {"tabId", tabA}}));
  }
  std::cout << "PASS print-requested: a known tab, only with page tools" << std::endl;

  const QString token = QString(32, QLatin1Char('c'));
  const QJsonObject save{{"type", "pdf-save"}, {"tabId", tabA}, {"token", token}, {"suggestedName", "Fatura.pdf"}};
  {
    WindowHost h(base + QStringLiteral("/save-ok"), true, true, false, false, false, true);
    CHECK(h.accepted(tabCreated(tabA, h.primary())));
    CHECK(h.accepted(save));
    CHECK(h.received.count(QStringLiteral("pdf-save")) == 1);
  }
  {
    WindowHost h(base + QStringLiteral("/save-token"), true, true, false, false, false, true);
    CHECK(h.accepted(tabCreated(tabA, h.primary())));
    QJsonObject bad = save;
    bad.insert("token", "../x");
    CHECK(h.ended(bad));
  }
  {
    WindowHost h(base + QStringLiteral("/save-name"), true, true, false, false, false, true);
    CHECK(h.accepted(tabCreated(tabA, h.primary())));
    QJsonObject bad = save;
    bad.insert("suggestedName", QString(256, QLatin1Char('n')));
    CHECK(h.ended(bad));
  }
  {
    WindowHost h(base + QStringLiteral("/save-unknown-tab"), true, true, false, false, false, true);
    CHECK(h.accepted(tabCreated(tabA, h.primary())));
    QJsonObject bad = save;
    bad.insert("tabId", tabZ);
    CHECK(h.ended(bad));
  }
  {
    WindowHost h(base + QStringLiteral("/save-unnegotiated"), true, true);
    CHECK(h.accepted(tabCreated(tabA, h.primary())));
    CHECK(h.ended(save));
  }
  std::cout << "PASS pdf-save: a known tab, an export token and a short name, only with page tools" << std::endl;
}
void checkContainerRegistry(const Paths &paths);

// Tab tiling (tiling-v1): negotiated only together with the embedded display;
// tile-focus names a tab of the open window it reports; set_tiling goes out
// exactly as given and is refused before sending when it cannot be valid.
void checkTilingProtocol(const QString &base) {
  struct Case {
    bool optIn, embedded, tiling, expect;
  };
  int n = 0;
  for (const Case c : {Case{true, true, true, true}, Case{true, true, false, false}, Case{true, false, true, false},
                       Case{false, true, true, false}}) {
    WindowHost h(base + QStringLiteral("/negotiate%1").arg(n++), c.optIn, true, false, c.embedded, c.tiling);
    CHECK(h.welcome.value("features").toArray().contains(QStringLiteral("tiling-v1")) == c.expect);
    CHECK(h.f.server.supportsTiling() == c.expect);
  }
  std::cout << "PASS tiling-v1 negotiated only with multi-window + embedded display" << std::endl;

  const QString tabA = QStringLiteral("tab-") + QString(32, QLatin1Char('a'));
  const QString tabZ = QStringLiteral("tab-") + QString(32, QLatin1Char('f'));
  {
    WindowHost h(base + QStringLiteral("/focus-ok"), true, true, false, true, true);
    CHECK(h.accepted(tabCreated(tabA, h.primary())));
    CHECK(h.accepted({{"type", "tile-focus"}, {"tabId", tabA}, {"windowId", h.primary()}}));
    CHECK(h.received.count(QStringLiteral("tile-focus")) == 1);
  }
  {
    WindowHost h(base + QStringLiteral("/focus-unknown-tab"), true, true, false, true, true);
    CHECK(h.accepted(tabCreated(tabA, h.primary())));
    CHECK(h.ended({{"type", "tile-focus"}, {"tabId", tabZ}, {"windowId", h.primary()}}));
  }
  {
    WindowHost h(base + QStringLiteral("/focus-extra"), true, true, false, true, true);
    CHECK(h.accepted(tabCreated(tabA, h.primary())));
    CHECK(h.ended({{"type", "tile-focus"}, {"tabId", tabA}, {"windowId", h.primary()}, {"x", 1}}));
  }
  {
    WindowHost h(base + QStringLiteral("/focus-unnegotiated"), true, true, false, true, false);
    CHECK(h.accepted(tabCreated(tabA, h.primary())));
    CHECK(h.ended({{"type", "tile-focus"}, {"tabId", tabA}, {"windowId", h.primary()}}));
  }
  std::cout << "PASS tile-focus: a tab of the reporting window, only when negotiated" << std::endl;

  // The session side.
  GeckoSession session;
  Access::markReady(session);
  Access::receive(session, session.generation(), tabCreated(tabA, {}));
  const QVector<GeckoTile> two{{tabA, QRect(0, 0, 500, 600)}, {tabZ, QRect(506, 0, 500, 600)}};
  CHECK(!session.supportsTiling());
  CHECK(session.setTiling(QStringLiteral("win-1"), two, tabA) == nullptr);  // no feature
  Access::tilingForTesting(session, true);
  CHECK(session.supportsTiling());
  CHECK(session.setTiling(QStringLiteral("win-1"), {two[0]}, tabA) == nullptr);  // one tile
  CHECK(session.setTiling(QStringLiteral("win-1"), {two[0], two[1], two[0], two[1], two[0]}, tabA) == nullptr);
  CHECK(session.setTiling(QStringLiteral("win-1"), two, QString()) == nullptr);  // no active tab
  CHECK(Access::tilingSent(session).isEmpty());
  result(session.setTiling(QStringLiteral("win-1"), two, tabZ, QStringLiteral("Uyuyor")));
  CHECK(session.isTiled(QStringLiteral("win-1")) && session.isTabTiled(tabA) && session.isTabTiled(tabZ));
  CHECK(!session.isTabTiled(QStringLiteral("tab-other")));
  result(session.setTiling(QStringLiteral("win-1"), {}, tabA));
  CHECK(!session.isTiled(QStringLiteral("win-1")) && !session.isTabTiled(tabA) && !session.isTabTiled(tabZ));
  const QList<QJsonObject> sent = Access::tilingSent(session);
  CHECK(sent.size() == 2);
  CHECK(sent[0].value("type") == "set_tiling" && sent[0].value("windowId") == "win-1" &&
        sent[0].value("activeTabId") == tabZ && sent[0].value("sleepLabel") == "Uyuyor");
  CHECK(!sent[1].contains("sleepLabel"));  // no text given: the host's own
  const QJsonArray tiles = sent[0].value("tiles").toArray();
  CHECK(tiles.size() == 2);
  CHECK((tiles[1].toObject() == QJsonObject{{"tabId", tabZ}, {"x", 506}, {"y", 0}, {"width", 500}, {"height", 600}}));
  CHECK(sent[1].value("tiles").toArray().isEmpty());
  int focused = 0;
  QString focusedTab;
  QObject::connect(&session, &GeckoSession::tileFocused, [&](const QString &, const QString &tabId) {
    ++focused;
    focusedTab = tabId;
  });
  Access::receive(session, session.generation(), {{"type", "tile-focus"}, {"tabId", tabA}});
  Access::receive(session, session.generation(), {{"type", "tile-focus"}, {"tabId", tabZ}});  // no such view
  CHECK(focused == 1 && focusedTab == tabA);
  std::cout << "PASS setTiling sends the tiles as given, refuses invalid counts; tileFocused for known tabs" << std::endl;
}

void checkContainersProtocol(const QString &base, const Paths &paths) {
  const auto created = [](const QJsonObject &welcome, const QJsonValue &context) {
    QJsonObject msg{{"type", "tab-created"}, {"sessionId", welcome.value("sessionId")}, {"sequence", 1},
                    {"tabId", QStringLiteral("tab-") + QString(32, QLatin1Char('c'))}, {"url", "about:blank"},
                    {"title", ""}, {"loading", false}, {"active", false}, {"source", "embedder"}};
    if (!context.isUndefined()) msg.insert(QStringLiteral("userContextId"), context);
    return msg;
  };
  // Negotiation and validation, message by message.
  const QList<QJsonValue> invalid{-1, 1.5, QStringLiteral("2"), 70000, true};
  for (int mode = 0; mode < 3 + invalid.size(); ++mode) {
    IpcFixture f(base + QStringLiteral("/containers%1").arg(mode));
    IpcClient client(f.server.socketPath());
    QJsonObject hello = f.hello();
    if (mode != 1 && mode != 2) hello.insert("features", QJsonArray{"containers-v1"});
    client.send(hello);
    const QJsonObject welcome = client.next();
    const bool negotiated = mode != 1 && mode != 2;
    CHECK(welcome.value("features").toArray().contains(QStringLiteral("containers-v1")) == negotiated);
    CHECK(f.server.supportsContainers() == negotiated);
    int received = 0;
    QObject::connect(&f.server, &GeckoIpcServer::messageReceived, [&](const QJsonObject &) { ++received; });
    if (mode == 0) {
      client.send(created(welcome, 2));
      CHECK(waitUntil([&] { return received == 1; }) && f.closedReason.isEmpty());
    } else if (mode == 1) {
      // Not negotiated: a report without the field is fine...
      client.send(created(welcome, QJsonValue::Undefined));
      CHECK(waitUntil([&] { return received == 1; }) && f.closedReason.isEmpty());
    } else if (mode == 2) {
      // ...one with it is not.
      client.send(created(welcome, 0));
      CHECK(f.closed("invalid tab-created event") && received == 0);
    } else {
      client.send(created(welcome, invalid.at(mode - 3)));
      CHECK(f.closed("invalid tab-created event") && received == 0);
    }
  }
  std::cout << "PASS containers-v1 negotiation and tab-created validation" << std::endl;

  // A session with the (fake) host: the container goes out, comes back and stays.
  GeckoSession session;
  QObject::connect(&session, &GeckoSession::disconnected, [](const QString &why) {
    std::cout << "containers session disconnected: " << why.toStdString() << std::endl;
  });
  QObject::connect(&session, &GeckoSession::hostExited, [](int code, QProcess::ExitStatus) {
    std::cout << "containers host exited: " << code << std::endl;
  });
  startReady(session, paths);
  CHECK(session.supportsContainers());
  View *work = session.view(result(session.createView(QUrl(QStringLiteral("http://fake.test/work")), false, {}, {}, 2))
                                .value("tabId").toString());
  loaded(work, "work");
  CHECK(work->userContextId() == 2);
  result(work->load(QUrl(QStringLiteral("http://fake.test/work-again"))));
  loaded(work, "work-again");
  CHECK(work->userContextId() == 2);  // later state reports do not reset it
  View *plain = session.view(result(session.createView(QUrl(QStringLiteral("http://fake.test/plain")), false))
                                 .value("tabId").toString());
  loaded(plain, "plain");
  CHECK(plain->userContextId() == 0);
  // Without the feature a container tab is refused, never opened in container 0.
  const auto before = session.views().size();
  Access::ipc(session)->disableContainersForTesting();
  CHECK(!session.supportsContainers());
  CHECK(result(session.createView({}, false, {}, {}, 3), "rejected").value("code") == "containers-unsupported");
  CHECK(session.views().size() == before);
  // (Only this side's flag was cleared: the fake host still reports
  // containers, so no further tab is created in this session.)
  std::cout << "PASS a container tab keeps its container; no feature, no container tab" << std::endl;
  result(session.shutdown(true, session.documentSnapshot()));
  session.stopHost(3000);
  checkContainersChangedEvent(base);
  checkContainerRegistry(paths);
}

// page-swap-v1: only when DaliNira asks for it; process reports carry one
// process id and nothing else, the answer a bounded list of them; anything
// else ends the session.
void checkPageSwapProtocol(const QString &base, const Paths &paths) {
  const auto valid = [](const QJsonValue &pid) { return GeckoIpcServer::isValidPageProcessId(pid); };
  CHECK(valid(2) && valid(4194304) && valid(2147483647));
  for (const QJsonValue &bad : {QJsonValue(1), QJsonValue(0), QJsonValue(-5), QJsonValue(12.5), QJsonValue("12"), QJsonValue(true),
                                QJsonValue(), QJsonValue(QJsonValue::Undefined), QJsonValue(2147483648.0), QJsonValue(1e300)})
    CHECK(!valid(bad));

  const auto pids = [](int count) {
    QJsonArray list;
    for (int i = 0; i < count; ++i) list.append(1000 + i);
    return list;
  };
  const auto answer = [](const QJsonValue &data) {
    return QJsonObject{{"type", "ack"}, {"command", "swappable_processes"}, {"requestId", "r1"}, {"data", data}};
  };
  const auto with = [](QJsonObject message, const char *key, const QJsonValue &value) {
    message.insert(QString::fromLatin1(key), value);
    return message;
  };
  const QJsonObject born{{"type", "content-process"}, {"pid", 4321}}, gone{{"type", "content-process-gone"}, {"pid", 4321}};
  const QJsonObject list = answer(QJsonObject{{"pids", pids(2)}});
  struct Case {
    const char *name;
    bool asked, offered, accepted;
    QJsonObject message;
  };
  const QList<Case> cases{
      {"started", true, true, true, born},
      {"gone", true, true, true, gone},
      {"no pid", true, true, false, {{"type", "content-process"}}},
      {"init", true, true, false, with(born, "pid", 1)},
      {"text pid", true, true, false, with(gone, "pid", "4321")},
      {"unknown field", true, true, false, with(born, "remoteType", "web")},
      {"unknown field, gone", true, true, false, with(gone, "childID", 7)},
      {"list", true, true, true, list},
      {"empty list", true, true, true, answer(QJsonObject{{"pids", QJsonArray{}}})},
      {"512 processes", true, true, true, answer(QJsonObject{{"pids", pids(512)}})},
      {"513 processes", true, true, false, answer(QJsonObject{{"pids", pids(513)}})},
      {"init in the list", true, true, false, answer(QJsonObject{{"pids", QJsonArray{4321, 1}}})},
      {"no list", true, true, false, answer(QJsonObject{})},
      {"no data", true, true, false, {{"type", "ack"}, {"command", "swappable_processes"}, {"requestId", "r1"}}},
      {"list is a number", true, true, false, answer(QJsonObject{{"pids", 4321}})},
      {"extra data", true, true, false, answer(QJsonObject{{"pids", pids(1)}, {"tabs", 1}})},
      {"extra field", true, true, false, with(list, "tabId", QStringLiteral("tab-") + QString(32, QLatin1Char('a')))},
      {"a refusal", true, true, true,
       {{"type", "error"}, {"command", "swappable_processes"}, {"requestId", "r1"}, {"code", "command-failed"}}},
      {"not asked for", false, true, false, born},
      {"not asked for, gone", false, true, false, gone},
      {"not asked for, list", false, true, false, list},
      {"not offered", true, false, false, born},
  };
  int n = 0;
  for (const Case &c : cases) {
    IpcFixture f(base + QStringLiteral("/swap%1").arg(n++));
    if (c.asked) f.server.setPageSwapEnabled(true);  // off unless asked for
    IpcClient client(f.server.socketPath());
    QJsonObject hello = f.hello();
    if (c.offered) hello.insert("features", QJsonArray{"page-swap-v1"});
    client.send(hello);
    const QJsonObject welcome = client.next();
    CHECK(welcome.value("features").toArray().contains(QStringLiteral("page-swap-v1")) == (c.asked && c.offered));
    CHECK(f.server.supportsPageSwap() == (c.asked && c.offered));
    int received = 0;
    QObject::connect(&f.server, &GeckoIpcServer::messageReceived, [&](const QJsonObject &) { ++received; });
    QJsonObject message = with(with(c.message, "sessionId", welcome.value("sessionId")), "sequence", 1);
    client.send(message);
    const bool ok = c.accepted
        ? waitUntil([&] { return received == 1; }, 3000) && f.closedReason.isEmpty()
        : f.closed(qPrintable(QStringLiteral("invalid %1 event").arg(c.message.value("type").toString()))) && received == 0;
    if (!ok) std::cout << "page-swap-v1 case '" << c.name << "': '" << f.closedReason.toStdString() << "'" << std::endl;
    CHECK(ok);
  }
  std::cout << "PASS page-swap-v1: only when asked for; process reports and the answer strictly checked" << std::endl;

  for (const bool asked : {true, false}) {
    GeckoSession session;
    QList<qint64> started, ended, swappable{-1};
    int answers = 0;
    bool beforeReady = false;
    QObject::connect(&session, &GeckoSession::contentProcessStarted, [&](qint64 pid) { started.append(pid); });
    QObject::connect(&session, &GeckoSession::contentProcessGone, [&](qint64 pid) { ended.append(pid); });
    QObject::connect(&session, &GeckoSession::ready, [&] { beforeReady = started.size() == 2; });
    const auto ask = [&] {
      const int before = answers;
      swappable = {-1};
      session.requestSwappableProcesses([&](const QList<qint64> &pids) { ++answers; swappable = pids; });
      CHECK(answers == before);  // never from inside the call
      CHECK(waitUntil([&] { return answers == before + 1; }));
    };
    ask();
    CHECK(swappable.isEmpty());  // no session yet
    GeckoSession::Config config = sessionConfig(paths);
    CHECK(!config.pageSwap);
    config.pageSwap = asked;
    QString error;
    CHECK(session.start(config, &error));
    CHECK(waitUntil([&] { return session.state() == GeckoSession::State::Ready; }));
    CHECK(session.supportsPageSwap() == asked && beforeReady == asked);
    ask();
    CHECK(started == (asked ? QList<qint64>{5001, 5002} : QList<qint64>{}));
    CHECK(ended == (asked ? QList<qint64>{5002} : QList<qint64>{}));
    CHECK(swappable == (asked ? QList<qint64>{5001} : QList<qint64>{}));
    // A session that ends under the question still answers it, with nothing.
    int late = 0;
    session.requestSwappableProcesses([&](const QList<qint64> &pids) { if (pids.isEmpty()) ++late; });
    session.forceStopHost(QStringLiteral("page swap test"));
    CHECK(waitUntil([&] { return late == 1; }));
    ask();
    CHECK(swappable.isEmpty());
  }
  std::cout << "PASS page processes reach the session's signals; the answer runs once, empty in doubt" << std::endl;
}

// Containers step 2: the container list (Gecko's ContextualIdentityService
// in the host) mirrored in ContainerRegistry, and its changes.
void checkContainerRegistry(const Paths &paths) {
  {
    // The registry's own rules: colors, names, strict parsing.
    CHECK(ContainerRegistry::colorNames() == QStringList({"blue", "turquoise", "green", "yellow", "orange", "red", "pink",
                                                          "purple", "toolbar"}));
    CHECK(ContainerRegistry::iconNames().size() == 13 && ContainerRegistry::iconNames().contains("briefcase"));
    CHECK(ContainerRegistry::colorCode("orange") == QColor("#ff9f00") && !ContainerRegistry::colorCode("nope").isValid());
    CHECK(ContainerRegistry::validName(QStringLiteral(" İş ")) && !ContainerRegistry::validName(QStringLiteral("  ")) &&
          !ContainerRegistry::validName(QString(65, QLatin1Char('x'))));
    const QJsonObject ok{{"userContextId", 2}, {"name", "İş"}, {"color", "orange"}, {"icon", "briefcase"}};
    CHECK(ContainerRegistry::parseList(QJsonArray{ok}).has_value());
    for (const auto &[key, value] : std::initializer_list<std::pair<const char *, QJsonValue>>{
             {"userContextId", 0}, {"userContextId", 1.5}, {"userContextId", 70000}, {"name", ""},
             {"name", QString(65, QLatin1Char('x'))}, {"color", "#fff"}, {"icon", "nope"}, {"extra", 1}}) {
      QJsonObject bad = ok;
      bad.insert(QLatin1String(key), value);
      CHECK(!ContainerRegistry::parseList(QJsonArray{bad}).has_value());
    }
    CHECK(!ContainerRegistry::parseList(QJsonArray{ok, ok}).has_value());  // one id, once
    CHECK(!ContainerRegistry::parseList(QJsonObject{}).has_value());
  }

  GeckoSession session;
  startReady(session, paths);
  ContainerRegistry *registry = session.containerRegistry();
  CHECK(registry && !registry->loaded());
  int changes = 0;
  QObject::connect(registry, &ContainerRegistry::changed, [&] { ++changes; });
  result(session.syncContainers(QStringLiteral("Kişisel"), QStringLiteral("İş")));
  CHECK(registry->loaded());
  const auto names = [&] {
    QStringList out;
    for (const ContainerInfo &c : registry->containers()) out << QString::number(c.id) + QLatin1Char(' ') + c.name + QLatin1Char(' ') + c.color;
    return out;
  };
  CHECK(names() == QStringList({"1 Kişisel blue", "2 İş orange"}));
  CHECK(registry->color(2) == QColor("#ff9f00") && !registry->color(0).isValid() && !registry->color(9).isValid());

  changes = 0;
  const QJsonObject made = result(session.createContainer(QStringLiteral("Banka"), QStringLiteral("green"), QStringLiteral("dollar")));
  const int bank = made.value("data").toObject().value("container").toObject().value("userContextId").toInt();
  CHECK(bank > 4 && registry->find(bank) && registry->find(bank)->name == QStringLiteral("Banka"));
  CHECK(waitUntil([&] { return changes >= 1; }));
  result(session.updateContainer(bank, QStringLiteral("Banka 2"), QStringLiteral("red"), QStringLiteral("dollar")));
  CHECK(waitUntil([&] { return registry->color(bank) == QColor("#ff613d"); }) && registry->find(bank)->name == QStringLiteral("Banka 2"));
  // Refused before anything is sent: an invalid name or color.
  CHECK(result(session.createContainer(QStringLiteral(" "), QStringLiteral("green"), QStringLiteral("dollar")), "rejected")
            .value("code") == "invalid-argument");
  CHECK(result(session.updateContainer(bank, QStringLiteral("x"), QStringLiteral("#fff"), QStringLiteral("dollar")), "rejected")
            .value("code") == "invalid-argument");

  // A container with an open tab is not removed; once the tab is gone it is.
  View *work = session.view(result(session.createView(QUrl(QStringLiteral("http://fake.test/work")), false, {}, {}, 2))
                                .value("tabId").toString());
  loaded(work, "work");
  CHECK(result(session.removeContainer(2), "rejected").value("code") == "container-in-use");
  result(work->close());
  CHECK(waitUntil([&] { return work->lifecycleState() == View::State::Closed; }));
  result(session.removeContainer(2));
  CHECK(waitUntil([&] { return !registry->find(2); }));
  CHECK(result(session.removeContainer(0), "rejected").value("code") == "not-found");
  // A tab asked for in a container that does not exist opens in none.
  View *stale = session.view(result(session.createView(QUrl(QStringLiteral("http://fake.test/stale")), false, {}, {}, 2))
                                 .value("tabId").toString());
  CHECK(stale && stale->userContextId() == 0);
  std::cout << "PASS container list sync, create, update, remove (in use refused), unknown container opens as none"
            << std::endl;

  // The host going away empties the list (a new session syncs it again).
  stale->load(QUrl(QStringLiteral("http://fake.test/exit")));
  CHECK(waitUntil([&] { return session.state() != GeckoSession::State::Ready; }));
  CHECK(!registry->loaded() && registry->containers().isEmpty());
  std::cout << "PASS the container list empties with the session" << std::endl;
}

// containers-changed as the IPC server checks it: only with containers-v1,
// exactly {containers}, each container as ContainerRegistry::parseList.
void checkContainersChangedEvent(const QString &base) {
  const QJsonObject good{{"userContextId", 3}, {"name", "x"}, {"color", "green"}, {"icon", "circle"}};
  QJsonObject badColor = good;
  badColor.insert("color", "#fff");
  const QList<QPair<QJsonObject, bool>> cases{
      {QJsonObject{{"containers", QJsonArray{good}}}, true},
      {QJsonObject{{"containers", QJsonArray{}}}, true},
      {QJsonObject{{"containers", QJsonArray{badColor}}}, false},
      {QJsonObject{{"containers", QJsonArray{good}}, {"extra", 1}}, false},
      {QJsonObject{}, false}};
  for (int i = 0; i <= cases.size(); ++i) {
    const bool negotiated = i < cases.size();
    IpcFixture f(base + QStringLiteral("/changed%1").arg(i));
    IpcClient client(f.server.socketPath());
    QJsonObject hello = f.hello();
    if (negotiated) hello.insert("features", QJsonArray{"containers-v1"});
    client.send(hello);
    const QJsonObject welcome = client.next();
    int received = 0;
    QObject::connect(&f.server, &GeckoIpcServer::messageReceived, [&](const QJsonObject &) { ++received; });
    QJsonObject event = negotiated ? cases.at(i).first : QJsonObject{{"containers", QJsonArray{good}}};
    event.insert("type", "containers-changed");
    event.insert("sessionId", welcome.value("sessionId"));
    event.insert("sequence", 1);
    client.send(event);
    if (negotiated && cases.at(i).second) CHECK(waitUntil([&] { return received == 1; }) && f.closedReason.isEmpty());
    else CHECK(f.closed("invalid containers-changed event") && received == 0);
  }
  std::cout << "PASS containers-changed validation" << std::endl;
}

// Browser shortcuts: the names both sides accept, the host keeping the keys
// of the set it was given (and only those) from its pages, the test-only key
// input only when asked for, and a malformed report ending the session.
void checkShortcuts(const Paths &paths) {
  for (const char *name : {"Ctrl+T", "Ctrl+Shift+Tab", "Alt+ArrowLeft", "F5", "Shift+F3", "Ctrl++", "Ctrl+=", "Ctrl+1",
                           "Alt+Shift+P", "Ctrl+PageDown", "Alt+Home", "F11", "Ctrl+Shift+T"})
    CHECK(GeckoIpcServer::isValidShortcut(QLatin1String(name)));
  // Plain or Shift-only keys, AltGr, editing and window-manager keys, other
  // spellings and orders, symbols with Shift, non-ASCII keys.
  for (const char *name : {"T", "Shift+T", "Ctrl+Alt+Q", "Ctrl+C", "Ctrl+V", "Ctrl+A", "Ctrl+Z", "Ctrl+Shift+Z",
                           "Ctrl+ArrowLeft", "Alt+F4", "Alt+Tab", "Shift+F10", "Ctrl+t", "Ctrl+Shift++", "Shift+Ctrl+T",
                           "Ctrl+", "", "Meta+T", "Ctrl+F25", "Ctrl+Tab+X", "Ctrl+Space+", "Ctrl+\xc3\x96"})
    CHECK(!GeckoIpcServer::isValidShortcut(QString::fromUtf8(name)));

  GeckoSession session;
  GeckoSession::Config config = sessionConfig(paths);
  config.testInput = true;
  QString error;
  CHECK(session.start(config, &error));
  CHECK(waitUntil([&] { return session.state() == GeckoSession::State::Ready; }));
  CHECK(launchReport(session).value("environment").toObject().value("DNG_TEST_INPUT") == "1");
  QStringList pressed;
  QObject::connect(&session, &GeckoSession::shortcutPressed, [&](const QString &tab, const QString &name, bool repeat) {
    pressed << tab + QLatin1Char(' ') + name + (repeat ? QStringLiteral(" repeat") : QString());
  });
  // Refused before anything is sent: one invalid name spoils the set.
  int sent = 0;
  QObject::connect(&session, &GeckoSession::requestSent, [&] { ++sent; });
  CHECK(result(session.setShortcuts({QStringLiteral("Ctrl+T"), QStringLiteral("Ctrl+C")}), "rejected").value("code") ==
        "invalid-shortcuts");
  CHECK(sent == 0);
  result(session.setShortcuts({QStringLiteral("Ctrl+T"), QStringLiteral("Ctrl+Shift+Tab"), QStringLiteral("Alt+ArrowLeft")}));
  View *page = session.view(session.activeTabId());
  result(page->load(QUrl(QStringLiteral("http://fake.test/keys"))));
  loaded(page, "/keys");
  const auto type = [&](const QString &key, const QStringList &modifiers) {
    return session.submit(QStringLiteral("test_key"), {{QStringLiteral("tabId"), page->tabId()}, {QStringLiteral("key"), key},
                                                     {QStringLiteral("code"), QString()},
                                                     {QStringLiteral("modifiers"), QJsonArray::fromStringList(modifiers)}});
  };
  result(type(QStringLiteral("t"), {QStringLiteral("Control")}));
  result(type(QStringLiteral("Tab"), {QStringLiteral("Control"), QStringLiteral("Shift")}));
  result(type(QStringLiteral("c"), {QStringLiteral("Control")}));
  result(type(QStringLiteral("a"), {}));
  CHECK(waitUntil([&] { return page->title() == QStringLiteral("keys:Ctrl+C,A"); }));
  CHECK(pressed == QStringList({page->tabId() + QStringLiteral(" Ctrl+T"), page->tabId() + QStringLiteral(" Ctrl+Shift+Tab")}));
  // A new set replaces the old one.
  result(session.setShortcuts({QStringLiteral("Alt+ArrowLeft")}));
  result(type(QStringLiteral("t"), {QStringLiteral("Control")}));
  result(type(QStringLiteral("ArrowLeft"), {QStringLiteral("Alt")}));
  CHECK(waitUntil([&] { return page->title() == QStringLiteral("keys:Ctrl+C,A,Ctrl+T"); }));
  CHECK(pressed.size() == 3 && pressed.last() == page->tabId() + QStringLiteral(" Alt+ArrowLeft"));
  // A report that is no browser shortcut ends the session.
  bool lost = false;
  QObject::connect(&session, &GeckoSession::disconnected, [&](const QString &why) {
    lost = why.contains(QStringLiteral("invalid shortcut event"));
  });
  page->load(QUrl(QStringLiteral("http://fake.test/bad-shortcut")));
  CHECK(waitUntil([&] { return lost && session.state() == GeckoSession::State::Disconnected; }));
  CHECK(pressed.size() == 3);
  session.stopHost(1000);

  // Without testInput, the host has no key input at all.
  startReady(session, paths);
  CHECK(!launchReport(session).value("environment").toObject().contains("DNG_TEST_INPUT"));
  page = session.view(session.activeTabId());
  CHECK(result(type(QStringLiteral("a"), {}), "rejected").value("code") == "unknown-command");
  result(session.shutdown(true, session.documentSnapshot()));
  session.stopHost(3000);
  std::cout << "PASS shortcuts kept from the page and reported; key input for tests only" << std::endl;
}

// A profile kept across launches: created private, reused, never deleted;
// DaliNira's user.js only; not started while another Gecko holds it.
// M3-B8 Phase 1c: tab-move-v1. A tab changes windows only through a move
// DaliNira asked for (expectMove), reported once, before the request's reply,
// from the tab's own window to another open one. Anything else ends the session.
void checkTabMoveProtocol(const QString &base) {
  int n = 0;
  const auto dir = [&] { return base + QStringLiteral("/m%1").arg(++n); };
  const QString t1 = QStringLiteral("tab-") + QString(32, QLatin1Char('1'));
  const QString t2 = QStringLiteral("tab-") + QString(32, QLatin1Char('2'));
  const auto tagged = [](const QString &windowId, const QString &tag) {
    return QJsonObject{{"type", "window-tagged"}, {"windowId", windowId}, {"tag", tag}};
  };
  const auto moved = [](const QString &tab, const QString &from, const QString &to, const QString &document = QStringLiteral("42")) {
    return QJsonObject{{"type", "tab-moved"}, {"tabId", tab}, {"documentId", document}, {"fromWindowId", from}, {"windowId", to}};
  };
  const auto reply = [](const QString &requestId, const QString &tab) {
    return QJsonObject{{"type", "ack"}, {"command", "move_tab"}, {"requestId", requestId}, {"tabId", tab}};
  };
  // Not negotiated: without multi-window-v1, without the embedder's opt-in, or without the host's feature.
  {
    WindowHost h(dir(), false, false, true);
    CHECK(!h.f.server.supportsTabMove() && !h.welcome.value("features").toArray().contains(QStringLiteral("tab-move-v1")));
  }
  {
    WindowHost h(dir(), true, true, false);
    CHECK(h.f.server.supportsMultiWindow() && !h.f.server.supportsTabMove());
    CHECK(h.accepted(tabCreated(t1, h.primary())) && h.accepted(tagged(h.primary(), h.f.server.windowTag())));
    const GeckoIpcServer::WindowIdentity second = h.f.server.issueWindow();
    CHECK(h.accepted(tagged(second.windowId, second.tag)));
    h.f.server.expectMove(QStringLiteral("g1_m_1"), t1, second.windowId);  // ignored: no feature
    CHECK(h.ended(moved(t1, h.primary(), second.windowId)));
  }
  // Negotiated: a requested move is reported once; the tab is in the new window.
  struct Moving {
    std::unique_ptr<WindowHost> h;
    GeckoIpcServer::WindowIdentity second;
  };
  const auto prepare = [&] {
    Moving m{std::make_unique<WindowHost>(dir(), true, true, true), {}};
    WindowHost &h = *m.h;
    CHECK(h.f.server.supportsTabMove() && h.welcome.value("features").toArray().contains(QStringLiteral("tab-move-v1")));
    CHECK(h.accepted(tabCreated(t1, h.primary())) && h.accepted(tagged(h.primary(), h.f.server.windowTag())));
    m.second = h.f.server.issueWindow();
    CHECK(h.accepted(tagged(m.second.windowId, m.second.tag)) && h.accepted(tabCreated(t2, m.second.windowId)));
    return m;
  };
  {
    Moving m = prepare();
    WindowHost &h = *m.h;
    h.f.server.expectMove(QStringLiteral("g1_m_1"), t1, m.second.windowId);
    CHECK(h.accepted(moved(t1, h.primary(), m.second.windowId)) && h.f.server.windowOfTab(t1) == m.second.windowId);
    CHECK(h.accepted({{"type", "active-tab-changed"}, {"tabId", t1}, {"windowId", m.second.windowId}}));
    CHECK(h.accepted(reply(QStringLiteral("g1_m_1"), t1)));
    // Back again, as a second request; the first window, empty now, may close.
    h.f.server.expectMove(QStringLiteral("g1_m_2"), t1, h.primary());
    CHECK(h.accepted(moved(t1, m.second.windowId, h.primary())) && h.f.server.windowOfTab(t1) == h.primary());
    CHECK(h.accepted(reply(QStringLiteral("g1_m_2"), t1)));
    CHECK(h.accepted({{"type", "tab-closed"}, {"tabId", t2}}));
    CHECK(h.accepted({{"type", "window-closed"}, {"windowId", m.second.windowId}, {"reason", "closed"}}));
  }
  const auto violation = [&](const char *what, const std::function<QJsonObject(Moving &)> &act) {
    Moving m = prepare();
    const QJsonObject message = act(m);
    if (!m.h->ended(message)) std::cout << "not refused: " << what << std::endl;
    CHECK(!m.h->f.server.isAuthenticated());
  };
  violation("a move nobody asked for", [&](Moving &m) { return moved(t1, m.h->primary(), m.second.windowId); });
  violation("a move to another window than asked", [&](Moving &m) {
    const GeckoIpcServer::WindowIdentity third = m.h->f.server.issueWindow();
    CHECK(m.h->accepted(tagged(third.windowId, third.tag)));
    m.h->f.server.expectMove(QStringLiteral("g1_m_1"), t1, m.second.windowId);
    return moved(t1, m.h->primary(), third.windowId);
  });
  violation("a move of another tab than asked", [&](Moving &m) {
    m.h->f.server.expectMove(QStringLiteral("g1_m_1"), t1, m.h->primary());
    return moved(t2, m.second.windowId, m.h->primary());
  });
  violation("a move from a window the tab is not in", [&](Moving &m) {
    m.h->f.server.expectMove(QStringLiteral("g1_m_1"), t1, m.second.windowId);
    return moved(t1, m.second.windowId, m.second.windowId);
  });
  violation("a move from the wrong window", [&](Moving &m) {
    const GeckoIpcServer::WindowIdentity third = m.h->f.server.issueWindow();
    CHECK(m.h->accepted(tagged(third.windowId, third.tag)));
    m.h->f.server.expectMove(QStringLiteral("g1_m_1"), t1, m.second.windowId);
    return moved(t1, third.windowId, m.second.windowId);
  });
  violation("a move to a window not opened yet", [&](Moving &m) {
    const GeckoIpcServer::WindowIdentity pending = m.h->f.server.issueWindow();
    m.h->f.server.expectMove(QStringLiteral("g1_m_1"), t1, pending.windowId);
    return moved(t1, m.h->primary(), pending.windowId);
  });
  violation("a move to a closed window", [&](Moving &m) {
    CHECK(m.h->accepted({{"type", "tab-closed"}, {"tabId", t2}}));
    CHECK(m.h->accepted({{"type", "window-closed"}, {"windowId", m.second.windowId}, {"reason", "closed"}}));
    m.h->f.server.expectMove(QStringLiteral("g1_m_1"), t1, m.second.windowId);
    return moved(t1, m.h->primary(), m.second.windowId);
  });
  violation("a move reported twice", [&](Moving &m) {
    m.h->f.server.expectMove(QStringLiteral("g1_m_1"), t1, m.second.windowId);
    CHECK(m.h->accepted(moved(t1, m.h->primary(), m.second.windowId)));
    return moved(t1, m.second.windowId, m.h->primary());
  });
  violation("a move after its reply", [&](Moving &m) {
    m.h->f.server.expectMove(QStringLiteral("g1_m_1"), t1, m.second.windowId);
    CHECK(m.h->accepted(QJsonObject{{"type", "error"}, {"command", "move_tab"}, {"requestId", "g1_m_1"}, {"tabId", t1},
                                    {"code", "tab-busy"}}));
    return moved(t1, m.h->primary(), m.second.windowId);
  });
  violation("an unknown tab moved", [&](Moving &m) {
    const QString t3 = QStringLiteral("tab-") + QString(32, QLatin1Char('3'));
    m.h->f.server.expectMove(QStringLiteral("g1_m_1"), t3, m.second.windowId);
    return moved(t3, m.h->primary(), m.second.windowId);
  });
  violation("a malformed document", [&](Moving &m) {
    m.h->f.server.expectMove(QStringLiteral("g1_m_1"), t1, m.second.windowId);
    return moved(t1, m.h->primary(), m.second.windowId, QStringLiteral("../42"));
  });
  violation("an extra field", [&](Moving &m) {
    m.h->f.server.expectMove(QStringLiteral("g1_m_1"), t1, m.second.windowId);
    QJsonObject message = moved(t1, m.h->primary(), m.second.windowId);
    message.insert("url", "https://example.com/");
    return message;
  });
  violation("the moved tab selected in its old window", [&](Moving &m) {
    m.h->f.server.expectMove(QStringLiteral("g1_m_1"), t1, m.second.windowId);
    CHECK(m.h->accepted(moved(t1, m.h->primary(), m.second.windowId)));
    return QJsonObject{{"type", "active-tab-changed"}, {"tabId", t1}, {"windowId", m.h->primary()}};
  });
  std::cout << "PASS tab-move-v1: only a requested move, once, before its reply, from the tab's window to an open one" << std::endl;
}

// A host without multi-window-v1 (the fake host): one window, and every
// window request is refused before it is sent.
void checkMultiWindowUnavailable(const Paths &paths) {
  GeckoSession session;
  GeckoSession::Config config = sessionConfig(paths);
  config.multiWindow = true;
  QString error;
  CHECK(session.start(config, &error));
  CHECK(waitUntil([&] { return session.state() == GeckoSession::State::Ready; }));
  CHECK(!session.supportsMultiWindow() && session.primaryWindowId().isEmpty() && session.windowIds().isEmpty());
  QString windowId = QStringLiteral("unchanged");
  CHECK(result(session.createWindow(&windowId), "rejected").value("code") == QStringLiteral("multi-window-feature-required"));
  CHECK(windowId.isEmpty());
  CHECK(result(session.closeWindow(QStringLiteral("win-") + QString(32, QLatin1Char('a'))), "rejected").value("code") ==
        QStringLiteral("multi-window-feature-required"));
  CHECK(result(session.createView({}, false, QStringLiteral("win-") + QString(32, QLatin1Char('a'))), "rejected").value("code") ==
        QStringLiteral("multi-window-feature-required"));
  const QString tab = result(session.createView({}, false)).value("tabId").toString();
  CHECK(session.view(tab) && session.view(tab)->windowId().isEmpty());
  CHECK(!session.supportsTabMove());
  CHECK(result(session.view(tab)->moveToWindow(QStringLiteral("win-") + QString(32, QLatin1Char('a'))), "rejected").value("code") ==
        QStringLiteral("multi-window-feature-required"));
  result(session.shutdown());
  session.stopHost(5000);
  std::cout << "PASS without multi-window-v1: one window, window requests refused locally" << std::endl;
}

void checkUserJsPreferences(const QString &base) {
  const QString policy = base + QStringLiteral("/policies.json");
  // Baseline (no profile ini): emits update policy only.
  const QByteArray minimal = GeckoHostProcess::buildUserJs(policy);
  CHECK(minimal.contains("user_pref(\"browser.policies.alternatePath\""));
  CHECK(minimal.contains("user_pref(\"toolkit.policies.perUserDir\", false);"));
  CHECK(!minimal.contains("network.trr.mode"));

  // Full preference projection from browser-preferences.ini + Qt app settings.
  const QString iniPath = base + QStringLiteral("/browser-preferences.ini");
  const QString appIniPath = base + QStringLiteral("/app-settings.ini");
  {
    QSettings prefs(iniPath, QSettings::IniFormat);
    prefs.setValue(QStringLiteral("security/secureDnsMode"), QStringLiteral("secure"));
    prefs.setValue(QStringLiteral("security/secureDnsTemplate"), QStringLiteral("https://dns.quad9.net/dns-query"));
    prefs.setValue(QStringLiteral("content/javascriptEnabled"), false);
    prefs.setValue(QStringLiteral("content/jsOptimizationEnabled"), false);
    prefs.setValue(QStringLiteral("content/autoLoadImages"), false);
    prefs.setValue(QStringLiteral("content/popupsAllowed"), true);
    prefs.setValue(QStringLiteral("content/soundAllowed"), false);
    prefs.setValue(QStringLiteral("content/autoplayPolicy"), QStringLiteral("block_all"));
    prefs.setValue(QStringLiteral("content/protectedContentEnabled"), false);
    prefs.setValue(QStringLiteral("content/insecureContentPolicy"), QStringLiteral("allow"));
    prefs.setValue(QStringLiteral("content/siteDataPolicy"), QStringLiteral("delete_on_exit"));
    prefs.setValue(QStringLiteral("content/autoFullscreenAllowed"), true);
    prefs.sync();

    QSettings appPrefs(appIniPath, QSettings::IniFormat);
    appPrefs.setValue(QStringLiteral("spellcheck/enabled"), false);
    appPrefs.setValue(QStringLiteral("spellcheck/languages"),
                      QStringList{QStringLiteral("tr_TR"), QStringLiteral("bad;value\"")});
    appPrefs.setValue(QStringLiteral("language/preferredLanguages"),
                      QStringList{QStringLiteral("tr"), QStringLiteral("en-US"), QStringLiteral("x\";alert(1)")});
    appPrefs.sync();
  }

  const QSettings appPrefs(appIniPath, QSettings::IniFormat);
  const QByteArray projected = GeckoHostProcess::buildUserJs(policy, iniPath, &appPrefs, false);
  CHECK(projected.contains("user_pref(\"network.trr.mode\", 3);"));
  CHECK(projected.contains("user_pref(\"network.trr.uri\", \"https://dns.quad9.net/dns-query\");"));
  CHECK(projected.contains("user_pref(\"network.trr.custom_uri\", \"https://dns.quad9.net/dns-query\");"));
  CHECK(projected.contains("user_pref(\"javascript.enabled\", false);"));
  CHECK(projected.contains("user_pref(\"javascript.options.baselinejit\", false);"));
  CHECK(projected.contains("user_pref(\"javascript.options.ion\", false);"));
  CHECK(projected.contains("user_pref(\"permissions.default.image\", 2);"));
  CHECK(projected.contains("user_pref(\"dom.disable_open_during_load\", false);"));
  CHECK(projected.contains("user_pref(\"media.autoplay.default\", 5);"));
  CHECK(projected.contains("user_pref(\"media.eme.enabled\", false);"));
  CHECK(projected.contains("user_pref(\"media.gmp-widevinecdm.enabled\", false);"));
  CHECK(projected.contains("user_pref(\"security.mixed_content.block_active_content\", false);"));
  CHECK(projected.contains("user_pref(\"privacy.sanitize.sanitizeOnShutdown\", true);"));
  CHECK(projected.contains("user_pref(\"privacy.clearOnShutdown_v2.cookiesAndStorage\", true);"));
  CHECK(projected.contains("user_pref(\"full-screen-api.allow-trusted-requests-only\", false);"));
  CHECK(projected.contains("user_pref(\"layout.spellcheckDefault\", 0);"));
  CHECK(projected.contains("user_pref(\"spellchecker.dictionary\", \"tr_TR\");"));
  CHECK(projected.contains("user_pref(\"intl.accept_languages\", \"tr, en-US\");"));
  CHECK(!projected.contains("alert(1)") && !projected.contains("bad;value"));

  // livePreferencesFor() stays single-source-of-truth for live prefs and excludes restart-only JIT flags.
  const QJsonObject live = GeckoHostProcess::livePreferencesFor(iniPath, &appPrefs, false);
  CHECK(live.value(QStringLiteral("network.trr.mode")).toInt() == 3);
  CHECK(live.value(QStringLiteral("media.autoplay.default")).toInt() == 5);
  CHECK(live.value(QStringLiteral("javascript.enabled")).toBool(true) == false);
  CHECK(!live.contains(QStringLiteral("javascript.options.baselinejit")));
  CHECK(!live.contains(QStringLiteral("javascript.options.ion")));

  // Sound permission must remain distinct from autoplay policy.
  {
    QSettings prefs(iniPath, QSettings::IniFormat);
    prefs.setValue(QStringLiteral("content/soundAllowed"), false);
    prefs.setValue(QStringLiteral("content/autoplayPolicy"), QStringLiteral("allow"));
    prefs.sync();
  }
  const QJsonObject allowAutoplay = GeckoHostProcess::livePreferencesFor(iniPath, &appPrefs, false);
  CHECK(allowAutoplay.value(QStringLiteral("media.autoplay.default")).toInt() == 0);

  // Proxy configured: DoH must stay disabled (5) so DNS never bypasses proxy.
  const QByteArray proxied = GeckoHostProcess::buildUserJs(policy, iniPath, &appPrefs, true);
  CHECK(proxied.contains("user_pref(\"network.trr.mode\", 5);"));
  CHECK(!proxied.contains("network.trr.uri"));

  // Opt-in DRM default: unset content/protectedContentEnabled must project false.
  const QString freshIni = base + QStringLiteral("/drm-default.ini");
  {
    QSettings fresh(freshIni, QSettings::IniFormat);
    fresh.setValue(QStringLiteral("content/javascriptEnabled"), true);
    fresh.sync();
  }
  const QJsonObject defaultDrm = GeckoHostProcess::livePreferencesFor(freshIni, nullptr, false);
  CHECK(defaultDrm.value(QStringLiteral("media.eme.enabled")).toBool(true) == false);
  CHECK(defaultDrm.value(QStringLiteral("media.gmp-widevinecdm.enabled")).toBool(true) == false);
  // PDFs open in DaliNira by default; the Downloads switch turns the viewer off.
  CHECK(defaultDrm.value(QStringLiteral("pdfjs.disabled")).toBool(true) == false);
  CHECK(GeckoHostProcess::livePreferencesFor(base + QStringLiteral("/no-such.ini"), nullptr, false)
            .value(QStringLiteral("pdfjs.disabled")).toBool(true) == false);
  {
    QSettings pdfOff(freshIni, QSettings::IniFormat);
    pdfOff.setValue(QStringLiteral("downloads/openPdfInViewer"), false);
    pdfOff.sync();
  }
  CHECK(GeckoHostProcess::livePreferencesFor(freshIni, nullptr, false)
            .value(QStringLiteral("pdfjs.disabled")).toBool(false) == true);
  {
    QSettings pdfOn(freshIni, QSettings::IniFormat);
    pdfOn.remove(QStringLiteral("downloads/openPdfInViewer"));
    pdfOn.sync();
  }
  {
    QSettings enabledPrefs(freshIni, QSettings::IniFormat);
    enabledPrefs.setValue(QStringLiteral("content/protectedContentEnabled"), true);
    enabledPrefs.sync();
  }
  const QJsonObject optInDrm = GeckoHostProcess::livePreferencesFor(freshIni, nullptr, false);
  CHECK(optInDrm.value(QStringLiteral("media.eme.enabled")).toBool(false) == true);
  CHECK(optInDrm.value(QStringLiteral("media.gmp-widevinecdm.enabled")).toBool(false) == true);

  // Non-HTTPS or malformed DoH template is rejected back to mode 5.
  {
    QSettings prefs(iniPath, QSettings::IniFormat);
    prefs.setValue(QStringLiteral("security/secureDnsTemplate"), QStringLiteral("http://insecure.example/dns-query"));
    prefs.sync();
  }
  const QByteArray rejectedDoh = GeckoHostProcess::buildUserJs(policy, iniPath, &appPrefs, false);
  CHECK(rejectedDoh.contains("user_pref(\"network.trr.mode\", 5);"));
  CHECK(!rejectedDoh.contains("insecure.example"));

  // Enhanced Tracking Protection (Standard / Strict / Custom) + HTTPS-Only + GPC projection.
  {
    QSettings prefs(iniPath, QSettings::IniFormat);
    prefs.setValue(QStringLiteral("privacy/etpMode"), QStringLiteral("standard"));
    prefs.setValue(QStringLiteral("privacy/httpsOnlyMode"), QStringLiteral("pbm_only"));
    prefs.setValue(QStringLiteral("privacy/globalPrivacyControl"), true);
    prefs.sync();
  }
  const QJsonObject etpStd = GeckoHostProcess::livePreferencesFor(iniPath, &appPrefs, false);
  CHECK(etpStd.value(QStringLiteral("browser.contentblocking.category")).toString() == QLatin1String("standard"));
  CHECK(etpStd.value(QStringLiteral("privacy.trackingprotection.enabled")).toBool(true) == false);
  CHECK(etpStd.value(QStringLiteral("privacy.trackingprotection.pbmode.enabled")).toBool(false) == true);
  CHECK(etpStd.value(QStringLiteral("privacy.trackingprotection.cryptomining.enabled")).toBool(false) == true);
  CHECK(etpStd.value(QStringLiteral("privacy.trackingprotection.fingerprinting.enabled")).toBool(false) == true);
  CHECK(etpStd.value(QStringLiteral("privacy.bounceTrackingProtection.mode")).toInt() == 3);
  CHECK(etpStd.value(QStringLiteral("dom.security.https_only_mode")).toBool(true) == false);
  CHECK(etpStd.value(QStringLiteral("dom.security.https_only_mode_pbm")).toBool(false) == true);
  CHECK(etpStd.value(QStringLiteral("privacy.globalprivacycontrol.enabled")).toBool(false) == true);
  CHECK(etpStd.value(QStringLiteral("layout.css.font-visibility.standard")).toInt() == 2);
  CHECK(etpStd.value(QStringLiteral("layout.css.font-visibility.private")).toInt() == 1);
  CHECK(etpStd.value(QStringLiteral("webgl.enable-debug-renderer-info")).toBool(false) == true);
  CHECK(etpStd.value(QStringLiteral("privacy.baselineFingerprintingProtection")).toBool(false) == true);
  CHECK(etpStd.value(QStringLiteral("privacy.resistFingerprinting")).toBool(true) == false);
  CHECK(etpStd.value(QStringLiteral("privacy.resistFingerprinting.letterboxing")).toBool(true) == false);

  {
    QSettings prefs(iniPath, QSettings::IniFormat);
    prefs.setValue(QStringLiteral("privacy/etpMode"), QStringLiteral("strict"));
    prefs.setValue(QStringLiteral("privacy/httpsOnlyMode"), QStringLiteral("all"));
    prefs.setValue(QStringLiteral("privacy/globalPrivacyControl"), false);
    prefs.sync();
  }
  const QJsonObject etpStrict = GeckoHostProcess::livePreferencesFor(iniPath, &appPrefs, false);
  CHECK(etpStrict.value(QStringLiteral("browser.contentblocking.category")).toString() == QLatin1String("strict"));
  CHECK(etpStrict.value(QStringLiteral("privacy.trackingprotection.enabled")).toBool(false) == true);
  CHECK(etpStrict.value(QStringLiteral("privacy.trackingprotection.socialtracking.enabled")).toBool(false) == true);
  CHECK(etpStrict.value(QStringLiteral("privacy.trackingprotection.emailtracking.enabled")).toBool(false) == true);
  CHECK(etpStrict.value(QStringLiteral("privacy.annotate_channels.strict_list.enabled")).toBool(false) == true);
  CHECK(etpStrict.value(QStringLiteral("privacy.query_stripping.enabled")).toBool(false) == true);
  CHECK(etpStrict.value(QStringLiteral("privacy.bounceTrackingProtection.mode")).toInt() == 1);
  CHECK(etpStrict.value(QStringLiteral("network.http.referer.disallowCrossSiteRelaxingDefault")).toBool(false) == true);
  CHECK(etpStrict.value(QStringLiteral("dom.security.https_only_mode")).toBool(false) == true);
  CHECK(etpStrict.value(QStringLiteral("dom.security.https_only_mode_pbm")).toBool(false) == true);
  CHECK(etpStrict.value(QStringLiteral("privacy.globalprivacycontrol.enabled")).toBool(true) == false);
  CHECK(etpStrict.value(QStringLiteral("layout.css.font-visibility.standard")).toInt() == 1);
  CHECK(etpStrict.value(QStringLiteral("webgl.enable-debug-renderer-info")).toBool(false) == true);
  CHECK(etpStrict.value(QStringLiteral("privacy.resistFingerprinting")).toBool(true) == false);
  const QByteArray strictUserJs = GeckoHostProcess::buildUserJs(policy, iniPath, &appPrefs, false);
  CHECK(strictUserJs.contains("user_pref(\"browser.contentblocking.category\", \"strict\");"));
  CHECK(strictUserJs.contains("user_pref(\"privacy.bounceTrackingProtection.mode\", 1);"));
  CHECK(strictUserJs.contains("user_pref(\"dom.security.https_only_mode\", true);"));
  CHECK(strictUserJs.contains("user_pref(\"layout.css.font-visibility.standard\", 1);"));
  CHECK(strictUserJs.contains("user_pref(\"webgl.enable-debug-renderer-info\", true);"));

  {
    QSettings prefs(iniPath, QSettings::IniFormat);
    prefs.setValue(QStringLiteral("privacy/etpMode"), QStringLiteral("custom"));
    prefs.setValue(QStringLiteral("privacy/etpCustomTrackers"), QStringLiteral("off"));
    prefs.setValue(QStringLiteral("privacy/etpCustomCryptominers"), false);
    prefs.setValue(QStringLiteral("privacy/etpCustomKnownFingerprinters"), true);
    prefs.setValue(QStringLiteral("privacy/etpCustomSuspectedFingerprinters"), QStringLiteral("off"));
    prefs.setValue(QStringLiteral("privacy/resistFingerprinting"), true);
    prefs.sync();
  }
  const QJsonObject etpCustom = GeckoHostProcess::livePreferencesFor(iniPath, &appPrefs, false);
  CHECK(etpCustom.value(QStringLiteral("browser.contentblocking.category")).toString() == QLatin1String("custom"));
  CHECK(etpCustom.value(QStringLiteral("privacy.trackingprotection.enabled")).toBool(true) == false);
  CHECK(etpCustom.value(QStringLiteral("privacy.trackingprotection.pbmode.enabled")).toBool(true) == false);
  CHECK(etpCustom.value(QStringLiteral("privacy.trackingprotection.cryptomining.enabled")).toBool(true) == false);
  CHECK(etpCustom.value(QStringLiteral("privacy.trackingprotection.fingerprinting.enabled")).toBool(false) == true);
  CHECK(etpCustom.value(QStringLiteral("privacy.fingerprintingProtection.pbmode")).toBool(true) == false);
  CHECK(etpCustom.value(QStringLiteral("privacy.resistFingerprinting")).toBool(false) == true);
  CHECK(etpCustom.value(QStringLiteral("privacy.resistFingerprinting.letterboxing")).toBool(false) == true);
  CHECK(etpCustom.value(QStringLiteral("layout.css.font-visibility.standard")).toInt() == 1);
  CHECK(etpCustom.value(QStringLiteral("webgl.enable-debug-renderer-info")).toBool(false) == true);

  std::cout << "PASS Gecko user.js preference projection & proxy/DoH/ETP validation" << std::endl;
}

// A host busy for longer than a request's usual deadline still quits once it
// gets to the shutdown command. Its late answer must count: taken for an
// unexpected loss, DaliNira would cut the display of the exiting host, which
// then crashes.
void checkLateShutdown(const Paths &paths) {
  GeckoSession session;
  int lost = 0;
  QObject::connect(&session, &GeckoSession::disconnected, [&lost] { ++lost; });
  startReady(session, paths);
  View *view = session.view(result(session.createView(QUrl(QStringLiteral("http://fake.test/late-shutdown"))))
                                .value("tabId").toString());
  CHECK(view && waitUntil([&] { return view->url().path() == QLatin1String("/late-shutdown") && !view->isLoading(); }));
  QElapsedTimer timer;
  timer.start();
  result(session.shutdown(true, session.documentSnapshot()));
  CHECK(timer.elapsed() > 5000);  // else nothing was late
  CHECK(waitUntil([&] { return !session.hostIsRunning(); }));
  CHECK(lost == 0);
  session.stopHost(3000);
  std::cout << "PASS a shutdown answered late is still an orderly shutdown" << std::endl;
}

void checkPersistentProfile(const QString &base, const Paths &paths) {
  const QString profile = base + QStringLiteral("/kept-profile");
  const QString log = base + QStringLiteral("/host.log");
  GeckoSession::Config config = sessionConfig(paths);
  config.profileDirectory = profile;
  config.logFile = log;
  QString error;
  {
    GeckoSession session;
    if (!session.start(config, &error)) std::cout << error.toStdString() << std::endl;
    CHECK(waitUntil([&] { return session.state() == GeckoSession::State::Ready; }));
    CHECK(modeOf(profile) == 0700 && modeOf(log) == 0600 && modeOf(profile + QStringLiteral("/user.js")) == 0600);
    QFile userJs(profile + QStringLiteral("/user.js"));
    CHECK(userJs.open(QIODevice::ReadOnly));
    const QByteArray content = userJs.readAll();
    CHECK(content.startsWith(GeckoHostProcess::kUserJsMarker) && content.contains("browser.policies.alternatePath"));
    QFile report(profile + QStringLiteral("/fake-host-report.json"));
    CHECK(waitUntil([&] { return report.exists(); }) && report.open(QIODevice::ReadOnly));
    CHECK(QJsonDocument::fromJson(report.readAll()).object().value("arguments").toArray().contains(profile));
    const QString run = session.runDirectory();
    CHECK(QFileInfo(run).isDir() && !run.startsWith(profile));
    // A new kept profile: uBO's one-launch defaults manifest in the run home.
    CHECK(QFileInfo(run + QStringLiteral("/home/.mozilla/managed-storage/uBlock0@raymondhill.net.json")).isFile());
    CHECK(QFileInfo(profile + QLatin1Char('/') + QLatin1String(GeckoHostProcess::kUboDefaultsMarker)).isFile());
    result(session.shutdown());
    session.stopHost(3000);
    CHECK(!QFileInfo::exists(run) && QFileInfo(profile + QStringLiteral("/user.js")).isFile());
    CHECK(QDir(paths.runtimeRoot).entryList(QDir::NoDotAndDotDot | QDir::AllEntries).isEmpty());
  }
  // Reused at the next launch: nothing of it is removed.
  CHECK(writeFile(profile + QStringLiteral("/kept.txt"), "user data", kFileMode));
  {
    GeckoSession session;
    CHECK(session.start(config, &error));
    CHECK(waitUntil([&] { return session.state() == GeckoSession::State::Ready; }));
    // Decided at the first launch: no manifest again.
    CHECK(!QFileInfo::exists(session.runDirectory() + QStringLiteral("/home/.mozilla")));
    result(session.shutdown());
    session.stopHost(3000);
  }
  CHECK(QFileInfo(profile + QStringLiteral("/kept.txt")).isFile());

  // A user.js DaliNira did not write stays as it is; the launch is refused.
  QFile ours(profile + QStringLiteral("/user.js"));
  CHECK(ours.open(QIODevice::ReadOnly));
  const QByteArray oursContent = ours.readAll();
  ours.close();
  const QByteArray foreign = "user_pref(\"someone.else\", true);\n";
  CHECK(writeFile(profile + QStringLiteral("/user.js"), foreign, QFile::ReadOwner | QFile::WriteOwner));
  {
    GeckoSession session;
    CHECK(!session.start(config, &error) && error.contains(QStringLiteral("not written by DaliNira")));
    QFile kept(profile + QStringLiteral("/user.js"));
    CHECK(kept.open(QIODevice::ReadOnly) && kept.readAll() == foreign);
  }
  CHECK(writeFile(profile + QStringLiteral("/user.js"), oursContent, QFile::ReadOwner | QFile::WriteOwner));

  // A profile another Gecko holds (its lock on .parentlock) is not started.
  {
    QProcess holder;
    holder.setProgram(QCoreApplication::applicationFilePath());
    holder.setArguments({QStringLiteral("--hold-lock"), profile + QStringLiteral("/.parentlock")});
    holder.start();
    CHECK(holder.waitForStarted(5000) && holder.waitForReadyRead(5000) && holder.readLine().trimmed() == "locked");
    GeckoSession session;
    CHECK(!session.start(config, &error) && error.contains(QStringLiteral("in use")));
    holder.kill();
    holder.waitForFinished(5000);
  }
  // A profile others could read is refused.
  CHECK(::chmod(QFile::encodeName(profile).constData(), 0755) == 0);
  {
    GeckoSession session;
    CHECK(!session.start(config, &error) && error.contains(QStringLiteral("not a private directory")));
  }
  CHECK(::chmod(QFile::encodeName(profile).constData(), 0700) == 0);
  CHECK(QDir(paths.runtimeRoot).entryList(QDir::NoDotAndDotDot | QDir::AllEntries).isEmpty());
  std::cout << "PASS persistent profile" << std::endl;
}

// The host never outlives its parent: a helper process starts a session and
// is killed.
void checkOrphanPrevention(const QString &base, const Paths &paths) {
  const QString report = base + QStringLiteral("/orphan.txt");
  QProcess parent;
  parent.setProgram(QCoreApplication::applicationFilePath());
  parent.setArguments({QStringLiteral("--orphan-parent"), paths.gre, paths.runtimeRoot, paths.ipcRoot, report});
  parent.setProcessChannelMode(QProcess::ForwardedChannels);
  parent.start();
  CHECK(parent.waitForStarted(5000));
  CHECK(waitUntil([&] { return QFileInfo(report).size() > 0; }, 15000));
  QFile file(report);
  CHECK(file.open(QIODevice::ReadOnly));
  QList<qint64> tree;
  for (const QByteArray &pid : file.readAll().trimmed().split(' ')) tree.append(pid.toLongLong());
  CHECK(tree.size() >= 2);
  for (const qint64 pid : tree) CHECK(alive(pid));
  CHECK(::kill(static_cast<pid_t>(parent.processId()), SIGKILL) == 0);
  CHECK(parent.waitForFinished(5000));
  for (const qint64 pid : tree) CHECK(waitUntil([&] { return !alive(pid); }));
  std::cout << "PASS host and content die with a killed parent" << std::endl;
}

void checkPrivacyDataProtocol(const QString &base) {
  const QString tabId = QStringLiteral("tab-") + QString(32, QLatin1Char('a'));
  const auto validEvent = [&](const QString &session, qint64 seq) {
    return QJsonObject{{"type", "tracker-blocked"}, {"tabId", tabId}, {"site", "example.com"},
                       {"category", "trackers"}, {"count", 2}, {"sessionId", session}, {"sequence", seq}};
  };

  // Without privacy-data-v1 negotiation, tracker-blocked MUST terminate the session.
  {
    IpcFixture f(base + QStringLiteral("/no-feature"));
    f.server.setNetworkFilterEnabled(true);
    IpcClient client(f.server.socketPath());
    QJsonObject hello = f.hello();
    hello.insert("features", QJsonArray{"privacy-controls-v1"});
    client.send(hello);
    const QJsonObject welcome = client.next();
    CHECK(f.server.supportsPrivacyControls() && !f.server.supportsPrivacyData());
    CHECK(!welcome.value("features").toArray().contains(QStringLiteral("privacy-data-v1")));
    client.send(validEvent(welcome.value("sessionId").toString(), 1));
    CHECK(f.closed("invalid tracker-blocked event"));
  }

  // With privacy-data-v1 negotiated, valid tracker-blocked passes; malformed events end the session.
  {
    IpcFixture f(base + QStringLiteral("/valid"));
    f.server.setNetworkFilterEnabled(true);
    IpcClient client(f.server.socketPath());
    QJsonObject hello = f.hello();
    hello.insert("features", QJsonArray{"privacy-controls-v1", "privacy-data-v1"});
    client.send(hello);
    const QJsonObject welcome = client.next();
    CHECK(f.server.supportsPrivacyData());
    CHECK(welcome.value("features").toArray().contains(QStringLiteral("privacy-data-v1")));
    int received = 0;
    QObject::connect(&f.server, &GeckoIpcServer::messageReceived, [&](const QJsonObject &m) {
      if (m.value("type") == QLatin1String("tracker-blocked")) ++received;
    });
    client.send(validEvent(welcome.value("sessionId").toString(), 1));
    CHECK(waitUntil([&] { return received == 1; }) && f.closedReason.isEmpty());
  }

  const auto expectInvalid = [&](const char *name, const std::function<void(QJsonObject &)> &mutate) {
    IpcFixture f(base + QStringLiteral("/bad-") + QString::fromLatin1(name));
    f.server.setNetworkFilterEnabled(true);
    IpcClient client(f.server.socketPath());
    QJsonObject hello = f.hello();
    hello.insert("features", QJsonArray{"privacy-controls-v1", "privacy-data-v1"});
    client.send(hello);
    const QJsonObject welcome = client.next();
    QJsonObject ev = validEvent(welcome.value("sessionId").toString(), 1);
    mutate(ev);
    client.send(ev);
    CHECK(f.closed("invalid tracker-blocked event"));
  };
  expectInvalid("category", [](QJsonObject &e) { e.insert("category", "ublock"); });
  expectInvalid("count-zero", [](QJsonObject &e) { e.insert("count", 0); });
  expectInvalid("count-huge", [](QJsonObject &e) { e.insert("count", 1001); });
  expectInvalid("full-url", [](QJsonObject &e) { e.insert("site", "https://example.com/secret"); });
  expectInvalid("extra-key", [](QJsonObject &e) { e.insert("extra", true); });
  std::cout << "PASS privacy-data-v1 IPC schema & strict validation" << std::endl;
}

// Isolated headless smoke test against the real validated Gecko 153.7.0 runtime
// in a 100% temporary profile (never touches any real user profile).
int runRealGeckoPrivacySmoke(const QString &base) {
  QStringList problems;
  const GeckoRuntimePaths devPaths = GeckoRuntime::developmentPaths();
  if (!GeckoRuntime::validate(devPaths, &problems).isValid()) {
    std::cout << "SKIP real Gecko privacy smoke: " << problems.join(QStringLiteral("; ")).toStdString() << std::endl;
    return 2;
  }
  GeckoSession session;
  GeckoSession::Config cfg;
  cfg.runtime = devPaths;
  cfg.runtimeRoot = makePrivateDirectory(base + QStringLiteral("/rt"));
  cfg.ipcRoot = makePrivateDirectory(base + QStringLiteral("/ipc"));
  cfg.profileDirectory = makePrivateDirectory(base + QStringLiteral("/prof"));
  cfg.logFile = base + QStringLiteral("/gecko-host.log");
  cfg.display = GeckoHostProcess::Display::Headless;
  cfg.networkFilter = true;
  cfg.multiWindow = true;
  QString error;
  if (!session.start(cfg, &error)) {
    std::cout << "[FAIL] real Gecko start: " << error.toStdString() << std::endl;
    return 1;
  }
  CHECK(waitUntil([&] { return session.state() == GeckoSession::State::Ready; }, 30000));
  CHECK(waitUntil([&] {
    return !session.views().isEmpty() && !session.views().first()->documentId().isEmpty();
  }, 15000));
  CHECK(session.supportsPrivacyControls() && session.supportsPrivacySiteOverrides() && session.supportsPrivacyData());

  // 1. Real QuotaManager + Cookies + cache2 measurement
  const QJsonObject usageReply = result(session.submit(QStringLiteral("get_site_data_usage"), {}, 20000));
  const QJsonObject usage = usageReply.value(QStringLiteral("data")).toObject();
  CHECK(usage.contains(QStringLiteral("totalSiteBytes")) && usage.contains(QStringLiteral("totalCookies")) &&
        usage.contains(QStringLiteral("cacheAvailable")) && usage.value(QStringLiteral("sites")).isArray());
  std::cout << "INFO real Gecko usage: quotaAvailable=" << usage.value("quotaAvailable").toBool()
            << " cacheAvailable=" << usage.value("cacheAvailable").toBool()
            << " cacheBytes=" << usage.value("cacheBytes").toInteger()
            << " totalSiteBytes=" << usage.value("totalSiteBytes").toInteger()
            << " totalCookies=" << usage.value("totalCookies").toInt() << std::endl;

  // 2. Real profile-wide clearing (time-range + all) via Services.clearData
  const QJsonObject clearRange = result(session.submit(
      QStringLiteral("clear_browsing_data"),
      {{"cookies", true}, {"siteData", true}, {"cache", true}, {"timeRange", "hour"}}, 30000));
  CHECK(clearRange.value(QStringLiteral("data")).toObject().value(QStringLiteral("cleared")).toBool());
  CHECK(clearRange.value(QStringLiteral("data")).toObject().value(QStringLiteral("failedFlags")).toInt(-1) == 0);
  CHECK(clearRange.value(QStringLiteral("data")).toObject().value(QStringLiteral("cacheClearedAll")).toBool());

  const QJsonObject clearAll = result(session.submit(
      QStringLiteral("clear_browsing_data"),
      {{"cookies", true}, {"siteData", false}, {"cache", true}, {"timeRange", "all"}}, 30000));
  CHECK(clearAll.value(QStringLiteral("data")).toObject().value(QStringLiteral("cleared")).toBool());
  CHECK(clearAll.value(QStringLiteral("data")).toObject().value(QStringLiteral("failedFlags")).toInt(-1) == 0);

  // 3. Real site-scoped clearing via Services.clearData.deleteDataFromSite
  const QJsonObject clearSite = result(session.submit(
      QStringLiteral("clear_site_data"),
      {{"site", "example.com"}, {"cookies", true}, {"siteData", true}, {"cache", false}}, 15000));
  CHECK(clearSite.value(QStringLiteral("data")).toObject().value(QStringLiteral("cleared")).toBool());
  CHECK(clearSite.value(QStringLiteral("data")).toObject().value(QStringLiteral("site")).toString() ==
        QLatin1String("example.com"));

  // 4. Invalid arguments rejected cleanly by the real host without crashing the session
  const QJsonObject badClear = result(
      session.submit(QStringLiteral("clear_browsing_data"),
                     {{"cookies", false}, {"siteData", false}, {"cache", false}, {"timeRange", "all"}}, 5000),
      QStringLiteral("rejected"));
  CHECK(badClear.value(QStringLiteral("code")).toString() == QLatin1String("invalid-argument"));

  // 5. Real Gecko 153.7.0 acceptance of tiered anti-fingerprinting overrides & live preferences
  const QJsonObject fpStdReply = result(session.submit(
      QStringLiteral("set_privacy_policy"),
      {{"fingerprinting", true}, {"exemptSites", QJsonArray{QStringLiteral("trusted.example.com")}},
       {"strictSites", QJsonArray{}}, {"cookieBlockSites", QJsonArray{}}, {"cookieAllowSites", QJsonArray{}},
       {"scriptBlockSites", QJsonArray{}}, {"scriptAllowSites", QJsonArray{}}, {"cookieDefaultSites", QJsonArray{}},
       {"trackingAllowSites", QJsonArray{}}, {"httpsExemptSites", QJsonArray{}}, {"fpProfile", "standard"},
       {"hideCookieNotices", true}, {"cookieNoticeExemptSites", QJsonArray{}}},
      10000));
  CHECK(fpStdReply.value(QStringLiteral("data")).toObject().value(QStringLiteral("fpProfile")).toString() ==
        QLatin1String("standard"));

  const QJsonObject fpStrictReply = result(session.submit(
      QStringLiteral("set_privacy_policy"),
      {{"fingerprinting", true}, {"exemptSites", QJsonArray{QStringLiteral("trusted.example.com")}},
       {"strictSites", QJsonArray{}}, {"cookieBlockSites", QJsonArray{}}, {"cookieAllowSites", QJsonArray{}},
       {"scriptBlockSites", QJsonArray{}}, {"scriptAllowSites", QJsonArray{}}, {"cookieDefaultSites", QJsonArray{}},
       {"trackingAllowSites", QJsonArray{}}, {"httpsExemptSites", QJsonArray{}}, {"fpProfile", "strict"},
       {"hideCookieNotices", true}, {"cookieNoticeExemptSites", QJsonArray{}}},
      10000));
  CHECK(fpStrictReply.value(QStringLiteral("data")).toObject().value(QStringLiteral("fpProfile")).toString() ==
        QLatin1String("strict"));

  const QJsonObject liveFpPrefs = result(session.submit(
      QStringLiteral("set_preferences"),
      {{"prefs", QJsonObject{
           {"layout.css.font-visibility.standard", 1},
           {"layout.css.font-visibility.private", 1},
           {"layout.css.font-visibility.trackingprotection", 1},
           {"webgl.enable-debug-renderer-info", false},
           {"privacy.baselineFingerprintingProtection", true},
           {"privacy.resistFingerprinting", false},
           {"privacy.resistFingerprinting.letterboxing", false},
       }}},
      10000));
  CHECK(liveFpPrefs.value(QStringLiteral("data")).toObject().value(QStringLiteral("applied")).toInt() == 7);

  result(session.shutdown(true, session.documentSnapshot()));
  const QJsonObject stopInfo = session.stopHost(10000);
  CHECK(stopInfo.value(QStringLiteral("leftoversKilled")).toArray().isEmpty());
  std::cout << "PASS real Gecko 153.7.0 headless privacy-data-v1 + anti-fingerprinting verification" << std::endl;
  return 0;
}

int orphanParent(const QStringList &args) {
  GeckoSession session;
  Paths paths{args.at(0), args.at(1), args.at(2)};
  startReady(session, paths);
  QStringList tree{QString::number(session.hostPid())};
  for (const auto &process : session.hostProcesses()) tree.append(QString::number(process.pid));
  QFile file(args.at(3));
  CHECK(file.open(QIODevice::WriteOnly));
  file.write(tree.join(QLatin1Char(' ')).toLatin1());
  file.close();
  for (;;) QThread::sleep(1);  // until killed
}

}  // namespace

// Bundled standard fonts: the decision, the fontconfig file and the host
// environment. Temp directories only; no host is launched.
// uBlock Origin's first-run filter lists: the pure list and the one-time
// managed-storage manifest.
void checkUboDefaults(const QString &base) {
  using Host = GeckoHostProcess;
  const QStringList uboOwn{QStringLiteral("user-filters"), QStringLiteral("ublock-filters"),
                           QStringLiteral("ublock-badware"), QStringLiteral("ublock-privacy"),
                           QStringLiteral("ublock-unbreak"), QStringLiteral("ublock-quick-fixes"),
                           QStringLiteral("easylist"), QStringLiteral("easyprivacy"),
                           QStringLiteral("urlhaus-1"), QStringLiteral("plowe-0")};
  const QStringList added{QStringLiteral("adguard-spyware-url"), QStringLiteral("fanboy-cookiemonster"),
                          QStringLiteral("ublock-cookies-easylist"), QStringLiteral("fanboy-social"),
                          QStringLiteral("easylist-annoyances"), QStringLiteral("easylist-chat"),
                          QStringLiteral("easylist-newsletters"), QStringLiteral("easylist-notifications"),
                          QStringLiteral("ublock-annoyances")};
  const auto noDuplicates = [](const QStringList &lists) {
    return QSet<QString>(lists.cbegin(), lists.cend()).size() == lists.size();
  };
  const auto regional = [&](const QStringList &lists) {
    QStringList rest = lists;
    for (const QString &key : uboOwn + added) rest.removeAll(key);
    return rest;
  };
  for (const QStringList &langs : {QStringList{QStringLiteral("tr")}, QStringList{QStringLiteral("tr-TR"), QStringLiteral("en")},
                                   QStringList{QStringLiteral("en-US")}, QStringList{QStringLiteral("fr")},
                                   QStringList{QStringLiteral("ar")}, QStringList{}, QStringList{QStringLiteral("C")}}) {
    const QStringList lists = Host::uboDefaultFilterLists(langs);
    CHECK(noDuplicates(lists));
    for (const QString &key : uboOwn + added) CHECK(lists.contains(key));
  }
  CHECK(regional(Host::uboDefaultFilterLists({QStringLiteral("tr")})) == QStringList{QStringLiteral("TUR-0")});
  CHECK(regional(Host::uboDefaultFilterLists({QStringLiteral("tr_TR"), QStringLiteral("de")})) ==
        QStringList{QStringLiteral("TUR-0")});
  CHECK(regional(Host::uboDefaultFilterLists({QStringLiteral("fr-FR")})) == QStringList{QStringLiteral("FRA-0")});
  CHECK(regional(Host::uboDefaultFilterLists({QStringLiteral("ar")})) ==
        (QStringList{QStringLiteral("ara-0"), QStringLiteral("FRA-0")}));
  CHECK(regional(Host::uboDefaultFilterLists({QStringLiteral("en-US")})).isEmpty());
  CHECK(regional(Host::uboDefaultFilterLists({})).isEmpty());

  const auto readJson = [](const QString &path) {
    QFile file(path);
    CHECK(file.open(QIODevice::ReadOnly));
    return QJsonDocument::fromJson(file.readAll()).object();
  };
  const QString manifestPath = QStringLiteral("/.mozilla/managed-storage/uBlock0@raymondhill.net.json");
  // A new profile: the manifest (private) and the marker.
  {
    const QString profile = makePrivateDirectory(base + QStringLiteral("/new-profile"));
    const QString home = makePrivateDirectory(base + QStringLiteral("/new-home"));
    CHECK(Host::prepareUboDefaults(profile, home, {QStringLiteral("tr")}) == Host::UboDefaultsAction::Seeded);
    CHECK(modeOf(home + QStringLiteral("/.mozilla")) == 0700 && modeOf(home + manifestPath) == 0600);
    const QJsonObject manifest = readJson(home + manifestPath);
    CHECK(manifest.value("name").toString() == QLatin1String("uBlock0@raymondhill.net"));
    CHECK(manifest.value("type").toString() == QLatin1String("storage"));
    const QJsonArray lists = manifest.value("data").toObject().value("toOverwrite").toObject().value("filterLists").toArray();
    CHECK(lists.contains(QStringLiteral("TUR-0")) && lists.contains(QStringLiteral("user-filters")));
    CHECK(QFileInfo(profile + QLatin1Char('/') + QLatin1String(Host::kUboDefaultsMarker)).isFile());
    // The next launch (a new run home): nothing is written again.
    const QString nextHome = makePrivateDirectory(base + QStringLiteral("/new-home-2"));
    CHECK(Host::prepareUboDefaults(profile, nextHome, {QStringLiteral("tr")}) == Host::UboDefaultsAction::AlreadyDecided);
    CHECK(!QFileInfo::exists(nextHome + QStringLiteral("/.mozilla")));
  }
  // A profile that already has uBO: only the marker.
  {
    const QString profile = makePrivateDirectory(base + QStringLiteral("/old-profile"));
    const QString home = makePrivateDirectory(base + QStringLiteral("/old-home"));
    CHECK(QDir().mkpath(profile + QStringLiteral("/extensions")));
    CHECK(writeFile(profile + QStringLiteral("/extensions/uBlock0@raymondhill.net.xpi"), "xpi", kFileMode));
    CHECK(Host::prepareUboDefaults(profile, home, {QStringLiteral("tr")}) == Host::UboDefaultsAction::ExistingProfile);
    CHECK(!QFileInfo::exists(home + QStringLiteral("/.mozilla")));
    CHECK(QFileInfo(profile + QLatin1Char('/') + QLatin1String(Host::kUboDefaultsMarker)).isFile());
  }
  std::cout << "PASS uBlock Origin default filter lists" << std::endl;
}

void checkStandardFonts(const QString &base) {
  using Host = GeckoHostProcess;
  const auto writeFile = [](const QString &path, const QByteArray &data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    CHECK(f.open(QIODevice::WriteOnly));
    CHECK(f.write(data) == data.size());
  };
  const auto makeBundle = [&](const QString &root, bool withSecondFile) {
    const QString hash(64, QLatin1Char('0'));
    writeFile(root + QStringLiteral("/fonts/noto/A.ttf"), "a");
    QByteArray manifest = hash.toUtf8() + "  fonts/noto/A.ttf\n";
    if (withSecondFile) {
      writeFile(root + QStringLiteral("/fonts/liberation/B.ttf"), "b");
      manifest += hash.toUtf8() + "  fonts/liberation/B.ttf\n";
    }
    writeFile(root + QStringLiteral("/MANIFEST.sha256"), manifest);
    writeFile(root + QStringLiteral("/fonts.conf.in"),
              "<?xml version=\"1.0\"?>\n<fontconfig>\n<dir>@DALINIRA_STANDARD_FONTS_DIR@</dir>\n"
              "<cachedir>@DALINIRA_STANDARD_FONTS_CACHE@</cachedir>\n</fontconfig>\n");
  };
  const auto makeRun = [&](const QString &name) {
    return makePrivateDirectory(base + QLatin1Char('/') + name);
  };
  QProcessEnvironment system;
  system.insert(QStringLiteral("PATH"), QStringLiteral("/usr/bin"));
  system.insert(QStringLiteral("FONTCONFIG_FILE"), QStringLiteral("/home/u/fonts.conf"));
  system.insert(QStringLiteral("XDG_DATA_DIRS"), QStringLiteral("/home/u/share"));
  const QString root = base + QStringLiteral("/bundle");
  makeBundle(root, true);
  GeckoValidatedRuntime runtime;
  runtime.hostApplicationDirectory = QStringLiteral("/gre/app");
  using Inputs = dalinira::privacy::StandardFontsInputs;
  const auto in = [](bool rfp, const QString &etp, bool kati, bool siki) {
    Inputs i;
    i.resistFingerprinting = rfp;
    i.etpMode = etp;
    i.katiFonts = kati;
    i.sikiFonts = siki;
    return i;
  };
  const Inputs katiOn = in(true, QStringLiteral("standard"), true, false);

  // Off: nothing changes; today's inheritance of FONTCONFIG_FILE stays.
  {
    const QString run = makeRun(QStringLiteral("run-off"));
    const auto r = Host::prepareStandardFonts(root, run, in(true, QStringLiteral("strict"), false, true));
    CHECK(r.state == Host::StandardFontsState::Off);
    CHECK(r.confFile.isEmpty());
    CHECK(!QFileInfo::exists(run + QStringLiteral("/fontconfig")));
    Host::Config config;
    config.runtime = runtime;
    config.display = Host::Display::Headless;
    config.standardFontsRoot = root;
    config.standardFontsConfFile = r.confFile;
    QString error;
    const auto env = Host::environmentFor(system, config, run + QStringLiteral("/home"), &error);
    CHECK(env.value(QStringLiteral("FONTCONFIG_FILE")) == QLatin1String("/home/u/fonts.conf"));
    CHECK(!env.contains(QStringLiteral("XDG_DATA_DIRS")));
  }
  // Both switches on, but Standard ETP with Katı off: an unsupported mode.
  {
    const QString run = makeRun(QStringLiteral("run-notstrict"));
    const auto r = Host::prepareStandardFonts(root, run, in(false, QStringLiteral("standard"), true, true));
    CHECK(r.state == Host::StandardFontsState::UnavailableUnsupportedMode);
    CHECK(r.confFile.isEmpty());
    CHECK(!QFileInfo::exists(run + QStringLiteral("/fontconfig")));
  }
  // Active.
  {
    const QString run = makeRun(QStringLiteral("run-active"));
    const auto r = Host::prepareStandardFonts(root, run, katiOn);
    CHECK(r.state == Host::StandardFontsState::Active);
    CHECK(r.confFile == run + QStringLiteral("/fontconfig/fonts.conf"));
    struct stat st {};
    CHECK(::stat(QFile::encodeName(r.confFile).constData(), &st) == 0 && (st.st_mode & 0777) == 0600);
    CHECK(::stat(QFile::encodeName(run + QStringLiteral("/fontconfig")).constData(), &st) == 0 &&
          (st.st_mode & 0777) == 0700);
    CHECK(::stat(QFile::encodeName(run + QStringLiteral("/fontconfig/cache")).constData(), &st) == 0 &&
          (st.st_mode & 0777) == 0700);
    QFile f(r.confFile);
    CHECK(f.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(f.readAll());
    CHECK(text.contains(QStringLiteral("<dir>%1/fonts</dir>").arg(root)));
    CHECK(text.contains(QStringLiteral("<cachedir>%1/fontconfig/cache</cachedir>").arg(run)));
    CHECK(!text.contains(QLatin1Char('@')));
    QXmlStreamReader xml(text);
    while (!xml.atEnd()) xml.readNext();
    CHECK(!xml.hasError());
    Host::Config config;
    config.runtime = runtime;
    config.display = Host::Display::Headless;
    config.standardFontsRoot = root;
    config.standardFontsConfFile = r.confFile;
    QString error;
    QProcessEnvironment withPath = system;
    withPath.insert(QStringLiteral("FONTCONFIG_PATH"), QStringLiteral("/etc/fonts"));
    const auto env = Host::environmentFor(withPath, config, run + QStringLiteral("/home"), &error);
    CHECK(env.value(QStringLiteral("FONTCONFIG_FILE")) == r.confFile);
    CHECK(env.value(QStringLiteral("XDG_DATA_DIRS")).startsWith(root + QLatin1Char(':')));
    CHECK(!env.contains(QStringLiteral("FONTCONFIG_PATH")));
  }
  // Missing manifest entry, missing template, relative root, empty root.
  {
    const QString broken = base + QStringLiteral("/bundle-broken");
    makeBundle(broken, true);
    CHECK(QFile::remove(broken + QStringLiteral("/fonts/liberation/B.ttf")));
    const QString run = makeRun(QStringLiteral("run-broken"));
    const auto r = Host::prepareStandardFonts(broken, run, katiOn);
    CHECK(r.state == Host::StandardFontsState::UnavailableBundleMissing);
    CHECK(r.confFile.isEmpty());
    CHECK(!QFileInfo::exists(run + QStringLiteral("/fontconfig/fonts.conf")));
    Host::Config config;
    config.runtime = runtime;
    config.display = Host::Display::Headless;
    config.standardFontsRoot = broken;
    config.standardFontsConfFile = r.confFile;
    QString error;
    const auto env = Host::environmentFor(QProcessEnvironment(), config, run + QStringLiteral("/home"), &error);
    CHECK(!env.contains(QStringLiteral("FONTCONFIG_FILE")));
    CHECK(!env.contains(QStringLiteral("XDG_DATA_DIRS")));
    const QString noTemplate = base + QStringLiteral("/bundle-notemplate");
    makeBundle(noTemplate, false);
    CHECK(QFile::remove(noTemplate + QStringLiteral("/fonts.conf.in")));
    CHECK(Host::prepareStandardFonts(noTemplate, makeRun(QStringLiteral("run-nt")), katiOn).state ==
          Host::StandardFontsState::UnavailableBundleMissing);
    CHECK(Host::prepareStandardFonts(QString(), makeRun(QStringLiteral("run-empty")), katiOn).state ==
          Host::StandardFontsState::UnavailableBundleMissing);
    CHECK(Host::prepareStandardFonts(QStringLiteral("bundle"), makeRun(QStringLiteral("run-rel")), katiOn).state ==
          Host::StandardFontsState::UnavailableBundleMissing);
  }
  // XML-special characters in the paths are escaped.
  {
    const QString odd = base + QStringLiteral("/b&u<n>\"d'le");
    makeBundle(odd, false);
    const QString run = makeRun(QStringLiteral("run-odd"));
    const auto r = Host::prepareStandardFonts(odd, run, katiOn);
    CHECK(r.state == Host::StandardFontsState::Active);
    QFile f(r.confFile);
    CHECK(f.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(f.readAll());
    CHECK(text.contains(QStringLiteral("b&amp;u&lt;n&gt;&quot;d&apos;le/fonts</dir>")));
    CHECK(!text.contains(QStringLiteral("b&u")));
    QXmlStreamReader xml(text);
    QString dirText;
    while (!xml.atEnd()) {
      if (xml.readNext() == QXmlStreamReader::StartElement && xml.name() == QLatin1String("dir"))
        dirText = xml.readElementText();
    }
    CHECK(!xml.hasError());
    CHECK(dirText == odd + QStringLiteral("/fonts"));
  }
  // The whole decision table: Katı (RFP) on/off x ETP standard/strict/custom x
  // Katı switch x Sıkı switch x bundle usable/broken -> state and host environment.
  {
    const QString broken = base + QStringLiteral("/bundle-table-broken");
    makeBundle(broken, true);
    CHECK(QFile::remove(broken + QStringLiteral("/fonts/liberation/B.ttf")));
    int rows = 0, activeRows = 0;
    for (const bool rfp : {false, true})
      for (const QString &etp : {QStringLiteral("standard"), QStringLiteral("strict"), QStringLiteral("custom")})
        for (const bool kati : {false, true})
          for (const bool siki : {false, true})
            for (const bool bundleOk : {true, false}) {
              // Expected, spelled out per mode.
              Host::StandardFontsState expected;
              if (rfp) {  // Katı governs, whatever the ETP mode and the Sıkı switch.
                expected = !kati ? Host::StandardFontsState::Off
                         : bundleOk ? Host::StandardFontsState::Active : Host::StandardFontsState::UnavailableBundleMissing;
              } else if (etp == QLatin1String("strict")) {  // Sıkı governs; the Katı switch is ignored.
                expected = !siki ? Host::StandardFontsState::Off
                         : bundleOk ? Host::StandardFontsState::Active : Host::StandardFontsState::UnavailableBundleMissing;
              } else {  // Standard / Custom without Katı: never applied.
                expected = Host::StandardFontsState::UnavailableUnsupportedMode;
              }
              const QString bundle = bundleOk ? root : broken;
              const QString run = makeRun(QStringLiteral("run-table-%1").arg(rows));
              const auto r = Host::prepareStandardFonts(bundle, run, in(rfp, etp, kati, siki));
              if (r.state != expected) {
                std::cerr << "decision row rfp=" << rfp << " etp=" << etp.toStdString() << " kati=" << kati
                          << " siki=" << siki << " bundleOk=" << bundleOk << ": got "
                          << Host::standardFontsStateName(r.state).toStdString() << std::endl;
              }
              CHECK(r.state == expected);
              CHECK(r.root == bundle);
              Host::Config config;
              config.runtime = runtime;
              config.display = Host::Display::Headless;
              config.standardFontsRoot = bundle;
              config.standardFontsConfFile = r.confFile;
              QString error;
              const auto env = Host::environmentFor(system, config, run + QStringLiteral("/home"), &error);
              if (expected == Host::StandardFontsState::Active) {
                ++activeRows;
                CHECK(r.confFile == run + QStringLiteral("/fontconfig/fonts.conf") && QFileInfo(r.confFile).isFile());
                CHECK(env.value(QStringLiteral("FONTCONFIG_FILE")) == r.confFile);
                CHECK(env.value(QStringLiteral("XDG_DATA_DIRS")) == bundle + QStringLiteral(":/usr/local/share:/usr/share"));
              } else {
                CHECK(r.confFile.isEmpty());
                CHECK(!QFileInfo::exists(run + QStringLiteral("/fontconfig/fonts.conf")));
                CHECK(env.value(QStringLiteral("FONTCONFIG_FILE")) == QLatin1String("/home/u/fonts.conf"));
                CHECK(!env.contains(QStringLiteral("XDG_DATA_DIRS")));
              }
              ++rows;
            }
    CHECK(rows == 48 && activeRows == 8);  // Katı: 3 ETP modes x Sıkı switch; Sıkı: Katı switch
  }
  // The inputs start() reads: defaults where a key was never stored, explicit
  // values (and the Phase-3 legacy key) kept, nothing written back.
  {
    namespace privacy = dalinira::privacy;
    CHECK(privacy::defaultEtpMode() == QLatin1String("strict"));
    const QString appIni = base + QStringLiteral("/inputs-app.ini");
    const QSettings appPrefs(appIni, QSettings::IniFormat);
    const auto writeIni = [&](const QString &name, const QList<QPair<QString, QVariant>> &values) {
      const QString path = base + QStringLiteral("/inputs-") + name + QStringLiteral(".ini");
      {
        QSettings prefs(path, QSettings::IniFormat);
        prefs.clear();
        // An unrelated key: the file exists, the privacy keys are absent.
        prefs.setValue(QStringLiteral("content/javascriptEnabled"), true);
        for (const auto &kv : values) prefs.setValue(kv.first, kv.second);
        prefs.sync();
      }
      return path;
    };
    const auto bytes = [](const QString &path) {
      QFile f(path);
      return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    };
    const auto decide = [&](const QString &ini, const QString &runName) {
      const QByteArray before = bytes(ini);
      const Inputs inputs = Host::standardFontsInputsFor(ini);
      const auto r = Host::prepareStandardFonts(root, makeRun(runName), inputs);
      const QJsonObject live = Host::livePreferencesFor(ini, &appPrefs, false);
      CHECK(live.value(QStringLiteral("browser.contentblocking.category")).toString() == inputs.etpMode);
      CHECK(live.value(QStringLiteral("privacy.resistFingerprinting")).toBool() == inputs.resistFingerprinting);
      CHECK(bytes(ini) == before);  // reading never stores a default
      return std::make_pair(inputs, r.state);
    };
    // Fresh profile: ETP strict, Katı off, Katı fonts on, Sıkı fonts off -> Off (Sıkı governs, switch off).
    {
      const auto [inputs, state] = decide(writeIni(QStringLiteral("fresh"), {}), QStringLiteral("run-in-fresh"));
      CHECK(inputs.etpMode == QLatin1String("strict") && !inputs.resistFingerprinting && inputs.katiFonts && !inputs.sikiFonts);
      CHECK(privacy::standardFontsMode(inputs) == privacy::StandardFontsMode::Siki);
      CHECK(state == Host::StandardFontsState::Off);
      const QJsonObject live = Host::livePreferencesFor(base + QStringLiteral("/inputs-fresh.ini"), &appPrefs, false);
      CHECK(live.value(QStringLiteral("privacy.trackingprotection.fingerprinting.enabled")).toBool());
      CHECK(live.value(QStringLiteral("privacy.fingerprintingProtection.pbmode")).toBool());
      CHECK(!live.value(QStringLiteral("privacy.resistFingerprinting.letterboxing")).toBool(true));
    }
    // Katı turned on for the first time (no font choice stored) -> Katı fonts on -> Active.
    {
      const auto [inputs, state] = decide(writeIni(QStringLiteral("kati-first"), {{privacy::resistFingerprintingKey(), true}}),
                                          QStringLiteral("run-in-kati-first"));
      CHECK(inputs.katiFonts && state == Host::StandardFontsState::Active);
    }
    // Legacy privacy/standardFonts=false: the user's explicit Katı choice stays off.
    {
      const QString ini = writeIni(QStringLiteral("legacy-off"), {{privacy::resistFingerprintingKey(), true},
                                                                  {privacy::legacyStandardFontsKey(), false}});
      const auto [inputs, state] = decide(ini, QStringLiteral("run-in-legacy-off"));
      CHECK(!inputs.katiFonts && state == Host::StandardFontsState::Off);
      const QSettings check(ini, QSettings::IniFormat);
      CHECK(check.value(privacy::legacyStandardFontsKey()).toBool() == false && !check.contains(privacy::standardFontsKatiKey()));
    }
    // Legacy true -> on; an explicit Katı key wins over the legacy one.
    {
      const auto [a, sa] = decide(writeIni(QStringLiteral("legacy-on"), {{privacy::resistFingerprintingKey(), true},
                                                                         {privacy::legacyStandardFontsKey(), true}}),
                                  QStringLiteral("run-in-legacy-on"));
      CHECK(a.katiFonts && sa == Host::StandardFontsState::Active);
      const auto [b, sb] = decide(writeIni(QStringLiteral("legacy-overridden"), {{privacy::resistFingerprintingKey(), true},
                                                                                 {privacy::legacyStandardFontsKey(), true},
                                                                                 {privacy::standardFontsKatiKey(), false}}),
                                  QStringLiteral("run-in-legacy-overridden"));
      CHECK(!b.katiFonts && sb == Host::StandardFontsState::Off);
    }
    // Explicit stored ETP modes are never replaced by the new default.
    {
      const auto [a, sa] = decide(writeIni(QStringLiteral("etp-standard"), {{privacy::etpModeKey(), QStringLiteral("standard")},
                                                                            {privacy::standardFontsSikiKey(), true}}),
                                  QStringLiteral("run-in-etp-standard"));
      CHECK(a.etpMode == QLatin1String("standard") && sa == Host::StandardFontsState::UnavailableUnsupportedMode);
      const auto [b, sb] = decide(writeIni(QStringLiteral("etp-custom"), {{privacy::etpModeKey(), QStringLiteral("custom")}}),
                                  QStringLiteral("run-in-etp-custom"));
      CHECK(b.etpMode == QLatin1String("custom") && sb == Host::StandardFontsState::UnavailableUnsupportedMode);
      const auto [c, sc] = decide(writeIni(QStringLiteral("siki-on"), {{privacy::standardFontsSikiKey(), true}}),
                                  QStringLiteral("run-in-siki-on"));
      CHECK(c.etpMode == QLatin1String("strict") && c.sikiFonts && sc == Host::StandardFontsState::Active);
      const auto [d, sd] = decide(writeIni(QStringLiteral("etp-bogus"), {{privacy::etpModeKey(), QStringLiteral("bogus")}}),
                                  QStringLiteral("run-in-etp-bogus"));
      CHECK(d.etpMode == privacy::defaultEtpMode() && sd == Host::StandardFontsState::Off);
      const auto [e, se] = decide(writeIni(QStringLiteral("kati-explicit-off"), {{privacy::resistFingerprintingKey(), true},
                                                                                 {privacy::standardFontsKatiKey(), false},
                                                                                 {privacy::standardFontsSikiKey(), true}}),
                                  QStringLiteral("run-in-kati-explicit-off"));
      CHECK(!e.katiFonts && e.sikiFonts && se == Host::StandardFontsState::Off);
    }
  }
  CHECK(Host::standardFontsStateName(Host::StandardFontsState::Active) == QLatin1String("active"));
  CHECK(Host::standardFontsStateName(Host::StandardFontsState::UnavailableUnsupportedMode) ==
        QLatin1String("unavailable-unsupported-mode"));
  std::cout << "PASS bundled standard fonts decision table (48 rows), defaults/migration, fontconfig file and environment"
            << std::endl;
}

int main(int argc, char *argv[]) {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  QApplication app(argc, argv);
  const QStringList args = app.arguments().mid(1);
  if (args.size() == 5 && args.first() == QLatin1String("--orphan-parent")) return orphanParent(args.mid(1));
  if (args.size() == 2 && args.first() == QLatin1String("--hold-lock")) {
    // Holds a write lock on the file, as a running Gecko holds .parentlock.
    const int fd = ::open(QFile::encodeName(args.at(1)).constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    struct flock lock {};
    lock.l_type = F_WRLCK;
    lock.l_whence = SEEK_SET;
    if (fd < 0 || ::fcntl(fd, F_SETLKW, &lock) != 0) return 2;
    std::cout << "locked" << std::endl;
    for (;;) ::pause();
  }

  QTemporaryDir root(QDir::tempPath() + QStringLiteral("/gc-XXXXXX"));
  CHECK(root.isValid());
  const QString base = QFileInfo(root.path()).canonicalFilePath();
  if (args == QStringList{QStringLiteral("--web-app-navigation-protocol")}) {
    checkWebAppNavigationProtocol(base);
    return 0;
  }
  if (args == QStringList{QStringLiteral("--web-app-identity-protocol")}) {
    checkWebAppProtocol(makePrivateDirectory(base + QStringLiteral("/webapp-tests")));
    return 0;
  }
  if (args == QStringList{QStringLiteral("--extension-action-protocol")}) {
    checkExtensionActionProtocol(makePrivateDirectory(base + QStringLiteral("/extension-action")));
    std::cout << "PASS extension tab and browser action protocol" << std::endl;
    return 0;
  }
  if (args == QStringList{QStringLiteral("--extension-registry")}) {
    checkExtensionRegistry(makePrivateDirectory(base + QStringLiteral("/extension-registry")));
    return 0;
  }
  if (args == QStringList{QStringLiteral("--extension-store-protocol")}) {
    checkExtensionStoreProtocol();
    return 0;
  }
  if (args == QStringList{QStringLiteral("--translation-negotiation")}) {
    checkTranslationNegotiation(makePrivateDirectory(base + QStringLiteral("/negotiation")));
    return 0;
  }
  if (args == QStringList{QStringLiteral("--real-gecko-privacy-smoke")}) {
    return runRealGeckoPrivacySmoke(makePrivateDirectory(base + QStringLiteral("/rgp")));
  }
  if (args == QStringList{QStringLiteral("--wayland-frame-seal-detection")}) {
    // A runtime without the frame-seal patch must not be offered native
    // Wayland (its pages stay blank); one with it may. The marker sits in the
    // middle of the library, as in a real libxul.
    const auto writeLibxul = [&](const QString &name, const QByteArray &middle) {
      const QString dir = makePrivateDirectory(base + QLatin1Char('/') + name);
      QFile file(dir + QStringLiteral("/libxul.so"));
      if (!file.open(QIODevice::WriteOnly)) return QString();
      file.write(QByteArray(4096, '\x7f') + middle + QByteArray(4096, '\0'));
      return dir;
    };
    const QString sealed = writeLibxul(QStringLiteral("seal-yes"), QByteArrayLiteral("\0dng_frame_seal_manager_v1\0"));
    const QString plain = writeLibxul(QStringLiteral("seal-no"), QByteArrayLiteral("\0wl_subsurface\0dng_frame_seal\0"));
    const QString missing = makePrivateDirectory(base + QStringLiteral("/seal-missing"));
    using dalinira::engine::GeckoRuntime;
    if (sealed.isEmpty() || plain.isEmpty() || !GeckoRuntime::supportsWaylandFrameSeal(sealed) ||
        GeckoRuntime::supportsWaylandFrameSeal(plain) || GeckoRuntime::supportsWaylandFrameSeal(missing) ||
        GeckoRuntime::supportsWaylandFrameSeal(QString())) {
      std::cerr << "FAIL Wayland frame-seal runtime detection" << std::endl;
      return 1;
    }
    std::cout << "PASS Wayland frame-seal runtime detection (sealed, unsealed, missing, empty)" << std::endl;
    return 0;
  }
  if (args == QStringList{QStringLiteral("--software-display-environment")}) {
    checkLaunchEnvironment();
    std::cout << "PASS sealed software-X11 environment isolation; no host or engine launched" << std::endl;
    return 0;
  }
  Paths paths{makeFakeRuntime(base + QStringLiteral("/gre")), makePrivateDirectory(base + QStringLiteral("/runtime")),
              makePrivateDirectory(base + QStringLiteral("/ipc"))};
  if (args == QStringList{QStringLiteral("--print-request-protocol")}) {
    checkPrintRequestProtocol(makePrivateDirectory(base + QStringLiteral("/print")));
    return 0;
  }
  if (args == QStringList{QStringLiteral("--tiling-protocol")}) {
    checkTilingProtocol(makePrivateDirectory(base + QStringLiteral("/tiling")));
    return 0;
  }
  if (args == QStringList{QStringLiteral("--page-swap-protocol")}) {
    checkPageSwapProtocol(makePrivateDirectory(base + QStringLiteral("/page-swap")), paths);
    return 0;
  }
  if (args == QStringList{QStringLiteral("--containers-protocol")}) {
    checkContainersProtocol(makePrivateDirectory(base + QStringLiteral("/containers")), paths);
    return 0;
  }
  if (args == QStringList{QStringLiteral("--late-shutdown")}) {
    checkLateShutdown(paths);
    return 0;
  }
  std::cout << "=== GECKO ADAPTER ===" << std::endl;
  checkRuntimeValidation(base + QStringLiteral("/validation"));
  checkUserJsPreferences(makePrivateDirectory(base + QStringLiteral("/userjs-prefs")));
  checkLaunchEnvironment();
  checkStandardFonts(makePrivateDirectory(base + QStringLiteral("/standard-fonts")));
  checkUboDefaults(makePrivateDirectory(base + QStringLiteral("/ubo-defaults")));
  checkIpcServer(makePrivateDirectory(base + QStringLiteral("/ipc-tests")));
  checkPrivacyDataProtocol(makePrivateDirectory(base + QStringLiteral("/privacy-data-tests")));
  checkCoreProtocol(makePrivateDirectory(base + QStringLiteral("/core-tests")));
  checkLoadSignals();
  checkTabUse(makePrivateDirectory(base + QStringLiteral("/tab-use-tests")));
  checkMediaDeviceNames();
  checkContextMenuProtocol(makePrivateDirectory(base + QStringLiteral("/menu-tests")));
  checkMediaSessionProtocol(makePrivateDirectory(base + QStringLiteral("/media-session-tests")));
  checkMediaCardSources();
  checkFullscreenProtocol(makePrivateDirectory(base + QStringLiteral("/fullscreen-tests")));
  checkWebAppProtocol(makePrivateDirectory(base + QStringLiteral("/webapp-tests")));
  checkMultiWindowProtocol(makePrivateDirectory(base + QStringLiteral("/window-tests")));
  checkTabMoveProtocol(makePrivateDirectory(base + QStringLiteral("/move-tests")));
  checkEmbedderWithoutXcb();
  checkFocusHandoffIntoEmbedded();
  checkFocusReturnToTopLevel();
  checkOverlayOrder();
  checkSessionRefusals(base, paths);
  checkSession(paths);
  checkShortcuts(paths);
  checkMultiWindowUnavailable(paths);
  checkPersistentProfile(base, paths);
  checkOrphanPrevention(base, paths);
  std::cout << "=== ALL GECKO ADAPTER TESTS PASSED ===" << std::endl;
  return 0;
}
