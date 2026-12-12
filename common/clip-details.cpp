#include "clip-details.h"

#include <QMap>
#include <cmath>

namespace Aerial {
namespace {
QString normalizedLocale(QString locale)
{
    return locale.replace('-', '_').toLower();
}

QString usableString(const QJsonValue &value)
{
    const auto text = value.toString();
    return text.trimmed().isEmpty() ? QString() : text;
}
}

QString matchLocale(const QStringList &available, const QString &language)
{
    const auto exact = normalizedLocale(language);
    const auto separator = exact.indexOf('_');
    const auto base = separator < 0 ? exact : exact.left(separator);
    for (const auto &candidate : {exact, base, QStringLiteral("en")}) {
        if (candidate.isEmpty()) continue;
        for (const auto &locale : available)
            if (normalizedLocale(locale) == candidate) return locale;
    }
    return {};
}

QString resolveName(const QJsonObject &metadata, const QJsonObject &strings, const QString &locale, const QString &fileName)
{
    const auto localized = strings.value(locale).toObject();
    for (const auto &value : {localized.value(metadata.value("localizedNameKey").toString()),
            metadata.value("accessibilityLabel"), metadata.value("title")}) {
        const auto text = usableString(value);
        if (!text.isEmpty()) return text;
    }
    return fileName;
}

QJsonArray resolveCaptions(const QJsonObject &metadata, const QJsonObject &strings, const QString &locale, bool prose)
{
    const auto localized = strings.value(locale).toObject();
    const auto poi = metadata.value("pointsOfInterest").toObject();
    QMap<double, QString> captions;
    for (auto it = poi.cbegin(); it != poi.cend(); ++it) {
        bool ok = false;
        const auto at = it.key().toDouble(&ok);
        const auto key = usableString(it.value());
        if (!ok || !std::isfinite(at) || at < 0 || key.isEmpty()) continue;
        auto text = usableString(localized.value(key));
        if (text.isEmpty() && prose) text = key;
        if (!text.isEmpty()) captions.insert(at, text);
    }
    QJsonArray result;
    for (auto it = captions.cbegin(); it != captions.cend(); ++it)
        result.append(QJsonObject{{"at", it.key()}, {"text", it.value()}});
    return result;
}

QString resolveCategory(const QJsonObject &metadata, const QJsonObject &strings, const QString &locale,
                        const QJsonObject &categoryNames)
{
    const auto ids = metadata.value("categories").toArray();
    if (ids.isEmpty()) return {};
    const auto category = categoryNames.value(ids.first().toString()).toObject();
    return resolveName(category, strings, locale, {});
}

QString captionAt(const QJsonArray &resolved, double seconds)
{
    if (!std::isfinite(seconds) || seconds < 0.) return {};
    QString text;
    double at = -1.;
    for (const auto &entry : resolved) {
        const auto cue = entry.toObject();
        const auto cueTime = cue.value("at").toDouble(-1.);
        if (cueTime >= 0. && cueTime <= seconds && cueTime >= at) {
            at = cueTime;
            text = cue.value("text").toString();
        }
    }
    return text;
}
}
