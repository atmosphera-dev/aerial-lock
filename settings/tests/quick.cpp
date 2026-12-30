#include "fixture.h"
#include "framebuffer-color.h"
#include "interactive-runtime.h"
#include "poster-provider.h"
#include <Appearance.h>
#include <QAccessible>
#include <QtQuickTest/quicktest.h>
#include <QQmlEngine>
#include <QSaveFile>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRunnable>
#include <QSGRendererInterface>
#include <QSGTextureProvider>
#include <QImage>
#include <QCryptographicHash>
#include <QtMath>
#include <QTouchEvent>
#include <QApplication>
#include <future>
#include <limits>
using namespace Aerial::Settings;
class QuickHarness : public SettingsController {
    Q_OBJECT
    Q_PROPERTY(QAbstractItemModel *referenceSources READ referenceSources CONSTANT)
    Q_PROPERTY(QString fixtureDirectory READ fixtureDirectory CONSTANT)
    Q_PROPERTY(int previewDpr READ previewDpr CONSTANT)
public:
    Aerial::Settings::Test::Fixture &fixture;
    InterActive::Appearance &appearanceState;
    QByteArray validConfig;
    std::unique_ptr<QPointingDevice> unrelatedTouch{QTest::createTouchDevice()};
    QPointer<QQuickWindow> touchWindow;
    QPointer<const QPointingDevice> touchDevice;
    std::optional<Aerial::Client::ServiceConnection::Snapshot> overviewFixtureBackup;
    quint64 fixtureActivityReads = 0;
    SourceRows referenceRows{this};
    QAbstractItemModel *referenceSources() { return &referenceRows; }
    QString fixtureDirectory() const { return fixture.root.path(); }
    int previewDpr() const { return qEnvironmentVariableIntValue("AERIAL_PREVIEW_DPR"); }
    const bool realMonitorSleep = qEnvironmentVariableIsSet("AERIAL_MONITOR_REAL");
    const QProcessEnvironment monitorEnvironment = QProcessEnvironment::systemEnvironment();
    std::shared_ptr<std::optional<Aerial::SystemMonitorSleep>> monitorAnswer;
    QProcess idleTool;
    QuickHarness(Aerial::Settings::Test::Fixture &fixture, InterActive::Appearance &appearanceState,
        std::shared_ptr<std::optional<Aerial::SystemMonitorSleep>> answer = std::make_shared<std::optional<Aerial::SystemMonitorSleep>>())
        : SettingsController(*fixture.service, nullptr, qEnvironmentVariableIsSet("AERIAL_MONITOR_REAL") ? MonitorSleepRead()
            : MonitorSleepRead([answer](bool) { return *answer; })), fixture(fixture), appearanceState(appearanceState), monitorAnswer(std::move(answer))
    {
        // QuickTest supplies the view instead of WindowController.
        colorSession()->attachView();
        if (!appearance(false)) qFatal("could not initialize the test appearance");
        QVariantList rows;
        const auto row = [](const char *id, const char *name, const char *description, const char *glyph, bool enabled, bool problem) {
            return QVariantMap{{"id", id}, {"name", name}, {"description", description}, {"glyph", glyph}, {"enabled", enabled}, {"problem", problem}, {"canRetry", problem}, {"pathDetail", qstrcmp(id, "folder") == 0}};
        };
        rows << row("apple", "Apple TV", "Apple aerials, 9 of 112 downloaded", "tv", true, false)
            << row("community", "Community 2026", "Community pack, 5 of 40 downloaded", "world", true, false)
            << row("folder", "My videos", "Folder, /home/alex/Videos/Aerial footage/Iceland 2025", "folder", true, false)
            << row("drone", "Drone flights", "Couldn't reach example.org. Try again from the menu.", "world", false, true);
        for (int i = 0; i < rows.size(); ++i) { auto entry = rows[i].toMap(); entry["canMoveUp"] = i > 0; entry["canMoveDown"] = i + 1 < rows.size(); rows[i] = entry; }
        referenceRows.synchronize(rows);
    }
    ~QuickHarness() override { stopMonitorTool(); restoreMonitorEnvironment(); colorSession()->detachView(); }
    Q_INVOKABLE bool usesRealMonitorSleep() const { return realMonitorSleep; }
    void restoreMonitorEnvironment()
    {
        for (const auto *key : {"NIRI_SOCKET", "HYPRLAND_INSTANCE_SIGNATURE", "SWAYSOCK"})
            if (monitorEnvironment.contains(key)) qputenv(key, monitorEnvironment.value(key).toUtf8()); else qunsetenv(key);
    }
    Q_INVOKABLE bool monitorSleepFixture(const QString &tool, int seconds, bool supported)
    {
        if (realMonitorSleep || monitorSleep().value("checking").toBool()) return false;
        *monitorAnswer = tool.isEmpty() ? std::nullopt : std::optional(Aerial::SystemMonitorSleep{tool, seconds});
        restoreMonitorEnvironment();
        if (supported) {
            if (qEnvironmentVariableIsEmpty("NIRI_SOCKET")) qputenv("NIRI_SOCKET", "/test-monitor-support");
        }
        else { qunsetenv("NIRI_SOCKET"); qunsetenv("HYPRLAND_INSTANCE_SIGNATURE"); qunsetenv("SWAYSOCK"); }
        refreshMonitorSleep();
        return true;
    }
    Q_INVOKABLE void resetMonitorSleepFixture()
    {
        if (!realMonitorSleep && !monitorSleep().value("checking").toBool()) {
            monitorAnswer->reset();
            restoreMonitorEnvironment();
            refreshMonitorSleep();
        }
    }
    Q_INVOKABLE bool startMonitorTool(const QString &tool, bool monitors)
    {
        if (!realMonitorSleep || (tool != "swayidle" && tool != "hypridle") || !stopMonitorTool()) return false;
        idleTool.setProcessEnvironment(monitorEnvironment);
        if (tool == "swayidle") idleTool.start(tool, {"-w", "timeout", "600", monitors ? "niri msg action power-off-monitors" : "true"});
        else {
            const auto path = fixture.root.filePath("hypridle.conf");
            QSaveFile file(path);
            const auto contents = QByteArray("listener {\n timeout = 600\n on-timeout = ")
                + (monitors ? "hyprctl dispatch dpms off" : "true") + "\n}\n";
            if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size() || !file.commit()) return false;
            idleTool.start(tool, {"-c", path});
        }
        return idleTool.waitForStarted(5000);
    }
    Q_INVOKABLE bool monitorToolRunning() const { return idleTool.state() == QProcess::Running; }
    Q_INVOKABLE bool stopMonitorTool()
    {
        if (idleTool.state() == QProcess::NotRunning) return true;
        idleTool.terminate();
        return idleTool.waitForFinished(5000);
    }
    Q_INVOKABLE bool requestWindowClose()
    {
        emit windowCloseRequested();
        return SettingsController::requestWindowClose();
    }
    Q_INVOKABLE SettingsController *coldController()
    {
        // A real controller before ServiceConnection::start(), with neither
        // a snapshot nor a cold-outage result. No timer race for "connecting".
        auto *service = new Aerial::Client::ServiceConnection(QDBusConnection::sessionBus(),
            fixture.paths, fixture.paths.bundle, this);
        return new SettingsController(*service, service);
    }
    Q_INVOKABLE bool setDecodeFixture(const QString &codec, const QString &decoder, int serial)
    {
        const QDir dir(fixture.paths.state);
        const auto path = dir.filePath("last-decode.json");
        if (serial == 0) {
            QFile::remove(dir.filePath("settings-decode-dismissed.json"));
            return !QFile::exists(path) || QFile::remove(path);
        }
        if (!QDir().mkpath(dir.absolutePath())) return false;
        const auto observed = serial < 0 ? qint64(1) : QDateTime::currentMSecsSinceEpoch() + serial * qint64(1000);
        QSaveFile file(path);
        const auto bytes = QJsonDocument(QJsonObject{{"codec", codec}, {"hwdecCurrent", decoder}, {"observedAt", observed},
            {"hwdecOption", "auto"}, {"renderer", "opengl"}}).toJson(QJsonDocument::Compact);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
    }
    Q_INVOKABLE bool blockDecodeDismissal(bool block)
    {
        const auto path = fixture.paths.state + "/settings-decode-dismissed.json";
        return block ? QDir().mkdir(path) : QDir().rmdir(path);
    }
    Q_INVOKABLE QString accessibleName(QObject *object)
    {
        const auto *interface = QAccessible::queryAccessibleInterface(object);
        return interface ? interface->text(QAccessible::Name) : QString();
    }
    Q_INVOKABLE QString accessibleDescription(QObject *object)
    {
        const auto *interface = QAccessible::queryAccessibleInterface(object);
        return interface ? interface->text(QAccessible::Description) : QString();
    }
    // The entry point of the accessibility bridge. The caller asserts the outcome.
    Q_INVOKABLE bool accessibleStep(QObject *object, bool up)
    {
        auto *interface = QAccessible::queryAccessibleInterface(object);
        auto *actions = interface ? interface->actionInterface() : nullptr;
        const auto action = up ? QAccessibleActionInterface::increaseAction() : QAccessibleActionInterface::decreaseAction();
        if (!actions || !actions->actionNames().contains(action)) return false;
        actions->doAction(action);
        return true;
    }
