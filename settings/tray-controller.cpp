#include "tray-controller.h"
#include "async-call.h"
#include "common/client/client-support.h"
#include <QDBusConnectionInterface>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QPointer>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QUuid>
#include <QtEndian>
#include <algorithm>
#include <iterator>
#include <utility>

namespace Aerial::Settings {
namespace {
constexpr auto Watcher = "org.kde.StatusNotifierWatcher";
constexpr auto WatcherPath = "/StatusNotifierWatcher";
QImage appIcon(int size)
{
    constexpr int sizes[] = {16, 24, 32, 48, 64, 128};
    const auto closest = std::min_element(std::begin(sizes), std::end(sizes), [size](int a, int b) {
        return qAbs(size - a) < qAbs(size - b) || (qAbs(size - a) == qAbs(size - b) && a > b);
    });
    const QImage original(QStringLiteral(":/settings/assets/icons/%1.png").arg(*closest));
    return original.scaled(size, size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

TrayIcon iconPayload(TrayPresentation::Glyph glyph, double progress = 0.)
{
    TrayIcon icon{TrayPresentation::trayIconName(glyph), {}};
    for (int size : {16, 22, 24, 32, 44, 48, 64}) {
        const auto image = TrayPresentation::trayIcon(glyph, size, progress);
        QByteArray bytes(size * size * 4, '\0');
        for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) qToBigEndian<quint32>(image.pixel(x, y), bytes.data() + (y * size + x) * 4);
        icon.pixmaps << TrayImage{size, size, bytes};
    }
    return icon;
}
}

TrayPresentation TrayPresentation::project(const QVariantMap &facts, const FormatSettings &formats,
                                           qint64 nextCheck, const QDateTime &now)
{
    TrayPresentation result;
    const auto badge = facts.value("badge").toString();
    result.needsAttention = facts.value("attention").toBool() && facts.value("outcomeSeverity") == "action";
    if (result.needsAttention) result.glyph = Glyph::Attention;
    else if (badge == "downloading") result.glyph = Glyph::Downloading;
    else if (badge == "paused") result.glyph = Glyph::Paused;
    result.statusLine = facts.value("statusHeading").toString().simplified();
    if (result.glyph == Glyph::Downloading && facts.value("progressKnown").toBool()) {
        result.progress = std::clamp(facts.value("progress").toDouble(), 0., 1.);
        result.statusLine += ", " + formats.numberText(result.progress * 100.) + formats.effectiveLocale().percent();
    }
    const auto count = facts.value("readyCount").toULongLong();
    const auto next = QDateTime::fromSecsSinceEpoch(nextCheck);
    const auto time = nextCheck > 0 && next.isValid() && next > now ? formats.timeText(next.time()) : QString("Soon");
    result.scheduleLine = formats.numberText(count) + (count == 1 ? " video ready. Next check " : " videos ready. Next check ") + time;
    return result;
}

QString TrayPresentation::trayIconName(Glyph glyph)
{
    // Hosts which prefer names must not replace an overlay with the bare icon.
    return glyph == Glyph::Ready ? QStringLiteral("org.aeriallock.AerialSettings") : QString();
}

QImage TrayPresentation::trayIcon(Glyph glyph, int size, double progress)
{
    auto image = appIcon(size).convertToFormat(QImage::Format_ARGB32);
    if (glyph == Glyph::Ready || image.isNull()) return image;
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(size / 28., size / 28.);
    if (glyph == Glyph::Paused || glyph == Glyph::Attention) {
        constexpr QRectF badge(16.5, 16.5, 10, 10);
        p.setPen(QPen(QColor("#111620"), 2.4));
        p.setBrush(glyph == Glyph::Paused ? QColor("#172338") : QColor("#ff5147"));
        p.drawEllipse(badge);
        p.setPen(QPen(QColor("#fafbfc"), 0.8));
        p.drawEllipse(badge);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#fafbfc"));
        if (glyph == Glyph::Paused) {
            p.drawRoundedRect(QRectF(19.2, 19, 1.5, 5), .4, .4);
            p.drawRoundedRect(QRectF(22.3, 19, 1.5, 5), .4, .4);
        } else {
            p.drawRoundedRect(QRectF(20.8, 18.5, 1.4, 3.4), .5, .5);
            p.drawEllipse(QRectF(20.8, 22.8, 1.4, 1.4));
        }
        p.end();
        return image;
    }
    p.setBrush(Qt::NoBrush);
    constexpr QRectF ring(3.25, 3.25, 21.5, 21.5);
    constexpr int full = 360 * 16;
    const int span = qRound(full * std::clamp(progress, 0., 1.));
    p.setPen(QPen(QColor("#20242a"), 5.8, Qt::SolidLine, Qt::RoundCap));
    p.drawEllipse(ring);
    if (span != full) {
        p.setPen(QPen(QColor(250, 251, 252, 97), 2.3));
        p.drawEllipse(ring);
    }
    if (span > 0) {
        p.setPen(QPen(QColor("#fafbfc"), 2.3, Qt::SolidLine, Qt::RoundCap));
        if (span == full) p.drawEllipse(ring);
        else p.drawArc(ring, 90 * 16, -span);
    }
    p.end();
    // SNI uses non-premultiplied ARGB32 in network byte order.
    return image;
}
TrayItem::TrayItem(QMenu &actions, const QString &watcher, QObject *parent)
    : QObject(parent), connectionName("aerial-sni-" + QUuid::createUuid().toString(QUuid::WithoutBraces)),
      bus(QDBusConnection::connectToBus(QDBusConnection::SessionBus, connectionName)), actions(actions), menu(actions)
{
    registerTrayTypes();
    connect(&menu, &MenuExporter::menuEvent, this, &TrayItem::discardActivationToken);
    const bool exported = bus.registerObject("/StatusNotifierItem", this, QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllProperties | QDBusConnection::ExportAllSignals)
        && bus.registerObject("/MenuBar", &menu, QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllProperties | QDBusConnection::ExportAllSignals);
    QTimer::singleShot(0, this, [this, watcher, exported] {
        if (!exported) { emit registrationFailed(); return; }
        auto call = QDBusMessage::createMethodCall(watcher, WatcherPath, Watcher, "RegisterStatusNotifierItem"); call << QString("/StatusNotifierItem"); call.setAutoStartService(false);
        watch(this, bus.asyncCall(call, 5000), [this](const QDBusMessage &reply) { if (reply.type() == QDBusMessage::ErrorMessage) emit registrationFailed(); });
    });
}
TrayItem::~TrayItem() { bus.unregisterObject("/StatusNotifierItem"); bus.unregisterObject("/MenuBar"); QDBusConnection::disconnectFromBus(connectionName); }
void TrayItem::update(const QString &status, const TrayIcon &icon, const TrayIcon &attention, const QString &nextText)
{
    const bool statusChanged = currentStatus != status;
    const bool iconChanged = !(currentIcon == icon);
    const bool attentionChanged = !(currentAttention == attention);
    const bool tooltipChanged = text != nextText || iconChanged;
    currentStatus = status;
    currentIcon = icon;
    currentAttention = attention;
    text = nextText;
    if (statusChanged) emit NewStatus(currentStatus);
    if (iconChanged) emit NewIcon();
    if (attentionChanged) emit NewAttentionIcon();
    if (tooltipChanged) emit NewToolTip();
}
QString TrayItem::activationSender() const { return calledFromDBus() ? message().service() : QString(); }
void TrayItem::discardActivationToken() { activationToken.clear(); tokenSender.clear(); }
QString TrayItem::takeActivationToken()
{
    const auto token = tokenSender == activationSender() && !tokenExpiry.hasExpired() ? activationToken : QString();
    discardActivationToken();
    return token;
}
void TrayItem::ProvideXdgActivationToken(const QString &token)
{
    activationToken = token;
    tokenSender = activationSender();
    // A token handed over without a subsequent action must not linger.
    tokenExpiry.setRemainingTime(10000);
}
void TrayItem::Activate(int, int)
{
    const auto token = takeActivationToken();
    emit openRequested(token.isEmpty() ? QVariantMap{} : QVariantMap{{"activation-token", token}});
}
void TrayItem::SecondaryActivate(int x, int y) { Activate(x, y); }
void TrayItem::ContextMenu(int x, int y)
{
    discardActivationToken();
    // Wayland needs an input-bearing transient parent for a grabbing popup;
    // a tray-only item has none. Those hosts render /MenuBar instead. Neither
    // that unsupported route nor headless platforms imply primary activation.
    const auto platform = QGuiApplication::platformName();
    if (!platform.startsWith("wayland") && platform != "offscreen" && platform != "minimal") actions.popup(QPoint(x, y));
}
void TrayItem::Scroll(int, const QString &) { discardActivationToken(); } // No scrolling action is advertised.

TrayController::TrayController(SettingsController &settings, QDBusConnection bus, QObject *parent, std::function<bool()> desktopAvailable)
    : QObject(parent), settings(settings), bus(std::move(bus)), desktopAvailable(std::move(desktopAvailable))
{
    if (!this->desktopAvailable) this->desktopAvailable = [] { return QSystemTrayIcon::isSystemTrayAvailable(); };
    statusLine = menu.addAction(QString()); statusLine->setEnabled(false);
    scheduleLine = menu.addAction(QString()); scheduleLine->setEnabled(false);
    menu.addSeparator();
    transfer = menu.addAction(QString()); pause = menu.addAction(QString());
    menu.addSeparator();
    auto *open = menu.addAction("Open Aerial");
    auto *hide = menu.addAction("Hide tray icon");
    connect(open, &QAction::triggered, this, [this] { emit openRequested(SettingsController::OverviewPage, {}); });
    connect(transfer, &QAction::triggered, this, [this] {
        const auto id = this->settings.statusModel()->facts().value("primaryActionId").toString();
        if (id == "open-downloads") emit openRequested(SettingsController::DownloadsPage, {});
        else if (id == "open-sources") emit openRequested(SettingsController::SourcesPage, {});
        else if (!id.isEmpty()) this->settings.dispatchAction(id);
        else { emit openRequested(SettingsController::OverviewPage, {}); this->settings.dispatchAction("retry-service"); }
    });
    connect(pause, &QAction::triggered, this, [this] {
        const auto id = this->settings.statusModel()->facts().value("secondaryActionId").toString();
        if (!id.isEmpty()) this->settings.dispatchAction(id);
        else emit openRequested(SettingsController::OverviewPage, {});
    });
    connect(hide, &QAction::triggered, this, [this] { setEnabled(false); });
    connect(&settings, &SettingsController::changed, this, &TrayController::sample);
    connect(settings.statusModel(), &StatusModel::changed, this, &TrayController::sample);
    connect(&settings, &SettingsController::trayChangeRequested, this, &TrayController::setEnabled);
    connect(settings.systemd(), &SystemdController::changed, this, &TrayController::publish);
    connect(settings.systemd(), &SystemdController::operationFinished, this, [this](const QString &unit, const QString &, bool success) {
        if (unit != "aerial-tray.service" || !persistencePending) return;
        persistencePending = false;
        if (pendingDesired != desired) { persist(); return; }
        // Failed persistence must not disappear with a tray-only process.
        if (!success) emit openRequested(SettingsController::AboutPage, {});
        publish(); emit changed();
    });
    auto *watcher = new QDBusServiceWatcher(Watcher, this->bus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, [this](const QString &, const QString &, const QString &next) {
        ++generation; hostPending = hostDirty = false; item.reset(); watcherOwner = next; available = false;
        if (next.isEmpty()) reconcile(); else hostChanged();
    });
    for (const auto &signal : {"StatusNotifierHostRegistered", "StatusNotifierHostUnregistered"})
        this->bus.connect(Watcher, WatcherPath, Watcher, signal, this, SLOT(hostChanged()));
    // Qt's public detection is also sampled, but never instantiate its exporter.
    auto *timer = new QTimer(this); timer->setInterval(2000); connect(timer, &QTimer::timeout, this, &TrayController::hostChanged); timer->start();
    discover(); sample();
}
void TrayController::discover()
{
    const auto epoch = ++generation; hostPending = hostDirty = false;
    discoverOwner(this, bus, QString(Watcher), [this, epoch] { return epoch == generation; }, [this](const QDBusMessage &reply) {
        const QDBusPendingReply<QString> owner(reply); const auto next = owner.isError() ? QString() : owner.value();
        if (next != watcherOwner) { item.reset(); watcherOwner = next; available = false; }
        if (next.isEmpty()) reconcile(); else hostChanged();
    });
}
void TrayController::hostChanged()
{
    if (watcherOwner.isEmpty()) return;
    if (hostPending) { hostDirty = true; return; }
    hostPending = true;
    const auto epoch = generation;
    auto call = QDBusMessage::createMethodCall(watcherOwner, WatcherPath, "org.freedesktop.DBus.Properties", "Get"); call << QString(Watcher) << QString("IsStatusNotifierHostRegistered"); call.setAutoStartService(false);
    watch(this, bus.asyncCall(call, 5000), [this, epoch](const QDBusMessage &reply) {
        if (epoch != generation) return;
        hostPending = false;
        const QDBusPendingReply<QDBusVariant> host(reply);
        // SNI is the promised transport, not an XEmbed fallback. Qt can report
        // XEmbed availability too, so the protocol property remains authoritative.
        available = desktopAvailable() && !host.isError() && host.value().variant().toBool(); reconcile();
        if (std::exchange(hostDirty, false)) hostChanged();
    });
}
void TrayController::show() { if (explicitlyHidden) return; desired = true; reconcile(); }
void TrayController::setEnabled(bool on)
{
    desired = on;
    explicitlyHidden = !on;
    // Serialize persistence, but reflect each user intent immediately. A late
    // enable/start completion must not overwrite a newer Hide request.
    const bool pending = persistencePending;
    persistencePending = true; reconcile();
    if (!pending) { persistencePending = false; persist(); }
}
void TrayController::persist()
{
    persistencePending = true; pendingDesired = desired;
    settings.systemd()->operate("aerial-tray.service", desired ? "enableStart" : "disable");
}
void TrayController::reconcile()
{
    if (!desired || !available) item.reset();
    else if (!item) {
        item = std::make_unique<TrayItem>(menu, watcherOwner);
        connect(item.get(), &TrayItem::openRequested, this, [this](const QVariantMap &platform) { emit openRequested(-1, platform); });
        connect(item.get(), &TrayItem::registrationFailed, this, [this, failed = QPointer<TrayItem>(item.get())] {
            if (!failed || item.get() != failed) return;
            problem = "Couldn't show the tray icon. Check the desktop tray, then try again."; item.reset(); publish();
        }, Qt::QueuedConnection);
        problem.clear(); sample();
    }
    publish(); emit changed();
}
void TrayController::sample()
{
    const auto facts = settings.statusModel()->facts();
    const auto visual = TrayPresentation::project(facts, settings.formatSettings(),
        settings.serviceProperties().value("NextCheck").toLongLong(), QDateTime::currentDateTime());
    statusLine->setText(visual.statusLine);
    scheduleLine->setText(visual.scheduleLine);
    const auto id = facts.value("primaryActionId").toString();
    const auto reason = id == "fetch-videos" || id == "stop-download" ? settings.cache()->actionReason() : QString();
    const auto label = id.isEmpty() ? QString("Check service status") : id == "fetch-videos" ? QString("Download now")
        : facts.value("primaryActionLabel").toString();
    transfer->setEnabled(reason.isEmpty());
    transfer->setText(reason.isEmpty() ? label : label + " - " + reason);
    pause->setText(facts.value("secondaryActionId").toString().isEmpty() ? "Review settings" : facts.value("secondaryActionLabel").toString());
    if (item) {
        static const auto attention = iconPayload(TrayPresentation::Glyph::Attention);
        const auto icon = visual.glyph == TrayPresentation::Glyph::Attention ? attention
            : iconPayload(visual.glyph, visual.progress);
        item->update(visual.needsAttention ? "NeedsAttention" : "Active", icon, attention,
            visual.statusLine + '\n' + visual.scheduleLine);
    }
}
void TrayController::publish()
{
    const bool persistent = settings.systemd()->persistentlyEnabled("aerial-tray.service");
    QString message = !available ? "No desktop tray was found. An enabled startup preference is kept until a tray returns."
        : !settings.systemd()->available() ? "This session has no systemd user manager. Add aerial-settings --tray to compositor autostart to keep it across logins."
        : desired && !persistent ? "Shown for this session. Startup is not enabled; check the user unit."
        : "Status and quick actions in the tray. Comes back each time you log in when turned on.";
    if (!problem.isEmpty()) message += " " + problem;
    const auto note = !available ? QString("No desktop tray was found. The startup preference is kept until a tray returns.")
        : !settings.systemd()->available() ? QString("No systemd user manager. Use compositor autostart to keep the tray icon across logins.")
        : desired && !persistent ? QString("Shown for this session. Startup is not enabled.") : QString("Status and quick actions in the panel, from login.");
    const auto error = settings.systemd()->operationErrors().value("aerial-tray.service").toString();
    settings.setTrayState({{"available", available}, {"on", desired}, {"visible", bool(item)}, {"persistent", persistent}, {"message", message},
        {"note", note}, {"pending", persistencePending}, {"error", problem.isEmpty() && settings.systemd()->available() ? error : problem}});
}
}
