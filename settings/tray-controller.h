#pragma once
#include "menu-exporter.h"
#include "settings-controller.h"
#include "common/format-settings.h"
#include <QDBusObjectPath>
#include <QDeadlineTimer>
#include <QImage>
#include <memory>
#include <functional>

namespace Aerial::Settings {
// Tray-only presentation of shared status facts; no service or desktop transport.
struct TrayPresentation {
    enum class Glyph { Ready, Downloading, Paused, Attention };

    QString statusLine, scheduleLine;
    Glyph glyph = Glyph::Ready;
    double progress = 0.;
    bool needsAttention = false;

    static TrayPresentation project(const QVariantMap &facts, const FormatSettings &formats,
                                    qint64 nextCheck, const QDateTime &now);
    static QString trayIconName(Glyph glyph);
    static QImage trayIcon(Glyph glyph, int size, double progress = 0.);
};

class TrayItem : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.StatusNotifierItem")
    Q_PROPERTY(QString Category READ category CONSTANT)
    Q_PROPERTY(QString Id READ id CONSTANT)
    Q_PROPERTY(QString Title READ title CONSTANT)
    Q_PROPERTY(QString Status READ status)
    Q_PROPERTY(uint WindowId READ windowId CONSTANT)
    Q_PROPERTY(QString IconThemePath READ empty CONSTANT)
    Q_PROPERTY(QString IconName READ iconName)
    Q_PROPERTY(Aerial::Settings::TrayImages IconPixmap READ images)
    Q_PROPERTY(QString OverlayIconName READ empty CONSTANT)
    Q_PROPERTY(Aerial::Settings::TrayImages OverlayIconPixmap READ noImages CONSTANT)
    Q_PROPERTY(QString AttentionIconName READ attentionIconName)
    Q_PROPERTY(Aerial::Settings::TrayImages AttentionIconPixmap READ attentionImages)
    Q_PROPERTY(QString AttentionMovieName READ empty CONSTANT)
    Q_PROPERTY(Aerial::Settings::TrayTooltip ToolTip READ tooltip)
    Q_PROPERTY(bool ItemIsMenu READ itemIsMenu CONSTANT)
    Q_PROPERTY(QDBusObjectPath Menu READ menuPath CONSTANT)
public:
    TrayItem(QMenu &menu, const QString &watcher, QObject *parent = nullptr);
    ~TrayItem() override;
    void update(const QString &status, const TrayIcon &icon, const TrayIcon &attention, const QString &text);
    QString category() const { return "ApplicationStatus"; }
    QString id() const { return "org.aeriallock.AerialSettings"; }
    QString title() const { return "Aerial"; }
    QString empty() const { return {}; }
    QString status() const { return currentStatus; }
    uint windowId() const { return 0; }
    bool itemIsMenu() const { return false; }
    QDBusObjectPath menuPath() const { return QDBusObjectPath("/MenuBar"); }
    QString iconName() const { return currentIcon.name; }
    QString attentionIconName() const { return currentAttention.name; }
    TrayImages images() const { return currentIcon.pixmaps; }
    TrayImages attentionImages() const { return currentAttention.pixmaps; }
    TrayImages noImages() const { return {}; }
    // SNI descriptive text supports HTML. Keep manifest titles literal at this
    // protocol boundary, while the shared formatter remains plain text.
    TrayTooltip tooltip() const { return {iconName(), images(), "Aerial", QString(text.toHtmlEscaped()).replace('\n', "<br/>")}; }
public slots:
    void Activate(int x, int y);
    void SecondaryActivate(int x, int y);
    void ContextMenu(int x, int y);
    void Scroll(int delta, const QString &orientation);
    void ProvideXdgActivationToken(const QString &token);
signals:
    void NewTitle();
    void NewIcon();
    void NewAttentionIcon();
    void NewOverlayIcon();
    void NewToolTip();
    void NewStatus(const QString &status);
    void openRequested(const QVariantMap &platform);
    void registrationFailed();
private:
    QString activationSender() const;
    QString takeActivationToken();
    void discardActivationToken();
    QString connectionName;
    QDBusConnection bus;
    QMenu &actions;
    MenuExporter menu;
    QString currentStatus = "Active", text, activationToken, tokenSender;
    QDeadlineTimer tokenExpiry;
    TrayIcon currentIcon, currentAttention;
};

class TrayController : public QObject {
    Q_OBJECT
public:
    TrayController(SettingsController &settings, QDBusConnection bus, QObject *parent = nullptr, std::function<bool()> desktopAvailable = {});
    bool enabled() const { return desired; }
    bool keepsAlive() const { return desired || persistencePending; }
    void show(); // Startup/forwarding: no persistence change.
    void setEnabled(bool on); // User intent: immediate visibility + future startup.
    QMenu &actions() { return menu; }
signals:
    void changed();
    void openRequested(int page, const QVariantMap &platform);
private slots:
    void discover();
    void hostChanged();
private:
    void sample();
    void publish();
    void reconcile();
    void persist();
    SettingsController &settings;
    QDBusConnection bus;
    std::function<bool()> desktopAvailable;
    QString watcherOwner, problem;
    quint64 generation = 0;
    bool hostPending = false, hostDirty = false, explicitlyHidden = false;
    bool desired = false, available = false, persistencePending = false, pendingDesired = false;
    QMenu menu;
    QAction *statusLine, *scheduleLine, *transfer, *pause;
    std::unique_ptr<TrayItem> item;
};
}
