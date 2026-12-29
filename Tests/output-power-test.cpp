#include "../native/output-power.h"
#include "read-permissions.h"

#include <QDir>
#include <QEnterEvent>
#include <QFile>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScreen>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTouchEvent>
#include <QWheelEvent>
#include <QWindow>
#include <QtTest>
#include <memory>

using Aerial::ConnectorPower;
using Aerial::connectedConnector;
using Aerial::connectorPower;
using Aerial::OutputPower;
using Aerial::readConnectorPower;

// Counts what still reaches the window behind the observer.
class ReceivingWindow : public QWindow {
public:
    int received = 0;

protected:
    bool event(QEvent *event) override
    {
        switch (event->type()) {
        case QEvent::KeyPress:
        case QEvent::MouseButtonPress:
        case QEvent::TouchBegin:
        case QEvent::Wheel:
        case QEvent::MouseMove:
            ++received;
            break;
        default:
            break;
        }
        return QWindow::event(event);
    }
};

class OutputPowerTest : public QObject {
    Q_OBJECT
private slots:
    void classification()
    {
        QCOMPARE(connectorPower("connected", "enabled", "On"), ConnectorPower::On);
        QCOMPARE(connectorPower("connected", "disabled", "On"), ConnectorPower::Off);
        QCOMPARE(connectorPower("connected", "enabled", "Off"), ConnectorPower::Off);
        QCOMPARE(connectorPower("connected", "enabled", "Standby"), ConnectorPower::Unknown);
        QCOMPARE(connectorPower("disconnected", "disabled", "Off"), ConnectorPower::Unknown);
        QCOMPARE(connectorPower("unknown", "disabled", "Off"), ConnectorPower::Unknown);
        QCOMPARE(connectorPower("connected", {}, "Off"), ConnectorPower::Unknown);
        QCOMPARE(connectorPower("connected", "disabled", {}), ConnectorPower::Unknown);
        QCOMPARE(connectorPower({}, "enabled", "On"), ConnectorPower::Unknown);
    }

