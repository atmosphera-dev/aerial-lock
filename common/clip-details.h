#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

namespace Aerial {
// The manifest supplies all locale dictionaries; callers pick one locale
// for the entire clip. An absent individual key is not a second locale match.
QString matchLocale(const QStringList &available, const QString &language);
QString resolveName(const QJsonObject &metadata, const QJsonObject &strings, const QString &locale, const QString &fileName);
QJsonArray resolveCaptions(const QJsonObject &metadata, const QJsonObject &strings, const QString &locale, bool prose);
QString captionAt(const QJsonArray &resolved, double seconds);
QString resolveCategory(const QJsonObject &metadata, const QJsonObject &strings, const QString &locale,
                        const QJsonObject &categoryNames = {});
}
