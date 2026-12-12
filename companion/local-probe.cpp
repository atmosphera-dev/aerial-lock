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
    : QObject(parent), executable(executable), posterPipe{maximumPosterBytes}, stillPipe{maximumStillBytes}
{
    deadline.setSingleShot(true);
    connect(&deadline, &QTimer::timeout, this, &LocalProbe::cancel);
    child.setStandardInputFile(QProcess::nullDevice());
    child.setStandardErrorFile(QProcess::nullDevice());
    connect(&child, &QProcess::readyReadStandardOutput, this, [this] {
        bytes += child.readAllStandardOutput();
        if (bytes.size() > 4096) cancel();
    });
    connect(&child, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) settle(false);
    });
    connect(&child, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        bytes += child.readAllStandardOutput();
        settle(code == 0 && status == QProcess::NormalExit && bytes.size() <= 4096);
    });
}

LocalProbe::~LocalProbe()
{
    disconnect(&child, nullptr, this, nullptr);
    if (child.state() != QProcess::NotRunning) { child.kill(); child.waitForFinished(1000); }
    if (file >= 0) close(file);
    closeImagePipe(posterPipe);
    closeImagePipe(stillPipe);
}

void LocalProbe::start(int ownedReadOnlyFd)
{
    file = ownedReadOnlyFd;
    if (file < 0) { settle(false); return; }
    const int posterOutput = openImagePipe(posterPipe);
    const int stillOutput = openImagePipe(stillPipe);
    child.setChildProcessModifier([fd = file, posterOutput, stillOutput] {
        if (dup2(fd, 3) < 0 || fcntl(3, F_SETFD, 0) < 0) _exit(1);
        if (posterOutput >= 0 && dup2(posterOutput, 4) < 0) _exit(1);
        if (stillOutput >= 0 && dup2(stillOutput, 5) < 0) _exit(1);
    });
    deadline.start(15000);
    child.start(executable, {});
    if (posterOutput >= 0) close(posterOutput);
    if (stillOutput >= 0) close(stillOutput);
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
    if (child.state() == QProcess::NotRunning) settle(false);
    else child.kill(); // Only our isolated media worker, never the locker.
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
    if (success) output = QJsonDocument::fromJson(bytes).object();
    if (!output.value("initialFrameDecoded").toBool()) output = {};
    emit finished();
}
}

#include "local-probe.moc"
