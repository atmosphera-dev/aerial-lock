#pragma once

#include <QDBusMessage>
#include <QString>

namespace Aerial {

// What a reply to the supervisor's Outcome(), or to State() on a legacy
// supervisor without it, lets the observer do.
enum class SupervisorReply {
    Apply,           // Authoritative: adopt the value; signals report the rest.
    FallBackToState, // No Outcome() on this supervisor: ask for State().
    Retry,           // Nothing final was learned: ask again later.
    Stop,            // A legacy episode is over, with no evidence of an unlock.
};

SupervisorReply classifySupervisorReply(bool legacy, QDBusMessage::MessageType type, const QString &errorName,
                                        const QString &signature, const QString &value);

// Delay before a retry, counted from 1. Retries have no limit, only a slowest pace.
int supervisorRetryDelayMs(int retry);

}
