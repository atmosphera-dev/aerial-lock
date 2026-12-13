#include "window-controller.h"
#include "window-presentation.h"
#include "settings-controller.h"
#include "interactive-runtime.h"
#include "theme-runtime.h"
#include "appearance-bridge.h"
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QTimer>
namespace Aerial::Settings {
namespace {
void presentWindow(QWindow &window, const QByteArray &token)
{
    const auto platform = QGuiApplication::platformName();
    const bool wayland = platform.startsWith("wayland");
    const bool launcherActivatesOnShow = wayland && !token.isEmpty() && !window.isVisible();
    if (wayland && !token.isEmpty()) qputenv("XDG_ACTIVATION_TOKEN", token);
    const auto clearToken = qScopeGuard([] { qunsetenv("XDG_ACTIVATION_TOKEN"); });
    // Qt consumes a launcher's token on first Wayland show. Tray requests
    // carry none: raising and activating are best-effort, and a compositor
    // can leave an already-visible window behind the focused window.
    requestWindowPresentation(window, platform == "xcb" || wayland, launcherActivatesOnShow);
}
}
WindowController::WindowController(SettingsController &settings, QObject *parent, QUrl source)
    : QObject(parent), settings(settings), source(std::move(source)) {}
WindowController::~WindowController() { settings.colorSession()->detachView(); }
bool WindowController::hasWindow() const { return engine && !engine->rootObjects().isEmpty(); }
QString WindowController::panel() const { return settings.panel(); }
QString WindowController::intervalText() const { return hasWindow() ? engine->rootObjects().first()->property("intervalText").toString() : QString(); }
int WindowController::page() const { return hasWindow() ? engine->rootObjects().first()->property("page").toInt() : -1; }
void WindowController::open(const QVariantMap &platform, int page)
{
    // A launch arriving between close and deferred disposal must get a fresh
    // engine, not a briefly resurrected window that the old timer destroys.
    if (closing) { ++generation; settings.colorSession()->detachView(); qDeleteAll(engine->rootObjects()); engine.reset(); closing = false; }
    if (!engine) {
        engine = std::make_unique<QQmlApplicationEngine>();
        configureInterActive(*engine);
        configureThemeRuntime(*engine, settings.bundlePath());
        engine->addImageProvider("posters", new PosterProvider(settings.posterIndex()));
        new AppearanceBridge(*engine);
        // Don't let QML map the window before presentWindow can stage the token.
        engine->setInitialProperties({{"controller", QVariant::fromValue(&settings)}, {"visible", false}});
        engine->load(source);
        // A failed load has not closed a window. In particular, the app may
        // be opening here to ask about a retained draft after the last close.
        if (engine->rootObjects().isEmpty()) { engine.reset(); return; }
        connect(engine->rootObjects().first(), SIGNAL(closeAccepted()), this, SLOT(disposeWindow()));
    }
    auto *window = qobject_cast<QQuickWindow *>(engine->rootObjects().first());
    if (page >= 0) window->setProperty("page", page);
    else if (settings.colorSession()->active()) window->setProperty("page", SettingsController::LockPage);
    settings.colorSession()->attachView();
    presentWindow(*window, platform.value("activation-token").toString().toUtf8());
}
void WindowController::disposeWindow()
{
    settings.colorSession()->detachView();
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
