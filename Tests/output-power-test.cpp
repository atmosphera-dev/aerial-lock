#include "../native/output-power.h"
#include "read-permissions.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using Aerial::ConnectorPower;
using Aerial::connectedConnector;
using Aerial::connectorPower;
using Aerial::readConnectorPower;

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

private:
    static void write(const QString &path, const QByteArray &bytes)
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(bytes), bytes.size());
    }
};

QTEST_GUILESS_MAIN(OutputPowerTest)
#include "output-power-test.moc"