signals:
    void windowCloseRequested();
public:
    Q_INVOKABLE QObject *iconIn(QObject *object)
    {
        const auto *item = qobject_cast<QQuickItem *>(object);
        if (!item || !item->isVisible()) return nullptr;
        if (item->metaObject()->indexOfProperty("source") >= 0 && item->metaObject()->indexOfProperty("available") >= 0
            && item->metaObject()->indexOfProperty("mirrored") >= 0) return object;
        // Follow the painted tree, not ownership (which also reaches hidden popup visuals).
        for (auto *child : item->childItems()) if (auto *icon = iconIn(child)) return icon;
        return nullptr;
    }
    Q_INVOKABLE bool nativeRendering(QObject *object)
    {
        auto *item = qobject_cast<QQuickItem *>(object);
        return item && item->window() && QGuiApplication::platformName().startsWith("wayland")
            && item->window()->rendererInterface()->graphicsApi() != QSGRendererInterface::Software;
    }
    Q_INVOKABLE int inkPixels(QObject *object)
    {
        auto *item = qobject_cast<QQuickItem *>(object);
        if (!item || !item->window()) return 0;
        const auto frame = item->window()->grabWindow();
        const auto origin = item->mapToScene({0, 0});
        const double scale = double(frame.width()) / item->window()->width();
        const auto area = frame.copy(QRect(qRound(origin.x() * scale), qRound(origin.y() * scale),
            qRound(item->width() * scale), qRound(item->height() * scale)));
        if (area.isNull()) return 0;
        const auto background = area.pixelColor(0, 0);
        int ink = 0;
        for (int y = 0; y < area.height(); ++y) for (int x = 0; x < area.width(); ++x) {
            const auto color = area.pixelColor(x, y);
            if (qMax(qAbs(color.red() - background.red()), qMax(qAbs(color.green() - background.green()), qAbs(color.blue() - background.blue()))) > 32) ++ink;
        }
        return ink;
    }
    Q_INVOKABLE QVariantMap previewFrame(QObject *object)
    {
        auto *item = qobject_cast<QQuickItem *>(object);
        if (!item || !item->window()) return {};
        const auto frame = item->window()->grabWindow();
        const qreal dpr = frame.devicePixelRatio();
        const auto top = item->mapToScene({0, 0}) * dpr;
        const auto end = item->mapToScene({item->width(), item->height()}) * dpr;
        // Compare only complete pixels inside the surface, not the clip seam.
        const QRect crop(qCeil(top.x()), qCeil(top.y()), qFloor(end.x()) - qCeil(top.x()), qFloor(end.y()) - qCeil(top.y()));
        if (crop.isEmpty() || !frame.rect().contains(crop))
            return {{"dpr", dpr}, {"crop", crop}, {"frameSize", frame.size()}};
        const auto pixels = frame.copy(crop).convertToFormat(QImage::Format_RGB32);
        const auto hash = QCryptographicHash::hash(QByteArrayView(reinterpret_cast<const char *>(pixels.constBits()), pixels.sizeInBytes()), QCryptographicHash::Sha256);
        return {{"digest", QString::fromLatin1(hash.toHex())}, {"dpr", dpr}, {"width", crop.width()}, {"height", crop.height()}};
    }
    Q_INVOKABLE QSize previewTexturePixels(QObject *object)
    {
        QPointer item(qobject_cast<QQuickItem *>(object));
        if (!item || !item->window()) return {};
        auto *window = item->window();
        auto pixels = std::make_shared<std::promise<QSize>>();
        auto read = pixels->get_future();
        // The provider and its backing texture must be queried on the render thread.
        window->scheduleRenderJob(QRunnable::create([item, pixels] {
            auto *provider = item ? item->textureProvider() : nullptr;
            auto *texture = provider ? provider->texture() : nullptr;
            pixels->set_value(texture ? texture->textureSize() : QSize());
        }), QQuickWindow::AfterRenderingStage);
        window->update();
        return QTest::qWaitFor([&] { return read.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }, 5000)
            ? read.get() : QSize();
    }
    Q_INVOKABLE QString makePreviewImage()
    {
        const auto path = fixture.root.filePath("preview-fallback.png");
        QImage image(192, 120, QImage::Format_RGB32);
        image.fill(QColor("#396a39"));
        if (!image.save(path)) qFatal("could not write fallback image fixture");
        return path;
    }
    Q_INVOKABLE QVariantMap foreignPreview(bool legacy)
    {
        const auto directory = fixture.root.filePath("foreign-preview/.config/aerial-lock/themes");
        if (!QDir().mkpath(directory)) qFatal("could not make user themes fixture directory");
        const auto legacyPath = directory + "/Legacy.qml";
        const auto copiedPath = directory + "/Clockwork.qml";
        // Publish both before Qt first lists the fixture directory.
        if (!QFile::exists(legacyPath)) {
            QFile file(legacyPath);
            if (!file.open(QIODevice::WriteOnly)) qFatal("could not open legacy fixture");
            file.write("import QtQuick\nimport \"root:/Services\"\nimport \"root:/Modules/Lock\" as LockModule\n"
                       "FocusScope { id: root; required property LockContext context; "
                       "LockModule.AuthField { context: root.context; objectName: \"legacyEditor\" } }\n");
        }
        if (!QFile::exists(copiedPath) && !QFile::copy(fixture.paths.bundle + "/Themes/Clockwork.qml", copiedPath))
            qFatal("could not copy unchanged theme fixture");
        auto preview = themePreview("Clockwork.qml", QDateTime::currentDateTime());
        preview.insert("themeUrl", QUrl::fromLocalFile(legacy ? legacyPath : copiedPath));
        return preview;
    }
    Q_INVOKABLE void publishPreviewClip(bool present)
    {
        auto &snapshot = const_cast<Aerial::Client::ServiceConnection::Snapshot &>(fixture.service->snapshot());
        if (present) {
            const QString key(64, QLatin1Char('a'));
            const auto root = QFileInfo(fixture.paths.cache).absolutePath() + "/posters";
            const auto path = root + '/' + key + ".jpg";
            QImage image(320, 200, QImage::Format_RGB32);
            image.fill(QColor("#1739cc"));
            if (!QDir().mkpath(root) || !image.save(path)) qFatal("could not write poster fixture");
            snapshot.clips = {QVariantMap{{"key", key}, {"name", "Fixture film"}, {"sourceName", "Fixture source"},
                {"posterCaption", "A bend in the river"}, {"posterPath", path}}};
        } else {
            snapshot.clips.clear();
        }
        emit fixture.service->changed();
    }
    Q_INVOKABLE QVariantMap statusProjection(const QVariantMap &properties, const QVariantList &jobs)
    {
        auto snapshot = fixture.service->snapshot();
        snapshot.properties = properties; snapshot.jobs = jobs;
        return StatusModel::project(snapshot);
    }
    Q_INVOKABLE void publishOverviewFixture(const QVariantMap &properties, const QVariantList &jobs,
                                            const QVariantList &records, bool activityAvailable,
                                            const QString &activityError = {})
    {
        // This observer fixture substitutes a coherent client snapshot, not a
        // QML projection. Click/CLI, history publication and reconnection use
        // the unmodified private bus path in their own cases.
        auto &snapshot = const_cast<Aerial::Client::ServiceConnection::Snapshot &>(fixture.service->snapshot());
        if (!overviewFixtureBackup) overviewFixtureBackup = snapshot;
        snapshot = *overviewFixtureBackup;
        for (auto it = properties.cbegin(); it != properties.cend(); ++it) snapshot.properties.insert(it.key(), it.value());
        snapshot.jobs = jobs;
        snapshot.activity = records;
        snapshot.activityAvailable = activityAvailable;
        snapshot.activityError = activityError;
        // Each substituted page is a read of its own, unlike any real one.
        snapshot.activityRead = std::numeric_limits<quint64>::max() - ++fixtureActivityReads;
        emit fixture.service->changed();
    }
    Q_INVOKABLE void restoreOverviewFixture()
    {
        if (!overviewFixtureBackup) return;
        auto &snapshot = const_cast<Aerial::Client::ServiceConnection::Snapshot &>(fixture.service->snapshot());
        snapshot = std::move(*overviewFixtureBackup);
        overviewFixtureBackup.reset();
        emit fixture.service->changed();
    }
    Q_INVOKABLE bool focusSurface(QObject *object, int timeout = 5000)
    {
        auto *item = qobject_cast<QQuickItem *>(object);
        QPointer<QQuickWindow> window = item ? item->window() : nullptr;
        if (!window || !window->isVisible() || !QTest::qWaitForWindowExposed(window, timeout)) return false;
        if (QGuiApplication::platformName().startsWith("wayland") && !qEnvironmentVariableIsEmpty("NIRI_SOCKET")) {
            QProcess inventory; inventory.start("niri", {"msg", "-j", "windows"});
            if (!inventory.waitForFinished(5000) || inventory.exitCode()) return false;
            QStringList matches, titleMatches;
            for (const auto &entry : QJsonDocument::fromJson(inventory.readAllStandardOutput()).array()) {
                const auto candidate = entry.toObject();
                if (candidate.value("pid").toInteger() != QCoreApplication::applicationPid()) continue;
                const auto id = QString::number(candidate.value("id").toInteger());
                matches << id;
                if (candidate.value("title").toString() == window->title()) titleMatches << id;
            }
            if (matches.size() != 1 && titleMatches.size() == 1) matches = titleMatches;
            if (matches.size() != 1) return false;
            for (const auto *action : {"move-window-to-floating", "focus-window"}) {
                QProcess command; command.start("niri", {"msg", "action", action, "--id", matches.first()});
                if (!command.waitForFinished(5000) || command.exitCode()) return false;
            }
        } else {
            // Offscreen has no compositor; its QPA activation still sets focusWindow.
            window->requestActivate();
        }
        return QTest::qWaitFor([&] { return window && QGuiApplication::focusWindow() == window; }, timeout);
    }
    Q_INVOKABLE bool resizeSurface(QObject *object, int width, int height)
    {
        auto *item = qobject_cast<QQuickItem *>(object);
        if (!item || !item->window() || !focusSurface(object)) return false;
        auto *window = item->window();
        if (QGuiApplication::platformName().startsWith("wayland") && !qEnvironmentVariableIsEmpty("NIRI_SOCKET")) {
            window->setMaximumSize({16777215, 16777215});
            window->setMinimumSize({width, height}); window->setMaximumSize({width, height});
        }
        window->resize(width, height);
        // QWindow can report the requested size before QQuickWindow consumes its
        // resize event. Only then is the scene's new geometry queued for polish.
        return QTest::qWaitFor([&] {
            return window->width() == width && window->height() == height
                && window->contentItem()->size() == QSizeF(width, height);
        }, 5000)
            && QQuickTest::qWaitForPolish(window, 5000);
    }
    Q_INVOKABLE void releaseSurface(QObject *object)
    {
        auto *item = qobject_cast<QQuickItem *>(object);
        if (item && item->window() && QGuiApplication::platformName().startsWith("wayland") && !qEnvironmentVariableIsEmpty("NIRI_SOCKET")) {
            item->window()->setMinimumSize({0, 0}); item->window()->setMaximumSize({16777215, 16777215});
        }
    }
    Q_INVOKABLE bool appearance(bool dark)
    {
        const QString scheme = dark ? "dark" : "light";
        appearanceState.setInput({{"schemaVersion", 1}, {"scheme", scheme}, {"density", "compact"},
            {"tokens", QVariantMap{{"colors", QVariantMap{{"accent", QColor("#5795ec")}}},
                {"typography", QVariantMap{{"family", QApplication::font().family()}}}}}});
        return appearanceState.scheme() == scheme;
    }
    Q_INVOKABLE bool capture(QObject *object, const QString &name)
    {
        const auto directory = qEnvironmentVariable("AERIAL_REVAMP_CAPTURES");
        if (directory.isEmpty()) return true;
        // A software scene graph silently omits ShaderEffect artwork. Such
        // frames may exercise layouts, but cannot become visual evidence.
        if (!nativeRendering(object)) return false;
        auto *item = qobject_cast<QQuickItem *>(object);
        if (!item || !item->window() || !QDir().mkpath(directory)) return false;
        QJsonArray geometry;
        std::function<void(QQuickItem *)> visit = [&](QQuickItem *child) {
            if (!child->isVisible()) return;
            if (!child->objectName().isEmpty()) {
                const auto point = child->mapToScene({0, 0});
                geometry << QJsonObject{{"name", child->objectName()}, {"x", point.x()}, {"y", point.y()},
                    {"width", child->width()}, {"height", child->height()}, {"implicitWidth", child->implicitWidth()}};
            }
            for (auto *descendant : child->childItems()) visit(descendant);
        };
        // Item popups are reparented to the window overlay. Inventory the same
        // full frame we grab, including their actual header/body/footer items.
        visit(item->window()->contentItem());
        QFile report(directory + '/' + name + ".json");
        if (!report.open(QIODevice::WriteOnly) || report.write(QJsonDocument(geometry).toJson()) < 0) return false;
        return item->window()->grabWindow().save(directory + '/' + name + ".png");
    }
    Q_INVOKABLE bool frameContainsSurface(QObject *object)
    {
        const auto *item = qobject_cast<QQuickItem *>(object);
        if (!item || !item->window()) return false;
        const auto image = item->window()->grabWindow();
        const auto dpr = image.devicePixelRatio();
        const auto origin = item->mapToScene({0, 0});
        return !image.isNull() && image.rect().contains(QRectF(origin * dpr, item->size() * dpr).toAlignedRect());
    }
    Q_INVOKABLE QString edgeViolation(QObject *object, int sidebarWidth, int edge)
    {
        auto *item = qobject_cast<QQuickItem *>(object);
        if (!item || !item->window()) return "no exposed item";
        const auto image = item->window()->grabWindow();
        if (image.isNull()) return "no frame";
        return checkEdgePixels(image, {item->mapToScene({0, 0}), item->size()}, item->window()->size(), sidebarWidth, edge);
    }
    Q_INVOKABLE QString edgePixelFixture(qreal scale)
    {
        const QSize size(160, 100);
        QImage image(size * scale, QImage::Format_RGB32);
        image.fill(Qt::white);
        // At 2x the offending pixel is between the old even-coordinate samples.
        image.setPixelColor(21, 20, Qt::black);
        return checkEdgePixels(image, {{0, 0}, size}, size, 60, 24);
    }
    Q_INVOKABLE QString viewfinderEdgeViolation(QObject *object, int railWidth, int inset, bool top, bool bottom)
    {
        auto *item = qobject_cast<QQuickItem *>(object);
        if (!item || !item->window()) return "no exposed item";
        const auto image = item->window()->grabWindow();
        if (image.isNull()) return "no frame";
        return checkEdgePixels(image, {item->mapToScene({0, 0}), item->size()}, item->window()->size(),
                               railWidth, inset, true, top, bottom);
    }
    static QString checkEdgePixels(const QImage &image, const QRectF &surface, const QSize &logicalWindow, int sidebarWidth, int edge,
                                   bool viewfinder = false, bool top = true, bool bottom = true)
    {
        if (logicalWindow.isEmpty() || surface.isEmpty()) return "empty test surface";
        const auto scaleX = qreal(image.width()) / logicalWindow.width(), scaleY = qreal(image.height()) / logicalWindow.height();
        const QRect physical = QRectF(surface.x() * scaleX, surface.y() * scaleY,
            surface.width() * scaleX, surface.height() * scaleY).toAlignedRect();
        if (!image.rect().contains(physical))
            return "surface has not reached the requested size";
        const auto distance = [](const QColor &a, const QColor &b) { return qMax(qAbs(a.red() - b.red()), qMax(qAbs(a.green() - b.green()), qAbs(a.blue() - b.blue()))); };
        const auto canvas = image.pixelColor(physical.topLeft()), content = image.pixelColor(physical.topRight());
        for (int py = physical.top(); py <= physical.bottom(); ++py) for (int px = physical.left(); px <= physical.right(); ++px) {
            const auto x = (px + .5) / scaleX - surface.x(), y = (py + .5) / scaleY - surface.y();
            if (x < 0 || y < 0 || x >= surface.width() || y >= surface.height()) continue;
            const bool verticalEdge = (top && y < edge) || (bottom && y >= surface.height() - edge);
            const bool sidebar = x < sidebarWidth;
            const auto railInset = viewfinder ? 8 : edge;
            const bool sidebarEdge = sidebar && (y < railInset || y >= surface.height() - railInset || x < railInset || x >= sidebarWidth - railInset);
            const auto pageStart = sidebarWidth + (viewfinder ? 0 : 1);
            const bool pageEdge = x >= pageStart && (verticalEdge || x < pageStart + edge
                || x >= surface.width() - edge);
            const bool barLane = (viewfinder || !verticalEdge) && x >= surface.width() - 16 && x < (viewfinder ? surface.width() : surface.width() - 8);
            if (!(sidebarEdge || (pageEdge && !barLane))) continue;
            const auto color = image.pixelColor(px, py), background = sidebar ? canvas : content;
            const auto delta = distance(color, background);
            if (delta <= 3) continue;
            // Same one-pixel fringe classifier as the approved mock's measure.py:
            // low-coverage antialias pixels beside a stronger horizontal pixel.
            const int chroma = qMax(color.red(), qMax(color.green(), color.blue())) - qMin(color.red(), qMin(color.green(), color.blue()));
            const bool fringe = delta < 96 && (chroma > 12 || delta < 16)
                && ((px > physical.left() && distance(image.pixelColor(px - 1, py), background) > delta)
                    || (px < physical.right() && distance(image.pixelColor(px + 1, py), background) > delta));
            if (!fringe) return QString("unexpected edge pixel at %1,%2: %3 (background %4)").arg(px).arg(py).arg(color.name(), background.name());
        }
        return {};
    }
    Q_INVOKABLE QVariantList pixels(QObject *object, const QVariantList &points)
    {
        auto *item = qobject_cast<QQuickItem *>(object);
        if (!item || !item->window()) qFatal("pixel probe requires an exposed item");
        auto *window = item->window();
        const auto image = window->grabWindow();
        if (image.isNull()) qFatal("pixel probe could not grab the window");
        QVariantList result;
        for (const auto &entry : points) {
            const auto point = entry.toMap();
            const auto scene = item->mapToScene({point.value("x").toDouble(), point.value("y").toDouble()});
            const QPoint pixel(qRound(scene.x() * image.width() / window->width()), qRound(scene.y() * image.height() / window->height()));
            if (!image.rect().contains(pixel)) qFatal("pixel probe point is outside the window image");
            result << image.pixelColor(pixel);
        }
        return result;
    }
    Q_INVOKABLE bool framebufferColorEqual(const QColor &sample, const QColor &expected)
    {
        return Aerial::Settings::Test::framebufferColorEqual(sample, expected);
    }
    Q_INVOKABLE void observeTouch(QObject *object)
    {
        auto *item = qobject_cast<QQuickItem *>(object);
        if (!item || !item->window()) qFatal("touch observation requires an exposed item");
        if (touchWindow) touchWindow->removeEventFilter(this);
        touchWindow = item->window(); touchDevice.clear(); touchWindow->installEventFilter(this);
    }
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == touchWindow && event->type() == QEvent::TouchBegin)
            touchDevice = static_cast<QTouchEvent *>(event)->pointingDevice();
        return QObject::eventFilter(watched, event);
    }
    Q_INVOKABLE void cancelTouch(QObject *object)
    {
        auto *item = qobject_cast<QQuickItem *>(object);
        if (!item || item->window() != touchWindow || !touchDevice) qFatal("touch cancel requires its observed sequence device");
        QTouchEvent event(QEvent::TouchCancel, touchDevice);
        QCoreApplication::sendEvent(touchWindow, &event);
    }
    Q_INVOKABLE QVariant saved(const QString &key)
    {
        QJsonValue value(QJsonDocument::fromJson(fixture.cli({"config", "show", "--json"})).object());
        for (const auto &part : key.split('.')) value = value.toObject().value(part);
        return value.toVariant();
    }
    Q_INVOKABLE void externalEdit(const QString &key, const QString &json) { fixture.cli({"config", "set", key, json}); }
    Q_INVOKABLE QString settingsRevision() const { return fixture.service->snapshot().revision; }
    Q_INVOKABLE void configureTray(bool available, bool on, bool persistent = false) { setTrayState({{"available", available}, {"on", on}, {"persistent", persistent}, {"message", "Desktop tray fixture"}}); }
    Q_INVOKABLE void writePreviewTheme(const QString &name, const QString &mode)
    {
        const auto directory = QFileInfo(fixture.paths.config).absolutePath() + "/themes";
        if ((name != "Macintosh.qml" && name != "Minimal.qml" && name != "Custom.qml") || !QDir().mkpath(directory)) qFatal("preview directory failed");
        const auto theme = directory + '/' + name;
        if (mode.isEmpty()) { QFile::remove(theme); return; }
        QSaveFile file(theme);
        if (!file.open(QIODevice::WriteOnly)) qFatal("theme fixture failed");
        if (mode == "syntax") file.write("import QtQuick\nRectangle { color: }\n");
        else if (mode == "runtime") file.write("import QtQuick\nimport AerialLock.Services\nRectangle { required property LockContext context; Component.onCompleted: { throw new Error('Theme fixture runtime') } }\n");
        else if (mode == "clock") file.write("import QtQuick\nimport AerialLock.Services\nRectangle { required property LockContext context; "
            "Text { objectName: \"addedClock\"; text: context.clock.timeText; font.family: context.clock.fontFamily } }\n");
        else {
            const auto color = QColor(mode).name().toLatin1();
            file.write("import QtQuick\nimport AerialLock.Services\nRectangle { required property LockContext context; objectName: \"liveUserFixture\"; color: \"" + color + "\" }\n");
        }
        if (!file.commit()) qFatal("theme fixture publish failed");
    }
    Q_INVOKABLE void stopService() { fixture.daemon.terminate(); if (!fixture.daemon.waitForFinished(5000)) qFatal("fixture did not stop"); }
    Q_INVOKABLE void seedHistory()
    {
        stopService();
        const auto now = QDateTime::currentDateTime();
        const auto path = fixture.paths.state + "/activity/" + now.date().toString("yyyy-MM") + ".json";
        if (!QDir().mkpath(QFileInfo(path).absolutePath())) qFatal("history fixture directory failed");
        QSaveFile file(path);
        const auto seconds = now.toSecsSinceEpoch();
        const QJsonArray rows{QJsonObject{{"id", "1"}, {"kind", "check"}, {"outcome", "catalogue-checked"}, {"severity", "info"}, {"open", false},
            {"firstAt", seconds}, {"lastAt", seconds}, {"count", 1}, {"scope", QJsonArray{"fixture"}}, {"events", QJsonArray{"fixture-check"}},
            {"sourceIds", QJsonArray{"fixture"}}, {"sourceNames", QJsonArray{"Fixture source"}}, {"manifestChanged", true}, {"clips", QJsonArray{}}}};
        if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(QJsonObject{{"schema", 1}, {"records", rows}}).toJson()) < 0
            || !file.commit()) qFatal("history fixture publication failed");
        startService();
    }
    Q_INVOKABLE bool historyEmpty()
    {
        const auto history = QJsonDocument::fromJson(fixture.cli({"activity", "--json"}));
        return history.isArray() && history.array().isEmpty();
    }
    Q_INVOKABLE void startService() { fixture.daemon.start(QString(AERIAL_SETTINGS_TEST_SOURCE) + "/companion/aerial", {}); if (!fixture.daemon.waitForStarted()) qFatal("fixture did not start"); }
    Q_INVOKABLE void breakConfig()
    {
        QFile file(fixture.paths.config); if (!file.open(QIODevice::ReadOnly)) qFatal("fixture config read failed"); validConfig = file.readAll(); file.close();
        QSaveFile broken(fixture.paths.config); if (!broken.open(QIODevice::WriteOnly)) qFatal("fixture config open failed"); broken.write("{\n\"broken\":\n}"); if (!broken.commit()) qFatal("fixture publish failed");
    }
    Q_INVOKABLE bool brokenBytesUnchanged()
    {
        QFile file(fixture.paths.config); return file.open(QIODevice::ReadOnly) && file.readAll() == "{\n\"broken\":\n}";
    }
    Q_INVOKABLE void repairConfig()
    {
        QSaveFile repaired(fixture.paths.config); if (!repaired.open(QIODevice::WriteOnly)) qFatal("fixture config open failed"); repaired.write(validConfig); if (!repaired.commit()) qFatal("fixture publish failed");
    }
};
#include "viewfinder-fonts.h"
#include "theme-runtime.h"

