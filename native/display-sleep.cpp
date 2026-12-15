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
    const auto executable = QStandardPaths::findExecutable(
        hyprland ? QStringLiteral("hyprctl") : QStringLiteral("swaymsg"));
    if (executable.isEmpty()) {
        reportFailure(hyprland ? "hyprctl not found" : "swaymsg not found");
        return false;
    }
    const QStringList arguments = hyprland ? QStringList{"dispatch", "dpms", "off"}
                                          : QStringList{"--", "output", "*", "power", "off"};
    process = new QProcess(this);
    process->setStandardOutputFile(QProcess::nullDevice());
    process->setStandardErrorFile(QProcess::nullDevice());
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finishProcess("compositor command failed to start");
    });
    connect(process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        finishProcess(status == QProcess::NormalExit && code == 0 ? nullptr : "compositor command failed");
    });
    deadline.start(deadlineMs);
    process->start(executable, arguments);
    return true;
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
