#include "format-settings.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <algorithm>

namespace Aerial {
namespace {
const QRegularExpression &meridiemToken()
{
    static const QRegularExpression expression("(?:AP|Ap|ap|aP)");
    return expression;
}

QLocale selectedLocale(const QString &requested)
{
    if (requested.isEmpty()) return QLocale::system();
    const QLocale locale(requested);
    if (locale.language() == QLocale::C && requested != "C") return QLocale::system();
    return locale;
}

QString clockDigits(const QLocale &locale, uint digits, bool padded)
{
    const auto number = locale.toString(digits);
    return padded && digits < 10 ? locale.zeroDigit() + number : number;
}

QString clockSpaces(QString text)
{
    // All bundled clock fonts have a no-break space, but many lack the
    // locale's special-width spaces and would use an oversized fallback.
    for (auto &character : text) {
        const auto code = character.unicode();
        if ((code >= 0x2000 && code <= 0x200a) || code == 0x202f || code == 0x205f)
            character = QChar(0x00a0);
    }
    return text;
}

QString withoutYear(QString pattern)
{
    // Keep the locale's remaining order and weekday/month/day spellings.
    // A quoted word right after the year names it ("2026 'г'."), so both go.
    // Locales separate the two with a narrow no-break space.
    static const QRegularExpression year(
        QStringLiteral("(?:\\s+'[^']*'\\s+)?y{2,4}(?:年|년|[.\\s-]*'[^']*'\\.?)?"),
        QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression repeatedSeparator(QStringLiteral("([,،./-])\\s*[,،./-]"));
    static const QRegularExpression boundary(QStringLiteral("^[\\s,،./-]+|\\s+\\.$|[\\s,،/-]+$"));
    return pattern.remove(year).replace(repeatedSeparator, "\\1").remove(boundary).simplified();
}

QString withoutWeekday(QString pattern)
{
    // The weekday comes first or last. Its own separator goes with it, as does
    // a word after a last weekday. The day keeps its period and quoted words.
    static const QRegularExpression weekday(
        QStringLiteral("^d{3,4}(?:(?!')[\\s\\p{P}])*|(?:(?![.')])[\\s\\p{P}])*d{3,4}[^dMy]*$"),
        QRegularExpression::UseUnicodePropertiesOption);
    return pattern.remove(weekday);
}
}

FormatSettings::FormatSettings(const QJsonObject &formats)
    : region(formats.value("region").toString()), clock(formats.value("clock").toString("system")),
      sizes(formats.value("sizes").toString("decimal")), locale(selectedLocale(region)) {}

bool FormatSettings::use12Hour() const
{
    if (clock == "12") return true;
    if (clock == "24") return false;
    return locale.timeFormat(QLocale::ShortFormat).contains(meridiemToken());
}

QString FormatSettings::hoursText(QTime time, bool padded) const
{
    if (!time.isValid()) return {};
    const uint hour = time.hour();
    return clockDigits(locale, use12Hour() ? (hour + 11) % 12 + 1 : hour, padded);
}

QString FormatSettings::minutesText(QTime time) const
{
    return time.isValid() ? clockDigits(locale, time.minute(), true) : QString();
}

QString FormatSettings::meridiemText(QTime time) const
{
    if (!time.isValid() || !use12Hour()) return {};
    return clockSpaces(time.hour() < 12 ? locale.amText() : locale.pmText());
}

QString FormatSettings::timePattern() const
{
    auto pattern = locale.timeFormat(QLocale::ShortFormat);
    const auto token = meridiemToken();
    const bool hasMeridiem = pattern.contains(token);
    if (hasMeridiem == use12Hour()) return pattern;
    if (!use12Hour()) {
        pattern.remove(token).replace(QRegularExpression("[hH]{1,2}"), "HH");
        return pattern.trimmed();
    }
    pattern.replace(QRegularExpression("[hH]{1,2}"), "h");
    // Qt's locale data supplies the natural AM/PM placement when a locale
    // uses a 12-hour format. For forced 12-hour in 24-hour locales, retain
    // the short pattern and use the local meridiem text.
    switch (locale.language()) {
    case QLocale::Chinese: case QLocale::Japanese: case QLocale::Korean:
        return "AP " + pattern;
    default:
        return pattern + " AP";
    }
}

QString FormatSettings::timeText(QTime time) const { return clockSpaces(locale.toString(time, timePattern())); }

QString FormatSettings::longDateText(QDate date) const
{
    return locale.toString(date, withoutYear(locale.dateFormat(QLocale::LongFormat)));
}

QString FormatSettings::monthDayText(QDate date) const
{
    return locale.toString(date, withoutWeekday(withoutYear(locale.dateFormat(QLocale::LongFormat))));
}

QString FormatSettings::dayLabel(QDate date, QDate today) const
{
    if (date == today) return QCoreApplication::translate("Formats", "Today");
    if (date == today.addDays(-1)) return QCoreApplication::translate("Formats", "Yesterday");
    return longDateText(date);
}

QString FormatSettings::numberText(double value, int decimals) const
{
    return locale.toString(value, 'f', decimals);
}

QPair<QString, QString> FormatSettings::bytesParts(quint64 value, const QString &sizeStyle) const
{
    const bool binary = (sizeStyle.isEmpty() ? sizes : sizeStyle) == "binary";
    const quint64 step = binary ? 1024 : 1000;
    const auto units = binary ? QStringList{"bytes", "KiB", "MiB", "GiB"}
                              : QStringList{"bytes", "kB", "MB", "GB"};
    quint64 divisor = 1;
    qsizetype unit = 0;
    while (unit + 1 < units.size() && value / divisor >= step) { divisor *= step; ++unit; }
    return {unit ? numberText(double(value) / divisor, 1) : locale.toString(value), units.at(unit)};
}

QString FormatSettings::bytesText(quint64 value, const QString &sizeStyle) const
{
    const auto parts = bytesParts(value, sizeStyle);
    return parts.first + ' ' + parts.second;
}
}
