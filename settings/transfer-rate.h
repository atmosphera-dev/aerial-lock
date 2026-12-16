#pragma once

#include <QElapsedTimer>
#include <QString>
#include <functional>
#include <optional>

namespace Aerial::Settings {
class TransferRate {
public:
    explicit TransferRate(std::function<qint64()> clock = {});
    void sample(const QString &transferId, quint64 received);
    int validForMilliseconds() const;
    double rate() const;
    std::optional<quint64> timeLeft(quint64 total) const;
private:
    QElapsedTimer elapsed;
    std::function<qint64()> clock;
    QString transfer;
    quint64 lastBytes = 0;
    qint64 lastAt = 0;
    double estimate = 0;
    qint64 now() const;
};
}
