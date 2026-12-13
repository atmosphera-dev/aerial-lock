#pragma once
#include <QString>

class QQmlEngine;

namespace Aerial::Settings {
void configureThemeRuntime(QQmlEngine &engine, const QString &bundle);
void configurePreviewRuntime(QQmlEngine &preview, const QQmlEngine &window, bool authored);
}
