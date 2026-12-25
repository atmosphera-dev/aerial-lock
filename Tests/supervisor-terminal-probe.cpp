// Exercise terminal D-Bus replies on the real Supervisor without adding a
// product lifetime/test switch. Normal builds use main's app.exec()/exit.
#define main supervisorMain
#include "../supervisor/aerial-lock-supervisor.cpp"
#undef main

#include <QEvent>
#include <poll.h>

static bool deliverReadable(QSocketNotifier *notifier)
{
    pollfd socket{int(notifier->socket()), POLLIN, 0};
    if (::poll(&socket, 1, 5000) != 1 || !(socket.revents & POLLIN))
        return false;
    QEvent readable(QEvent::SockAct);
    return QCoreApplication::sendEvent(notifier, &readable);
}

static bool confirmBeforeProcessStarted(Supervisor &supervisor)
{
    auto *child = supervisor.findChild<QProcess *>(Qt::FindDirectChildrenOnly);
    auto *listener = supervisor.findChild<QSocketNotifier *>(Qt::FindDirectChildrenOnly);
    if (!child || !listener || child->state() != QProcess::Starting)
        return false;

    // The runner connects and reports immediately. Dispatch the supervisor's
    // sockets only, leaving Qt's independent process-start event queued.
    if (!deliverReadable(listener))
        return false;
    for (auto *notifier : supervisor.findChildren<QSocketNotifier *>(Qt::FindDirectChildrenOnly)) {
        if (notifier != listener)
            return deliverReadable(notifier) && child->state() == QProcess::Starting
                && supervisor.State() == QStringLiteral("locked");
    }
    return false;
}

static int finishBeforeReportNotifiers(Supervisor &supervisor)
{
    QStringList outcomes;
    QObject observer;
    QObject::connect(&supervisor, &Supervisor::EpisodeStateChanged, &observer,
                     [&](const QString &outcome) { outcomes.append(outcome); });
    supervisor.start();
    auto *child = supervisor.findChild<QProcess *>(Qt::FindDirectChildrenOnly);
    // Wait on QProcess alone. The genuine child's report is queued while the
    // supervisor's socket notifiers are still undispatched.
    if (!child || !child->waitForFinished(5000)) return 1;
    if (outcomes.contains(QStringLiteral("locked")) || supervisor.State() == QStringLiteral("locked")) {
        qCritical("Exit-time report drain advertised a live lock: %s", qPrintable(outcomes.join(',')));
        return 1;
    }
    return outcomes == QStringList{QStringLiteral("failed")} ? 0 : 1;
}

// Queue the genuine child's final bytes and its exit before dispatching any
// further report notifier, so only the exit-time drain can read them.
// "late" first dispatches the unlock report, then queues data after it.
static int finishWithQueuedReport(Supervisor &supervisor, const QString &mode)
{
    QStringList outcomes;
    QObject observer;
    QObject::connect(&supervisor, &Supervisor::EpisodeStateChanged, &observer,
                     [&](const QString &outcome) { outcomes.append(outcome); });
    const auto proceed = [](const char *name) {
        return QFile(qEnvironmentVariable("RELEASE_CASE") + QLatin1Char('/') + QLatin1String(name))
            .open(QIODevice::WriteOnly);
    };
    supervisor.start();
    if (!confirmBeforeProcessStarted(supervisor) || !proceed("token")) return 1;
    if (mode == QStringLiteral("late")) {
        // Creation order: channel listener, this attempt's report, recovery.
        const auto notifiers = supervisor.findChildren<QSocketNotifier *>(Qt::FindDirectChildrenOnly);
        if (notifiers.size() < 2 || !deliverReadable(notifiers.at(1)) || !proceed("extra")) return 1;
    }
    auto *child = supervisor.findChild<QProcess *>(Qt::FindDirectChildrenOnly);
    if (!child || !child->waitForFinished(5000)) return 1;
    QTextStream(stdout) << outcomes.join(QLatin1Char(',')) << Qt::endl;
    return 0;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    Supervisor supervisor(sessionSocketPath());
    auto bus = QDBusConnection::sessionBus();
    if (!bus.registerObject(QString::fromLatin1(SUPERVISOR_OBJECT_PATH), &supervisor,
                            QDBusConnection::ExportScriptableSlots | QDBusConnection::ExportScriptableSignals)
        || !bus.registerService(supervisorServiceName(sessionSocketPath())))
        return 1;
    if (app.arguments().contains(QStringLiteral("--finish-before-report")))
        return finishBeforeReportNotifiers(supervisor);
    if (const auto mode = app.arguments().indexOf(QStringLiteral("--queued-report")); mode > 0)
        return finishWithQueuedReport(supervisor, app.arguments().value(mode + 1));
    supervisor.start();
    if (!confirmBeforeProcessStarted(supervisor)) {
        qCritical("The genuine locker report was not accepted before QProcess::started");
        return 1;
    }
    QDeadlineTimer deadline(10000);
    while (supervisor.State() != QStringLiteral("ended") && supervisor.State() != QStringLiteral("failed")) {
        if (deadline.hasExpired()) return 1;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(1);
    }
    QDeadlineTimer terminal(1000);
    while (!terminal.hasExpired()) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(1);
    }
    return 0;
}
