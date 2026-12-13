#include "../native/local-content.h"
#include <QDir>
#include <QFile>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QTemporaryDir>
#include <QtTest>

class ThemeHostUrlTest : public QObject {
    Q_OBJECT
private slots:
    void literalIdentity_data()
    {
        QTest::addColumn<QString>("literal");
        QTest::newRow("hash") << QString("name#part");
        QTest::newRow("query") << QString("name?part");
        QTest::newRow("percent") << QString("name%23part");
        QTest::newRow("space") << QString("name part");
        QTest::newRow("unicode") << QString::fromUtf8("name\xc3\xa9\xe6\x97\xa5");
    }
    void localFileUrl_data() { literalIdentity_data(); }
    void localFileUrl()
    {
        QFETCH(QString, literal);
        const auto path = "/profile/" + literal + "/themes/" + literal + ".qml";
        LocalContent content;
        const auto url = content.localFileUrl(path);
        QVERIFY(url.isLocalFile());
        QVERIFY(!url.hasFragment()); QVERIFY(!url.hasQuery());
        QCOMPARE(url.toLocalFile(), path);
        QCOMPARE(QUrl::fromEncoded(url.toEncoded()).toLocalFile(), path);
    }
    void literalIdentity()
    {
        QFETCH(QString, literal);
        QTemporaryDir root; QVERIFY(root.isValid());
        const auto profile = root.filePath(literal), name = literal + ".qml";
        const auto path = profile + "/themes/" + name;
        QVERIFY(QDir().mkpath(profile + "/themes"));
        QFile file(path); QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray source = R"(import QtQuick
Item {
    required property var context
    property string marker: "literal theme loaded"
    property int authWriterToken: -1
    readonly property var preferredTopics: []
    function focusInput() {}
    function claim() { return context.auth.input.claimHandoff(authWriterToken, context.auth.input.handoffGeneration) }
    Component.onCompleted: authWriterToken = context.auth.input.registerWriter()
})";
        QCOMPARE(file.write(source), source.size()); file.close();
        LocalContent content;
        const auto url = content.localFileUrl(path);
        QVERIFY(url.isLocalFile()); QCOMPARE(url.toLocalFile(), path);
        QVERIFY(!url.hasFragment()); QVERIFY(!url.hasQuery());
        QVERIFY(content.episodeThemeCandidates(AERIAL_TEST_SOURCE, profile).contains(name));

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors) warnings << error.toString();
        });
        engine.addImportPath(QString(AERIAL_TEST_SOURCE));
        engine.addImportPath(QString(AERIAL_TEST_SOURCE) + "/Tests/imports");
        QQmlComponent component(&engine, QUrl::fromLocalFile(QString(AERIAL_TEST_SOURCE) + "/Tests/theme-host-url.qml"));
        QTRY_VERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> fixture(component.createWithInitialProperties({
            {"content", QVariant::fromValue(&content)}, {"profile", profile}, {"filename", name}}));
        QVERIFY2(fixture, qPrintable(component.errorString()));
        auto *host = fixture->property("host").value<QObject *>(); QVERIFY(host);
        QVERIFY(QMetaObject::invokeMethod(fixture.get(), "begin"));
        QCOMPARE(host->property("activeThemePath").toString(), path);
        auto *loader = host->findChild<QObject *>("themeCandidateLoader"); QVERIFY(loader);
        QTRY_VERIFY(loader->property("item").value<QObject *>());
        auto *item = loader->property("item").value<QObject *>();
        QCOMPARE(item->property("marker").toString(), QString("literal theme loaded"));
        QVariant accepted;
        QVERIFY(QMetaObject::invokeMethod(fixture.get(), "promote", Q_RETURN_ARG(QVariant, accepted),
                                          Q_ARG(QVariant, QVariant::fromValue(item))));
        QVERIFY(accepted.toBool());
        QTRY_VERIFY(host->property("settled").toBool());
        QVERIFY(!host->property("usingFallback").toBool());
        QCOMPARE(host->property("detailsTheme").value<QObject *>(), item);
        // Match the production ownership boundary: consumers retire before
        // the independently supplied LockContext.
        delete host;
        fixture.reset();
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }
};
QTEST_MAIN(ThemeHostUrlTest)
#include "theme-host-url.moc"
