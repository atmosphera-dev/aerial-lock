#include "../native/display-sleep.h"

#include <QDir>
#include <QFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <algorithm>
#include <memory>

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

    void outcomeClassification_data() {
        QTest::addColumn<bool>("sent");
        QTest::addColumn<bool>("answered");
        QTest::addColumn<bool>("accepted");
        QTest::addColumn<Aerial::DisplayRequestOutcome>("expected");
        using Outcome = Aerial::DisplayRequestOutcome;
        QTest::newRow("accepted") << true << true << true << Outcome::Accepted;
        QTest::newRow("refused") << true << true << false << Outcome::Refused;
        QTest::newRow("never-sent") << false << false << false << Outcome::Refused;
        QTest::newRow("failed-before-send") << false << true << false << Outcome::Refused;
        QTest::newRow("unanswered") << true << false << false << Outcome::Unknown;
        QTest::newRow("unconfirmed-success") << true << false << true << Outcome::Unknown;
    }

    void outcomeClassification() {
        QFETCH(bool, sent);
        QFETCH(bool, answered);
        QFETCH(bool, accepted);
        QFETCH(Aerial::DisplayRequestOutcome, expected);
        QCOMPARE(Aerial::classifyDisplayRequest(sent, answered, accepted), expected);
    }

    void socketRequest() {
        QTemporaryDir dir(QDir::temp().filePath("esc-XXXXXX"));
        QVERIFY(dir.isValid());
        QLocalServer server;
        QVERIFY(server.listen(dir.filePath("niri.sock")));
        qputenv("NIRI_SOCKET", QFile::encodeName(server.fullServerName()));
        qputenv("PATH", QFile::encodeName(dir.path()));
        DisplaySleep sleep;
        QSignalSpy pending(&sleep, SIGNAL(pendingChanged()));
        QVERIFY(pending.isValid());
        QVERIFY(!sleep.property("pending").toBool());
        QVERIFY(sleep.requestSleep());
        QVERIFY(sleep.property("pending").toBool());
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
        QVERIFY(!sleep.property("pending").toBool());
        QCOMPARE(pending.count(), 2);
        QVERIFY(sleep.property("asleep").toBool());
        QVERIFY(sleep.requestSleep());
        QTRY_VERIFY(server.hasPendingConnections());
        peer = server.nextPendingConnection();
        QTRY_VERIFY(peer->canReadLine());
        QTest::ignoreMessage(QtWarningMsg, "DisplaySleep: niri request timed out");
        QTRY_COMPARE(peer->state(), QLocalSocket::UnconnectedState);
        QVERIFY(!sleep.property("pending").toBool());
        QCOMPARE(pending.count(), 4);
    }

    void commands_data() {
        QTest::addColumn<QByteArray>("environment");
        QTest::addColumn<QString>("tool");
        QTest::addColumn<QByteArray>("expected");
        QTest::addColumn<QByteArray>("script");
        QTest::addColumn<QByteArray>("warning");
        QTest::addColumn<bool>("asleep");
        const QByteArray hyprland("HYPRLAND_INSTANCE_SIGNATURE"), sway("SWAYSOCK");
        const QByteArray lua("dispatch\nhl.dsp.dpms({ action = \"off\" })\n"), legacy("dispatch\ndpms\noff\n");
        const QByteArray output("--\noutput\n*\npower\noff\n");
        const QByteArray refused("DisplaySleep: Hyprland did not accept the request");
        // Replies of Hyprland 0.57 and of 0.54 to the form each does not know.
        QTest::newRow("hyprland-lua") << hyprland << QString("hyprctl") << lua
            << QByteArray("case $2 in hl.*) echo ok;; *) echo 'error: 3 syntax error near off'; exit 7;; esac\n")
            << QByteArray() << true;
        QTest::newRow("hyprland-legacy") << hyprland << QString("hyprctl") << lua + legacy
            << QByteArray("case $2 in dpms) echo ok;; *) echo 'Invalid dispatcher';; esac\n") << QByteArray() << true;
        QTest::newRow("hyprland-refused") << hyprland << QString("hyprctl") << lua + legacy
            << QByteArray("echo 'Invalid dispatcher'\n") << refused << false;
        QTest::newRow("hyprland-silent") << hyprland << QString("hyprctl") << lua
            << QByteArray("exit 0\n") << refused << true;
        QTest::newRow("hyprland-ok-but-failed") << hyprland << QString("hyprctl") << lua
            << QByteArray("echo ok; exit 6\n") << refused << true;
        QTest::newRow("sway") << sway << QString("swaymsg") << output << QByteArray("exit 0\n") << QByteArray() << true;
        QTest::newRow("sway-refused") << sway << QString("swaymsg") << output << QByteArray("exit 2\n")
            << QByteArray("DisplaySleep: compositor command failed") << false;
    }

    void commands() {
        QFETCH(QByteArray, environment);
        QFETCH(QString, tool);
        QFETCH(QByteArray, expected);
        QFETCH(QByteArray, script);
        QFETCH(QByteArray, warning);
        QFETCH(bool, asleep);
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
        QVERIFY(sleep.metaObject()->indexOfProperty("pending") >= 0);
        QVERIFY(sleep.requestSleep());
        QVERIFY(sleep.property("pending").toBool());
        QVERIFY(!sleep.requestSleep());
        QVERIFY(sleep.property("pending").toBool());
        QTRY_VERIFY(!sleep.findChild<QProcess *>());
        QVERIFY(!sleep.property("pending").toBool());
        QCOMPARE(sleep.property("asleep").toBool(), asleep);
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
        QVERIFY(unsupported.metaObject()->indexOfProperty("pending") >= 0);
        QVERIFY(!unsupported.property("pending").toBool());

        DisplaySleep missingTool;
        qputenv("SWAYSOCK", "test");
        QTest::ignoreMessage(QtWarningMsg, "DisplaySleep: swaymsg not found");
        QVERIFY(!missingTool.requestSleep());
        QVERIFY(!missingTool.property("pending").toBool());

        DisplaySleep missingSocket;
        QSignalSpy pending(&missingSocket, SIGNAL(pendingChanged()));
        QVERIFY(pending.isValid());
        qputenv("NIRI_SOCKET", QFile::encodeName(dir.filePath("missing.sock")));
        QTest::ignoreMessage(QtWarningMsg, "DisplaySleep: niri socket failed");
        QVERIFY(missingSocket.requestSleep());
        QTRY_VERIFY(!missingSocket.findChild<QLocalSocket *>());
        QVERIFY(!missingSocket.property("pending").toBool());
        QCOMPARE(pending.count(), 2); // Missing sockets may fail synchronously.
    }

    void adoptAndWakeNiri() {
        qputenv("NIRI_SOCKET", "/not-used");
        DisplaySleep sleep;
        const auto asleep = [&sleep] { return sleep.property("asleep").toBool(); };
        QVERIFY(sleep.metaObject()->indexOfProperty("asleep") >= 0);
        QSignalSpy changes(&sleep, SIGNAL(asleepChanged()));
        QVERIFY(changes.isValid());
        QVERIFY(!asleep());
        QVERIFY(QMetaObject::invokeMethod(&sleep, "requestWake"));
        QVERIFY(!asleep());
        QVERIFY(QMetaObject::invokeMethod(&sleep, "adoptSleep"));
        QVERIFY(asleep());
        QCOMPARE(changes.count(), 1);
        QVERIFY(QMetaObject::invokeMethod(&sleep, "adoptSleep"));
        QVERIFY(asleep());
        QCOMPARE(changes.count(), 1);
        QVERIFY(QMetaObject::invokeMethod(&sleep, "requestWake"));
        QVERIFY(!asleep());
        QCOMPARE(changes.count(), 2);
        QVERIFY(!sleep.findChild<QLocalSocket *>());
    }

    void wakeDuringSleep_data() {
        QTest::addColumn<QByteArray>("reply");
        QTest::addColumn<QByteArray>("warning");
        QTest::addColumn<bool>("reentrant");
        QTest::newRow("accepted") << QByteArray("{\"Ok\":\"Handled\"}\n") << QByteArray() << false;
        QTest::newRow("accepted-reentrant") << QByteArray("{\"Ok\":\"Handled\"}\n") << QByteArray() << true;
        QTest::newRow("refused") << QByteArray("{\"Err\":\"refused\"}\n")
            << QByteArray("DisplaySleep: niri rejected the request") << false;
        QTest::newRow("timed-out") << QByteArray()
            << QByteArray("DisplaySleep: niri request timed out") << false;
    }

    void wakeDuringSleep() {
        QFETCH(QByteArray, reply);
        QFETCH(QByteArray, warning);
        QFETCH(bool, reentrant);
        QTemporaryDir dir(QDir::temp().filePath("wake-XXXXXX"));
        QLocalServer server;
        QVERIFY(server.listen(dir.filePath("niri.sock")));
        qputenv("NIRI_SOCKET", QFile::encodeName(server.fullServerName()));
        DisplaySleep sleep;
        if (reentrant)
            connect(&sleep, &DisplaySleep::asleepChanged, &sleep, [&sleep] {
                if (sleep.asleep()) sleep.requestWake();
            });
        QVERIFY(sleep.metaObject()->indexOfProperty("asleep") >= 0);
        QVERIFY(sleep.requestSleep());
        QTRY_VERIFY(server.hasPendingConnections());
        auto *peer = server.nextPendingConnection();
        QTRY_VERIFY(peer->canReadLine());
        peer->readAll();
        QVERIFY(!sleep.property("asleep").toBool());
        QVERIFY(QMetaObject::invokeMethod(&sleep, "requestWake"));
        if (!warning.isEmpty())
            QTest::ignoreMessage(QtWarningMsg, warning.constData());
        if (!reply.isEmpty()) {
            peer->write(reply);
            peer->flush();
        }
        QTRY_VERIFY(server.hasPendingConnections());
        auto *wake = server.nextPendingConnection();
        QTRY_VERIFY(wake->canReadLine());
        QCOMPARE(wake->readAll(), QByteArray("{\"Action\":{\"PowerOnMonitors\":{}}}\n"));
        wake->write("{\"Ok\":\"Handled\"}\n");
        wake->flush();
        QTRY_VERIFY(!sleep.findChild<QLocalSocket *>());
        QVERIFY(!sleep.property("asleep").toBool());
        QVERIFY(!server.hasPendingConnections());
    }

    void wakeAfterAcceptedNiriSleepUsesInputOnly() {
        QTemporaryDir dir(QDir::temp().filePath("wake-XXXXXX"));
        QLocalServer server;
        QVERIFY(server.listen(dir.filePath("niri.sock")));
        qputenv("NIRI_SOCKET", QFile::encodeName(server.fullServerName()));
        DisplaySleep sleep;
        QVERIFY(sleep.requestSleep());
        QTRY_VERIFY(server.hasPendingConnections());
        auto *peer = server.nextPendingConnection();
        QTRY_VERIFY(peer->canReadLine());
        peer->readAll();
        peer->write("{\"Ok\":\"Handled\"}\n");
        peer->flush();
        QTRY_VERIFY(!sleep.pending());
        QVERIFY(sleep.asleep());
        sleep.requestWake();
        QVERIFY(!sleep.asleep());
        QVERIFY(!sleep.pending());
        QVERIFY(!server.hasPendingConnections());
    }

    void failedQueuedNiriWakeRetries_data() {
        QTest::addColumn<bool>("timeout");
        QTest::newRow("refused") << false;
        QTest::newRow("timed-out") << true;
    }

    void failedQueuedNiriWakeRetries() {
        QFETCH(bool, timeout);
        QTest::failOnWarning(QRegularExpression(".*"));
        QTemporaryDir dir(QDir::temp().filePath("wake-XXXXXX"));
        QLocalServer server;
        QVERIFY(server.listen(dir.filePath("niri.sock")));
        qputenv("NIRI_SOCKET", QFile::encodeName(server.fullServerName()));
        DisplaySleep sleep;
        QVERIFY(sleep.requestSleep());
        QTRY_VERIFY(server.hasPendingConnections());
        auto *off = server.nextPendingConnection();
        QTRY_VERIFY(off->canReadLine());
        off->readAll();
        sleep.requestWake();
        off->write("{\"Ok\":\"Handled\"}\n");
        off->flush();
        QTRY_VERIFY(server.hasPendingConnections());
        auto *wake = server.nextPendingConnection();
        QTRY_VERIFY(wake->canReadLine());
        QCOMPARE(wake->readAll(), QByteArray("{\"Action\":{\"PowerOnMonitors\":{}}}\n"));
        QTest::ignoreMessage(QtWarningMsg, timeout ? "DisplaySleep: niri request timed out"
                                                 : "DisplaySleep: niri rejected the request");
        if (!timeout) {
            wake->write("{\"Err\":\"refused\"}\n");
            wake->flush();
        }
        QTRY_VERIFY(!sleep.pending());
        QVERIFY(sleep.asleep());
        sleep.requestWake();
        QTRY_VERIFY(server.hasPendingConnections());
        auto *retry = server.nextPendingConnection();
        QTRY_VERIFY(retry->canReadLine());
        QCOMPARE(retry->readAll(), QByteArray("{\"Action\":{\"PowerOnMonitors\":{}}}\n"));
        retry->write("{\"Ok\":\"Handled\"}\n");
        retry->flush();
        QTRY_VERIFY(!sleep.pending());
        QVERIFY(!sleep.asleep());
    }

    void wakeCommands_data() {
        QTest::addColumn<QByteArray>("environment");
        QTest::addColumn<QString>("tool");
        QTest::addColumn<QByteArray>("expected");
        QTest::addColumn<QByteArray>("script");
        const QByteArray lua("dispatch\nhl.dsp.dpms({ action = \"on\" })\n");
        const QByteArray legacy("dispatch\ndpms\non\n");
        QTest::newRow("lua") << QByteArray("HYPRLAND_INSTANCE_SIGNATURE") << QString("hyprctl") << lua
            << QByteArray("echo ok\n");
        QTest::newRow("legacy") << QByteArray("HYPRLAND_INSTANCE_SIGNATURE") << QString("hyprctl") << lua + legacy
            << QByteArray("case $2 in dpms) echo ok;; *) echo 'Invalid dispatcher';; esac\n");
        QTest::newRow("sway") << QByteArray("SWAYSOCK") << QString("swaymsg")
            << QByteArray("--\noutput\n*\npower\non\n") << QByteArray("exit 0\n");
    }

    void processWakeDuringSleep_data() {
        QTest::addColumn<QByteArray>("offResult");
        QTest::addColumn<QByteArray>("warning");
        QTest::addColumn<bool>("reentrant");
        QTest::newRow("accepted") << QByteArray("exit 0\n") << QByteArray() << false;
        QTest::newRow("accepted-reentrant") << QByteArray("exit 0\n") << QByteArray() << true;
        QTest::newRow("refused") << QByteArray("exit 2\n")
            << QByteArray("DisplaySleep: compositor command failed") << false;
        QTest::newRow("deadline") << QByteArray("exec /usr/bin/sleep 30\n")
            << QByteArray("DisplaySleep: compositor command timed out") << false;
    }

    void processWakeDuringSleep() {
        QFETCH(QByteArray, offResult);
        QFETCH(QByteArray, warning);
        QFETCH(bool, reentrant);
        QTemporaryDir dir(QDir::temp().filePath("wake-XXXXXX"));
        QFile executable(dir.filePath("swaymsg"));
        QVERIFY(executable.open(QIODevice::WriteOnly));
        executable.write("#!/bin/sh\nprintf '%s\\n' \"$@\" >> \"$DISPLAY_SLEEP_TEST_RECORD\"\n"
                         "if [ \"$5\" = off ]; then\n"
                         "while [ ! -f \"$DISPLAY_SLEEP_TEST_RECORD.ready\" ]; do /usr/bin/sleep .01; done\n"
                         + offResult + "fi\nexit 0\n");
        executable.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        executable.close();
        qputenv("SWAYSOCK", "test");
        qputenv("PATH", QFile::encodeName(dir.path()));
        QFile record(dir.filePath("argv"));
        qputenv("DISPLAY_SLEEP_TEST_RECORD", QFile::encodeName(record.fileName()));
        DisplaySleep sleep;
        if (reentrant) {
            connect(&sleep, &DisplaySleep::asleepChanged, &sleep, [&sleep] {
                if (sleep.asleep())
                    sleep.requestWake();
            });
        }
        QVERIFY(sleep.requestSleep());
        QTRY_VERIFY(record.exists());
        QVERIFY(QMetaObject::invokeMethod(&sleep, "requestWake"));
        QVERIFY(QMetaObject::invokeMethod(&sleep, "requestWake"));
        QVERIFY(!sleep.property("asleep").toBool());
        if (!warning.isEmpty())
            QTest::ignoreMessage(QtWarningMsg, warning.constData());
        QFile ready(dir.filePath("argv.ready"));
        QVERIFY(ready.open(QIODevice::WriteOnly));
        ready.close();
        QTRY_VERIFY(!sleep.findChild<QProcess *>());
        QVERIFY(!sleep.property("asleep").toBool());
        QVERIFY(record.open(QIODevice::ReadOnly));
        QCOMPARE(record.readAll(), QByteArray("--\noutput\n*\npower\noff\n--\noutput\n*\npower\non\n"));
    }

    void wakeCommands() {
        QFETCH(QByteArray, environment);
        QFETCH(QString, tool);
        QFETCH(QByteArray, expected);
        QFETCH(QByteArray, script);
        QTemporaryDir dir(QDir::temp().filePath("wake-XXXXXX"));
        QFile executable(dir.filePath(tool));
        QVERIFY(executable.open(QIODevice::WriteOnly));
        executable.write("#!/bin/sh\nprintf '%s\\n' \"$@\" >> \"$DISPLAY_SLEEP_TEST_RECORD\"\n" + script);
        executable.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        executable.close();
        qputenv(environment.constData(), "test");
        qputenv("PATH", QFile::encodeName(dir.path()));
        QFile record(dir.filePath("argv"));
        qputenv("DISPLAY_SLEEP_TEST_RECORD", QFile::encodeName(record.fileName()));
        DisplaySleep sleep;
        QVERIFY(sleep.metaObject()->indexOfProperty("pending") >= 0);
        QVERIFY(QMetaObject::invokeMethod(&sleep, "adoptSleep"));
        QVERIFY(sleep.property("asleep").toBool());
        QVERIFY(QMetaObject::invokeMethod(&sleep, "requestWake"));
        QVERIFY(sleep.property("pending").toBool());
        QVERIFY(QMetaObject::invokeMethod(&sleep, "requestWake")); // no second in-flight wake.
        QTRY_VERIFY(!sleep.findChild<QProcess *>());
        QVERIFY(!sleep.property("pending").toBool());
        QVERIFY(!sleep.property("asleep").toBool());
        QVERIFY(record.open(QIODevice::ReadOnly));
        QCOMPARE(record.readAll(), expected);
    }

    void failedWakeRetries_data() {
        QTest::addColumn<QByteArray>("first");
        QTest::addColumn<QByteArray>("warning");
        QTest::newRow("refused") << QByteArray("exit 2\n")
            << QByteArray("DisplaySleep: compositor command failed");
        QTest::newRow("deadline") << QByteArray("exec /usr/bin/sleep 30\n")
            << QByteArray("DisplaySleep: compositor command timed out");
        QTest::newRow("crash") << QByteArray("kill -KILL $$\n")
            << QByteArray("DisplaySleep: compositor command failed");
        QTest::newRow("broken-pipe") << QByteArray("kill -PIPE $$\n")
            << QByteArray("DisplaySleep: compositor command failed");
    }

    void failedWakeRetries() {
        QFETCH(QByteArray, first);
        QFETCH(QByteArray, warning);
        QTemporaryDir dir(QDir::temp().filePath("wake-XXXXXX"));
        QFile executable(dir.filePath("swaymsg"));
        const auto write = [&](const QByteArray &script) {
            QVERIFY(executable.open(QIODevice::WriteOnly | QIODevice::Truncate));
            executable.write("#!/bin/sh\n" + script);
            executable.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
            executable.close();
        };
        write(first);
        qputenv("SWAYSOCK", "test");
        qputenv("PATH", QFile::encodeName(dir.path()));
        DisplaySleep sleep;
        QVERIFY(sleep.metaObject()->indexOfProperty("pending") >= 0);
        QVERIFY(QMetaObject::invokeMethod(&sleep, "adoptSleep"));
        QTest::ignoreMessage(QtWarningMsg, warning.constData());
        QVERIFY(QMetaObject::invokeMethod(&sleep, "requestWake"));
        QVERIFY(sleep.property("pending").toBool());
        QTRY_VERIFY(!sleep.findChild<QProcess *>());
        QVERIFY(!sleep.property("pending").toBool());
        QVERIFY(sleep.property("asleep").toBool());
        write("exit 0\n");
        QVERIFY(QMetaObject::invokeMethod(&sleep, "requestWake"));
        QTRY_VERIFY(!sleep.findChild<QProcess *>());
        QVERIFY(!sleep.property("asleep").toBool());
    }

    void releaseSleep_data() {
        QTest::addColumn<QString>("state");
        QTest::addColumn<QByteArray>("form");
        for (const auto *state : {"asleep", "sleep-in-flight", "wake-in-flight", "arming", "at-rest", "called-twice"})
            QTest::newRow(state) << QString(state) << QByteArray("sway");
        QTest::newRow("hyprland-lua") << QString("asleep") << QByteArray("lua");
        QTest::newRow("hyprland-legacy") << QString("asleep") << QByteArray("legacy");
        QTest::newRow("niri-asleep") << QString("asleep") << QByteArray("niri");
    }

    void releaseSleep() {
        QFETCH(QString, state);
        QFETCH(QByteArray, form);
        QTemporaryDir dir(QDir::temp().filePath("release-XXXXXX"));
        QVERIFY(dir.isValid());
        const bool hyprland = form == "lua" || form == "legacy";
        QFile executable(dir.filePath(hyprland ? "hyprctl" : "swaymsg"));
        QVERIFY(executable.open(QIODevice::WriteOnly));
        // No command can finish until AFTER releaseSleep returns and the owner
        // is destroyed. A timeout bounds a failed fixture without timing claims.
        executable.write("#!/bin/bash\n"
                         "printf \"%s\\n\" \"$*\" >> \"$DISPLAY_SLEEP_TEST_RECORD.started\"\n"
                         "while [ ! -f \"$DISPLAY_SLEEP_TEST_RECORD.ready\" ]; do\n"
                         "(( SECONDS < 10 )) || exit 1\n/usr/bin/sleep .01\ndone\n"
                         "printf \"%s\\n\" \"$*\" >> \"$DISPLAY_SLEEP_TEST_RECORD\"\n"
                         "case \"" + form + ":$2\" in lua:hl.*|legacy:dpms|sway:output)\n"
                         "printf \"accepted\\n\" >> \"$DISPLAY_SLEEP_TEST_RECORD.accepted\";; esac\n"
                         "printf \"done\\n\" >> \"$DISPLAY_SLEEP_TEST_RECORD.done\"\n");
        QVERIFY(executable.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        executable.close();
        qputenv(form == "niri" ? "NIRI_SOCKET" : hyprland ? "HYPRLAND_INSTANCE_SIGNATURE" : "SWAYSOCK", "test");
        qputenv("PATH", QFile::encodeName(dir.path()));
        const auto recordPath = dir.filePath("argv");
        qputenv("DISPLAY_SLEEP_TEST_RECORD", QFile::encodeName(recordPath));
        auto sleep = std::make_unique<DisplaySleep>();
        if (state != "arming" && state != "at-rest" && state != "sleep-in-flight")
            sleep->adoptSleep();
        if (state == "sleep-in-flight")
            QVERIFY(sleep->requestSleep());
        if (state == "wake-in-flight")
            sleep->requestWake();
        if (state.endsWith("in-flight")) {
            QTRY_VERIFY(QFile::exists(recordPath + ".started"));
            QVERIFY(sleep->pending());
        }
        // Reentrant and repeated notifications are the same terminal action.
        connect(sleep.get(), &DisplaySleep::asleepChanged, sleep.get(), [&sleep] {
            if (!sleep->asleep())
                QMetaObject::invokeMethod(sleep.get(), "releaseSleep");
        });
        QVERIFY(QMetaObject::invokeMethod(sleep.get(), "releaseSleep"));
        QVERIFY(!sleep->asleep());
        QVERIFY(!sleep->pending());
        QVERIFY(QMetaObject::invokeMethod(sleep.get(), "releaseSleep"));
        QVERIFY(!QFile::exists(recordPath));
        sleep.reset();
        QFile ready(recordPath + ".ready");
        QVERIFY(ready.open(QIODevice::WriteOnly));
        ready.close();
        const bool wake = form != "niri" && state != "arming" && state != "at-rest";
        if (!wake) {
            QVERIFY(!QFile::exists(recordPath + ".started"));
            return;
        }
        const auto read = [](const QString &path) {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly))
                return QByteArray();
            return file.readAll();
        };
        QTRY_COMPARE(read(recordPath + ".done"), hyprland ? QByteArray("done\ndone\n") : QByteArray("done\n"));
        QCOMPARE(read(recordPath + ".accepted"), QByteArray("accepted\n"));
        auto actual = read(recordPath).split('\n');
        actual.removeAll(QByteArray());
        std::sort(actual.begin(), actual.end());
        QList<QByteArray> expected = hyprland
            ? QList<QByteArray>{"dispatch hl.dsp.dpms({ action = \"on\" })", "dispatch dpms on"}
            : QList<QByteArray>{"-- output * power on"};
        std::sort(expected.begin(), expected.end());
        QCOMPARE(actual, expected);
    }

    void releasePendingNiri() {
        QTemporaryDir dir(QDir::temp().filePath("release-XXXXXX"));
        QLocalServer server;
        QVERIFY(server.listen(dir.filePath("niri.sock")));
        qputenv("NIRI_SOCKET", QFile::encodeName(server.fullServerName()));
        DisplaySleep sleep;
        QVERIFY(sleep.requestSleep());
        QTRY_VERIFY(server.hasPendingConnections());
        auto *peer = server.nextPendingConnection();
        QTRY_VERIFY(peer->canReadLine());
        peer->readAll();
        QVERIFY(QMetaObject::invokeMethod(&sleep, "releaseSleep"));
        QVERIFY(!sleep.asleep());
        QVERIFY(!sleep.pending());
        QTRY_COMPARE(peer->state(), QLocalSocket::UnconnectedState);
        QVERIFY(!server.hasPendingConnections()); // niri wakes on release itself.
    }

    void socketOutcome_data() {
        QTest::addColumn<QString>("result");
        QTest::addColumn<bool>("release");
        for (const auto *result : {"timeout", "broken", "refused", "never-sent"})
            for (const bool release : {false, true})
                QTest::newRow(qPrintable(QString("%1-%2").arg(result, release ? "release" : "input")))
                    << QString(result) << release;
    }

    void socketOutcome() {
        QFETCH(QString, result);
        QFETCH(bool, release);
        QTest::failOnWarning(QRegularExpression(".*"));
        QTemporaryDir dir(QDir::temp().filePath("outcome-XXXXXX"));
        QLocalServer server;
        const auto path = dir.filePath("niri.sock");
        if (result != "never-sent")
            QVERIFY(server.listen(path));
        qputenv("NIRI_SOCKET", QFile::encodeName(path));
        const auto warning = result == "timeout" ? "DisplaySleep: niri request timed out"
            : result == "refused" ? "DisplaySleep: niri rejected the request"
            : "DisplaySleep: niri socket failed";
        QTest::ignoreMessage(QtWarningMsg, warning);
        DisplaySleep sleep;
        QVERIFY(sleep.requestSleep());
        if (result != "never-sent") {
            QTRY_VERIFY(server.hasPendingConnections());
            auto *peer = server.nextPendingConnection();
            QTRY_VERIFY(peer->canReadLine()); // The entire request was sent.
            peer->readAll();
            if (result == "broken")
                peer->abort();
            else if (result == "refused") {
                peer->write("{\"Err\":\"refused\"}\n");
                peer->flush();
            }
        }
        QTRY_VERIFY(!sleep.pending());
        const bool unknown = result == "timeout" || result == "broken";
        QCOMPARE(sleep.asleep(), unknown);
        if (release)
            sleep.releaseSleep();
        else
            sleep.requestWake();
        if (unknown && !release) {
            QTRY_VERIFY(server.hasPendingConnections());
            auto *wake = server.nextPendingConnection();
            QTRY_VERIFY(wake->canReadLine());
            QCOMPARE(wake->readAll(), QByteArray("{\"Action\":{\"PowerOnMonitors\":{}}}\n"));
            wake->write("{\"Ok\":\"Handled\"}\n");
            wake->flush();
            QTRY_VERIFY(!sleep.pending());
        }
        QVERIFY(!sleep.asleep());
        QVERIFY(!sleep.pending());
        QVERIFY(!server.hasPendingConnections()); // No duplicate wake; release needs none.
    }

    void processOutcome_data() {
        QTest::addColumn<QString>("result");
        QTest::addColumn<bool>("release");
        QTest::addColumn<bool>("hyprland");
        for (const auto *result : {"timeout", "broken", "crash", "pipe", "refused", "never-sent", "failed-start", "connect-failed"})
            for (const bool release : {false, true})
                for (const bool hyprland : {false, true})
                    QTest::newRow(qPrintable(QString("%1-%2-%3").arg(result,
                        release ? "release" : "input", hyprland ? "hyprland" : "sway")))
                        << QString(result) << release << hyprland;
    }

    void processOutcome() {
        QFETCH(QString, result);
        QFETCH(bool, release);
        QFETCH(bool, hyprland);
        QTest::failOnWarning(QRegularExpression(".*"));
        QTemporaryDir dir(QDir::temp().filePath("outcome-XXXXXX"));
        const auto recordPath = dir.filePath("argv");
        const auto read = [&] {
            QFile record(recordPath);
            return record.open(QIODevice::ReadOnly) ? record.readAll() : QByteArray();
        };
        QFile executable(dir.filePath(hyprland ? "hyprctl" : "swaymsg"));
        if (result != "never-sent") {
            QVERIFY(executable.open(QIODevice::WriteOnly));
            if (result == "failed-start")
                executable.write("#!/does-not-exist\n");
            else {
                const QByteArray off = result == "timeout" ? "exec /usr/bin/sleep 30\n"
                    : result == "broken" ? (hyprland ? "echo \"Couldn't read (6)\"; exit 6\n"
                        : "echo 'Unable to receive IPC response' >&2; exit 1\n")
                    : result == "connect-failed" ? (hyprland ? "echo \"Couldn't connect to socket. (4)\"; exit 4\n"
                        : "echo 'Unable to connect to socket' >&2; exit 1\n")
                    : result == "pipe" ? "kill -PIPE $$\n"
                    : result == "crash" ? "kill -KILL $$\n"
                    : hyprland ? "echo 'error: refused'; exit 7\n" : "exit 2\n";
                executable.write("#!/bin/sh\n"
                    "printf '%s\\n' \"$*\" >> \"$DISPLAY_SLEEP_TEST_RECORD\"\n"
                    "case \"$*\" in *off*)\n" + off + ";; esac\necho ok\n");
            }
            QVERIFY(executable.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
            executable.close();
        }
        qputenv(hyprland ? "HYPRLAND_INSTANCE_SIGNATURE" : "SWAYSOCK", "test");
        qputenv("PATH", QFile::encodeName(dir.path()));
        qputenv("DISPLAY_SLEEP_TEST_RECORD", QFile::encodeName(recordPath));
        const bool unknown = result == "timeout" || result == "broken" || result == "crash" || result == "pipe";
        const auto warning = result == "never-sent"
            ? (hyprland ? "DisplaySleep: hyprctl not found" : "DisplaySleep: swaymsg not found")
            : result == "failed-start" ? "DisplaySleep: compositor command failed to start"
            : result == "timeout" ? "DisplaySleep: compositor command timed out"
            : hyprland ? "DisplaySleep: Hyprland did not accept the request"
            : "DisplaySleep: compositor command failed";
        QTest::ignoreMessage(QtWarningMsg, warning);
        DisplaySleep sleep;
        QCOMPARE(sleep.requestSleep(), result != "never-sent");
        QTRY_VERIFY(!sleep.pending());
        QCOMPARE(sleep.asleep(), unknown);
        const auto offCommands = read().count('\n');
        QCOMPARE(offCommands, result == "never-sent" || result == "failed-start" ? 0
            : hyprland && (result == "refused" || result == "connect-failed") ? 2 : 1);
        if (release)
            sleep.releaseSleep();
        else
            sleep.requestWake();
        if (unknown) {
            QTRY_VERIFY(read().contains("on"));
            QTRY_VERIFY(!sleep.pending());
            QVERIFY(!sleep.asleep());
            QTRY_COMPARE(read().count('\n'), offCommands + (release && hyprland ? 2 : 1));
        } else {
            QVERIFY(!sleep.pending());
            QVERIFY(!sleep.asleep());
            QCOMPARE(read().count('\n'), offCommands);
        }
    }
};

QTEST_GUILESS_MAIN(DisplaySleepProbe)
#include "display-sleep-probe.moc"
