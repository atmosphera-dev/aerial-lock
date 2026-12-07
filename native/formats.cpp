#include "formats.h"
#include "../common/format-settings.h"
#include "formats.moc"

namespace Aerial {
QVariantMap Formats::clockParts(const QDateTime &now, const QVariantMap &config) const
{
    const FormatSettings settings(QJsonObject::fromVariantMap(config));
    const auto time = now.time();
    return {{"use12Hour", settings.use12Hour()}, {"hours", settings.hoursText(time, !settings.use12Hour())},
        {"minutes", settings.minutesText(time)}, {"meridiem", settings.meridiemText(time)},
        {"timeText", settings.timeText(time)}, {"longDate", settings.longDateText(now.date())}};
}
}
