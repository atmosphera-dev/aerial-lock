#pragma once
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QJsonObject>
#include <QObject>
#include <QVariantMap>
#include <functional>

namespace Aerial::Settings {
// Session user manager only. Unit and operation strings are fixed allowlists.
class SystemdController : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(QVariantMap units READ units NOTIFY changed)
    Q_PROPERTY(QVariantMap idle READ idle NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QVariantMap operationErrors READ operationErrors NOTIFY changed)
    Q_PROPERTY(QString lockReason READ lockReason NOTIFY changed)
    Q_PROPERTY(bool locking READ locking NOTIFY changed)
public:
    explicit SystemdController(QDBusConnection bus, QObject *parent = nullptr, int operationTimeoutMs = 30000);
    bool available() const { return connected; }
    QVariantMap units() const { return states; }
    QVariantMap idle() const;
    // Only persistent enablement brings a unit back at the next login.
    bool persistentlyEnabled(const QString &unit) const;
    QString error() const { return problem; }
    QVariantMap operationErrors() const { return problemsByUnit; }
    bool pending(const QString &unit) const { return operations.contains(unit); }
    void setIdleWritesPending(bool pending);
    Q_INVOKABLE void operate(const QString &unit, const QString &operation);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void lockNow();
    QString lockReason() const;
    bool locking() const { return !lockUnit.isEmpty(); }
signals:
    void changed();
    void operationFinished(const QString &unit, const QString &operation, bool success);
private slots:
    void ownerChanged(const QString &, const QString &, const QString &);
    void propertiesChanged(const QString &, const QVariantMap &, const QStringList &, const QDBusMessage &);
    void filesChanged(const QDBusMessage &);
    void unitChanged(const QString &, const QDBusObjectPath &, const QDBusMessage &);
    void jobRemoved(uint, const QDBusObjectPath &, const QString &, const QString &, const QDBusMessage &);
private:
    struct Operation {
        QString kind, job, beforeInvocation;
        bool jobDone = false;
        QMap<QString, QString> earlyJobs;
        quint64 serial = 0;
    };
    struct Recovery {
        QString kind, beforeInvocation;
        quint64 failedSample;
    };
    void discover();
    void adopt(const QString &owner);
    void subscribe();
    void sample(const QString &unit);
    void retrySample(const QString &unit, quint64 serial);
    void call(const QString &method, const QVariantList &arguments, std::function<void(const QDBusMessage &)> complete);
    void callOperation(const QString &unit, const QString &method, const QVariantList &arguments, std::function<void(const QDBusMessage &)> complete);
    void startJob(const QString &unit);
    void finish(const QString &unit, bool success, const QString &error = {});
    void checkOperation(const QString &unit);
    void checkRecovery(const QString &unit, quint64 serial);
    QDBusConnection bus;
    QString owner, problem, problemUnit;
    QString lockUnit, lockError;
    quint64 lockSerial = 0;
    QVariantMap states;
    QMap<QString, Operation> operations;
    QVariantMap problemsByUnit;
    QMap<QString, Recovery> recoveryByUnit;
    QMap<QString, quint64> samples;
    quint64 generation = 0;
    quint64 operationSerial = 0;
    bool connected = false;
    bool idleWritesPending = false;
    const int operationTimeoutMs;
};
}
