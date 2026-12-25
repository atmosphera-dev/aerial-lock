#include "../native/session-identity.h"

#include <QDBusConnectionInterface>
#include <QDBusContext>
#include <QDBusPendingCallWatcher>
#include <QDBusVariant>
#include <QFileInfo>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

namespace {

const QString ContractName = "app.atmosphera.Locker";
const QString ContractPath = "/app/atmosphera/Locker";
const QString ContractInterface = "app.atmosphera.Locker1";
const QString SupervisorPath = "/org/aeriallock/Supervisor";
const QString SupervisorInterface = "org.aeriallock.Supervisor";
// Long enough for the slowest retry the locker can be waiting on.
constexpr int RetryWaitMs = 15000;
// Covers a lost call and the next retry, so a chain still running would show.
constexpr int QuietMs = 2000;

class SupervisorPeer : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.aeriallock.Supervisor")

public:
    SupervisorPeer(const QString &socket, const QString &label)
        : m_name(label), m_service(supervisorServiceName(QFileInfo(socket).canonicalFilePath())),
          m_bus(QDBusConnection::connectToBus(QDBusConnection::SessionBus, label)) {}

    ~SupervisorPeer() override
    {
        release();
        m_bus.unregisterObject(SupervisorPath);
        QDBusConnection::disconnectFromBus(m_name);
    }

    bool claim()
    {
        if (!m_exported)
            m_exported = m_bus.registerObject(SupervisorPath, this,
                QDBusConnection::ExportScriptableSlots | QDBusConnection::ExportScriptableSignals);
        return m_exported && m_bus.registerService(m_service);
    }

    void release() { m_bus.unregisterService(m_service); }

    void publish(const QString &value)
    {
        state = value;
        emit EpisodeStateChanged(value);
        m_bus.call(QDBusMessage::createMethodCall("org.freedesktop.DBus", "/org/freedesktop/DBus",
                                                  "org.freedesktop.DBus", "GetId"), QDBus::Block, 500);
    }

    void finishSnapshot(const QString &value)
    {
        Q_ASSERT(m_held.type() == QDBusMessage::MethodCallMessage);
        m_bus.send(m_held.createReply(QVariantList{value}));
        m_held = QDBusMessage();
    }

    QString state = "engaging";
    int outcomeCalls = 0;
    int stateCalls = 0;
    int unanswered = 0;
    bool hold = false;
    bool legacy = false;

public slots:
    Q_SCRIPTABLE QString Outcome()
    {
        ++outcomeCalls;
        if (legacy)
            sendErrorReply("org.freedesktop.DBus.Error.UnknownMethod", "legacy supervisor");
        else if (unanswered > 0) {
            --unanswered;
            setDelayedReply(true);
        } else if (hold) {
            setDelayedReply(true);
            m_held = message();
        }
        return state;
    }

    Q_SCRIPTABLE QString State()
    {
        ++stateCalls;
        return state;
    }

signals:
    Q_SCRIPTABLE void EpisodeStateChanged(const QString &state);

private:
    const QString m_name;
    const QString m_service;
    QDBusConnection m_bus;
    QDBusMessage m_held;
    bool m_exported = false;
};

class Locker1ServiceProbe : public QObject {
    Q_OBJECT

private:
    QDBusMessage method(const QString &member, const QVariantList &args = {}) const
    {
        auto request = QDBusMessage::createMethodCall(ContractName, ContractPath, ContractInterface, member);
        request.setArguments(args);
        return request;
    }

    QDBusMessage request(const QString &id)
    {
        return m_bus.call(method("LockRequest", {id}), QDBus::Block, 1500);
    }

    QString requestState(const QString &id)
    {
        const auto state = m_bus.call(method("RequestState", {id}), QDBus::Block, 1500);
        return state.arguments().value(0).toString();
    }

    QString owner() { return m_bus.interface()->serviceOwner(ContractName).value(); }

    bool hasReplacement(const QString &previous)
    {
        const auto current = owner();
        return !current.isEmpty() && current != previous;
    }

    QProcessEnvironment processEnv() const
    {
        auto env = QProcessEnvironment::systemEnvironment();
        env.remove("WAYLAND_SOCKET");
        env.insert("WAYLAND_DISPLAY", m_display.fullServerName());
        env.insert("LOCKER1_PROBE_LAUNCH_MARKER", m_launchLog.fileName());
        return env;
    }

    QByteArray launches()
    {
        if (!m_launchLog.open(QIODevice::ReadOnly)) return {};
        const auto value = m_launchLog.readAll();
        m_launchLog.close();
        return value;
    }

