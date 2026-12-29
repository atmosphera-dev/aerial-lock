#include "../native/system-monitor-sleep-reader.h"
#include <QSemaphore>
#include <QSignalSpy>
#include <QTest>
#include <QThread>
#include <memory>

using namespace Aerial;

class SystemMonitorSleepReaderTest : public QObject {
    Q_OBJECT
private slots:
    void runsOffGuiAndPublishesOnOwnerThread()
    {
        const auto *owner = QThread::currentThread();
        bool worker = false, ownerDelivery = false;
        SystemMonitorSleepReader reader(nullptr, [owner, &worker](bool battery) {
            worker = QThread::currentThread() != owner;
            return battery ? std::optional(SystemMonitorSleep{"swayidle", 60}) : std::nullopt;
        });
        connect(&reader, &SystemMonitorSleepReader::checked, &reader, [&](const QString &) {
            ownerDelivery = QThread::currentThread() == owner;
        });
        QSignalSpy result(&reader, &SystemMonitorSleepReader::checked);
        reader.check(true);
        QTRY_COMPARE(result.count(), 1);
        QCOMPARE(result.first().first().toString(), "swayidle");
        QVERIFY(worker);
        QVERIFY(ownerDelivery);
        QVERIFY(!reader.checking());
        reader.check(false);
        QTRY_COMPARE(result.count(), 2);
        QCOMPARE(result.last().first().toString(), "");
    }
    void ignoresDuplicateCheckWhileRunning()
    {
        QSemaphore entered, release;
        int calls = 0;
        SystemMonitorSleepReader reader(nullptr, [&](bool) {
            ++calls;
            entered.release();
            release.acquire();
            return std::nullopt;
        });
        QSignalSpy result(&reader, &SystemMonitorSleepReader::checked);
        reader.check(false);
        entered.acquire();
        reader.check(true);
        release.release();
        QTRY_COMPARE(result.count(), 1);
        QCOMPARE(calls, 1);
    }
    void destructionDoesNotJoinWorkerOrDeliverToDeadOwner()
    {
        auto entered = std::make_shared<QSemaphore>();
        auto release = std::make_shared<QSemaphore>();
        auto finished = std::make_shared<QSemaphore>();
        auto reader = std::make_unique<SystemMonitorSleepReader>(nullptr, [=](bool) {
            entered->release();
            release->acquire();
            finished->release();
            return std::optional(SystemMonitorSleep{"swayidle", 60});
        });
        int delivered = 0;
        connect(reader.get(), &SystemMonitorSleepReader::checked, this, [&](const QString &) { ++delivered; });
        reader->check(false);
        entered->acquire();
        reader.reset(); // Must finish while the worker is still blocked.
        release->release();
        finished->acquire();
        QCoreApplication::processEvents();
        QCOMPARE(delivered, 0);
    }
};
QTEST_GUILESS_MAIN(SystemMonitorSleepReaderTest)
#include "system-monitor-sleep-reader-test.moc"
