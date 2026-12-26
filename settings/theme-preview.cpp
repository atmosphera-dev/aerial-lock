#include "theme-preview.h"
#include "common/bundled-themes.h"
#include <QRegularExpression>
#include <algorithm>

namespace Aerial::Settings {
QVariantMap ThemePreview::build(const QString &bundle, const QJsonObject &settings, const FormatSettings &formats, const QDateTime &now,
                                const QString &theme, const QVariantMap &clip, const QUrl &fallback, const QUrl &themeUrl)
{
    if (bundle.isEmpty() || (themeUrl.isEmpty() && !bundledThemeIds().contains(theme))) return {};
    const auto lock = settings.value("lockScreen").toObject();
    const auto details = lock.value("details").toObject();
    auto backdrop = clip.value("poster").toUrl();
    if (backdrop.isEmpty()) backdrop = fallback;
    return {{"themeUrl", themeUrl.isEmpty() ? QUrl::fromLocalFile(bundle + "/Themes/" + theme) : themeUrl}, {"theme", theme},
        {"sceneUrl", QUrl::fromLocalFile(bundle + "/Themes/preview/Scene.qml")}, {"backdrop", backdrop},
        {"loginName", "Alex"}, {"inputEnabled", false}, {"powerEnabled", settings.value("powerActions").toObject().value("enabled").toBool()},
        {"clipName", clip.value("name")}, {"sourceName", clip.value("sourceName")}, {"hasVideo", !clip.isEmpty()},
        {"poi", QVariantMap{{"text", clip.value("posterCaption").toString()}}},
        {"details", details.toVariantMap()}, {"clockFonts", lock.value("clockFonts").toObject().toVariantMap()},
        {"message", lock.value("message").toObject().toVariantMap()},
        {"clock", QVariantMap{{"now", now}, {"hours", formats.hoursText(now.time(), !formats.use12Hour())},
            {"minutes", formats.minutesText(now.time())}, {"meridiem", formats.meridiemText(now.time())}, {"use12Hour", formats.use12Hour()},
            {"timeText", formats.timeText(now.time())}, {"longDate", formats.longDateText(now.date())},
            {"monthDay", formats.monthDayText(now.date())},
            {"weekday", formats.effectiveLocale().dayName(now.date().dayOfWeek(), QLocale::LongFormat)}}}};
}

// A theme gets the lock's time and chosen face only from context.clock, so one
// that never names a clock draws none. The date face alone is not a clock.
// The theme's own other files are not read; assume any it uses may draw one.
bool ThemePreview::drawsClock(const QString &source, const QStringList &siblingTypes)
{
    // Match strings first: "https://" does not start a comment.
    static const QRegularExpression comments(
        R"re(("(?:\\.|[^"\\\n])*+"|'(?:\\.|[^'\\\n])*+'|`(?:\\.|[^`\\])*+`)|//[^\n]*+|/\*.*?\*/)re",
        QRegularExpression::DotMatchesEverythingOption);
    // These name something through a string: another file, or context["clock"].
    static const QRegularExpression quotedUse(
        R"re(\bimport\s*["'](?!root:)|\.qml["'`]|\[\s*["'`]clock["'`]\s*\])re",
        QRegularExpression::CaseInsensitiveOption);
    // Any other text is only shown, unless the theme builds text or QML from code.
    static const QRegularExpression dynamic(R"re(\$\{|\bcreateQmlObject\b)re");
    static const QRegularExpression text(
        R"re("(?:\\.|[^"\\\n])*+"|'(?:\\.|[^'\\\n])*+'|`(?:\\.|[^`\\])*+`)re",
        QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression clock(R"re(clock(?!Fonts\s*\.\s*dateFamily\b))re",
        QRegularExpression::CaseInsensitiveOption);
    auto code = source;
    code.replace(comments, "\\1 ");
    if (code.contains(quotedUse)) return true;
    if (!code.contains(dynamic)) code.replace(text, " ");
    return code.contains(clock) || std::any_of(siblingTypes.cbegin(), siblingTypes.cend(), [&code](const QString &type) {
        return code.contains(QRegularExpression("\\b" + QRegularExpression::escape(type) + "\\s*\\{"));
    });
}
}
