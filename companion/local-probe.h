#pragma once
#include <QJsonObject>
#include <QProcess>
#include <QSocketNotifier>
#include <QTimer>

namespace Aerial {
class LocalProbe : public QObject {
    Q_OBJECT
public:
    enum class Mode { Inspect, Duration, Frame };
    explicit LocalProbe(const QString &executable, QObject *parent = nullptr);
    ~LocalProbe();
    void start(int ownedReadOnlyFd, Mode mode = Mode::Inspect, double startSec = 0, double endSec = 0);
    void cancel();
    QJsonObject result() const { return output; }
    QByteArray poster() const { return output.value("poster").toBool() ? posterPipe.bytes : QByteArray(); }
    QByteArray still() const { return output.contains("stillTime") || output.contains("at") ? stillPipe.bytes : QByteArray(); }
signals:
    void finished();
private:
    void settle(bool success);
    void drainOutput();
    struct ImagePipe {
        qsizetype limit;
        QByteArray bytes{};
        int readFd = -1;
        QSocketNotifier *notifier = nullptr;
    };
    int openImagePipe(ImagePipe &pipe);
    void drainImagePipe(ImagePipe &pipe);
    void closeImagePipe(ImagePipe &pipe);
    QString executable;
    QProcess *child;
    QTimer deadline;
    QByteArray bytes;
    QJsonObject output;
    int file = -1;
    ImagePipe posterPipe, stillPipe;
    Mode mode = Mode::Inspect;
    bool cancelled = false;
    bool terminal = false;
};
}
