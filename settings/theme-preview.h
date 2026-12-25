#pragma once

#include "../common/format-settings.h"
#include <QUrl>
#include <QVariantMap>

namespace Aerial::Settings {
class ThemePreview {
public:
    static QVariantMap build(const QString &bundle, const QJsonObject &settings, const FormatSettings &formats, const QDateTime &now,
                             const QString &theme, const QVariantMap &clip, const QUrl &fallback, const QUrl &themeUrl = {});
    static bool drawsClock(const QString &source, const QStringList &siblingTypes);
};
}
