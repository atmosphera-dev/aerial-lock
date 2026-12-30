#include "system-monitor-sleep.h"
#include "idle-tool-config.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <unistd.h>

namespace Aerial {
namespace {
std::optional<QByteArray> processFile(const QString &path)
{
    constexpr qint64 limit = 1024 * 1024;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const auto bytes = file.read(limit + 1);
    return bytes.size() <= limit && file.error() == QFile::NoError ? std::optional(bytes) : std::nullopt;
}

QString waylandSocketPath(const QProcessEnvironment &environment)
{
    auto display = environment.value("WAYLAND_DISPLAY");
    if (display.isEmpty()) {
        if (environment.contains("WAYLAND_SOCKET")) return {};
        display = "wayland-0";
    }
    if (QDir::isRelativePath(display)) {
        const auto runtime = environment.value("XDG_RUNTIME_DIR");
        if (runtime.isEmpty()) return {};
        display = QDir(runtime).filePath(display);
    }
    return QDir::cleanPath(display);
}
}

QList<IdleToolProcess> runningIdleTools(const QString &procRoot, uint uid, const QProcessEnvironment &scanner)
{
    QList<IdleToolProcess> result;
    const auto scannerSocket = waylandSocketPath(scanner);
    if (scannerSocket.isEmpty() && !scanner.contains("WAYLAND_SOCKET")) return result;
    const QSet<QString> names{"swayidle", "hypridle", "qs", "quickshell", ".quickshell-wrapped", ".qs-wrapped",
        "noctalia", "noctalia-shell", ".noctalia-shell-wrapped", "caelestia-shell", ".caelestia-shell-wrapped"};
    for (const auto &entry : QDir(procRoot).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        bool pid = false;
        entry.fileName().toUInt(&pid);
        if (!pid || entry.ownerId() != uid) continue;
        const auto cmdline = processFile(entry.filePath() + "/cmdline");
        if (!cmdline || cmdline->isEmpty()) continue;
        auto raw = cmdline->split('\0');
        if (cmdline->endsWith('\0')) raw.removeLast();
        const auto name = QFileInfo(QString::fromUtf8(raw.takeFirst())).fileName();
        if (!names.contains(name)) continue;
        const auto environ = processFile(entry.filePath() + "/environ");
        if (!environ) continue;
        QProcessEnvironment env;
        for (const auto &item : environ->split('\0')) {
            const auto equal = item.indexOf('=');
            if (equal > 0) env.insert(QString::fromUtf8(item.left(equal)), QString::fromUtf8(item.mid(equal + 1)));
        }
        const auto socket = waylandSocketPath(env);
        if (socket.isEmpty() && !env.contains("WAYLAND_SOCKET")) continue;
        // Inherited-fd sessions have no known display path. Keep accepting
        // those observations, but compare every pair of known socket paths.
        if (!socket.isEmpty() && !scannerSocket.isEmpty() && socket != scannerSocket) continue;
        QStringList arguments;
        for (const auto &arg : raw) arguments.append(QString::fromUtf8(arg));
        result.append({name, arguments, env});
    }
    return result;
}

std::optional<SystemMonitorSleep> findSystemMonitorSleep(const QList<IdleToolProcess> &processes, bool onBattery)
{
    struct Tool { const char *name; const char *display; int (*parse)(const IdleToolProcess &, bool); };
    static const Tool tools[]{
        {"swayidle", "swayidle", IdleToolConfig::swayidle}, {"hypridle", "hypridle", IdleToolConfig::hypridle},
        {"atmosphera", "Atmosphera", IdleToolConfig::atmosphera}, {"noctalia", "Noctalia", IdleToolConfig::legacyNoctalia},
        {"noctalia-native", "Noctalia", IdleToolConfig::noctalia}, {"dms", "DankMaterialShell", IdleToolConfig::dank},
        {"caelestia", "Caelestia", IdleToolConfig::caelestia}
    };
    for (const auto &process : processes) {
        const auto name = IdleToolConfig::identify(process);
        for (const auto &tool : tools) {
            if (name != QLatin1String(tool.name)) continue;
            const auto seconds = tool.parse(process, onBattery);
            if (seconds > 0) return SystemMonitorSleep{QLatin1String(tool.display), seconds};
        }
    }
    return {};
}

std::optional<SystemMonitorSleep> scanSystemMonitorSleep(bool onBattery)
{
    return findSystemMonitorSleep(runningIdleTools("/proc", getuid(), QProcessEnvironment::systemEnvironment()), onBattery);
}
}