    bool startLocker(QProcess &locker, const QLocalServer &display)
    {
        auto env = processEnv();
        env.insert("WAYLAND_DISPLAY", display.fullServerName());
        env.insert("LOCKER1_PROBE_LAUNCH_MARKER", m_fixture.filePath("unexpected-launch"));
        locker.setProcessEnvironment(env);
        locker.setProcessChannelMode(QProcess::ForwardedChannels);
        locker.start(QCoreApplication::applicationDirPath() + "/aerial-locker-test", {});
        return locker.waitForStarted() && QTest::qWaitFor([this] { return !owner().isEmpty(); });
    }

    bool stopLocker(QProcess &locker)
    {
        locker.terminate();
        return locker.waitForFinished() && locker.exitStatus() == QProcess::NormalExit && locker.exitCode() == 0
            && !QFile::exists(m_fixture.filePath("unexpected-launch"));
    }

private slots:
    void secured(const QString &id) { m_events << "secured:" + id; }
    void unlocked(const QString &id) { m_events << "unlocked:" + id; }

    void initTestCase()
    {
        QVERIFY(m_bus.connect({}, ContractPath, ContractInterface, "Secured", this, SLOT(secured(QString))));
        QVERIFY(m_bus.connect({}, ContractPath, ContractInterface, "Unlocked", this, SLOT(unlocked(QString))));
    }

    void init()
    {
        QTRY_VERIFY(owner().isEmpty());
        QCoreApplication::processEvents();
        m_events.clear();
    }

    void namedDisplayWithStaleDescriptor()
    {
        QVERIFY(m_fixture.isValid() && m_bus.isConnected());
        QLocalServer display;
        QVERIFY(display.listen(m_fixture.filePath("named")));
        auto env = processEnv();
        env.insert("WAYLAND_DISPLAY", display.fullServerName());
        env.insert("WAYLAND_SOCKET", "not-a-descriptor");
        QProcess locker;
        locker.setProcessEnvironment(env);
        locker.start(QCoreApplication::applicationDirPath() + "/aerial-locker-test", {});
        QVERIFY(locker.waitForStarted());
        QTRY_VERIFY(display.hasPendingConnections());
        QTRY_VERIFY(!owner().isEmpty());
        locker.terminate();
        QVERIFY(locker.waitForFinished());
        QCOMPARE(locker.exitCode(), 0);
        QTRY_VERIFY(owner().isEmpty());
    }

    void startupSnapshot()
    {
        QVERIFY(m_fixture.isValid() && m_bus.isConnected());
        QLocalServer display;
        QVERIFY(display.listen(m_fixture.filePath("startup-wayland")));
        SupervisorPeer peer(display.fullServerName(), "startup-supervisor");
        peer.hold = true;
        QVERIFY(peer.claim());
        const auto marker = m_fixture.filePath("unexpected-startup-launch");
        auto env = processEnv();
        env.insert("WAYLAND_DISPLAY", display.fullServerName());
        env.insert("LOCKER1_PROBE_LAUNCH_MARKER", marker);
        QProcess locker;
        locker.setProcessEnvironment(env);
        locker.setProcessChannelMode(QProcess::ForwardedChannels);
        locker.start(QCoreApplication::applicationDirPath() + "/aerial-locker-test", {});
        QVERIFY(locker.waitForStarted());
        QTRY_VERIFY(peer.outcomeCalls >= 1);
        QTRY_VERIFY(!owner().isEmpty());
        QCOMPARE(request("adopted").type(), QDBusMessage::ReplyMessage);
        QCOMPARE(requestState("adopted"), "pending");
        peer.publish("locked");
        QTRY_COMPARE(requestState("adopted"), "secure");
        peer.finishSnapshot("engaging");
        QCOMPARE(requestState("adopted"), "secure");
        QVERIFY(!QFile::exists(marker));
        locker.terminate();
        QVERIFY(locker.waitForFinished());
        QCOMPARE(locker.exitCode(), 0);
        QTRY_VERIFY(owner().isEmpty());
    }

