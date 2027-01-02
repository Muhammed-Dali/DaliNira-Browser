#include "core/page_process_groups.h"

#include "core/application_identity.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusVariant>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QThread>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <utility>

namespace dalinira {

namespace {

constexpr int kScopeTimeoutMs = 1000;
// Processes that fork while they are being moved need another round.
constexpr int kMoveRounds = 8;
// An empty group may be removed by the worker while a process is moved into it.
constexpr int kAdoptRounds = 3;

// StartTransientUnit(s name, s mode, a(sv) properties, a(sa(sv)) aux)
struct UnitProperty {
  QString name;
  QDBusVariant value;
};
struct AuxiliaryUnit {
  QString name;
  QList<UnitProperty> properties;
};

QDBusArgument &operator<<(QDBusArgument &argument, const UnitProperty &property) {
  argument.beginStructure();
  argument << property.name << property.value;
  argument.endStructure();
  return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, UnitProperty &property) {
  argument.beginStructure();
  argument >> property.name >> property.value;
  argument.endStructure();
  return argument;
}

QDBusArgument &operator<<(QDBusArgument &argument, const AuxiliaryUnit &unit) {
  argument.beginStructure();
  argument << unit.name << unit.properties;
  argument.endStructure();
  return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, AuxiliaryUnit &unit) {
  argument.beginStructure();
  argument >> unit.name >> unit.properties;
  argument.endStructure();
  return argument;
}

// Asks the user's systemd for a delegated scope around this process.
bool startDelegatedScope(const QString &unit, QString *error) {
  qDBusRegisterMetaType<UnitProperty>();
  qDBusRegisterMetaType<QList<UnitProperty>>();
  qDBusRegisterMetaType<AuxiliaryUnit>();
  qDBusRegisterMetaType<QList<AuxiliaryUnit>>();

  const QList<UnitProperty> properties{
      {QStringLiteral("PIDs"), QDBusVariant(QVariant::fromValue(QList<uint>{static_cast<uint>(::getpid())}))},
      {QStringLiteral("Delegate"), QDBusVariant(true)},
      {QStringLiteral("Slice"), QDBusVariant(QStringLiteral("app.slice"))},
  };
  auto call = QDBusMessage::createMethodCall(
      QStringLiteral("org.freedesktop.systemd1"), QStringLiteral("/org/freedesktop/systemd1"),
      QStringLiteral("org.freedesktop.systemd1.Manager"), QStringLiteral("StartTransientUnit"));
  call << unit << QStringLiteral("fail") << QVariant::fromValue(properties)
       << QVariant::fromValue(QList<AuxiliaryUnit>{});
  const QDBusMessage reply = QDBusConnection::sessionBus().call(call, QDBus::Block, kScopeTimeoutMs);
  if (reply.type() == QDBusMessage::ReplyMessage) return true;
  *error = reply.errorMessage();
  return false;
}

QByteArray readFile(const QString &path) {
  QFile file(path);
  return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

int writeExistingFile(const QString &path, const QByteArray &text) {
  const int fd = ::open(QFile::encodeName(path).constData(), O_WRONLY | O_CLOEXEC);
  if (fd < 0) return errno;
  const ssize_t written = ::write(fd, text.constData(), static_cast<size_t>(text.size()));
  const int error = written < 0 ? errno : (written == text.size() ? 0 : EIO);
  ::close(fd);
  return error;
}

QList<qint64> processesIn(const QString &group) {
  QList<qint64> pids;
  const auto lines = readFile(group + QStringLiteral("/cgroup.procs")).split('\n');
  for (const QByteArray &line : lines) {
    const qint64 pid = line.trimmed().toLongLong();
    if (pid > 0) pids.append(pid);
  }
  return pids;
}

int makeGroup(const QString &path) {
  return ::mkdir(QFile::encodeName(path).constData(), 0755) == 0 ? 0 : errno;
}

// The kernel removes only a group without processes.
int removeGroup(const QString &path) {
  return ::rmdir(QFile::encodeName(path).constData()) == 0 ? 0 : errno;
}

// See the header for why the groups look like scopes.
QString groupName(const QString &part) {
  return QStringLiteral("app-%1-%2.scope").arg(QLatin1String(application_identity::kDesktopFileName), part);
}

QString failure(const char *step, int error) {
  return QStringLiteral("%1: %2").arg(QLatin1String(step), QString::fromLocal8Bit(std::strerror(error)));
}

}  // namespace

PageProcessGroups::System::System()
    : cgroupMount(QStringLiteral("/sys/fs/cgroup")),
      cgroups([] { return readFile(QStringLiteral("/proc/self/cgroup")); }),
      startScope(startDelegatedScope),
      write(writeExistingFile) {}

std::unique_ptr<PageProcessGroups> PageProcessGroups::create(QString *reason) {
  return create(System(), reason);
}

std::unique_ptr<PageProcessGroups> PageProcessGroups::create(const System &system, QString *reason) {
  QString ignored;
  if (!reason) reason = &ignored;
  if (!QFile::exists(system.cgroupMount + QStringLiteral("/cgroup.controllers"))) {
    *reason = QStringLiteral("no cgroup v2");
    return nullptr;
  }

  // app-<ApplicationID>-<RANDOM>.scope: desktops and portals read the
  // application, and with it dalinira.desktop, from this name.
  const QString unit = groupName(QString::number(::getpid()));
  QString error;
  if (!system.startScope(unit, &error)) {
    *reason = QStringLiteral("systemd gave no scope: ") + error;
    return nullptr;
  }

  // systemd answers before it has moved the process.
  QString path;
  QElapsedTimer waited;
  waited.start();
  for (;;) {
    const auto lines = system.cgroups().split('\n');
    for (const QByteArray &line : lines) {
      if (line.startsWith("0::") && line.endsWith('/' + unit.toUtf8())) path = QFile::decodeName(line.mid(3));
    }
    if (!path.isEmpty()) break;
    if (waited.elapsed() >= system.moveTimeoutMs) {
      *reason = QStringLiteral("systemd did not move DaliNira to its scope in time");
      return nullptr;
    }
    QThread::msleep(2);
  }

  auto groups = std::make_unique<PageProcessGroups>(system.cgroupMount + path, system.write);
  if (!groups->prepare(reason)) return nullptr;  // the destructor undoes what was done
  return groups;
}

PageProcessGroups::PageProcessGroups(QString delegatedRoot, WriteFile write)
    : root_(std::move(delegatedRoot)), write_(write ? std::move(write) : WriteFile(writeExistingFile)) {}

PageProcessGroups::~PageProcessGroups() {
  removeEmptyPageGroups();
  // The scope's own group takes processes again once it controls nothing. A step
  // that fails leaves everything where it is, which is harmless.
  write_(root_ + QStringLiteral("/cgroup.subtree_control"), "-memory");
  moveAll(mainGroup(), root_);
  removeGroup(mainGroup());
}

bool PageProcessGroups::prepare(QString *reason) {
  if (const int error = makeGroup(mainGroup()); error && error != EEXIST) {
    *reason = failure("creating the main group", error);
    return false;
  }
  // cgroup v2 hands a controller to child groups only while the group itself
  // holds no process.
  int error = EBUSY;
  for (int round = 0; error == EBUSY && round < kMoveRounds; ++round) {
    if (const int moveError = moveAll(root_, mainGroup())) {
      *reason = failure("moving DaliNira to the main group", moveError);
      return false;
    }
    error = write_(root_ + QStringLiteral("/cgroup.subtree_control"), "+memory");
  }
  if (error) {
    *reason = failure("enabling the memory controller", error);
    return false;
  }
  if (!QFile::exists(mainGroup() + QStringLiteral("/memory.reclaim"))) {
    *reason = QStringLiteral("the kernel has no memory.reclaim");
    return false;
  }
  return true;
}

int PageProcessGroups::moveAll(const QString &from, const QString &to) const {
  for (int round = 0; round < kMoveRounds; ++round) {
    const QList<qint64> pids = processesIn(from);
    if (pids.isEmpty()) return 0;
    for (const qint64 pid : pids) {
      const int error = write_(to + QStringLiteral("/cgroup.procs"), QByteArray::number(pid));
      if (error && error != ESRCH) return error;  // ESRCH: it has just ended
    }
  }
  return EBUSY;
}

bool PageProcessGroups::adopt(qint64 pid) {
  if (pid <= 1 || pid == ::getpid()) return false;
  if (contains(pid)) return true;
  // A number that is not ours (any more) must not pull in a foreign process.
  if (!processesIn(mainGroup()).contains(pid)) return false;

  const QString group = pageGroup(pid);
  for (int round = 0; round < kAdoptRounds; ++round) {
    const int made = makeGroup(group);
    if (made && made != EEXIST) return false;
    // Left by an earlier process with this number: used again when it is empty.
    if (made == EEXIST && !processesIn(group).isEmpty()) return false;
    const int error = write_(group + QStringLiteral("/cgroup.procs"), QByteArray::number(pid));
    if (!error) return true;
    if (error != ENOENT && error != ENODEV) return false;
  }
  return false;
}

bool PageProcessGroups::contains(qint64 pid) const {
  return pid > 1 && processesIn(pageGroup(pid)).contains(pid);
}

bool PageProcessGroups::forget(qint64 pid) {
  if (pid <= 1) return true;
  const int error = removeGroup(pageGroup(pid));
  return !error || error == ENOENT;
}

qint64 PageProcessGroups::movableBytes(qint64 pid) const {
  if (pid <= 1) return -1;
  qint64 bytes = -1;
  const auto lines = readFile(pageGroup(pid) + QStringLiteral("/memory.stat")).split('\n');
  for (const QByteArray &line : lines) {
    // What swapping can take, shared memory included, not what is locked.
    if (line.startsWith("inactive_anon ") || line.startsWith("active_anon "))
      bytes = std::max<qint64>(bytes, 0) + line.mid(line.indexOf(' ') + 1).toLongLong();
  }
  return bytes;
}

PageProcessGroups::Chunk PageProcessGroups::reclaimChunk(qint64 pid, qint64 bytes) {
  if (!contains(pid)) return Chunk::Gone;
  if (bytes <= 0) return Chunk::Exhausted;
  // swappiness=max keeps the kernel to anonymous memory. A kernel that does not
  // know it answers EINVAL; the request is never repeated without it.
  const int error =
      write_(pageGroup(pid) + QStringLiteral("/memory.reclaim"), QByteArray::number(bytes) + " swappiness=max");
  switch (error) {
    case 0:
      return Chunk::Reclaimed;
    case EAGAIN:  // less than asked was available
    case EINTR:
    case ENOMEM:
      return Chunk::Exhausted;
    case ENOENT:
    case ENODEV:
    case ESRCH:
      return Chunk::Gone;
    default:  // EINVAL, and anything unexpected: do not try again
      return Chunk::Unsupported;
  }
}

void PageProcessGroups::removeEmptyPageGroups() {
  const QStringList names = QDir(root_).entryList({groupName(QStringLiteral("page*"))}, QDir::Dirs | QDir::NoDotAndDotDot);
  for (const QString &name : names) removeGroup(root_ + QLatin1Char('/') + name);
}

QString PageProcessGroups::mainGroup() const {
  return root_ + QLatin1Char('/') + groupName(QStringLiteral("main"));
}

QString PageProcessGroups::pageGroup(qint64 pid) const {
  return root_ + QLatin1Char('/') + groupName(QStringLiteral("page%1").arg(pid));
}

}  // namespace dalinira
