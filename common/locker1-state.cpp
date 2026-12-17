#include "locker1-state.h"

#include <algorithm>
#include <utility>

namespace Aerial {

bool Locker1State::isValidRequestId(const QString &id)
{
    if (id.isEmpty() || id.size() > 128)
        return false;
    return std::all_of(id.cbegin(), id.cend(), [](QChar ch) {
        const auto c = ch.unicode();
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
               c == '.' || c == '_' || c == ':' || c == '-';
    });
}

Locker1State::Request Locker1State::onLockRequest(const QString &id)
{
    if (!isValidRequestId(id)) return {Error::InvalidRequest, false, {}};
    if (m_phase == Phase::Ending) return {Error::Ended, false, {}};
    const auto previous = m_requests.constFind(id);
    if (previous != m_requests.cend()) {
        const auto state = previous->state;
        return {state == State::Pending || state == State::Secure ? Error::None : Error::Ended,
                false, {}};
    }
    const bool secured = m_phase == Phase::Locked;
    m_requests.insert(id, {secured ? State::Secure : State::Pending, false});
    m_active.append(id);
    auto result = onLockV1();
    if (secured) result.emitSecuredAfterReply.append(id);
    return result;
}

Locker1State::Request Locker1State::onLockV1()
{
    if (m_phase == Phase::Ending) return {Error::Ended, false, {}};
    if (m_phase != Phase::Idle) return {};
    m_phase = Phase::Launching;
    return {Error::None, true, {}};
}

QString Locker1State::requestState(const QString &id) const
{
    const auto entry = m_requests.constFind(id);
    if (entry == m_requests.cend()) return QStringLiteral("unknown");
    switch (entry->state) {
    case State::Pending: return QStringLiteral("pending");
    case State::Secure: return QStringLiteral("secure");
    case State::Unlocked: return QStringLiteral("unlocked");
    case State::Failed: return QStringLiteral("failed");
    }
    return QStringLiteral("unknown");
}

void Locker1State::markSecuredDispatched(const QString &id)
{
    const auto entry = m_requests.find(id);
    if (entry != m_requests.end() && entry->state == State::Secure)
        entry->securedDispatched = true;
}

void Locker1State::onSupervisorEngaging()
{
    if (m_phase != Phase::Ending) m_phase = Phase::Engaging;
}

Locker1State::Update Locker1State::onSupervisorLocked()
{
    m_phase = Phase::Locked;
    Update result;
    for (const auto &id : m_active) {
        auto &entry = m_requests[id];
        if (entry.state != State::Pending) continue;
        entry.state = State::Secure;
        result.emitSecured.append(id);
    }
    return result;
}

void Locker1State::onSupervisorUnlocking()
{
    m_phase = Phase::Ending;
}

Locker1State::Update Locker1State::onSupervisorUnlocked()
{
    return settle(Phase::Ending, true);
}

Locker1State::Update Locker1State::onSupervisorFailed()
{
    return settle(Phase::Ending, false);
}

Locker1State::Update Locker1State::onSupervisorVanished()
{
    return settle(Phase::Idle, false);
}

Locker1State::Update Locker1State::onLaunchFailed()
{
    return settle(Phase::Idle, false);
}

Locker1State::Update Locker1State::settle(Phase phase, bool authenticated)
{
    constexpr qsizetype completedLimit = 256;
    Update result;
    m_phase = phase;
    for (const auto &id : std::as_const(m_active)) {
        auto &entry = m_requests[id];
        const bool secure = entry.state == State::Secure;
        const bool unlocked = authenticated && secure && entry.securedDispatched;
        if (unlocked) result.emitUnlocked.append(id);
        if (!authenticated && secure) result.reconnectBusForFailure = true;
        entry.state = unlocked ? State::Unlocked : State::Failed;
        m_completed.enqueue(id);
    }
    m_active.clear();
    while (m_completed.size() > completedLimit)
        m_requests.remove(m_completed.dequeue());
    return result;
}

}
