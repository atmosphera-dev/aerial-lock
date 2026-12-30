#include "display-sleep.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QStandardPaths>
#include <utility>

namespace Aerial {
namespace {
constexpr int cooldownMs = 500;
constexpr int deadlineMs = 2000;
constexpr char niriRequest[] = "{\"Action\":{\"PowerOffMonitors\":{}}}\n";

// Alternatives, tried in order until the compositor accepts one.
QList<QStringList> displayCommands(SleepTarget::Kind kind, bool waking) {
    const auto action = waking ? QStringLiteral("on") : QStringLiteral("off");
    switch (kind) {
    case SleepTarget::Hyprland:
        // The form follows the running config's language: Lua (from 0.55, the
        // only one from 0.57) or hyprlang. Each refuses the other's form.
        return {QStringList{"dispatch", "hl.dsp.dpms({ action = \"" + action + "\" })"},
                QStringList{"dispatch", "dpms", action}};
    case SleepTarget::Sway:
        return {QStringList{"--", "output", "*", "power", action}};
    case SleepTarget::Niri:
    case SleepTarget::None:
        break;
    }
    return {};
}

// Null if the compositor accepted the command. hyprctl can exit 0 after a
// refusal, so only the compositor's own reply counts there.
const char *commandError(SleepTarget::Kind kind, bool exitedZero, const QByteArray &reply) {
    if (kind == SleepTarget::Hyprland)
        return exitedZero && reply.trimmed() == "ok" ? nullptr : "Hyprland did not accept the request";
    return exitedZero ? nullptr : "compositor command failed";
}

DisplayRequestOutcome commandOutcome(SleepTarget::Kind kind, bool started, bool completed,
                                    int code, const QByteArray &reply, const QByteArray &diagnostic) {
    // These are the clients' pre-write failures, not compositor replies.
    const bool neverSent = kind == SleepTarget::Hyprland ? code >= 1 && code <= 4
        : diagnostic.contains("Unable to open Unix socket") || diagnostic.contains("Unable to connect to ");
    const bool sent = started && !(completed && neverSent);
    // swaymsg reserves 2 for a negative command reply and 1 for transport errors.
    // hyprctl returns 0/7 for replies, 5/6 for write/read failures. A silent
    // disconnect is not a refusal even when hyprctl exits successfully.
    const bool answered = completed && (kind == SleepTarget::Hyprland
        ? (code == 0 || code == 7) && !reply.trimmed().isEmpty()
        : code == 0 || code == 2);
    return classifyDisplayRequest(sent, answered, !commandError(kind, code == 0, reply));
}
}

DisplayRequestOutcome classifyDisplayRequest(bool sent, bool answered, bool accepted) {
    if (!sent)
        return DisplayRequestOutcome::Refused;
    if (!answered)
        return DisplayRequestOutcome::Unknown;
    return accepted ? DisplayRequestOutcome::Accepted : DisplayRequestOutcome::Refused;
}

DisplaySleep::DisplaySleep(QObject *parent) : QObject(parent) {
    deadline.setSingleShot(true);
    deadline.setTimerType(Qt::PreciseTimer);
    connect(&deadline, &QTimer::timeout, this, &DisplaySleep::expire);
}

DisplaySleep::~DisplaySleep() {
    stopProcess();
}

void DisplaySleep::stopProcess() {
    auto *child = std::exchange(process, nullptr);
    if (!child)
        return;
    // QProcess's destructor waits for a running child. Let normal process
    // retirement reap a cancelled request without holding up lock release.
    child->disconnect(this);
    child->setParent(nullptr);
    if (child->state() == QProcess::NotRunning) {
        child->deleteLater();
        return;
    }
    connect(child, &QProcess::stateChanged, child, [child](QProcess::ProcessState state) {
        if (state == QProcess::NotRunning)
            child->deleteLater();
    });
    child->kill();
}

bool DisplaySleep::requestSleep() {
    if (socket || process || (lastRequest.isValid() && !lastRequest.hasExpired(cooldownMs)))
        return false;
    lastRequest.start();
    waking = false;
    const auto target = selectSleepTarget(QProcessEnvironment::systemEnvironment());
    switch (target.kind) {
    case SleepTarget::Niri:
        startSocket(target.socketPath);
        return true;
    case SleepTarget::Hyprland:
    case SleepTarget::Sway:
        return startProcess(target.kind);
    case SleepTarget::None:
        reportFailure("unsupported compositor");
        return false;
    }
    return false;
}

void DisplaySleep::setAsleep(bool value) {
    if (sleeping == value)
        return;
    sleeping = value;
    emit asleepChanged();
}

void DisplaySleep::adoptSleep() {
    setAsleep(true);
}

void DisplaySleep::releaseSleep() {
    const bool hadPending = pending();
    const bool needsWake = sleeping || hadPending;
    deadline.stop();
    if (auto *cancelled = std::exchange(socket, nullptr)) {
        cancelled->disconnect(this);
        cancelled->abort();
        cancelled->deleteLater();
    }
    stopProcess();
    commands.clear();
    waking = false;
    wakePending = false;
    niriWakeRequired = false;
    // Clear ownership before notifications: duplicate/reentrant release paths
    // must not send another wake. Arming alone has no native request to undo.
    setAsleep(false);
    if (needsWake) {
        const auto target = selectSleepTarget(QProcessEnvironment::systemEnvironment());
        const auto wakeCommands = displayCommands(target.kind, true);
        if (!wakeCommands.isEmpty()) {
            QProcess wake;
            wake.setProgram(QStandardPaths::findExecutable(
                target.kind == SleepTarget::Hyprland ? QStringLiteral("hyprctl") : QStringLiteral("swaymsg")));
            wake.setStandardInputFile(QProcess::nullDevice());
            wake.setStandardOutputFile(QProcess::nullDevice());
            wake.setStandardErrorFile(QProcess::nullDevice());
            // Both Hyprland forms are safe to dispatch without waiting: each
            // config language refuses the other. Detached children survive
            // both this object's destruction and the locker's immediate exit.
            for (const auto &arguments : wakeCommands) {
                wake.setArguments(arguments);
                if (wake.program().isEmpty() || !wake.startDetached())
                    reportFailure("cannot start detached monitor wake");
            }
        }
        // niri restores the monitors itself when the secure lock is released.
    }
    if (hadPending)
        emit pendingChanged();
}

void DisplaySleep::requestWake() {
    if (socket || process) {
        wakePending = true;
        return;
    }
    if (sleeping)
        beginWake();
}

void DisplaySleep::beginWake() {
    waking = true;
    const auto target = selectSleepTarget(QProcessEnvironment::systemEnvironment());
    switch (target.kind) {
    case SleepTarget::Niri:
        // Input after an accepted sleep wakes niri itself. Input queued before
        // "off" completed, or an unknown result, needs an explicit reversal.
        if (niriWakeRequired)
            startSocket(target.socketPath);
        else
            completeRequest();
        break;
    case SleepTarget::Hyprland:
    case SleepTarget::Sway:
        startProcess(target.kind);
        break;
    case SleepTarget::None:
        completeRequest(DisplayRequestOutcome::Refused, "unsupported compositor");
        break;
    }
}

void DisplaySleep::completeRequest(DisplayRequestOutcome outcome, const char *error) {
    // Clear the old request state before notifying: consumers can request the
    // next action synchronously from asleepChanged.
    const bool wasWaking = std::exchange(waking, false);
    const bool queued = std::exchange(wakePending, false);
    // Publish the wake requirement before asleepChanged: a consumer can request
    // wake reentrantly from that notification.
    if (!wasWaking)
        niriWakeRequired = queued || outcome == DisplayRequestOutcome::Unknown;
    else if (outcome == DisplayRequestOutcome::Accepted)
        niriWakeRequired = false;
    if (error)
        reportFailure(error);
    if (outcome == DisplayRequestOutcome::Accepted)
        setAsleep(!wasWaking);
    else if (!wasWaking && outcome == DisplayRequestOutcome::Unknown)
        setAsleep(true); // The compositor may have applied "off" before losing its reply.
    // An input during sleep wins even when the sleep failed or timed out.
    // An input during a failed wake retries; an accepted wake needs no repeat.
    // A notification consumer may already have started that wake.
    if (queued && (!wasWaking || sleeping) && !socket && !process)
        beginWake();
    emit pendingChanged();
}

void DisplaySleep::startSocket(const QString &path) {
    requestSent = false;
    socket = new QLocalSocket(this);
    connect(socket, &QLocalSocket::connected, this, [this] {
        const QByteArray request = waking ? "{\"Action\":{\"PowerOnMonitors\":{}}}\n" : niriRequest;
        const auto written = socket->write(request);
        requestSent = written > 0;
        if (written != request.size())
            finishSocket("cannot send niri request");
    });
    connect(socket, &QLocalSocket::readyRead, this, [this] {
        if (!socket->canReadLine())
            return;
        const auto reply = QJsonDocument::fromJson(socket->readLine()).object();
        finishSocket(reply.value(QStringLiteral("Ok")) == QStringLiteral("Handled")
                    ? nullptr : "niri rejected the request", true);
    });
    connect(socket, &QLocalSocket::errorOccurred, this, [this] {
        finishSocket("niri socket failed");
    });
    socket->setReadBufferSize(4096);
    deadline.start(deadlineMs);
    emit pendingChanged();
    socket->connectToServer(path);
}

void DisplaySleep::finishSocket(const char *error, bool answered) {
    auto *finished = std::exchange(socket, nullptr);
    deadline.stop();
    finished->disconnect(this);
    finished->disconnectFromServer();
    finished->deleteLater();
    completeRequest(classifyDisplayRequest(requestSent, answered, !error), error);
}

bool DisplaySleep::startProcess(SleepTarget::Kind kind) {
    const bool hyprland = kind == SleepTarget::Hyprland;
    executable = QStandardPaths::findExecutable(
        hyprland ? QStringLiteral("hyprctl") : QStringLiteral("swaymsg"));
    if (executable.isEmpty()) {
        completeRequest(DisplayRequestOutcome::Refused, hyprland ? "hyprctl not found" : "swaymsg not found");
        return false;
    }
    commandKind = kind;
    commands = displayCommands(kind, waking);
    deadline.start(deadlineMs); // for all alternatives together
    runNextCommand();
    emit pendingChanged();
    return true;
}

void DisplaySleep::runNextCommand() {
    requestSent = false;
    process = new QProcess(this);
    // A started client may dispatch before it crashes or is killed. In contrast,
    // FailedToStart proves that no request could have reached the compositor.
    connect(process, &QProcess::started, this, [this] { requestSent = true; });
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finishProcess("compositor command failed to start");
    });
    connect(process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        const auto reply = process->readAllStandardOutput();
        const auto *error = commandError(commandKind, status == QProcess::NormalExit && code == 0,
                                         reply);
        const auto outcome = commandOutcome(commandKind, requestSent,
            status == QProcess::NormalExit && deadline.isActive(), code, reply, process->readAllStandardError());
        // Once the deadline has passed nothing would bound another command.
        // An unanswered alternative may already have applied the action: do not
        // let a later alternative erase that uncertainty.
        if (outcome == DisplayRequestOutcome::Refused && deadline.isActive() && !commands.isEmpty()) {
            process->deleteLater();
            runNextCommand();
            return;
        }
        finishProcess(error, outcome);
    });
    process->start(executable, commands.takeFirst());
}

void DisplaySleep::finishProcess(const char *error, DisplayRequestOutcome outcome) {
    auto *finished = std::exchange(process, nullptr);
    deadline.stop();
    finished->deleteLater();
    completeRequest(outcome, error);
}

void DisplaySleep::reportFailure(const char *reason) {
    if (!failureLogged) {
        failureLogged = true;
        qWarning("DisplaySleep: %s", reason);
    }
}

void DisplaySleep::expire() {
    if (socket)
        finishSocket("niri request timed out");
    else if (process) {
        reportFailure("compositor command timed out");
        process->kill();
    }
}

}
