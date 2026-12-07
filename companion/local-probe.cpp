#include "local-probe.h"
#include "poster-format.h"
#include <QJsonDocument>
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>

namespace Aerial {
LocalProbe::LocalProbe(const QString &executable, QObject *parent) : QObject(parent), executable(executable)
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
    closePosterPipe();
}

void LocalProbe::start(int ownedReadOnlyFd)
{
    file = ownedReadOnlyFd;
    if (file < 0) { settle(false); return; }
    int posterOutput = -1;
    int posterPipe[2];
    if (pipe2(posterPipe, O_CLOEXEC) == 0) {
        // Keep the source of dup2 outside the two fixed child descriptor slots.
        posterOutput = fcntl(posterPipe[1], F_DUPFD_CLOEXEC, 5);
        close(posterPipe[1]);
        const auto flags = fcntl(posterPipe[0], F_GETFL);
        if (posterOutput < 0 || flags < 0 || fcntl(posterPipe[0], F_SETFL, flags | O_NONBLOCK) < 0) {
            close(posterPipe[0]);
            if (posterOutput >= 0) close(posterOutput);
            posterOutput = -1;
        } else {
            posterRead = posterPipe[0];
            posterNotifier = new QSocketNotifier(posterRead, QSocketNotifier::Read, this);
            connect(posterNotifier, &QSocketNotifier::activated, this, &LocalProbe::drainPoster);
        }
    }
    child.setChildProcessModifier([fd = file, posterOutput] {
        if (dup2(fd, 3) < 0 || fcntl(3, F_SETFD, 0) < 0) _exit(1);
        if (posterOutput >= 0 && dup2(posterOutput, 4) < 0) _exit(1);
    });
    deadline.start(15000);
    child.start(executable, {});
    if (posterOutput >= 0) close(posterOutput);
}

void LocalProbe::closePosterPipe()
{
    if (posterNotifier) {
        posterNotifier->setEnabled(false);
        posterNotifier->deleteLater();
        posterNotifier = nullptr;
    }
    if (posterRead >= 0) { close(posterRead); posterRead = -1; }
}

void LocalProbe::drainPoster()
{
    char buffer[8192];
    while (posterRead >= 0) {
        if (posterBytes.size() == maximumPosterBytes) { closePosterPipe(); break; }
        const auto count = read(posterRead, buffer, std::min<qsizetype>(sizeof(buffer), maximumPosterBytes - posterBytes.size()));
        if (count > 0) { posterBytes.append(buffer, count); continue; }
        if (count < 0 && errno == EINTR) continue;
        if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
        closePosterPipe();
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
    drainPoster();
    closePosterPipe();
    if (file >= 0) { close(file); file = -1; }
    if (success) output = QJsonDocument::fromJson(bytes).object();
    if (!output.value("initialFrameDecoded").toBool()) output = {};
    emit finished();
}
}

#include "local-probe.moc"
