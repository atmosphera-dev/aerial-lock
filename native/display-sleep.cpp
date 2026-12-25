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
QList<QStringList> sleepCommands(SleepTarget::Kind kind) {
    switch (kind) {
    case SleepTarget::Hyprland:
        // The form follows the running config's language: Lua (from 0.55, the
        // only one from 0.57) or hyprlang. Each refuses the other's form.
        return {QStringList{"dispatch", "hl.dsp.dpms({ action = \"off\" })"},
                QStringList{"dispatch", "dpms", "off"}};
    case SleepTarget::Sway:
        return {QStringList{"--", "output", "*", "power", "off"}};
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
}

SleepTarget selectSleepTarget(const QProcessEnvironment &env) {
    const auto niri = env.value(QStringLiteral("NIRI_SOCKET"));
    if (!niri.isEmpty()) return {SleepTarget::Niri, niri};
    if (!env.value(QStringLiteral("HYPRLAND_INSTANCE_SIGNATURE")).isEmpty())
        return {SleepTarget::Hyprland, {}};
    if (!env.value(QStringLiteral("SWAYSOCK")).isEmpty()) return {SleepTarget::Sway, {}};
    return {SleepTarget::None, {}};
}

DisplaySleep::DisplaySleep(QObject *parent) : QObject(parent) {
    deadline.setSingleShot(true);
    deadline.setTimerType(Qt::PreciseTimer);
    connect(&deadline, &QTimer::timeout, this, &DisplaySleep::expire);
}

DisplaySleep::~DisplaySleep() {
    if (!process || process->state() == QProcess::NotRunning)
        return;
    // QProcess's destructor waits for a running child. Let normal process
    // retirement reap it asynchronously even if this lock is being released.
    process->disconnect(this);
    process->setParent(nullptr);
    connect(process, &QProcess::stateChanged, process, [child = process](QProcess::ProcessState state) {
        if (state == QProcess::NotRunning)
            child->deleteLater();
    });
    process->kill();
}

bool DisplaySleep::requestSleep() {
    if (socket || process || (lastRequest.isValid() && !lastRequest.hasExpired(cooldownMs)))
        return false;
    lastRequest.start();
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

void DisplaySleep::startSocket(const QString &path) {
    socket = new QLocalSocket(this);
    connect(socket, &QLocalSocket::connected, this, [this] {
        if (socket->write(niriRequest, sizeof(niriRequest) - 1) != sizeof(niriRequest) - 1)
            finishSocket("cannot send niri request");
    });
    connect(socket, &QLocalSocket::readyRead, this, [this] {
        if (!socket->canReadLine())
            return;
        const auto reply = QJsonDocument::fromJson(socket->readLine()).object();
        finishSocket(reply.value(QStringLiteral("Ok")) == QStringLiteral("Handled")
                    ? nullptr : "niri rejected the request");
    });
    connect(socket, &QLocalSocket::errorOccurred, this, [this] {
        finishSocket("niri socket failed");
    });
    socket->setReadBufferSize(4096);
    deadline.start(deadlineMs);
    socket->connectToServer(path);
}

void DisplaySleep::finishSocket(const char *error) {
    auto *finished = std::exchange(socket, nullptr);
    deadline.stop();
    finished->disconnect(this);
    finished->disconnectFromServer();
    finished->deleteLater();
    if (error)
        reportFailure(error);
}

bool DisplaySleep::startProcess(SleepTarget::Kind kind) {
    const bool hyprland = kind == SleepTarget::Hyprland;
    executable = QStandardPaths::findExecutable(
        hyprland ? QStringLiteral("hyprctl") : QStringLiteral("swaymsg"));
    if (executable.isEmpty()) {
        reportFailure(hyprland ? "hyprctl not found" : "swaymsg not found");
        return false;
    }
    commandKind = kind;
    commands = sleepCommands(kind);
    deadline.start(deadlineMs); // for all alternatives together
    runNextCommand();
    return true;
}

void DisplaySleep::runNextCommand() {
    process = new QProcess(this);
    process->setStandardErrorFile(QProcess::nullDevice());
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finishProcess("compositor command failed to start");
    });
    connect(process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        const auto *error = commandError(commandKind, status == QProcess::NormalExit && code == 0,
                                         process->readAllStandardOutput());
        // Once the deadline has passed nothing would bound another command.
        if (error && deadline.isActive() && !commands.isEmpty()) {
            process->deleteLater();
            runNextCommand();
            return;
        }
        finishProcess(error);
    });
    process->start(executable, commands.takeFirst());
}

void DisplaySleep::finishProcess(const char *error) {
    auto *finished = std::exchange(process, nullptr);
    deadline.stop();
    finished->deleteLater();
    if (error)
        reportFailure(error);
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
