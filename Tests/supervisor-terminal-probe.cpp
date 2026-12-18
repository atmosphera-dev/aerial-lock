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

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    Supervisor supervisor(sessionSocketPath());
    auto bus = QDBusConnection::sessionBus();
    if (!bus.registerObject(QString::fromLatin1(SUPERVISOR_OBJECT_PATH), &supervisor,
                            QDBusConnection::ExportScriptableSlots | QDBusConnection::ExportScriptableSignals)
        || !bus.registerService(supervisorServiceName(sessionSocketPath())))
        return 1;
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
