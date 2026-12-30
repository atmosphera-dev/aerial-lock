#include "../common/system-monitor-sleep.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QDir>
#include <QTemporaryDir>
#include <QTest>
#include <unistd.h>

using namespace Aerial;

class SystemMonitorSleepTest : public QObject {
    Q_OBJECT
    static void write(const QString &path, const QByteArray &bytes)
    {
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), bytes.size());
    }
    static IdleToolProcess process(const QString &name, const QString &home, QStringList args = {})
    {
        QProcessEnvironment env;
        env.insert("HOME", home);
        env.insert("XDG_CONFIG_HOME", home + "/config");
        env.insert("XDG_STATE_HOME", home + "/state");
        env.insert("XDG_CONFIG_DIRS", home + "/system");
        return {name, args, env};
    }
private slots:
    void commands_data()
    {
        QTest::addColumn<QString>("command");
        QTest::addColumn<bool>("off");
        QTest::newRow("niri") << "niri msg action power-off-monitors" << true;
        QTest::newRow("hyprland") << "hyprctl dispatch dpms off" << true;
        QTest::newRow("lua") << "hyprctl dispatch 'hl.dsp.dpms({ action = \"off\" })'" << true;
        QTest::newRow("lua-disable") << "hyprctl dispatch 'hl.dsp.dpms({ action = \"disable\" })'" << true;
        QTest::newRow("sway") << "swaymsg 'output * power off'" << true;
        QTest::newRow("sway-dpms") << "swaymsg output HDMI-A-1 dpms off" << true;
        QTest::newRow("wlopm") << "wlopm --off '*'" << true;
        QTest::newRow("on") << "hyprctl dispatch dpms on" << false;
        QTest::newRow("resume-only") << "notify-send 'screen off'" << false;
        QTest::newRow("script") << "/home/example/bin/sleep-monitors" << false;
        QTest::newRow("comment") << "# niri msg action power-off-monitors" << false;
        QTest::newRow("comment-separator") << "echo ok # ignored; wlopm --off *" << false;
        QTest::newRow("comment-pipe") << "echo ok # ignored | wlopm --off *" << false;
        QTest::newRow("comment-newline") << "echo ok # ignored; true\nwlopm --off *" << true;
        QTest::newRow("quoted-hash") << "echo '#'; wlopm --off *" << true;
        QTest::newRow("escaped-hash") << "echo \\#; wlopm --off *" << true;
        QTest::newRow("word-hash") << "echo ok#not-comment; wlopm --off *" << true;
        QTest::newRow("nested-comment") << "sh -c 'echo ok # ignored; wlopm --off *'" << false;
        QTest::newRow("echo") << "echo 'hyprctl dispatch dpms off'" << false;
        QTest::newRow("unrelated") << "printf power-off-monitors" << false;
    }
    void commands()
    {
        QFETCH(QString, command); QFETCH(bool, off);
        QCOMPARE(turnsMonitorsOff(command), off);
    }
    void swayidle()
    {
        QCOMPARE(MonitorSleepParsing::swayidle({"-w", "timeout", "900", "niri msg action power-off-monitors"},
            "timeout 600 'swaymsg \"output * power off\"'\ntimeout 60 'loginctl lock-session'\n"), 600);
        QCOMPARE(MonitorSleepParsing::swayidle({}, "# timeout 30 'wlopm --off *'\ntimeout 90 'true' resume 'wlopm --off *'"), 0);
        QCOMPARE(MonitorSleepParsing::swayidle({"timeout", "-1", "wlopm --off *"}, "timeout bad 'wlopm --off *'"), 0);
    }
    void hypridle()
    {
        QCOMPARE(MonitorSleepParsing::hypridle(
            "$off = hyprctl dispatch dpms off\nlistener {\n timeout = 600\n on-timeout = $off\n}\n"
            "listener {\n timeout = 60\n on-timeout = loginctl lock-session\n on-resume = $off\n}\n"
            "listener {\n timeout = 900\n on-timeout = wlopm --off '*'\n}\n"), 600);
        QCOMPARE(MonitorSleepParsing::hypridle("listener {\n timeout = 60\n on-timeout = $undefined\n}"), 0);
        QCOMPARE(MonitorSleepParsing::hypridle("listener {\n timeout = 60\n on-timeout = hyprctl dispatch dpms off\n"), 0);
    }
    void hypridleUnclosedAfterMatch()
    {
        QCOMPARE(MonitorSleepParsing::hypridle(
            "listener {\n timeout = 600\n on-timeout = hyprctl dispatch dpms off\n}\n"
            "listener {\n timeout = 900\n on-timeout = true\n"), 0);
    }
    void malformedSwayidleFile_data()
    {
        QTest::addColumn<QString>("contents");
        QTest::newRow("unterminated") << "timeout 30 'unterminated\ntimeout 600 'wlopm --off *'\n";
        QTest::newRow("trailing-escape") << "timeout 30 true\\\ntimeout 600 'wlopm --off *'\n";
        QTest::newRow("unknown-before") << "unknown 30 true\ntimeout 600 'wlopm --off *'\n";
        QTest::newRow("unknown-after") << "timeout 600 'wlopm --off *'\nunknown true\n";
        QTest::newRow("shell-operator") << "timeout 30 true; true\ntimeout 600 'wlopm --off *'\n";
        QTest::newRow("missing-command") << "timeout 30\ntimeout 600 'wlopm --off *'\n";
    }
    void malformedSwayidleFile()
    {
        QFETCH(QString, contents);
        QCOMPARE(MonitorSleepParsing::swayidle({}, contents), 0);
        // File validity and command-line observations are independent.
        QCOMPARE(MonitorSleepParsing::swayidle({"timeout", "900", "wlopm --off *"}, contents), 900);
    }
    void shellIdle()
    {
        const QJsonObject idle{{"enabled", true}, {"screenOffTimeout", 600},
            {"customCommands", R"([{"timeout":120,"command":"wlopm --off *"},{"timeout":30,"resumeCommand":"wlopm --off *"}])"}};
        QCOMPARE(MonitorSleepParsing::shellIdle({{"idle", idle}}), 120);
        auto disabled = idle; disabled["enabled"] = false;
        QCOMPARE(MonitorSleepParsing::shellIdle({{"idle", disabled}}), 0);
        QCOMPARE(MonitorSleepParsing::shellIdle({{"idle", QJsonObject{{"enabled", true}, {"screenOffTimeout", 0}}}}), 0);
        QCOMPARE(MonitorSleepParsing::shellIdle({}), 0); // idle is disabled by default
    }
    void dankPower()
    {
        const QJsonObject data{{"acMonitorTimeout", 900}, {"batteryMonitorTimeout", 300}, {"acPostLockMonitorTimeout", 15}};
        QCOMPARE(MonitorSleepParsing::dank(data, false), 900);
        QCOMPARE(MonitorSleepParsing::dank(data, true), 300);
        QCOMPARE(MonitorSleepParsing::dank({{"acPostLockMonitorTimeout", 15}}, false), 0);
    }
    void caelestia()
    {
        QCOMPARE(MonitorSleepParsing::caelestia({}), 300);
        QCOMPARE(MonitorSleepParsing::caelestia(QJsonDocument::fromJson(
            R"({"general":{"idle":{"timeouts":[{"timeout":100,"idleAction":"lock"},{"timeout":200,"idleAction":"dpms off"},{"timeout":60,"enabled":false,"idleAction":"dpms off"}]}}})").object()), 200);
        QCOMPARE(MonitorSleepParsing::caelestia(QJsonDocument::fromJson(
            R"({"general":{"idle":{"timeouts":[]}}})").object()), 0);
        QCOMPARE(MonitorSleepParsing::caelestia(QJsonDocument::fromJson(
            R"({"general":{"idle":{"timeouts":[{"idleAction":"dpms off"}]}}})").object()), 300);
        QCOMPARE(MonitorSleepParsing::caelestia(QJsonDocument::fromJson(
            R"({"general":{"idle":{"timeouts":[{"timeout":60,"idleAction":"niri msg action power-off-monitors"}]}}})").object()), 0);
        QCOMPARE(MonitorSleepParsing::caelestia(QJsonDocument::fromJson(
            R"({"general":{"idle":{"timeouts":[{"timeout":60,"idleAction":["niri","msg","action","power-off-monitors"]}]}}})").object()), 60);
    }
    void processScoping()
    {
        QTemporaryDir dir;
        QProcessEnvironment scanner;
        scanner.insert("WAYLAND_DISPLAY", "wayland-1");
        scanner.insert("XDG_RUNTIME_DIR", "/run/user/fixture");
        const auto put = [&](const QString &pid, const QByteArray &command, const QByteArray &display) {
            write(dir.path() + "/" + pid + "/cmdline", command);
            write(dir.path() + "/" + pid + "/environ", QByteArray("HOME=/fixture") + '\0'
                + "XDG_RUNTIME_DIR=/run/user/fixture" + '\0' + "WAYLAND_DISPLAY=" + display + '\0');
        };
        put("10", QByteArray("/usr/bin/swayidle") + '\0' + "timeout" + '\0' + "600" + '\0' + "wlopm --off *" + '\0', "wayland-1");
        put("11", QByteArray("/usr/bin/hypridle") + '\0', "wayland-2");
        put("12", QByteArray("/usr/bin/unrelated") + '\0', "wayland-1");
        auto found = runningIdleTools(dir.path(), getuid(), scanner);
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.first().name, "swayidle");
        QCOMPARE(found.first().environment.value("HOME"), "/fixture");
        QVERIFY(runningIdleTools(dir.path(), getuid() + 1, scanner).isEmpty());
        put("13", QByteArray("/nix/store/bin/.quickshell-wrapped") + '\0' + "-c" + '\0' + "caelestia" + '\0', "wayland-1");
        put("14", QByteArray("/usr/bin/swayidle") + '\0' + "timeout" + '\0' + "90" + '\0' + "wlopm --off *" + '\0', "");
        found = runningIdleTools(dir.path(), getuid(), scanner);
        QCOMPARE(found.size(), 2); // Unset display means wayland-0, not every session.
        QCOMPARE(found[1].name, ".quickshell-wrapped");
        write(dir.path() + "/14/environ", {});
        QCOMPARE(runningIdleTools(dir.path(), getuid(), scanner).size(), 2);
    }
    void processFiles()
    {
        QTemporaryDir dir;
        auto p = process("swayidle", dir.path(), {"-C", dir.path() + "/idle.conf"});
        write(dir.path() + "/idle.conf", "timeout 800 'wlopm --off *'\n");
        auto found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->tool, "swayidle"); QCOMPARE(found->seconds, 800);
        p.arguments = {"-C", dir.filePath("absent.conf"), "timeout", "60", "loginctl lock-session"};
        QVERIFY(!findSystemMonitorSleep({p}, false)); // explicit config isolates the negative case
        p.arguments = {"timeout", "60", "loginctl lock-session"};
        write(dir.path() + "/config/swayidle/config", "timeout 600 'niri msg action power-off-monitors'\n");
        found = findSystemMonitorSleep({p}, false); QVERIFY(found); QCOMPARE(found->seconds, 600);
    }
    void processEmptyOperands_data()
    {
        QTest::addColumn<QByteArray>("operands");
        QTest::addColumn<QStringList>("expected");
        QTest::newRow("interior") << QByteArray("-C\0\0timeout\0" "600\0true\0", 21)
            << QStringList{"-C", "", "timeout", "600", "true"};
        QTest::newRow("final-empty") << QByteArray("-C\0\0", 4) << QStringList{"-C", ""};
        QTest::newRow("unterminated-final") << QByteArray("-C\0", 3) + "config" << QStringList{"-C", "config"};
    }
    void processEmptyOperands()
    {
        QFETCH(QByteArray, operands); QFETCH(QStringList, expected);
        QTemporaryDir dir;
        QProcessEnvironment scanner;
        scanner.insert("XDG_RUNTIME_DIR", "/run/user/fixture");
        write(dir.filePath("10/cmdline"), QByteArray("/usr/bin/swayidle") + '\0' + operands);
        write(dir.filePath("10/environ"), QByteArray("XDG_RUNTIME_DIR=/run/user/fixture") + '\0');
        const auto found = runningIdleTools(dir.path(), getuid(), scanner);
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.first().arguments, expected);
    }
    void processSocketPaths_data()
    {
        QTest::addColumn<QString>("scannerDisplay");
        QTest::addColumn<QString>("toolDisplay");
        QTest::addColumn<QString>("toolRuntime");
        QTest::addColumn<bool>("scannerFd");
        QTest::addColumn<bool>("toolFd");
        QTest::addColumn<bool>("matches");
        QTest::newRow("relative-absolute") << "wayland-1" << "/run/user/fixture/wayland-1" << "/run/user/fixture" << false << false << true;
        QTest::newRow("absolute-relative") << "/run/user/fixture/wayland-1" << "wayland-1" << "/run/user/fixture" << false << false << true;
        QTest::newRow("default-scanner") << "" << "wayland-0" << "/run/user/fixture" << false << false << true;
        QTest::newRow("default-tool") << "wayland-0" << "" << "/run/user/fixture" << false << false << true;
        QTest::newRow("default-both") << "" << "" << "/run/user/fixture" << false << false << true;
        QTest::newRow("default-different-session") << "wayland-1" << "" << "/run/user/fixture" << false << false << false;
        QTest::newRow("different-runtime") << "wayland-1" << "wayland-1" << "/run/user/other" << false << false << false;
        QTest::newRow("default-different-runtime") << "" << "wayland-0" << "/run/user/other" << false << false << false;
        QTest::newRow("scanner-fd-unknown") << "" << "wayland-1" << "/run/user/other" << true << false << true;
        QTest::newRow("tool-fd-unknown") << "wayland-1" << "" << "/run/user/other" << false << true << true;
        QTest::newRow("normalized-path") << "wayland-1" << "/run/user/fixture/./wayland-1" << "/run/user/fixture" << false << false << true;
    }
    void processSocketPaths()
    {
        QFETCH(QString, scannerDisplay); QFETCH(QString, toolDisplay); QFETCH(QString, toolRuntime);
        QFETCH(bool, scannerFd); QFETCH(bool, toolFd); QFETCH(bool, matches);
        QTemporaryDir dir;
        QProcessEnvironment scanner;
        scanner.insert("XDG_RUNTIME_DIR", "/run/user/fixture");
        if (!scannerDisplay.isEmpty()) scanner.insert("WAYLAND_DISPLAY", scannerDisplay);
        if (scannerFd) scanner.insert("WAYLAND_SOCKET", "7");
        auto environ = QByteArray("XDG_RUNTIME_DIR=") + toolRuntime.toUtf8() + '\0';
        if (!toolDisplay.isEmpty()) environ += "WAYLAND_DISPLAY=" + toolDisplay.toUtf8() + '\0';
        if (toolFd) environ += QByteArray("WAYLAND_SOCKET=8") + '\0';
        write(dir.filePath("10/cmdline"), QByteArray("/usr/bin/swayidle") + '\0');
        write(dir.filePath("10/environ"), environ);
        QCOMPARE(runningIdleTools(dir.path(), getuid(), scanner).size(), matches ? 1 : 0);
    }
    void hypridleIncludes()
    {
        QTemporaryDir dir;
        auto p = process("hypridle", dir.path());
        write(dir.path() + "/config/hypr/hypridle.conf",
            "$seconds = 700\nsource = included/*.conf\n");
        write(dir.path() + "/config/hypr/included/monitor.conf",
            "source = ../hypridle.conf\nlistener {\n timeout = $seconds\n on-timeout = hyprctl dispatch dpms off\n}\n");
        const auto found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->seconds, 700);
    }
    void shellPathsAndPrecedence()
    {
        QTemporaryDir dir;
        auto p = process("qs", dir.path(), {"-c", "atmosphera"});
        p.environment.insert("ATMOSPHERA_CONFIG_DIR", dir.path() + "/profile");
        write(dir.path() + "/profile/settings.json", R"({"idle":{"enabled":true,"screenOffTimeout":600}})");
        write(dir.path() + "/profile/settings/idle.json", R"({"enabled":true,"screenOffTimeout":180})");
        auto found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->tool, "Atmosphera"); QCOMPARE(found->seconds, 180);
        write(dir.path() + "/profile/settings/idle.json", R"({"enabled":false})");
        QVERIFY(!findSystemMonitorSleep({p}, false));
        p.arguments = {"-c", "unrelated"};
        QVERIFY(!findSystemMonitorSleep({p}, false));
    }
    void dmsLayering()
    {
        QTemporaryDir dir;
        auto p = process("quickshell", dir.path(), {"-p", "/usr/share/quickshell/dms/shell.qml"});
        write(dir.path() + "/config/dms/settings.json", R"({"acMonitorTimeout":600,"batteryMonitorTimeout":120})");
        write(dir.path() + "/config/dms/config.d/90-power.json", R"({"acMonitorTimeout":0})");
        QVERIFY(!findSystemMonitorSleep({p}, false));
        const auto found = findSystemMonitorSleep({p}, true);
        QVERIFY(found); QCOMPARE(found->seconds, 120);
    }
    void noctaliaToml()
    {
        QTemporaryDir dir;
        auto p = process("noctalia", dir.path());
        write(dir.path() + "/config/noctalia/config.toml",
            "[idle.behavior.screen-off]\ntimeout = 660\naction = \"screen_off\"\n");
        auto found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->tool, "Noctalia"); QCOMPARE(found->seconds, 660);
        write(dir.path() + "/state/noctalia/settings.toml", "[idle.behavior.screen-off]\nenabled = false\n");
        QVERIFY(!findSystemMonitorSleep({p}, false));
    }
    void malformedAndBounds()
    {
        QTemporaryDir dir;
        auto p = process("qs", dir.path(), {"-c", "caelestia"});
        write(dir.path() + "/config/caelestia/shell.json", "{broken");
        QVERIFY(!findSystemMonitorSleep({p}, false));
        write(dir.path() + "/config/caelestia/shell.json", QByteArray(1024 * 1024 + 1, ' '));
        QVERIFY(!findSystemMonitorSleep({p}, false));
        p = process("swayidle", dir.path(), {"-C", dir.filePath("absent.conf"), "timeout", "999999999999", "wlopm --off *"});
        QVERIFY(!findSystemMonitorSleep({p}, false));
    }
    void malformedIdle_data()
    {
        QTest::addColumn<QString>("tool");
        QTest::addColumn<QByteArray>("json");
        QTest::newRow("caelestia-general") << "caelestia" << QByteArray(R"({"general":false})");
        QTest::newRow("caelestia-idle") << "caelestia" << QByteArray(R"({"general":{"idle":"bad"}})");
        QTest::newRow("caelestia-enabled") << "caelestia" << QByteArray(R"({"general":{"idle":{"timeouts":[{"enabled":"bad","timeout":60,"idleAction":"dpms off"}]}}})");
        QTest::newRow("caelestia-timeout") << "caelestia" << QByteArray(R"({"general":{"idle":{"timeouts":[{"timeout":"60","idleAction":"dpms off"}]}}})");
        QTest::newRow("atmosphera-number") << "atmosphera" << QByteArray(R"({"idle":{"enabled":true,"screenOffTimeout":"60"}})");
        QTest::newRow("dms-number") << "dms" << QByteArray(R"({"acMonitorTimeout":"60"})");
    }
    void malformedIdle()
    {
        QFETCH(QString, tool); QFETCH(QByteArray, json);
        const auto settings = QJsonDocument::fromJson(json).object();
        const int seconds = tool == "caelestia" ? MonitorSleepParsing::caelestia(settings)
            : tool == "dms" ? MonitorSleepParsing::dank(settings, false) : MonitorSleepParsing::shellIdle(settings);
        QCOMPARE(seconds, 0);
    }
    void shellFileFailuresAndCustomPaths()
    {
        QTemporaryDir dir;
        for (const auto &name : {"atmosphera", "noctalia", "dms", "caelestia"}) {
            auto p = process("qs", dir.path(), {"-c", name});
            const auto path = dir.filePath(QString("config/") + name + (QString(name) == "caelestia" ? "/shell.json" : "/settings.json"));
            if (QString(name) != "caelestia") QVERIFY(!findSystemMonitorSleep({p}, false));
            else { const auto found = findSystemMonitorSleep({p}, false); QVERIFY(found); QCOMPARE(found->seconds, 300); }
            write(path, "{broken");
            QVERIFY(!findSystemMonitorSleep({p}, false));
            write(path, QByteArray(1024 * 1024 + 1, ' '));
            QVERIFY(!findSystemMonitorSleep({p}, false));
            QVERIFY(QFile::remove(path));
        }
        auto p = process("qs", dir.path(), {"-c", "noctalia-shell"});
        p.environment.insert("NOCTALIA_SETTINGS_FILE", dir.filePath("private-settings.json"));
        write(dir.filePath("private-settings.json"), R"({"idle":{"enabled":true,"screenOffTimeout":45}})");
        auto found = findSystemMonitorSleep({p}, false); QVERIFY(found); QCOMPARE(found->seconds, 45);
        p = process("qs", dir.path(), {"-c", "atmosphera"});
        write(dir.filePath("config/atmosphera/settings.json"), R"({"idle":{"enabled":true,"screenOffTimeout":90}})");
        write(dir.filePath("config/atmosphera/settings/idle.json"), "{broken");
        QVERIFY(!findSystemMonitorSleep({p}, false));
        p = process("qs", dir.path(), {"-c", "dms"});
        write(dir.filePath("config/dms/settings.json"), R"({"acMonitorTimeout":90})");
        write(dir.filePath("config/dms/config.d/bad.json"), "{broken");
        QVERIFY(!findSystemMonitorSleep({p}, false));
    }
    void quickshellSelectors_data()
    {
        QTest::addColumn<QString>("exe");
        QTest::addColumn<QStringList>("args");
        QTest::addColumn<QString>("envKey");
        QTest::addColumn<QString>("envValue");
        QTest::newRow("name") << ".quickshell-wrapped" << QStringList{} << "QS_CONFIG_NAME" << "caelestia";
        QTest::newRow("path") << "qs" << QStringList{} << "QS_CONFIG_PATH" << "/usr/share/caelestia-shell/shell.qml";
        QTest::newRow("noctalia-package") << "quickshell" << QStringList{"-p", "/usr/share/noctalia-shell/shell.qml"} << "" << "";
        QTest::newRow("cli-wins") << "qs" << QStringList{"-c", "caelestia-shell"} << "QS_CONFIG_NAME" << "unrelated";
        QTest::newRow("manifest") << "qs" << QStringList{"-c", "mine"} << "QS_MANIFEST" << "manifest.conf";
    }
    void quickshellSelectors()
    {
        QFETCH(QString, exe); QFETCH(QStringList, args); QFETCH(QString, envKey); QFETCH(QString, envValue);
        QTemporaryDir dir;
        auto p = process(exe, dir.path(), args);
        write(dir.filePath("config/noctalia/settings.json"), R"({"idle":{"enabled":true,"screenOffTimeout":300}})");
        write(dir.filePath("manifest.conf"), "mine = /usr/share/caelestia-shell/shell.qml\n");
        if (!envKey.isEmpty()) p.environment.insert(envKey, envKey == "QS_MANIFEST" ? dir.filePath(envValue) : envValue);
        const auto found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->seconds, 300);
    }
    void hypridleSearchPaths()
    {
        QTemporaryDir dir;
        auto p = process("hypridle", dir.path());
        const QByteArray contents = "listener {\n timeout = 810\n on-timeout = hyprctl dispatch dpms off\n}\n";
        write(dir.filePath("system/hypr/hypridle.conf"), contents);
        auto found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->seconds, 810);
        write(dir.filePath(".config/hypr/hypridle.conf"), QByteArray(contents).replace("810", "720"));
        found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->seconds, 720);
        write(dir.filePath("config/hypr/hypridle.conf"), QByteArray(contents).replace("810", "630"));
        found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->seconds, 630);
    }
    void noctaliaLayersAndRejectedSyntax()
    {
        QTemporaryDir dir;
        auto p = process("noctalia", dir.path());
        const QByteArray base = "[idle.behavior.screen-off]\ntimeout = 900\naction = \"screen_off\"\n";
        write(dir.filePath("system/noctalia/base.toml"), base);
        write(dir.filePath("config/noctalia/profiles/base.toml"), QByteArray(base).replace("900", "700"));
        write(dir.filePath("config/noctalia/00-entry.toml"),
            "[include]\nautoload = false\nfiles = [\n 'profiles/base.toml',\n]\n[idle.behavior.screen-off]\ntimeout = 600\n");
        write(dir.filePath("config/noctalia/99-ignored.toml"), "[idle.behavior.screen-off]\nenabled = false\n");
        auto found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->seconds, 600);
        write(dir.filePath("state/noctalia/settings.toml"), "[idle.behavior.screen-off]\ntimeout = 90\n");
        found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->seconds, 90);
        for (const auto &invalid : {
            QByteArray("[idle.behavior.screen-off]\nenabled = garbage\n"),
            QByteArray("[idle.behavior.screen-off]\nenabled = \"yes\"\n"),
            QByteArray("[idle.behavior.screen-off]\ntimeout = \"60\"\n"),
            QByteArray("[idle]\nbehavior = { screen-off = { timeout = 60, action = 'screen_off' } }\n"),
            QByteArray("[[idle.behavior]]\ntimeout = 60\naction = 'screen_off'\n"),
            QByteArray("[idle.behavior.screen-off]\naction = \"\"\"screen_off\"\"\"\n"),
            QByteArray("[idle]\nbehavior = false\n")}) {
            write(dir.filePath("state/noctalia/settings.toml"), invalid);
            QVERIFY2(!findSystemMonitorSleep({p}, false), invalid.constData());
        }
    }
    void noctaliaStateIsReadAgainAfterIncludes()
    {
        QTemporaryDir dir;
        auto p = process("noctalia", dir.path());
        write(dir.filePath("config/noctalia/config.toml"),
            "[include]\nfiles = ['../../state/noctalia/settings.toml']\n"
            "[idle.behavior.screen-off]\ntimeout = 600\naction = 'screen_off'\n");
        write(dir.filePath("state/noctalia/settings.toml"), "[idle.behavior.screen-off]\ntimeout = 120\n");
        const auto found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->seconds, 120);
    }
    void noctaliaBehaviorDefaults_data()
    {
        QTest::addColumn<QByteArray>("extra");
        QTest::newRow("disabled-without-timeout") << QByteArray("[idle.behavior.suspend]\nenabled = false\n");
        QTest::newRow("default-zero") << QByteArray("[idle.behavior.suspend]\naction = 'suspend'\n");
        QTest::newRow("explicit-zero") << QByteArray("[idle.behavior.suspend]\ntimeout = 0\naction = 'suspend'\n");
        // Noctalia v5.8.0 application_ui.cpp:358-377 sets locked state only
        // from its own lock screen hooks, never from Aerial's session lock.
        QTest::newRow("locked-only-does-not-apply-under-aerial")
            << QByteArray("[idle.behavior.locked-only]\nlocked_timeout = 30\naction = 'screen_off'\n");
    }
    void noctaliaBehaviorDefaults()
    {
        QFETCH(QByteArray, extra);
        QTemporaryDir dir;
        auto p = process("noctalia", dir.path());
        write(dir.filePath("config/noctalia/config.toml"),
            "[idle.behavior.screen-off]\ntimeout = 600\naction = 'screen_off'\n" + extra);
        const auto found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->seconds, 600);
    }
    void noctaliaDuplicateTables()
    {
        QTemporaryDir dir;
        auto p = process("noctalia", dir.path());
        const QByteArray base = "[idle.behavior.screen-off]\ntimeout = 600\naction = 'screen_off'\n";
        write(dir.filePath("config/noctalia/config.toml"), base + "[idle.behavior.screen-off]\nenabled = true\n");
        QVERIFY(!findSystemMonitorSleep({p}, false));
        write(dir.filePath("config/noctalia/config.toml"), base);
        write(dir.filePath("config/noctalia/override.toml"), "[idle.behavior.screen-off]\ntimeout = 120\n");
        const auto found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->seconds, 120);
    }
    void noctaliaUnrelatedValues_data()
    {
        QTest::addColumn<QByteArray>("extra");
        QTest::newRow("array") << QByteArray("[bar.main]\nstart = [\n 'clock', # ] ignored\n \"tray[\",\n]\n");
        QTest::newRow("nested-array") << QByteArray("[bar.main]\nstart = [\n ['clock'],\n { label = 'a]#b', nested = [1, 2] },\n]\n");
        QTest::newRow("inline-table") << QByteArray("[bar.main]\nstyle = { color = 'red', flags = [true, false] }\n");
        QTest::newRow("array-tables") << QByteArray("[[shell.session.actions]]\naction = 'lock'\n[[shell.session.actions]]\naction = 'logout'\n");
        QTest::newRow("multiline-literal") << QByteArray("[shell]\ncommand = '''\n[not.a.table]\n{{ unbalanced # and \"quotes\"\n'''\n");
        QTest::newRow("multiline-basic") << QByteArray("[shell]\ncommand = \"\"\"\n[not.a.table]\n{{ unbalanced # and \\\"quotes\\\"\n\"\"\"\n");
        QTest::newRow("behavior-order") << QByteArray("[idle]\nbehavior_order = [\n 'screen-off',\n 'lock',\n]\n");
        QTest::newRow("idle-inline") << QByteArray("[idle]\nfuture = { flags = [true, false] }\n");
        QTest::newRow("include-inline") << QByteArray("[include]\nfuture = { paths = ['a', 'b'] }\n");
        QTest::newRow("behavior-array") << QByteArray("[idle.behavior.other]\nfuture = [1, 2]\n");
        QTest::newRow("idle-array-tables") << QByteArray("[[idle.future]]\nvalue = [1, 2]\n[[idle.future]]\nvalue = [3]\n");
        QTest::newRow("include-array-tables") << QByteArray("[[include.future]]\nvalue = { path = 'a' }\n");
        QTest::newRow("behavior-array-tables") << QByteArray("[[idle.behavior.screen-off.future]]\nvalue = [1, 2]\n");
        QTest::newRow("idle-multiline") << QByteArray("[idle]\nfuture = '''\nnot a setting [\n'''\n");
        QTest::newRow("include-multiline") << QByteArray("[include]\nfuture = \"\"\"\nnot a setting {\n\"\"\"\n");
        QTest::newRow("prefixes") << QByteArray("idle_future = [1]\ninclude_future = { flag = true }\n");
        QTest::newRow("quoted-monitor-table") << QByteArray("[bar.main.monitor.\"Dell Inc. = # ] U2720Q\"]\nstart = ['clock']\n");
        QTest::newRow("quoted-key") << QByteArray("\"a.b = # ] key with spaces\" = { flags = [true] }\n");
        QTest::newRow("quoted-table-and-key") << QByteArray("[plugin_settings.'a.b = # ] plugin']\n'a.b = # ] key with spaces' = [1, 2]\n");
        QTest::newRow("quoted-root-is-not-a-path") << QByteArray("\"idle.behavior.screen-off\" = { enabled = false }\n");
    }
    void noctaliaUnrelatedValues()
    {
        QFETCH(QByteArray, extra);
        QTemporaryDir dir;
        auto p = process("noctalia", dir.path());
        const QByteArray idle = "[idle.behavior.screen-off]\ntimeout = 600\naction = 'screen_off'\n";
        for (const auto &contents : {extra + idle, idle + extra}) {
            write(dir.filePath("config/noctalia/config.toml"), contents);
            const auto found = findSystemMonitorSleep({p}, false);
            QVERIFY2(found, contents.constData()); QCOMPARE(found->seconds, 600);
        }
    }
    void noctaliaFullConfiguration()
    {
        QTemporaryDir dir;
        auto p = process("noctalia", dir.path());
        const auto fixture = QFINDTESTDATA("fixtures/noctalia-full.toml");
        QVERIFY(!fixture.isEmpty());
        QFile file(fixture);
        QVERIFY(file.open(QIODevice::ReadOnly));
        write(dir.filePath("config/noctalia/config.toml"), file.readAll());
        const auto found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->seconds, 660);
    }
    void noctaliaReleasedSettings()
    {
        QTemporaryDir dir;
        auto p = process("noctalia", dir.path());
        // Unmodified settings.toml written by Noctalia v5.8.0's config-set IPC.
        const auto fixture = QFINDTESTDATA("fixtures/noctalia-5.8.0-settings.toml");
        QVERIFY(!fixture.isEmpty());
        QFile file(fixture);
        QVERIFY(file.open(QIODevice::ReadOnly));
        write(dir.filePath("state/noctalia/settings.toml"), file.readAll());
        const auto found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->tool, "Noctalia"); QCOMPARE(found->seconds, 600);
    }
    void noctaliaReadFieldsRejectUnsupported_data()
    {
        QTest::addColumn<QByteArray>("overlay");
        QTest::newRow("idle-inline") << QByteArray("idle = { behavior = {} }\n");
        QTest::newRow("behavior-inline") << QByteArray("[idle]\nbehavior = {}\n");
        QTest::newRow("named-behavior-inline") << QByteArray("[idle.behavior]\nscreen-off = { enabled = false }\n");
        QTest::newRow("include-inline") << QByteArray("include = { files = [] }\n");
        QTest::newRow("idle-array-tables") << QByteArray("[[idle]]\nfuture = true\n");
        QTest::newRow("behavior-array-tables") << QByteArray("[[idle.behavior]]\nfuture = true\n");
        QTest::newRow("named-behavior-array-tables") << QByteArray("[[idle.behavior.screen-off]]\nfuture = true\n");
        QTest::newRow("include-array-tables") << QByteArray("[[include]]\nfuture = true\n");
        QTest::newRow("enabled-array") << QByteArray("[idle.behavior.screen-off]\nenabled = [true]\n");
        QTest::newRow("timeout-inline") << QByteArray("[idle.behavior.screen-off]\ntimeout = { seconds = 60 }\n");
        QTest::newRow("locked-timeout-string") << QByteArray("[idle.behavior.screen-off]\nlocked_timeout = '60'\n");
        QTest::newRow("action-array") << QByteArray("[idle.behavior.screen-off]\naction = ['screen_off']\n");
        QTest::newRow("command-number") << QByteArray("[idle.behavior.screen-off]\ncommand = 42\n");
        QTest::newRow("autoload-string") << QByteArray("[include]\nautoload = 'false'\n");
        QTest::newRow("files-inline") << QByteArray("[include]\nfiles = { path = 'base.toml' }\n");
    }
    void noctaliaReadFieldsRejectUnsupported()
    {
        QFETCH(QByteArray, overlay);
        QTemporaryDir dir;
        auto p = process("noctalia", dir.path());
        write(dir.filePath("config/noctalia/config.toml"),
            "[idle.behavior.screen-off]\ntimeout = 600\naction = 'screen_off'\n");
        write(dir.filePath("state/noctalia/settings.toml"), overlay);
        QVERIFY(!findSystemMonitorSleep({p}, false));
    }
    void noctaliaQuotedBehaviorNames_data()
    {
        QTest::addColumn<QByteArray>("contents");
        QTest::newRow("table") << QByteArray("[idle.behavior.\"screen.off = # ] name\"]\ntimeout = 600\naction = 'screen_off'\n");
        QTest::newRow("dotted-keys") << QByteArray("idle.behavior.'screen.off = # ] name'.timeout = 600\nidle.behavior.'screen.off = # ] name'.action = 'screen_off'\n");
        QTest::newRow("unicode-escape") << QByteArray("[idle.behavior.\"screen\\U0001F4FA.off\"]\ntimeout = 600\naction = 'screen_off'\n");
        QTest::newRow("escaped-quote") << QByteArray("[idle.behavior.\"screen.\\\"off\\\\name\"]\ntimeout = 600\naction = 'screen_off'\n");
    }
    void noctaliaQuotedBehaviorNames()
    {
        QFETCH(QByteArray, contents);
        QTemporaryDir dir;
        auto p = process("noctalia", dir.path());
        write(dir.filePath("config/noctalia/config.toml"), contents);
        // A different, nested path must not override a literal dotted name.
        write(dir.filePath("state/noctalia/settings.toml"), "[idle.behavior.screen.off]\nenabled = false\n");
        const auto found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->seconds, 600);
    }
    void dankVersionsAndPrecedence_data()
    {
        QTest::addColumn<QStringList>("args");
        QTest::newRow("1x-name") << QStringList{"-c", "DankMaterialShell"};
        QTest::newRow("1x-path") << QStringList{"-p", "/home/example/.config/quickshell/DankMaterialShell"};
        QTest::newRow("1x-dms-path") << QStringList{"-p", "/usr/share/quickshell/dms"};
        QTest::newRow("2x-name") << QStringList{"-c", "dms"};
        QTest::newRow("2x-path") << QStringList{"-p", "/usr/share/dux-shell/dms"};
    }
    void dankVersionsAndPrecedence()
    {
        QFETCH(QStringList, args);
        QTemporaryDir dir;
        auto p = process("qs", dir.path(), args);
        const auto oldPath = dir.filePath("config/DankMaterialShell/settings.json");
        const auto newPath = dir.filePath("config/dms/settings.json");
        write(oldPath, R"({"acMonitorTimeout":420,"batteryMonitorTimeout":120})");
        auto found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->tool, "DankMaterialShell"); QCOMPARE(found->seconds, 420);
        found = findSystemMonitorSleep({p}, true);
        QVERIFY(found); QCOMPARE(found->seconds, 120);
        write(newPath, R"({"acMonitorTimeout":600,"batteryMonitorTimeout":180})");
        found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->seconds, 600);
        found = findSystemMonitorSleep({p}, true);
        QVERIFY(found); QCOMPARE(found->seconds, 180);
        write(newPath, R"({"acMonitorTimeout":0,"batteryMonitorTimeout":0})");
        QVERIFY(!findSystemMonitorSleep({p}, false));
        write(newPath, "{broken");
        QVERIFY(!findSystemMonitorSleep({p}, false));
        QVERIFY(QFile::remove(oldPath));
        write(newPath, R"({"acMonitorTimeout":540})");
        found = findSystemMonitorSleep({p}, false);
        QVERIFY(found); QCOMPARE(found->seconds, 540);
    }
};
QTEST_GUILESS_MAIN(SystemMonitorSleepTest)
#include "system-monitor-sleep-test.moc"
