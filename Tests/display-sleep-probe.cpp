#include "../native/display-sleep.h"

#include <QDir>
#include <QFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

using Aerial::DisplaySleep;
using Aerial::SleepTarget;

class DisplaySleepProbe : public QObject {
    Q_OBJECT
    const QByteArray originalPath = qgetenv("PATH");

private slots:
    void init() {
        qunsetenv("NIRI_SOCKET");
        qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
        qunsetenv("SWAYSOCK");
    }

    void cleanup() {
        qputenv("PATH", originalPath);
        qunsetenv("DISPLAY_SLEEP_TEST_RECORD");
    }

    void selection() {
        QProcessEnvironment env;
        QCOMPARE(Aerial::selectSleepTarget(env).kind, SleepTarget::None);
        env.insert("SWAYSOCK", "/sway");
        QCOMPARE(Aerial::selectSleepTarget(env).kind, SleepTarget::Sway);
        env.insert("HYPRLAND_INSTANCE_SIGNATURE", "legacy");
        QCOMPARE(Aerial::selectSleepTarget(env).kind, SleepTarget::Hyprland);
        env.insert("NIRI_SOCKET", "");
        QCOMPARE(Aerial::selectSleepTarget(env).kind, SleepTarget::Hyprland);
        env.insert("NIRI_SOCKET", "/niri");
        const auto chosen = Aerial::selectSleepTarget(env);
        QCOMPARE(chosen.kind, SleepTarget::Niri);
        QCOMPARE(chosen.socketPath, QString("/niri"));
    }

    void socketRequest() {
        QTemporaryDir dir(QDir::temp().filePath("esc-XXXXXX"));
        QVERIFY(dir.isValid());
        QLocalServer server;
        QVERIFY(server.listen(dir.filePath("niri.sock")));
        qputenv("NIRI_SOCKET", QFile::encodeName(server.fullServerName()));
        qputenv("PATH", QFile::encodeName(dir.path()));
        DisplaySleep sleep;
        QVERIFY(sleep.requestSleep());
        QVERIFY(!sleep.requestSleep());
        QTRY_VERIFY(server.hasPendingConnections());
        auto *peer = server.nextPendingConnection();
        QTRY_VERIFY(peer->canReadLine());
        QCOMPARE(peer->readAll(), QByteArray("{\"Action\":{\"PowerOffMonitors\":{}}}\n"));

        // Leave the peer awaiting a reply past the cooldown. The in-flight
        // guard must still retain it, and must also tolerate fragmented JSON.
        QTest::qWait(550);
        QVERIFY(!sleep.requestSleep());
        peer->write("{\"Ok\":");
        peer->flush();
        QVERIFY(!sleep.requestSleep());
        peer->write("\"Handled\"}\n");
        QTRY_COMPARE(peer->state(), QLocalSocket::UnconnectedState);
        QVERIFY(sleep.requestSleep());
        QTRY_VERIFY(server.hasPendingConnections());
        peer = server.nextPendingConnection();
        QTRY_VERIFY(peer->canReadLine());
        QTest::ignoreMessage(QtWarningMsg, "DisplaySleep: niri request timed out");
        QTRY_COMPARE(peer->state(), QLocalSocket::UnconnectedState);
    }

    void commands_data() {
        QTest::addColumn<QByteArray>("environment");
        QTest::addColumn<QString>("tool");
        QTest::addColumn<QByteArray>("expected");
        QTest::newRow("hyprland") << QByteArray("HYPRLAND_INSTANCE_SIGNATURE")
            << QString("hyprctl") << QByteArray("dispatch\ndpms\noff\n");
        QTest::newRow("sway") << QByteArray("SWAYSOCK")
            << QString("swaymsg") << QByteArray("--\noutput\n*\npower\noff\n");
    }

    void commands() {
        QFETCH(QByteArray, environment);
        QFETCH(QString, tool);
        QFETCH(QByteArray, expected);
        QTemporaryDir dir(QDir::temp().filePath("esc-XXXXXX"));
        QVERIFY(dir.isValid());
        QFile executable(dir.filePath(tool));
        QVERIFY(executable.open(QIODevice::WriteOnly));
        QVERIFY(executable.write("#!/bin/sh\nprintf '%s\\n' \"$@\" > \"$DISPLAY_SLEEP_TEST_RECORD\"\n") > 0);
        QVERIFY(executable.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        executable.close();
        QFile record(dir.filePath("argv"));
        qputenv(environment.constData(), "test");
        qputenv("PATH", QFile::encodeName(dir.path()));
        qputenv("DISPLAY_SLEEP_TEST_RECORD", QFile::encodeName(record.fileName()));
        DisplaySleep sleep;
        QVERIFY(sleep.requestSleep());
        QVERIFY(!sleep.requestSleep());
        QTRY_COMPARE(record.size(), expected.size());
        QVERIFY(record.open(QIODevice::ReadOnly));
        QCOMPARE(record.readAll(), expected);
        QTRY_VERIFY(!sleep.findChild<QProcess *>());
    }

    void unavailable() {
        QTemporaryDir dir(QDir::temp().filePath("esc-XXXXXX"));
        QVERIFY(dir.isValid());
        qputenv("PATH", QFile::encodeName(dir.path()));
        DisplaySleep unsupported;
        QTest::ignoreMessage(QtWarningMsg, "DisplaySleep: unsupported compositor");
        QVERIFY(!unsupported.requestSleep());

        DisplaySleep missingTool;
        qputenv("SWAYSOCK", "test");
        QTest::ignoreMessage(QtWarningMsg, "DisplaySleep: swaymsg not found");
        QVERIFY(!missingTool.requestSleep());

        DisplaySleep missingSocket;
        qputenv("NIRI_SOCKET", QFile::encodeName(dir.filePath("missing.sock")));
        QTest::ignoreMessage(QtWarningMsg, "DisplaySleep: niri socket failed");
        QVERIFY(missingSocket.requestSleep());
        QTRY_VERIFY(!missingSocket.findChild<QLocalSocket *>());
    }
};

QTEST_GUILESS_MAIN(DisplaySleepProbe)
#include "display-sleep-probe.moc"
