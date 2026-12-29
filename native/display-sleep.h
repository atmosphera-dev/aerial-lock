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

enum class DisplayRequestOutcome { Accepted, Refused, Unknown };
DisplayRequestOutcome classifyDisplayRequest(bool sent, bool answered, bool accepted);

// Issues one compositor action. Actual output state still comes from OutputPower.
class DisplaySleep : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool asleep READ asleep NOTIFY asleepChanged)
    Q_PROPERTY(bool pending READ pending NOTIFY pendingChanged)
public:
    explicit DisplaySleep(QObject *parent = nullptr);
    ~DisplaySleep() override;
    Q_INVOKABLE bool requestSleep();
    Q_INVOKABLE void requestWake();
    Q_INVOKABLE void adoptSleep();
    Q_INVOKABLE void releaseSleep();
    bool asleep() const { return sleeping; }
    bool pending() const { return socket || process; }

signals:
    void asleepChanged();
    void pendingChanged();

private:
    void setAsleep(bool value);
    void beginWake();
    void completeRequest(DisplayRequestOutcome outcome = DisplayRequestOutcome::Accepted, const char *error = nullptr);
    void startSocket(const QString &path);
    void finishSocket(const char *error = nullptr, bool answered = false);
    bool startProcess(SleepTarget::Kind kind);
    void runNextCommand();
    void finishProcess(const char *error, DisplayRequestOutcome outcome = DisplayRequestOutcome::Refused);
    void stopProcess();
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
    bool sleeping = false;
    bool waking = false;
    bool wakePending = false;
    bool requestSent = false;
};

}
