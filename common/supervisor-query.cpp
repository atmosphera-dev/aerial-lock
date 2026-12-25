#include "supervisor-query.h"

#include <QStringList>
#include <algorithm>
#include <iterator>

namespace Aerial {

SupervisorReply classifySupervisorReply(bool legacy, QDBusMessage::MessageType type, const QString &errorName,
                                        const QString &signature, const QString &value)
{
    if (type == QDBusMessage::ErrorMessage && !legacy
        && errorName == QLatin1String("org.freedesktop.DBus.Error.UnknownMethod"))
        return SupervisorReply::FallBackToState;
    if (type != QDBusMessage::ReplyMessage || signature != QLatin1String("s"))
        return SupervisorReply::Retry;
    if (legacy) {
        // State() cannot prove an authenticated unlock, and old supervisors do
        // not signal every change, so "engaging" has to be asked about again.
        if (value == QLatin1String("locked")) return SupervisorReply::Apply;
        if (value == QLatin1String("ended") || value == QLatin1String("failed")) return SupervisorReply::Stop;
        return SupervisorReply::Retry;
    }
    static const QStringList outcomes{"engaging", "locked", "unlocking", "unlocked", "failed"};
    return outcomes.contains(value) ? SupervisorReply::Apply : SupervisorReply::Retry;
}

int supervisorRetryDelayMs(int retry)
{
    constexpr int delays[] = {250, 500, 1000, 2000, 5000};
    return delays[std::clamp(retry, 1, int(std::size(delays))) - 1];
}

}
