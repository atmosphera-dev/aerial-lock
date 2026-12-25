#pragma once

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QProcessEnvironment>
#include <QStringList>
#include <QTimer>

class QLocalSocket;
class QProcess;

namespace Aerial {

struct SleepTarget {
    enum Kind { None, Niri, Hyprland, Sway };
    Kind kind;
    QString socketPath;
};

SleepTarget selectSleepTarget(const QProcessEnvironment &env);

// Issues one compositor action. Actual output state still comes from OutputPower.
class DisplaySleep : public QObject {
    Q_OBJECT
public:
    explicit DisplaySleep(QObject *parent = nullptr);
    ~DisplaySleep() override;
    Q_INVOKABLE bool requestSleep();

private:
    void startSocket(const QString &path);
    void finishSocket(const char *error = nullptr);
    bool startProcess(SleepTarget::Kind kind);
    void runNextCommand();
    void finishProcess(const char *error = nullptr);
    void reportFailure(const char *reason);
    void expire();

    QElapsedTimer lastRequest;
    QTimer deadline;
    QLocalSocket *socket = nullptr;
    QProcess *process = nullptr;
    SleepTarget::Kind commandKind = SleepTarget::None;
    QString executable;
    QList<QStringList> commands;
    bool failureLogged = false;
};

}
