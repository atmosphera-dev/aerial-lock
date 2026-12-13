#include <QCoreApplication>
#include <QFile>
#include <QQmlEngine>
#include <QTest>

class ResponseBytesTest : public QObject {
    Q_OBJECT
private slots:
    void matchesQString() {
        QFile source(QStringLiteral(AERIAL_TEST_BYTES_SOURCE));
        QVERIFY(source.open(QIODevice::ReadOnly));
        QString script = QString::fromUtf8(source.readAll());
        script.remove(QStringLiteral(".pragma library"));
        QQmlEngine engine;
        QVERIFY(!engine.evaluate(script, source.fileName()).isError());
        auto length = engine.globalObject().property("utf8ByteLength");
        auto fits = engine.globalObject().property("responseFits");
        QVERIFY(length.isCallable());
        QVERIFY(fits.isCallable());
        const QList<QString> samples = {
            QString(), QStringLiteral("ascii"), QString(QChar(0x7f)), QString(QChar(0x80)),
            QString(QChar(0x7ff)), QString(QChar(0x800)), QString(QChar(0xd7ff)),
            QString(QChar(0xe000)), QString(QChar(0xffff)), QString(QChar(0)),
            QString::fromUtf16(u"\U00010000\U0010ffff"), QString::fromUtf16(u"A\U0001f600e\u0301\u4e2d"),
            QString(QChar(0xd800)), QString(QChar(0xdc00)),
            QString(QChar(0xd800)) + QChar(0xd800) + QChar(0xdc00),
            QString(QChar(0xdc00)) + QChar('a') + QChar(0xd800),
            QString(511, QChar('a')), QString(256, QChar(0x044f)), QString(171, QChar(0x4e2d))
        };
        for (const auto &sample : samples) {
            const int bytes = int(sample.toUtf8().size());
            QCOMPARE(length.call({QJSValue(sample)}).toInt(), bytes);
            QVERIFY(fits.call({QJSValue(sample), QJSValue(bytes + 1)}).toBool());
            if (bytes > 0)
                QVERIFY(!fits.call({QJSValue(sample), QJSValue(bytes)}).toBool());
            QVERIFY(fits.call({QJSValue(sample), QJSValue(0)}).toBool());
            QVERIFY(fits.call({QJSValue(sample), QJSValue(-1)}).toBool());
        }
        // Every individual UTF-16 unit, plus every high/low surrogate at the
        // pairing boundaries, is compared to Qt rather than a second counter.
        for (uint unit = 0; unit <= 0xffff; ++unit) {
            const QString sample{QChar(ushort(unit))};
            QCOMPARE(length.call({QJSValue(sample)}).toInt(), int(sample.toUtf8().size()));
        }
        for (uint unit = 0xd800; unit <= 0xdfff; ++unit) {
            for (const QChar neighbor : {QChar(0xd7ff), QChar(0xd800), QChar(0xdbff),
                                         QChar(0xdc00), QChar(0xdfff), QChar(0xe000)}) {
                const QString sample = QString(QChar(ushort(unit))) + neighbor;
                QCOMPARE(length.call({QJSValue(sample)}).toInt(), int(sample.toUtf8().size()));
            }
        }
    }
};

QTEST_GUILESS_MAIN(ResponseBytesTest)
#include "auth-response-bytes.moc"
