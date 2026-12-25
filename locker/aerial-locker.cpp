#include "../common/async-dbus.h"
#include "../common/lock-launcher.h"
#include "../common/locker1-state.h"
#include "../common/supervisor-query.h"
#include "../native/session-identity.h"
#include "../native/shell-dir.h"

#include <QCoreApplication>
#include <QDBusConnectionInterface>
#include <QDBusContext>
#include <QDBusServiceWatcher>
#include <QDebug>
#include <QFile>
#include <QSocketNotifier>
#include <QTimer>
#include <utility>
#include <signal.h>
#include <sys/signalfd.h>
#include <unistd.h>
#include <wayland-client.h>

#ifndef AERIAL_LOCKER_DATADIR
#define AERIAL_LOCKER_DATADIR "/usr/share/aerial-lock"
#endif
#ifndef AERIAL_LOCKER_COMMAND
#define AERIAL_LOCKER_COMMAND "/usr/bin/aerial-lock"
#endif

namespace {

const QString ContractName = QStringLiteral("app.atmosphera.Locker");
const QString ContractPath = QStringLiteral("/app/atmosphera/Locker");
const QString ContractInterface = QStringLiteral("app.atmosphera.Locker1");
const QString ConnectionName = QStringLiteral("aerial-locker");
const QString SupervisorPath = QStringLiteral("/org/aeriallock/Supervisor");
const QString SupervisorInterface = QStringLiteral("org.aeriallock.Supervisor");
const QString EpisodeSignal = QStringLiteral("EpisodeStateChanged");
constexpr int NameConflictExit = 78;
constexpr int SnapshotTimeoutMs = 300;
constexpr int StartGraceMs = 10000;

class EpisodeSubscription : public QObject {
    Q_OBJECT
public:
    explicit EpisodeSubscription(std::function<void(const QString &, const QDBusMessage &)> observe)
        : m_observe(std::move(observe)) {}

public slots:
    void observe(const QString &state, const QDBusMessage &signal) { m_observe(state, signal); }

private:
    std::function<void(const QString &, const QDBusMessage &)> m_observe;
};

class Locker : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "app.atmosphera.Locker1")
    Q_PROPERTY(int Version READ version CONSTANT SCRIPTABLE true)

public:
    Locker(QString socket, QString shell, bool shellOverride)
        : m_socket(std::move(socket)), m_supervisor(supervisorServiceName(m_socket)),
          m_shell(std::move(shell)), m_shellOverride(shellOverride),
          m_bus(QDBusConnection(QString())) {
        m_startGrace.setSingleShot(true);
        m_startGrace.setInterval(StartGraceMs);
        connect(&m_startGrace, &QTimer::timeout, this, &Locker::launchFailed);
        m_queryRetry.setSingleShot(true);
        connect(&m_queryRetry, &QTimer::timeout, this, [this] { querySupervisor(m_pendingQuery); });
    }

    ~Locker() override
    {
        dropBus();
        if (m_display) wl_display_disconnect(m_display);
    }

    int start()
    {
        m_display = wl_display_connect(QFile::encodeName(m_socket).constData());
        if (!m_display) {
            qWarning("aerial-locker: cannot connect to compositor");
            return 1;
        }
        auto *read = new QSocketNotifier(wl_display_get_fd(m_display), QSocketNotifier::Read, this);
        connect(read, &QSocketNotifier::activated, this, [this, read] {
            if (wl_display_dispatch(m_display) < 0) {
                read->setEnabled(false);
                QCoreApplication::quit();
            }
        });
        return connectBus();
    }

    int version() const { return 2; }

public slots:
    Q_SCRIPTABLE void Lock()
    {
        handleRequest(m_reconnecting ? ended() : m_state.onLockV1());
    }
    Q_SCRIPTABLE void LockRequest(const QString &request_id)
    {
        if (m_reconnecting && Aerial::Locker1State::isValidRequestId(request_id))
            handleRequest(ended());
        else
            handleRequest(m_state.onLockRequest(request_id));
    }
    Q_SCRIPTABLE QString RequestState(const QString &request_id) const { return m_state.requestState(request_id); }

