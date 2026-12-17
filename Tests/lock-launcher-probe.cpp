#include "../common/lock-launcher.h"
#include "../native/session-identity.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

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
        QTest::addColumn<bool>("expected");
        QTest::newRow("missing command") << QStringLiteral("missing") << false;
        QTest::newRow("non-executable command") << QStringLiteral("non-executable") << false;
        QTest::newRow("executable command") << QStringLiteral("/usr/bin/true") << true;
    }

    void detachedExecResult()
    {
        QFETCH(QString, command);
        QFETCH(bool, expected);
        QTemporaryDir fixture;
        QVERIFY(fixture.isValid());
        QFile nonExecutable(fixture.filePath("non-executable"));
        QVERIFY(nonExecutable.open(QIODevice::WriteOnly));
        nonExecutable.close();
        const auto bus = QDBusConnection::sessionBus();
        QVERIFY(bus.isConnected());
        QList<bool> results;
        QObject context;
        const QString path = command.startsWith('/') ? command : fixture.filePath(command);
        Aerial::launchLock(&context, bus, QFile::encodeName(path), {},
                           false, QStringLiteral("lock-launcher-probe"),
                           [&](bool started) { results.append(started); });
        // This observes the launch callback without a supervisor or a grace
        // timer: a child PID alone would report success in the first two rows.
        QTRY_COMPARE(results, QList<bool>{expected});
    }
};

QTEST_GUILESS_MAIN(LockLauncherProbe)
#include "lock-launcher-probe.moc"
