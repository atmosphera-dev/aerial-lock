#pragma once
#include "../common/content-snapshot.h"
#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <memory>

// Local episode data only. No content/config service call can delay locking.
class LocalContent : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString generation READ generation NOTIFY changed)
    Q_PROPERTY(QString lastPlayedPath READ lastPlayedPath NOTIFY changed)
public:
    explicit LocalContent(QObject *parent = nullptr) : QObject(parent) {}
    QString generation() const { return snapshot ? snapshot->generation() : QString(); }
    QString lastPlayedPath() const;
    Q_INVOKABLE void freeze(const QString &cacheRoot, const QString &stateRoot, const QVariantList &sources);
    Q_INVOKABLE QVariantList forSource(const QString &sourceId) const;
    Q_INVOKABLE QVariantMap lookup(const QString &path) const;
    Q_INVOKABLE QVariantMap stillFor(const QString &path) const;
    Q_INVOKABLE void reportPlayback(const QString &path);
    Q_INVOKABLE void reportDecoder(const QString &statePath, const QString &codec, const QString &decoder,
                                   const QString &option, const QString &renderer);
    Q_INVOKABLE bool available(const QString &path) const;
    Q_INVOKABLE int playbackStartIndex(int count) const;
    Q_INVOKABLE QStringList episodeThemeCandidates(const QString &bundleRoot, const QString &configDir) const;
    Q_INVOKABLE QString storedEpisodeTheme() const;
    Q_INVOKABLE void saveEpisodeTheme(const QString &theme) const;
    Q_INVOKABLE QString playbackReceipt() const;
    Q_INVOKABLE void savePlaybackReceipt(const QStringList &ring, const QStringList &failed, const QVariantMap &owners,
                                         int appearanceScheme, bool chosen) const;
signals:
    void changed();
private:
    QString playbackReceiptPath() const;
    std::unique_ptr<Aerial::ContentSnapshot> snapshot;
    QJsonArray entries;
    QString stateRoot, stillRoot;
    bool frozen = false;
    bool decoderReported = false;
};
