#include "lock-launcher.h"
#include "async-dbus.h"

#include <QDBusMetaType>
#include <QDBusVariant>
#include <QDeadlineTimer>
#include <QDebug>
#include <QProcessEnvironment>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

// systemd's a(sv), a(sasb), a(sa(sv)) signatures, not variant maps.
using UnitProperty = std::tuple<QString, QDBusVariant>;
using UnitProperties = QList<UnitProperty>;
using UnitExec = std::tuple<QString, QStringList, bool>;
using UnitExecs = QList<UnitExec>;
using AuxiliaryUnit = std::tuple<QString, UnitProperties>;
using AuxiliaryUnits = QList<AuxiliaryUnit>;
Q_DECLARE_METATYPE(UnitProperty)
Q_DECLARE_METATYPE(UnitProperties)
Q_DECLARE_METATYPE(UnitExec)
Q_DECLARE_METATYPE(UnitExecs)
Q_DECLARE_METATYPE(AuxiliaryUnit)
Q_DECLARE_METATYPE(AuxiliaryUnits)

namespace Aerial {
namespace {

constexpr int BusTimeoutMs = 1000;
constexpr int DetachedExecTimeoutMs = 2000;

struct LaunchContext {
    QProcessEnvironment environment;
    QStringList unset;
};

LaunchContext projectUnitContext(const QProcessEnvironment &inherited,
                                 const QString &shell, bool shellOverride)
{
    // StartTransientUnit carries Environment as D-Bus UTF-8 strings. That
    // interface cannot represent non-UTF-8 environment bytes.
    LaunchContext result;
    // An inherited descriptor would override the display named below, and one
    // left in the manager's environment is not even open in the unit.
    result.unset.append(QStringLiteral("WAYLAND_SOCKET"));
    for (const auto *name : {"HOME", "WAYLAND_DISPLAY", "XDG_RUNTIME_DIR", "XDG_SESSION_ID",
                            "HYPRLAND_INSTANCE_SIGNATURE", "NIRI_SOCKET", "DBUS_SESSION_BUS_ADDRESS",
                            "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME", "XDG_DATA_HOME",
                            "AERIAL_LOCK_PAM_SERVICE", "AERIAL_LOCK_SHELL"}) {
        const QString key = QString::fromLatin1(name);
        if (key == QLatin1String("AERIAL_LOCK_SHELL")) {
            if (shellOverride) result.environment.insert(key, shell);
            else result.unset.append(key);
        } else if (inherited.contains(key)) {
            result.environment.insert(key, inherited.value(key));
        } else result.unset.append(key);
    }
    return result;
}

// The manager can still run a job whose reply never came.
LaunchResult unitLaunchResult(const QDBusMessage &reply)
{
    if (reply.type() == QDBusMessage::ReplyMessage) return LaunchResult::Started;
    static const QStringList unanswered{QStringLiteral("org.freedesktop.DBus.Error.NoReply"),
                                        QStringLiteral("org.freedesktop.DBus.Error.Timeout"),
                                        QStringLiteral("org.freedesktop.DBus.Error.TimedOut")};
    return unanswered.contains(reply.errorName()) ? LaunchResult::Unconfirmed : LaunchResult::Failed;
}

void startUnit(QObject *context, const QDBusConnection &bus, const QByteArray &commandPath,
               const LaunchContext &launch, const QString &prefix,
               std::function<void(LaunchResult)> finished)
{
    qDBusRegisterMetaType<UnitProperty>();
    qDBusRegisterMetaType<UnitProperties>();
    qDBusRegisterMetaType<UnitExec>();
    qDBusRegisterMetaType<UnitExecs>();
    qDBusRegisterMetaType<AuxiliaryUnit>();
    qDBusRegisterMetaType<AuxiliaryUnits>();
    const QString path = QString::fromLocal8Bit(commandPath);
    UnitProperties properties {
        {QStringLiteral("ExecStart"), QDBusVariant(QVariant::fromValue(UnitExecs{{path, {path}, false}}))},
        {QStringLiteral("Environment"), QDBusVariant(launch.environment.toStringList())},
        {QStringLiteral("UnsetEnvironment"), QDBusVariant(launch.unset)},
        {QStringLiteral("CollectMode"), QDBusVariant(QStringLiteral("inactive-or-failed"))},
        {QStringLiteral("Description"), QDBusVariant(QStringLiteral("aerial-lock session lock"))}
    };
    static unsigned episode = 0;
    const QString unit = QStringLiteral("aerial-lock-%1-%2.service").arg(getpid()).arg(++episode);
    auto request = QDBusMessage::createMethodCall("org.freedesktop.systemd1", "/org/freedesktop/systemd1",
        "org.freedesktop.systemd1.Manager", "StartTransientUnit");
    request << unit << QStringLiteral("fail") << QVariant::fromValue(properties)
            << QVariant::fromValue(AuxiliaryUnits{});
    AsyncDBus::watch(context, bus.asyncCall(request, BusTimeoutMs),
        [unit, prefix, finished = std::move(finished)](const QDBusMessage &reply) {
            const auto result = unitLaunchResult(reply);
            if (result == LaunchResult::Started) qInfo().noquote() << prefix << "started" << unit;
            else if (result == LaunchResult::Unconfirmed)
                qWarning().noquote() << prefix << "no reply about" << unit << "- it may still start:" << reply.errorMessage();
            else qWarning().noquote() << prefix << "cannot start" << unit << reply.errorMessage();
            finished(result);
        });
}

ssize_t readLaunchPipe(int fd, void *data, size_t size)
{
    ssize_t count;
    do { count = read(fd, data, size); } while (count < 0 && errno == EINTR);
    close(fd);
    return count;
}

bool waitForExecStatus(int fd)
{
    pollfd status{fd, POLLIN, 0};
    const QDeadlineTimer deadline(DetachedExecTimeoutMs);
    int ready;
    do {
        ready = ::poll(&status, 1, int(deadline.remainingTime()));
    } while (ready < 0 && errno == EINTR && !deadline.hasExpired());
    return ready == 1 && (status.revents & (POLLIN | POLLHUP));
}

[[noreturn]] void failExec(int fd, int error)
{
    ssize_t count;
    do { count = write(fd, &error, sizeof(error)); } while (count < 0 && errno == EINTR);
    _exit(127);
}

[[noreturn]] void detachedChild(int pidPipe, int errorPipe, char *const argv[],
                                char *const environment[])
{
    if (setsid() < 0) failExec(errorPipe, errno);
    const pid_t second = fork();
    if (second < 0) failExec(errorPipe, errno);
    if (second > 0) {
        ssize_t count;
        do { count = write(pidPipe, &second, sizeof(second)); } while (count < 0 && errno == EINTR);
        _exit(count == sizeof(second) ? 0 : 1);
    }

    sigset_t empty;
    sigemptyset(&empty);
    if (sigprocmask(SIG_SETMASK, &empty, nullptr) < 0) failExec(errorPipe, errno);
    const int input = open("/dev/null", O_RDONLY);
    if (input < 0 || dup2(input, STDIN_FILENO) < 0) failExec(errorPipe, errno);
    constexpr int execStatus = 3;
    if (errorPipe != execStatus && dup2(errorPipe, execStatus) < 0) failExec(errorPipe, errno);
    if (fcntl(execStatus, F_SETFD, FD_CLOEXEC) < 0) failExec(execStatus, errno);
    if (close_range(4, ~0U, 0) < 0) failExec(execStatus, errno);
    execve(argv[0], argv, environment);
    failExec(execStatus, errno);
}

std::vector<QByteArray> detachedEnvironment(const QString &shell, bool shellOverride)
{
    static constexpr char shellEntry[] = "AERIAL_LOCK_SHELL=";
    std::vector<QByteArray> storage;
    // Match only the complete raw shell key and keep every other entry in its
    // original order so the first value still wins for duplicate keys.
    for (auto entry = environ; *entry; ++entry)
        if (std::strncmp(*entry, shellEntry, sizeof(shellEntry) - 1) != 0) storage.emplace_back(*entry);
    if (shellOverride) storage.push_back(QByteArray(shellEntry) + shell.toLocal8Bit());
    return storage;
}

LaunchResult startDetached(const QByteArray &path, const QString &shell, bool shellOverride, const QString &prefix)
{
    // Prepare byte storage before fork; the child must not call Qt or allocate.
    auto storage = detachedEnvironment(shell, shellOverride);
    std::vector<char *> environment;
    for (auto &entry : storage) environment.push_back(entry.data());
    environment.push_back(nullptr);
    char **const childEnvironment = environment.data();
    char *const argv[] = {const_cast<char *>(path.constData()), nullptr};
    int pidPipe[2];
    if (pipe2(pidPipe, O_CLOEXEC) != 0) {
        qWarning().noquote() << prefix << "launch pipe failed:" << strerror(errno);
        return LaunchResult::Failed;
    }
    int errPipe[2];
    if (pipe2(errPipe, O_CLOEXEC) != 0) {
        const int error = errno;
        close(pidPipe[0]);
        close(pidPipe[1]);
        qWarning().noquote() << prefix << "exec status pipe failed:" << strerror(error);
        return LaunchResult::Failed;
    }
    const pid_t first = fork();
    if (first == 0) {
        close(pidPipe[0]);
        close(errPipe[0]);
        detachedChild(pidPipe[1], errPipe[1], argv, childEnvironment);
    }
    const int forkError = errno;
    close(pidPipe[1]);
    close(errPipe[1]);
    if (first < 0) {
        close(pidPipe[0]);
        close(errPipe[0]);
        qWarning().noquote() << prefix << "fork failed:" << strerror(forkError);
        return LaunchResult::Failed;
    }
    // Reap only the intermediate child. CLOEXEC closes the separate status
    // pipe on success; otherwise the detached child sends the failing errno.
    while (waitpid(first, nullptr, 0) < 0 && errno == EINTR) {}
    pid_t detached = -1;
    const auto pidBytes = readLaunchPipe(pidPipe[0], &detached, sizeof(detached));
    if (!waitForExecStatus(errPipe[0])) {
        close(errPipe[0]);
        // The child is not ours to stop: its PID alone cannot tell a stalled
        // launch from a locker that has just been exec'd.
        qWarning().noquote() << prefix << "detached launch did not report exec status - it may still start";
        return LaunchResult::Unconfirmed;
    }
    int error = 0;
    const auto errorBytes = readLaunchPipe(errPipe[0], &error, sizeof(error));
    if (errorBytes == sizeof(error)) {
        qWarning().noquote() << prefix << "detached launch failed:" << strerror(error);
        return LaunchResult::Failed;
    }
    if (pidBytes != sizeof(detached) || errorBytes != 0) {
        qWarning().noquote() << prefix << "detached launch failed";
        return LaunchResult::Failed;
    }
    qInfo().noquote() << prefix << "started detached PID" << detached;
    return LaunchResult::Started;
}

}

void launchLock(QObject *context, const QDBusConnection &bus, QByteArray commandPath,
                const QString &shellDir, bool shellOverride, QString logPrefix,
                std::function<void(LaunchResult)> finished)
{
    // An unowned systemd name must not be activated on a systemd-less bus.
    auto request = QDBusMessage::createMethodCall("org.freedesktop.DBus", "/org/freedesktop/DBus",
        "org.freedesktop.DBus", "NameHasOwner");
    request << QStringLiteral("org.freedesktop.systemd1");
    AsyncDBus::watch(context, bus.asyncCall(request, BusTimeoutMs),
        [context, bus, path = std::move(commandPath), shellDir, shellOverride,
         prefix = logPrefix + QLatin1Char(':'), finished = std::move(finished)](const QDBusMessage &reply) {
            if (reply.type() == QDBusMessage::ReplyMessage && reply.arguments().value(0).toBool()) {
                const auto launch = projectUnitContext(QProcessEnvironment::systemEnvironment(), shellDir, shellOverride);
                startUnit(context, bus, path, launch, prefix, finished);
            } else {
                finished(startDetached(path, shellDir, shellOverride, prefix));
            }
        });
}

}
