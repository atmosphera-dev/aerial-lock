#pragma once

#include "../companion/local-probe.h"
#include <QColor>
#include <QQmlParserStatus>
#include <QSet>
#include <memory>

namespace Aerial {
class SegmentStillImages;

class SegmentStillExtractor : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
public:
    explicit SegmentStillExtractor(QObject *parent = nullptr);
    explicit SegmentStillExtractor(const QString &probeExecutable, QObject *parent = nullptr);
    ~SegmentStillExtractor() override;

    void classBegin() override {}
    void componentComplete() override;
    Q_INVOKABLE void requestFrame(int requestId, const QString &filePath, double startSec, double endSec);
    Q_INVOKABLE void requestDuration(int requestId, const QString &filePath);
    Q_INVOKABLE void sampleFileAccent(int requestId, const QString &filePath);
    Q_INVOKABLE void releaseGeneration(int generation);
    Q_INVOKABLE void clearAll();
    Q_INVOKABLE void cancel();

signals:
    void frameReady(int requestId, QString imageUrl, double durationSec, double actualAt, QColor accent);
    void durationReady(int requestId, double durationSec);
    void accentReady(int requestId, QColor accent);
    void frameFailed(int requestId, QString reason);

private:
    void startProbe(int requestId, const QString &path, LocalProbe::Mode mode, double startSec, double endSec);
    void finishProbe(LocalProbe *worker, quint64 ticket, int requestId, LocalProbe::Mode mode, double endSec);
    void retireProbe();

    const QString executable;
    LocalProbe *probe = nullptr;
    quint64 probeEpoch = 0;
    quint64 accentEpoch = 0;
    std::shared_ptr<SegmentStillImages> images;
    QSet<int> published;
};
}