    void connectorDiscovery()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir drm(tmp.path());
        for (const QString name : {"card0-DP-10", "card1-eDP-1", "card2-DP-1", "card3-DP-1", "cardX-DP-1"}) {
            QVERIFY(drm.mkdir(name));
            write(drm.filePath(name + "/status"), name == "card3-DP-1" ? "disconnected\n" : "connected\n");
        }
        // sysfs exposes connector directories through symlinks.
        QVERIFY(QFile::link(drm.filePath("card1-eDP-1"), drm.filePath("card7-eDP-2")));
        QCOMPARE(connectedConnector(tmp.path(), "DP-1"), drm.filePath("card2-DP-1"));
        QCOMPARE(connectedConnector(tmp.path(), "DP-10"), drm.filePath("card0-DP-10"));
        QCOMPARE(connectedConnector(tmp.path(), "eDP-1"), drm.filePath("card1-eDP-1"));
        QCOMPARE(connectedConnector(tmp.path(), "eDP-2"), drm.filePath("card7-eDP-2"));
        QVERIFY(connectedConnector(tmp.path(), "DP-11").isEmpty());
        write(drm.filePath("card3-DP-1/status"), "connected\n");
        QVERIFY(connectedConnector(tmp.path(), "DP-1").isEmpty());
    }

    void readFacts()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto path = tmp.path();
        write(path + "/status", "connected\n");
        write(path + "/enabled", "enabled\n");
        QCOMPARE(readConnectorPower(path), ConnectorPower::Unknown); // missing dpms
        write(path + "/dpms", "On\n");
        QCOMPARE(readConnectorPower(path), ConnectorPower::On);
        write(path + "/dpms", "Off\n");
        QCOMPARE(readConnectorPower(path), ConnectorPower::Off);
        QVERIFY(ordinaryReadPermissions());
        QCOMPARE(readConnectorPower(path), ConnectorPower::Off);
        QVERIFY(QFile::setPermissions(path + "/enabled", QFileDevice::Permissions{}));
        QCOMPARE(readConnectorPower(path), ConnectorPower::Unknown);
    }

    void inputSinceOffFollowsEachOffEdge()
    {
        Output output;
        QVERIFY(output.valid());
        QCOMPARE(output.observer.power(), QStringLiteral("on"));
        output.setDpms("Off");
        QTRY_COMPARE(output.observer.power(), QStringLiteral("off"));
        QVERIFY(!output.observer.inputSinceOff());

        QSignalSpy changed(&output.observer, &OutputPower::inputSinceOffChanged);
        QKeyEvent press(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier, QStringLiteral("a"));
        QCoreApplication::sendEvent(&output.window, &press);
        QVERIFY(output.observer.inputSinceOff());
        QCOMPARE(changed.count(), 1);
        QCOMPARE(output.window.received, 1);

        // It stays set through the wake, and clears only when going off again.
        output.setDpms("On");
        QTRY_COMPARE(output.observer.power(), QStringLiteral("on"));
        QVERIFY(output.observer.inputSinceOff());
        bool staleWhenOff = false;
        connect(&output.observer, &OutputPower::observationChanged, this, [&] {
            staleWhenOff = output.observer.power() == QStringLiteral("off") && output.observer.inputSinceOff();
        });
        output.setDpms("Off");
        QTRY_COMPARE(output.observer.power(), QStringLiteral("off"));
        QVERIFY(!output.observer.inputSinceOff());
        QVERIFY(!staleWhenOff);
        QCOMPARE(changed.count(), 2);
    }

    void everyPressCountsAndIsDelivered_data()
    {
        QTest::addColumn<QEvent::Type>("type");
        QTest::newRow("key") << QEvent::KeyPress;
        QTest::newRow("button") << QEvent::MouseButtonPress;
        QTest::newRow("touch") << QEvent::TouchBegin;
        QTest::newRow("wheel") << QEvent::Wheel;
    }

    void everyPressCountsAndIsDelivered()
    {
        QFETCH(QEvent::Type, type);
        Output output;
        QVERIFY(output.valid());
        QSignalSpy input(&output.observer, SIGNAL(userInput()));
        QVERIFY(input.isValid());
        output.setDpms("Off");
        QTRY_COMPARE(output.observer.power(), QStringLiteral("off"));
        const QPointF at(10, 10);
        const std::unique_ptr<QPointingDevice> touchScreen(QTest::createTouchDevice());
        std::unique_ptr<QEvent> event;
        if (type == QEvent::KeyPress)
            event = std::make_unique<QKeyEvent>(type, Qt::Key_Return, Qt::NoModifier);
        else if (type == QEvent::MouseButtonPress)
            event = std::make_unique<QMouseEvent>(type, at, at, at, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        else if (type == QEvent::TouchBegin)
            event = std::make_unique<QTouchEvent>(type, touchScreen.get());
        else
            event = std::make_unique<QWheelEvent>(at, at, QPoint(), QPoint(0, 120), Qt::NoButton,
                Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&output.window, event.get());
        QCoreApplication::sendEvent(&output.window, event.get());
        QVERIFY(output.observer.inputSinceOff());
        QCOMPARE(input.count(), 2);
        QCOMPARE(output.window.received, 2);
    }

    void onlyRealPointerMotionCounts()
    {
        Output output;
        QVERIFY(output.valid());
        output.setDpms("Off");
        QTRY_COMPARE(output.observer.power(), QStringLiteral("off"));
        const QPointF first(10, 10);
        QEnterEvent enter(first, first, first);
        QCoreApplication::sendEvent(&output.window, &enter);
        move(output.window, first);
        move(output.window, first);
        QVERIFY(!output.observer.inputSinceOff());
        QKeyEvent release(QEvent::KeyRelease, Qt::Key_A, Qt::NoModifier);
        QCoreApplication::sendEvent(&output.window, &release);
        QVERIFY(!output.observer.inputSinceOff());
        move(output.window, QPointF(11, 10));
        QVERIFY(output.observer.inputSinceOff());
        QCOMPARE(output.window.received, 3);
    }

    void userInputIsAnEventNotALatchedValue()
    {
        Output output;
        QVERIFY(output.valid());
        QSignalSpy input(&output.observer, SIGNAL(userInput()));
        QVERIFY(input.isValid());
        QSignalSpy latched(&output.observer, &OutputPower::inputSinceOffChanged);
        for (const auto *dpms : {"On", "Off", "Standby"}) {
            output.setDpms(dpms);
            const auto expected = QByteArray(dpms) == "On" ? "on" : QByteArray(dpms) == "Off" ? "off" : "unknown";
            QTRY_COMPARE(output.observer.power(), QString::fromLatin1(expected));
            const auto count = input.count();
            QKeyEvent press(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier);
            QCoreApplication::sendEvent(&output.window, &press);
            QCoreApplication::sendEvent(&output.window, &press);
            QCOMPARE(input.count(), count + 2);
            QVERIFY(output.observer.inputSinceOff());
        }
        QCOMPARE(latched.count(), 3); // Set on input, reset only on the off edge.
        const QPointF first(10, 10);
        QEnterEvent enter(first, first, first);
        QCoreApplication::sendEvent(&output.window, &enter);
        move(output.window, first);
        QCOMPARE(input.count(), 6);
        move(output.window, QPointF(11, 10));
        QCOMPARE(input.count(), 7);
        move(output.window, QPointF(11, 10));
        QCOMPARE(input.count(), 7);
    }

    void pollFollowsPower()
    {
        Output output;
        QVERIFY(output.valid());
        QCOMPARE(output.observer.pollInterval(), 1000);
        output.setDpms("Off");
        QTRY_COMPARE(output.observer.power(), QStringLiteral("off"));
        QCOMPARE(output.observer.pollInterval(), 250);
        output.setDpms("Standby");
        QTRY_COMPARE(output.observer.power(), QStringLiteral("unknown"));
        QCOMPARE(output.observer.pollInterval(), 1000);
    }

private:
    // One window on a named screen, with its connector in a fixture sysfs.
    struct Output {
        QTemporaryDir sysfs;
        ReceivingWindow window;
        OutputPower observer;

        Output()
        {
            const QDir drm(sysfs.path());
            drm.mkdir(connector());
            write(drm.filePath(connector() + "/status"), "connected\n");
            write(drm.filePath(connector() + "/enabled"), "enabled\n");
            setDpms("On");
            observer.setSysfsRoot(sysfs.path());
            observer.setWindow(&window);
        }
        bool valid() const { return sysfs.isValid() && !window.screen()->name().isEmpty(); }
        QString connector() const { return QStringLiteral("card0-") + window.screen()->name(); }
        void setDpms(const QByteArray &value)
        {
            write(sysfs.path() + u'/' + connector() + "/dpms", value + '\n');
        }
    };

    static void move(QWindow &window, const QPointF &at)
    {
        QMouseEvent event(QEvent::MouseMove, at, at, at, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &event);
    }

    static void write(const QString &path, const QByteArray &bytes)
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(bytes), bytes.size());
    }
};

int main(int argc, char **argv)
{
    // The default offscreen screen has no name, so no connector can match it.
    QTemporaryDir config;
    QFile screens(config.filePath("screens.json"));
    if (!screens.open(QIODevice::WriteOnly))
        return 1;
    screens.write(R"({"screens": [{"name": "TEST-1", "x": 0, "y": 0, "width": 800, "height": 600}]})");
    screens.close();
    qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" + screens.fileName().toLocal8Bit());
    QGuiApplication app(argc, argv);
    OutputPowerTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "output-power-test.moc"
