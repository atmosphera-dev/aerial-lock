#include "window-controller.h"
#include "settings-controller.h"
#include "interactive-runtime.h"
#include "appearance-bridge.h"
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QTimer>
namespace Aerial::Settings {
WindowController::WindowController(SettingsController &settings, QObject *parent, QUrl source)
    : QObject(parent), settings(settings), source(std::move(source)) {}
WindowController::~WindowController() = default;
bool WindowController::hasWindow() const { return engine && !engine->rootObjects().isEmpty(); }
QString WindowController::panel() const { return settings.panel(); }
QString WindowController::intervalText() const { return hasWindow() ? engine->rootObjects().first()->property("intervalText").toString() : QString(); }
int WindowController::page() const { return hasWindow() ? engine->rootObjects().first()->property("page").toInt() : -1; }
void WindowController::open(const QVariantMap &platform, int page)
{
    // A launch arriving between close and deferred disposal must get a fresh
    // engine, not a briefly resurrected window that the old timer destroys.
    if (closing) { ++generation; qDeleteAll(engine->rootObjects()); engine.reset(); closing = false; }
    if (!engine) {
        engine = std::make_unique<QQmlApplicationEngine>();
        configureInterActive(*engine);
        new AppearanceBridge(*engine);
        engine->setInitialProperties({{"controller", QVariant::fromValue(&settings)}});
        engine->load(source);
        // A failed load has not closed a window. In particular, the app may
        // be opening here to ask about a retained draft after the last close.
        if (engine->rootObjects().isEmpty()) { engine.reset(); return; }
        connect(engine->rootObjects().first(), SIGNAL(closeAccepted()), this, SLOT(disposeWindow()));
    }
    auto *window = qobject_cast<QQuickWindow *>(engine->rootObjects().first());
    if (page >= 0) window->setProperty("page", page);
    const auto token = platform.value("activation-token").toString();
    if (!token.isEmpty()) qputenv("XDG_ACTIVATION_TOKEN", token.toUtf8());
    window->setWindowStates(window->windowStates() & ~Qt::WindowMinimized);
    window->setVisible(true); window->requestActivate();
}
void WindowController::disposeWindow()
{
    closing = true; const auto epoch = ++generation;
    QTimer::singleShot(0, this, [this, epoch] {
        if (epoch != generation) return;
        if (engine) { qDeleteAll(engine->rootObjects()); engine.reset(); }
        closing = false;
        emit closed();
    });
}
void ApplicationActivation::Activate(const QVariantMap &platform)
{
    window.open(platform);
    if (!window.hasWindow() && calledFromDBus()) sendErrorReply("org.freedesktop.DBus.Error.Failed", "Could not open the settings window");
}
void ApplicationActivation::Open(const QStringList &uris, const QVariantMap &platform)
{
    if (!uris.isEmpty()) { if (calledFromDBus()) sendErrorReply("org.freedesktop.DBus.Error.InvalidArgs", "Aerial does not open documents"); return; }
    Activate(platform);
}
void ApplicationActivation::ActivateAction(const QString &action, const QVariantList &parameters, const QVariantMap &)
{
    if (action != "tray" || !parameters.isEmpty()) {
        if (calledFromDBus()) sendErrorReply("org.freedesktop.DBus.Error.InvalidArgs", "Unknown action or parameters");
        return;
    }
    emit trayRequested();
}
}
