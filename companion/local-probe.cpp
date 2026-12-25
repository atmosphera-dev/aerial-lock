#include "local-probe.h"
#include "poster-format.h"
#include "../common/still-record.h"
#include <QJsonDocument>
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>

namespace Aerial {
LocalProbe::LocalProbe(const QString &executable, QObject *parent)
    : QObject(parent), executable(executable), child(new QProcess(this)),
      posterPipe{maximumPosterBytes}, stillPipe{maximumStillBytes}
{
    deadline.setSingleShot(true);
    connect(&deadline, &QTimer::timeout, this, &LocalProbe::cancel);
    child->setStandardInputFile(QProcess::nullDevice());
    child->setStandardErrorFile(QProcess::nullDevice());
    // Without UseVFork, a child modifier makes Qt fork a worker that waits for
    // a go-ahead. If this process dies first, the worker waits forever and
    // keeps every inherited lock. The modifier below only makes system calls.
    child->setUnixProcessParameters({QProcess::UnixProcessFlag::CloseFileDescriptors
                                     | QProcess::UnixProcessFlag::UseVFork, 6});
    connect(child, &QProcess::readyReadStandardOutput, this, &LocalProbe::drainOutput);
    connect(child, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) settle(false);
    });
    connect(child, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        drainOutput();
        settle(code == 0 && status == QProcess::NormalExit);
    });
}

LocalProbe::~LocalProbe()
{
    if (child->state() != QProcess::NotRunning) {
        // QProcess destruction waits on the child. Let the event dispatcher
        // reap a cancelled worker even if its owner has already gone away.
        disconnect(child, nullptr, this, nullptr);
        child->setParent(nullptr);
        connect(child, &QProcess::stateChanged, child, [process = child](QProcess::ProcessState state) {
            if (state == QProcess::NotRunning) process->deleteLater();
        });
        child->kill();
    }
    if (file >= 0) close(file);
    closeImagePipe(posterPipe);
    closeImagePipe(stillPipe);
}

void LocalProbe::start(int ownedReadOnlyFd, Mode probeMode, double startSec, double endSec)
{
    mode = probeMode;
    file = ownedReadOnlyFd;
    if (file < 0) { settle(false); return; }
    const int input = fcntl(file, F_DUPFD_CLOEXEC, 6);
    if (input < 0) { settle(false); return; }
    const int posterOutput = mode == Mode::Inspect ? openImagePipe(posterPipe) : -1;
    const int stillOutput = mode != Mode::Duration ? openImagePipe(stillPipe) : -1;
    child->setChildProcessModifier([input, posterOutput, stillOutput] {
        if (dup2(input, 3) < 0) _exit(1);
        if (posterOutput < 0) close(4);
        else if (dup2(posterOutput, 4) < 0) _exit(1);
        if (stillOutput < 0) close(5);
        else if (dup2(stillOutput, 5) < 0) _exit(1);
    });
    QStringList arguments;
    switch (mode) {
    case Mode::Inspect: deadline.start(15000); break;
    case Mode::Duration: arguments = {"--duration-only"}; deadline.start(3000); break;
    case Mode::Frame:
        arguments = {"--frame-at", QString::number(startSec, 'g', 17), QString::number(endSec, 'g', 17)};
        deadline.start(5000);
        break;
    }
    child->start(executable, arguments);
    close(input);
    if (posterOutput >= 0) close(posterOutput);
    if (stillOutput >= 0) close(stillOutput);
}

void LocalProbe::drainOutput()
{
    const auto chunk = child->readAllStandardOutput();
    if (chunk.size() > 4096 - bytes.size()) {
        cancelled = true;
        if (child->state() != QProcess::NotRunning) child->kill();
        return;
    }
    bytes += chunk;
}

int LocalProbe::openImagePipe(ImagePipe &pipe)
{
    int ends[2];
    if (pipe2(ends, O_CLOEXEC) != 0) return -1;
    // Keep the source of dup2 outside the fixed child descriptor slots.
    const int output = fcntl(ends[1], F_DUPFD_CLOEXEC, 6);
    close(ends[1]);
    const auto flags = fcntl(ends[0], F_GETFL);
    if (output < 0 || flags < 0 || fcntl(ends[0], F_SETFL, flags | O_NONBLOCK) < 0) {
        close(ends[0]);
        if (output >= 0) close(output);
        return -1;
    }
    pipe.readFd = ends[0];
    pipe.notifier = new QSocketNotifier(pipe.readFd, QSocketNotifier::Read, this);
    connect(pipe.notifier, &QSocketNotifier::activated, this, [this, &pipe] { drainImagePipe(pipe); });
    return output;
}

void LocalProbe::closeImagePipe(ImagePipe &pipe)
{
    if (pipe.notifier) {
        pipe.notifier->setEnabled(false);
        pipe.notifier->deleteLater();
        pipe.notifier = nullptr;
    }
    if (pipe.readFd >= 0) { close(pipe.readFd); pipe.readFd = -1; }
}

void LocalProbe::drainImagePipe(ImagePipe &pipe)
{
    char buffer[8192];
    while (pipe.readFd >= 0) {
        if (pipe.bytes.size() == pipe.limit) { closeImagePipe(pipe); break; }
        const auto count = read(pipe.readFd, buffer, std::min<qsizetype>(sizeof(buffer), pipe.limit - pipe.bytes.size()));
        if (count > 0) { pipe.bytes.append(buffer, count); continue; }
        if (count < 0 && errno == EINTR) continue;
        if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
        closeImagePipe(pipe);
    }
}

void LocalProbe::cancel()
{
    if (terminal) return;
    cancelled = true;
    if (child->state() == QProcess::NotRunning) settle(false);
    else child->kill(); // Only our isolated media worker, never the locker.
}

void LocalProbe::settle(bool success)
{
    if (terminal) return;
    terminal = true; deadline.stop();
    drainImagePipe(posterPipe);
    drainImagePipe(stillPipe);
    closeImagePipe(posterPipe);
    closeImagePipe(stillPipe);
    if (file >= 0) { close(file); file = -1; }
    if (success && !cancelled) output = QJsonDocument::fromJson(bytes).object();
    if (mode == Mode::Inspect && !output.value("initialFrameDecoded").toBool()) output = {};
    emit finished();
}
}

#include "local-probe.moc"
