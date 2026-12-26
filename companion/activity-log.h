#pragma once

#include "../common/owned-directory.h"
#include "../common/acquisition-outcome.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <functional>
#include <memory>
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
    // Only Damaged files are ever repaired. Unavailable (I/O or permission) and
    // Unsafe (not a plain file of ours) stay errors, and nothing is moved.
    enum class FileState { Absent, Valid, Damaged, Unavailable, Unsafe };
    struct File {
        FileState state = FileState::Absent;
        QByteArray bytes;
        struct stat identity{};
    };
    explicit ActivityLog(const QString &stateRoot);
    File classify(const QString &name, const std::function<bool(const QByteArray &)> &valid) const;
    bool append(const QJsonObject &record, bool *changed = nullptr);
    bool clear();
    Page page(quint64 before, uint limit) const;
    bool seedFrom(const QJsonObject &jobs, const QJsonObject &sourceNames = {}, bool *changed = nullptr);
    // One batch file per job. Its name says whether the job has committed, so
    // a committed batch is owed to the log however long that takes.
    bool stage(const QString &jobId, const QJsonArray &records);
    bool commitStaged(const QString &jobId);
    bool replay(bool *changed = nullptr);
    // Settle every pending batch by the receipts, then store what is owed. The
    // batch of a job that is ending now stays, for its next stage to replace.
    bool recoverStaged(const QJsonObject &jobs, bool *changed = nullptr, const QString &ending = {});
    static qsizetype replayStart(const QJsonArray &records, const QSet<QString> &stored);
    static QJsonObject coalesceIncident(const QJsonObject &open, const QJsonObject &next);
    static QJsonArray fromJob(const QString &receipt, const QJsonObject &job, const QJsonObject &sourceNames = {},
                              bool legacySeed = false);
private:
    struct State { QString historyId; quint64 generation = 1, nextCursor = 1; };
    struct Session;
    int lock() const;
    static std::optional<State> parseState(const QByteArray &bytes);
    std::optional<State> loadState() const;
    std::optional<State> rebuildState() const;
    bool writeState(const State &state) const;
    bool advanceGeneration(State &state) const;
    bool reconcileCursor(State &state, quint64 highest) const;
    QStringList segments() const;
    QJsonArray readSegment(const QString &name, State *state, FileState &status) const;
    bool writeSegment(const QString &name, const QJsonArray &rows) const;
    QString unreadableName(const QString &name) const;
    bool setAside(const QString &name, const struct stat &identity) const;
    bool repairSegment(const QString &name, const File &damaged, const QJsonArray &rows, State *state) const;
    bool appendRecord(const QJsonObject &record, State &state, bool *changed = nullptr, const QSet<QString> &later = {});
    bool writeRecord(const QString &name, const QJsonObject &record, State &state, bool rewrite);
    bool removeOwned(const QString &name) const;
    // What one finished job owes the log. Without a name it comes from a receipt.
    struct Batch {
        QString name, job;
        QJsonArray records;
        struct stat identity{};
        qint64 at = 0, order = 0;
    };
    QStringList batchNames(const QString &prefix) const;
    QStringList pendingNames() const;
    FileState readBatch(const QString &name, Batch &batch) const;
    bool settlePending(const QJsonObject &jobs, const QString &ending, QList<Batch> &owed) const;
    bool readCommitted(QList<Batch> &owed) const;
    static void sortByCompletion(QList<Batch> &owed);
    // Events already in the log, and those of the batches that come after the
    // current one. An interrupted replay may have stored some of these too.
    struct Progress { QSet<QString> stored, later; };
    Progress beginReplay(const QList<Batch> &owed, State &state) const;
    bool storeBatch(const Batch &batch, State &state, Progress &progress, bool *changed);
    bool retireBatch(const Batch &batch, bool *changed) const;
    bool storeOwed(QList<Batch> owed, State &state, bool *changed);
    bool replayCommitted(State &state, bool *changed);
    bool clearBatches() const;
    const QString root;
    mutable std::unique_ptr<OwnedDirectory> activity;
};
}
