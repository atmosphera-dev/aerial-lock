#pragma once
#include <QJsonObject>
#include <QProcess>
#include <QSocketNotifier>
#include <QTimer>

namespace Aerial {
class LocalProbe : public QObject {
    Q_OBJECT
public:
    explicit LocalProbe(const QString &executable, QObject *parent = nullptr);
    ~LocalProbe();
    void start(int ownedReadOnlyFd);
    void cancel();
    QJsonObject result() const { return output; }
    QByteArray poster() const { return output.value("poster").toBool() ? posterBytes : QByteArray(); }
signals:
    void finished();
private:
    void settle(bool success);
    void drainPoster();
    void closePosterPipe();
    QString executable;
    QProcess child;
    QTimer deadline;
    QByteArray bytes, posterBytes;
    QJsonObject output;
    int file = -1;
    int posterRead = -1;
    QSocketNotifier *posterNotifier = nullptr;
    bool terminal = false;
};
}
