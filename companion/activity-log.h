#pragma once

#include "../common/owned-directory.h"
#include "../common/acquisition-outcome.h"
#include <QJsonArray>
#include <QJsonObject>

namespace Aerial {
struct OutcomeFacts {
    QString operation, blocker;
    bool storageEnabled = true;
    int ready = 0;
    bool terminalFailure = true;
    int attempts = 0;
};
Outcome classifyOutcome(const OutcomeFacts &facts);

class ActivityLog {
public:
    explicit ActivityLog(const QString &stateRoot);
    bool append(const QJsonObject &record, bool *changed = nullptr);
    bool clear();
    QJsonArray page(quint64 before, uint limit) const;
    bool seedFrom(const QJsonObject &jobs, const QJsonObject &sourceNames = {});
    bool stage(const QString &jobId, const QJsonArray &records);
    bool recoverStaged(const QJsonObject &jobs);
    static QJsonObject coalesceIncident(const QJsonObject &open, const QJsonObject &next);
    static QJsonArray fromJob(const QString &receipt, const QJsonObject &job, const QJsonObject &sourceNames = {},
                              bool legacySeed = false);
private:
    QStringList segments() const;
    QJsonArray readSegment(const QString &name, bool &ok) const;
    bool preserveUnreadable(const QString &name) const;
    bool writeRecord(const QString &name, const QJsonObject &record);
    bool removeStaged();
    OwnedDirectory activity;
};
}
