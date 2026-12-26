#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QLocale>
#include <QPair>

namespace Aerial {
class FormatSettings {
public:
    explicit FormatSettings(const QJsonObject &formats = {});
    const QString &regionChoice() const { return region; }
    const QString &clockChoice() const { return clock; }
    const QString &sizeChoice() const { return sizes; }
    QLocale effectiveLocale() const { return locale; }
    bool use12Hour() const;
    QString hoursText(QTime time, bool padded = false) const;
    QString minutesText(QTime time) const;
    QString meridiemText(QTime time) const;
    QString timeText(QTime time) const;
    QString longDateText(QDate date) const;
    QString monthDayText(QDate date) const;
    QString dayLabel(QDate date, QDate today) const;
    QString numberText(double value, int decimals = 0) const;
    QPair<QString, QString> bytesParts(quint64 value, const QString &sizes = {}) const;
    QString bytesText(quint64 value, const QString &sizes = {}) const;
private:
    QString timePattern() const;
    QString region, clock, sizes;
    QLocale locale;
};
}
