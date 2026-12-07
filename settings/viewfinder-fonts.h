#pragma once

#include <QString>
#include <QVariant>

namespace Aerial::Settings {
QVariantList readClockFontCatalogue(const QString &bundle);
void registerViewfinderFonts(const QString &bundle);
}
