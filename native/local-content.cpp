#include "local-content.h"
#include "local-content.moc"
#include "../common/bundled-themes.h"
#include "../common/daylight-record.h"
#include "../common/playable-videos.h"
#include "../common/still-record.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QThreadPool>
#include <array>
#include <cmath>
#include <fcntl.h>
#include <random>
#include <sys/stat.h>
#include <unistd.h>

QUrl LocalContent::localFileUrl(const QString &path) const
{
    return QUrl::fromLocalFile(path);
}

void LocalContent::freeze(const QString &cacheRoot, const QString &stateRoot, const QVariantList &sources)
{
    if (frozen) return;
    frozen = true;
    this->stateRoot = stateRoot;
    if (qEnvironmentVariableIsSet("AERIAL_LOCK_CONTENT_GENERATION")) {
        const auto root = qEnvironmentVariable("AERIAL_LOCK_CONTENT_ROOT");
        const auto generation = root == cacheRoot ? qEnvironmentVariable("AERIAL_LOCK_CONTENT_GENERATION") : QString();
        snapshot = std::make_unique<Aerial::ContentSnapshot>(cacheRoot, generation);
    } else snapshot = std::make_unique<Aerial::ContentSnapshot>(cacheRoot);
    const Aerial::OwnedDirectory daylight(QFileInfo(cacheRoot).absolutePath() + "/daylight");
    stillRoot = QFileInfo(cacheRoot).absolutePath() + "/stills";
    for (const auto &value : snapshot->forSources(QJsonArray::fromVariantList(sources))) {
        auto entry = value.toObject();
        const auto category = Aerial::readDaylight(daylight, entry.value("key").toString());
        entry["daylight"] = category.isEmpty() ? QStringLiteral("unknown") : category;
        entries.append(entry);
    }
    emit changed();
}

void LocalContent::scanVideos(const QString &cacheRoot, const QVariantList &sources)
{
    if (scanStarted) return;
    scanStarted = true;
    for (const auto &value : sources) {
        const auto source = QJsonObject::fromVariantMap(value.toMap());
        const auto id = source.value("id").toString();
        if (id.isEmpty() || pendingSources.contains(id)) continue;
        pendingSources.insert(id);
        auto *watcher = new QFutureWatcher<QVariantMap>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, id] {
            videos.insert(id, watcher->result().value(id));
            pendingSources.remove(id);
            watcher->deleteLater();
            emit inventoryChanged();
        });
        QPromise<QVariantMap> promise;
        promise.start();
        watcher->setFuture(promise.future());
        QThreadPool::globalInstance()->start([promise = std::move(promise), source, entries = entries,
                                              cacheRoot, home = QDir::homePath()]() mutable {
            promise.addResult(Aerial::readPlayableVideos({source}, entries, cacheRoot, home));
            promise.finish();
        });
    }
    if (inventoryReady()) emit inventoryChanged();
}

QVariantList LocalContent::forSource(const QString &sourceId) const
{
    QVariantList result;
    for (const auto &value : entries) {
        const auto entry = value.toObject();
        if (entry.value("sourceId") != sourceId) continue;
        const auto metadata = entry.value("metadata").toObject();
        result.append(QVariantMap{{"path", entry.value("path").toString()},
            {"matchText", metadata.value("accessibilityLabel").toString() + ' ' + metadata.value("title").toString() + ' ' + metadata.value("scene").toString()},
             {"assetId", entry.value("assetId").toString()}, {"daylight", entry.value("daylight").toString()}});
    }
    return result;
}

QVariantMap LocalContent::lookup(const QString &path) const
{
    for (const auto &value : entries) {
        const auto entry = value.toObject();
        if (entry.value("path") != path) continue;
        const auto metadata = entry.value("metadata").toObject();
        const double duration = entry.value("probe").toObject().value("duration").toDouble();
        return {{"id", entry.value("assetId").toString()}, {"assetKey", entry.value("key").toString()},
            {"details", entry.value("details").toObject().toVariantMap()},
            {"secondaryName", metadata.value("title").toString()}, {"scene", metadata.value("scene").toString()},
            {"timeOfDay", metadata.value("timeOfDay").toString()},
            {"duration", std::isfinite(duration) && duration > 0. ? duration : 0.}};
    }
    return {};
}

QVariantMap LocalContent::stillFor(const QString &path) const
{
    const auto key = lookup(path).value("assetKey").toString();
    if (key.isEmpty()) return {};
    const auto still = Aerial::readStill(Aerial::OwnedDirectory(stillRoot), key);
    if (still.path.isEmpty()) return {};
    return {{"clip", path}, {"path", still.path}, {"time", still.time}};
}

QString LocalContent::lastPlayedPath() const
{
    const auto key = Aerial::ContentSnapshot::lastPlayback(stateRoot).value("key").toString();
    for (const auto &value : entries) {
        const auto entry = value.toObject();
        if (entry.value("key").toString() == key && snapshot->available(entry))
            return entry.value("path").toString();
    }
    return {};
}

bool LocalContent::available(const QString &path) const
{
    for (const auto &value : entries) {
        const auto entry = value.toObject();
        if (entry.value("path").toString() == path) return snapshot->available(entry);
    }
    const QFileInfo file(path);
    return file.isAbsolute() && file.isFile() && file.isReadable() && file.size() > 0;
}

