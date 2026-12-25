#pragma once

#include <QObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QPointer>
#include <QQuickItem>
#include <QUrl>
#include <memory>

namespace Aerial::Settings {
// Never blocks on a FIFO or device that has a theme's name.
bool readRegularFile(const QString &path, QByteArray &bytes);

class UserThemeComponent : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *context READ context NOTIFY contextChanged)
    Q_PROPERTY(QQuickItem *item READ item NOTIFY itemChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
public:
    using QObject::QObject;
    ~UserThemeComponent() override;
    QObject *context() const { return fixture; }
    QQuickItem *item() const { return theme.get(); }
    QString error() const { return firstError; }
    Q_INVOKABLE void load(const QUrl &source, const QUrl &compositionUrl, QQuickItem *mount, QQuickItem *backdrop,
                          const QVariantMap &projection, const QVariantList &fonts);
    Q_INVOKABLE void close();
signals:
    void contextChanged();
    void itemChanged();
    void errorChanged();
private:
    void retire();
    void finishLoading();
    void setError(const QString &error);
    void fitComposition();
    void observeWarnings(const QList<QQmlError> &warnings);
    static bool isAuthoredEntry(const QUrl &source);
    QUrl url;
    QPointer<QQuickItem> stage;
    std::unique_ptr<QQmlComponent> compiled;
    std::unique_ptr<QQuickItem> composition;
    QPointer<QObject> fixture;
    std::unique_ptr<QQmlEngine> previewEngine;
    std::unique_ptr<QQuickItem> theme;
    QString firstError;
};
}
