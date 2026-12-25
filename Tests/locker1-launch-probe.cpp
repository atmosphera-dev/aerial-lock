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

static QList<std::function<void(bool)>> launches;

void Aerial::launchLock(QObject *, const QDBusConnection &, QByteArray, const QString &, bool, QString,
                        std::function<void(bool)> finished)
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
        QTest::addColumn<bool>("started");
        QTest::newRow("late success") << true;
        QTest::newRow("late failure") << false;
    }

    void lateCompletionLeavesTheNextRequestAlone()
    {
        QFETCH(bool, started);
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
        launches.at(0)(started);
        deliverReplies();
        QCOMPARE(locker.RequestState("second"), "pending");
        QVERIFY(!second.isFinished());

        launches.at(1)(true);
        QTRY_VERIFY(second.isFinished());
        QVERIFY(!second.isError());
        QCOMPARE(locker.RequestState("second"), "pending");
    }
};

QTEST_GUILESS_MAIN(Locker1LaunchProbe)
#include "locker1-launch-probe.moc"
