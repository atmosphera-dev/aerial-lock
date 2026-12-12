#include "../companion/catalogue-strings.h"
#include "../companion/source-resolver.h"
#include "../common/clip-details.h"
#include <QTest>
#include <archive.h>
#include <archive_entry.h>
#include <memory>

using namespace Aerial;

namespace {
void appendUnsigned(QByteArray &bytes, quint64 value, int width)
{
    for (int i = width - 1; i >= 0; --i) bytes += char(value >> (8 * i));
}

QByteArray plist(const QList<QByteArray> &objects, int root = 0)
{
    QByteArray bytes("bplist00");
    QList<quint64> offsets;
    for (const auto &object : objects) {
        offsets.append(bytes.size());
        bytes += object;
    }
    const auto table = bytes.size();
    for (auto offset : offsets) appendUnsigned(bytes, offset, 2);
    bytes += QByteArray(6, '\0');
    bytes += '\x02'; // offset size
    bytes += '\x01'; // reference size
    appendUnsigned(bytes, objects.size(), 8);
    appendUnsigned(bytes, root, 8);
    appendUnsigned(bytes, table, 8);
    return bytes;
}

QByteArray ascii(const QByteArray &text)
{
    QByteArray object;
    if (text.size() < 15) object += char(0x50 + text.size());
    else {
        object += "_\x10";
        object += char(text.size());
    }
    return object + text;
}

QByteArray fixtureTar(const QList<QPair<QByteArray, QByteArray>> &members, const QByteArray &link = {})
{
    QByteArray tar(32768, 0);
    size_t size = 0;
    const auto writer = std::unique_ptr<archive, decltype(&archive_write_free)>(archive_write_new(), archive_write_free);
    if (archive_write_set_format_ustar(writer.get()) != ARCHIVE_OK
        || archive_write_open_memory(writer.get(), tar.data(), tar.size(), &size) != ARCHIVE_OK) return {};
    for (const auto &[name, data] : members) {
        const auto entry = std::unique_ptr<archive_entry, decltype(&archive_entry_free)>(archive_entry_new(), archive_entry_free);
        archive_entry_set_pathname(entry.get(), name.constData());
        archive_entry_set_perm(entry.get(), 0600);
        if (name == link) {
            archive_entry_set_filetype(entry.get(), AE_IFLNK);
            archive_entry_set_symlink(entry.get(), "untrusted-target");
        } else {
            archive_entry_set_filetype(entry.get(), AE_IFREG);
            archive_entry_set_size(entry.get(), data.size());
        }
        if (archive_write_header(writer.get(), entry.get()) != ARCHIVE_OK
            || (name != link && archive_write_data(writer.get(), data.constData(), data.size()) != data.size())) return {};
    }
    if (archive_write_close(writer.get()) != ARCHIVE_OK) return {};
    tar.resize(qsizetype(size));
    return tar;
}
}

class CatalogueProbe : public QObject {
    Q_OBJECT
private slots:
    void parsesStringDictionary()
    {
        const auto valid = CatalogueStrings::parse(plist({
            QByteArray::fromHex("d201020304"), "Tname", "Wcaption",
            "_\x10\x17" "An extended ASCII title",
            QByteArray::fromHex("65004100e90020d83cdf0a")
        }));
        QVERIFY(valid.has_value());
        const CatalogueStrings::Strings expected{{"name", "An extended ASCII title"},
            {"caption", QStringLiteral("A\u00e9 \U0001f30a")}};
        QCOMPARE(*valid, expected);
        const auto empty = CatalogueStrings::parse(plist({QByteArray::fromHex("d0")}));
        QVERIFY(empty.has_value());
        QVERIFY(empty->isEmpty());
        const auto rootNotFirst = CatalogueStrings::parse(plist({"Qx", QByteArray::fromHex("d10000")}, 1));
        QVERIFY(rootNotFirst.has_value());
        QCOMPARE(rootNotFirst->value("x"), "x");
    }

