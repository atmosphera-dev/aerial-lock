#pragma once

#include <QJsonObject>
#include <QList>
#include <QProcessEnvironment>
#include <QStringList>
#include <optional>

namespace Aerial {

struct SystemMonitorSleep { QString tool; int seconds = 0; };
struct IdleToolProcess {
    QString name;
    QStringList arguments;
    QProcessEnvironment environment;
};
QList<IdleToolProcess> runningIdleTools(const QString &procRoot, uint uid, const QProcessEnvironment &scanner);
bool turnsMonitorsOff(const QString &command);
std::optional<SystemMonitorSleep> findSystemMonitorSleep(const QList<IdleToolProcess> &processes, bool onBattery);
std::optional<SystemMonitorSleep> scanSystemMonitorSleep(bool onBattery);

namespace MonitorSleepParsing {
int swayidle(const QStringList &arguments, const QString &contents);
int hypridle(const QString &contents);
int shellIdle(const QJsonObject &settings);
int dank(const QJsonObject &settings, bool onBattery);
int caelestia(const QJsonObject &settings);
}
}
