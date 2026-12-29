#include "output-power.h"

#include <QDir>
#include <QEnterEvent>
#include <QFile>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QScreen>

namespace Aerial {
namespace {
QByteArray readFact(const QString &connector, const QString &name)
{
    QFile file(connector + u'/' + name);
    return file.open(QIODevice::ReadOnly) ? file.read(32).trimmed() : QByteArray{};
}

int pollIntervalFor(ConnectorPower power)
{
    return power == ConnectorPower::Off ? 250 : 1000; // Notice the wake sooner.
}
} // namespace

ConnectorPower connectorPower(const QByteArray &status, const QByteArray &enabled, const QByteArray &dpms)
{
    if (status != "connected" || enabled.isEmpty() || dpms.isEmpty())
        return ConnectorPower::Unknown;
    if (enabled == "disabled" || dpms == "Off")
        return ConnectorPower::Off;
    if (enabled == "enabled" && dpms == "On")
        return ConnectorPower::On;
    return ConnectorPower::Unknown;
}

QString connectedConnector(const QString &root, const QString &outputName)
{
    if (!root.startsWith(u'/') || outputName.isEmpty())
        return {};
    const QDir dir(root);
    QString result;
    for (const auto &name : dir.entryList({QStringLiteral("card*-*")}, QDir::Dirs)) {
        const qsizetype dash = name.indexOf(u'-');
        if (dash <= 4 || name.mid(dash + 1) != outputName)
            continue;
        bool cardNumber = true;
        for (qsizetype i = 4; i < dash; ++i)
            cardNumber = cardNumber && name[i] >= u'0' && name[i] <= u'9';
        if (!cardNumber)
            continue;
        const QString path = dir.filePath(name);
        if (readFact(path, QStringLiteral("status")) != "connected")
            continue;
        if (!result.isEmpty())
            return {}; // Ambiguous across cards; never pause the wrong output.
        result = path;
    }
    return result;
}

ConnectorPower readConnectorPower(const QString &connector)
{
    if (connector.isEmpty())
        return ConnectorPower::Unknown;
    return connectorPower(readFact(connector, QStringLiteral("status")),
        readFact(connector, QStringLiteral("enabled")), readFact(connector, QStringLiteral("dpms")));
}

OutputPower::OutputPower(QObject *parent) : QObject(parent)
{
    m_poll.setInterval(pollIntervalFor(m_power));
    connect(&m_poll, &QTimer::timeout, this, &OutputPower::sample);
    connect(qGuiApp, &QGuiApplication::screenAdded, this, &OutputPower::resolve);
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, &OutputPower::resolve);
}

void OutputPower::setWindow(QWindow *window)
{
    if (m_window == window)
        return;
    if (m_window) {
        disconnect(m_window, nullptr, this, nullptr);
        m_window->removeEventFilter(this);
    }
    m_window = window;
    m_pointer.reset();
    if (window) {
        window->installEventFilter(this);
        connect(window, &QWindow::screenChanged, this, &OutputPower::resolve);
        connect(window, &QObject::destroyed, this, [this] {
            m_poll.stop();
            resolve();
            emit windowChanged();
        });
        m_poll.start();
    } else {
        m_poll.stop();
    }
    resolve(); // Do not wait a timer tick when starting with the monitor off.
    emit windowChanged();
}

void OutputPower::setSysfsRoot(const QString &root)
{
    if (m_sysfsRoot == root)
        return;
    m_sysfsRoot = root;
    resolve();
    emit sysfsRootChanged();
}

QString OutputPower::power() const
{
    switch (m_power) {
    case ConnectorPower::On: return QStringLiteral("on");
    case ConnectorPower::Off: return QStringLiteral("off");
    case ConnectorPower::Unknown: return QStringLiteral("unknown");
    }
    return QStringLiteral("unknown");
}

QString OutputPower::source() const
{
    return m_power == ConnectorPower::Unknown ? QStringLiteral("none") : QStringLiteral("drm");
}

void OutputPower::resolve()
{
    m_connector.clear();
    sample();
}

void OutputPower::sample()
{
    const QScreen *screen = m_window ? m_window->screen() : nullptr;
    if (screen && m_connector.isEmpty())
        m_connector = connectedConnector(m_sysfsRoot, screen->name());
    const auto next = screen ? readConnectorPower(m_connector) : ConnectorPower::Unknown;
    if (next == ConnectorPower::Unknown)
        m_connector.clear(); // Retry discovery after hotplug or a transient read failure.
    if (m_power == next)
        return;
    m_power = next;
    m_poll.setInterval(pollIntervalFor(next));
    // Clear before either signal, so no observer sees "off" with stale input.
    const bool cleared = next == ConnectorPower::Off && m_inputSinceOff;
    if (cleared)
        m_inputSinceOff = false;
    emit observationChanged();
    if (cleared)
        emit inputSinceOffChanged();
}

// Compositors repeat the pointer position when an output or surface changes.
// Only a different position is the user moving it; the first one is a baseline.
bool OutputPower::pointerMovedTo(const QPointF &position)
{
    const bool moved = m_pointer && *m_pointer != position;
    m_pointer = position;
    return moved;
}

bool OutputPower::isUserInput(const QEvent *event)
{
    switch (event->type()) {
    case QEvent::KeyPress:
    case QEvent::MouseButtonPress:
    case QEvent::TouchBegin:
    case QEvent::TabletPress:
    case QEvent::Wheel:
        return true;
    case QEvent::Enter:
        pointerMovedTo(static_cast<const QEnterEvent *>(event)->position());
        return false;
    case QEvent::MouseMove:
        return pointerMovedTo(static_cast<const QMouseEvent *>(event)->position());
    default:
        return false;
    }
}

// Observes only: event types and pointer positions, never key contents.
bool OutputPower::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_window.data() && isUserInput(event)) {
        emit userInput();
        if (!m_inputSinceOff) {
            m_inputSinceOff = true;
            emit inputSinceOffChanged();
        }
    }
    return false;
}
} // namespace Aerial