    void unansweredSnapshotIsRetried()
    {
        QLocalServer display;
        QVERIFY(display.listen(m_fixture.filePath("retry")));
        SupervisorPeer peer(display.fullServerName(), "retry-supervisor");
        peer.state = "locked";
        peer.unanswered = 1;
        QVERIFY(peer.claim());
        QProcess locker;
        QVERIFY(startLocker(locker, display));
        QCOMPARE(request("retried").type(), QDBusMessage::ReplyMessage);
        QTRY_COMPARE_WITH_TIMEOUT(requestState("retried"), "secure", RetryWaitMs);
        QVERIFY(peer.outcomeCalls >= 2);
        peer.publish("unlocking");
        peer.publish("unlocked");
        QTRY_COMPARE(m_events, (QStringList{"secured:retried", "unlocked:retried"}));
        QCOMPARE(requestState("retried"), "unlocked");
        QVERIFY(stopLocker(locker));
    }

    void legacyLockWithoutSignal()
    {
        QLocalServer display;
        QVERIFY(display.listen(m_fixture.filePath("legacy")));
        SupervisorPeer peer(display.fullServerName(), "legacy-supervisor");
        peer.legacy = true;
        QVERIFY(peer.claim());
        QProcess locker;
        QVERIFY(startLocker(locker, display));
        QTRY_VERIFY(peer.stateCalls >= 1);
        QCOMPARE(request("polled").type(), QDBusMessage::ReplyMessage);
        QCOMPARE(requestState("polled"), "pending");
        peer.state = "locked";
        QTRY_COMPARE_WITH_TIMEOUT(requestState("polled"), "secure", RetryWaitMs);
        QTRY_COMPARE(m_events, QStringList{"secured:polled"});
        QVERIFY(stopLocker(locker));
    }

    void signalEndsRetries()
    {
        QLocalServer display;
        QVERIFY(display.listen(m_fixture.filePath("signal")));
        SupervisorPeer peer(display.fullServerName(), "signal-supervisor");
        peer.hold = true;
        QVERIFY(peer.claim());
        QProcess locker;
        QVERIFY(startLocker(locker, display));
        QTRY_VERIFY_WITH_TIMEOUT(peer.outcomeCalls >= 2, RetryWaitMs);
        QCOMPARE(request("signalled").type(), QDBusMessage::ReplyMessage);
        QCOMPARE(requestState("signalled"), "pending");
        peer.publish("locked");
        peer.finishSnapshot("engaging");
        QTRY_COMPARE(requestState("signalled"), "secure");
        // Any further query would be answered, and would take the lock back.
        peer.hold = false;
        peer.state = "engaging";
        QCoreApplication::processEvents();
        const int calls = peer.outcomeCalls;
        QTest::qWait(QuietMs);
        QCOMPARE(peer.outcomeCalls, calls);
        QCOMPARE(request("joined").type(), QDBusMessage::ReplyMessage);
        QCOMPARE(requestState("joined"), "secure");
        QTRY_COMPARE(m_events, (QStringList{"secured:signalled", "secured:joined"}));
        QVERIFY(stopLocker(locker));
    }

    void ownerChangeEndsRetries()
    {
        QLocalServer display;
        QVERIFY(display.listen(m_fixture.filePath("owner")));
        SupervisorPeer peer(display.fullServerName(), "old-supervisor");
        peer.hold = true;
        QVERIFY(peer.claim());
        QProcess locker;
        QVERIFY(startLocker(locker, display));
        QTRY_VERIFY_WITH_TIMEOUT(peer.outcomeCalls >= 2, RetryWaitMs);
        QCOMPARE(request("before").type(), QDBusMessage::ReplyMessage);
        peer.release();
        peer.finishSnapshot("locked");
        SupervisorPeer replacement(display.fullServerName(), "new-supervisor");
        QVERIFY(replacement.claim());
        QTRY_VERIFY(replacement.outcomeCalls >= 1);
        QCOMPARE(requestState("before"), "failed");
        QCOMPARE(request("after").type(), QDBusMessage::ReplyMessage);
        // The old peer still answers on its unique name if it is asked.
        peer.hold = false;
        peer.state = "locked";
        const int calls = peer.outcomeCalls;
        QTest::qWait(QuietMs);
        QCOMPARE(peer.outcomeCalls, calls);
        QCOMPARE(requestState("after"), "pending");
        QCOMPARE(m_events, QStringList());
        QVERIFY(stopLocker(locker));
    }

