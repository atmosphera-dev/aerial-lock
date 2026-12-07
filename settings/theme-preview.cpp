#include "theme-preview.h"
#include <QStringList>

namespace Aerial::Settings {
QVariantMap ThemePreview::build(const QString &bundle, const QJsonObject &settings, const FormatSettings &formats, const QDateTime &now,
                                const QString &theme, const QVariantMap &clip, const QUrl &fallback)
{
    static const QStringList bundled{"Macintosh.qml", "Clockwork.qml", "Enfield.qml", "MaterialYou.qml", "Windows7.qml"};
    if (!bundled.contains(theme) || bundle.isEmpty()) return {};
    const auto lock = settings.value("lockScreen").toObject();
    const auto details = lock.value("details").toObject();
    auto backdrop = clip.value("poster").toUrl();
    if (backdrop.isEmpty()) backdrop = fallback;
    return {{"themeUrl", QUrl::fromLocalFile(bundle + "/Themes/" + theme)}, {"theme", theme},
        {"sceneUrl", QUrl::fromLocalFile(bundle + "/Themes/preview/Scene.qml")}, {"backdrop", backdrop},
        {"loginName", "Alex"}, {"inputEnabled", false}, {"powerEnabled", settings.value("powerActions").toObject().value("enabled").toBool()},
        {"clipName", clip.value("name")}, {"sourceName", clip.value("sourceName")}, {"hasVideo", !clip.isEmpty()},
        {"poi", QVariantMap{{"text", clip.value("posterCaption").toString()}}},
        {"details", details.toVariantMap()}, {"clockFonts", lock.value("clockFonts").toObject().toVariantMap()},
        {"clock", QVariantMap{{"now", now}, {"hours", formats.hoursText(now.time(), !formats.use12Hour())},
            {"minutes", formats.minutesText(now.time())}, {"meridiem", formats.meridiemText(now.time())}, {"use12Hour", formats.use12Hour()},
            {"timeText", formats.timeText(now.time())}, {"longDate", formats.longDateText(now.date())},
            {"weekday", formats.effectiveLocale().dayName(now.date().dayOfWeek(), QLocale::LongFormat)}}}};
}
}
