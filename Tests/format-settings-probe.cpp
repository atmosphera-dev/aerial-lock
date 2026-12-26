#include "../common/format-settings.h"
#include <QTest>

using Aerial::FormatSettings;

class FormatSettingsProbe : public QObject {
    Q_OBJECT
private slots:
    void localClocks()
    {
        QCOMPARE(FormatSettings().effectiveLocale(), QLocale::system());
        const QTime time(20, 5);
        const FormatSettings us({{"region", "en_US"}});
        const FormatSettings gb({{"region", "en_GB"}});
        const FormatSettings de({{"region", "de_DE"}});
        const FormatSettings ja({{"region", "ja-JP"}});
        QVERIFY(us.use12Hour());
        QCOMPARE(us.hoursText(time), "8");
        QCOMPARE(us.hoursText(time, true), "08");
        QCOMPARE(us.minutesText(time), "05");
        QCOMPARE(us.meridiemText(time), us.effectiveLocale().pmText());
        QCOMPARE(us.timeText(time), us.effectiveLocale().toString(time, QLocale::ShortFormat));
        QVERIFY(!gb.use12Hour());
        QVERIFY(!de.use12Hour());
        QVERIFY(!ja.use12Hour());
        QCOMPARE(gb.timeText(time), "20:05");
        QCOMPARE(de.meridiemText(time), "");
        QCOMPARE(ja.hoursText(time), "20");
        const FormatSettings force24({{"region", "en_US"}, {"clock", "24"}});
        const FormatSettings force12({{"region", "ja_JP"}, {"clock", "12"}});
        QCOMPARE(force24.timeText(time), "20:05");
        QCOMPARE(force24.meridiemText(time), "");
        QCOMPARE(force12.hoursText(QTime(0, 2)), "12");
        QCOMPARE(force12.meridiemText(time), ja.effectiveLocale().pmText());
        QVERIFY(force12.timeText(time).startsWith(force12.meridiemText(time)));
    }

    void datesAndSizes()
    {
        const QDate date(2026, 12, 6);
        const FormatSettings us({{"region", "en_US"}});
        const FormatSettings gb({{"region", "en_GB"}});
        const FormatSettings de({{"region", "de_DE"}});
        const FormatSettings ja({{"region", "ja_JP"}, {"sizes", "binary"}});
        QCOMPARE(us.longDateText(date), "Sunday, December 6");
        QCOMPARE(gb.longDateText(date), "Sunday, 6 December");
        QCOMPARE(de.longDateText(date), "Sonntag, 6. Dezember");
        QVERIFY(!ja.longDateText(date).contains("2026"));
        QVERIFY(ja.longDateText(date).contains(QStringLiteral("12\u67086\u65e5")));
        const FormatSettings ru({{"region", "ru_RU"}});
        QCOMPARE(ru.longDateText(date), QStringLiteral("воскресенье, 6 декабря"));
        // The year word also follows a year that comes first or mid-pattern. A
        // year's own period goes with it, but the day keeps its own.
        const QList<QPair<QString, QString>> yearWords{{"uk_UA", "dddd, d MMMM"}, {"kk_KZ", "d MMMM, dddd"},
            {"lv_LV", "dddd, d. MMMM"}, {"tt_RU", "d MMMM, dddd"},
            {"hr_HR", "dddd, d. MMMM"}, {"ur_PK", QStringLiteral("dddd\u060c d MMMM")}};
        for (const auto &[region, pattern] : yearWords) {
            const FormatSettings formats({{"region", region}});
            QCOMPARE(formats.effectiveLocale().name(), region);
            QCOMPARE(formats.longDateText(date), formats.effectiveLocale().toString(date, pattern));
        }
        // Quoted words that belong to the day or month stay.
        const FormatSettings es({{"region", "es_ES"}});
        QCOMPARE(es.longDateText(date), es.effectiveLocale().toString(date, "dddd, d 'de' MMMM"));
        QCOMPARE(us.dayLabel(date, date), "Today");
        QCOMPARE(us.dayLabel(date.addDays(-1), date), "Yesterday");
        QCOMPARE(us.dayLabel(date.addDays(-2), date), us.longDateText(date.addDays(-2)));
        QCOMPARE(de.numberText(1024.5, 1), "1.024,5");
        QCOMPARE(us.bytesText(999), "999 bytes");
        QCOMPARE(us.bytesText(1000), "1.0 kB");
        QCOMPARE(us.bytesText(1000000), "1.0 MB");
        QCOMPARE(de.bytesText(7200000000), "7,2 GB");
        QCOMPARE(ja.bytesText(1024), "1.0 KiB");
        QCOMPARE(ja.bytesText(1024 * 1024), "1.0 MiB");
        QCOMPARE(ja.bytesParts(1ULL << 30).second, "GiB");
        QCOMPARE(ja.bytesText(1000, "decimal"), "1.0 kB");
    }

    void monthDayOmitsTheWeekday()
    {
        const QDate date(2026, 12, 6);
        const QList<QPair<QString, QString>> texts{{"en_US", "December 6"}, {"en_GB", "6 December"},
            {"de_DE", "6. Dezember"}, {"ja_JP", QStringLiteral("12\u67086\u65e5")}};
        for (const auto &[name, text] : texts)
            QCOMPARE(FormatSettings({{"region", name}}).monthDayText(date), text);
        // A weekday can also come last, bring a word of its own, or be followed
        // by one that belongs to the day.
        const QList<QPair<QString, QString>> monthDays{{"es_ES", "d 'de' MMMM"}, {"da_DK", "'den' d. MMMM"},
            {"hu_HU", "MMMM d."}, {"tr_TR", "d MMMM"}, {"ar_EG", "d MMMM"}, {"ur_PK", "d MMMM"}, {"bs_BA", "d. MMMM"}, {"ko_KR", QStringLiteral("MMMM d\uc77c")}};
        for (const auto &[name, pattern] : monthDays) {
            const FormatSettings formats({{"region", name}});
            QCOMPARE(formats.effectiveLocale().name(), name);
            QCOMPARE(formats.monthDayText(date), formats.effectiveLocale().toString(date, pattern));
        }
        const FormatSettings mn({{"region", "mn_MN"}});
        QVERIFY(mn.longDateText(date).endsWith(QStringLiteral("\u0433\u0430\u0440\u0430\u0433")));
        QVERIFY(mn.monthDayText(date).endsWith("6"));
    }
};

QTEST_APPLESS_MAIN(FormatSettingsProbe)
#include "format-settings-probe.moc"
