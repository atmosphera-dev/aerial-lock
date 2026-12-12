#pragma once

#include <QObject>
#include <QQmlComponent>
#include <QPointer>
#include <QQuickItem>
#include <QUrl>
#include <memory>

namespace Aerial::Settings {
class UserThemeComponent : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *context READ context NOTIFY contextChanged)
    Q_PROPERTY(QQuickItem *item READ item NOTIFY itemChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
public:
    using QObject::QObject;
    ~UserThemeComponent() override;
    QObject *context() const { return fixture.get(); }
    QQuickItem *item() const { return theme.get(); }
    QString error() const { return firstError; }
    Q_INVOKABLE void load(const QUrl &source, const QUrl &fixtureUrl, QQuickItem *mount,
                          const QVariantMap &projection, const QVariantList &fonts);
    Q_INVOKABLE void close();
    static bool ownsWarning(const QUrl &source);
signals:
    void contextChanged();
    void itemChanged();
    void errorChanged();
private:
    void retire();
    void finishLoading();
    void setError(const QString &error);
    void fitTheme();
    void observeWarnings(const QList<QQmlError> &warnings);
    QUrl url;
    QPointer<QQuickItem> stage;
    std::unique_ptr<QQmlComponent> compiled;
    std::unique_ptr<QObject> fixture;
    std::unique_ptr<QQuickItem> theme;
    QString firstError;
    bool observing = false;
};
}