    void supervisorExitEndsRetries()
    {
        QLocalServer display;
        QVERIFY(display.listen(m_fixture.filePath("exit")));
        SupervisorPeer peer(display.fullServerName(), "leaving-supervisor");
        peer.hold = true;
        QVERIFY(peer.claim());
        QProcess locker;
        QVERIFY(startLocker(locker, display));
        QTRY_VERIFY_WITH_TIMEOUT(peer.outcomeCalls >= 2, RetryWaitMs);
        QCOMPARE(request("left").type(), QDBusMessage::ReplyMessage);
        peer.release();
        QTRY_COMPARE(requestState("left"), "failed");
        QCoreApplication::processEvents();
        const int calls = peer.outcomeCalls;
        QTest::qWait(QuietMs);
        QCOMPARE(peer.outcomeCalls, calls);
        QCOMPARE(m_events, QStringList());
        QVERIFY(stopLocker(locker));
    }

    void endToEnd()
    {
        QVERIFY(m_fixture.isValid() && m_bus.isConnected());
        QVERIFY(m_display.listen(m_fixture.filePath("wayland")));
        m_launchLog.setFileName(m_fixture.filePath("launches"));

        QProcess locker;
        locker.setProcessEnvironment(processEnv());
        locker.setProcessChannelMode(QProcess::ForwardedChannels);
        const QString executable = QCoreApplication::applicationDirPath() + "/aerial-locker-test";
        locker.start(executable, {});
        QVERIFY(locker.waitForStarted());
        QTRY_VERIFY(!owner().isEmpty());
        const QString firstOwner = owner();
        const auto properties = QDBusMessage::createMethodCall(firstOwner, ContractPath,
            "org.freedesktop.DBus.Properties", "Get");
        auto versionRequest = properties;
        versionRequest << ContractInterface << QStringLiteral("Version");
        const auto version = m_bus.call(versionRequest).arguments().value(0).value<QDBusVariant>().variant();
        QCOMPARE(version.metaType().id(), QMetaType::Int);
        QCOMPARE(version.toInt(), 2);
        const auto introspection = m_bus.call(QDBusMessage::createMethodCall(firstOwner, ContractPath,
            "org.freedesktop.DBus.Introspectable", "Introspect")).arguments().value(0).toString();
        QVERIFY(introspection.contains(QStringLiteral("<method name=\"LockRequest\">")));
        QVERIFY(!introspection.contains(QStringLiteral("<method name=\"Unlock\"")));
        QProcess duplicate;
        duplicate.setProcessEnvironment(processEnv());
        duplicate.start(executable, {});
        QVERIFY(duplicate.waitForFinished());
        QCOMPARE(duplicate.exitCode(), 78);
        QCOMPARE(owner(), firstOwner);

        const auto invalidRequest = ContractInterface + ".Error.InvalidRequest";
        const auto ended = ContractInterface + ".Error.Ended";
        for (const auto &id : {QString(), QString(129, 'a'), QString("a b"), QString("a/b")}) {
            QCOMPARE(request(id).errorName(), invalidRequest);
            QCOMPARE(requestState(id), "unknown");
        }

        QDBusPendingCallWatcher first(m_bus.asyncCall(method("LockRequest", {"first"}), 1500));
        QDBusPendingCallWatcher second(m_bus.asyncCall(method("LockRequest", {"second"}), 1500));
        QTRY_VERIFY(first.isFinished() && second.isFinished());
        QCOMPARE(first.reply().type(), QDBusMessage::ReplyMessage);
        QCOMPARE(second.reply().type(), QDBusMessage::ReplyMessage);
        QTRY_COMPARE(launches(), "start\n");
        QCOMPARE(request("first").type(), QDBusMessage::ReplyMessage);
        QCOMPARE(requestState("first"), "pending");

        SupervisorPeer peer(m_display.fullServerName(), "supervisor-peer");
        QVERIFY(peer.claim());
        QTRY_COMPARE(peer.outcomeCalls, 1);
        peer.publish("locked");
        QTRY_COMPARE(m_events, (QStringList{"secured:first", "secured:second"}));
        QCOMPARE(requestState("first"), "secure");
        m_events.clear();
        QDBusPendingCallWatcher late(m_bus.asyncCall(method("LockRequest", {"late"}), 1500));
        connect(&late, &QDBusPendingCallWatcher::finished, this, [this] { m_events << "reply:late"; });
        QTRY_COMPARE(m_events, (QStringList{"reply:late", "secured:late"}));
        QCOMPARE(late.reply().type(), QDBusMessage::ReplyMessage);
        QCOMPARE(request("late").type(), QDBusMessage::ReplyMessage);

        peer.publish("unlocking");
        QTRY_COMPARE(request("during-unlock").errorName(), ended);
        QCOMPARE(m_bus.call(method("Lock")).errorName(), ended);
        peer.publish("unlocked");
        QTRY_COMPARE(m_events, (QStringList{"reply:late", "secured:late", "unlocked:first",
                                          "unlocked:second", "unlocked:late"}));
        QCOMPARE(requestState("first"), "unlocked");
        QCOMPARE(owner(), firstOwner);
        peer.release();
        QTRY_COMPARE(request("first").errorName(), ended);
        QCOMPARE(launches(), "start\n");

        // Use a v1 start, then join from v2 once its supervisor is present.
        QTRY_COMPARE(m_bus.call(method("Lock"), QDBus::Block, 1500).type(), QDBusMessage::ReplyMessage);
        QTRY_COMPARE(launches(), "start\nstart\n");
        peer.state = "engaging";
        QVERIFY(peer.claim());
        QTRY_COMPARE(peer.outcomeCalls, 2);
        QCOMPARE(m_bus.call(method("Lock")).type(), QDBusMessage::ReplyMessage);
        QCOMPARE(request("crash").type(), QDBusMessage::ReplyMessage);
        peer.publish("locked");
        QTRY_COMPARE(requestState("crash"), "secure");
        peer.release();
        QTRY_VERIFY(hasReplacement(firstOwner));
        const auto secondOwner = owner();
        QCOMPARE(requestState("crash"), "failed");
        QVERIFY(!m_events.contains("unlocked:crash"));

        QVERIFY(peer.claim());
        peer.publish("engaging");
        QTRY_COMPARE(peer.outcomeCalls, 3);
        QCOMPARE(request("pending-crash").type(), QDBusMessage::ReplyMessage);
        QCOMPARE(requestState("pending-crash"), "pending");
        peer.release();
        QTRY_COMPARE(requestState("pending-crash"), "failed");
        QCOMPARE(owner(), secondOwner);
        QVERIFY(!m_events.contains("unlocked:pending-crash"));

        for (const auto &id : {QString("unauthenticated"), QString("release")}) {
            const QString previousOwner = owner();
            peer.state = "engaging";
            QVERIFY(peer.claim());
            peer.publish("locked");
            QCOMPARE(request(id).type(), QDBusMessage::ReplyMessage);
            QTRY_COMPARE(requestState(id), "secure");
            peer.publish("failed");
            QTRY_VERIFY(hasReplacement(previousOwner));
            QCOMPARE(requestState(id), "failed");
            QVERIFY(!m_events.contains("unlocked:" + id));
            peer.release();
        }

        // Fence an old peer's delayed snapshot and a signal from its
        // still-connected but now non-owning unique sender.
        peer.state = "engaging";
        peer.hold = true;
        const int priorSnapshots = peer.outcomeCalls;
        QVERIFY(peer.claim());
        QTRY_VERIFY(peer.outcomeCalls > priorSnapshots);
        QCOMPARE(request("stale").type(), QDBusMessage::ReplyMessage);
        QCOMPARE(requestState("stale"), "pending");
        peer.release();
        SupervisorPeer replacement(m_display.fullServerName(), "supervisor-replacement");
        replacement.legacy = true;
        QVERIFY(replacement.claim());
        QTRY_VERIFY(replacement.stateCalls >= 1);
        peer.publish("locked");
        peer.finishSnapshot("locked");
        QCOMPARE(requestState("stale"), "failed");
        QCOMPARE(request("legacy").type(), QDBusMessage::ReplyMessage);
        QCOMPARE(requestState("legacy"), "pending");
        QCOMPARE(launches(), "start\nstart\n");
        QVERIFY(!m_events.contains("secured:stale"));

        while (m_display.hasPendingConnections()) delete m_display.nextPendingConnection();
        m_display.close();
        QTRY_COMPARE(locker.state(), QProcess::NotRunning);
        QCOMPARE(locker.exitCode(), 0);
    }

private:
    QTemporaryDir m_fixture;
    QLocalServer m_display;
    QFile m_launchLog;
    QDBusConnection m_bus = QDBusConnection::sessionBus();
    QStringList m_events;
};

}

int main(int argc, char **argv)
{
    const auto marker = qEnvironmentVariable("LOCKER1_PROBE_LAUNCH_MARKER");
    if (!marker.isEmpty()) {
        QFile launched(marker);
        if (!launched.open(QIODevice::WriteOnly | QIODevice::Append)) return 1;
        return launched.write("start\n", 6) == 6 && launched.flush() ? 0 : 1;
    }
    QCoreApplication app(argc, argv);
    Locker1ServiceProbe probe;
    return QTest::qExec(&probe, argc, argv);
}

#include "locker1-service-probe.moc"
