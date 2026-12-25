#include "../common/lock-launcher.h"
#include "../native/session-identity.h"
#include "systemd-peer.h"

#include <QFile>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>
#include <cerrno>
#include <time.h>

using Aerial::LaunchResult;

static bool delayExec = false;

extern "C" int __real_execve(const char *path, char *const argv[], char *const environment[]);

extern "C" int __wrap_execve(const char *path, char *const argv[], char *const environment[])
{
    if (delayExec) {
        // Only the detached fixture child sleeps. It eventually execs true,
        // so neither success nor failure is known when the wait ends.
        timespec delay{3, 0};
        while (nanosleep(&delay, &delay) < 0 && errno == EINTR) {}
    }
    return __real_execve(path, argv, environment);
}

class LockLauncherProbe : public QObject {
    Q_OBJECT

private slots:
    void sessionIdentity_data()
    {
        QTest::addColumn<QByteArray>("display");
        QTest::addColumn<QByteArray>("descriptor");
        QTest::addColumn<QString>("expected");
        QTest::newRow("inherited descriptor only") << QByteArray("") << QByteArray("7") << QString();
        QTest::newRow("default socket") << QByteArray() << QByteArray() << QStringLiteral("/no-runtime/wayland-0");
        QTest::newRow("explicit display") << QByteArray("wayland-2") << QByteArray("7") << QStringLiteral("/no-runtime/wayland-2");
    }

    void sessionIdentity()
    {
        QFETCH(QByteArray, display);
        QFETCH(QByteArray, descriptor);
        QFETCH(QString, expected);
        if (display.isNull()) qunsetenv("WAYLAND_DISPLAY");
        else qputenv("WAYLAND_DISPLAY", display);
        if (descriptor.isNull()) qunsetenv("WAYLAND_SOCKET");
        else qputenv("WAYLAND_SOCKET", descriptor);
        qputenv("XDG_RUNTIME_DIR", "/no-runtime");
        QCOMPARE(sessionSocketPath(), expected);
    }

    void detachedExecResult_data()
    {
        QTest::addColumn<QString>("command");
        QTest::addColumn<LaunchResult>("expected");
        QTest::addColumn<bool>("slow");
        QTest::newRow("missing command") << QStringLiteral("missing") << LaunchResult::Failed << false;
        QTest::newRow("non-executable command") << QStringLiteral("non-executable") << LaunchResult::Failed << false;
        QTest::newRow("executable command") << QStringLiteral("/usr/bin/true") << LaunchResult::Started << false;
        QTest::newRow("stalled before exec") << QStringLiteral("/usr/bin/true") << LaunchResult::Unconfirmed << true;
    }

    void detachedExecResult()
    {
        QFETCH(QString, command);
        QFETCH(LaunchResult, expected);
        QFETCH(bool, slow);
        QTemporaryDir fixture;
        QVERIFY(fixture.isValid());
        QFile nonExecutable(fixture.filePath("non-executable"));
        QVERIFY(nonExecutable.open(QIODevice::WriteOnly));
        nonExecutable.close();
        const auto bus = QDBusConnection::sessionBus();
        QVERIFY(bus.isConnected());
        QList<LaunchResult> results;
        QObject context;
        const QString path = command.startsWith('/') ? command : fixture.filePath(command);
        delayExec = slow;
        const auto reset = qScopeGuard([] { delayExec = false; });
        Aerial::launchLock(&context, bus, QFile::encodeName(path), {},
                           false, QStringLiteral("lock-launcher-probe"),
                           [&](LaunchResult result) { results.append(result); });
        // This observes the launch callback without a supervisor or a grace
        // timer: a child PID alone would report success in the first two rows.
        QTRY_COMPARE(results, QList<LaunchResult>{expected});
    }

    void unitStartResult_data()
    {
        QTest::addColumn<QString>("error");
        QTest::addColumn<LaunchResult>("expected");
        QTest::newRow("refused") << QStringLiteral("org.freedesktop.systemd1.UnitExists") << LaunchResult::Failed;
        QTest::newRow("unanswered") << QString() << LaunchResult::Unconfirmed;
    }

    void unitStartResult()
    {
        QFETCH(QString, error);
        QFETCH(LaunchResult, expected);
        SystemdPeer systemd(error);
        QVERIFY(systemd.claim());
        QList<LaunchResult> results;
        QObject context;
        Aerial::launchLock(&context, QDBusConnection::sessionBus(), "/usr/bin/true", {}, false,
                           QStringLiteral("lock-launcher-probe"),
                           [&](LaunchResult result) { results.append(result); });
        QTRY_COMPARE(results, QList<LaunchResult>{expected});
        QCOMPARE(systemd.requests, 1);
    }
};

QTEST_GUILESS_MAIN(LockLauncherProbe)
#include "lock-launcher-probe.moc"