    void rejectsMalformedPlist()
    {
        const auto original = plist({QByteArray::fromHex("d10102"), "Tname", "Utitle"});
        for (qsizetype i = 0; i < original.size(); ++i)
            QVERIFY(!CatalogueStrings::parse(QByteArrayView(original).first(i)));
        auto outOfRange = original;
        const auto table = original.size() - 32 - 6;
        outOfRange[table] = '\xff';
        QVERIFY(!CatalogueStrings::parse(outOfRange));
        auto overlapping = original;
        overlapping[table + 3] = '\x09';
        QVERIFY(!CatalogueStrings::parse(overlapping));
        auto badOffsetSize = original;
        badOffsetSize[original.size() - 26] = '\0';
        QVERIFY(!CatalogueStrings::parse(badOffsetSize));
        auto tooManyObjects = original;
        tooManyObjects[original.size() - 19] = '\xff';
        tooManyObjects[original.size() - 18] = '\xff';
        QVERIFY(!CatalogueStrings::parse(tooManyObjects));
        for (const auto &invalid : {
                plist({"Tname"}),
                plist({QByteArray::fromHex("d10001"), "Utitle"}),
                plist({QByteArray::fromHex("d101ff"), "Tname"}),
                plist({QByteArray::fromHex("d10102"), "Tname", QByteArray::fromHex("6100")}),
                plist({QByteArray::fromHex("d10102"), "Tname", QByteArray::fromHex("61d800")}),
                plist({QByteArray::fromHex("d10102"), "Tname", QByteArray::fromHex("6100e9"), QByteArray::fromHex("a0")}),
                plist({QByteArray::fromHex("d10102"), "Tname", QByteArray::fromHex("5f13ffffffffffffffff")}),
                QByteArray(CatalogueStrings::maximumBytes + 1, '0')})
            QVERIFY(!CatalogueStrings::parse(invalid));
    }

