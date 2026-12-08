#pragma once
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QDeadlineTimer>
#include <QObject>
#include <array>
#include <optional>

namespace Aerial {
class AppearancePortal : public QObject {
    Q_OBJECT
public:
    explicit AppearancePortal(QDBusConnection bus, bool readAccent, QObject *parent = nullptr);
    void start();
    bool schemeReady() const { return colorSchemeReady; }
    uint scheme() const { return colorScheme; }
    std::optional<std::array<double, 3>> accent() const { return accentRgb; }
signals:
    void changed();
private slots:
    void settingChanged(const QString &group, const QString &key, const QDBusVariant &value, const QDBusMessage &message);
private:
    enum Key { Scheme, Accent };
    void adopt(const QString &next);
    void read(Key key, bool legacy, QDeadlineTimer deadline);
    void accept(Key key, const QVariant &value);
    void setScheme(uint scheme, bool ready);
    QDBusConnection bus;
    const bool readAccent;
    bool started = false;
    QString owner;
    quint64 generation = 0;
    std::array<quint64, 2> serials{};
    uint colorScheme = 0;
    bool colorSchemeReady = false;
    std::optional<std::array<double, 3>> accentRgb;
};
}
