#include "fixture.h"
#include "async-call.h"
#include "appearance-bridge.h"
#include "interactive-runtime.h"
#include "tray-controller.h"
#include "window-controller.h"
#include "window-presentation.h"
#include "common/client/client-support.h"
#include <Appearance.h>
#include <QApplication>
#include <QDBusConnectionInterface>
#include <QDBusVirtualObject>
#include <QDBusPendingCallWatcher>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QQuickItem>
#include <QTextStream>
#include <QSaveFile>
#include <QScopeGuard>
#include <QTextDocument>
#include <QtEndian>
#include <cmath>
#include <optional>
#include <utility>
using namespace Aerial;
using namespace Aerial::Settings;
using namespace Aerial::Settings::Test;

static double relativeLuminance(QRgb pixel)
{
    auto linear = [](int value) {
        const double srgb = value / 255.;
        return srgb <= .04045 ? srgb / 12.92 : std::pow((srgb + .055) / 1.055, 2.4);
    };
    return .2126 * linear(qRed(pixel)) + .7152 * linear(qGreen(pixel)) + .0722 * linear(qBlue(pixel));
}

static QQuickWindow *settingsWindow()
{
    for (auto *window : QGuiApplication::topLevelWindows())
        if (auto *quick = qobject_cast<QQuickWindow *>(window); quick && quick->title() == "Aerial") return quick;
    return nullptr;
}

static void clickSettingsItem(QQuickWindow *window, QQuickItem *item)
{
    QTest::mouseClick(window, Qt::LeftButton, {}, item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint());
}

static bool hasTwoToneContrast(const QImage &image)
{
    bool glyph = false, keyline = false;
    for (int y = 0; y < image.height(); ++y) for (int x = 0; x < image.width(); ++x) {
        const QRgb pixel = image.pixel(x, y);
        if (qAlpha(pixel) < 192) continue;
        const auto yLinear = relativeLuminance(pixel);
        glyph |= yLinear >= .8;
        keyline |= yLinear <= .2;
    }
    return glyph && keyline;
}

static bool hasColourArtwork(const QImage &image)
{
    int chromatic = 0;
    for (int y = 0; y < image.height(); ++y) for (int x = 0; x < image.width(); ++x) {
        const auto pixel = image.pixel(x, y);
        if (qAlpha(pixel) >= 192 && std::max({qRed(pixel), qGreen(pixel), qBlue(pixel)})
                - std::min({qRed(pixel), qGreen(pixel), qBlue(pixel)}) >= 30) ++chromatic;
    }
    return chromatic >= image.width() * image.height() / 8 && chromatic > 0;
}

static QImage decodePixmap(const TrayImage &wire)
{
    if (wire.width <= 0 || wire.height <= 0 || wire.width > 128 || wire.height > 128
        || wire.bytes.size() != wire.width * wire.height * 4) return {};
    QImage image(wire.width, wire.height, QImage::Format_ARGB32);
    for (int y = 0; y < wire.height; ++y) for (int x = 0; x < wire.width; ++x)
        image.setPixel(x, y, qFromBigEndian<quint32>(wire.bytes.constData() + 4 * (y * wire.width + x)));
    return image;
}

