#pragma once
#include "common/client/service-connection.h"
#include "status-model.h"
#include "../common/format-settings.h"

namespace Aerial::Settings {
class CacheController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap facts READ facts NOTIFY changed)
    Q_PROPERTY(QVariantList activity READ activity NOTIFY changed)
    Q_PROPERTY(QVariantMap cleanup READ cleanup NOTIFY changed)
    Q_PROPERTY(QString actionReason READ actionReason NOTIFY changed)
    Q_PROPERTY(QString cleanupReason READ cleanupReason NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
public:
    explicit CacheController(Client::ServiceConnection &service, QObject *parent = nullptr);
    QVariantMap facts() const;
    QVariantList activity() const;
    QVariantMap cleanup() const;
    QString actionReason() const;
    QString cleanupReason() const;
    QString error() const { return problem; }
    StatusModel *statusModel() { return &statusProjection; }
    Q_INVOKABLE void fetchOrStop();
    Q_INVOKABLE void prepareCleanup();
    Q_INVOKABLE void confirmCleanup();
    Q_INVOKABLE void dismissCleanup();
    static QString bytes(qulonglong value);
    static QVariantMap storageFacts(const QVariantMap &properties, const FormatSettings &format = FormatSettings());
    static std::optional<quint64> cacheDriveFree(const QString &path);
    static QVariantMap driveFacts(std::optional<quint64> available, bool usageKnown,
                                  quint64 usage, quint64 limit, const FormatSettings &format);
    static QVariantList storageChoices();
    static QString storageSize(quint64 value, const FormatSettings &format);
    static QString usedLabel(quint64 used, quint64 limit, const FormatSettings &format);
    static QVariantMap limitFacts(quint64 saved, const FormatSettings &format, bool compact = false);
    static std::optional<qint64> storageLimitBytes(const QString &decimalGb);
    QVariantMap driveFacts(quint64 limit) const;
    static QVariantMap cleanupFacts(const QVariantMap &receipt, const FormatSettings &formats, bool preview);
    static QVariantList projectActivity(QVariantList jobs);
signals:
    void changed();
private:
    bool canConfirmCleanup() const;
    void sampled();
    void prune(bool dryRun);
    QVariantMap transfer() const;
    Client::ServiceConnection &service;
    StatusModel statusProjection;
    quint64 pending = 0, action = 0;
    QString jobPath, jobOwner, problem, cleanupState;
    QVariantMap pruneResult;
    bool preview = true;
    bool cleanupVisible = false;
    std::optional<quint64> driveAvailable;
};
}
