#include "../native/display-sleep.h"

#include <QDir>
#include <QFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QRegularExpression>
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
        QTest::addColumn<QByteArray>("script");
        QTest::addColumn<QByteArray>("warning");
        const QByteArray hyprland("HYPRLAND_INSTANCE_SIGNATURE"), sway("SWAYSOCK");
        const QByteArray lua("dispatch\nhl.dsp.dpms({ action = \"off\" })\n"), legacy("dispatch\ndpms\noff\n");
        const QByteArray output("--\noutput\n*\npower\noff\n");
        const QByteArray refused("DisplaySleep: Hyprland did not accept the request");
        // Replies of Hyprland 0.57 and of 0.54 to the form each does not know.
        QTest::newRow("hyprland-lua") << hyprland << QString("hyprctl") << lua
            << QByteArray("case $2 in hl.*) echo ok;; *) echo 'error: 3 syntax error near off'; exit 7;; esac\n")
            << QByteArray();
        QTest::newRow("hyprland-legacy") << hyprland << QString("hyprctl") << lua + legacy
            << QByteArray("case $2 in dpms) echo ok;; *) echo 'Invalid dispatcher';; esac\n") << QByteArray();
        QTest::newRow("hyprland-refused") << hyprland << QString("hyprctl") << lua + legacy
            << QByteArray("echo 'Invalid dispatcher'\n") << refused;
        QTest::newRow("hyprland-silent") << hyprland << QString("hyprctl") << lua + legacy
            << QByteArray("exit 0\n") << refused;
        QTest::newRow("hyprland-ok-but-failed") << hyprland << QString("hyprctl") << lua + legacy
            << QByteArray("echo ok; exit 6\n") << refused;
        QTest::newRow("sway") << sway << QString("swaymsg") << output << QByteArray("exit 0\n") << QByteArray();
        QTest::newRow("sway-refused") << sway << QString("swaymsg") << output << QByteArray("exit 2\n")
            << QByteArray("DisplaySleep: compositor command failed");
    }

    void commands() {
        QFETCH(QByteArray, environment);
        QFETCH(QString, tool);
        QFETCH(QByteArray, expected);
        QFETCH(QByteArray, script);
        QFETCH(QByteArray, warning);
        QTest::failOnWarning(QRegularExpression(".*"));
        if (!warning.isEmpty()) QTest::ignoreMessage(QtWarningMsg, warning.constData());
        QTemporaryDir dir(QDir::temp().filePath("esc-XXXXXX"));
        QVERIFY(dir.isValid());
        QFile executable(dir.filePath(tool));
        QVERIFY(executable.open(QIODevice::WriteOnly));
        QVERIFY(executable.write("#!/bin/sh\nprintf '%s\\n' \"$@\" >> \"$DISPLAY_SLEEP_TEST_RECORD\"\n" + script) > 0);
        QVERIFY(executable.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        executable.close();
        QFile record(dir.filePath("argv"));
        qputenv(environment.constData(), "test");
        qputenv("PATH", QFile::encodeName(dir.path()));
        qputenv("DISPLAY_SLEEP_TEST_RECORD", QFile::encodeName(record.fileName()));
        DisplaySleep sleep;
        QVERIFY(sleep.requestSleep());
        QVERIFY(!sleep.requestSleep());
        QTRY_VERIFY(!sleep.findChild<QProcess *>());
        QVERIFY(record.open(QIODevice::ReadOnly));
        QCOMPARE(record.readAll(), expected);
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
