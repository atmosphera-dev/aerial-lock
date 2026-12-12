#include "source-resolver.h"
#include "catalogue-strings.h"
#include "../common/content-snapshot.h"
#include "../common/config-document.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QSet>
#include <QRegularExpression>
#include <archive.h>
#include <archive_entry.h>
#include <algorithm>
#include <memory>

namespace Aerial {
namespace {
struct TarMembers {
    QByteArray json;
    QMap<QString, QByteArray> localized;
};

std::optional<TarMembers> readTarMembers(const QByteArray &bytes)
{
    // Select members by exact path, never extract or follow a link.
    static const QRegularExpression stringPath(
        R"(\A(?:\./)?TVIdleScreenStrings\.bundle/([a-zA-Z0-9_-]+)\.lproj/Localizable\.nocache\.strings\z)");
    const auto reader = std::unique_ptr<archive, decltype(&archive_read_free)>(archive_read_new(), archive_read_free);
    if (!reader) return std::nullopt;
    archive_read_support_format_tar(reader.get());
    archive_read_support_filter_none(reader.get());
    if (archive_read_open_memory(reader.get(), bytes.constData(), bytes.size()) != ARCHIVE_OK) return std::nullopt;

    TarMembers members;
    archive_entry *entry = nullptr;
    int count = 0, status;
    qint64 remaining = SourceResolver::maximumManifest;
    while ((status = archive_read_next_header(reader.get(), &entry)) == ARCHIVE_OK) {
        if (++count > 10000) return std::nullopt;
        const auto name = QByteArray(archive_entry_pathname(entry));
        QByteArray *member;
        qint64 limit;
        if (name == "entries.json" || name == "./entries.json") {
            member = &members.json;
            limit = SourceResolver::maximumManifest;
        } else {
            const auto match = stringPath.match(QString::fromLatin1(name));
            if (!match.hasMatch()) continue;
            member = &members.localized[match.captured(1)];
            limit = CatalogueStrings::maximumBytes;
        }
        const auto declaredSize = archive_entry_size(entry);
        if (!member->isEmpty() || archive_entry_filetype(entry) != AE_IFREG || archive_entry_symlink(entry)
            || archive_entry_hardlink(entry) || declaredSize <= 0 || declaredSize > limit
            || declaredSize > remaining) return std::nullopt;
        remaining -= declaredSize;
        char buffer[65536];
        la_ssize_t size;
        while ((size = archive_read_data(reader.get(), buffer, sizeof(buffer))) > 0) {
            if (member->size() + size > declaredSize) return std::nullopt;
            member->append(buffer, size);
        }
        if (size < 0 || member->size() != declaredSize) return std::nullopt;
    }
    if (status != ARCHIVE_EOF || members.json.isEmpty()) return std::nullopt;
    return members;
}

QJsonObject categoryNames(const QJsonArray &categories)
{
    QJsonObject names;
    for (const auto &item : categories) {
        const auto category = item.toObject();
        const auto id = category.value("id").toString();
        if (id.isEmpty() || id.size() > 1024) continue;
        QJsonObject name;
        for (const auto key : {"localizedNameKey", "accessibilityLabel", "title"})
            if (category.value(key).isString()) name[key] = category.value(key).toString().left(4096);
        if (!name.contains("title") && category.value("name").isString())
            name["title"] = category.value("name").toString().left(4096);
        names[id] = name;
        const auto children = category.value("subcategories").toArray();
        for (const auto &child : children) {
            const auto sub = child.toObject();
            const auto subId = sub.value("id").toString();
            if (subId.isEmpty() || subId.size() > 1024) continue;
            names[subId] = QJsonObject{{"localizedNameKey", sub.value("localizedNameKey").toString().left(4096)}};
        }
    }
    return names;
}

QSet<QString> referencedStrings(const ResolvedManifest &manifest)
{
    QSet<QString> keys;
    for (const auto &rep : manifest.representations) {
        const auto &metadata = rep.metadata;
        keys.insert(metadata.value("localizedNameKey").toString());
        const auto poi = metadata.value("pointsOfInterest").toObject();
        for (const auto &value : poi) keys.insert(value.toString());
    }
    for (const auto &value : manifest.categoryNames)
        keys.insert(value.toObject().value("localizedNameKey").toString());
    keys.remove(QString());
    return keys;
}

QJsonObject selectLocalizedStrings(const QMap<QString, QByteArray> &members, const QSet<QString> &keys)
{
    QJsonObject result;
    for (auto it = members.cbegin(); it != members.cend(); ++it) {
        const auto parsed = CatalogueStrings::parse(it.value());
        if (!parsed) continue; // optional catalogue text; media still uses its normal fallbacks
        QJsonObject selected;
        for (auto text = parsed->cbegin(); text != parsed->cend(); ++text)
            if (keys.contains(text.key())) selected[text.key()] = text.value();
        result[it.key()] = selected;
    }
    return result;
}
}

bool SourceResolver::remoteUrl(const QUrl &url)
{
    return remoteContentUrl(url);
}

QUrl SourceResolver::manifestUrl(const QJsonObject &source)
{
    QUrl url(source.value("source").toString());
    if (!remoteUrl(url)) return {};
    if (!url.path().endsWith(".json") && !url.path().endsWith(".tar")) {
        auto path = url.path();
        if (!path.endsWith('/')) path += '/';
        url.setPath(path + "manifest.json");
    }
    return url;
}

QUrl SourceResolver::resolveRemote(const QUrl &base, const QUrl &reference)
{
    // Resolving an absent reference would silently reuse the base URL. This
    // boundary applies equally to media links, manifest wrappers and redirects.
    if (!reference.isValid() || reference.toString().trimmed().isEmpty()) return {};
    const auto url = base.resolved(reference);
    if (!remoteUrl(url) || (base.scheme() == "https" && url.scheme() != "https")) return {};
    return url;
}

QString SourceResolver::recordPath(const QString &sourceId)
{
    return "manifests/" + contentDigest(sourceId.toUtf8()) + ".json";
}

QString SourceResolver::recordSignature(const QJsonObject &source)
{
    return contentDigest(QJsonDocument(QJsonArray{source.value("type"), source.value("source")}).toJson(QJsonDocument::Compact));
}

ResolvedManifest SourceResolver::parse(const QJsonObject &source, const QUrl &base, const QByteArray &bytes)
{
    ResolvedManifest result;
    if (!remoteUrl(base) || bytes.size() > maximumManifest) { result.error = "InvalidManifest"; return result; }
    QJsonParseError error;
    auto document = QJsonDocument::fromJson(bytes, &error);
    QMap<QString, QByteArray> localized;
    if (error.error != QJsonParseError::NoError) {
        auto members = readTarMembers(bytes);
        if (!members) { result.error = "InvalidManifest"; return result; }
        document = QJsonDocument::fromJson(members->json, &error);
        localized = std::move(members->localized);
    }
    if (error.error != QJsonParseError::NoError || !document.isObject()) { result.error = "InvalidManifest"; return result; }
    const auto object = document.object();
    if (!object.contains("assets") && object.value("manifestUrl").isString()) {
        result.next = resolveRemote(base, QUrl(object.value("manifestUrl").toString()));
        if (result.next.isEmpty()) {
            result.next = QUrl(); result.error = "UnsafeManifestLink";
        }
        return result;
    }
    if (!object.value("assets").isArray() || object.value("assets").toArray().size() > 10000) { result.error = "InvalidManifest"; return result; }
    const QList<QPair<QString, int>> variants{{"url-1080-H264", 1080}, {"url-1080-SDR", 1080},
        {"url-1080-HDR", 1080}, {"url-4K-SDR", 2160}, {"url-4K-HDR", 2160}};
    const auto names = categoryNames(object.value("categories").toArray());
    QSet<QString> identities;
    for (const auto &item : object.value("assets").toArray()) {
        const auto asset = item.toObject();
        const auto id = asset.value("id").toString();
        if (id.isEmpty() || id.size() > 1024 || id.contains(QChar(0))) continue;
        QJsonObject metadata;
        for (const auto &key : {"localizedNameKey", "accessibilityLabel", "title", "scene", "timeOfDay"}) {
            if (asset.value(key).isString()) metadata[key] = asset.value(key).toString().left(4096);
        }
        QStringList categoryIds;
        for (const auto key : {"categories", "subcategories"}) {
            QJsonArray ids;
            for (const auto &value : asset.value(key).toArray()) {
                const auto category = value.toString();
                if (category.isEmpty() || category.size() > 1024) continue;
                ids.append(category);
                if (names.contains(category)) categoryIds.append(category);
            }
            if (!ids.isEmpty()) metadata[key] = ids;
        }
        if (asset.value("pointsOfInterest").isObject()) {
            const auto poi = asset.value("pointsOfInterest").toObject();
            if (QJsonDocument(poi).toJson(QJsonDocument::Compact).size() <= 256 * 1024) metadata["pointsOfInterest"] = poi;
        }
        const auto before = result.representations.size();
        for (const auto &variant : variants) {
            if (!asset.value(variant.first).isString()) continue;
            auto reference = QUrl(asset.value(variant.first).toString());
            // Apple's current catalogue serves every representation over TLS.
            // Older catalogues may still spell that same CDN as HTTP. Upgrade
            // only its media links, never arbitrary providers or explicit
            // source descriptors, and never retry an HTTPS failure over HTTP.
            if (reference.scheme() == "http" && reference.host() == "sylvan.apple.com") reference.setScheme("https");
            const auto url = resolveRemote(base, reference);
            if (url.isEmpty()) continue;
            Representation rep;
            rep.sourceId = source.value("id").toString(); rep.assetId = id; rep.url = url;
            rep.height = variant.second; rep.variant = variant.first; rep.metadata = metadata;
            const auto size = asset.value("sizes").toObject().value(variant.first);
            if (size.isDouble() && size.toInteger(-1) > 0 && double(size.toInteger()) == size.toDouble()) rep.bytes = size.toInteger();
            const auto hash = asset.value("sha256").toObject().value(variant.first).toString();
            if (!hash.isEmpty()) {
                if (!contentKey(hash)) continue;
                rep.checksum = hash.toLatin1();
            }
            rep.key = contentDigest(QJsonDocument(QJsonArray{rep.sourceId, id, variant.first, url.toString(QUrl::FullyEncoded),
                asset.value("revision"), hash}).toJson(QJsonDocument::Compact));
            if (!identities.contains(rep.key)) { result.representations.append(rep); identities.insert(rep.key); }
        }
        if (result.representations.size() != before)
            for (const auto &category : categoryIds) result.categoryNames[category] = names.value(category);
    }
    if (result.representations.isEmpty()) result.error = "NoEligibleAssets";
    else if (!localized.isEmpty()) result.strings = selectLocalizedStrings(localized, referencedStrings(result));
    return result;
}

QList<Representation> SourceResolver::select(const QList<Representation> &all, const QJsonObject &source,
                                            int preferred, const QList<int> &allowed, bool manual)
{
    // Keep provider order only for codec preference at the same height.
    if (!sourceEnabled(source)) return {};
    QMap<QString, QMap<int, Representation>> assets;
    const auto low = source.value("minResolution").toInt(0), high = source.value("maxResolution").toInt(2160);
    for (const auto &rep : all) {
        if (rep.sourceId != source.value("id").toString() || rep.height < low || rep.height > high
            || (!manual && !allowed.contains(rep.height))) continue;
        if (!assets[rep.assetId].contains(rep.height)) assets[rep.assetId].insert(rep.height, rep);
    }
    QList<Representation> result;
    for (auto it = assets.cbegin(); it != assets.cend(); ++it) {
        const auto &heights = it.value();
        auto chosen = heights.find(preferred);
        if (chosen == heights.end() && preferred > 0) chosen = heights.upperBound(preferred);
        if (chosen == heights.end()) chosen = std::prev(heights.end());
        result.append(chosen.value());
    }
    smallestFirst(result);
    return result;
}

void SourceResolver::smallestFirst(QList<Representation> &items)
{
    std::sort(items.begin(), items.end(), [](const Representation &a, const Representation &b) {
        if ((a.bytes >= 0) != (b.bytes >= 0)) return a.bytes >= 0;
        if (a.bytes >= 0 && a.bytes != b.bytes) return a.bytes < b.bytes;
        return a.key < b.key;
    });
}
}
