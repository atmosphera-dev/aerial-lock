#pragma once

#include <QByteArray>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QWindow>
#include <optional>

namespace Aerial {

enum class ConnectorPower { Unknown, On, Off };
ConnectorPower connectorPower(const QByteArray &status, const QByteArray &enabled, const QByteArray &dpms);
QString connectedConnector(const QString &root, const QString &outputName);
ConnectorPower readConnectorPower(const QString &connector);

// Reports kernel observations only. An unavailable observation never drives DPMS.
class OutputPower : public QObject {
    Q_OBJECT
    Q_PROPERTY(QWindow *window READ window WRITE setWindow NOTIFY windowChanged)
    Q_PROPERTY(QString sysfsRoot READ sysfsRoot WRITE setSysfsRoot NOTIFY sysfsRootChanged)
    Q_PROPERTY(QString power READ power NOTIFY observationChanged)
    Q_PROPERTY(QString source READ source NOTIFY observationChanged)
    Q_PROPERTY(bool inputSinceOff READ inputSinceOff NOTIFY inputSinceOffChanged)
public:
    explicit OutputPower(QObject *parent = nullptr);

    QWindow *window() const { return m_window; }
    void setWindow(QWindow *window);
    QString sysfsRoot() const { return m_sysfsRoot; }
    // The production QML never overrides this; real-compositor tests can inject a fixture.
    void setSysfsRoot(const QString &root);
    QString power() const;
    QString source() const;
    // The user touched this output's window after it was last seen going off.
    bool inputSinceOff() const { return m_inputSinceOff; }
    int pollInterval() const { return m_poll.interval(); }

signals:
    void windowChanged();
    void sysfsRootChanged();
    void observationChanged();
    void inputSinceOffChanged();
    void userInput();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void resolve();
    void sample();
    bool isUserInput(const QEvent *event);
    bool pointerMovedTo(const QPointF &position);

    QPointer<QWindow> m_window;
    QString m_sysfsRoot = QStringLiteral("/sys/class/drm");
    QString m_connector;
    ConnectorPower m_power = ConnectorPower::Unknown;
    std::optional<QPointF> m_pointer;
    bool m_inputSinceOff = false;
    QTimer m_poll;
};

} // namespace Aerial
