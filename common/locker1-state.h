#pragma once

#include <QHash>
#include <QQueue>
#include <QStringList>

namespace Aerial {

// The session-bus service owns launch/observation; this object owns only the
// episode and request transitions and the signals they authorize.
class Locker1State {
public:
    enum class Phase { Idle, Launching, Engaging, Locked, Ending };
    enum class Error { None, InvalidRequest, Ended };
    struct Request {
        Error error = Error::None;
        bool launchNeeded = false;
        QStringList emitSecuredAfterReply;
    };
    struct Update {
        QStringList emitSecured;
        QStringList emitUnlocked;
        bool reconnectBusForFailure = false;
    };

    static bool isValidRequestId(const QString &id);
    Phase phase() const { return m_phase; }
    Request onLockRequest(const QString &id);
    Request onLockV1();
    QString requestState(const QString &id) const;
    void markSecuredDispatched(const QString &id);

    void onSupervisorEngaging();
    Update onSupervisorLocked();
    void onSupervisorUnlocking();
    Update onSupervisorUnlocked();
    Update onSupervisorFailed();
    Update onSupervisorVanished();
    Update onLaunchFailed();

private:
    enum class State { Pending, Secure, Unlocked, Failed };
    struct Entry {
        State state;
        bool securedDispatched = false;
    };
    Update settle(Phase phase, bool authenticated);

    Phase m_phase = Phase::Idle;
    QHash<QString, Entry> m_requests;
    QStringList m_active;
    QQueue<QString> m_completed;
};

}