signals:
    Q_SCRIPTABLE void Secured(const QString &request_id);
    Q_SCRIPTABLE void Unlocked(const QString &request_id);

private:
    // One chain of queries. It ends when a signal or an owner change makes what
    // it captured at the start stale, so no reply can override either.
    struct SupervisorQuery {
        QString owner;
        quint64 generation = 0;
        quint64 revision = 0;
        bool legacy = false;
        bool warned = false;
        int retries = 0;
    };

    int connectBus()
    {
        m_bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, ConnectionName);
        if (!m_bus.isConnected()
            || !m_bus.registerObject(ContractPath, this, QDBusConnection::ExportScriptableSlots |
                QDBusConnection::ExportScriptableSignals | QDBusConnection::ExportScriptableProperties)) {
            qWarning().noquote() << "aerial-locker: cannot export Locker1:" << m_bus.lastError().message();
            return 1;
        }

        m_supervisorWatch = std::make_unique<QDBusServiceWatcher>(m_supervisor, m_bus,
                                                                 QDBusServiceWatcher::WatchForOwnerChange);
        connect(m_supervisorWatch.get(), &QDBusServiceWatcher::serviceOwnerChanged, this,
                [this](const QString &, const QString &previous, const QString &owner) {
                    if (previous == m_owner) changeSupervisor(owner);
                });
        auto query = QDBusMessage::createMethodCall("org.freedesktop.DBus", "/org/freedesktop/DBus",
                                                   "org.freedesktop.DBus", "GetNameOwner");
        query << m_supervisor;
        const auto snapshot = m_bus.call(query, QDBus::Block, SnapshotTimeoutMs);
        if (snapshot.type() != QDBusMessage::ReplyMessage
            && snapshot.errorName() != "org.freedesktop.DBus.Error.NameHasNoOwner") {
            qWarning().noquote() << "aerial-locker: cannot resolve supervisor owner:" << snapshot.errorMessage();
            return 1;
        }
        changeSupervisor(snapshot.type() == QDBusMessage::ReplyMessage
                         ? snapshot.arguments().value(0).toString() : QString(), true);

        const auto claim = m_bus.interface()->registerService(ContractName, QDBusConnectionInterface::DontQueueService,
                                                              QDBusConnectionInterface::DontAllowReplacement);
        if (!claim.isValid() || claim.value() != QDBusConnectionInterface::ServiceRegistered) {
            qWarning().noquote() << "aerial-locker: cannot claim" << ContractName << claim.error().message();
            return NameConflictExit;
        }
        m_claimed = true;
        qInfo("aerial-locker: ready");
        return 0;
    }

    void dropBus()
    {
        m_supervisorWatch.reset();
        dropSubscription();
        if (m_claimed) m_bus.unregisterService(ContractName);
        m_claimed = false;
        m_bus.unregisterObject(ContractPath);
        QDBusConnection::disconnectFromBus(ConnectionName);
        m_bus = QDBusConnection(QString());
    }

    void dropSubscription()
    {
        m_queryRetry.stop();
        if (!m_episodeSubscription) return;
        m_bus.disconnect(m_owner, SupervisorPath, SupervisorInterface, EpisodeSignal,
                         m_episodeSubscription.get(), SLOT(observe(QString,QDBusMessage)));
        m_episodeSubscription.reset();
    }

    void changeSupervisor(const QString &owner, bool resubscribe = false)
    {
        if (!resubscribe && owner == m_owner) return;
        dropSubscription();
        retireLaunch();
        const auto generation = ++m_episodeGeneration;
        const bool changed = owner != m_owner;
        if (changed && !m_owner.isEmpty())
            dispatch(m_state.onSupervisorVanished());
        m_owner = owner;
        if (owner.isEmpty()) return;

        replyToWaiting(true);
        m_state.onSupervisorEngaging();
        m_episodeSubscription = std::make_unique<EpisodeSubscription>(
            [this, generation, owner](const QString &state, const QDBusMessage &signal) {
                if (generation != m_episodeGeneration || owner != m_owner || signal.service() != owner)
                    return;
                ++m_observationRevision;
                m_queryRetry.stop();
                applyOutcome(state);
            });
        if (!m_bus.connect(owner, SupervisorPath, SupervisorInterface, EpisodeSignal, QStringLiteral("s"),
                           m_episodeSubscription.get(), SLOT(observe(QString,QDBusMessage)))) {
            qWarning("aerial-locker: cannot observe the supervisor");
            return;
        }
        querySupervisor({owner, generation, m_observationRevision});
    }

    bool isCurrent(const SupervisorQuery &query) const
    {
        return query.generation == m_episodeGeneration && query.owner == m_owner
            && query.revision == m_observationRevision;
    }

    void querySupervisor(const SupervisorQuery &query)
    {
        if (!isCurrent(query)) return;
        auto request = QDBusMessage::createMethodCall(query.owner, SupervisorPath, SupervisorInterface,
            query.legacy ? QStringLiteral("State") : QStringLiteral("Outcome"));
        request.setAutoStartService(false);
        Aerial::AsyncDBus::watch(this, m_bus.asyncCall(request, SnapshotTimeoutMs),
            [this, query](const QDBusMessage &reply) {
                // A unique destination authenticates the reply path. Never
                // let an earlier reply override a signal or owner change.
                if (isCurrent(query)) handleSupervisorReply(query, reply);
            });
    }

    void handleSupervisorReply(SupervisorQuery query, const QDBusMessage &reply)
    {
        const QString value = reply.signature() == "s" ? reply.arguments().value(0).toString() : QString();
        switch (Aerial::classifySupervisorReply(query.legacy, reply.type(), reply.errorName(),
                                                reply.signature(), value)) {
        case Aerial::SupervisorReply::Apply:
            applyOutcome(value);
            return;
        case Aerial::SupervisorReply::Stop:
            m_state.onSupervisorUnlocking();
            return;
        case Aerial::SupervisorReply::FallBackToState:
            query.legacy = true;
            querySupervisor(query);
            return;
        case Aerial::SupervisorReply::Retry:
            break;
        }
        if (reply.type() == QDBusMessage::ReplyMessage) {
            if (query.legacy && value == "engaging") {
                applyOutcome(value);
            } else if (!query.warned) {
                qWarning() << "aerial-locker: unexpected supervisor state:" << reply.signature() << value;
                query.warned = true;
            }
        }
        m_queryRetry.start(Aerial::supervisorRetryDelayMs(++query.retries));
        m_pendingQuery = query;
    }

    void applyOutcome(const QString &outcome)
    {
        if (outcome == "engaging") m_state.onSupervisorEngaging();
        else if (outcome == "locked") dispatch(m_state.onSupervisorLocked());
        else if (outcome == "unlocking") m_state.onSupervisorUnlocking();
        else if (outcome == "unlocked") dispatch(m_state.onSupervisorUnlocked());
        else if (outcome == "failed") dispatch(m_state.onSupervisorFailed());
    }

    void dispatch(Aerial::Locker1State::Update update)
    {
        sendSecured(update.emitSecured);
        for (const auto &id : std::as_const(update.emitUnlocked))
            sendSignal(QStringLiteral("Unlocked"), id);
        if (update.reconnectBusForFailure && !m_reconnecting) {
            m_reconnecting = true;
            QTimer::singleShot(0, this, [this] {
                dropBus();
                m_reconnecting = false;
                if (const int status = connectBus())
                    QCoreApplication::exit(status);
            });
        }
    }

    bool sendSignal(const QString &member, const QString &id)
    {
        auto signal = QDBusMessage::createSignal(ContractPath, ContractInterface, member);
        signal << id;
        return m_claimed && m_bus.send(signal);
    }

    static Aerial::Locker1State::Request ended()
    {
        return {Aerial::Locker1State::Error::Ended, false, {}};
    }

    void sendSecured(const QStringList &ids)
    {
        for (const auto &id : ids) {
            if (sendSignal(QStringLiteral("Secured"), id))
                m_state.markSecuredDispatched(id);
        }
    }

    void handleRequest(const Aerial::Locker1State::Request &request)
    {
        using Error = Aerial::Locker1State::Error;
        setDelayedReply(true);
        if (request.error == Error::InvalidRequest) {
            m_bus.send(message().createErrorReply(ContractInterface + ".Error.InvalidRequest",
                                                   "Expected 1-128 ASCII request ID characters"));
            return;
        }
        if (request.error == Error::Ended) {
            m_bus.send(message().createErrorReply(ContractInterface + ".Error.Ended", "This lock episode is ending"));
            return;
        }
        if (request.launchNeeded || !m_waitingForLaunch.isEmpty()) {
            m_waitingForLaunch.append(message());
            if (request.launchNeeded) startLaunch();
        } else if (m_bus.send(message().createReply())) {
            sendSecured(request.emitSecuredAfterReply);
        }
    }

    void startLaunch()
    {
        const auto attempt = ++m_launchAttempt;
        m_startGrace.start();
        Aerial::launchLock(this, m_bus, QByteArrayLiteral(AERIAL_LOCKER_COMMAND), m_shell, m_shellOverride,
                           QStringLiteral("aerial-locker"), [this, attempt](Aerial::LaunchResult result) {
            if (attempt != m_launchAttempt) return;
            // An unconfirmed launch can still lock, so its requests stay
            // pending until a supervisor appears or the start grace expires.
            if (result == Aerial::LaunchResult::Failed) launchFailed();
            else replyToWaiting(true);
        });
    }

    // Neither the grace timer nor a late completion of this attempt may settle
    // a request that a later attempt serves.
    void retireLaunch()
    {
        m_startGrace.stop();
        ++m_launchAttempt;
    }

    void launchFailed()
    {
        retireLaunch();
        replyToWaiting(false);
        dispatch(m_state.onLaunchFailed());
    }

    void replyToWaiting(bool started)
    {
        const auto calls = std::exchange(m_waitingForLaunch, {});
        for (const auto &call : calls)
            m_bus.send(started ? call.createReply() :
                call.createErrorReply(ContractInterface + ".Error.Failed", "Could not start aerial-lock"));
    }

    const QString m_socket;
    const QString m_supervisor;
    const QString m_shell;
    const bool m_shellOverride;
    QDBusConnection m_bus;
    Aerial::Locker1State m_state;
    std::unique_ptr<QDBusServiceWatcher> m_supervisorWatch;
    std::unique_ptr<EpisodeSubscription> m_episodeSubscription;
    QString m_owner;
    quint64 m_episodeGeneration = 0;
    quint64 m_observationRevision = 0;
    quint64 m_launchAttempt = 0;
    bool m_claimed = false;
    bool m_reconnecting = false;
    QTimer m_startGrace;
    QTimer m_queryRetry;
    SupervisorQuery m_pendingQuery;
    QList<QDBusMessage> m_waitingForLaunch;
    wl_display *m_display = nullptr;
};

}

int main(int argc, char **argv)
{
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGINT);
    if (sigprocmask(SIG_BLOCK, &mask, nullptr) < 0) return 1;
    QCoreApplication app(argc, argv);
    const auto socket = sessionSocketPath();
    if (socket.isEmpty()) {
        qWarning("aerial-locker: a named Wayland session is required");
        return 1;
    }
    // An inherited descriptor would override the named session in libwayland.
    // Keep the monitor and any launched locker on the supervisor's session.
    qunsetenv("WAYLAND_SOCKET");
    const int signalFd = signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);
    if (signalFd < 0) return 1;
    int status;
    {
        QSocketNotifier termination(signalFd, QSocketNotifier::Read);
        QObject::connect(&termination, &QSocketNotifier::activated, &app, &QCoreApplication::quit);
        Locker locker(socket, shellDir(QStringLiteral(AERIAL_LOCKER_DATADIR)),
                      !qgetenv("AERIAL_LOCK_SHELL").isEmpty());
        status = locker.start();
        if (status == 0) status = app.exec();
    }
    close(signalFd);
    return status;
}

#include "aerial-locker.moc"
