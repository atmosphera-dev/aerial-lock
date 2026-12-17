#include "color-session.h"
#include <QtTest>
using namespace Aerial::Settings;

class ColorSessionTest : public QObject {
    Q_OBJECT
private slots:
    void beginAndReentryKeepTheOriginalSession()
    {
        ColorSession session;
        auto *model = session.model();
        QVERIFY(!session.active() && !session.attached() && !session.dirty());
        session.begin(QColor("#80101A33"), {{"backdrop", "file:///old.png"}, {"theme", "Macintosh.qml"}}, Qt::TabFocusReason);
        QVERIFY(session.active() && !session.dirty());
        QCOMPARE(session.saved(), QColor("#101A33"));
        QCOMPARE(session.previewFixture().value("backdrop").toString(), QString());
        QCOMPARE(session.openingFocusReason(), int(Qt::TabFocusReason));
        QVERIFY(model->opaque());
        QCOMPARE(model->planeModel(), InterActive::ColorEditState::Hsv);
        session.selectColor(QColor("#223B4D"));
        model->setDraft("hex", "#12");
        session.begin(Qt::red, {{"theme", "Windows7.qml"}}, Qt::MouseFocusReason);
        QCOMPARE(session.model(), model);
        QCOMPARE(session.saved(), QColor("#101A33"));
        QCOMPARE(session.draft(), QColor("#223B4D"));
        QCOMPARE(model->text("hex"), QString("#12"));
        QCOMPARE(session.previewFixture().value("theme").toString(), QString("Macintosh.qml"));
        QCOMPARE(session.openingFocusReason(), int(Qt::TabFocusReason));
    }
    void editsFeedBackFullPrecisionAuthority()
    {
        ColorSession session;
        session.begin(QColor::fromHsvF(.173, .687, .743), {}, Qt::OtherFocusReason);
        auto *model = session.model();
        QSignalSpy edits(model, &InterActive::ColorEditState::colorEdited);
        model->editPlaneHsv(.4321, .6789);
        QCOMPARE(edits.size(), 1);
        const auto proposed = edits.first().first().value<QColor>();
        QCOMPARE(session.draft(), proposed);
        QCOMPARE(model->colorValue(), proposed);
        QVERIFY(session.dirty());
        const QColor rounded(session.draft().name(QColor::HexRgb));
        QVERIFY(session.draft().redF() != rounded.redF() || session.draft().greenF() != rounded.greenF()
            || session.draft().blueF() != rounded.blueF());
        model->editHue(193.27);
        QCOMPARE(edits.size(), 2);
        QCOMPARE(session.draft(), edits.last().first().value<QColor>());
        QCOMPARE(model->colorValue(), session.draft());
    }
    void dirtyTracksPersistedRgbWithoutRoundingTheEditor()
    {
        ColorSession session;
        session.begin(Qt::black, {}, Qt::OtherFocusReason);
        auto *model = session.model();
        QSignalSpy edits(model, &InterActive::ColorEditState::colorEdited);
        model->editPlaneHsv(0, .001);
        QCOMPARE(edits.size(), 1);
        const auto precise = edits.first().first().value<QColor>();
        QVERIFY(precise.redF() > session.saved().redF());
        QCOMPARE(precise.name(QColor::HexRgb), session.saved().name(QColor::HexRgb));
        QVERIFY(!session.dirty());
        QCOMPARE(session.draft(), precise);
        QCOMPARE(model->colorValue(), precise);

        model->editPlaneHsv(0, .01);
        QVERIFY(session.draft().name(QColor::HexRgb) != session.saved().name(QColor::HexRgb));
        QVERIFY(session.dirty());
        model->editPlaneHsv(0, .001);
        QVERIFY(!session.dirty());
        for (const auto *channel : {"hex", "rgbRed", "rgbGreen", "rgbBlue"}) {
            model->setDraft(channel, "-");
            QVERIFY(session.dirty());
            QCOMPARE(session.draft(), precise);
            QCOMPARE(model->colorValue(), precise);
            model->revert(channel);
            QVERIFY(!session.dirty());
        }
    }
    void pendingAndInvalidTextAreUnsaved()
    {
        ColorSession session;
        QSignalSpy changes(&session, &ColorSession::changed);
        QSignalSpy chosen(&session, &ColorSession::chosen);
        session.begin(Qt::black, {}, Qt::OtherFocusReason);
        for (const auto *channel : {"hex", "rgbRed", "rgbGreen", "rgbBlue"}) {
            const auto before = changes.size();
            session.model()->setDraft(channel, "-");
            QVERIFY(session.dirty());
            QVERIFY(changes.size() > before);
            QVERIFY(!session.apply());
            QVERIFY(session.active() && session.dirty());
            QVERIFY(!session.model()->error(channel).isEmpty());
            QCOMPARE(chosen.size(), 0);
            session.model()->revert(channel);
            QVERIFY(!session.dirty());
        }
    }
    void detachAndAttachPreservePendingFields()
    {
        ColorSession session;
        session.attachView();
        session.begin(Qt::black, {}, Qt::OtherFocusReason);
        session.selectColor(QColor("#223B4D"));
        session.model()->setDraft("hex", "#12");
        session.model()->commit("hex");
        const auto fields = session.model()->fields();
        const auto draft = session.draft();
        session.detachView(); session.detachView();
        QVERIFY(!session.attached() && session.active() && session.dirty());
        session.attachView(); session.attachView();
        QVERIFY(session.attached());
        QCOMPARE(session.draft(), draft);
        QCOMPARE(session.model()->fields(), fields);
        QCOMPARE(session.saved(), QColor(Qt::black));
    }
    void selectionAndCancelRevertFieldsWithoutChoosing()
    {
        ColorSession session;
        QSignalSpy chosen(&session, &ColorSession::chosen);
        session.begin(QColor("#101A33"), {}, Qt::OtherFocusReason);
        session.model()->setDraft("rgbRed", "-");
        session.selectColor(QColor("#223B4D"));
        QVERIFY(!session.model()->pending("rgbRed"));
        QVERIFY(session.dirty());
        session.selectColor(session.saved());
        QVERIFY(!session.dirty());
        session.model()->setDraft("hex", "#12");
        session.cancel(); session.cancel();
        QVERIFY(!session.active() && !session.dirty());
        QCOMPARE(session.draft(), session.saved());
        QVERIFY(!session.model()->pending("hex"));
        QCOMPARE(chosen.size(), 0);
        session.begin(Qt::blue, {}, Qt::MouseFocusReason);
        QCOMPARE(session.saved(), QColor(Qt::blue));
    }
    void applyCommitsEveryChannelAndEmitsOnce()
    {
        ColorSession session;
        QSignalSpy chosen(&session, &ColorSession::chosen);
        session.begin(Qt::black, {}, Qt::OtherFocusReason);
        session.model()->setDraft("hex", "#abc");
        session.model()->setDraft("rgbRed", "34");
        session.model()->setDraft("rgbGreen", "59");
        session.model()->setDraft("rgbBlue", "77");
        QVERIFY(session.apply());
        QVERIFY(!session.active() && !session.dirty());
        QCOMPARE(chosen.size(), 1);
        QCOMPARE(chosen.first().first().toString(), QString("#223B4D"));
        for (const auto *channel : {"hex", "rgbRed", "rgbGreen", "rgbBlue"})
            QVERIFY(!session.model()->pending(channel));
        QVERIFY(!session.apply());
        QCOMPARE(chosen.size(), 1);
    }
    void rejectedDraftSurvivesUntilAccepted()
    {
        bool accept = false;
        QStringList attempts;
        ColorSession session(nullptr, [&](const QString &hex) {
            attempts.append(hex);
            return accept;
        });
        QSignalSpy chosen(&session, &ColorSession::chosen);
        session.begin(Qt::black, {}, Qt::OtherFocusReason);
        session.model()->setDraft("hex", "#abc");
        QVERIFY(!session.apply());
        QVERIFY(session.active() && session.dirty());
        QCOMPARE(session.draft(), QColor("#AABBCC"));
        QCOMPARE(session.saved(), QColor(Qt::black));
        QCOMPARE(chosen.size(), 0);

        accept = true;
        QVERIFY(session.apply());
        QVERIFY(!session.active() && !session.dirty());
        QCOMPARE(attempts, (QStringList{"#AABBCC", "#AABBCC"}));
        QCOMPARE(chosen.size(), 1);
        QCOMPARE(chosen.first().first().toString(), QString("#AABBCC"));
    }
};
QTEST_GUILESS_MAIN(ColorSessionTest)
#include "color-session.moc"
