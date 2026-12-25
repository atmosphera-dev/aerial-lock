#include "../common/supervisor-query.h"

#include <QtTest>

using Reply = Aerial::SupervisorReply;

class SupervisorQueryProbe : public QObject {
    Q_OBJECT

private slots:
    void classification_data()
    {
        QTest::addColumn<bool>("legacy");
        QTest::addColumn<int>("type");
        QTest::addColumn<QString>("errorName");
        QTest::addColumn<QString>("signature");
        QTest::addColumn<QString>("value");
        QTest::addColumn<int>("expected");

        const auto value = [](const char *name, bool legacy, const char *state, Reply expected) {
            QTest::newRow(name) << legacy << int(QDBusMessage::ReplyMessage) << QString() << QString("s")
                                << QString(state) << int(expected);
        };
        value("outcome engaging", false, "engaging", Reply::Apply);
        value("outcome locked", false, "locked", Reply::Apply);
        value("outcome unlocking", false, "unlocking", Reply::Apply);
        value("outcome unlocked", false, "unlocked", Reply::Apply);
        value("outcome failed", false, "failed", Reply::Apply);
        value("outcome ended", false, "ended", Reply::Retry); // Only State() says this
        value("outcome unknown", false, "napping", Reply::Retry);
        value("outcome empty", false, "", Reply::Retry);
        value("legacy engaging", true, "engaging", Reply::Retry);
        value("legacy locked", true, "locked", Reply::Apply);
        value("legacy ended", true, "ended", Reply::Stop);
        value("legacy failed", true, "failed", Reply::Stop);
        value("legacy unlocking", true, "unlocking", Reply::Retry);
        value("legacy unlocked", true, "unlocked", Reply::Retry); // Never proof of an unlock
        value("legacy unknown", true, "napping", Reply::Retry);

        const auto error = [](const char *name, bool legacy, const char *errorName, Reply expected) {
            QTest::newRow(name) << legacy << int(QDBusMessage::ErrorMessage)
                                << QString("org.freedesktop.DBus.Error.") + errorName << QString("s")
                                << QString("locked") << int(expected);
        };
        error("outcome unknown method", false, "UnknownMethod", Reply::FallBackToState);
        error("outcome no reply", false, "NoReply", Reply::Retry);
        error("outcome timeout", false, "Timeout", Reply::Retry);
        error("outcome other error", false, "UnknownObject", Reply::Retry);
        error("legacy unknown method", true, "UnknownMethod", Reply::Retry);
        error("legacy no reply", true, "NoReply", Reply::Retry);
        error("legacy other error", true, "AccessDenied", Reply::Retry);

        for (const bool legacy : {false, true}) {
            const QByteArray api = legacy ? "legacy " : "outcome ";
            const int reply = QDBusMessage::ReplyMessage;
            QTest::newRow((api + "no value").constData())
                << legacy << reply << QString() << QString() << QString() << int(Reply::Retry);
            QTest::newRow((api + "extra value").constData())
                << legacy << reply << QString() << QString("ss") << QString("locked") << int(Reply::Retry);
            QTest::newRow((api + "variant").constData())
                << legacy << reply << QString() << QString("v") << QString("locked") << int(Reply::Retry);
            QTest::newRow((api + "invalid message").constData())
                << legacy << int(QDBusMessage::InvalidMessage) << QString() << QString("s") << QString("locked")
                << int(Reply::Retry);
        }
    }

    void classification()
    {
        QFETCH(bool, legacy);
        QFETCH(int, type);
        QFETCH(QString, errorName);
        QFETCH(QString, signature);
        QFETCH(QString, value);
        QFETCH(int, expected);
        QCOMPARE(int(Aerial::classifySupervisorReply(legacy, QDBusMessage::MessageType(type), errorName,
                                                     signature, value)), expected);
    }

    void retryDelay()
    {
        QCOMPARE(Aerial::supervisorRetryDelayMs(1), 250);
        QCOMPARE(Aerial::supervisorRetryDelayMs(2), 500);
        QCOMPARE(Aerial::supervisorRetryDelayMs(3), 1000);
        QCOMPARE(Aerial::supervisorRetryDelayMs(4), 2000);
        QCOMPARE(Aerial::supervisorRetryDelayMs(5), 5000);
        QCOMPARE(Aerial::supervisorRetryDelayMs(6), 5000);
        QCOMPARE(Aerial::supervisorRetryDelayMs(1000000), 5000);
    }
};

QTEST_APPLESS_MAIN(SupervisorQueryProbe)
#include "supervisor-query-probe.moc"
