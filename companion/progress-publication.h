#pragma once

#include <QString>
#include <utility>

namespace Aerial {
// The transfer queue serializes bodies, so there can be only one dirty job.
// The caller reads its latest record when publication is due.
class ProgressPublication {
public:
    int stage(const QString &id, qint64 now)
    {
        if (pending != id) { pending = id; due = now + 200; }
        return int(qMax<qint64>(0, due - now));
    }
    QString takeDue(qint64 now)
    {
        return now >= due ? std::exchange(pending, {}) : QString{};
    }
    bool supersede(const QString &id)
    {
        if (pending != id) return false;
        pending.clear();
        return true;
    }
private:
    QString pending;
    qint64 due = 0;
};
}