constexpr auto Portal = "org.freedesktop.portal.Desktop";
constexpr auto PortalPath = "/org/freedesktop/portal/desktop";
constexpr auto PortalInterface = "org.freedesktop.portal.Settings";
// An independent watcher peer: it uses only standard interface names and raw
// messages, not the production transport or menu types.
class WatcherPeer : public QDBusVirtualObject {
    Q_OBJECT
public:
    QDBusConnection bus = QDBusConnection::sessionBus();
    QStringList items; int registrations = 0, notifications = 0, hostDelay = 0, propertyReplies = 0; bool host = true, reject = false, holdReply = false;
    QList<QDBusMessage> heldReplies;
    uint scheme = 0;
    QString introspect(const QString &) const override { return {}; }
    bool handleMessage(const QDBusMessage &m, const QDBusConnection &) override
    {
        const auto a = m.arguments(); const auto method = m.member(); auto reply = [&](const QVariantList &values = {}) { bus.send(m.createReply(values)); };
        if (m.interface() == PortalInterface && (method == "Read" || method == "ReadOne")) {
            if (a.value(1).toString() == "color-scheme") reply({QVariant::fromValue(QDBusVariant(scheme))});
            else bus.send(m.createErrorReply(QDBusError::InvalidArgs, "No accent preference"));
            return true;
        }
        if (m.interface() == "org.freedesktop.Notifications") { ++notifications; reply({uint(1)}); return true; }
        if (m.interface() == "org.freedesktop.DBus.Properties") {
            if (m.path() != "/StatusNotifierWatcher" || method != "Get" || a.size() != 2
                || a[0].toString() != "org.kde.StatusNotifierWatcher" || a[1].toString() != "IsStatusNotifierHostRegistered") {
                bus.send(m.createErrorReply(QDBusError::InvalidArgs, "Unknown host-status request")); return true;
            }
            if (holdReply) heldReplies << m;
            else QTimer::singleShot(hostDelay, this, [this, m] { bus.send(m.createReply({QVariant::fromValue(QDBusVariant(host))})); ++propertyReplies; }); return true;
        }
        if (m.interface() == "org.kde.StatusNotifierWatcher" && method == "RegisterStatusNotifierItem") {
            items << (a[0].toString().startsWith('/') ? m.service() + a[0].toString() : a[0].toString()); ++registrations;
            if (reject) bus.send(m.createErrorReply(QDBusError::Failed, "registration rejected")); else reply(); return true;
        }
        if (m.interface() == "org.aeriallock.TrayPeer") {
            if (method == "Info") reply({items, registrations, notifications, propertyReplies});
            else if (method == "Delay") { hostDelay = a[0].toInt(); reply(); }
            else if (method == "Hold") { holdReply = true; reply(); }
            else if (method == "Release") {
                holdReply = false; const auto held = std::exchange(heldReplies, {});
                for (const auto &request : held) { bus.send(request.createReply({QVariant::fromValue(QDBusVariant(host))})); ++propertyReplies; }
                reply();
            }
            else if (method == "Reject") { reject = a[0].toBool(); reply(); }
            else if (method == "Host") {
                host = a[0].toBool(); auto s = QDBusMessage::createSignal("/StatusNotifierWatcher", "org.kde.StatusNotifierWatcher", host ? "StatusNotifierHostRegistered" : "StatusNotifierHostUnregistered"); bus.send(s); reply();
            } else if (method == "Replace") { bus.unregisterService("org.kde.StatusNotifierWatcher"); bus.registerService("org.kde.StatusNotifierWatcher"); reply(); }
            else if (method == "Scheme") {
                const auto previous = scheme;
                scheme = a.first().toUInt();
                if (!previous && scheme) bus.registerService(Portal);
                if (previous && !scheme) bus.unregisterService(Portal);
                if (scheme) {
                    auto changed = QDBusMessage::createSignal(PortalPath, PortalInterface, "SettingChanged");
                    changed << QString("org.freedesktop.appearance") << QString("color-scheme") << QVariant::fromValue(QDBusVariant(scheme));
                    bus.send(changed);
                }
                reply();
            }
            else if (method == "Quit") { reply(); QTimer::singleShot(0, qApp, &QCoreApplication::quit); }
            return true;
        }
        return false;
    }
};
class PeerProcess {
public:
    QProcess process;
    PeerProcess() { process.start(QCoreApplication::applicationFilePath(), {"--peer"}); }
    bool ready() { return QTest::qWaitFor([&] { return process.readAllStandardOutput().contains("READY"); }, 5000); }
    QDBusMessage call(const QString &method, const QVariantList &arguments = {})
    {
        auto m = QDBusMessage::createMethodCall("org.aeriallock.TrayPeer", "/TrayPeer", "org.aeriallock.TrayPeer", method); m.setArguments(arguments); return QDBusConnection::sessionBus().call(m);
    }
    int registrations() { return call("Info").arguments()[1].toInt(); }
    int replies() { return call("Info").arguments()[3].toInt(); }
    QString item() { return qdbus_cast<QStringList>(call("Info").arguments()[0]).last().section('/', 0, 0); }
    ~PeerProcess() { if (process.state() != QProcess::NotRunning) { call("Quit"); process.waitForFinished(5000); } }
};
class TrayTest : public QObject {
    Q_OBJECT
    QDBusMessage request(const QString &owner, const QString &path, const QString &interface, const QString &method, const QVariantList &arguments = {}, int *callbackCount = nullptr, std::optional<QDBusPendingCall> *observed = nullptr, QDBusConnection sender = QDBusConnection::sessionBus())
    {
        auto m = QDBusMessage::createMethodCall(owner, path, interface, method); m.setArguments(arguments);
        struct Result { QDBusMessage message; bool done = false; };
        auto state = std::make_shared<Result>(); QObject requestLifetime;
        const auto call = sender.asyncCall(m);
        if (observed) observed->emplace(call);
        Aerial::Settings::watch(&requestLifetime, call, [state, callbackCount](const QDBusMessage &reply) {
            if (callbackCount) ++*callbackCount;
            state->message = reply; state->done = true;
        });
        if (!QTest::qWaitFor([&] { return state->done; }, 5000)) return {};
        return state->message;
    }
private slots:
    void colorDraftOutlivesTheWindow_data()
    {
        QTest::addColumn<bool>("immediate");
        QTest::newRow("deferred disposal") << false;
        QTest::newRow("immediate reopen") << true;
    }
    void colorDraftOutlivesTheWindow()
    {
        QFETCH(bool, immediate);
        PeerProcess peer; QVERIFY(peer.ready()); Fixture f; QVERIFY(f.start());
        TrayController tray(*f.controller, QDBusConnection::sessionBus(), nullptr, [] { return true; });
        connect(&tray, &TrayController::changed, f.controller.get(), [&] { f.controller->setTrayKeepsAlive(tray.keepsAlive()); });
        tray.show(); QTRY_VERIFY(tray.keepsAlive());
        WindowController window(*f.controller); window.open({}, SettingsController::LockPage);
        QPointer<QQuickWindow> first = settingsWindow(); QVERIFY(first);
        QPointer<QQmlEngine> oldEngine = qmlEngine(first); QVERIFY(oldEngine);
        auto *session = f.controller->colorSession();
        const QColor baseline("#101A33");
        session->begin(baseline, {}, Qt::TabFocusReason);
        auto *drawer = first->findChild<QObject *>("colorDrawer"); QVERIFY(drawer);
        QTRY_VERIFY(drawer->property("opened").toBool());
        session->selectColor(QColor("#223B4D"));
        auto *hexField = first->findChild<QObject *>("hexField"); QVERIFY(hexField);
        auto *editor = hexField->findChild<QQuickItem *>("fieldEditor"); QVERIFY(editor);
        editor->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(editor->hasActiveFocus());
        QTest::keyClick(first, Qt::Key_A, Qt::ControlModifier);
        for (const char key : {'#', '1', '2'}) QTest::keyClick(first, key);
        QCOMPARE(session->model()->text("hex"), QString("#12"));
        QVERIFY(session->model()->pending("hex"));
        QVERIFY(!session->model()->commit("hex"));
        const auto fields = session->model()->fields();
        const auto draft = session->draft();
        f.cli({"config", "set", "backgroundColor", "\"#445566\""});
        QTRY_COMPARE(f.control("backgroundColor").value("value").toString(), QString("#445566"));
        QCOMPARE(session->saved(), baseline); QCOMPARE(session->draft(), draft);
        const auto revision = f.service->snapshot().revision;
        first->close();
        QVERIFY(!session->attached());
        QVERIFY(session->active() && f.controller->hasUnsavedEdits());
        if (!immediate) QTRY_VERIFY(!window.hasWindow());
        window.open();
        QVERIFY(first.isNull()); QVERIFY(oldEngine.isNull());
        QVERIFY(window.hasWindow()); QCOMPARE(window.page(), int(SettingsController::LockPage));
        auto *replacement = settingsWindow(); QVERIFY(replacement);
        drawer = replacement->findChild<QObject *>("colorDrawer"); QVERIFY(drawer);
        QTRY_VERIFY(drawer->property("opened").toBool());
        QCOMPARE(session->model()->fields(), fields);
        QCOMPARE(session->saved(), baseline); QCOMPARE(session->draft(), draft);
        hexField = replacement->findChild<QObject *>("hexField"); QVERIFY(hexField);
        editor = hexField->findChild<QQuickItem *>("fieldEditor"); QVERIFY(editor);
        QCOMPARE(editor->property("text").toString(), QString("#12"));
        QCOMPARE(hexField->property("error").toString(), QString("Needs 6 hex digits"));
        QCOMPARE(drawer->property("saved").value<QColor>(), baseline);
        QCOMPARE(drawer->property("draft").value<QColor>(), draft);
        auto *cancel = replacement->findChild<QQuickItem *>("cancelColor"); QVERIFY(cancel);
        clickSettingsItem(replacement, cancel);
        QTRY_VERIFY(!drawer->property("visible").toBool());
        QVERIFY(!session->active() && !f.controller->hasUnsavedEdits());
        QCOMPARE(f.service->snapshot().revision, revision);

        session->begin(QColor("#445566"), {}, Qt::OtherFocusReason);
        QTRY_VERIFY(drawer->property("opened").toBool());
        session->model()->setDraft("hex", "#abc");
        QSignalSpy mutations(f.service.get(), &Client::ServiceConnection::mutationFinished);
        auto *done = replacement->findChild<QQuickItem *>("applyColor"); QVERIFY(done);
        clickSettingsItem(replacement, done);
        QTRY_VERIFY(!session->active() && !drawer->property("visible").toBool());
        QTRY_VERIFY(!f.controller->hasUnsavedEdits());
        QCOMPARE(mutations.size(), 1);
        QCOMPARE(f.service->snapshot().user.value("backgroundColor").toString(), QString("#AABBCC"));
        QCOMPARE(f.controller->recentColors()->colors().first(), QString("#AABBCC"));

        session->begin(QColor("#AABBCC"), {}, Qt::OtherFocusReason);
        replacement->close();
        window.open({}, SettingsController::AboutPage);
        QCOMPARE(window.page(), int(SettingsController::AboutPage));
        QVERIFY(session->active());
        session->cancel();
    }
    void colorDraftSurvivesDiagnosticReopen()
    {
        PeerProcess peer;
        QVERIFY(peer.ready());
        Fixture fixture;
        QVERIFY(fixture.start());
        TrayController tray(*fixture.controller, QDBusConnection::sessionBus(), nullptr, [] { return true; });
        connect(&tray, &TrayController::changed, fixture.controller.get(), [&] {
            fixture.controller->setTrayKeepsAlive(tray.keepsAlive());
        });
        tray.show();
        QTRY_VERIFY(tray.keepsAlive());
        WindowController window(*fixture.controller);
        window.open({}, SettingsController::LockPage);
        const auto first = QPointer<QQuickWindow>(settingsWindow());
        QVERIFY(first);
        auto *session = fixture.controller->colorSession();
        session->begin(QColor("#101A33"), {}, Qt::OtherFocusReason);
        session->selectColor(QColor("#223B4D"));
        first->close();
        QTRY_VERIFY(first.isNull());
        QVERIFY(session->active() && session->dirty() && !session->attached());

        QFile config(fixture.paths.config);
        QVERIFY(config.open(QIODevice::ReadOnly));
        const auto original = config.readAll();
        config.close();
        QSaveFile broken(fixture.paths.config);
        QVERIFY(broken.open(QIODevice::WriteOnly));
        QCOMPARE(broken.write("{broken"), 7);
        QVERIFY(broken.commit());
        QTRY_COMPARE(window.panel(), QString("diagnostic"));
        window.open();
        auto *reopened = settingsWindow();
        QVERIFY(reopened);
        auto *drawer = reopened->findChild<QObject *>("colorDrawer");
        QVERIFY(drawer);
        QTRY_VERIFY(drawer->property("opened").toBool());
        auto *done = reopened->findChild<QQuickItem *>("applyColor");
        QVERIFY(done);
        QSignalSpy mutations(fixture.service.get(), &Client::ServiceConnection::mutationFinished);
        QSignalSpy recent(fixture.controller->recentColors(), &RecentColors::changed);
        clickSettingsItem(reopened, done);
        QVERIFY(session->active() && session->dirty());
        QCOMPARE(session->draft(), QColor("#223B4D"));
        QVERIFY(drawer->property("opened").toBool());
        QCOMPARE(mutations.size(), 0);
        QCOMPARE(recent.size(), 0);

        QSaveFile repaired(fixture.paths.config);
        QVERIFY(repaired.open(QIODevice::WriteOnly));
        QCOMPARE(repaired.write(original), original.size());
        QVERIFY(repaired.commit());
        QTRY_COMPARE(window.panel(), QString("settings"));
        clickSettingsItem(reopened, done);
        QTRY_VERIFY(!session->active() && !drawer->property("visible").toBool());
        QTRY_COMPARE(mutations.size(), 1);
        QTRY_COMPARE(recent.size(), 1);
        QCOMPARE(fixture.service->snapshot().user.value("backgroundColor"), QJsonValue("#223B4D"));
    }
    void pendingColorTextRequiresDiscardWithoutTray()
    {
        Fixture f; QVERIFY(f.start());
        WindowController window(*f.controller); window.open({}, SettingsController::LockPage);
        auto *quick = settingsWindow(); QVERIFY(quick);
        auto *session = f.controller->colorSession();
        session->begin(Qt::black, {}, Qt::OtherFocusReason);
        auto *drawer = quick->findChild<QObject *>("colorDrawer"); QVERIFY(drawer);
        QTRY_VERIFY(drawer->property("opened").toBool());
        session->model()->setDraft("hex", "#12");
        QSignalSpy discarded(f.controller.get(), &SettingsController::discardConfirmed);
        QSignalSpy mutations(f.service.get(), &Client::ServiceConnection::mutationFinished);
        quick->close();
        QVERIFY(window.hasWindow() && session->attached() && session->active());
        auto *dialog = quick->findChild<QObject *>("discardDialog"); QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(session->model()->text("hex"), QString("#12"));
        auto *discard = quick->findChild<QQuickItem *>("discardEdits"); QVERIFY(discard);
        clickSettingsItem(quick, discard);
        QCOMPARE(discarded.size(), 1);
        QCOMPARE(mutations.size(), 0);
    }
    void requestTimeoutCancelsItsCallback()
    {
        PeerProcess peer; QVERIFY(peer.ready()); peer.call("Hold");
        int callbacks = 0; std::optional<QDBusPendingCall> pending;
        const auto reply = request("org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher", "org.freedesktop.DBus.Properties", "Get", {"org.kde.StatusNotifierWatcher", "IsStatusNotifierHostRegistered"}, &callbacks, &pending);
        QCOMPARE(reply.type(), QDBusMessage::InvalidMessage);
        QVERIFY(pending.has_value()); QDBusPendingCallWatcher completion(*pending); QVERIFY(!completion.isFinished());
        peer.call("Release"); QTRY_VERIFY(completion.isFinished()); QCOMPARE(completion.reply().type(), QDBusMessage::ReplyMessage); QCOMPARE(callbacks, 0);
        QCOMPARE(request("org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher", "org.freedesktop.DBus.Properties", "Get", {"org.kde.StatusNotifierWatcher", "IsStatusNotifierHostRegistered"}, &callbacks).type(), QDBusMessage::ReplyMessage);
        QCOMPARE(callbacks, 1);
    }
    void contextMenuIsNotPrimaryActivation()
    {
        PeerProcess peer; QVERIFY(peer.ready()); QMenu menu; menu.addAction("Fetch now");
        TrayItem item(menu, "org.kde.StatusNotifierWatcher"); QSignalSpy opened(&item, &TrayItem::openRequested);
        item.ContextMenu(50, 50); QCOMPARE(opened.size(), 0);
        const auto platform = QGuiApplication::platformName();
        if (platform.startsWith("wayland") || platform == "offscreen" || platform == "minimal") QVERIFY(!menu.isVisible());
        else {
            QVERIFY(menu.isVisible()); QVERIFY(QTest::qWaitForWindowExposed(menu.windowHandle()));
            auto *action = menu.actions().first(); QSignalSpy triggered(action, &QAction::triggered);
            QTest::mouseClick(&menu, Qt::LeftButton, {}, menu.actionGeometry(action).center());
            QCOMPARE(triggered.size(), 1);
        }
        menu.close();
    }
    void slowHostIsNotSupersededByTimer()
    {
        PeerProcess peer; QVERIFY(peer.ready()); peer.call("Delay", {2500});
        Fixture f; QVERIFY(f.start());
        TrayController tray(*f.controller, QDBusConnection::sessionBus(), nullptr, [] { return true; });
        tray.show(); QTRY_COMPARE_WITH_TIMEOUT(peer.registrations(), 1, 6000);
        QVERIFY(f.controller->tray().value("visible").toBool());
    }
    void registrationFailureCanRecover()
    {
        PeerProcess peer; QVERIFY(peer.ready()); peer.call("Reject", {true}); Fixture f; QVERIFY(f.start());
        TrayController tray(*f.controller, QDBusConnection::sessionBus(), nullptr, [] { return true; }); tray.show();
        QTRY_VERIFY(f.controller->tray().value("message").toString().contains("Couldn't show"));
        QVERIFY(!f.controller->tray().value("visible").toBool());
        peer.call("Reject", {false}); peer.call("Host", {true});
        QTRY_VERIFY(f.controller->tray().value("visible").toBool());
        QTRY_VERIFY(!f.controller->tray().value("message").toString().contains("Couldn't show"));
    }
    void activatingExistingWindowPreservesItsState()
    {
        Fixture f; QVERIFY(f.start()); WindowController window(*f.controller); window.open();
        QQuickWindow *quick = nullptr;
        for (auto *candidate : QGuiApplication::topLevelWindows()) if ((quick = qobject_cast<QQuickWindow *>(candidate))) break;
        QVERIFY(quick);
        for (const auto state : {Qt::WindowMaximized, Qt::WindowFullScreen}) {
            quick->setWindowStates(state); window.open(); QCOMPARE(quick->windowStates(), Qt::WindowStates(state));
        }
        quick->hide(); quick->setWindowStates(Qt::WindowMinimized);
        window.open(); QVERIFY(quick->isVisible()); QVERIFY(!(quick->windowStates() & Qt::WindowMinimized));
        window.open({{"activation-token", "test-mapped-token"}});
        QVERIFY(!qEnvironmentVariableIsSet("XDG_ACTIVATION_TOKEN"));
        quick->close(); QTRY_VERIFY(!window.hasWindow());
        window.open({{"activation-token", "test-first-show-token"}});
        QVERIFY(window.hasWindow()); QVERIFY(!qEnvironmentVariableIsSet("XDG_ACTIVATION_TOKEN"));
    }
    void windowPresentationRequestsInOrder()
    {
        struct WindowProbe {
            QStringList calls;
            Qt::WindowStates state = Qt::WindowMaximized | Qt::WindowMinimized;
            Qt::WindowStates windowStates() const { return state; }
            void setWindowStates(Qt::WindowStates next) { state = next; calls << "unminimize"; }
            void setVisible(bool visible) { calls << (visible ? "show" : "hide"); }
            void raise() { calls << "raise"; }
            void requestActivate() { calls << "requestActivate"; }
        } tray, launcher, offscreen;
        requestWindowPresentation(tray, true, false);
        QCOMPARE(tray.state, Qt::WindowStates(Qt::WindowMaximized));
        QCOMPARE(tray.calls, (QStringList{"unminimize", "show", "raise", "requestActivate"}));
        requestWindowPresentation(launcher, true, true);
        QCOMPARE(launcher.calls, (QStringList{"unminimize", "show", "raise"}));
        requestWindowPresentation(offscreen, false, false);
        QCOMPARE(offscreen.calls, (QStringList{"unminimize", "show", "requestActivate"}));
    }
    void statusNotifierActivatesTheExistingWindowWithoutTokens()
    {
        PeerProcess peer; QVERIFY(peer.ready()); QMenu menu; menu.addAction("Open Aerial");
        TrayItem item(menu, "org.kde.StatusNotifierWatcher"); QSignalSpy opened(&item, &TrayItem::openRequested);
        Fixture f; QVERIFY(f.start()); WindowController window(*f.controller); window.open();
        connect(&item, &TrayItem::openRequested, &window, [&] { window.open(); });
        QQuickWindow *quick = nullptr;
        for (auto *candidate : QGuiApplication::topLevelWindows()) if ((quick = qobject_cast<QQuickWindow *>(candidate))) break;
        QVERIFY(quick);
        QTRY_COMPARE(peer.registrations(), 1);
        const auto owner = peer.item();
        auto sni = [&](const char *method, const QVariantList &args) {
            return request(owner, "/StatusNotifierItem", "org.kde.StatusNotifierItem", method, args);
        };
        const auto introspection = request(owner, "/StatusNotifierItem", "org.freedesktop.DBus.Introspectable", "Introspect", {});
        QCOMPARE(introspection.type(), QDBusMessage::ReplyMessage);
        const auto xml = introspection.arguments().value(0).toString();
        QVERIFY(xml.contains("org.kde.StatusNotifierItem"));
        QVERIFY(xml.contains("name=\"Activate\""));
        QVERIFY(!xml.contains("ProvideXdgActivationToken"));
        for (const auto *method : {"Activate", "SecondaryActivate"}) {
            for (const auto state : {Qt::WindowNoState, Qt::WindowMinimized, Qt::WindowMaximized}) {
                quick->setWindowStates(state);
                if (state == Qt::WindowNoState) quick->hide();
                QCOMPARE(sni(method, {0, 0}).type(), QDBusMessage::ReplyMessage);
                QCOMPARE(opened.size(), 1);
                QVERIFY(opened.takeFirst().isEmpty());
                QVERIFY(quick->isVisible());
                QCOMPARE(quick->windowStates(), Qt::WindowStates(state) & ~Qt::WindowMinimized);
                QVERIFY(!qEnvironmentVariableIsSet("XDG_ACTIVATION_TOKEN"));
            }
        }
        for (const auto *method : {"ContextMenu", "Scroll"}) {
            const QVariantList args = QString(method) == "Scroll" ? QVariantList{1, "vertical"} : QVariantList{0, 0};
            QCOMPARE(sni(method, args).type(), QDBusMessage::ReplyMessage);
            QCOMPARE(opened.size(), 0);
        }
        QCOMPARE(request(owner, "/MenuBar", "com.canonical.dbusmenu", "Event", {0, "closed", QVariant::fromValue(QDBusVariant(0)), uint(0)}).type(), QDBusMessage::ReplyMessage);
        QCOMPARE(opened.size(), 0);
    }
    void statusClassification()
    {
        for (const auto &reason : {"Offline", "Metered", "NoRemoteSources", "PlaybackProtected"}) {
            QVariantMap p{{"DeferReason", reason}, {"State", "error"}}; QVERIFY(!StatusModel::needsAttention(p));
        }
        const QVariantMap healthy{{"DeferReason", "CacheFull"}, {"State", "deferred"}, {"ReadyClips", 1}, {"MaxBytes", 1000}};
        QVERIFY(!StatusModel::needsAttention(healthy));
        QCOMPARE(StatusModel::badge(healthy, false, false), QString("ready"));
        QVERIFY(StatusModel::needsAttention({{"DeferReason", "TransferFailed"}, {"State", "error"}}));
        QVERIFY(StatusModel::needsAttention({{"DeferReason", "StorageError"}}));
        QVERIFY(StatusModel::needsAttention({{"DeferReason", "InvalidConfig"}, {"SettingsDiagnostics", QVariantList{QVariantMap{{"severity", "warning"}, {"code", "InvalidField"}}}}}));
        QVERIFY(StatusModel::needsAttention({{"SettingsDiagnostics", QVariantList{QVariantMap{{"severity", "error"}}}}}));
        QVERIFY(!StatusModel::needsAttention({{"SettingsDiagnostics", QVariantList{QVariantMap{{"severity", "warning"}}}}}));
        QCOMPARE(StatusModel::badge({}, false, false), QString("ready"));
        QCOMPARE(StatusModel::badge({}, true, true), QString("downloading"));
        QCOMPARE(StatusModel::badge({}, false, true), QString("paused"));
        QCOMPARE(StatusModel::badge({{"DeferReason", "StorageError"}}, false, false), QString("problem"));
        Client::ServiceConnection::Snapshot snapshot;
        snapshot.effective = QJsonObject{{"acquisition", QJsonObject{{"automatic", QJsonObject{{"enabled", false}}}}}};
        snapshot.jobs = {QVariantMap{{"State", "downloading"}, {"Cancellable", true}, {"Details", QVariantMap{{"assetTitle", "Manual clip"}}}}};
        QCOMPARE(StatusFormatter::summary(snapshot), QString("Downloading Manual clip"));
    }
    void statusLinesAndGlyphUseSharedFacts()
    {
        using Glyph = TrayPresentation::Glyph;
        Client::ServiceConnection::Snapshot snapshot;
        snapshot.effective = {{"acquisition", QJsonObject{{"automatic", QJsonObject{{"enabled", true}}}}}};
        snapshot.properties = {{"ReadyClips", 1234}};
        const QDateTime now(QDate(2026, 12, 6), QTime(17, 44));
        const QTime nextTime(18, 40);
        const auto next = QDateTime(now.date(), nextTime).toSecsSinceEpoch();
        const FormatSettings us({{"region", "en_US"}, {"clock", "12"}});
        const FormatSettings de({{"region", "de_DE"}, {"clock", "24"}});
        auto project = [&](const FormatSettings &formats, qint64 nextCheck) {
            return TrayPresentation::project(StatusModel::project(snapshot), formats, nextCheck, now);
        };
        auto visual = project(us, next);
        QCOMPARE(visual.glyph, Glyph::Ready);
        QCOMPARE(visual.statusLine, QString("Up to date"));
        QCOMPARE(visual.scheduleLine, "1,234 videos ready. Next check " + QLocale("en_US").toString(nextTime, QLocale::ShortFormat));
        QCOMPARE(project(de, next).scheduleLine, QString("1.234 videos ready. Next check 18:40"));

        snapshot.properties["ReadyClips"] = 1;
        QCOMPARE(project(us, now.toSecsSinceEpoch() - 1).scheduleLine, QString("1 video ready. Next check Soon"));
        QCOMPARE(project(us, 0).scheduleLine, QString("1 video ready. Next check Soon"));
        snapshot.effective = {{"acquisition", QJsonObject{{"automatic", QJsonObject{{"enabled", false}}}}}};
        visual = project(us, next);
        QCOMPARE(visual.glyph, Glyph::Paused);
        QCOMPARE(visual.statusLine, QString("Paused"));

        QVariantMap job{{"State", "downloading"}, {"Cancellable", true}, {"TotalBytes", 100}, {"ReceivedBytes", 51},
            {"TotalKnown", true}, {"Details", QVariantMap{{"assetTitle", "Greenland\nCoast"}}}};
        snapshot.jobs = {job};
        visual = project(us, next);
        QCOMPARE(visual.glyph, Glyph::Downloading);
        QCOMPARE(visual.progress, .51);
        QCOMPARE(visual.statusLine, QString("Downloading Greenland Coast, 51%"));
        job["TotalKnown"] = false;
        snapshot.jobs = {job};
        visual = project(us, next);
        QCOMPARE(visual.glyph, Glyph::Downloading);
        QCOMPARE(visual.progress, 0.);
        QCOMPARE(visual.statusLine, QString("Downloading Greenland Coast"));

        snapshot.jobs.clear();
        snapshot.properties["DeferReason"] = "StorageError";
        visual = project(us, next);
        QCOMPARE(visual.glyph, Glyph::Attention); // Legacy services supply the reason without an Outcome.
        QVERIFY(visual.needsAttention);
        snapshot.properties["Outcome"] = "storage-error";
        visual = project(us, next);
        QCOMPARE(visual.glyph, Glyph::Attention);
        QVERIFY(visual.needsAttention);
        QCOMPARE(visual.statusLine, QString("Cache needs attention"));
        snapshot.properties["Outcome"] = "waiting";
        QVERIFY(!project(us, next).needsAttention);
    }
    void colouredArtworkAndOverlaysHaveDistinctGeometry()
    {
        using Glyph = TrayPresentation::Glyph;
        auto artwork = [](Glyph glyph, double progress = 0.) { return TrayPresentation::trayIcon(glyph, 56, progress); };
        const auto ready = artwork(Glyph::Ready);
        QCOMPARE(ready.format(), QImage::Format_ARGB32);
        const QImage bundled(":/settings/assets/icons/64.png");
        QCOMPARE(ready, bundled.scaled(56, 56, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                            .convertToFormat(QImage::Format_ARGB32));
        QCOMPARE(TrayPresentation::trayIconName(Glyph::Ready), QString("org.aeriallock.AerialSettings"));

        const auto unknown = artwork(Glyph::Downloading);
        const auto partial = artwork(Glyph::Downloading, .51);
        const auto full = artwork(Glyph::Downloading, 1.);
        const auto track = relativeLuminance(unknown.pixel(49, 28));
        QVERIFY(track > 0 && track < .4);
        QVERIFY(relativeLuminance(partial.pixel(49, 28)) >= .8); // The arc advances clockwise from twelve.
        QCOMPARE(partial.pixelColor(6, 28), unknown.pixelColor(6, 28));
        QVERIFY(relativeLuminance(full.pixel(6, 28)) >= .8);
        QVERIFY(TrayPresentation::trayIconName(Glyph::Downloading).isEmpty());

        const auto pause = artwork(Glyph::Paused);
        QCOMPARE(pause.pixelColor(39, 43), QColor("#fafbfc"));
        QCOMPARE(pause.pixelColor(45, 43), QColor("#fafbfc"));
        QCOMPARE(pause.pixelColor(43, 43), QColor("#172338"));
        QVERIFY(TrayPresentation::trayIconName(Glyph::Paused).isEmpty());

        const auto attention = artwork(Glyph::Attention);
        QCOMPARE(attention.pixelColor(39, 43), QColor("#ff5147"));
        QCOMPARE(attention.pixelColor(42, 40), QColor("#fafbfc"));
        QVERIFY(TrayPresentation::trayIconName(Glyph::Attention).isEmpty());
        for (const auto &image : {unknown, partial, full, pause, attention}) {
            QVERIFY(image != ready);
            // This box lies strictly inside the ring and above/left of the badge.
            QCOMPARE(image.copy(20, 20, 11, 11), ready.copy(20, 20, 11, 11));
        }
        for (const int size : {16, 22, 24, 32, 44, 48, 64}) {
            for (const auto glyph : {Glyph::Ready, Glyph::Paused, Glyph::Attention, Glyph::Downloading}) {
                const auto image = TrayPresentation::trayIcon(glyph, size);
                QCOMPARE(image.size(), QSize(size, size));
                QCOMPARE(image.pixelColor(0, 0).alpha(), 0);
                QVERIFY2(hasColourArtwork(image), qPrintable(QString("size=%1 state=%2").arg(size).arg(int(glyph))));
            }
            QVERIFY(hasTwoToneContrast(TrayPresentation::trayIcon(Glyph::Downloading, size, .51)));
            QVERIFY(hasTwoToneContrast(TrayPresentation::trayIcon(Glyph::Downloading, size, 1.)));
        }
    }
    void iconChangesPublishTheWholeSnapshot()
    {
        PeerProcess peer; QVERIFY(peer.ready()); QMenu menu;
        TrayItem item(menu, "org.kde.StatusNotifierWatcher");
        QSignalSpy iconChanged(&item, &TrayItem::NewIcon);
        QSignalSpy attentionChanged(&item, &TrayItem::NewAttentionIcon);
        QSignalSpy tooltipChanged(&item, &TrayItem::NewToolTip);
        const TrayImages first{{1, 1, QByteArray::fromHex("ffff0000")}};
        const TrayImages second{{1, 1, QByteArray::fromHex("ff0000ff")}};
        item.update("Active", {"old", first}, {"attention", first}, "status");
        QCOMPARE(iconChanged.size(), 1); QCOMPARE(attentionChanged.size(), 1); QCOMPARE(tooltipChanged.size(), 1);
        item.update("NeedsAttention", {"new", first}, {"urgent", first}, "status"); // Name-only changes.
        QCOMPARE(iconChanged.size(), 2); QCOMPARE(attentionChanged.size(), 2); QCOMPARE(tooltipChanged.size(), 2);
        QCOMPARE(item.tooltip().icon, QString("new"));
        item.update("NeedsAttention", {"new", second}, {"urgent", second}, "status"); // Pixel-only changes.
        QCOMPARE(iconChanged.size(), 3); QCOMPARE(attentionChanged.size(), 3); QCOMPARE(tooltipChanged.size(), 3);
        QCOMPARE(item.tooltip().images, second);
        item.update("NeedsAttention", {"new", second}, {"urgent", second}, "updated");
        item.update("NeedsAttention", {"new", second}, {"urgent", second}, "updated");
        QCOMPARE(iconChanged.size(), 3); QCOMPARE(attentionChanged.size(), 3); QCOMPARE(tooltipChanged.size(), 4);

        QTRY_COMPARE(peer.registrations(), 1);
        const TrayIcon downloading{{}, {{16, 16, QByteArray(16 * 16 * 4, '\0')}}};
        item.update("Active", downloading, {"urgent", second}, "Downloading, 51%");
        const auto got = request(peer.item(), "/StatusNotifierItem", "org.freedesktop.DBus.Properties", "GetAll", {"org.kde.StatusNotifierItem"});
        QCOMPARE(got.type(), QDBusMessage::ReplyMessage);
        const auto properties = qdbus_cast<QVariantMap>(got.arguments().first());
        QVERIFY(Client::unpack(properties.value("IconName")).toString().isEmpty());
        QCOMPARE(qdbus_cast<TrayImages>(properties.value("IconPixmap")), downloading.pixmaps);
        QCOMPARE(qdbus_cast<TrayTooltip>(properties.value("ToolTip")).images, downloading.pixmaps);
    }
    void exportedArtworkIgnoresPaletteAndPortal()
    {
        PeerProcess peer; QVERIFY(peer.ready()); Fixture f; QVERIFY(f.start());
        const auto previous = QApplication::palette();
        const auto restore = qScopeGuard([&] { QApplication::setPalette(previous); });
        auto light = previous, dark = previous;
        light.setColor(QPalette::Window, Qt::white); light.setColor(QPalette::WindowText, Qt::black);
        dark.setColor(QPalette::Window, Qt::black); dark.setColor(QPalette::WindowText, Qt::white);
        QApplication::setPalette(light);
        TrayController tray(*f.controller, QDBusConnection::sessionBus(), nullptr, [] { return true; });
        tray.show(); QTRY_COMPARE(peer.registrations(), 1);
        QQmlEngine engine; configureInterActive(engine); AppearanceBridge bridge(engine);
        auto *appearance = engine.singletonInstance<InterActive::Appearance *>("InterActive.Foundation", "Appearance");
        const auto owner = peer.item();
        auto properties = [&] {
            const auto result = request(owner, "/StatusNotifierItem", "org.freedesktop.DBus.Properties", "GetAll", {"org.kde.StatusNotifierItem"});
            return qdbus_cast<QVariantMap>(result.arguments().value(0));
        };
        auto iconFrom = [](const QVariantMap &p, const QString &prefix) {
            return TrayIcon{Client::unpack(p.value(prefix + "Name")).toString(), qdbus_cast<TrayImages>(p.value(prefix + "Pixmap"))};
        };
        QCOMPARE(appearance->scheme(), QString("light")); // No portal owner.
        const auto before = properties();
        const auto base = iconFrom(before, "Icon");
        const auto attention = iconFrom(before, "AttentionIcon");
        QCOMPARE(base.pixmaps.size(), 7); QCOMPARE(attention.pixmaps.size(), 7);
        for (const auto &image : attention.pixmaps) QVERIFY(hasColourArtwork(decodePixmap(image)));
        auto compare = [&] {
            const auto next = properties();
            QVERIFY(iconFrom(next, "Icon") == base);
            QVERIFY(iconFrom(next, "AttentionIcon") == attention);
        };
        QApplication::setPalette(dark);
        QTRY_COMPARE(appearance->scheme(), QString("dark"));
        compare();
        QCOMPARE(peer.call("Scheme", {uint(2)}).type(), QDBusMessage::ReplyMessage);
        QTRY_COMPARE(appearance->scheme(), QString("light"));
        compare();
        QCOMPARE(peer.call("Scheme", {uint(1)}).type(), QDBusMessage::ReplyMessage);
        QTRY_COMPARE(appearance->scheme(), QString("dark"));
        compare();
        QCOMPARE(peer.call("Scheme", {uint(0)}).type(), QDBusMessage::ReplyMessage);
        QApplication::setPalette(light);
        QTRY_COMPARE(appearance->scheme(), QString("light"));
        compare();
    }
    void pageActionsOpenTheWindow_data()
    {
        QTest::addColumn<QString>("outcome");
        QTest::addColumn<QString>("action");
        QTest::addColumn<int>("page");
        QTest::newRow("configuration") << "config-invalid" << "open-configuration" << int(SettingsController::OverviewPage);
        QTest::newRow("about") << "unknown-failure" << "open-about" << int(SettingsController::AboutPage);
        QTest::newRow("source that is gone") << "connection-failed" << "retry-check" << int(SettingsController::SourcesPage);
    }
    void pageActionsOpenTheWindow()
    {
        QFETCH(QString, outcome); QFETCH(QString, action); QFETCH(int, page);
        Fixture f; QVERIFY(f.start());
        TrayController tray(*f.controller, QDBusConnection::sessionBus(), nullptr, [] { return true; });
        WindowController window(*f.controller);
        connect(&tray, &TrayController::openRequested, &window, [&](int target, const QVariantMap &p) { window.open(p, target); });
        auto &snapshot = const_cast<Client::ServiceConnection::Snapshot &>(f.service->snapshot());
        snapshot.properties.insert(QVariantMap{{"Outcome", outcome}, {"OutcomeOperation", "refresh"},
            {"OutcomeScope", QStringList{"removed"}}});
        emit f.service->changed();
        QCOMPARE(f.controller->statusModel()->facts().value("primaryActionId").toString(), action);
        QVERIFY(!window.hasWindow());
        tray.actions().actions().at(3)->trigger();
        QVERIFY(window.hasWindow());
        QCOMPARE(window.page(), page);
    }
    void tooltipTreatsTitlesAsPlainText()
    {
        QMenu menu; PeerProcess peer; QVERIFY(peer.ready());
        // Observe the actual exported property, then decode it as a rich-text
        // tray host does. Markup in manifest titles must remain literal text.
        TrayItem item(menu, "org.kde.StatusNotifierWatcher");
        const QString text = "Downloading <b>Grand & Canyon</b>\n4 videos ready";
        item.update("Active", {}, {}, text);
        QTRY_COMPARE(peer.registrations(), 1);
        const auto reply = request(peer.item(), "/StatusNotifierItem", "org.freedesktop.DBus.Properties", "GetAll", {"org.kde.StatusNotifierItem"});
        QCOMPARE(reply.type(), QDBusMessage::ReplyMessage);
        const auto tooltip = qdbus_cast<TrayTooltip>(qdbus_cast<QVariantMap>(reply.arguments().first()).value("ToolTip"));
        QVERIFY(!tooltip.text.contains("<b>"));
        QTextDocument rendered; rendered.setHtml(tooltip.text);
        QCOMPARE(rendered.toPlainText(), text);
    }
    void protocolAndLifetime()
    {
        PeerProcess peer; QVERIFY(peer.ready()); Fixture f; QVERIFY(f.start());
        f.cli({"config", "set", "formats.region", "\"en_US\""});
        f.cli({"config", "set", "formats.clock", "\"24\""});
        QTRY_COMPARE(f.controller->formats().value("clock").toString(), QString("24"));
        QTRY_VERIFY(f.controller->viewfinder().value("nextCheck") != "Soon");
        // Offscreen has no desktop platform integration. Inject only the Qt
        // availability observation; SNI host state still comes from the peer.
        TrayController tray(*f.controller, QDBusConnection::sessionBus(), nullptr, [] { return true; }); WindowController window(*f.controller);
        connect(&tray, &TrayController::openRequested, &window, [&](int page, const QVariantMap &p) { window.open(p, page); });
        QVERIFY(!window.hasWindow()); tray.show(); QTRY_COMPARE(peer.registrations(), 1);
        QVERIFY(!window.hasWindow()); QVERIFY(f.controller->tray().value("available").toBool());
        const auto owner = peer.item();
        auto result = request(owner, "/StatusNotifierItem", "org.freedesktop.DBus.Properties", "GetAll", {"org.kde.StatusNotifierItem"});
        QCOMPARE(result.type(), QDBusMessage::ReplyMessage);
        const auto p = Client::unpack(result.arguments().first()).toMap();
        QCOMPARE(p.value("Status").toString(), QString("Active")); QCOMPARE(p.value("Title").toString(), QString("Aerial"));
        QCOMPARE(p.value("Category").toString(), QString("ApplicationStatus")); QVERIFY(!p.value("ItemIsMenu").toBool());
        QVERIFY(p.value("IconName").toString().isEmpty());
        QVERIFY(p.value("AttentionIconName").toString().isEmpty());
        QVERIFY(p.value("IconThemePath").toString().isEmpty());
        const auto tooltip = qdbus_cast<TrayTooltip>(qdbus_cast<QVariantMap>(result.arguments().first()).value("ToolTip"));
        QCOMPARE(tooltip.title, QString("Aerial")); QVERIFY(tooltip.text.contains("Paused")); QVERIFY(tooltip.text.contains("videos ready"));
        QCOMPARE(tooltip.icon, p.value("IconName").toString());
        const auto icons = qdbus_cast<TrayImages>(qdbus_cast<QVariantMap>(result.arguments().first()).value("IconPixmap"));
        QCOMPARE(icons.size(), 7); for (const auto &icon : icons) { QCOMPARE(icon.width, icon.height); QCOMPARE(icon.bytes.size(), icon.width * icon.height * 4); }
        for (const auto &icon : icons) QVERIFY2(hasColourArtwork(decodePixmap(icon)), qPrintable(QString::number(icon.width)));
        QCOMPARE(tooltip.images, icons);
        // Independent gdbus introspection validates the wire signatures rather
        // than relying solely on round-tripping our own marshallers.
        QProcess introspect; introspect.start("gdbus", {"introspect", "--session", "--dest", owner, "--object-path", "/StatusNotifierItem"});
        QVERIFY2(introspect.waitForStarted(5000), qPrintable(introspect.errorString()));
        QTRY_COMPARE(introspect.state(), QProcess::NotRunning); const auto xml = introspect.readAllStandardOutput();
        QCOMPARE(introspect.exitStatus(), QProcess::NormalExit); QCOMPARE(introspect.exitCode(), 0);
        QVERIFY(xml.contains("a(iiay) IconPixmap")); QVERIFY(xml.contains("(sa(iiay)ss) ToolTip")); QVERIFY(xml.contains("readonly o Menu"));
        result = request(owner, "/MenuBar", "com.canonical.dbusmenu", "GetLayout", {0, -1, QStringList{}});
        QCOMPARE(result.type(), QDBusMessage::ReplyMessage); QCOMPARE(result.signature(), QString("u(ia{sv}av)"));
        const auto layout = qdbus_cast<MenuLayout>(result.arguments()[1]); QCOMPARE(layout.children.size(), 8);
        enum Row { Status, Schedule, StatusSeparator, Primary, Automatic, ActionSeparator, Open, Hide };
        auto item = [&](int index) { return qdbus_cast<MenuLayout>(layout.children[index].variant()); };
        QCOMPARE(item(Status).properties.value("label").toString(), QString("Paused"));
        const auto schedule = item(Schedule).properties.value("label").toString();
        QVERIFY(schedule.startsWith(QLocale("en_US").toString(0) + " videos ready. Next check "));
        const auto next = QDateTime::fromSecsSinceEpoch(f.controller->serviceProperties().value("NextCheck").toLongLong());
        QCOMPARE(schedule, "0 videos ready. Next check " + next.toString("HH:mm"));
        QCOMPARE(tooltip.text, "Paused<br/>" + schedule);
        for (const auto index : {Status, Schedule}) QVERIFY(!item(index).properties.value("enabled").toBool());
        for (const auto index : {StatusSeparator, ActionSeparator}) QCOMPARE(item(index).properties.value("type").toString(), QString("separator"));
        QCOMPARE(item(Primary).properties.value("label").toString(), QString("Download now"));
        QCOMPARE(item(Automatic).properties.value("label").toString(), QString("Resume automatic downloads"));
        QCOMPARE(item(Open).properties.value("label").toString(), QString("Open Aerial"));
        QCOMPARE(item(Hide).properties.value("label").toString(), QString("Hide tray icon"));
        for (const auto index : {Primary, Automatic, Open, Hide}) QVERIFY(item(index).properties.value("enabled").toBool());
        result = request(owner, "/MenuBar", "com.canonical.dbusmenu", "GetGroupProperties", {QVariant::fromValue(MenuIds{item(Status).id, item(Primary).id}), QStringList{"label"}});
        QCOMPARE(result.signature(), QString("a(ia{sv})")); QCOMPARE(qdbus_cast<MenuPropertiesList>(result.arguments()[0]).size(), 2);
        result = request(owner, "/MenuBar", "com.canonical.dbusmenu", "GetProperty", {item(Primary).id, "label"}); QCOMPARE(result.signature(), QString("v"));
        QCOMPARE(request(owner, "/MenuBar", "com.canonical.dbusmenu", "AboutToShow", {0}).signature(), QString("b"));
        QCOMPARE(request(owner, "/MenuBar", "com.canonical.dbusmenu", "Event", {0, "opened", QVariant::fromValue(QDBusVariant(0)), uint(0)}).type(), QDBusMessage::ReplyMessage);
        result = request(owner, "/MenuBar", "com.canonical.dbusmenu", "AboutToShowGroup", {QVariant::fromValue(MenuIds{0, 999})}); QCOMPARE(result.signature(), QString("aiai"));
        QCOMPARE(qdbus_cast<MenuIds>(result.arguments()[1]), MenuIds{999});
        result = request(owner, "/MenuBar", "com.canonical.dbusmenu", "EventGroup", {QVariant::fromValue(MenuEvents{{999, "clicked", QDBusVariant(0), 0}})});
        QCOMPARE(result.signature(), QString("ai")); QCOMPARE(qdbus_cast<MenuIds>(result.arguments()[0]), MenuIds{999});
        auto event = [&](int index) { return request(owner, "/MenuBar", "com.canonical.dbusmenu", "Event", {item(index).id, "clicked", QVariant::fromValue(QDBusVariant(0)), uint(0)}); };
        for (const auto index : {Status, Schedule}) QCOMPARE(event(index).type(), QDBusMessage::ReplyMessage);
        QVERIFY(!window.hasWindow());
        QCOMPARE(event(Automatic).type(), QDBusMessage::ReplyMessage); QTRY_VERIFY(f.control("automatic").value("on").toBool());
        event(Automatic); QTRY_VERIFY(!f.control("automatic").value("on").toBool());
        QTRY_VERIFY(!f.control("automatic").value("pending").toBool());
        QVERIFY(f.control("automatic").value("error").toString().isEmpty());
        event(Primary); QTRY_VERIFY(!f.service->snapshot().jobs.isEmpty()); // Real service Acquire, even with no remote sources.
        QCOMPARE(event(Open).type(), QDBusMessage::ReplyMessage); QTRY_VERIFY(window.hasWindow());
        QPointer<QQuickWindow> first;
        for (auto *w : QGuiApplication::topLevelWindows()) if (auto *q = qobject_cast<QQuickWindow *>(w)) first = q;
        QVERIFY(first); QCOMPARE(window.page(), int(SettingsController::OverviewPage)); QPointer<QQmlEngine> engine = qmlEngine(first); QVERIFY(engine);
        first->close(); QTRY_VERIFY(!window.hasWindow()); QVERIFY(first.isNull()); QVERIFY(engine.isNull());
        event(Open); QTRY_VERIFY(window.hasWindow());
        QPointer<QQuickWindow> closingWindow;
        for (auto *w : QGuiApplication::topLevelWindows()) if (auto *q = qobject_cast<QQuickWindow *>(w)) closingWindow = q;
        QVERIFY(closingWindow); QPointer<QQmlEngine> closingEngine = qmlEngine(closingWindow); QVERIFY(closingEngine);
        closingWindow->close(); window.open(); QVERIFY(closingWindow.isNull());
        QPointer<QQuickWindow> replacement;
        for (auto *w : QGuiApplication::topLevelWindows()) if (auto *q = qobject_cast<QQuickWindow *>(w)) replacement = q;
        QVERIFY(replacement); QPointer<QQmlEngine> replacementEngine = qmlEngine(replacement); QVERIFY(replacementEngine);
        QTRY_VERIFY(closingEngine.isNull()); QVERIFY(window.hasWindow()); QVERIFY(replacement); QVERIFY(replacementEngine);
        QPointer<QQuickWindow> primaryOld;
        for (auto *w : QGuiApplication::topLevelWindows()) if (auto *q = qobject_cast<QQuickWindow *>(w)) primaryOld = q;
        QVERIFY(primaryOld); primaryOld->close(); QTRY_VERIFY(!window.hasWindow()); QVERIFY(primaryOld.isNull());
        QCOMPARE(request(owner, "/StatusNotifierItem", "org.kde.StatusNotifierItem", "Activate", {0, 0}).type(), QDBusMessage::ReplyMessage);
        QTRY_VERIFY(window.hasWindow());
        for (const auto &method : {"SecondaryActivate", "ContextMenu"}) QCOMPARE(request(owner, "/StatusNotifierItem", "org.kde.StatusNotifierItem", method, {0, 0}).type(), QDBusMessage::ReplyMessage);
        const auto before = peer.registrations(); const auto rotation = f.control("cache.rotationDays").value("value").toInt() == 1 ? 7 : 1;
        f.cli({"config", "set", "cache.rotationDays", QString::number(rotation)});
        QTRY_COMPARE(f.service->snapshot().effective.value("cache").toObject().value("rotationDays").toInt(), rotation); QCOMPARE(peer.registrations(), before);
        peer.call("Host", {false}); QTRY_VERIFY(!f.controller->tray().value("available").toBool()); QVERIFY(tray.enabled());
        peer.call("Host", {true}); QTRY_COMPARE(peer.registrations(), before + 1);
        peer.call("Replace"); QTRY_COMPARE(peer.registrations(), before + 2);
        QCOMPARE(peer.call("Info").arguments()[2].toInt(), 0);
        const auto newOwner = peer.item();
        auto status = [&] {
            const auto reply = request(newOwner, "/StatusNotifierItem", "org.freedesktop.DBus.Properties", "Get", {"org.kde.StatusNotifierItem", "Status"});
            return reply.type() == QDBusMessage::ReplyMessage && reply.arguments().size() == 1 ? qdbus_cast<QDBusVariant>(reply.arguments().first()).variant().toString() : QString();
        };
        QSaveFile broken(f.paths.config); QVERIFY(broken.open(QIODevice::WriteOnly)); broken.write("{\n broken\n"); QVERIFY(broken.commit());
        QTRY_COMPARE(status(), QString("NeedsAttention"));
        auto label = [&](int index) {
            const auto reply = request(newOwner, "/MenuBar", "com.canonical.dbusmenu", "GetProperty", {item(index).id, "label"});
            return reply.type() == QDBusMessage::ReplyMessage ? qdbus_cast<QDBusVariant>(reply.arguments().first()).variant().toString() : QString();
        };
        QTRY_COMPARE(label(Primary), QString("Open About"));
        QCOMPARE(label(Status), QString("Settings need attention"));
        QCOMPARE(label(Automatic), QString("Review settings"));
        QSaveFile repair(f.paths.config); QVERIFY(repair.open(QIODevice::WriteOnly)); repair.write("{\"sources\":[],\"acquisition\":{\"automatic\":{\"enabled\":false}}}"); QVERIFY(repair.commit());
        QTRY_COMPARE(status(), QString("Active"));
        QCOMPARE(request(newOwner, "/MenuBar", "com.canonical.dbusmenu", "Event", {item(Hide).id, "clicked", QVariant::fromValue(QDBusVariant(0)), uint(0)}).type(), QDBusMessage::ReplyMessage);
        QTRY_VERIFY(!tray.enabled()); QVERIFY(window.hasWindow()); QVERIFY(f.daemon.state() == QProcess::Running);
        QTRY_VERIFY(!tray.keepsAlive()); tray.show(); QVERIFY(!tray.enabled()); // Late startup forward after Hide settled.
        tray.setEnabled(true); QVERIFY(tray.enabled());
        for (auto *w : QGuiApplication::topLevelWindows()) if (qobject_cast<QQuickWindow *>(w)) w->close(); QTRY_VERIFY(!window.hasWindow());
    }
};
class TrayDiscoveryTest : public QObject {
    Q_OBJECT
private slots:
    void transientDenialRecoversWithoutOwnerChange()
    {
        const auto path = qEnvironmentVariable("AERIAL_TEST_DISCOVERY_CONFIG"); QVERIFY(!path.isEmpty());
        PeerProcess peer; QVERIFY(peer.ready());
        const auto bus = QDBusConnection::sessionBus(); const auto paths = ConfigPaths::environment(QString(AERIAL_SETTINGS_TEST_SOURCE));
        Client::ServiceConnection service(bus, paths, paths.bundle); SettingsController settings(service);
        TrayController tray(settings, bus, nullptr, [] { return true; });
        QSignalSpy observed(&tray, &TrayController::changed); tray.show();
        QTRY_VERIFY(observed.size() > 1); QVERIFY(!settings.tray().value("available").toBool());
        QCOMPARE(peer.registrations(), 0);
        QFile config(path); QVERIFY(config.open(QIODevice::ReadOnly)); auto text = config.readAll(); config.close();
        const QByteArray denial = "<deny send_destination=\"org.freedesktop.DBus\" send_interface=\"org.freedesktop.DBus\" send_member=\"GetNameOwner\"/>";
        QCOMPARE(text.count(denial), 1); text.replace(denial, "");
        QVERIFY(config.open(QIODevice::WriteOnly | QIODevice::Truncate)); QCOMPARE(config.write(text), text.size()); config.close();
        const auto reload = QDBusMessage::createMethodCall("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "ReloadConfig");
        QVERIFY(QDBusConnection::sessionBus().call(reload).type() != QDBusMessage::ErrorMessage);
        QTRY_VERIFY_WITH_TIMEOUT(settings.tray().value("available").toBool(), 5000);
        QTRY_COMPARE(peer.registrations(), 1); QVERIFY(settings.tray().value("visible").toBool());
    }
};
int main(int argc, char **argv)
{
    QApplication app(argc, argv); app.setQuitOnLastWindowClosed(false); registerTypes(); registerTrayTypes();
    Q_INIT_RESOURCE(ui);
    if (app.arguments().contains("--peer")) {
        WatcherPeer peer; const auto flags = QDBusConnection::SubPath;
        if (!peer.bus.registerVirtualObject("/StatusNotifierWatcher", &peer, flags) || !peer.bus.registerVirtualObject("/TrayPeer", &peer, flags)
            || !peer.bus.registerVirtualObject("/org/freedesktop/Notifications", &peer, flags)
            || !peer.bus.registerVirtualObject(PortalPath, &peer, flags)
            || !peer.bus.registerService("org.kde.StatusNotifierWatcher") || !peer.bus.registerService("org.aeriallock.TrayPeer") || !peer.bus.registerService("org.freedesktop.Notifications")) return 1;
        QTextStream(stdout) << "READY\n" << Qt::flush; return app.exec();
    }
    if (app.arguments().contains("--discovery")) { TrayDiscoveryTest test; return QTest::qExec(&test, 1, argv); }
    TrayTest test; return QTest::qExec(&test, argc, argv);
}
#include "tray.moc"
