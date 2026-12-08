#include "appearance-bridge.h"
#include <Appearance.h>
#include <QApplication>
#include <QEvent>
#include <QFont>
#include <QPalette>
#include <QQmlEngine>

namespace Aerial::Settings {
AppearanceBridge::AppearanceBridge(QQmlEngine &engine, QDBusConnection bus)
    : QObject(&engine), portal(std::move(bus), true), appearance(engine.singletonInstance<InterActive::Appearance *>("InterActive.Foundation", "Appearance"))
{
    Q_ASSERT(appearance);
    publish();
    qApp->installEventFilter(this);
    connect(&portal, &AppearancePortal::changed, this, &AppearanceBridge::publish);
    portal.start();
}
QVariantMap AppearanceBridge::input() const
{
    const auto palette = QApplication::palette();
    const auto scheme = portal.scheme();
    const bool dark = scheme == 1 || (scheme != 2 && palette.color(QPalette::Window).lightnessF() < .5);
    const auto rgb = portal.accent();
    const auto accent = rgb ? QColor::fromRgbF((*rgb)[0], (*rgb)[1], (*rgb)[2]) : palette.color(QPalette::Highlight);
    return {{"schemaVersion", 1}, {"scheme", dark ? "dark" : "light"}, {"density", "compact"},
        {"tokens", QVariantMap{{"colors", QVariantMap{{"accent", accent}}},
            {"typography", QVariantMap{{"family", QApplication::font().family()}}}}}};
}
void AppearanceBridge::publish() { appearance->setInput(input()); }
bool AppearanceBridge::eventFilter(QObject *, QEvent *event)
{
    if (event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::ApplicationFontChange) publish();
    return false;
}
}
