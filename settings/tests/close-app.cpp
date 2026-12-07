#include <QCoreApplication>
#include <QDBusConnection>
#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QtTest>

// Only this offscreen test executable supplies the desktop-capability bit.
// The real TrayController must still discover and register with a watcher.
bool QSystemTrayIcon::isSystemTrayAvailable() { return true; }

namespace {
QQuickItem *findVisible(QQuickItem *item, const QString &name)
{
    if (!item->isVisible()) return nullptr;
    if (item->objectName() == name && item->width() > 0 && item->height() > 0) return item;
    for (auto *child : item->childItems()) if (auto *result = findVisible(child, name)) return result;
    return nullptr;
}

class CloseDriver : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.aeriallock.TestCloseDriver")
    static QQuickWindow *window()
    {
        for (auto *candidate : QGuiApplication::topLevelWindows()) {
            auto *quick = qobject_cast<QQuickWindow *>(candidate);
            if (quick && quick->isExposed() && quick->title() == "Aerial") return quick;
        }
        return nullptr;
    }
public slots:
    bool Visible(const QString &name)
    {
        auto *quick = window();
        return quick && findVisible(quick->contentItem(), name);
    }
    bool PopupOpened(const QString &name)
    {
        auto *quick = window();
        auto *popup = quick ? quick->findChild<QObject *>(name) : nullptr;
        return popup && popup->property("opened").toBool();
    }
    bool Click(const QString &name)
    {
        auto *quick = window();
        auto *item = quick ? findVisible(quick->contentItem(), name) : nullptr;
        if (!item || !item->isEnabled()) return false;
        const auto center = item->mapToScene({item->width() / 2, item->height() / 2}).toPoint();
        if (!QRect(QPoint(), quick->size()).contains(center)) return false;
        QTimer::singleShot(0, this, [quick = QPointer(quick), center] {
            if (quick) QTest::mouseClick(quick, Qt::LeftButton, {}, center);
        });
        return true;
    }
    bool CloseKey()
    {
        auto *quick = window();
        if (!quick) return false;
        quick->requestActivate();
        if (!quick->isActive()) return false;
        QTimer::singleShot(0, this, [quick = QPointer(quick)] {
            if (quick) QTest::keyClick(quick, Qt::Key_W, Qt::ControlModifier);
        });
        return true;
    }
    bool TypeDraftName()
    {
        auto *quick = window();
        auto *field = quick ? findVisible(quick->contentItem(), "viewSourceName") : nullptr;
        auto *editor = field ? findVisible(field, "fieldEditor") : nullptr;
        if (!editor || !editor->hasActiveFocus()) return false;
        QTest::keyClick(quick, Qt::Key_F);
        return !editor->property("text").toString().isEmpty();
    }
};

void registerCloseDriver()
{
    QTimer::singleShot(0, QCoreApplication::instance(), [] {
        auto *driver = new CloseDriver;
        driver->setParent(QCoreApplication::instance());
        if (!QDBusConnection::sessionBus().registerObject("/CloseDriver", driver, QDBusConnection::ExportAllSlots))
            qFatal("could not export close test driver");
    });
}
}
Q_COREAPP_STARTUP_FUNCTION(registerCloseDriver)

#include "close-app.moc"
