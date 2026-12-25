#include "user-theme-component.h"
#include "common/bundled-themes.h"
#include "theme-preview.h"
#include "theme-runtime.h"
#include <QDir>
#include <QFile>
#include <QQmlContext>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace Aerial::Settings;

namespace {
bool publish(const QString &path, const QByteArray &bytes)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}
QUrl previewUrl(const QString &path, int revision)
{
    auto url = QUrl::fromLocalFile(path);
    url.setQuery("aerialPreview=" + QString::number(revision));
    return url;
}
std::unique_ptr<UserThemeComponent> preview(QQmlEngine &engine)
{
    QQmlComponent component(&engine);
    component.setData("import AerialThemeTest 1.0\nUserThemeComponent {}", QUrl());
    return std::unique_ptr<UserThemeComponent>(qobject_cast<UserThemeComponent *>(component.create()));
}
}

class UserThemeTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        qmlRegisterType<UserThemeComponent>("AerialThemeTest", 1, 0, "UserThemeComponent");
    }
    void bundledThemesDrawClocksExceptMinimal()
    {
        for (const auto &name : Aerial::bundledThemeIds()) {
            QByteArray source;
            QVERIFY2(readRegularFile(QString(AERIAL_SETTINGS_TEST_SOURCE "/Themes/") + name, source), qPrintable(name));
            QVERIFY2(ThemePreview::drawsClock(QString::fromUtf8(source), {}) == (name != "Minimal.qml"), qPrintable(name));
        }
    }
    void clockUseIsReadFromTheThemeSource_data()
    {
        QTest::addColumn<QString>("source");
        QTest::addColumn<bool>("drawsClock");
        QTest::newRow("empty") << QString() << false;
        QTest::newRow("time") << "Text { text: root.context.clock.timeText }" << true;
        QTest::newRow("font") << "LockModule.ClockFontFace { themeId: \"\" }" << true;
        QTest::newRow("date-face") << "Text { font.family: LockModule.ClockFonts.dateFamily }" << false;
        QTest::newRow("line-comment") << "Item {} // no clock here" << false;
        QTest::newRow("block-comment") << "/* a clock\n   was here */ Item {}" << false;
        QTest::newRow("after-comment") << "// removed\nText { text: context.clock.hours }" << true;
        QTest::newRow("after-url") << "Item { property url a: \"https://x\"; property var b: context.clock }" << true;
        QTest::newRow("comment-marks-in-strings") << "Item { property var a: ['/*', context.clock, '*/'] }" << true;
        QTest::newRow("text") << "Text { text: \"No clock\" }" << false;
        QTest::newRow("single-quoted-text") << "Text { text: qsTr('No clock') }" << false;
        QTest::newRow("escaped-quote-in-text") << "Text { text: \"No \\\" clock\" }" << false;
        QTest::newRow("template-text") << "Text { text: `No clock, $5` }" << false;
        QTest::newRow("sibling-name-in-text") << "Text { text: \"Helper {\" }" << false;
        QTest::newRow("time-beside-text") << "Text { text: \"No clock\" + context.clock.hours + \"\" }" << true;
        QTest::newRow("template-expression") << "Text { text: `At ${context.clock.timeText}` }" << true;
        QTest::newRow("nested-template") << "Text { text: `At ${`time` + context.clock.timeText}` }" << true;
        QTest::newRow("created-from-text") << "Item { Component.onCompleted: Qt.createQmlObject('import QtQuick; Text { text: parent.context.clock.timeText }', root) }" << true;
        QTest::newRow("quoted-member") << "Text { text: context[\"clock\"].timeText }" << true;
        QTest::newRow("own-file-in-template") << "Loader { source: `parts/Face.qml` }" << true;
        QTest::newRow("own-directory") << "import \"parts\"\nFace { context: root.context }" << true;
        QTest::newRow("own-file") << "Loader { source: \"parts/Face.qml\" }" << true;
        QTest::newRow("sibling") << "Helper { context: root.context }" << true;
        QTest::newRow("shell-modules") << "import \"root:/Modules/Lock\" as LockModule\nItem {}" << false;
    }
    void clockUseIsReadFromTheThemeSource()
    {
        QFETCH(QString, source);
        QFETCH(bool, drawsClock);
        QCOMPARE(ThemePreview::drawsClock(source, {"Helper"}), drawsClock);
    }
    void sharedHelperWarningsBelongToTheCreatingPreview()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        const auto fixture = root.filePath("Fixture.qml");
        const auto entry = root.filePath("Entry.qml");
        const auto bundled = root.filePath("Bundled.qml");
        QVERIFY(publish(fixture, R"(import QtQuick
Item {
    property alias fixture: projection.fixture
    property var catalogue
    property Item backdrop
    property Item theme
    readonly property QtObject context: projection
    onThemeChanged: if (theme) theme.parent = this
    QtObject { id: projection; property var fixture; property bool themeRetired: false }
})"));
        QVERIFY(publish(root.filePath("Helper.qml"), R"(import QtQuick
Item {
    required property var settings
    property bool failLater: false
    property int result: {
        if (failLater) throw new Error("shared helper binding failure")
        return 7
    }
    Component.onCompleted: {
        if (settings.fixture.failCompleted) throw new Error("shared helper completed failure")
    }
})"));
        const QByteArray good = R"(import QtQuick
Item {
    required property var context
    property alias failLater: helper.failLater
    property alias result: helper.result
    Helper { id: helper; settings: context }
    Component.onDestruction: context.themeRetired = true
})";
        QVERIFY(publish(entry, good));
        QVERIFY(publish(bundled, good));
        QList<QQmlError> observed;
        QQmlEngine engine;
        configureThemeRuntime(engine, root.path());
        QQuickItem stage;
        auto healthy = preview(engine), failing = preview(engine);
        QVERIFY(healthy); QVERIFY(failing);
        const auto url = previewUrl(entry, 1);
        healthy->load(url, QUrl::fromLocalFile(fixture), &stage, nullptr, {{"failCompleted", false}}, {});
        QTRY_VERIFY(healthy->item());
        // Same entry URL and shared imported helper: URL/directory matching
        // cannot distinguish these two live instances, including creation time.
        failing->load(url, QUrl::fromLocalFile(fixture), &stage, nullptr, {{"failCompleted", true}}, {});
        QTRY_VERIFY(failing->item());
        QTRY_VERIFY(failing->error().contains("shared helper completed failure"));
        QVERIFY(healthy->error().isEmpty());
        auto *isolated = qmlEngine(failing->item());
        QVERIFY(isolated);
        QVERIFY(isolated != &engine && isolated != qmlEngine(healthy->item()));
        QCOMPARE(qmlEngine(failing->context()), isolated);
        connect(isolated, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &warnings) { observed += warnings; });
        QVERIFY(failing->item()->setProperty("failLater", true));
        QTRY_VERIFY(!observed.isEmpty() && observed.last().description().contains("shared helper binding failure"));
        QVERIFY(failing->error().contains("completed failure")); // first error wins
        QVERIFY(healthy->error().isEmpty());
        QCOMPARE(healthy->item()->property("result").toInt(), 7);

        QPointer<QQuickItem> retired = failing->item();
        QPointer<QObject> retiredFixture = failing->context();
        QSignalSpy retirement(retiredFixture.data(), SIGNAL(themeRetiredChanged()));
        QVERIFY(retirement.isValid());
        QVERIFY(publish(entry, good));
        failing->load(previewUrl(entry, 2), QUrl::fromLocalFile(fixture), &stage, nullptr, {{"failCompleted", false}}, {});
        QTRY_VERIFY(failing->item());
        QVERIFY(!retired); QVERIFY(!retiredFixture); QCOMPARE(retirement.size(), 1);
        QVERIFY(failing->error().isEmpty());
        QVERIFY(failing->item()->setProperty("failLater", true));
        QTRY_VERIFY(failing->error().contains("shared helper binding failure"));
        QVERIFY(healthy->error().isEmpty());

        // A diagnostic on the application engine never belongs to an authored
        // preview, even if Qt supplies exactly the same URL and no object.
        QQmlError entryWarning; entryWarning.setUrl(previewUrl(entry, 2));
        entryWarning.setDescription("entry warning without object");
        engine.warnings({entryWarning});
        QVERIFY(healthy->error().isEmpty());
        QVERIFY(failing->error().contains("shared helper binding failure"));
        QQmlError helperWarning; helperWarning.setUrl(QUrl::fromLocalFile(root.filePath("Helper.qml")));
        helperWarning.setDescription("unrelated helper diagnostic");
        engine.warnings({helperWarning});
        QVERIFY(healthy->error().isEmpty());

        QQmlComponent unrelated(&engine);
        unrelated.setData(R"(import QtQuick
Item { Component.onCompleted: { throw new Error("unrelated application warning") } })",
                          previewUrl(root.filePath("Application.qml"), 9));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(".*unrelated application warning.*"));
        std::unique_ptr<QObject> app(unrelated.create()); QVERIFY(app);
        QVERIFY(healthy->error().isEmpty());

        QVERIFY(publish(entry, "import QtQuick\nItem { invalid syntax"));
        failing->load(previewUrl(entry, 3), QUrl::fromLocalFile(fixture), &stage, nullptr, {}, {});
        QTRY_VERIFY(!failing->error().isEmpty()); QVERIFY(!failing->item());
        QVERIFY(healthy->error().isEmpty());
        QVERIFY(publish(entry, good));
        failing->load(previewUrl(entry, 4), QUrl::fromLocalFile(fixture), &stage, nullptr, {{"failCompleted", false}}, {});
        QTRY_VERIFY(failing->item()); QVERIFY(failing->error().isEmpty());
        entryWarning.setUrl(previewUrl(entry, 4));
        qmlEngine(failing->item())->warnings({entryWarning});
        QCOMPARE(failing->error(), entryWarning.description());
        QVERIFY(healthy->error().isEmpty());
        retired = failing->item(); retiredFixture = failing->context();
        failing->close(); QVERIFY(!retired); QVERIFY(!retiredFixture);
        QVERIFY(failing->error().isEmpty());
        QCOMPARE(healthy->item()->property("result").toInt(), 7);
        healthy->close();

        // A non-authored entry still reports its warning normally even when
        // it uses the same preview component and imported helper.
        failing->load(QUrl::fromLocalFile(bundled), QUrl::fromLocalFile(fixture), &stage, nullptr, {{"failCompleted", false}}, {});
        QTRY_VERIFY2(failing->item(), qPrintable(failing->error()));
        QVERIFY(qmlEngine(failing->item()) != &engine);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(".*shared helper binding failure.*"));
        QVERIFY(failing->item()->setProperty("failLater", true));
        QTRY_VERIFY(failing->error().contains("shared helper binding failure"));
        failing->close();
    }
};
QTEST_MAIN(UserThemeTest)
#include "user-theme.moc"