    void selectsOnlyReferencedStrings()
    {
        const auto strings = [](const QByteArray &name) {
            return plist({QByteArray::fromHex("d40102030405060708"), ascii("N"), ascii("C"), ascii("P"), ascii("UNUSED"),
                          ascii(name), ascii("Seascape"), ascii("Rolling waves"), ascii("not needed")});
        };
        const QByteArray en("./TVIdleScreenStrings.bundle/en.lproj/Localizable.nocache.strings");
        const QByteArray de("TVIdleScreenStrings.bundle/de.lproj/Localizable.nocache.strings");
        const QByteArray json(R"({"categories":[{"id":"sea","localizedNameKey":"C"},{"id":"unused","localizedNameKey":"UNUSED"}],"assets":[
             {"id":"one","localizedNameKey":"N","categories":["sea"],"subcategories":["surf"],
              "pointsOfInterest":{"8":"P"},"url-1080-H264":"one.mp4","url-4K-SDR":"one-4k.mp4"},
             {"id":"not-kept","localizedNameKey":"UNUSED","categories":["unused"]}]})");
        const QList<QPair<QByteArray, QByteArray>> members{{de, strings("Gischt")}, {"./entries.json", json},
            {en, strings("Sea Spray")}, {"other/" + en, strings("Never match")}};
        const auto archive = fixtureTar(members);
        QVERIFY(!archive.isEmpty());
        const QJsonObject source{{"id", "fixture"}, {"type", "apple"}, {"source", "https://localhost/catalogue.tar"}};
        const auto url = SourceResolver::manifestUrl(source);
        const auto manifest = SourceResolver::parse(source, url, archive);
        QVERIFY(manifest.valid());
        QCOMPARE(manifest.representations.size(), 2);
        QCOMPARE(manifest.strings.keys(), QStringList({"de", "en"}));
        QCOMPARE(manifest.strings.value("en").toObject().keys(), QStringList({"C", "N", "P"}));
        QCOMPARE(manifest.strings.value("de").toObject().value("N").toString(), "Gischt");
        const auto metadata = manifest.representations.constFirst().metadata;
        QCOMPARE(metadata.value("categories").toArray(), QJsonArray{"sea"});
        QCOMPARE(metadata.value("subcategories").toArray(), QJsonArray{"surf"});
        QCOMPARE(manifest.categoryNames.keys(), QStringList{"sea"});
        for (const auto &rep : manifest.representations) {
            QVERIFY(!rep.metadata.contains("categoryNames"));
            QCOMPARE(resolveCategory(rep.metadata, manifest.strings, "en", manifest.categoryNames), "Seascape");
        }
        QVERIFY(!SourceResolver::parse(source, url, fixtureTar(members, de)).valid());
    }

    void resolvesDetails()
    {
        const QJsonObject strings{{"en", QJsonObject{{"nameKey", "English"}}},
            {"pt", QJsonObject{{"nameKey", "Portuguese"}}},
            {"pt_BR", QJsonObject{{"nameKey", "Brazilian"}, {"captionKey", "Known"}, {"categoryKey", "Coast"}}}};
        const auto available = strings.keys();
        QCOMPARE(matchLocale(available, "pt-br"), "pt_BR");
        QCOMPARE(matchLocale(available, "pt_PT"), "pt");
        QCOMPARE(matchLocale(available, "ja"), "en");
        QCOMPARE(matchLocale({"pt"}, "ja"), "");

        QJsonObject metadata{{"localizedNameKey", "nameKey"}, {"accessibilityLabel", "Label"}, {"title", "Title"},
            {"pointsOfInterest", QJsonObject{{"12.5", "captionKey"}, {"2", "Community prose"}, {"-4", "Invalid"}, {"oops", "Invalid"}}},
            {"categories", QJsonArray{"first", "second"}}};
        const QJsonObject categoryNames{{"first", QJsonObject{{"localizedNameKey", "categoryKey"}, {"title", "Shore"}}},
                                        {"second", QJsonObject{{"title", "Unused"}}}};
        QCOMPARE(resolveName(metadata, strings, "pt_BR", "name.mp4"), "Brazilian");
        QCOMPARE(resolveName(metadata, strings, {}, "name.mp4"), "Label");
        metadata.remove("accessibilityLabel");
        QCOMPARE(resolveName(metadata, strings, {}, "name.mp4"), "Title");
        metadata.remove("title");
        QCOMPARE(resolveName(metadata, strings, {}, "name.mp4"), "name.mp4");
        QCOMPARE(resolveCategory(metadata, strings, "pt_BR", categoryNames), "Coast");
        QCOMPARE(resolveCategory(metadata, strings, "en", categoryNames), "Shore");
        QCOMPARE(resolveCategory({}, strings, "en"), "");
        const QJsonArray translated{QJsonObject{{"at", 12.5}, {"text", "Known"}}};
        QCOMPARE(resolveCaptions(metadata, strings, "pt_BR", false), translated);
        const QJsonArray community{QJsonObject{{"at", 2}, {"text", "Community prose"}}};
        QCOMPARE(resolveCaptions(QJsonObject{{"pointsOfInterest", QJsonObject{{"2", "Community prose"}}}}, {}, {}, true), community);
    }
    void posterCaptionUsesLatestCueAtTime()
    {
        const QJsonArray cues{QJsonObject{{"at", 12.5}, {"text", "Second"}},
                              QJsonObject{{"at", 2.}, {"text", "First"}}};
        QCOMPARE(captionAt(cues, -1.), "");
        QCOMPARE(captionAt(cues, 1.99), "");
        QCOMPARE(captionAt(cues, 2.), "First");
        QCOMPARE(captionAt(cues, 12.49), "First");
        QCOMPARE(captionAt(cues, 12.5), "Second");
    }
};

QTEST_APPLESS_MAIN(CatalogueProbe)
#include "companion-catalogue-probe.moc"
