// Drive the real Locker with launch completions the test releases, so that one
// can arrive after its start grace without stopping a process.
#define main lockerMain
#include "../locker/aerial-locker.cpp"
#undef main

#include <QDBusPendingCall>
#include <QDir>
#include <QLocalServer>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

using Aerial::LaunchResult;

static QList<std::function<void(LaunchResult)>> launches;

void Aerial::launchLock(QObject *, const QDBusConnection &, QByteArray, const QString &, bool, QString,
                        std::function<void(LaunchResult)> finished)
{
    launches.append(std::move(finished));
}

class Locker1LaunchProbe : public QObject {
    Q_OBJECT

private:
    static QDBusPendingCall request(const QString &id)
    {
        auto call = QDBusMessage::createMethodCall(ContractName, ContractPath, ContractInterface, "LockRequest");
        call << id;
        return QDBusConnection::sessionBus().asyncCall(call);
    }

    // Any reply the locker has sent is here once both connections were answered.
    static void deliverReplies()
    {
        for (const auto &bus : {QDBusConnection(ConnectionName), QDBusConnection::sessionBus()})
            bus.call(QDBusMessage::createMethodCall("org.freedesktop.DBus", "/org/freedesktop/DBus",
                                                    "org.freedesktop.DBus", "GetId"));
    }

private slots:
    void lateCompletionLeavesTheNextRequestAlone_data()
    {
        QTest::addColumn<LaunchResult>("result");
        QTest::newRow("late success") << LaunchResult::Started;
        QTest::newRow("late unconfirmed") << LaunchResult::Unconfirmed;
        QTest::newRow("late failure") << LaunchResult::Failed;
    }

    void lateCompletionLeavesTheNextRequestAlone()
    {
        QFETCH(LaunchResult, result);
        const auto clear = qScopeGuard([] { launches.clear(); });
        QTemporaryDir sockets(QDir::tempPath() + "/aiXXXXXX");
        QLocalServer display;
        QVERIFY2(display.listen(sockets.filePath("w")), qPrintable(display.errorString()));
        Locker locker(display.fullServerName(), "/unused", false);
        QCOMPARE(locker.start(), 0);

        const auto first = request("first");
        QTRY_COMPARE(launches.size(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(first.isFinished(), 2 * StartGraceMs);
        QVERIFY(first.isError());
        QCOMPARE(locker.RequestState("first"), "failed");

        const auto second = request("second");
        QTRY_COMPARE(launches.size(), 2);
        launches.at(0)(result);
        deliverReplies();
        QCOMPARE(locker.RequestState("second"), "pending");
        QVERIFY(!second.isFinished());

        launches.at(1)(LaunchResult::Started);
        QTRY_VERIFY(second.isFinished());
        QVERIFY(!second.isError());
        QCOMPARE(locker.RequestState("second"), "pending");
    }

    void unconfirmedLaunchIsBoundedByTheGrace()
    {
        const auto clear = qScopeGuard([] { launches.clear(); });
        QTemporaryDir sockets(QDir::tempPath() + "/aiXXXXXX");
        QLocalServer display;
        QVERIFY2(display.listen(sockets.filePath("w")), qPrintable(display.errorString()));
        Locker locker(display.fullServerName(), "/unused", false);
        QCOMPARE(locker.start(), 0);

        const auto stalled = request("stalled");
        QTRY_COMPARE(launches.size(), 1);
        launches.at(0)(LaunchResult::Unconfirmed);
        QTRY_VERIFY(stalled.isFinished());
        QVERIFY(!stalled.isError());
        QCOMPARE(locker.RequestState("stalled"), "pending");
        // No supervisor ever appears, so the request must not stay open.
        QTRY_COMPARE_WITH_TIMEOUT(locker.RequestState("stalled"), "failed", 2 * StartGraceMs);
        QCOMPARE(launches.size(), 1);
    }
};

QTEST_GUILESS_MAIN(Locker1LaunchProbe)
#include "locker1-launch-probe.moc"
