#pragma once
#include "../third_party/interactive/src/components/ColorEditState.h"
#include <functional>

namespace Aerial::Settings {
class ColorSession : public QObject {
    Q_OBJECT
    Q_PROPERTY(InterActive::ColorEditState *model READ model CONSTANT)
    Q_PROPERTY(QColor saved READ saved NOTIFY changed)
    Q_PROPERTY(QColor draft READ draft NOTIFY changed)
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(bool attached READ attached NOTIFY changed)
    Q_PROPERTY(bool dirty READ dirty NOTIFY changed)
    Q_PROPERTY(QVariantMap previewFixture READ previewFixture NOTIFY changed)
    Q_PROPERTY(int openingFocusReason READ openingFocusReason NOTIFY changed)
public:
    explicit ColorSession(QObject *parent = nullptr, std::function<bool(const QString &)> acceptor = {});
    InterActive::ColorEditState *model() { return &editor; }
    QColor saved() const { return baseline; }
    QColor draft() const { return editor.currentColor(); }
    bool active() const { return editing; }
    bool attached() const { return viewAttached; }
    bool dirty() const;
    QVariantMap previewFixture() const { return fixture; }
    int openingFocusReason() const { return focusReason; }
    Q_INVOKABLE void begin(const QColor &saved, const QVariantMap &fixture, int reason);
    Q_INVOKABLE void selectColor(const QColor &color);
    Q_INVOKABLE void cancel();
    Q_INVOKABLE bool apply();
    Q_INVOKABLE void attachView();
    Q_INVOKABLE void detachView();
signals:
    void changed();
    void chosen(const QString &hex);
private:
    void acceptColorEdit(const QColor &color);
    void clearFields();
    InterActive::ColorEditState editor{this};
    std::function<bool(const QString &)> acceptor;
    QColor baseline = Qt::black;
    QVariantMap fixture;
    int focusReason = Qt::OtherFocusReason;
    bool editing = false;
    bool viewAttached = false;
};
}
