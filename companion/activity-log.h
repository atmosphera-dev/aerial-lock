#pragma once

#include "../common/owned-directory.h"
#include "../common/acquisition-outcome.h"
#include <QJsonArray>
#include <QJsonObject>
#include <optional>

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
    struct Page {
        QJsonArray rows;
        QString historyId;
        quint64 generation = 0;
        bool ok = false;
        QString error;
    };
    explicit ActivityLog(const QString &stateRoot);
    bool append(const QJsonObject &record, bool *changed = nullptr);
    bool clear();
    Page page(quint64 before, uint limit) const;
    bool seedFrom(const QJsonObject &jobs, const QJsonObject &sourceNames = {});
    bool stage(const QString &jobId, const QJsonArray &records);
    bool recoverStaged(const QJsonObject &jobs);
    static QJsonObject coalesceIncident(const QJsonObject &open, const QJsonObject &next);
    static QJsonArray fromJob(const QString &receipt, const QJsonObject &job, const QJsonObject &sourceNames = {},
                              bool legacySeed = false);
private:
    struct State { QString historyId; quint64 generation = 1, nextCursor = 1; };
    int lock() const;
    std::optional<State> loadState() const;
    bool writeState(const State &state) const;
    bool advanceGeneration(State &state) const;
    bool reconcileCursor(State &state, quint64 highest) const;
    QStringList segments() const;
    QJsonArray readSegment(const QString &name, bool &ok) const;
    bool writeSegment(const QString &name, const QJsonArray &rows) const;
    bool preserveUnreadable(const QString &name, State &state) const;
    bool appendRecord(const QJsonObject &record, State &state, bool *changed = nullptr);
    bool writeRecord(const QString &name, const QJsonObject &record, State &state, bool rewrite);
    bool removeStaged();
    OwnedDirectory activity;
};
}