int LocalContent::playbackStartIndex(int count) const
{
    if (count <= 1) return 0;
    bool valid = false;
    const auto seed = qEnvironmentVariable("AERIAL_LOCK_PLAYBACK_SEED").toULongLong(&valid, 16);
    const std::array<quint32, 2> words{quint32(seed), quint32(seed >> 32)};
    QRandomGenerator seeded(words.data(), words.data() + words.size());
    auto &source = valid ? seeded : *QRandomGenerator::global();
    return std::uniform_int_distribution<int>(0, count - 1)(source);
}

QString LocalContent::playbackReceiptPath() const
{
    const QString episode = qEnvironmentVariable("AERIAL_LOCK_PLAYBACK_EPISODE");
    return episode.startsWith('/') ? episode + QStringLiteral("/playlist.json") : QString();
}

QStringList LocalContent::episodeThemeCandidates(const QString &bundleRoot, const QString &configDir) const
{
    auto names = Aerial::installedBundledThemes(bundleRoot) + Aerial::userThemeNames(configDir);
    names.removeDuplicates();
    names.sort(Qt::CaseSensitive);
    return names;
}

QString LocalContent::storedEpisodeTheme() const
{
    const Aerial::OwnedDirectory episode(qEnvironmentVariable("AERIAL_LOCK_PLAYBACK_EPISODE"));
    const auto theme = QString::fromUtf8(episode.read("theme", 255));
    return Aerial::validThemeFilename(theme) ? theme : QString();
}

void LocalContent::saveEpisodeTheme(const QString &theme) const
{
    if (!Aerial::validThemeFilename(theme)) return;
    // Separate atomic record in the same supervisor-owned directory: a theme
    // is chosen before video inventory, and playlist updates cannot erase it.
    const Aerial::OwnedDirectory episode(qEnvironmentVariable("AERIAL_LOCK_PLAYBACK_EPISODE"));
    episode.replace("theme", theme.toUtf8());
}

QString LocalContent::playbackReceipt() const
{
    const auto path = playbackReceiptPath();
    if (path.isEmpty()) return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(file.readAll());
}

void LocalContent::savePlaybackReceipt(const QStringList &ring, const QStringList &failed, const QVariantMap &owners,
                                       int appearanceScheme, bool chosen) const
{
    const auto path = playbackReceiptPath();
    if (path.isEmpty()) return;
    QJsonObject receipt;
    if (appearanceScheme >= 0 && appearanceScheme <= 2) receipt.insert("appearanceScheme", appearanceScheme);
    if (chosen) {
        receipt.insert("ring", QJsonArray::fromStringList(ring));
        receipt.insert("failed", QJsonArray::fromStringList(failed));
        receipt.insert("owners", QJsonObject::fromVariantMap(owners));
    }
    if (receipt.isEmpty()) return;
    QSaveFile file(path);
    const auto data = QJsonDocument(receipt).toJson(QJsonDocument::Compact);
    if (file.open(QIODevice::WriteOnly) && file.write(data) == data.size()) file.commit();
}

void LocalContent::reportPlayback(const QString &path)
{
    const auto key = lookup(path).value("assetKey").toString();
    if (!key.isEmpty() && Aerial::ContentSnapshot::reportPlayback(stateRoot, key, QDateTime::currentSecsSinceEpoch()))
        emit changed();
}

void LocalContent::reportDecoder(const QString &statePath, const QString &codec, const QString &decoder,
                                 const QString &option, const QString &renderer)
{
    if (decoderReported)
        return;
    // The supervisor reuses the directory when it replaces a locker within
    // the same episode. Do not publish a second result on a retry.
    const auto claimName = QStringLiteral("decode-reported");
    const Aerial::OwnedDirectory episode(qEnvironmentVariable("AERIAL_LOCK_PLAYBACK_EPISODE"));
    struct stat claimIdentity{};
    bool claimed = false;
    if (episode.valid()) {
        const int claim = episode.open(claimName, O_WRONLY | O_CREAT | O_EXCL);
        if (claim < 0)
            return;
        claimed = fstat(claim, &claimIdentity) == 0;
        close(claim);
    }
    const auto token = [](const QString &value) {
        static const QRegularExpression pattern(QStringLiteral("\\A[a-zA-Z0-9_.+,-]{1,80}\\z"));
        return pattern.match(value).hasMatch() ? value : QStringLiteral("unknown");
    };
    const auto observedCodec = token(codec);
    const auto observedDecoder = token(decoder);
    qInfo().noquote() << "playback: decode=" + observedDecoder + " codec=" + observedCodec;
    const QJsonObject receipt{{"observedAt", QDateTime::currentMSecsSinceEpoch()}, {"codec", observedCodec},
        {"hwdecCurrent", observedDecoder}, {"hwdecOption", token(option)}, {"renderer", token(renderer)}};
    const Aerial::OwnedDirectory state(statePath, true);
    state.replace("last-decode.json", QJsonDocument(receipt).toJson(QJsonDocument::Compact));
    // A rename that happened before a directory sync failure is already
    // observable. Release only our own claim when nothing was published.
    decoderReported = state.lastMutation() != Aerial::OwnedDirectory::Mutation::NotApplied;
    if (!decoderReported && claimed) episode.remove(claimName, claimIdentity);
}
