#include "companion_client.h"
#include "read-permissions.h"
#include <QCoreApplication>
#include <QDBusConnectionInterface>
#include <QDBusReply>
#include <QDBusMessage>
#include <QElapsedTimer>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>
#include <functional>

class PropertyObserver : public QObject {
    Q_OBJECT
public:
    QList<QVariantMap> updates;
public slots:
    void changed(const QString &interface, const QVariantMap &values, const QStringList &)
    {
        if (interface == "org.aeriallock.Aerial1") updates.append(values);
    }
};

static bool until(const std::function<bool()> &predicate)
{
    QElapsedTimer deadline; deadline.start();
    while (deadline.elapsed() < 5000) {
        if (predicate()) return true;
        QTest::qWait(10);
    }
    return false;
}

int main(int argc, char **argv)
{
    if (!ordinaryReadPermissions()) return 1;
    QCoreApplication app(argc, argv);
    Aerial::registerBusTypes();
    if (argc != 3) return 2;
    QTemporaryDir root;
    if (!root.isValid()) return 1;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("AERIAL_LOCK_SHELL", QString::fromLocal8Bit(argv[2]));
    for (const auto &key : {"XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME", "XDG_RUNTIME_DIR"})
        env.insert(key, root.path() + "/" + key);
    // This API fixture requests no remote source, independent of future bundled
    // defaults. Missing-config inheritance has its own controlled fixtures.
    const auto configPath = env.value("XDG_CONFIG_HOME") + "/aerial-lock/config.json";
    if (!QDir().mkpath(QFileInfo(configPath).absolutePath())) return 1;
    QFile initial(configPath);
    if (!initial.open(QIODevice::WriteOnly) || initial.write("{\"sources\":[]}") != 14) return 1;
    initial.close();
    QProcess service;
    service.setProcessEnvironment(env);
    service.start(QString::fromLocal8Bit(argv[1]), {});
    if (!service.waitForStarted(5000)) return 1;
    struct Retire { QProcess &process; ~Retire() { process.terminate(); if (!process.waitForFinished(5000)) { process.kill(); process.waitForFinished(5000); } } } retire{service};
    auto bus = QDBusConnection::sessionBus();
    QElapsedTimer deadline; deadline.start();
    while (!bus.interface()->isServiceRegistered("org.aeriallock.Aerial1").value() && deadline.elapsed() < 5000) {
        if (service.state() == QProcess::NotRunning) qFatal("service failed to start: %s", service.readAllStandardError().constData());
        QTest::qWait(10);
    }
    CompanionClient client("org.aeriallock.Aerial1", "/org/aeriallock/Aerial1", bus);
    PropertyObserver observer;
    if (!bus.connect("org.aeriallock.Aerial1", "/org/aeriallock/Aerial1", "org.freedesktop.DBus.Properties", "PropertiesChanged",
                     &observer, SLOT(changed(QString,QVariantMap,QStringList)))) qFatal("property subscription failed");
    if (!client.settingsDiagnostics().isEmpty() || client.defaultSources().size() != 1 || client.lastCheck() != 0)
        qFatal("initial presentation properties failed");
    auto first = client.GetSettings(); first.waitForFinished();
    if (first.isError()) qFatal("GetSettings: %s", qPrintable(first.error().message()));
    const auto revision = first.argumentAt<2>();
    auto accepted = client.UpdateSettings(revision, R"({"idle":{"timeoutSeconds":42}})"); accepted.waitForFinished();
    if (accepted.isError()) qFatal("UpdateSettings: %s", qPrintable(accepted.error().message()));
    auto conflict = client.UpdateSettings(revision, R"({"language":"fr"})"); conflict.waitForFinished();
    if (!conflict.isError() || !conflict.error().name().endsWith(".Conflict")) qFatal("stale API update did not conflict");
    auto after = client.GetSettings(); after.waitForFinished();
    auto user = QJsonDocument::fromJson(after.argumentAt<0>().toUtf8()).object();
    if (user.contains("language") || user.value("idle").toObject().value("timeoutSeconds").toInt() != 42) qFatal("transaction data lost");
    auto invalid = client.UpdateSettings(after.argumentAt<2>(), R"({"cache":{"maxBytes":-1},"language":"fr"})"); invalid.waitForFinished();
    if (!invalid.isError() || !invalid.error().name().endsWith(".InvalidSetting")) qFatal("invalid update accepted");
    auto paused = client.SetPaused(true); paused.waitForFinished();
    if (paused.isError()) qFatal("SetPaused failed");
    after = client.GetSettings(); after.waitForFinished();
    if (QJsonDocument::fromJson(after.argumentAt<1>().toUtf8()).object().value("acquisition").toObject().value("automatic").toObject().value("enabled").toBool()) qFatal("pause did not persist");
    auto props = QDBusMessage::createMethodCall("org.aeriallock.Aerial1", "/org/aeriallock/Aerial1", "org.freedesktop.DBus.Properties", "GetAll");
    props << QString("org.aeriallock.Aerial1");
    QDBusReply<QVariantMap> values = bus.call(props);
    if (!values.isValid() || values.value().value("MaxBytes").metaType().id() != QMetaType::ULongLong
        || values.value().value("MaxBytes").toULongLong() != 10000000000ULL) qFatal("byte properties are not uint64");
    auto sources = client.ListSources(); sources.waitForFinished();
    if (sources.isError() || !sources.value().isEmpty()) qFatal("ListSources did not preserve explicit empty list");
    auto mismatch = client.EnsureContent({{"profile", "different"}, {"height", 2160}}); mismatch.waitForFinished();
    if (!mismatch.isError() || !mismatch.error().name().endsWith(".ProfileMismatch")) qFatal("ensure profile not isolated");
    auto ensure = client.EnsureContent({{"profile", client.profile()}, {"height", 1080}}); ensure.waitForFinished();
    if (!ensure.isError() || !ensure.error().name().endsWith(".PolicyDeferred")) qFatal("ensure ignored pause");
    auto bad = client.Acquire({}, {{"command", "must-not-run"}}); bad.waitForFinished();
    if (!bad.isError() || !bad.error().name().endsWith(".InvalidSetting")) qFatal("unknown acquire option accepted");
    QSignalSpy added(&client, &CompanionClient::JobAdded);
    auto refreshed = client.Refresh({}); refreshed.waitForFinished();
    if (refreshed.isError() || refreshed.value().path() == "/") qFatal("refresh job not accepted");
    const auto object = refreshed.value();
    QDBusMessage jobGet = QDBusMessage::createMethodCall("org.aeriallock.Aerial1", object.path(), "org.freedesktop.DBus.Properties", "GetAll");
    jobGet << QString("org.aeriallock.Aerial1.Job1");
    QDBusReply<QVariantMap> job;
    deadline.restart();
    do { QTest::qWait(10); job = bus.call(jobGet); } while (job.isValid() && job.value().value("Cancellable").toBool() && deadline.elapsed() < 5000);
    if (!job.isValid() || job.value().value("Cancellable").toBool() || job.value().value("ErrorCode") != "NoRemoteSources"
        || job.value().value("Outcome") != "no-sources" || job.value().value("OutcomeScope").toStringList() != QStringList{"cache"}
        || job.value().value("ReceivedBytes").metaType().id() != QMetaType::ULongLong || added.isEmpty()) qFatal("durable job/property/signal contract failed");
    auto jobs = client.ListJobs(); jobs.waitForFinished();
    if (jobs.isError() || !jobs.value().contains(object)) qFatal("terminal job not listed");
    auto activity = client.ListActivity(0, 10); activity.waitForFinished();
    if (activity.isError() || activity.value().size() != 1) qFatal("explicit failure not listed in Activity");
    const auto incident = activity.value().first();
    if (incident.value("outcome") != "no-sources" || incident.value("severity") != "action"
        || incident.value("actionId") != "open-sources" || incident.value("scope").toStringList() != QStringList{"cache"})
        qFatal("Activity classification and scope not exported");
    auto playback = client.ReportPlayback("different", "unused"); playback.waitForFinished();
    if (!playback.isError() || !playback.error().name().endsWith(".ProfileMismatch")) qFatal("playback profile not isolated");
    auto noReply = QDBusMessage::createMethodCall("org.aeriallock.Aerial1", "/org/aeriallock/Aerial1", "org.aeriallock.Aerial1", "EnsureContent");
    noReply << QVariantMap{{"profile", client.profile()}};
    if (!bus.send(noReply)) qFatal("no-reply ensure send failed");
    // Refresh after the existence-only display preference transaction.
    after = client.GetSettings(); after.waitForFinished();
    // External exact-byte replacement is observed on the next transaction.
    const auto path = env.value("XDG_CONFIG_HOME") + "/aerial-lock/config.json";
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return 1;
    file.write("{ invalid"); file.close();
    auto stale = client.UpdateSettings(after.argumentAt<2>(), R"({"language":"fr"})"); stale.waitForFinished();
    if (!stale.isError() || !stale.error().name().endsWith(".Conflict")) qFatal("external edit was overwritten");
    after = client.GetSettings(); after.waitForFinished();
    invalid = client.UpdateSettings(after.argumentAt<2>(), R"({"language":"fr"})"); invalid.waitForFinished();
    if (!invalid.isError() || !invalid.error().name().endsWith(".InvalidSetting")) qFatal("malformed config not protected");
    if (!file.open(QIODevice::ReadOnly) || file.readAll() != "{ invalid") qFatal("malformed bytes changed");
    file.close();
    if (client.settingsDiagnostics().size() != 1 || client.settingsDiagnostics()[0].value("code") != "MalformedJson") qFatal("diagnostic property missing");
    if (!until([&] {
            for (const auto &update : observer.updates) if (update.contains("SettingsDiagnostics")) return true;
            return false;
        })) qFatal("diagnostic PropertiesChanged missing");
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return 1;
    file.close(); after = client.GetSettings(); after.waitForFinished();
    const auto emptyRevision = after.argumentAt<2>();
    observer.updates.clear();
    if (!QFile::setPermissions(path, {})) return 1;
    if (!until([&] { return client.settingsDiagnostics().value(0).value("code") == "UnreadableFile"; })) qFatal("permission-only diagnostic not watched");
    after = client.GetSettings(); after.waitForFinished();
    if (after.argumentAt<2>() != emptyRevision) qFatal("permission-only transition changed the empty invalid revision");
    if (!until([&] {
            for (const auto &update : observer.updates) {
                const auto diagnostics = qdbus_cast<Aerial::SourceList>(update.value("SettingsDiagnostics"));
                if (!diagnostics.isEmpty() && diagnostics[0].value("code") == "UnreadableFile") return true;
            }
            return false;
        })) qFatal("permission-only diagnostic signal missing");
    if (!QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner)) return 1;
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write("{\"sources\":[]}") != 14) return 1;
    file.close();
    if (!until([&] { return client.settingsDiagnostics().isEmpty(); })) qFatal("diagnostic recovery not watched");
    if (client.defaultSources().size() != 1) qFatal("empty effective sources erased bundle descriptor");
    puts("COMPANION_API_PASS: generated client/service, uint64 properties, job objects/signals, profile isolation, no-reply ensure, revisions and malformed-file preservation");
    return 0;
}
#include "companion-api-probe.moc"
