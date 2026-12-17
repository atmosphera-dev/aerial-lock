#include "../common/locker1-state.h"

#include <QtTest>

using State = Aerial::Locker1State;

class Locker1StateProbe : public QObject {
    Q_OBJECT

private slots:
    void requestValidation_data()
    {
        QTest::addColumn<QString>("id");
        QTest::addColumn<bool>("valid");
        QTest::newRow("minimum") << QString("x") << true;
        QTest::newRow("maximum") << QString(128, 'z') << true;
        QTest::newRow("allowed") << QString("Aa09._:-") << true;
        QTest::newRow("empty") << QString() << false;
        QTest::newRow("oversize") << QString(129, 'z') << false;
        QTest::newRow("space") << QString("a b") << false;
        QTest::newRow("slash") << QString("a/b") << false;
        QTest::newRow("newline") << QString("A\n") << false;
        QTest::newRow("non-ASCII") << QString(QChar(0xe9)) << false;
    }

    void requestValidation()
    {
        QFETCH(QString, id);
        QFETCH(bool, valid);
        State state;
        QCOMPARE(State::isValidRequestId(id), valid);
        QCOMPARE(state.requestState(id), "unknown");
        auto request = state.onLockRequest(id);
        QCOMPARE(request.error, valid ? State::Error::None : State::Error::InvalidRequest);
        QCOMPARE(request.launchNeeded, valid);
        state.onSupervisorUnlocking();
        QCOMPARE(state.onLockRequest(id).error, valid ? State::Error::Ended : State::Error::InvalidRequest);
    }

    void joinAndAuthenticate()
    {
        State state;
        QVERIFY(state.onLockV1().launchNeeded);
        QVERIFY(!state.onLockV1().launchNeeded);
        QVERIFY(!state.onLockRequest("initial").launchNeeded);
        QCOMPARE(state.requestState("initial"), "pending");
        QCOMPARE(state.onLockRequest("initial").error, State::Error::None);
        state.onSupervisorEngaging();
        QCOMPARE(state.onSupervisorLocked().emitSecured, QStringList{"initial"});
        QVERIFY(state.onSupervisorLocked().emitSecured.isEmpty());
        state.markSecuredDispatched("initial");
        const auto join = state.onLockRequest("late");
        QCOMPARE(join.emitSecuredAfterReply, QStringList{"late"});
        QCOMPARE(state.requestState("late"), "secure");
        QVERIFY(state.onLockRequest("late").emitSecuredAfterReply.isEmpty());
        state.onSupervisorEngaging();
        QCOMPARE(state.requestState("initial"), "secure");
        state.onLockRequest("pending");
        state.onSupervisorUnlocking();
        QCOMPARE(state.onLockV1().error, State::Error::Ended);
        QCOMPARE(state.onLockRequest("new").error, State::Error::Ended);
        const auto unlocked = state.onSupervisorUnlocked();
        QCOMPARE(unlocked.emitUnlocked, QStringList{"initial"});
        QVERIFY(!unlocked.reconnectBusForFailure);
        QCOMPARE(state.requestState("initial"), "unlocked");
        QCOMPARE(state.requestState("late"), "failed"); // Secured was never sent
        QCOMPARE(state.requestState("pending"), "failed");
        QVERIFY(!state.onSupervisorVanished().reconnectBusForFailure);
        QCOMPARE(state.onLockRequest("initial").error, State::Error::Ended);
        QCOMPARE(state.onLockRequest("pending").error, State::Error::Ended);
        QVERIFY(state.onLockRequest("fresh").launchNeeded);
    }

    void failure_data()
    {
        QTest::addColumn<int>("event");
        QTest::addColumn<bool>("secure");
        for (int event = 0; event < 3; ++event) {
            QTest::newRow(qPrintable(QString::number(event) + "-pending")) << event << false;
            QTest::newRow(qPrintable(QString::number(event) + "-secure")) << event << true;
        }
    }

    void failure()
    {
        QFETCH(int, event);
        QFETCH(bool, secure);
        State state;
        QVERIFY(state.onLockRequest("first").launchNeeded);
        if (secure) {
            state.onSupervisorLocked();
            state.markSecuredDispatched("first");
        }
        const auto failure = event == 0 ? state.onSupervisorFailed()
            : event == 1 ? state.onSupervisorVanished() : state.onLaunchFailed();
        QCOMPARE(failure.reconnectBusForFailure, secure);
        QVERIFY(failure.emitUnlocked.isEmpty());
        QCOMPARE(state.requestState("first"), "failed");
        QCOMPARE(state.phase(), event == 0 ? State::Phase::Ending : State::Phase::Idle);
        if (event == 0) QVERIFY(!state.onSupervisorVanished().reconnectBusForFailure);
        QVERIFY(state.onLockRequest("new").launchNeeded);
    }

    void boundedHistory()
    {
        State state;
        for (int i = 0; i < 300; ++i)
            state.onLockRequest(QString::number(i));
        for (int i = 0; i < 300; ++i)
            QCOMPARE(state.requestState(QString::number(i)), "pending");
        state.onSupervisorVanished();
        for (int i = 0; i < 44; ++i)
            QCOMPARE(state.requestState(QString::number(i)), "unknown");
        for (int i = 44; i < 300; ++i)
            QCOMPARE(state.requestState(QString::number(i)), "failed");
        QVERIFY(state.onLockRequest("0").launchNeeded);
        QCOMPARE(state.onLockRequest("44").error, State::Error::Ended);
        state.onSupervisorLocked();
        state.markSecuredDispatched("0");
        QCOMPARE(state.onSupervisorUnlocked().emitUnlocked, QStringList{"0"});
        QCOMPARE(state.requestState("44"), "unknown");
        QCOMPARE(state.requestState("45"), "failed");
    }
};

QTEST_APPLESS_MAIN(Locker1StateProbe)
#include "locker1-state-probe.moc"
