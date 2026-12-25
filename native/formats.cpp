#include "formats.h"
#include "../common/format-settings.h"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include "formats.moc"

namespace Aerial {
QVariantList Formats::clockFontCatalog(const QUrl &url) const
{
    if (!url.isLocalFile() || !url.toLocalFile().endsWith("/Themes/fonts/catalog.json")) return {};
    QFile file(url.toLocalFile());
    if (!file.open(QIODevice::ReadOnly) || file.size() > 32 * 1024) return {};
    return QJsonDocument::fromJson(file.readAll()).array().toVariantList();
}

QVariantMap Formats::clockParts(const QDateTime &now, const QVariantMap &config) const
{
    const FormatSettings settings(QJsonObject::fromVariantMap(config));
    const auto time = now.time();
    return {{"use12Hour", settings.use12Hour()}, {"hours", settings.hoursText(time, !settings.use12Hour())},
        {"minutes", settings.minutesText(time)}, {"meridiem", settings.meridiemText(time)},
        {"timeText", settings.timeText(time)}, {"longDate", settings.longDateText(now.date())},
        {"monthDay", settings.monthDayText(now.date())},
        {"weekday", settings.effectiveLocale().dayName(now.date().dayOfWeek(), QLocale::LongFormat)}};
}
}