class Setup : public QObject {
    Q_OBJECT
public:
    Aerial::Settings::Test::Fixture fixture;
public slots:
    void applicationAvailable()
    {
        registerTypes();
        if (!fixture.start()) qFatal("settings QML service fixture failed");
        Aerial::Settings::registerViewfinderFonts(fixture.paths.bundle);
        qmlRegisterSingletonType<QuickHarness>("AerialLock.SettingsTest", 1, 0, "Harness", [](QQmlEngine *engine, QJSEngine *) -> QObject * {
            return engine->property("aerialHarness").value<QObject *>();
        });
    }
    void qmlEngineAvailable(QQmlEngine *engine)
    {
        configureInterActive(*engine);
        configureThemeRuntime(*engine, fixture.paths.bundle);
        // Render fixtures own this engine's appearance. Live portal binding
        // and palette fallbacks have their own integration probe.
        auto *appearance = engine->singletonInstance<InterActive::Appearance *>("InterActive.Foundation", "Appearance");
        if (!appearance) qFatal("missing test appearance singleton");
        auto *harness = new QuickHarness(fixture, *appearance);
        engine->addImageProvider("posters", new PosterProvider(harness->posterIndex()));
        harness->setParent(engine);
        QQmlEngine::setObjectOwnership(harness, QQmlEngine::CppOwnership);
        engine->setProperty("aerialHarness", QVariant::fromValue<QObject *>(harness));
    }
};
QUICK_TEST_MAIN_WITH_SETUP(settings, Setup)
#include "quick.moc"
