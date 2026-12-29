#include "../companion/transfer.h"
#include "../companion/manifest-store.h"
#include "../companion/transfer-queue.h"
#include "../companion/policy-monitor.h"
#include "../companion/service.h"
#include "../companion/job-object.h"
#include "../common/client/client-support.h"
#include "../common/content-snapshot.h"
#include "fsync-fixture.h"
#include <QCoreApplication>
#include <QDBusVirtualObject>
#include <QDBusMetaType>
#include <QDBusConnectionInterface>
#include <QDBusPendingReply>
#include <QDBusReply>
#include <QDirIterator>
#include <QFile>
#include <QJsonDocument>
#include <QImageReader>
#include "common/daylight-record.h"
#include "companion/daylight-sampling.h"
#include "companion/poster-frame.h"
#include "companion/poster-format.h"
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QProcess>
#include <QSignalSpy>
#include <QScopeGuard>
#include <QSocketNotifier>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QtEndian>
#include <QtTest>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/eventfd.h>
#include <sys/file.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace Aerial;

// Count the real enumeration boundary, including any scan started by a
// projected eviction fit. No counters or test flags in the daemon.
static qsizetype enumerations = 0;
extern "C" DIR *__real_fdopendir(int fd);
extern "C" DIR *__wrap_fdopendir(int fd)
{
    ++enumerations;
    return __real_fdopendir(fd);
}

// Qt's fork fallback releases a new child with this call. Dying here is the
// worst moment for the parent.
static bool dieAtChildRelease = false;
enum WorkerStart { ReachedRelease = 70, Started, NotStarted };
extern "C" int eventfd_write(int fd, eventfd_t value)
{
    if (dieAtChildRelease) _exit(ReachedRelease);
    static const auto real = reinterpret_cast<int (*)(int, eventfd_t)>(dlsym(RTLD_NEXT, "eventfd_write"));
    return real(fd, value);
}

static QString diskFixtureRoot;
static quint64 diskFixtureBytes;
static unsigned long diskFixtureAllocationUnit = 1;
static int diskFixtureChecks = 0;
static std::function<quint64()> diskFixtureAvailable;
extern "C" int __real_fstatvfs(int fd, struct statvfs *stats);
extern "C" int __wrap_fstatvfs(int fd, struct statvfs *stats)
{
    const auto rc = __real_fstatvfs(fd, stats);
    if (!rc && !diskFixtureRoot.isEmpty() && QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd)) == diskFixtureRoot) {
        ++diskFixtureChecks;
        stats->f_frsize = diskFixtureAllocationUnit;
        stats->f_bavail = (diskFixtureAvailable ? diskFixtureAvailable() : diskFixtureBytes) / diskFixtureAllocationUnit;
    }
    return rc;
}

static quint64 fixtureBytes(const QString &path)
{
    quint64 total = 0;
    QDirIterator files(path, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (files.hasNext()) { files.next(); total += files.fileInfo().size(); }
    return total;
}

static QJsonObject cleanupRow(const QString &id, int month)
{
    const auto at = QDateTime(QDate(2026, month, 15), QTime(12, 0)).toSecsSinceEpoch();
    return ActivityLog::fromJob(id, {{"kind", "prune"}, {"state", "succeeded"}, {"finishedAt", at},
        {"prune", QJsonObject{{"removedFiles", 1}}}}).last().toObject();
}

static QByteArray activityDocument(const QJsonArray &rows)
{
    return QJsonDocument(QJsonObject{{"schema", 1}, {"records", rows}}).toJson(QJsonDocument::Compact);
}

static QByteArray fileBytes(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// The contents of every set-aside copy of one Activity file.
static QList<QByteArray> keptCopies(const QString &root, const QString &name)
{
    QList<QByteArray> copies;
    const QDir activity(root + "/activity");
    for (const auto &copy : activity.entryList({name + ".unreadable-*"}, QDir::Files | QDir::Hidden)) copies.append(fileBytes(activity.filePath(copy)));
    return copies;
}

// Names, kinds, link targets and contents: equal only if nothing was touched.
static QMap<QString, QByteArray> activityFiles(const QString &root)
{
    QMap<QString, QByteArray> files;
    const QDir activity(root + "/activity");
    for (const auto &entry : activity.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot)) {
        const auto kind = entry.isSymLink() ? "link " + entry.symLinkTarget().toUtf8() : entry.isDir() ? QByteArray("directory") : QByteArray("file");
        files[entry.fileName()] = kind + '\n' + (entry.isDir() ? QByteArray() : fileBytes(entry.filePath()));
    }
    return files;
}

static QStringList activityIds(const QJsonArray &rows)
{
    QStringList ids;
    for (const auto &row : rows) ids.append(row.toObject().value("id").toString());
    return ids;
}

// The receipt that produced each row, newest first.
static QStringList activityReceipts(const QJsonArray &rows)
{
    QStringList receipts;
    for (const auto &row : rows) receipts.append(row.toObject().value("events").toArray().first().toString().section(':', 0, 0));
    return receipts;
}

// A manual job that fills the disk, then one that downloads a clip and so
// resolves the problem.
static QJsonObject failureAndRecovery(qint64 at)
{
    return {{"failed", QJsonObject{{"kind", "manual"}, {"state", "failed"}, {"finishedAt", at}, {"errorCode", "DiskPressure"},
                {"outcome", "disk-full"}, {"scope", QJsonArray{"cache"}}, {"sources", QJsonArray{"source"}},
                {"scopedResults", QJsonObject{{"source/asset", QJsonObject{{"sourceId", "source"}, {"code", "ProbeFailed"},
                    {"outcome", "video-invalid"}}}}}}},
            {"recovered", QJsonObject{{"kind", "manual"}, {"state", "succeeded"}, {"finishedAt", at + 1},
                {"downloadedClips", QJsonArray{QJsonObject{{"key", "clip"}, {"sourceId", "source"}}}}}}};
}

// Newest first: which job, which outcome, and whether it is still open.
static QStringList activitySummary(const ActivityLog &log)
{
    const auto rows = log.page(0, 10).rows;
    auto summary = activityReceipts(rows);
    for (qsizetype i = 0; i < rows.size(); ++i) {
        const auto row = rows.at(i).toObject();
        summary[i] += ' ' + row.value("outcome").toString() + (row.value("open").toBool() ? " open" : "");
    }
    return summary;
}
static const QStringList failureThenRecovery{"recovered downloaded", "failed disk-full", "failed video-invalid open"};

// Run one operation in a child that dies at its nth fsync, on either side of
// each durable change. Returns false once the operation finishes without dying.
static bool crashAtSync(int nth, const std::function<void()> &operation)
{
    const auto child = fork();
    if (child < 0) qFatal("fork failed");
    if (!child) {
        failSync = [&nth](int) { if (!--nth) _exit(42); return false; };
        operation();
        _exit(0);
    }
    int status = 0;
    if (waitpid(child, &status, 0) != child || !WIFEXITED(status)) qFatal("crash fixture failed");
    return WEXITSTATUS(status) == 42;
}

class ScriptedReply : public QNetworkReply {
public:
    ScriptedReply(const QNetworkRequest &request, const QByteArray &body, QObject *parent)
        : QNetworkReply(parent), body(body)
    {
        setRequest(request);
        setUrl(request.url());
        open(ReadOnly | Unbuffered);
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, 200);
        setHeader(QNetworkRequest::ContentLengthHeader, body.size());
        setRawHeader("ETag", "\"scripted\"");
    }
    bool isSequential() const override { return true; }
    qint64 bytesAvailable() const override { return (gated ? 0 : offered - offset) + QNetworkReply::bytesAvailable(); }
    void abort() override { setFinished(true); }
    void gate() { gated = true; }
    void offer(qint64 end, bool eof = false)
    {
        offered = end;
        gated = false;
        if (eof) setFinished(true);
        emit readyRead();
        if (eof) emit finished();
    }
protected:
    qint64 readData(char *destination, qint64 maximum) override
    {
        const auto count = std::min(maximum, bytesAvailable());
        if (!count) return isFinished() ? -1 : 0;
        std::memcpy(destination, body.constData() + offset, count);
        offset += count;
        return count;
    }
private:
    QByteArray body;
    qint64 offset = 0, offered = 0;
    bool gated = false;
};

class ScriptedNetwork : public QNetworkAccessManager {
public:
    ScriptedNetwork(QPointer<ScriptedReply> &current, const QByteArray &body, QObject *parent)
        : QNetworkAccessManager(parent), current(current), body(body) {}
protected:
    QNetworkReply *createRequest(Operation, const QNetworkRequest &request, QIODevice *) override
    {
        current = new ScriptedReply(request, body, this);
        return current;
    }
private:
    QPointer<ScriptedReply> &current;
    QByteArray body;
};

class JobPropertyObserver : public QObject {
    Q_OBJECT
public:
    QList<QVariantMap> updates;
public slots:
    void changed(const QString &interface, const QVariantMap &values, const QStringList &)
    {
        if (interface == "org.aeriallock.Aerial1.Job1") updates.append(values);
    }
};

class PolicyPeer : public QDBusVirtualObject {
public:
    const QString nm = "org.freedesktop.NetworkManager", up = "org.freedesktop.UPower";
    const QString manager = "/org/freedesktop/NetworkManager", power = "/org/freedesktop/UPower";
    const QString primary = manager + "/ActiveConnection/1", vpn = manager + "/ActiveConnection/2", device = manager + "/Devices/1";
    QDBusConnection bus;
    QMap<QString, QVariantMap> data;
    QList<QDBusMessage> held;
    QString hold;
    QStringList calls;
    PolicyPeer() : bus(QDBusConnection::connectToBus(QDBusConnection::SessionBus, "policy-fixture"))
    {
        data[manager] = {{"State", uint(70)}, {"Connectivity", uint(4)}, {"Metered", uint(2)},
            {"PrimaryConnection", QVariant::fromValue(QDBusObjectPath(primary))},
            {"ActiveConnections", QVariant::fromValue(QList<QDBusObjectPath>{QDBusObjectPath(primary)})}};
        data[primary] = {{"Type", "802-3-ethernet"}, {"State", uint(2)}, {"Default", true}, {"Vpn", false},
            {"Devices", QVariant::fromValue(QList<QDBusObjectPath>{QDBusObjectPath(device)})}};
        data[device] = {{"Metered", uint(2)}};
        data[power] = {{"OnBattery", false}};
        if (!bus.registerVirtualObject(manager, this, QDBusConnection::SubPath)
            || !bus.registerVirtualObject(power, this) || !bus.registerService(nm) || !bus.registerService(up)) qFatal("policy peer registration failed");
    }
    ~PolicyPeer()
    {
        bus.unregisterService(nm); bus.unregisterService(up);
        bus.unregisterObject(manager, QDBusConnection::UnregisterTree); bus.unregisterObject(power);
        QDBusConnection::disconnectFromBus("policy-fixture");
    }
    QString introspect(const QString &) const override { return {}; }
    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override
    {
        calls.append(message.interface() + "." + message.member());
        if (message.interface() != "org.freedesktop.DBus.Properties" || message.member() != "GetAll") {
            connection.send(message.createErrorReply(QDBusError::UnknownMethod, "read-only peer")); return true;
        }
        if (message.path() == hold) held.append(message);
        else connection.send(message.createReply(QVariantList{data.value(message.path())}));
        return true;
    }
    void update(const QString &path, const QVariantMap &patch, const QStringList &invalidated = {})
    {
        for (auto it = patch.begin(); it != patch.end(); ++it) data[path][it.key()] = it.value();
        for (const auto &key : invalidated) data[path].remove(key);
        auto message = QDBusMessage::createSignal(path, "org.freedesktop.DBus.Properties", "PropertiesChanged");
        const auto interface = path == manager ? nm : path == power ? up : path.contains("/Devices/") ? nm + ".Device" : nm + ".Connection.Active";
        message << interface << patch << invalidated;
        if (!bus.send(message)) qFatal("policy signal failed");
    }
};

class HttpFixture : public QTcpServer {
public:
    QByteArray media;
    QList<QByteArray> requests;
    QMap<QByteArray, QByteArray> bodies;
    QMap<QByteArray, QString> modes;
    QMap<QByteArray, QByteArray> redirects;
    QString mode = "full";
    QPointer<QTcpSocket> controlled;
    HttpFixture()
    {
        if (!listen(QHostAddress::LocalHost)) qFatal("fixture bind failed");
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (hasPendingConnections()) {
                auto *socket = nextPendingConnection();
                auto buffer = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buffer] {
                    *buffer += socket->readAll();
                    if (!buffer->contains("\r\n\r\n") || socket->property("answered").toBool()) return;
                    socket->setProperty("answered", true);
                    requests.append(*buffer);
                    const auto target = buffer->split(' ').value(1);
                    const auto mode = modes.value(target, this->mode);
                    if (mode == "hold-all" || (mode == "hold" && !buffer->startsWith("HEAD "))) return;
                    if (mode == "drip") {
                        socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 8\r\n\r\n");
                        auto *timer = new QTimer(socket);
                        connect(timer, &QTimer::timeout, socket, [socket, timer, count = 0]() mutable {
                            socket->write("x");
                            if (++count == 8) { timer->stop(); socket->disconnectFromHost(); }
                        });
                        timer->start(40);
                        return;
                    }
                    QByteArray status = "200 OK", body = bodies.value(target, media), extra = "ETag: \"fixture-one\"\r\n";
                    if (mode == "retry") { status = "429 Too Many Requests"; body.clear(); extra += "Retry-After: 120\r\n"; }
                    if (mode == "conditional" && buffer->contains("If-None-Match:")) { status = "304 Not Modified"; body.clear(); }
                    if (mode == "unsolicited-304-once") { status = "304 Not Modified"; body.clear(); modes[target] = "full"; }
                    if (target == "/redirect") {
                        status = "302 Found"; body.clear(); extra = "Location: /clip\r\n";
                    } else if (redirects.contains(target)) {
                        status = "302 Found"; body.clear(); extra = "Location: " + redirects.value(target) + "\r\n";
                    } else if (target == "/emptyredirect") {
                        status = "302 Found"; body.clear(); extra = "Location: \r\n";
                    } else if (target == "/unsafe") {
                        status = "302 Found"; body.clear(); extra = "Location: file:///etc/passwd\r\n";
                    } else if (mode == "206" || mode == "validator-change" || mode == "missing-validator" || mode == "416") {
                        const QRegularExpression range("Range: bytes=([0-9]+)-", QRegularExpression::CaseInsensitiveOption);
                        const auto match = range.match(QString::fromLatin1(*buffer));
                        if (match.hasMatch()) {
                            const auto offset = match.captured(1).toLongLong();
                            if (mode == "416") {
                                status = "416 Range Not Satisfiable"; body.clear();
                                extra += "Content-Range: bytes */" + QByteArray::number(media.size()) + "\r\n";
                            } else {
                                status = "206 Partial Content"; body = media.mid(offset);
                                if (mode == "validator-change") extra = "ETag: \"fixture-two\"\r\n";
                                if (mode == "missing-validator") extra.clear();
                                extra += "Content-Range: bytes " + QByteArray::number(offset) + '-'
                                    + QByteArray::number(media.size() - 1) + '/' + QByteArray::number(media.size()) + "\r\n";
                            }
                        }
                    }
                    if (mode == "missing") { status = "404 Not Found"; body.clear(); }
                    const auto declared = body.size() + (mode == "lying-length" ? 1 : 0);
                    const bool head = buffer->startsWith("HEAD ");
                    if (head) body.clear();
                    if (mode == "interrupted") body = body.left(body.size() / 2);
                    if (mode == "hold-partial" && !head) {
                        socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "
                            + QByteArray::number(declared) + "\r\n" + extra + "\r\n" + body.left(body.size() / 2));
                        return;
                    }
                    if (mode == "controlled" && !head) {
                        controlled = socket;
                        socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "
                            + QByteArray::number(declared) + "\r\n" + extra + "\r\n");
                        return;
                    }
                    if (mode == "chunked") {
                        socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nTransfer-Encoding: chunked\r\n" + extra + "\r\n");
                        if (!head) socket->write(QByteArray::number(body.size(), 16) + "\r\n" + body + "\r\n0\r\n\r\n");
                    } else if (head && mode == "head-unknown") {
                        socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\n" + extra + "\r\n");
                    } else {
                        socket->write("HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Length: "
                            + QByteArray::number(declared) + "\r\n" + extra + "\r\n");
                        socket->write(body);
                    }
                    socket->disconnectFromHost();
                });
            }
        });
    }
    QUrl url(const QString &path = "/clip") const { return QUrl(QString("http://127.0.0.1:%1%2").arg(serverPort()).arg(path)); }
};

class TransferTests : public QObject {
    Q_OBJECT
public:
    QString probe;
    QByteArray media;
    std::unique_ptr<QTemporaryDir> root;
    Representation rep(const QUrl &url) const
    {
        Representation value;
        value.sourceId = "fixture"; value.assetId = "clip"; value.url = url;
        value.height = 1080; value.variant = "url-1080-H264";
        value.key = contentDigest(url.toEncoded()); value.bytes = media.size();
        return value;
    }
    ConfigPaths queueConfig(const QString &root, const QJsonArray &sources, bool enabled = false)
    {
        OwnedDirectory directory(root + "/config", true);
        const QJsonObject automatic{{"enabled", enabled}};
        if (!directory.replace("config.json", QJsonDocument(QJsonObject{{"sources", sources},
            {"cache", QJsonObject{{"maxBytes", 1000000}}},
            {"acquisition", QJsonObject{{"automatic", automatic}}}}).toJson())) qFatal("queue config write failed");
        return {QStringLiteral(AERIAL_TEST_SOURCE), root + "/config/config.json", root + "/cache", root + "/state", root + "/run"};
    }
    QJsonObject source(HttpFixture &server, const QString &id = "fixture")
    {
        return {{"id", id}, {"type", "community"}, {"name", id}, {"source", server.url("/" + id + ".json").toString()}};
    }
    QByteArray manifest(const QStringList &assets)
    {
        QJsonArray entries;
        for (const auto &id : assets) entries.append(QJsonObject{{"id", id}, {"url-1080-H264", id + ".mp4"}});
        return QJsonDocument(QJsonObject{{"assets", entries}}).toJson();
    }
    static bool ended(TransferQueue &queue, const QString &job) { return queue.job(job).contains("finishedAt"); }
    bool seedQueueClip(CacheStore &cache, const Representation &clip, qint64 completedAt)
    {
        const int fd = cache.openPartial(clip.key, true);
        if (fd < 0) return false;
        const bool written = cache.append(fd, media) && fsync(fd) == 0;
        cache.closePartial(fd);
        return written && cache.complete(clip, {{"initialFrameDecoded", true}}, completedAt);
    }
    struct CommandResult { int code; QByteArray out, error; };
    CommandResult cli(const QProcessEnvironment &environment, const QStringList &arguments, bool legacy = false)
    {
        QProcess process; process.setProcessEnvironment(environment);
        QSignalSpy finished(&process, &QProcess::finished);
        process.start(QStringLiteral(AERIAL_TEST_SOURCE) + (legacy ? "/Scripts/aerial-lock-fetch" : "/cli/aerialctl"), arguments);
        if (!process.waitForStarted(5000)) qFatal("CLI failed to start");
        // Dispatch the peer/server event loop until the child actually exits,
        // rather than adding a polling sleep to every CLI transaction.
        if (process.state() != QProcess::NotRunning) finished.wait(20000);
        if (process.state() != QProcess::NotRunning) qFatal("CLI did not finish: %s", qPrintable(arguments.join(' ')));
        return {process.exitCode(), process.readAllStandardOutput(), process.readAllStandardError()};
    }
private slots:
    void initTestCase()
    {
        root = std::make_unique<QTemporaryDir>(); QVERIFY(root->isValid());
        QProcess ffmpeg;
        const auto path = root->path() + "/fixture.mp4";
        ffmpeg.start("ffmpeg", {"-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i", "testsrc2=size=96x64:rate=10",
            "-frames:v", "12", "-c:v", "libx264", "-movflags", "+faststart", "-y", path});
        QVERIFY(ffmpeg.waitForFinished(20000)); QCOMPARE(ffmpeg.exitCode(), 0);
        QFile file(path); QVERIFY(file.open(QIODevice::ReadOnly)); media = file.readAll(); QVERIFY(media.size() > 1000);
    }
    void fullAndProbe()
    {
        QTemporaryDir directory; CacheStore cache(directory.path() + "/cache"); QVERIFY(cache.valid()); cache.configure(1000000, 0);
        HttpFixture server; server.media = media; HttpTransport transport;
        auto representation = rep(server.url()); representation.checksum = contentDigest(media).toLatin1();
        Transfer transfer(cache, transport, representation, probe, {}, [] { return 123; });
        QSignalSpy done(&transfer, &Transfer::finished); transfer.start();
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 20000);
        QVERIFY2(transfer.error().isEmpty(), qPrintable(transfer.error()));
        QVERIFY(cache.contains(representation.key));
        ContentSnapshot snapshot(cache.path()); QVERIFY(snapshot.valid()); QCOMPARE(snapshot.entries().size(), 1);
        const auto entry = snapshot.entries()[0].toObject();
        QCOMPARE(entry.value("assetId").toString(), "clip");
        QVERIFY(entry.value("probe").toObject().value("initialFrameDecoded").toBool());
        QCOMPARE(entry.value("probe").toObject().value("width").toInt(), 96);
        QVERIFY(entry.value("probe").toObject().value("poster").toBool());
        const auto poster = cache.posterFile(representation.key);
        QCOMPARE(QImageReader(poster).format(), QByteArray("jpeg"));
        QCOMPARE(QImageReader(poster).size().width(), posterExtent);
        QVERIFY(QFileInfo(poster).size() <= maximumPosterBytes);
        const auto still = cache.stillRecord(representation.key);
        QCOMPARE(QImageReader(still.path).size(), QSize(96, 64));
        QCOMPARE(still.time, entry.value("probe").toObject().value("posterTime").toDouble(-1.));
        QFile file(entry.value("path").toString()); QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), media);
    }

    void activityHistory()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto january = QDateTime(QDate(2026, 1, 31), QTime(23, 0)).toSecsSinceEpoch();
        const auto february = january + 7200;
        const auto row = [](const QString &id, qint64 at, const QString &outcome = "connection-failed", const QString &scope = "one") {
            const bool problem = outcome != "cleaned-up";
            return QJsonObject{{"kind", problem ? "problem" : "cleanup"}, {"outcome", outcome},
                {"severity", problem ? "action" : "normal"}, {"firstAt", at}, {"lastAt", at}, {"count", 1},
                {"scope", QJsonArray{scope}}, {"open", problem}, {"events", QJsonArray{id}}, {"clips", QJsonArray{}}};
        };
        const auto first = row("failure-1", january), next = row("failure-2", february);
        QCOMPARE(ActivityLog::coalesceIncident(first, next).value("count").toInt(), 2);
        QVERIFY(ActivityLog::coalesceIncident(first, row("different", february, "unknown-failure")).isEmpty());
        QVERIFY(ActivityLog::coalesceIncident(first, row("still-factual", february, "cleaned-up")).isEmpty());
        QVERIFY(ActivityLog::coalesceIncident(first, row("other-scope", february, "connection-failed", "two")).isEmpty());
        ActivityLog activity(root.path());
        QVERIFY(activity.append(first));
        QVERIFY(activity.append(row("unrelated-cleanup", january + 1, "cleaned-up", "cache")));
        QVERIFY(activity.append(next));
        QCOMPARE(activity.page(0, 500).rows.size(), 2);
        const auto repeat = activity.page(0, 500).rows.last().toObject();
        QCOMPARE(repeat.value("count").toInt(), 2);
        QCOMPARE(repeat.value("firstAt").toInteger(), january);
        QCOMPARE(repeat.value("lastAt").toInteger(), february);
        QVERIFY(QFileInfo::exists(root.path() + "/activity/2026-01.json"));
        QVERIFY(!QFileInfo::exists(root.path() + "/activity/2026-02.json"));
        QVERIFY(activity.append(row("other-one", february, "source-untrusted")));
        QVERIFY(activity.append(row("other-two", february, "video-invalid")));
        QVERIFY(QFileInfo::exists(root.path() + "/activity/2026-02.json"));
        const auto newest = activity.page(0, 1).rows.first().toObject();
        QCOMPARE(newest.value("outcome").toString(), "video-invalid");
        const auto older = activity.page(newest.value("id").toString().toULongLong(), 500).rows;
        QCOMPARE(older.size(), 3);
        QCOMPARE(older.first().toObject().value("outcome").toString(), "source-untrusted");
        ActivityLog restarted(root.path());
        QCOMPARE(restarted.page(0, 2).rows, activity.page(0, 2).rows);
        QVERIFY(restarted.clear());
        QVERIFY(restarted.page(0, 500).rows.isEmpty());
        QVERIFY(!QFileInfo::exists(root.path() + "/activity/2026-01.json"));

        const QJsonObject jobs{{"automatic", QJsonObject{{"finishedAt", january}, {"kind", "automatic"}, {"state", "succeeded"}}},
                               {"job", QJsonObject{{"finishedAt", january}, {"kind", "refresh"}, {"state", "succeeded"}}}};
        QVERIFY(restarted.seedFrom(jobs));
        QVERIFY(restarted.page(0, 500).rows.isEmpty());
        ActivityLog fresh(root.path() + "/fresh");
        QVERIFY(fresh.seedFrom(jobs));
        QCOMPARE(fresh.page(0, 500).rows.size(), 1);
        QVERIFY(fresh.seedFrom(jobs));
        QCOMPARE(fresh.page(0, 500).rows.first().toObject().value("count").toInt(), 1);

        const QJsonArray cleanup{row("cleanup", february, "cleaned-up")};
        QVERIFY(fresh.stage("uncommitted", cleanup));
        auto unfinished = jobs; // A job has a receipt from the start, and only finished ones expire.
        unfinished["uncommitted"] = QJsonObject{{"state", "downloading"}};
        QVERIFY(fresh.recoverStaged(unfinished));
        QCOMPARE(fresh.page(0, 500).rows.size(), 1);
        QVERIFY(fresh.stage("job", cleanup));
        ActivityLog recovered(root.path() + "/fresh");
        QVERIFY(recovered.recoverStaged(jobs));
        QCOMPARE(recovered.page(0, 500).rows.size(), 2);
        QVERIFY(recovered.stage("job", cleanup));
        QVERIFY(recovered.recoverStaged(jobs));
        QCOMPARE(recovered.page(0, 500).rows.first().toObject().value("count").toInt(), 1);
        QVERIFY(activity.append(first));
        QVERIFY(activity.append(QJsonObject{{"outcome", "ready"}, {"recovery", true}, {"lastAt", february}, {"scope", QJsonArray{"one"}}}));
        QVERIFY(activity.append(next));
        QCOMPARE(activity.page(0, 500).rows.size(), 2);
        QCOMPARE(activity.page(0, 1).rows.first().toObject().value("count").toInt(), 1);
    }

    void acquisitionOutcomeClassification()
    {
        QCOMPARE(describeOutcome(outcomeFromId("outcome-from-a-newer-service")).title, QString("Unknown outcome"));
        QCOMPARE(classifyOutcome({"automatic", "CacheFull", true, 10}), Outcome::CacheFull);
        QCOMPARE(classifyOutcome({"manual", "CacheFull", true, 10}), Outcome::StorageLimit);
        QCOMPARE(classifyOutcome({"manual", "CacheFull", false, 10}), Outcome::StorageOff);
        QCOMPARE(classifyOutcome({"manual", "DiskPressure", true, 10}), Outcome::DiskFull);
        QCOMPARE(classifyOutcome({"automatic", "StorageError", true, 1}), Outcome::StorageError);
        QCOMPARE(classifyOutcome({"automatic", "Initializing", true, 1}), Outcome::Waiting);
        for (const auto &operation : {"automatic", "observation"}) {
            QCOMPARE(classifyOutcome({operation, "Timeout", true, 1, false, 1}), Outcome::Waiting);
            QCOMPARE(classifyOutcome({operation, "Timeout", true, 1, false, 2}), Outcome::ConnectionFailed);
            QCOMPARE(classifyOutcome({operation, "HttpError", true, 1, true, 1}), Outcome::ConnectionFailed);
        }
        QCOMPARE(classifyOutcome({"manual", "Timeout", true, 1, false, 1}), Outcome::ConnectionFailed);
        QVERIFY(!describeOutcome(Outcome::Waiting).activity);
        QVERIFY(!describeOutcome(Outcome::CacheFull).activity);
        QCOMPARE(canonicalOutcomeScope({"b", "a", "b"}), (QStringList{"a", "b"}));
        for (const auto kind : {Outcome::DiskFull, Outcome::StorageError, Outcome::StorageLimit, Outcome::CacheFull, Outcome::StorageOff})
            QVERIFY(cacheOutcome(kind));
        for (const auto kind : {Outcome::SourceIncompatible, Outcome::SourceUntrusted, Outcome::ConnectionFailed, Outcome::VideoInvalid})
            QVERIFY(!cacheOutcome(kind));
    }

    void activityOverCapRecoveryKeepsFailedFitOpen()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        ActivityLog activity(root.path());
        const auto at = QDateTime::currentSecsSinceEpoch();
        const QJsonObject fit{{"kind", "problem"}, {"outcome", "storage-limit"}, {"reason", "CacheFull"},
            {"severity", "action"}, {"scope", QJsonArray{"cache"}}, {"open", true}, {"events", QJsonArray{"fit"}},
            {"firstAt", at}, {"lastAt", at}, {"count", 1}, {"clips", QJsonArray{}}, {"targets", QJsonArray{}}};
        auto over = fit;
        over["reason"] = "OverCap";
        over["events"] = QJsonArray{"cap"};
        over["targets"] = QJsonArray{"over-cap"};
        QVERIFY(activity.append(fit));
        QVERIFY(activity.append(over));
        QVERIFY(activity.append(QJsonObject{{"outcome", "ready"}, {"recovery", true}, {"lastAt", at},
            {"scope", QJsonArray{"cache"}}, {"targets", QJsonArray{"over-cap"}}}));
        const auto rows = activity.page(0, 10).rows;
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.first().toObject().value("reason").toString(), QString("OverCap"));
        QVERIFY(!rows.first().toObject().value("open").toBool());
        QCOMPARE(rows.last().toObject().value("reason").toString(), QString("CacheFull"));
        QVERIFY(rows.last().toObject().value("open").toBool());
    }

    void activityKeepsPartialFailuresAndRecoversExactTarget()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        ActivityLog log(root.path());
        const auto report = [&](const QString &id, const QJsonObject &results, bool downloaded = false) {
            QJsonObject job{{"kind", "manual"}, {"state", "succeeded"}, {"finishedAt", 100000},
                {"sources", QJsonArray{"other", "fixture", "other"}}, {"scopedResults", results}};
            if (downloaded) job["downloadedClips"] = QJsonArray{QJsonObject{{"key", "good-clip"}, {"sourceId", "other"}}};
            for (const auto &row : ActivityLog::fromJob(id, job, {{"fixture", "Apple TV"}, {"other", "Other"}}))
                if (!log.append(row.toObject())) return false;
            return true;
        };
        const QJsonObject failure{{"sourceId", "fixture"}, {"outcome", "video-invalid"}, {"code", "ProbeFailed"}};
        const QJsonObject success{{"sourceId", "fixture"}, {"outcome", "ready"}, {"code", "Success"}};
        QVERIFY(report("first", {{"bad-clip", failure}, {"other-clip", success}}, true));
        const auto first = log.page(0, 500).rows;
        QCOMPARE(first.size(), 2);
        QCOMPARE(first.at(0).toObject().value("scope"), QJsonValue(QJsonArray{"fixture"}));
        QCOMPARE(first.at(1).toObject().value("scope"), QJsonValue(QJsonArray{"other"}));
        QCOMPARE(first.at(0).toObject().value("sourceNames"), QJsonValue(QJsonArray{"Apple TV"}));
        const auto id = first.at(0).toObject().value("id");
        QVERIFY(report("other-success", {{"other-clip", success}}));
        QVERIFY(report("repeat", {{"bad-clip", failure}}));
        QCOMPARE(log.page(0, 1).rows.at(0).toObject().value("count"), 2);
        QCOMPARE(log.page(0, 1).rows.at(0).toObject().value("id"), id);
        QVERIFY(report("recovery", {{"bad-clip", success}}));
        QVERIFY(report("recurrence", {{"bad-clip", failure}}));
        QCOMPARE(log.page(0, 500).rows.size(), 3);
        QCOMPARE(log.page(0, 1).rows.at(0).toObject().value("count"), 1);
        QVERIFY(log.page(0, 1).rows.at(0).toObject().value("id") != id);
    }

    void activityAnsweredSourceRecovery_data()
    {
        QTest::addColumn<QJsonValue>("answered");
        QTest::newRow("older-receipt") << QJsonValue(QJsonValue::Undefined);
        QTest::newRow("no-answer") << QJsonValue(false);
        QTest::newRow("answered") << QJsonValue(true);
    }

    void activityAnsweredSourceRecovery()
    {
        QFETCH(QJsonValue, answered);
        QTemporaryDir root;
        ActivityLog log(root.path());
        const auto report = [&](const QString &id, const QJsonObject &results) {
            for (const auto &row : ActivityLog::fromJob(id, {{"kind", "manual"}, {"state", "failed"}, {"finishedAt", 100000},
                     {"errorCode", "CacheFull"}, {"reportedScopedResult", true}, {"scopedResults", results}}))
                if (!log.append(row.toObject())) return false;
            return true;
        };
        const QJsonObject failure{{"sourceId", "fixture"}, {"code", "HttpError"}, {"outcome", "connection-failed"}};
        auto other = failure; other["sourceId"] = "other";
        QJsonObject full{{"sourceId", "fixture"}, {"code", "CacheFull"}, {"outcome", "storage-limit"}};
        QVERIFY(report("outage", {{"fixture-manifest", failure}, {"other-manifest", other}}));
        QVERIFY(report("full", {{"fixture-manifest", full}}));
        const auto before = log.page(0, 10).rows;
        QCOMPARE(before.size(), 3);
        if (!answered.isUndefined()) full["sourceAnswered"] = answered;
        QVERIFY(report("answered", {{"fixture-manifest", full}}));
        const auto rows = log.page(0, 10).rows;
        QCOMPARE(rows.size(), 3);
        for (const auto &value : rows) {
            const auto row = value.toObject();
            QVERIFY(!row.contains("sourceAnswered")); // The Activity row format stays unchanged.
            const bool recovered = answered.toBool() && row.value("scope") == QJsonArray{"fixture"};
            QCOMPARE(row.value("open").toBool(), !recovered);
            if (row.value("scope") == QJsonArray{"other"}) {
                for (const auto &prior : before)
                    if (prior.toObject().value("scope") == QJsonArray{"other"}) QCOMPARE(value, prior);
            }
        }
        QVERIFY(report("next-outage", {{"fixture-manifest", failure}}));
        QCOMPARE(log.page(0, 10).rows.size(), answered.toBool() ? 4 : 3);
        QCOMPARE(log.page(0, 1).rows.first().toObject().value("count").toInt(), answered.toBool() ? 1 : 2);
    }

    void activityAnsweredCacheNamedSource_data()
    {
        QTest::addColumn<bool>("replay");
        QTest::addColumn<bool>("shared");
        QTest::addColumn<bool>("targeted");
        for (const bool replay : {false, true})
            for (const auto &scope : {"targeted", "single", "shared"})
                QTest::newRow(qPrintable(QString("%1-%2").arg(replay ? "batch" : "direct", scope)))
                    << replay << (QString(scope) == "shared") << (QString(scope) == "targeted");
    }

    void activityAnsweredCacheNamedSource()
    {
        QFETCH(bool, replay);
        QFETCH(bool, shared);
        QFETCH(bool, targeted);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        ActivityLog log(root.path());
        const auto job = [](const QJsonObject &result) {
            return QJsonObject{{"kind", "manual"}, {"state", "failed"}, {"finishedAt", 100000},
                {"errorCode", "CacheFull"}, {"reportedScopedResult", true},
                {"scopedResults", QJsonObject{{"cache-manifest", result}}}};
        };
        const QJsonObject failure{{"sourceId", "cache"}, {"code", "HttpError"}, {"outcome", "connection-failed"}};
        auto connection = ActivityLog::fromJob("outage", job(failure)).first().toObject();
        if (shared) connection["scope"] = QJsonArray{"cache", "other"};
        if (!targeted) connection["targets"] = QJsonArray{};
        QVERIFY(log.append(connection));
        QJsonObject full{{"sourceId", "cache"}, {"code", "CacheFull"}, {"outcome", "storage-limit"}};
        for (const auto &row : ActivityLog::fromJob("full", job(full))) QVERIFY(log.append(row.toObject()));
        const auto before = log.page(0, 10).rows;
        QCOMPARE(before.size(), 2);
        const auto cacheId = before.first().toObject().value("id");
        full["sourceAnswered"] = true;
        const auto recovery = ActivityLog::fromJob("answered", job(full));
        if (replay) {
            QVERIFY(log.stage("answered", recovery));
            QVERIFY(log.commitStaged("answered"));
            ActivityLog restarted(root.path());
            QVERIFY(restarted.replay());
            QVERIFY(restarted.replay()); // Replaying twice cannot change the recovery's meaning.
        } else {
            for (const auto &row : recovery) QVERIFY(log.append(row.toObject()));
        }
        const auto page = log.page(0, 10);
        QVERIFY(page.ok);
        QCOMPARE(page.rows.size(), 2); // CacheFull coalesces; it must not close and reopen.
        const auto cache = page.rows.first().toObject();
        QCOMPARE(cache.value("outcome"), QJsonValue("storage-limit"));
        QCOMPARE(cache.value("id"), cacheId);
        QCOMPARE(cache.value("count").toInt(), 2);
        QVERIFY(cache.value("open").toBool());
        const auto source = page.rows.last().toObject();
        QCOMPARE(source.value("outcome"), QJsonValue("connection-failed"));
        QCOMPARE(source.value("open").toBool(), shared);
        QCOMPARE(source.value("scope"), shared ? QJsonValue(QJsonArray{"other"}) : QJsonValue(QJsonArray{"cache"}));
        QVERIFY(recovery.first().toObject().value("sourceOnly").toBool());
        for (const auto &row : page.rows) QVERIFY(!row.toObject().contains("sourceOnly"));
    }

    void jobDetailsKeepSourceAnswerInternal()
    {
        const QJsonObject result{{"code", "CacheFull"}, {"sourceId", "fixture"}, {"outcome", "storage-limit"}};
        QJsonObject record{{"kind", "manual"}, {"scopedResults", QJsonObject{{"manifest", result}}},
            {"sourceResults", QJsonObject{{"fixture", result}}}};
        const auto expected = record.toVariantMap();
        auto internal = result; internal["sourceAnswered"] = true;
        record["scopedResults"] = QJsonObject{{"manifest", internal}};
        auto bus = QDBusConnection::sessionBus();
        const QString path = "/aerial_test_job";
        JobObject object(path, bus, [&] { return record; }, nullptr);
        QVERIFY(bus.registerObject(path, &object, QDBusConnection::ExportAdaptors));
        const auto unregister = qScopeGuard([&] { bus.unregisterObject(path); });
        JobPropertyObserver observer;
        QVERIFY(bus.connect(bus.baseService(), path, "org.freedesktop.DBus.Properties", "PropertiesChanged",
                            &observer, SLOT(changed(QString,QVariantMap,QStringList))));
        object.update(record);
        QTRY_COMPARE(observer.updates.size(), 1);
        QCOMPARE(Client::unpack(observer.updates.first().value("Details")).toMap(), expected);
        auto message = QDBusMessage::createMethodCall(bus.baseService(), path, "org.freedesktop.DBus.Properties", "Get");
        message << QString("org.aeriallock.Aerial1.Job1") << QString("Details");
        QDBusPendingReply<QDBusVariant> reply = bus.asyncCall(message);
        QTRY_VERIFY(reply.isFinished());
        QVERIFY(!reply.isError());
        QCOMPARE(Client::unpack(reply.value().variant()).toMap(), expected);
        QCOMPARE(object.details(), expected);
        // The latest-read path must apply the same projection after an update.
        internal["sourceAnswered"] = false;
        record["scopedResults"] = QJsonObject{{"manifest", internal}};
        QCOMPARE(object.details(), expected);
    }

    void activityResumesPartialSeed()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto at = QDateTime(QDate(2026, 1, 15), QTime(12, 0)).toSecsSinceEpoch();
        const QJsonObject first{{"kind", "refresh"}, {"state", "succeeded"}, {"finishedAt", at}};
        const QJsonObject next{{"kind", "prune"}, {"state", "succeeded"}, {"finishedAt", at + 1},
            {"prune", QJsonObject{{"removedFiles", 1}}}};
        ActivityLog partial(root.path());
        const auto rows = ActivityLog::fromJob("first", first, {}, true);
        QCOMPARE(rows.size(), 1);
        QVERIFY(partial.append(rows.first().toObject()));
        QVERIFY(!QFileInfo::exists(root.filePath("activity/.seeded")));
        const auto firstImport = partial.page(0, 10).rows.first().toObject();

        ActivityLog restarted(root.path());
        QVERIFY(restarted.seedFrom({{"first", first}, {"next", next}}));
        QVERIFY(QFileInfo::exists(root.filePath("activity/.seeded")));
        const auto imported = restarted.page(0, 10).rows;
        QCOMPARE(imported.size(), 2);
        QCOMPARE(imported.first().toObject().value("outcome"), "cleaned-up");
        QCOMPARE(imported.last().toObject(), firstImport);
        QCOMPARE(imported.last().toObject().value("count"), 1);
        QVERIFY(restarted.seedFrom({{"first", first}, {"next", next}}));
        QCOMPARE(restarted.page(0, 10).rows, imported);
    }

    void activityPreservesCorruptSegmentAndSeedsReleasedReceipts()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        ActivityLog log(root.path());
        QVERIFY(log.clear()); // Keep the seeded marker, then discover an unreadable segment.
        const auto at = QDateTime(QDate(2026, 1, 15), QTime(12, 0)).toSecsSinceEpoch();
        const auto path = root.filePath("activity/2026-01.json");
        const QByteArray unreadable = R"({"schema":1,"records":[{"outcome":"disk-full"}]})";
        QFile corrupt(path);
        QVERIFY(corrupt.open(QIODevice::WriteOnly));
        QCOMPARE(corrupt.write(unreadable), unreadable.size());
        corrupt.close();
        const QJsonObject jobs{
            {"initial", QJsonObject{{"kind", "automatic"}, {"state", "deferred"}, {"errorCode", "Initializing"}, {"finishedAt", at}}},
            {"full", QJsonObject{{"kind", "automatic"}, {"state", "failed"}, {"errorCode", "CacheFull"}, {"finishedAt", at}}},
            {"manual", QJsonObject{{"kind", "manual"}, {"state", "failed"}, {"errorCode", "CacheFull"}, {"finishedAt", at}}},
            {"cleanup", QJsonObject{{"kind", "prune"}, {"state", "succeeded"}, {"finishedAt", at + 1}, {"prune", QJsonObject{{"removedFiles", 1}}}}},
        };
        QVERIFY(log.seedFrom(jobs));
        const auto rows = log.page(0, 500).rows;
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.at(0).toObject().value("outcome"), "cleaned-up");
        QCOMPARE(rows.at(1).toObject().value("outcome"), "storage-limit");
        const QDir activity(root.filePath("activity"));
        const auto preserved = activity.entryList({"2026-01.json.unreadable-*"}, QDir::Files);
        QCOMPARE(preserved.size(), 1);
        QFile saved(activity.filePath(preserved.first()));
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(saved.readAll(), unreadable);
        QVERIFY(log.seedFrom(jobs));
        QCOMPARE(log.page(0, 500).rows, rows);
    }

    void activityKeepsCursorAfterHighestSegmentQuarantine()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto cleanup = [](const QString &id, int month) {
            const auto at = QDateTime(QDate(2026, month, 15), QTime(12, 0)).toSecsSinceEpoch();
            return ActivityLog::fromJob(id, {{"kind", "prune"}, {"state", "succeeded"}, {"finishedAt", at},
                {"prune", QJsonObject{{"removedFiles", 1}}}}).last().toObject();
        };
        ActivityLog log(root.path());
        QVERIFY(log.append(cleanup("first", 1)));
        QVERIFY(log.append(cleanup("second", 2)));
        const auto original = log.page(0, 10);
        QVERIFY(original.ok && !original.historyId.isEmpty());
        const OwnedDirectory files(root.filePath("activity"));
        QVERIFY(files.replace("2026-02.json", "{unreadable"));
        ActivityLog restarted(root.path());
        const auto broken = restarted.page(0, 10);
        QCOMPARE(broken.historyId, original.historyId);
        QVERIFY(broken.ok);
        QCOMPARE(activityIds(broken.rows), QStringList{"1"});
        QCOMPARE(keptCopies(root.path(), "2026-02.json"), QList<QByteArray>{"{unreadable"});
        QVERIFY(restarted.seedFrom({}));
        QVERIFY(restarted.append(cleanup("third", 3)));
        const auto recovered = log.page(0, 10);
        QVERIFY(recovered.ok);
        QCOMPARE(recovered.historyId, original.historyId);
        QVERIFY(recovered.generation > original.generation);
        QCOMPARE(recovered.rows.first().toObject().value("id"), QJsonValue("3"));
        QVERIFY(restarted.clear());
        const auto empty = log.page(0, 10);
        QVERIFY(empty.ok && empty.rows.isEmpty());
        QVERIFY(empty.historyId != original.historyId && empty.generation > recovered.generation);
        QVERIFY(restarted.append(cleanup("after-clear", 4)));
        QCOMPARE(log.page(0, 10).rows.first().toObject().value("id"), QJsonValue("4"));
        QVERIFY(files.replace("state.json", "{unreadable"));
        QVERIFY(restarted.append(cleanup("after-corruption", 5)));
        const auto rebuilt = log.page(0, 10);
        QVERIFY(rebuilt.ok && rebuilt.historyId != empty.historyId);
        QCOMPARE(activityIds(rebuilt.rows), (QStringList{"5", "4"}));

        const QByteArray boundary = R"({"schema":1,"historyId":"f04ec167-cc44-4b7d-b200-5be411be38db",)"
            R"("generation":18446744073709551614,"nextCursor":18446744073709551614})";
        QVERIFY(files.replace("state.json", boundary));
        QVERIFY(restarted.append(cleanup("last-cursor", 5)));
        const auto last = log.page(0, 1);
        QVERIFY(last.ok);
        QCOMPARE(last.generation, std::numeric_limits<quint64>::max() - 1);
        QCOMPARE(last.rows.first().toObject().value("id"), QJsonValue("18446744073709551614"));
        QVERIFY(!restarted.append(cleanup("cursor-exhausted", 6)));
    }

    void activityReservesCursorAfterLegacyWrites_data()
    {
        QTest::addColumn<int>("legacyMonth");
        QTest::addColumn<bool>("readBeforeAppend");
        QTest::newRow("same-segment") << 1 << false;
        QTest::newRow("other-segment") << 2 << false;
        QTest::newRow("reader-first") << 2 << true;
    }

    void activityReservesCursorAfterLegacyWrites()
    {
        QFETCH(int, legacyMonth);
        QFETCH(bool, readBeforeAppend);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto cleanup = [](const QString &id, int month) {
            const auto at = QDateTime(QDate(2026, month, 15), QTime(12, 0)).toSecsSinceEpoch();
            return ActivityLog::fromJob(id, {{"kind", "prune"}, {"state", "succeeded"}, {"finishedAt", at},
                {"prune", QJsonObject{{"removedFiles", 1}}}}).last().toObject();
        };
        ActivityLog log(root.path());
        QVERIFY(log.append(cleanup("first", 1)));
        const auto before = log.page(0, 10);
        QVERIFY(before.ok);
        auto legacy = cleanup("legacy", legacyMonth);
        legacy["id"] = "2";
        auto legacyRows = legacyMonth == 1 ? before.rows : QJsonArray{};
        legacyRows.append(legacy);
        const OwnedDirectory files(root.filePath("activity"));
        QVERIFY(files.replace(QStringLiteral("2026-0%1.json").arg(legacyMonth),
            QJsonDocument(QJsonObject{{"schema", 1}, {"records", legacyRows}}).toJson(QJsonDocument::Compact)));

        ActivityLog restarted(root.path());
        if (readBeforeAppend) {
            const auto recovered = restarted.page(0, 10);
            QVERIFY(recovered.ok && recovered.generation > before.generation);
            QCOMPARE(recovered.rows.first(), QJsonValue(legacy));
        }
        QVERIFY(restarted.append(cleanup("after-upgrade", 1)));
        const auto after = restarted.page(0, 10);
        QVERIFY(after.ok && after.generation > before.generation);
        QCOMPARE(after.rows.size(), 3);
        QCOMPARE(after.rows.first().toObject().value("id"), QJsonValue("3"));
        QCOMPARE(after.rows.at(1), QJsonValue(legacy));
    }

    void activityCoalescesInTheOriginalMonth()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto failure = [](const QString &id, int month) {
            const auto at = QDateTime(QDate(2026, month, 15), QTime(12, 0)).toSecsSinceEpoch();
            return ActivityLog::fromJob(id, {{"kind", "manual"}, {"state", "failed"}, {"errorCode", "CacheFull"},
                {"finishedAt", at}}).last().toObject();
        };
        ActivityLog log(root.path());
        QVERIFY(log.append(failure("first", 1)));
        const auto first = log.page(0, 1);
        QVERIFY(log.append(failure("second", 2)));
        const auto second = log.page(0, 1);
        QVERIFY(first.ok && second.ok && second.generation > first.generation);
        QCOMPARE(second.historyId, first.historyId);
        const OwnedDirectory files(root.filePath("activity"));
        QVERIFY(!QFileInfo::exists(root.filePath("activity/2026-02.json")));
        const auto rows = QJsonDocument::fromJson(files.read("2026-01.json", 4096)).object().value("records").toArray();
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().toObject().value("count"), QJsonValue(2));

        // Legacy coalescing persisted a newer copy while leaving the old
        // incident in place. Import must not leave a shadow that can reappear.
        QTemporaryDir legacy;
        const OwnedDirectory oldFiles(legacy.filePath("activity"), true);
        const auto old = first.rows.first();
        const auto newest = second.rows.first();
        const auto segment = [](const QJsonValue &row) {
            return QJsonDocument(QJsonObject{{"schema", 1}, {"records", QJsonArray{row}}}).toJson(QJsonDocument::Compact);
        };
        QVERIFY(oldFiles.replace("2026-01.json", segment(old)));
        QVERIFY(oldFiles.replace("2026-02.json", segment(newest)));
        ActivityLog imported(legacy.path());
        const auto migrated = imported.page(0, 10);
        QVERIFY(migrated.ok);
        QCOMPARE(migrated.rows, QJsonArray{newest});
        struct stat newer{};
        QVERIFY(oldFiles.identity("2026-02.json", newer));
        QVERIFY(oldFiles.remove("2026-02.json", newer));
        QVERIFY(imported.page(0, 10).rows.isEmpty());
    }

    void activityClassifiesFiles()
    {
        QTemporaryDir root;
        const ActivityLog log(root.path());
        const OwnedDirectory files(root.filePath("activity"));
        const auto state = [&](const QString &name) {
            return log.classify(name, [](const QByteArray &bytes) { return bytes == "good"; }).state;
        };
        using State = ActivityLog::FileState;
        QCOMPARE(state("file"), State::Absent);
        QVERIFY(files.replace("file", "good"));
        QCOMPARE(state("file"), State::Valid);
        QVERIFY(files.replace("file", ""));
        QCOMPARE(state("file"), State::Damaged);
        QVERIFY(QFile::link(files.path() + "/file", files.path() + "/link"));
        QCOMPARE(state("link"), State::Unsafe);
        QVERIFY(QDir(files.path()).mkdir("directory"));
        QCOMPARE(state("directory"), State::Unsafe);
        QCOMPARE(::link(QFile::encodeName(files.path() + "/file").constData(), QFile::encodeName(files.path() + "/hard").constData()), 0);
        QCOMPARE(state("file"), State::Unsafe);
        QCOMPARE(state("hard"), State::Unsafe);
        QVERIFY(files.replace("closed", "bad"));
        QVERIFY(QFile::setPermissions(files.path() + "/closed", {}));
        // Root can still read it, and then sees the damage.
        QCOMPARE(state("closed"), geteuid() ? State::Unavailable : State::Damaged);
    }

    void activityRepairsDamagedMetadata_data()
    {
        QTest::addColumn<QString>("damage");
        QTest::addColumn<QString>("operation");
        for (const auto *damage : {"empty", "truncated", "wrong-schema"})
            for (const auto *operation : {"page", "append", "clear", "replay"})
                QTest::addRow("%s-%s", damage, operation) << QString(damage) << QString(operation);
    }

    void activityRepairsDamagedMetadata()
    {
        QFETCH(QString, damage);
        QFETCH(QString, operation);
        QTemporaryDir root;
        ActivityLog log(root.path());
        QVERIFY(log.append(cleanupRow("first", 1)));
        QVERIFY(log.append(cleanupRow("second", 2)));
        const auto original = log.page(0, 10);
        QVERIFY(original.ok);
        QVERIFY(log.stage("job", {cleanupRow("job", 3)}));
        const OwnedDirectory files(root.filePath("activity"));
        const auto intact = files.read("state.json", 4096);
        auto damaged = damage == "empty" ? QByteArray() : intact;
        if (damage == "truncated") damaged.chop(10);
        if (damage == "wrong-schema") damaged.replace("\"schema\":1", "\"schema\":2");
        QVERIFY(damaged != intact && files.replace("state.json", damaged));

        QStringList expected{"2", "1"};
        if (operation == "page") QVERIFY(log.page(0, 10).ok);
        if (operation == "append") { QVERIFY(log.append(cleanupRow("third", 3))); expected.prepend("3"); }
        if (operation == "clear") { QVERIFY(log.clear()); expected.clear(); }
        if (operation == "replay") {
            QVERIFY(log.recoverStaged({{"job", QJsonObject{{"finishedAt", 1}}}}));
            expected.prepend("3");
        }
        const auto repaired = log.page(0, 10);
        QVERIFY(repaired.ok);
        QVERIFY(!repaired.historyId.isEmpty() && repaired.historyId != original.historyId);
        QCOMPARE(activityIds(repaired.rows), expected);
        QCOMPARE(keptCopies(root.path(), "state.json"), QList<QByteArray>{damaged});
        QVERIFY(log.append(cleanupRow("later", 1)));
        const auto after = log.page(0, 10);
        QCOMPARE(after.historyId, repaired.historyId);
        const auto ids = activityIds(after.rows);
        QCOMPARE(ids.size(), expected.size() + 1);
        QCOMPARE(QSet<QString>(ids.begin(), ids.end()).size(), ids.size());
        QCOMPARE(keptCopies(root.path(), "state.json").size(), 1);
    }

    void activityKeepsValidRowsOfDamagedMonth()
    {
        QTemporaryDir root;
        ActivityLog log(root.path());
        QVERIFY(log.append(cleanupRow("first", 1)));
        QVERIFY(log.append(cleanupRow("second", 1)));
        QVERIFY(log.append(cleanupRow("other-month", 2)));
        const auto original = log.page(0, 10);
        const OwnedDirectory files(root.filePath("activity"));
        auto rows = QJsonDocument::fromJson(files.read("2026-01.json", 4096)).object().value("records").toArray();
        QCOMPARE(rows.size(), 2);
        rows.insert(1, QJsonObject{{"outcome", "disk-full"}});
        const auto damaged = activityDocument(rows);
        QVERIFY(files.replace("2026-01.json", damaged));
        const auto repaired = log.page(0, 10);
        QVERIFY(repaired.ok);
        QCOMPARE(repaired.rows, original.rows);
        QCOMPARE(repaired.historyId, original.historyId);
        QVERIFY(repaired.generation > original.generation);
        QCOMPARE(keptCopies(root.path(), "2026-01.json"), QList<QByteArray>{damaged});
        const auto files1 = activityFiles(root.path());
        QCOMPARE(log.page(0, 10).rows, original.rows);
        QCOMPARE(activityFiles(root.path()), files1);
    }

    void activitySetsAsideUnparseableMonthBesideDamagedMetadata()
    {
        QTemporaryDir root;
        ActivityLog log(root.path());
        for (int month = 1; month <= 3; ++month) QVERIFY(log.append(cleanupRow(QString::number(month), month)));
        const OwnedDirectory files(root.filePath("activity"));
        QVERIFY(files.replace("2026-02.json", "{broken month"));
        QVERIFY(files.replace("state.json", "{broken state"));
        const auto page = log.page(0, 10);
        QVERIFY(page.ok);
        QCOMPARE(activityIds(page.rows), (QStringList{"3", "1"}));
        QCOMPARE(keptCopies(root.path(), "2026-02.json"), QList<QByteArray>{"{broken month"});
        QCOMPARE(keptCopies(root.path(), "state.json"), QList<QByteArray>{"{broken state"});
        QVERIFY(log.append(cleanupRow("again", 2)));
        QCOMPARE(activityIds(log.page(0, 10).rows), (QStringList{"4", "3", "1"}));
    }

    void activityRefusesUnsafeFiles_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("kind");
        for (const auto *name : {"state.json", "2026-01.json"})
            for (const auto *kind : {"symlink", "dangling-symlink", "hard-link", "directory"})
                QTest::addRow("%s-%s", name, kind) << QString(name) << QString(kind);
    }

    void activityRefusesUnsafeFiles()
    {
        QFETCH(QString, name);
        QFETCH(QString, kind);
        QTemporaryDir root;
        ActivityLog log(root.path());
        QVERIFY(log.append(cleanupRow("first", 1)));
        QVERIFY(log.append(cleanupRow("second", 2)));
        const auto path = root.filePath("activity/" + name), outside = root.filePath("outside");
        QVERIFY(QFile::rename(path, outside)); // Valid contents, so only the kind of file is wrong.
        if (kind == "symlink") QVERIFY(QFile::link(outside, path));
        if (kind == "dangling-symlink") QVERIFY(QFile::link(root.filePath("missing"), path));
        if (kind == "hard-link") QCOMPARE(::link(QFile::encodeName(outside).constData(), QFile::encodeName(path).constData()), 0);
        if (kind == "directory") QVERIFY(QDir().mkdir(path));
        const auto contents = fileBytes(outside);
        const auto before = activityFiles(root.path());
        const auto page = log.page(0, 10);
        QVERIFY(!page.ok);
        QCOMPARE(page.error, QString("StorageError"));
        QCOMPARE(activityFiles(root.path()), before);
        QVERIFY(!log.append(cleanupRow("third", 1)));
        QVERIFY(!log.clear());
        const auto after = activityFiles(root.path());
        QCOMPARE(after.value(name), before.value(name));
        QVERIFY(after.contains(name));
        QCOMPARE(fileBytes(outside), contents);
        QVERIFY(keptCopies(root.path(), name).isEmpty());
    }

    void activityClearRemovesFilesItCannotOpen()
    {
        QTemporaryDir root;
        ActivityLog log(root.path());
        QVERIFY(log.append(cleanupRow("first", 1)));
        QVERIFY(log.append(cleanupRow("second", 2)));
        const auto original = log.page(0, 10);
        for (const auto *name : {"state.json", "2026-01.json"}) QVERIFY(QFile::setPermissions(root.filePath(QString("activity/") + name), {}));
        QVERIFY(log.clear());
        const auto cleared = log.page(0, 10);
        QVERIFY(cleared.ok && cleared.rows.isEmpty());
        QVERIFY(cleared.historyId != original.historyId);
        QVERIFY(!QFileInfo::exists(root.filePath("activity/2026-01.json")));
    }

    void activityLeavesDamageInPlaceWhenItCannotBeKept_data()
    {
        QTest::addColumn<int>("failFrom");
        QTest::newRow("copy") << 1;     // The copy itself cannot be written.
        QTest::newRow("rewrite") << 5;  // The copy and generation are durable; the rewrite is not.
    }

    void activityLeavesDamageInPlaceWhenItCannotBeKept()
    {
        QFETCH(int, failFrom);
        QTemporaryDir root;
        ActivityLog log(root.path());
        QVERIFY(log.append(cleanupRow("first", 1)));
        const auto original = log.page(0, 10);
        const OwnedDirectory files(root.filePath("activity"));
        const auto damaged = activityDocument({original.rows.first(), QJsonObject{}});
        QVERIFY(files.replace("2026-01.json", damaged));
        const auto names = activityFiles(root.path()).keys();
        {
            int syncs = 0;
            const SyncFault full([&](int) { return ++syncs >= failFrom; });
            QVERIFY(!log.page(0, 10).ok);
        }
        QCOMPARE(activityFiles(root.path()).keys(), names);
        QCOMPARE(files.read("2026-01.json", 4096), damaged);
        const auto repaired = log.page(0, 10);
        QVERIFY(repaired.ok);
        QCOMPARE(repaired.rows, original.rows);
        QCOMPARE(keptCopies(root.path(), "2026-01.json"), QList<QByteArray>{damaged});
    }

    void activityRepairSurvivesCrashes()
    {
        int crashes = 0;
        for (bool crashed = true; crashed; ) {
            QTemporaryDir root;
            ActivityLog log(root.path());
            for (int month = 1; month <= 3; ++month) QVERIFY(log.append(cleanupRow(QString::number(month), month)));
            const OwnedDirectory files(root.filePath("activity"));
            const auto first = log.page(0, 10).rows.last();
            const auto damaged = activityDocument({first, QJsonObject{}});
            QVERIFY(files.replace("2026-01.json", damaged));
            QVERIFY(files.replace("2026-02.json", "{broken month"));
            QVERIFY(files.replace("state.json", "{broken state"));
            crashed = crashAtSync(crashes + 1, [&] { ActivityLog(root.path()).page(0, 10); });
            if (crashed) ++crashes;
            const auto page = log.page(0, 10);
            QVERIFY(page.ok);
            QCOMPARE(activityIds(page.rows), (QStringList{"3", "1"}));
            QVERIFY(keptCopies(root.path(), "2026-01.json").contains(damaged));
            QCOMPARE(keptCopies(root.path(), "2026-02.json"), QList<QByteArray>{"{broken month"});
            QCOMPARE(keptCopies(root.path(), "state.json"), QList<QByteArray>{"{broken state"});
            QVERIFY(log.append(cleanupRow("after", 2)));
            QCOMPARE(activityIds(log.page(0, 10).rows), (QStringList{"4", "3", "1"}));
        }
        QVERIFY(crashes > 0);
        qInfo() << "ACTIVITY_REPAIR_CRASH_POINTS" << crashes;
    }

    void activityImportsReceiptsAfterLosingEverySegment()
    {
        QTemporaryDir root;
        const auto at = QDateTime(QDate(2026, 1, 15), QTime(12, 0)).toSecsSinceEpoch();
        const QJsonObject jobs{{"cleanup", QJsonObject{{"kind", "prune"}, {"state", "succeeded"}, {"finishedAt", at},
            {"prune", QJsonObject{{"removedFiles", 1}}}}}};
        ActivityLog log(root.path());
        QVERIFY(log.seedFrom(jobs));
        QCOMPARE(log.page(0, 10).rows.size(), 1);
        QVERIFY(OwnedDirectory(root.filePath("activity")).replace("2026-01.json", "{broken"));
        // A reader can find the damage before the next start does.
        const auto page = log.page(0, 10);
        QVERIFY(page.ok && page.rows.isEmpty());
        ActivityLog restarted(root.path());
        QVERIFY(restarted.seedFrom(jobs));
        QCOMPARE(restarted.page(0, 10).rows.size(), 1);
        QVERIFY(restarted.clear());
        QVERIFY(restarted.seedFrom(jobs));
        QVERIFY(restarted.page(0, 10).rows.isEmpty());
    }

    void activityFollowsReplacedDirectory()
    {
        QTemporaryDir directory;
        HttpFixture server;
        server.bodies["/fixture.json"] = manifest({"one"});
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths);
        CacheStore cache(paths.cache);
        HttpTransport network;
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; });
        queue.start();
        const auto first = queue.refresh();
        QTRY_VERIFY(ended(queue, first));
        QCOMPARE(ActivityLog(paths.state).page(0, 10).rows.size(), 1);
        QVERIFY(QDir(paths.state + "/activity").removeRecursively());
        const auto second = queue.refresh();
        QTRY_VERIFY(ended(queue, second));
        const auto rows = ActivityLog(paths.state).page(0, 10).rows;
        QCOMPARE(rows.size(), 1);
        QVERIFY(rows.first().toObject().value("events").toArray().first().toString().startsWith(second));
    }

    void activityKeepsJobsFinishedWhileBlocked_data()
    {
        QTest::addColumn<bool>("restart");
        QTest::newRow("restart") << true;
        QTest::newRow("next-job") << false;
    }

    void activityKeepsJobsFinishedWhileBlocked()
    {
        QFETCH(bool, restart);
        QTemporaryDir directory;
        HttpFixture server;
        server.media = media;
        server.bodies["/fixture.json"] = manifest({"one"});
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths);
        CacheStore cache(paths.cache);
        HttpTransport network;
        const auto clock = [] { return 100000; }; // Every job ends in the same second.
        auto state = std::make_unique<PlannerState>(paths.state, clock, [] { return 0; });
        auto queue = std::make_unique<TransferQueue>(config, cache, *state, network, probe, QByteArray(), clock);
        queue->start();
        const auto metadata = paths.state + "/activity/state.json", parked = directory.filePath("parked");
        QVERIFY(QFile::rename(metadata, parked) && QDir().mkdir(metadata));

        const auto check = queue->refresh();
        QTRY_VERIFY(ended(*queue, check));
        const auto download = queue->acquire();
        QTRY_VERIFY(ended(*queue, download));
        QCOMPARE(queue->job(check).value("state"), "succeeded");
        QCOMPARE(queue->job(download).value("state"), "succeeded");
        QCOMPARE(state->jobs().value(download).toObject().value("downloaded"), 1);
        QCOMPARE(cache.entries().size(), 1);
        QVERIFY(!ActivityLog(paths.state).page(0, 10).ok);

        QVERIFY(QDir().rmdir(metadata) && QFile::rename(parked, metadata));
        QStringList expected{download, check};
        if (restart) {
            queue.reset();
            state.reset();
            state = std::make_unique<PlannerState>(paths.state, clock, [] { return 0; });
            queue = std::make_unique<TransferQueue>(config, cache, *state, network, probe, QByteArray(), clock);
            queue->start();
        } else {
            expected.prepend(queue->refresh());
            QTRY_VERIFY(ended(*queue, expected.first()));
        }
        const auto page = ActivityLog(paths.state).page(0, 10);
        QVERIFY(page.ok);
        QCOMPARE(activityReceipts(page.rows), expected);
    }

    void activityReplaysCommittedBatchAfterReceiptExpiry()
    {
        QTemporaryDir directory;
        HttpFixture server;
        server.bodies["/fixture.json"] = manifest({"one"});
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths);
        CacheStore cache(paths.cache);
        HttpTransport network;
        qint64 now = 100000;
        const auto clock = [&now] { return now; };
        auto state = std::make_unique<PlannerState>(paths.state, clock, [] { return 0; });
        auto queue = std::make_unique<TransferQueue>(config, cache, *state, network, probe, QByteArray(), clock);
        queue->start();
        const auto metadata = paths.state + "/activity/state.json", parked = directory.filePath("parked");
        QVERIFY(QFile::rename(metadata, parked) && QDir().mkdir(metadata));
        const auto expired = queue->refresh();
        QTRY_VERIFY(ended(*queue, expired));
        now += 8 * 86400;
        const auto recent = queue->refresh();
        QTRY_VERIFY(ended(*queue, recent));
        QVERIFY(!state->jobs().contains(expired));
        QVERIFY(QDir().rmdir(metadata) && QFile::rename(parked, metadata));
        queue.reset();
        state.reset();
        state = std::make_unique<PlannerState>(paths.state, clock, [] { return 0; });
        queue = std::make_unique<TransferQueue>(config, cache, *state, network, probe, QByteArray(), clock);
        queue->start();
        const auto page = ActivityLog(paths.state).page(0, 10);
        QVERIFY(page.ok);
        QCOMPARE(activityReceipts(page.rows), (QStringList{recent, expired}));
    }

    void activityStoresValidRowsOfDamagedBatch()
    {
        QTemporaryDir root;
        ActivityLog log(root.path());
        const QJsonObject finished{{"finishedAt", 1}};
        const QJsonArray records{cleanupRow("bad-1", 1), QJsonObject{{"outcome", "disk-full"}}, cleanupRow("bad-2", 1)};
        QVERIFY(log.stage("bad", records));
        QVERIFY(log.recoverStaged({{"bad", finished}}));
        QCOMPARE(activityReceipts(log.page(0, 10).rows), (QStringList{"bad-2", "bad-1"}));
        const auto kept = keptCopies(root.path(), ".committed-" + contentDigest("bad"));
        QCOMPARE(kept.size(), 1);
        QCOMPARE(QJsonDocument::fromJson(kept.first()).object().value("records").toArray(), records);
        QVERIFY(log.stage("later", {cleanupRow("later", 2)}));
        QVERIFY(log.recoverStaged({{"bad", finished}, {"later", finished}}));
        QCOMPARE(activityReceipts(log.page(0, 10).rows), (QStringList{"later", "bad-2", "bad-1"}));
    }

    void activityRebuildWaitsForEveryMonth()
    {
        QTemporaryDir root;
        ActivityLog log(root.path());
        QVERIFY(log.append(cleanupRow("first", 1)));
        QVERIFY(log.append(cleanupRow("second", 2)));
        const auto month = root.filePath("activity/2026-02.json"), parked = root.filePath("parked");
        QVERIFY(QFile::rename(month, parked) && QDir().mkdir(month));
        QVERIFY(OwnedDirectory(root.filePath("activity")).replace("state.json", "{broken"));
        QVERIFY(!log.page(0, 10).ok);
        QVERIFY(!log.append(cleanupRow("third", 3)));
        QVERIFY(QDir().rmdir(month) && QFile::rename(parked, month));
        QVERIFY(log.append(cleanupRow("third", 3)));
        const auto page = log.page(0, 10);
        QVERIFY(page.ok);
        QCOMPARE(activityReceipts(page.rows), (QStringList{"third", "second", "first"}));
        QCOMPARE(activityIds(page.rows), (QStringList{"3", "2", "1"}));
    }

    void activityImportLeavesOwedBatchesToReplay()
    {
        const QJsonObject job{{"kind", "manual"}, {"state", "failed"}, {"finishedAt", 100}, {"errorCode", "DiskPressure"},
            {"outcome", "disk-full"}, {"scope", QJsonArray{"cache"}}, {"sources", QJsonArray{"source"}},
            {"scopedResults", QJsonObject{{"source/asset", QJsonObject{{"sourceId", "source"}, {"code", "ProbeFailed"},
                {"outcome", "video-invalid"}}}}}};
        const QJsonObject jobs{{"job", job}};
        const auto records = ActivityLog::fromJob("job", job);
        const auto outcomes = [](const ActivityLog &log) {
            QStringList result;
            for (const auto &row : log.page(0, 10).rows) result.append(row.toObject().value("outcome").toString());
            return result;
        };
        QTemporaryDir expected, root;
        ActivityLog control(expected.path()), log(root.path());
        QVERIFY(control.stage("job", records) && control.recoverStaged(jobs));
        QCOMPARE(outcomes(control), (QStringList{"disk-full", "video-invalid"}));
        QVERIFY(log.stage("job", records) && log.commitStaged("job"));
        QVERIFY(log.seedFrom(jobs));
        QVERIFY(log.recoverStaged(jobs));
        QCOMPARE(outcomes(log), outcomes(control));
    }

    void activityLateBatchKeepsItsProblemClosed()
    {
        QTemporaryDir root;
        ActivityLog log(root.path());
        const auto all = failureAndRecovery(100000);
        const auto blocker = root.filePath("activity/.committed-" + contentDigest("failed"));
        QVERIFY(QDir().mkdir(blocker));
        QJsonObject jobs;
        for (const QString id : {"failed", "recovered"}) {
            const auto job = all.value(id).toObject();
            QVERIFY(log.stage(id, ActivityLog::fromJob(id, job)));
            jobs[id] = job;
            log.recoverStaged(jobs);
        }
        QVERIFY(QDir().rmdir(blocker));
        QVERIFY(log.recoverStaged(jobs));
        QCOMPARE(activitySummary(log), failureThenRecovery);
    }

    void activityImportsReceiptsAndBatchesInOrder_data()
    {
        QTest::addColumn<bool>("blocked");
        QTest::newRow("committed") << false;
        QTest::newRow("commit-blocked") << true;
    }

    void activityImportsReceiptsAndBatchesInOrder()
    {
        QFETCH(bool, blocked);
        QTemporaryDir root;
        ActivityLog log(root.path());
        const auto jobs = failureAndRecovery(100000);
        QVERIFY(log.stage("failed", ActivityLog::fromJob("failed", jobs.value("failed").toObject())));
        if (blocked) QVERIFY(QDir().mkdir(root.filePath("activity/.committed-" + contentDigest("failed"))));
        else QVERIFY(log.commitStaged("failed"));
        // The newer job could not stage its batch, so only its receipt is left.
        QVERIFY(log.seedFrom(jobs));
        QVERIFY(log.recoverStaged(jobs));
        QCOMPARE(activitySummary(log), failureThenRecovery);
    }

    void activityImportSurvivesCrashes_data()
    {
        QTest::addColumn<bool>("receiptDiffers");
        QTest::newRow("same-rows") << false;
        QTest::newRow("receipt-differs") << true;
    }

    void activityImportSurvivesCrashes()
    {
        QFETCH(bool, receiptDiffers);
        auto jobs = failureAndRecovery(100000);
        auto expected = failureThenRecovery;
        if (receiptDiffers) {
            // Imported from its receipt alone, this one would add a connection problem.
            auto failed = jobs.value("failed").toObject();
            failed["errorCode"] = "TransferFailed";
            failed["outcome"] = "video-invalid";
            failed["scope"] = QJsonArray{"source"};
            jobs["failed"] = failed;
            expected.removeAt(1);
        }
        int crashes = 0;
        for (bool crashed = true; crashed; ) {
            QTemporaryDir root;
            ActivityLog log(root.path());
            QVERIFY(log.stage("failed", ActivityLog::fromJob("failed", jobs.value("failed").toObject())));
            QVERIFY(log.commitStaged("failed"));
            crashed = crashAtSync(crashes + 1, [&] { ActivityLog(root.path()).seedFrom(jobs); });
            if (crashed) ++crashes;
            ActivityLog restarted(root.path());
            QVERIFY(restarted.seedFrom(jobs));
            QVERIFY(restarted.recoverStaged(jobs));
            QCOMPARE(activitySummary(restarted), expected);
            for (const auto &row : restarted.page(0, 10).rows) QCOMPARE(row.toObject().value("count"), 1);
            for (const auto &name : activityFiles(root.path()).keys()) QVERIFY2(!name.startsWith(".pending") && !name.startsWith(".committed"), qPrintable(name));
        }
        QVERIFY(crashes > 0);
        qInfo() << "ACTIVITY_IMPORT_CRASH_POINTS" << crashes;
    }

    void activityRepeatedImportKeepsLaterProblemOpen_data()
    {
        QTest::addColumn<bool>("importAgain");
        QTest::newRow("import-again") << true;
        QTest::newRow("replay-after-failed-import") << false;
    }

    void activityRepeatedImportKeepsLaterProblemOpen()
    {
        QFETCH(bool, importAgain);
        QTemporaryDir root;
        ActivityLog log(root.path());
        // Both jobs end in the same second. The first only resolves problems,
        // so no row in the log tells that it has been applied.
        const QJsonObject success{{"kind", "manual"}, {"state", "succeeded"}, {"finishedAt", 100000}};
        const QJsonObject failure{{"kind", "manual"}, {"state", "failed"}, {"finishedAt", 100000}, {"errorCode", "StorageError"},
            {"outcome", "storage-error"}, {"scope", QJsonArray{"cache"}}};
        const QJsonObject jobs{{"success", success}, {"failure", failure}};
        for (const QString id : {"success", "failure"}) {
            QVERIFY(log.stage(id, ActivityLog::fromJob(id, jobs.value(id).toObject())));
            QVERIFY(log.commitStaged(id));
        }
        const QStringList expected{"failure storage-error open"};
        const auto marker = root.filePath("activity/.seeded");
        QVERIFY(QDir().mkdir(marker)); // Everything is stored, but the import cannot be marked as done.
        QVERIFY(!log.seedFrom(jobs));
        QCOMPARE(activitySummary(log), expected);
        if (importAgain) {
            QVERIFY(QDir().rmdir(marker));
            QVERIFY(log.seedFrom(jobs));
        } else QVERIFY(log.recoverStaged(jobs));
        QCOMPARE(activitySummary(log), expected);

        // A success that really came later still resolves it.
        auto later = success;
        later["finishedAt"] = 100001;
        QVERIFY(log.stage("later", ActivityLog::fromJob("later", later)));
        QVERIFY(log.commitStaged("later"));
        QVERIFY(log.replay());
        QCOMPARE(activitySummary(log), QStringList{"failure storage-error"});
    }

    void activityKeepsOrderOfPendingBatches()
    {
        QTemporaryDir root;
        ActivityLog log(root.path());
        // Both end in the same second, and the file names sort the other way.
        QString first = "a", second = "b";
        if (contentDigest(first.toUtf8()) < contentDigest(second.toUtf8())) std::swap(first, second);
        for (const auto &id : {first, second}) QVERIFY(log.stage(id, {cleanupRow(id, 1)}));
        QVERIFY(log.recoverStaged({{first, QJsonObject{{"finishedAt", 1}}}, {second, QJsonObject{{"finishedAt", 1}}}}));
        QCOMPARE(activityReceipts(log.page(0, 10).rows), (QStringList{second, first}));
    }

    void activityStoresJobsWhoseCommitIsBlocked()
    {
        QTemporaryDir directory;
        HttpFixture server;
        server.bodies["/fixture.json"] = manifest({"one"});
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths);
        CacheStore cache(paths.cache);
        HttpTransport network;
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; });
        queue.start();
        const auto job = queue.refresh();
        const auto digest = contentDigest(job.toUtf8());
        QVERIFY(QDir().mkdir(paths.state + "/activity/.committed-" + digest));
        QTRY_VERIFY(ended(queue, job));
        QCOMPARE(activityReceipts(ActivityLog(paths.state).page(0, 10).rows), QStringList{job});
        QVERIFY(!activityFiles(paths.state).contains(".pending-" + digest));
    }

    void activityRetriesFailedCommits_data()
    {
        QTest::addColumn<bool>("restart");
        QTest::newRow("next-save") << false;
        QTest::newRow("still-blocked-at-start") << true;
    }

    void activityRetriesFailedCommits()
    {
        QFETCH(bool, restart);
        QTemporaryDir directory;
        HttpFixture server;
        server.bodies["/fixture.json"] = manifest({"one"});
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths);
        CacheStore cache(paths.cache);
        HttpTransport network;
        qint64 now = 100000;
        const auto clock = [&now] { return now; };
        auto state = std::make_unique<PlannerState>(paths.state, clock, [] { return 0; });
        auto queue = std::make_unique<TransferQueue>(config, cache, *state, network, probe, QByteArray(), clock);
        queue->start();
        const auto first = queue->refresh();
        const auto digest = contentDigest(first.toUtf8());
        // Neither the commit nor the history can be written.
        const auto blocker = paths.state + "/activity/.committed-" + digest;
        const auto metadata = paths.state + "/activity/state.json", parked = directory.filePath("parked");
        QVERIFY(QDir().mkdir(blocker) && QFile::rename(metadata, parked) && QDir().mkdir(metadata));
        QTRY_VERIFY(ended(*queue, first));
        QCOMPARE(queue->job(first).value("state"), "succeeded");
        if (restart) {
            queue.reset();
            state.reset();
            state = std::make_unique<PlannerState>(paths.state, clock, [] { return 0; });
            queue = std::make_unique<TransferQueue>(config, cache, *state, network, probe, QByteArray(), clock);
            queue->start();
        }
        QVERIFY(activityFiles(paths.state).contains(".pending-" + digest));
        QVERIFY(QDir().rmdir(blocker) && QDir().rmdir(metadata) && QFile::rename(parked, metadata));
        now += 8 * 86400; // The next save expires the first receipt.
        const auto second = queue->refresh();
        QTRY_VERIFY(ended(*queue, second));
        QVERIFY(!state->jobs().contains(first));
        QCOMPARE(activityReceipts(ActivityLog(paths.state).page(0, 10).rows), (QStringList{second, first}));
    }

    void activityKeepsBatchWhenItsJobIsSavedLate()
    {
        QTemporaryDir directory;
        HttpFixture server;
        server.bodies["/fixture.json"] = manifest({"one"});
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths);
        CacheStore cache(paths.cache);
        HttpTransport network;
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; });
        QString first, batch;
        bool retrying = false, blocked = false;
        // The first terminal save fails after its batch was staged. On the retry
        // the save works, but nothing can be written to the activity directory.
        SyncFault fault([&](int fd) {
            const auto path = QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd));
            if (path.startsWith(paths.state + "/activity/.write-")) return blocked;
            return !retrying && !batch.isEmpty() && QFileInfo::exists(batch) && path.startsWith(paths.state + "/.write-");
        });
        connect(&queue, &TransferQueue::jobChanged, &queue, [&](const QString &id) {
            if (id == first && queue.job(id).value("state") == "recovering") retrying = blocked = true;
        });
        queue.start();
        first = queue.refresh();
        batch = paths.state + "/activity/.pending-" + contentDigest(first.toUtf8());
        QTRY_VERIFY(ended(queue, first));
        QVERIFY(retrying);
        QCOMPARE(queue.job(first).value("state"), "succeeded");
        blocked = false;
        const auto second = queue.refresh();
        QTRY_VERIFY(ended(queue, second));
        QCOMPARE(activityReceipts(ActivityLog(paths.state).page(0, 10).rows), (QStringList{second, first}));
    }

    void activityImportWaitsForUnreadableBatch()
    {
        QTemporaryDir root;
        ActivityLog log(root.path());
        const auto pending = root.filePath("activity/.pending");
        QVERIFY(log.page(0, 10).ok);
        QVERIFY(OwnedDirectory(root.filePath("activity")).replace(".pending", QJsonDocument(QJsonObject{{"schema", 1},
            {"job", "job"}, {"records", QJsonArray{cleanupRow("job", 1)}}}).toJson()));
        QVERIFY(QFile::setPermissions(pending, {}));
        if (QFile(pending).open(QIODevice::ReadOnly)) QSKIP("root can read every file");
        const QJsonObject jobs{{"job", QJsonObject{{"kind", "prune"}, {"state", "succeeded"}, {"finishedAt", 1}}}};
        QVERIFY(!log.seedFrom(jobs));
        QVERIFY(QFile::setPermissions(pending, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        QVERIFY(log.seedFrom(jobs));
        QVERIFY(log.recoverStaged(jobs));
        QCOMPARE(activityReceipts(log.page(0, 10).rows), QStringList{"job"});
    }

    void activityReplayStartsAfterTheLastStoredRow()
    {
        const QJsonArray records{QJsonObject{{"recovery", true}}, QJsonObject{{"events", QJsonArray{"a"}}},
            QJsonObject{{"recovery", true}}, QJsonObject{{"events", QJsonArray{"b"}}}};
        QCOMPARE(ActivityLog::replayStart(records, {}), 0);
        QCOMPARE(ActivityLog::replayStart(records, {"other"}), 0);
        QCOMPARE(ActivityLog::replayStart(records, {"a"}), 2);
        QCOMPARE(ActivityLog::replayStart(records, {"a", "b"}), 4);
        QCOMPARE(ActivityLog::replayStart({}, {"a"}), 0);
    }

    void activityBatchesSurviveCrashes_data()
    {
        QTest::addColumn<bool>("whileRecovering");
        QTest::newRow("finishing-job") << false;
        QTest::newRow("replaying-at-start") << true;
    }

    void activityBatchesSurviveCrashes()
    {
        QFETCH(bool, whileRecovering);
        const auto at = QDateTime(QDate(2026, 1, 15), QTime(12, 0)).toSecsSinceEpoch();
        const auto id = contentDigest("job"), earlier = contentDigest("earlier");
        const QJsonObject running{{"kind", "manual"}, {"state", "downloading"}};
        // It downloads a clip, which resolves the earlier problem, then fills the disk again.
        const QJsonObject finished{{"kind", "manual"}, {"state", "failed"}, {"errorCode", "DiskPressure"}, {"outcome", "disk-full"},
            {"scope", QJsonArray{"cache"}}, {"finishedAt", at}, {"downloadedClips", QJsonArray{QJsonObject{{"key", "clip"}, {"sourceId", "one"}}}}};
        const auto records = ActivityLog::fromJob(id, finished);
        int crashes = 0, committed = 0;
        for (bool crashed = true; crashed; ) {
            QTemporaryDir root;
            ActivityLog log(root.path());
            auto before = finished;
            before["finishedAt"] = at - 60;
            before.remove("downloadedClips");
            QVERIFY(log.append(ActivityLog::fromJob(earlier, before).last().toObject()));
            const auto planner = [&] { return std::make_unique<PlannerState>(root.path(), [at] { return at; }, [] { return 0; }); };
            QVERIFY(planner()->saveJob(id, running));
            const auto finish = [&] {
                ActivityLog child(root.path());
                const auto state = planner();
                if (!child.stage(id, records) || !state->saveJob(id, finished) || !child.commitStaged(id)) _exit(1);
                if (!whileRecovering) child.replay();
            };
            const auto recover = [&] { ActivityLog(root.path()).recoverStaged(planner()->jobs()); };
            if (whileRecovering) QVERIFY(!crashAtSync(1000, finish));
            crashed = crashAtSync(crashes + 1, whileRecovering ? std::function<void()>(recover) : finish);
            if (crashed) ++crashes;
            recover();
            recover(); // Once settled, starting again changes nothing.
            const bool saved = planner()->jobs().value(id).toObject().contains("finishedAt");
            committed += saved;
            const auto page = log.page(0, 10);
            QVERIFY(page.ok);
            QCOMPARE(activityReceipts(page.rows), saved ? (QStringList{id, id, earlier}) : QStringList{earlier});
            QCOMPARE(page.rows.last().toObject().value("open").toBool(), !saved);
            if (saved) {
                QCOMPARE(page.rows.first().toObject().value("outcome"), "disk-full");
                QCOMPARE(page.rows.first().toObject().value("open"), true);
                QCOMPARE(page.rows.at(1).toObject().value("outcome"), "downloaded");
            }
            for (const auto &row : page.rows) QCOMPARE(row.toObject().value("count"), 1);
            for (const auto &name : activityFiles(root.path()).keys()) QVERIFY2(!name.startsWith(".pending") && !name.startsWith(".committed"), qPrintable(name));
        }
        QVERIFY(crashes > 0 && committed > 0);
        if (!whileRecovering) QVERIFY(committed <= crashes); // Some of them came before the commit.
        qInfo() << "ACTIVITY_BATCH_CRASH_POINTS" << crashes << "committed" << committed;
    }

    void activitySettlesTheSingleBatchOfOlderReleases()
    {
        const auto legacy = [](const QString &job) {
            return QJsonDocument(QJsonObject{{"schema", 1}, {"job", job}, {"records", QJsonArray{cleanupRow(job, 1)}}}).toJson(QJsonDocument::Compact);
        };
        const QJsonObject jobs{{"finished", QJsonObject{{"finishedAt", 1}}}, {"running", QJsonObject{}}};
        QTemporaryDir root;
        ActivityLog log(root.path());
        const OwnedDirectory files(root.filePath("activity"));
        QVERIFY(files.replace(".pending", legacy("finished")));
        for (int i = 0; i < 2; ++i) {
            QVERIFY(log.recoverStaged(jobs));
            QCOMPARE(activityReceipts(log.page(0, 10).rows), QStringList{"finished"});
            QVERIFY(!activityFiles(root.path()).contains(".pending"));
        }
        QVERIFY(files.replace(".pending", legacy("running")));
        QVERIFY(log.recoverStaged(jobs));
        QVERIFY(keptCopies(root.path(), ".pending").isEmpty());
        QVERIFY(files.replace(".pending", legacy("unknown")));
        QVERIFY(log.recoverStaged(jobs));
        QCOMPARE(activityReceipts(log.page(0, 10).rows), (QStringList{"unknown", "finished"}));
        QVERIFY(keptCopies(root.path(), ".pending").isEmpty());
        QVERIFY(files.replace(".pending", "{broken"));
        QVERIFY(log.recoverStaged(jobs));
        QVERIFY(keptCopies(root.path(), ".pending").contains("{broken"));
        QVERIFY(!activityFiles(root.path()).contains(".pending"));
        QCOMPARE(log.page(0, 10).rows.size(), 2);
    }

    void activityReplaysOlderJobsBeforeNewRows()
    {
        QTemporaryDir root;
        ActivityLog log(root.path());
        const auto at = QDateTime(QDate(2026, 1, 15), QTime(12, 0)).toSecsSinceEpoch();
        const auto failure = ActivityLog::fromJob("failed", {{"kind", "manual"}, {"state", "failed"}, {"errorCode", "DiskPressure"}, {"finishedAt", at}});
        QVERIFY(log.stage("failed", failure));
        QVERIFY(log.commitStaged("failed"));
        QVERIFY(log.append(QJsonObject{{"outcome", "ready"}, {"recovery", true}, {"lastAt", at + 1}, {"scope", QJsonArray{"cache"}}}));
        const auto rows = log.page(0, 10).rows;
        QCOMPARE(activityReceipts(rows), QStringList{"failed"});
        QCOMPARE(rows.first().toObject().value("open"), false);
    }

    void activityWithdrawsBatchOfJobThatEndsDifferently()
    {
        QTemporaryDir root;
        ActivityLog log(root.path());
        QVERIFY(log.stage("job", {cleanupRow("first-ending", 1)}));
        QVERIFY(log.stage("job", {cleanupRow("second-ending", 1)}));
        QVERIFY(log.stage("cancelled", {cleanupRow("cancelled", 1)}));
        QVERIFY(log.stage("cancelled", {}));
        QVERIFY(!log.commitStaged("cancelled"));
        QVERIFY(log.commitStaged("job"));
        QVERIFY(log.replay());
        QCOMPARE(activityReceipts(log.page(0, 10).rows), QStringList{"second-ending"});
    }

    void activityDropsBatchOfCancelledJob_data()
    {
        QTest::addColumn<bool>("legacy");
        QTest::newRow("own-file") << false;
        QTest::newRow("single-file") << true;
    }

    void activityDropsBatchOfCancelledJob()
    {
        QFETCH(bool, legacy);
        QTemporaryDir root;
        ActivityLog log(root.path());
        // The job staged one ending, could not save it, and was then cancelled.
        const QJsonArray rows{cleanupRow("job", 1)};
        if (legacy) QVERIFY(OwnedDirectory(root.filePath("activity")).replace(".pending",
            QJsonDocument(QJsonObject{{"schema", 1}, {"job", "job"}, {"records", rows}}).toJson()));
        else QVERIFY(log.stage("job", rows));
        const QJsonObject jobs{{"job", QJsonObject{{"kind", "prune"}, {"state", "cancelled"}, {"finishedAt", 1}}}};
        QVERIFY(log.recoverStaged(jobs));
        QVERIFY(log.page(0, 10).rows.isEmpty());
        for (const auto &name : activityFiles(root.path()).keys()) QVERIFY2(!name.startsWith(".pending"), qPrintable(name));
    }

    void activityImportReportsRowsBeforeItsFailure()
    {
        QTemporaryDir root;
        ActivityLog log(root.path());
        const QJsonObject jobs{{"job", QJsonObject{{"kind", "refresh"}, {"state", "succeeded"}, {"finishedAt", 1}}}};
        const auto marker = root.filePath("activity/.seeded");
        QVERIFY(QDir().mkdir(marker));
        bool changed = false;
        QVERIFY(!log.seedFrom(jobs, {}, &changed));
        QCOMPARE(activityReceipts(log.page(0, 10).rows), QStringList{"job"});
        QVERIFY(changed);
        QVERIFY(QDir().rmdir(marker));
        changed = false;
        QVERIFY(log.seedFrom(jobs, {}, &changed));
        QVERIFY(!changed);
        QCOMPARE(log.page(0, 10).rows.size(), 1);
    }

    void activityKeepsClipKeysOfOldReceipts()
    {
        const auto keys = [](const QJsonArray &clips, const QJsonArray &downloaded) {
            QStringList result;
            const auto rows = ActivityLog::fromJob("job", {{"kind", "manual"}, {"state", "succeeded"}, {"finishedAt", 1},
                {"downloadedClips", clips}, {"downloadedKeys", downloaded}}, {}, true);
            for (const auto &clip : rows.last().toObject().value("clips").toArray()) result.append(clip.toObject().value("key").toString());
            return result;
        };
        const QJsonObject first{{"title", "One"}, {"sourceId", "fixture"}}, second{{"title", "Two"}, {"sourceId", "fixture"}};
        QCOMPARE(keys({first, second}, {"a", "b"}), (QStringList{"a", "b"}));
        auto named = second;
        named["key"] = "own";
        QCOMPARE(keys({first, named}, {"a", "b"}), (QStringList{"a", "own"}));
        // Without one key per clip, no key can be told from another.
        QCOMPARE(keys({first, second}, {"a"}), (QStringList{"", ""}));
    }

    void activityNamesASourceCalledCache()
    {
        QTemporaryDir root;
        ActivityLog log(root.path());
        const auto report = [&](const QString &id, qint64 at, const QJsonObject &results) {
            for (const auto &row : ActivityLog::fromJob(id, {{"kind", "observation"}, {"finishedAt", at}, {"scopedResults", results}}, {{"cache", "Mine"}}))
                if (!log.append(row.toObject())) return false;
            return true;
        };
        QVERIFY(report("failed", 1, {{"mine", QJsonObject{{"sourceId", "cache"}, {"code", "HttpError"}, {"outcome", "connection-failed"}}},
            {"other", QJsonObject{{"sourceId", "other"}, {"code", "DiskPressure"}, {"outcome", "disk-full"}}}}));
        const auto row = [&](const QString &outcome) {
            for (const auto &value : log.page(0, 10).rows)
                if (value.toObject().value("outcome") == outcome) return value.toObject();
            return QJsonObject{};
        };
        QCOMPARE(row("connection-failed").value("sourceIds").toArray(), QJsonArray{"cache"});
        QCOMPARE(row("connection-failed").value("sourceNames").toArray(), QJsonArray{"Mine"});
        QCOMPARE(row("disk-full").value("sourceIds"), QJsonValue(QJsonArray{}));
        QVERIFY(report("recovered", 2, {{"mine", QJsonObject{{"sourceId", "cache"}, {"code", "Success"}, {"outcome", "ready"}}}}));
        QCOMPARE(row("connection-failed").value("open"), false);
        QCOMPARE(row("disk-full").value("open"), true);
    }

    void activityResolvesSharedProblemPerSource()
    {
        QTemporaryDir root;
        ActivityLog log(root.path());
        QVERIFY(log.seedFrom({{"old", QJsonObject{{"kind", "refresh"}, {"state", "failed"}, {"finishedAt", 1}, {"errorCode", "TransferFailed"},
            {"errors", QJsonObject{{"one", "HttpError"}, {"two", "HttpError"}}}}}}));
        const auto incident = [&] {
            const auto rows = log.page(0, 10).rows;
            return rows.size() == 1 ? rows.first().toObject() : QJsonObject{};
        };
        const auto recovered = [&](const QString &source, qint64 at) {
            const QJsonObject result{{"sourceId", source}, {"code", "Success"}, {"outcome", "ready"}};
            for (const auto &row : ActivityLog::fromJob("check-" + source, {{"kind", "observation"}, {"state", "succeeded"},
                     {"finishedAt", at}, {"scopedResults", QJsonObject{{source + "-manifest", result}}}}))
                if (!log.append(row.toObject())) return false;
            return true;
        };
        const QJsonArray both{"one", "two"};
        QCOMPARE(incident().value("scope").toArray(), both);
        QVERIFY(recovered("unrelated", 2));
        QCOMPARE(incident().value("scope").toArray(), both);
        QVERIFY(recovered("one", 3));
        QCOMPARE(incident().value("scope").toArray(), QJsonArray{"two"});
        QCOMPARE(incident().value("open"), true);
        QVERIFY(recovered("two", 4));
        QCOMPARE(incident().value("open"), false);
        QCOMPARE(incident().value("sourceIds").toArray(), both); // What happened stays recorded.
    }

    void activityRetriesOverCapRow_data()
    {
        QTest::addColumn<bool>("late");
        QTest::newRow("not written") << false;
        QTest::newRow("written but not synchronized") << true;
    }

    void activityRetriesOverCapRow()
    {
        QFETCH(bool, late);
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one", "two"});
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; });
        queue.start();
        const auto seed = queue.acquire(); QTRY_VERIFY(ended(queue, seed));
        QCOMPARE(cache.entries().size(), 2);
        const auto overCap = [&] {
            QJsonArray rows;
            for (const auto &value : ActivityLog(paths.state).page(0, 500).rows)
                if (value.toObject().value("reason") == "OverCap") rows.append(value);
            return rows;
        };
        // A reader keeps the cache over its cap while Activity cannot be written.
        auto reader = std::make_unique<ContentSnapshot>(paths.cache); QVERIFY(reader->valid());
        const auto metadata = paths.state + "/activity/state.json", parked = directory.filePath("parked");
        const auto cap = cache.usage().bytes - media.size() / 2;
        const auto lowerCap = [&] {
            const bool updated = config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", qint64(cap)}}}}).ok();
            queue.evaluate();
            return updated;
        };
        if (late) {
            // The row is in place, but its directory cannot be synchronized.
            // The log is locked by then, so look at its files.
            int faults = 0;
            const auto written = [&] {
                QDirIterator files(paths.state + "/activity", QDir::Files);
                while (files.hasNext()) {
                    QFile file(files.next());
                    if (file.open(QIODevice::ReadOnly) && file.readAll().contains("OverCap")) return true;
                }
                return false;
            };
            const SyncFault fault([&](int fd) {
                return QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd)) == paths.state + "/activity"
                    && written() && ++faults;
            });
            QVERIFY(lowerCap());
            QVERIFY(faults > 0);
        } else {
            QVERIFY(QFile::rename(metadata, parked) && QDir().mkdir(metadata));
            QVERIFY(lowerCap());
            QVERIFY(QDir().rmdir(metadata) && QFile::rename(parked, metadata));
        }
        QVERIFY(cache.usage().bytes > cap);
        QCOMPARE(overCap().isEmpty(), !late);

        for (int i = 0; i < 3; ++i) queue.evaluate();
        QCOMPARE(overCap().size(), 1);
        QCOMPARE(overCap().first().toObject().value("open"), true);
        QCOMPARE(overCap().first().toObject().value("count"), 1);
        reader.reset();
        queue.evaluate();
        QTRY_COMPARE(cache.entries().size(), 1);
        QCOMPARE(overCap().size(), 1);
        QCOMPARE(overCap().first().toObject().value("open"), false);
    }

    void activityClearKeepsOnlyUncommittedBatches()
    {
        QTemporaryDir root;
        ActivityLog log(root.path());
        const auto running = contentDigest("running"), finished = contentDigest("finished"), committed = contentDigest("committed");
        {
            PlannerState state(root.path(), [] { return 100; }, [] { return 0; });
            QVERIFY(state.saveJob(running, {{"state", "downloading"}}));
            QVERIFY(state.saveJob(finished, {{"finishedAt", 100}}));
            QVERIFY(state.saveJob(committed, {{"finishedAt", 100}}));
        }
        for (const auto &job : {running, finished, committed, QString("expired")}) QVERIFY(log.stage(job, {cleanupRow(job, 1)}));
        QVERIFY(log.commitStaged(committed));
        const OwnedDirectory files(root.filePath("activity"));
        QVERIFY(files.replace(".pending", QJsonDocument(QJsonObject{{"schema", 1}, {"job", finished}, {"records", QJsonArray{}}}).toJson()));
        QVERIFY(QFile::setPermissions(files.path() + "/.committed-" + contentDigest(committed.toUtf8()), {}));
        QVERIFY(log.clear());
        QStringList batches;
        for (const auto &name : activityFiles(root.path()).keys())
            if (name.startsWith(".pending") || name.startsWith(".committed")) batches.append(name);
        QCOMPARE(batches, QStringList{".pending-" + contentDigest(running.toUtf8())});
        QVERIFY(log.commitStaged(running));
        QVERIFY(log.replay());
        QCOMPARE(activityReceipts(log.page(0, 10).rows), QStringList{running});

        // A link in a batch's place is never ours: ignored, and refused by clear.
        const auto link = files.path() + "/.committed-" + contentDigest("link");
        QVERIFY(files.replace("outside", "{}") && QFile::link(files.path() + "/outside", link));
        QVERIFY(log.append(cleanupRow("beside-link", 1)));
        QVERIFY(!log.clear());
        QVERIFY(QFileInfo(link).isSymLink());
        QVERIFY(log.page(0, 10).rows.isEmpty());
    }

    void workerNeverOutlivesItsParentWithTheLock()
    {
        QTemporaryDir directory;
        const auto path = QFile::encodeName(directory.filePath("owner.lock"));
        const int held = open(path.constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        QVERIFY(held >= 0 && flock(held, LOCK_EX | LOCK_NB) == 0);
        const auto parent = fork();
        QVERIFY(parent >= 0);
        if (!parent) {
            setpgid(0, 0);
            dieAtChildRelease = true;
            const int input = open("/dev/null", O_RDONLY | O_CLOEXEC);
            LocalProbe worker(probe);
            worker.start(input);
            const auto *process = worker.findChild<QProcess *>();
            _exit(input >= 0 && process && process->processId() > 0 ? Started : NotStarted);
        }
        // Its group holds a worker it leaves behind. Reap it only after the
        // group is gone, so that its ID cannot belong to anyone else.
        setpgid(parent, parent);
        const auto cleanup = qScopeGuard([parent] {
            killpg(parent, SIGKILL);
            waitpid(parent, nullptr, 0);
        });
        siginfo_t result{};
        QCOMPARE(waitid(P_PID, parent, &result, WEXITED | WNOWAIT), 0);
        QCOMPARE(result.si_code, int(CLD_EXITED));
        // It died while releasing the worker, or Qt needs no release and started it.
        QVERIFY2(result.si_status == ReachedRelease || result.si_status == Started, qPrintable(QString::number(result.si_status)));
        close(held); // Only a worker stuck before its exec can still hold the lock.
        const int next = open(path.constData(), O_RDWR | O_CLOEXEC);
        const auto release = qScopeGuard([next] { close(next); });
        QTRY_COMPARE(flock(next, LOCK_EX | LOCK_NB), 0);
    }

    void posterSkipsDarkFirstFrame()
    {
        QCOMPARE(posterFrameIndex({16, 1, 17, 50}), 2);
        QCOMPARE(posterFrameIndex({30, 50}), 0);
        QCOMPARE(posterFrameIndex({16, 2}), 0);
        const auto path = root->filePath("dark-first.mp4");
        QProcess ffmpeg;
        ffmpeg.start("ffmpeg", {"-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i",
            "nullsrc=size=960x640:rate=10,geq=lum='if(lt(N,3),16,235)':cb=128:cr=128", "-frames:v", "10",
            "-c:v", "libx264", "-threads", "1", "-bf", "0", "-y", path});
        QVERIFY(ffmpeg.waitForFinished(20000));
        QCOMPARE(ffmpeg.exitCode(), 0);
        LocalProbe worker(probe);
        QSignalSpy done(&worker, &LocalProbe::finished);
        worker.start(open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(worker.result().value("poster").toBool());
        const double posterTime = worker.result().value("posterTime").toDouble(-1.);
        QCOMPARE(posterTime, 0.3);
        QCOMPARE(worker.result().value("daylight").toString(), "unknown"); // Fewer than five keyframes.
        QVERIFY(worker.poster().size() <= maximumPosterBytes);
        const auto image = QImage::fromData(worker.poster(), "jpeg");
        QCOMPARE(image.width(), posterExtent);
        QVERIFY(qGray(image.pixel(image.width() / 2, image.height() / 2)) > 220);
        QCOMPARE(worker.result().value("stillTime").toDouble(-1.), posterTime);
        const auto still = QImage::fromData(worker.still(), "jpeg");
        QCOMPARE(still.size(), QSize(960, 640));
        const auto thumbnail = still.scaled(image.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        qint64 red = 0, green = 0, blue = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const auto a = image.pixel(x, y), b = thumbnail.pixel(x, y);
                red += std::abs(qRed(a) - qRed(b));
                green += std::abs(qGreen(a) - qGreen(b));
                blue += std::abs(qBlue(a) - qBlue(b));
            }
        }
        // Compare mean error independently for each channel in 8-bit units.
        const qint64 limit = qint64(image.width()) * image.height() * 2;
        QVERIFY(red <= limit);
        QVERIFY(green <= limit);
        QVERIFY(blue <= limit);
    }

    void daylightSamplingRules()
    {
        // Border and stride padding are not pixels in the central crop. The
        // 81st and 82nd of 324 values straddle the nearest-rank boundary at P75.
        std::array<uint8_t, 20 * 24> pixels;
        pixels.fill(235);
        for (int row = 1; row < 19; ++row) std::fill_n(pixels.begin() + row * 24 + 1, 18, 16);
        for (int i = 0; i < 81; ++i) pixels[(1 + i / 18) * 24 + 1 + i % 18] = 235;
        auto luma = lumaPercentiles(pixels.data(), 20, 20, 24, false);
        QCOMPARE(luma.p50, 0); QCOMPARE(luma.p75, 0);
        pixels[(1 + 81 / 18) * 24 + 1 + 81 % 18] = 235;
        luma = lumaPercentiles(pixels.data(), 20, 20, 24, false);
        QCOMPARE(luma.p50, 0); QCOMPARE(luma.p75, 255);
        const auto full = lumaPercentiles(pixels.data(), 20, 20, 24, true);
        QCOMPARE(full.p50, 16); QCOMPARE(full.p75, 235);
        const auto n = Daylight::Night, d = Daylight::Day, m = Daylight::Mixed, u = Daylight::Unknown;
        QCOMPARE(frameVote(65, 107), n); QCOMPARE(frameVote(66, 107), m);
        QCOMPARE(frameVote(65, 108), m); QCOMPARE(frameVote(70, 105), d);
        QCOMPARE(frameVote(69, 105), m); QCOMPARE(frameVote(70, 104), m);
        QCOMPARE(clipDaylight({n, n, n, n, m}), n);
        QCOMPARE(clipDaylight({d, d, d, d, m}), d);
        QCOMPARE(clipDaylight({d, d, d, d, n}), m);
        QCOMPARE(clipDaylight({n, n, n, m, m}), m);
        QCOMPARE(clipDaylight({d, d, d, d, u}), u);

        QList<qint64> seeks;
        const auto good = [&](int64_t target) -> std::optional<DaylightSample> {
            seeks.append(target);
            return DaylightSample{target, {90, 190}};
        };
        const auto always = [] { return true; };
        QCOMPARE(sampleDaylight(1000, 100, good, always), d);
        QCOMPARE(seeks, (QList<qint64>{1010, 1030, 1050, 1070, 1090}));
        seeks.clear();
        QCOMPARE(sampleDaylight(1000, 0, good, always), u);
        QVERIFY(seeks.isEmpty());
        QCOMPARE(sampleDaylight(1000, 100, good, [&] { return seeks.size() < 3; }), u);
        QCOMPARE(seeks.size(), 3); // No more seeks once the budget goes away.
        seeks.clear();
        const auto failedSeek = [&](int64_t target) -> std::optional<DaylightSample> {
            if (target == 1030) return {};
            return good(target);
        };
        QCOMPARE(sampleDaylight(1000, 100, failedSeek, always), u);
        QCOMPARE(seeks, QList<qint64>{1010});
        QCOMPARE(sampleDaylight(1000, 100, [](int64_t) -> std::optional<DaylightSample> {
            return DaylightSample{1000, {100, 150}};
        }, always), u);
    }

    void daylightProbe_data()
    {
        QTest::addColumn<QString>("luma");
        QTest::addColumn<QStringList>("options");
        QTest::addColumn<QString>("expected");
        QTest::newRow("dark-highlights") << QString("if(lt(X,W/8),235,50)") << QStringList{} << QString("night");
        QTest::newRow("snow-shadows") << QString("if(lt(X,W/8),25,145)") << QStringList{} << QString("day");
        QTest::newRow("transition") << QString("if(lt(N,20),50,145)") << QStringList{} << QString("mixed");
        QTest::newRow("black-intro-nonzero-start") << QString("if(lt(N,3),16,160)")
            << (QStringList{"-output_ts_offset", "4"}) << QString("day");
        QTest::newRow("full-range") << QString("if(lt(X,W*3/5),70,106)")
            << (QStringList{"-x264-params", "fullrange=on", "-qp", "0"}) << QString("day");
        QTest::newRow("limited-range") << QString("if(lt(X,W*3/5),76,107)")
            << (QStringList{"-color_range", "tv", "-qp", "0"}) << QString("day");
        QTest::newRow("reordered") << QString("145") << (QStringList{"-bf", "2"}) << QString("day");
        QTest::newRow("pq") << QString("145")
            << (QStringList{"-x264-params", "colorprim=bt2020:transfer=smpte2084:colormatrix=bt2020nc"}) << QString("unknown");
        QTest::newRow("hlg") << QString("145")
            << (QStringList{"-x264-params", "colorprim=bt2020:transfer=arib-std-b67:colormatrix=bt2020nc"}) << QString("unknown");
    }

    void daylightProbe()
    {
        QFETCH(QString, luma);
        QFETCH(QStringList, options);
        QFETCH(QString, expected);
        const auto path = root->filePath("daylight.mp4");
        QProcess ffmpeg;
        ffmpeg.start("ffmpeg", QStringList{"-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i",
            "nullsrc=size=320x180:rate=10,geq=lum='" + luma + "':cb=128:cr=128", "-frames:v", "40",
            "-c:v", "libx264", "-threads", "1", "-bf", "0", "-g", "4", "-sc_threshold", "0"} + options + QStringList{"-y", path});
        QVERIFY(ffmpeg.waitForFinished(20000));
        QVERIFY2(ffmpeg.exitStatus() == QProcess::NormalExit && ffmpeg.exitCode() == 0, ffmpeg.readAllStandardError().constData());
        LocalProbe worker(probe);
        QSignalSpy done(&worker, &LocalProbe::finished);
        worker.start(open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 15000);
        QVERIFY(worker.result().value("initialFrameDecoded").toBool());
        QVERIFY(!QImage::fromData(worker.poster(), "jpeg").isNull());
        QCOMPARE(worker.result().value("daylight").toString(), expected);
    }

    void posterBackfillYieldsToJobs()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        HttpFixture server;
        server.media = media;
        server.bodies["/fixture.json"] = manifest({"new"});
        server.modes["/new.mp4"] = "controlled";
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths);
        CacheStore cache(paths.cache);
        cache.configure(1000000, 0);
        auto legacy = rep(server.url("/pre-050.mp4"));
        const auto fd = cache.openPartial(legacy.key);
        QVERIFY(fd >= 0);
        QVERIFY(cache.reserve(media.size()));
        QVERIFY(cache.append(fd, media));
        cache.closePartial(fd);
        QVERIFY(cache.complete(legacy, {{"initialFrameDecoded", true}}, 1));
        QCOMPARE(cache.nextProbeBackfill(), legacy.key);
        QVERIFY(cache.posterFile(legacy.key).isEmpty());
        PlannerState state(paths.state, [] { return 123; }, [] { return 0; });
        HttpTransport network;
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 123; });
        queue.start();
        const auto job = queue.acquire();
        QTRY_VERIFY(server.controlled);
        QVERIFY(!ended(queue, job));
        QVERIFY(cache.posterFile(legacy.key).isEmpty());
        QCOMPARE(server.controlled->write(media), media.size());
        server.controlled->disconnectFromHost();
        QTRY_VERIFY(ended(queue, job));
        QCOMPARE(queue.job(job).value("state").toString(), "succeeded");
        QTRY_VERIFY(!cache.posterFile(legacy.key).isEmpty());
        QCOMPARE(cache.entries().size(), 2);
        for (const auto &value : cache.entries())
            QVERIFY(QImageReader(cache.posterFile(value.toObject().value("key").toString())).canRead());
    }

    void reserveBackfillThroughIdlePump_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto *scenario : {"still-receipt", "timestamp-only", "lower-reserve", "source-readded", "permanent"})
            QTest::newRow(scenario) << QString(scenario);
    }

    void reserveBackfillThroughIdlePump()
    {
        QFETCH(QString, scenario);
        QTemporaryDir directory;
        HttpFixture server;
        const auto configuredSource = source(server);
        const auto paths = queueConfig(directory.path(), {configuredSource});
        ConfigRepository config(paths);
        CacheStore cache(paths.cache);
        cache.configure(1000000, 0);
        const auto clip = rep(server.url());
        const auto partial = cache.openPartial(clip.key);
        QVERIFY(partial >= 0);
        QVERIFY(cache.append(partial, media));
        cache.closePartial(partial);

        LocalProbe original(probe);
        QSignalSpy decoded(&original, &LocalProbe::finished);
        original.start(cache.openForProbe(clip.key));
        QTRY_COMPARE(decoded.size(), 1);
        auto receipt = original.result();
        QVERIFY(!original.poster().isEmpty());
        QVERIFY(!original.still().isEmpty());
        QVERIFY(receipt.value("posterTime").toDouble(-1) >= 0);
        const bool timestampOnly = scenario == "timestamp-only";
        if (timestampOnly) {
            receipt.remove("posterTime");
            receipt["daylight"] = "day";
        }
        else receipt.remove("stillTime");
        QVERIFY(cache.complete(clip, receipt, 1, {}, original.poster(),
                               timestampOnly ? original.still() : QByteArray()));

        const auto sidecars = directory.filePath(timestampOnly ? "posters" : "stills");
        const auto destination = sidecars + '/' + clip.key + ".json";
        const auto invocations = directory.filePath("decoder-calls");
        const auto scriptPath = directory.filePath("counted-decoder");
        QFile script(scriptPath);
        QVERIFY(script.open(QIODevice::WriteOnly));
        QVERIFY(script.write(QString("#!/bin/sh\nprintf 'start\\n' >> '%1'\nexec '%2'\n")
            .arg(invocations, probe).toUtf8()) > 0);
        QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        script.close();
        const auto calls = [&] {
            QFile file(invocations);
            return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
        };
        bool pressure = scenario != "permanent";
        if (!pressure) QVERIFY(QDir().mkdir(destination));
        if (scenario == "lower-reserve")
            QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"minFreeBytes", 4096}}}}).ok());
        diskFixtureRoot = sidecars;
        diskFixtureChecks = 0;
        diskFixtureAllocationUnit = 4096;
        diskFixtureAvailable = [&]() -> quint64 {
            if (!pressure || (!timestampOnly && diskFixtureChecks == 1)) return 64 * 1024;
            return scenario == "lower-reserve" ? 4096 : 0;
        };
        const auto reset = qScopeGuard([] {
            diskFixtureRoot.clear(); diskFixtureAvailable = {}; diskFixtureAllocationUnit = 1;
        });
        PlannerState state(paths.state, [] { return 123; }, [] { return 0; });
        HttpTransport network;
        TransferQueue queue(config, cache, state, network, scriptPath, {}, [] { return 123; });
        queue.start();
        QTRY_COMPARE_WITH_TIMEOUT(calls(), 1, 3000);
        QTRY_VERIFY(queue.findChildren<LocalProbe *>().isEmpty());
        QCOMPARE(calls(), 1);
        QVERIFY(cache.nextProbeBackfill().isEmpty());
        if (timestampOnly) QCOMPARE(cache.posterTime(cache.entries().first().toObject()), -1.);
        else QVERIFY(cache.stillRecord(clip.key).path.isEmpty());
        if (pressure) QVERIFY(!QFileInfo::exists(destination));
        queue.evaluate();
        QCoreApplication::processEvents();
        QCOMPARE(calls(), 1);

        if (scenario == "permanent") {
            QVERIFY(QDir().rmdir(destination));
            queue.evaluate();
            QCoreApplication::processEvents();
            QVERIFY(cache.nextProbeBackfill().isEmpty());
            QCOMPARE(calls(), 1);
            return;
        }
        if (scenario == "source-readded") {
            QVERIFY(config.update(config.document().revision, {{"sources", QJsonArray{}}}).ok());
            QTRY_VERIFY(cache.posterFile(clip.key).isEmpty());
            QVERIFY(config.update(config.document().revision, {{"sources", QJsonArray{configuredSource}}}).ok());
            // A fresh attempt after re-addition must start even under the old reserve.
            QTRY_COMPARE_WITH_TIMEOUT(calls(), 2, 3000);
            QTRY_VERIFY(queue.findChildren<LocalProbe *>().isEmpty());
            QVERIFY(!QFileInfo::exists(destination));
        }
        if (scenario == "lower-reserve") {
            QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"minFreeBytes", 0}}}}).ok());
        } else {
            pressure = false;
            queue.evaluate();
        }
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(destination).isFile(), 3000);
        QCOMPARE(calls(), scenario == "source-readded" ? 3 : 2);
        if (timestampOnly) QCOMPARE(cache.posterTime(cache.entries().first().toObject()), original.result().value("posterTime").toDouble());
        else QVERIFY(!cache.stillRecord(clip.key).path.isEmpty());
    }

    void daylightBackfillAtFullCache()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath("intro.mp4");
        QProcess ffmpeg;
        ffmpeg.start("ffmpeg", {"-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i",
            "nullsrc=size=320x180:rate=10,geq=lum='if(lt(N,3),16,160)':cb=128:cr=128", "-frames:v", "40",
            "-c:v", "libx264", "-threads", "1", "-bf", "0", "-g", "4", "-sc_threshold", "0", "-y", path});
        QVERIFY(ffmpeg.waitForFinished(20000));
        QCOMPARE(ffmpeg.exitCode(), 0);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto clip = file.readAll();
        LocalProbe original(probe);
        QSignalSpy originalDone(&original, &LocalProbe::finished);
        original.start(open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC));
        QTRY_COMPARE(originalDone.size(), 1);
        QVERIFY(!original.poster().isEmpty());
        QCOMPARE(original.result().value("posterTime").toDouble(), 0.3);

        HttpFixture server;
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository setupConfig(paths);
        auto legacy = rep(server.url("/legacy.mp4"));
        legacy.metadata = {{"pointsOfInterest", QJsonObject{{"0", "Opening"}, {"0.25", "Daylight"}}}};
        const auto other = rep(server.url("/other.mp4"));
        // CacheStore takes a managed directory and stores sidecars beside it.
        const auto cacheRoot = QFileInfo(paths.cache).absolutePath();
        const auto actualSidecarPath = cacheRoot + "/daylight";
        const auto legacyRecord = daylightFileName(legacy.key), otherRecord = daylightFileName(other.key);
        const auto orphanRecord = daylightFileName(contentDigest("daylight-orphan"));
        quint64 cap = 0;
        {
            CacheStore cache(paths.cache); QVERIFY(cache.valid());
            cache.configure(1000000, 0);
            const auto settings = setupConfig.document().effective;
            cache.setDetailsConfig(settings.value("language").toString(), settings.value("sources").toArray());
            for (const auto &representation : {legacy, other}) {
                const auto fd = cache.openPartial(representation.key);
                QVERIFY(fd >= 0);
                QVERIFY(cache.append(fd, clip)); cache.closePartial(fd);
                auto receipt = original.result();
                if (representation.key == legacy.key) { receipt.remove("posterTime"); receipt.remove("daylight"); }
                QVERIFY(cache.complete(representation, receipt, representation.key == legacy.key ? 1 : 2, {}, original.poster(),
                                       representation.key == legacy.key ? QByteArray() : original.still()));
            }
            QVERIFY(cache.publishDetails());
            cap = cache.usage().bytes;
            OwnedDirectory sidecars(actualSidecarPath);
            QVERIFY(sidecars.replace(legacyRecord, R"({"version":0,"class":"night"})"));
            QVERIFY(sidecars.replace(orphanRecord, R"({"version":1,"class":"night"})"));
        }
        QVERIFY(OwnedDirectory(QFileInfo(paths.config).absolutePath()).replace("config.json", QJsonDocument(QJsonObject{
            {"sources", QJsonArray{source(server)}}, {"cache", QJsonObject{{"maxBytes", qint64(cap)}}},
            {"acquisition", QJsonObject{{"automatic", QJsonObject{{"enabled", false}}}}}}).toJson()));
        ConfigRepository config(paths);
        QCOMPARE(config.document().effective.value("cache").toObject().value("maxBytes").toInteger(), qint64(cap));

        const auto blocked = directory.filePath("probe-blocked"), launched = directory.filePath("probe-launched");
        const auto scriptPath = directory.filePath("backfill-probe"), fifo = directory.filePath("probe-fifo");
        QCOMPARE(mkfifo(QFile::encodeName(fifo).constData(), 0600), 0);
        QFile script(scriptPath); QVERIFY(script.open(QIODevice::WriteOnly));
        QVERIFY(script.write(QString("#!/bin/sh\nprintf 'start\\n' >> '%1'\n"
            "if [ ! -f '%2' ]; then : > '%2'; read -r release < '%3'; exit 1; fi\nexec '%4'\n")
            .arg(launched, blocked, fifo, probe).toUtf8()) > 0);
        QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner)); script.close();
        {
            CacheStore cache(paths.cache, cap); QVERIFY(cache.valid());
            cache.configure(cap, 0);
            QCOMPARE(cache.usage().bytes, cap);
            OwnedDirectory sidecars(actualSidecarPath);
            QVERIFY(sidecars.read(orphanRecord, 256).isEmpty());
            QCOMPARE(cache.daylightClass(legacy.key), "unknown");
            QCOMPARE(cache.daylightClass(other.key), "day");
            QCOMPARE(cache.posterTime(cache.entries().first().toObject()), -1.);
            QCOMPARE(cache.nextProbeBackfill(), legacy.key);
            const auto settings = config.document().effective;
            cache.setDetailsConfig(settings.value("language").toString(), settings.value("sources").toArray());
            QVERIFY(cache.publishDetails());
            const auto priorIndex = cache.metadata("current.json");
            const OwnedDirectory posters(cacheRoot + "/posters");
            const auto posterName = legacy.key + ".jpg";
            struct stat priorPoster{}, afterPoster{};
            QVERIFY(posters.identity(posterName, priorPoster));
            const auto scanCount = enumerations;
            PlannerState state(paths.state, [] { return 123; }, [] { return 0; });
            HttpTransport network;
            TransferQueue queue(config, cache, state, network, scriptPath, {}, [] { return 123; });
            CompanionService service(config, QDBusConnection::sessionBus());
            service.bind(&state, &cache, &queue, nullptr);
            QSignalSpy changed(&service, &CompanionService::ContentChanged);
            QVERIFY(service.ListClips().first().value("posterCaption").toString().isEmpty());
            QVERIFY(service.ListClips().first().value("stillPath").toString().isEmpty());
            queue.start();
            QTRY_VERIFY(QFile::exists(blocked));
            const auto job = queue.prune(true);
            QVERIFY(!job.isEmpty());
            QTRY_VERIFY(ended(queue, job)); // FIFO was never released: only cancellation allows idle work to move on.
            QCOMPARE(queue.job(job).value("state").toString(), "succeeded");
            QTRY_COMPARE(cache.daylightClass(legacy.key), "day");
            QVERIFY(cache.nextProbeBackfill().isEmpty());
            QCOMPARE(cache.posterTime(cache.entries().first().toObject()), 0.3);
            QTRY_VERIFY(!changed.isEmpty());
            QCOMPARE(service.ListClips().first().value("daylight").toString(), "day");
            QCOMPARE(service.ListClips().first().value("posterCaption").toString(), "Daylight");
            const auto still = cache.stillRecord(legacy.key);
            QCOMPARE(QImageReader(still.path).size(), QSize(320, 180));
            QCOMPARE(service.ListClips().first().value("stillPath").toString(), still.path);
            QCOMPARE(service.ListClips().first().value("stillTime").toDouble(), 0.3);
            QVERIFY(posters.identity(posterName, afterPoster));
            QVERIFY(OwnedDirectory::same(priorPoster, afterPoster));
            QCOMPARE(cache.entries().size(), 2);
            QCOMPARE(cache.usage().bytes, cap);
            QCOMPARE(cache.metadata("current.json"), priorIndex);
            QCOMPARE(enumerations, scanCount);
            QFile calls(launched); QVERIFY(calls.open(QIODevice::ReadOnly)); QCOMPARE(calls.readAll(), QByteArray("start\nstart\n"));
            calls.close();
            QVERIFY(config.update(config.document().revision, {{"sources", QJsonArray{}}}).ok());
            QTRY_VERIFY(cache.posterFile(legacy.key).isEmpty());
            QCOMPARE(cache.entries().size(), 2);
            QVERIFY(config.update(config.document().revision, {{"sources", QJsonArray{source(server)}}}).ok());
            QTRY_COMPARE(cache.daylightClass(legacy.key), QString("day"));
            QTRY_VERIFY(!cache.posterFile(legacy.key).isEmpty());
            // Both restored clips have to finish before the queue is retired.
            QTRY_COMPARE(cache.daylightClass(other.key), QString("day"));
            QVERIFY(!cache.posterFile(other.key).isEmpty());
        }
        {
            CacheStore cache(paths.cache, cap); QVERIFY(cache.valid());
            cache.configure(cap, 0);
            QCOMPARE(cache.daylightClass(legacy.key), "day");
            QCOMPARE(cache.posterTime(cache.entries().first().toObject()), 0.3);
            QVERIFY(cache.nextProbeBackfill().isEmpty());
            const auto still = cache.stillRecord(legacy.key);
            QCOMPARE(still.time, 0.3);
            QVERIFY(QFileInfo::exists(still.path));
            QVERIFY(cache.evict(legacy.key));
            QVERIFY(!QFileInfo::exists(still.path));
            QVERIFY(!QFileInfo::exists(cacheRoot + "/stills/" + legacyRecord));
            QVERIFY(!QFileInfo::exists(actualSidecarPath + '/' + legacyRecord));
            QVERIFY(!QFileInfo::exists(cacheRoot + "/posters/" + legacyRecord));
            QCOMPARE(cache.daylightClass(other.key), "day");
        }
    }

    void periodicCacheScanWaitsForPublication_data()
    {
        QTest::addColumn<bool>("duringProbe");
        QTest::newRow("while-receiving") << false;
        QTest::newRow("while-probing") << true;
    }

    void periodicCacheScanWaitsForPublication()
    {
        QFETCH(bool, duringProbe);
        QTemporaryDir directory;
        HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"clip"});
        if (!duringProbe) server.modes["/clip.mp4"] = "controlled";
        const auto paths = queueConfig(directory.path(), {source(server)});
        const auto gate = directory.filePath("probe-gate"), ready = directory.filePath("probe-started");
        const auto script = directory.filePath("probe");
        int gateFd = -1;
        const auto closeGate = qScopeGuard([&] { if (gateFd >= 0) close(gateFd); });
        if (duringProbe) {
            QCOMPARE(mkfifo(QFile::encodeName(gate).constData(), 0600), 0);
            gateFd = open(QFile::encodeName(gate).constData(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
            QVERIFY(gateFd >= 0);
            QFile file(script); QVERIFY(file.open(QIODevice::WriteOnly));
            QVERIFY(file.write(QString("#!/bin/sh\n: > \"%1\"\nread -r release < \"%2\" || exit 1\nexec \"%3\"\n")
                .arg(ready, gate, probe).toUtf8()) > 0);
            QVERIFY(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        }
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, duringProbe ? script : probe, {}, [] { return 100000; });
        queue.start();
        const auto first = queue.acquire({"fixture"});
        QVERIFY(!first.isEmpty());
        if (duringProbe) {
            QTRY_VERIFY(QFile::exists(ready));
            QCOMPARE(queue.job(first).value("received").toInteger(), qint64(media.size()));
        } else {
            QTRY_VERIFY(server.controlled);
            QCOMPARE(server.controlled->write(media.left(media.size() / 2)), media.size() / 2);
            QTRY_COMPARE(queue.job(first).value("received").toInteger(), qint64(media.size() / 2));
        }
        const auto second = queue.prune(true);
        QVERIFY(!second.isEmpty());
        bool sawMaintenance = false;
        connect(&cache, &CacheStore::usageValidityChanged, &queue, [&] {
            if (cache.usage().safe) return;
            sawMaintenance = true;
            QVERIFY(ended(queue, first));
            QCOMPARE(queue.job(second).value("state"), "queued");
        });
        auto *timer = cache.findChild<QTimer *>("cacheMaintenance");
        QVERIFY(timer && timer->isActive());
        QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
        QVERIFY(cache.usage().safe);
        if (duringProbe) QCOMPARE(write(gateFd, "go\n", 3), 3);
        else QCOMPARE(server.controlled->write(media.mid(media.size() / 2)), media.size() - media.size() / 2);
        QTRY_VERIFY(ended(queue, first) && ended(queue, second));
        QCOMPARE(queue.job(first).value("state"), "succeeded");
        QCOMPARE(queue.job(second).value("state"), "succeeded");
        QVERIFY(sawMaintenance);
        QVERIFY(cache.usage().safe);
        const auto entries = cache.entries(); QCOMPARE(entries.size(), 1);
        QCOMPARE(OwnedDirectory(cache.path()).read(entries[0].toObject().value("path").toString(), 1000000), media);
    }

    void replacedMediaNoLongerCountsAsReady()
    {
        QTemporaryDir directory; HttpFixture server;
        const auto paths = queueConfig(directory.path(), {source(server, "fixture"), source(server, "neighbor")});
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        cache.configure(1000000, 0);
        const auto clip = rep(server.url("/clip.mp4"));
        auto neighbor = rep(server.url("/neighbor.mp4")); neighbor.sourceId = "neighbor";
        for (const auto &representation : {clip, neighbor}) {
            const int fd = cache.openPartial(representation.key); QVERIFY(fd >= 0);
            QVERIFY(cache.append(fd, media)); cache.closePartial(fd);
            QVERIFY(cache.complete(representation, {{"initialFrameDecoded", true}}, 100000));
        }
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; });
        queue.start();
        CompanionService service(config, QDBusConnection::sessionBus()); service.bind(&state, &cache, &queue, nullptr);
        QCOMPARE(service.readyClips(), uint(2));
        QSignalSpy content(&service, &CompanionService::ContentChanged);
        const auto receipt = cache.metadata("committed.json");
        const auto relative = "objects/" + clip.key + ".media";
        const auto staged = paths.cache + "/replacement";
        const auto bytes = QByteArray(media.size(), 'x');
        QFile file(staged); QVERIFY(file.open(QIODevice::WriteOnly)); QCOMPARE(file.write(bytes), bytes.size()); file.close();
        QCOMPARE(::rename(QFile::encodeName(staged).constData(), QFile::encodeName(paths.cache + '/' + relative).constData()), 0);
        // Force the external-invalidation path before the queued scan can repair accounting.
        QCOMPARE(cache.writeFit(1), WriteFit::StorageError);
        QTRY_COMPARE(service.readyClips(), uint(1));
        QTRY_VERIFY(cache.usage().safe);
        QCOMPARE(content.size(), 1);
        const auto rows = service.ListSources(); QCOMPARE(rows.size(), 2);
        QCOMPARE(rows[0].value("readyClips").toUInt(), uint(0));
        QCOMPARE(rows[1].value("readyClips").toUInt(), uint(1));
        QVERIFY(!cache.contains(clip.key)); QVERIFY(cache.contains(neighbor.key));
        QVERIFY(!cache.evict(neighbor.key)); // The unverified row cannot protect a playable fallback.
        QCOMPARE(cache.metadata("committed.json"), receipt);
        QCOMPARE(OwnedDirectory(paths.cache).read(relative, 1000000), bytes);
        QCOMPARE(ContentSnapshot(paths.cache).entries().size(), 1);
    }
    void clipListUsesTheReadableInventory()
    {
        QTemporaryDir directory; HttpFixture server;
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths);
        CacheStore writer(paths.cache); writer.configure(1000000, 0);
        const auto clip = rep(server.url("/clip.mp4"));
        QVERIFY(seedQueueClip(writer, clip, 1));
        CacheStore blocked(paths.cache); QVERIFY(!blocked.valid());
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        CompanionService service(config, QDBusConnection::sessionBus()); service.bind(&state, &blocked, nullptr, nullptr);
        QCOMPARE(service.readyClips(), uint(1));
        const auto clips = service.ListClips();
        QCOMPARE(clips.size(), 1);
        QCOMPARE(clips.first().value("key").toString(), clip.key);
        QCOMPARE(clips.first().value("bytes").toULongLong(), qulonglong(media.size()));
    }
    void requestDeadlines()
    {
        HttpFixture server; HttpTransport network;
        server.mode = "drip";
        HttpRequest metadata; metadata.url = server.url(); metadata.totalTimeoutMs = 80;
        HttpOperation bounded(network, metadata, {}, {}, {});
        QSignalSpy first(&bounded, &HttpOperation::finished); bounded.start();
        QTRY_COMPARE_WITH_TIMEOUT(first.size(), 1, 3000);
        QCOMPARE(bounded.result().error, "Timeout");
        HttpRequest media; media.url = server.url(); media.totalTimeoutMs = 0; media.inactivityTimeoutMs = 150;
        QByteArray received;
        HttpOperation healthy(network, media, {}, {}, [&](const QByteArray &bytes) { received += bytes; return QString(); });
        QSignalSpy second(&healthy, &HttpOperation::finished); healthy.start();
        QTRY_COMPARE_WITH_TIMEOUT(second.size(), 1, 3000);
        QVERIFY(healthy.result().error.isEmpty()); QCOMPARE(received, "xxxxxxxx");
        server.mode = "hold";
        HttpOperation stalled(network, media, {}, {}, {});
        QSignalSpy third(&stalled, &HttpOperation::finished); stalled.start();
        QTRY_COMPARE_WITH_TIMEOUT(third.size(), 1, 3000);
        QVERIFY(!stalled.result().error.isEmpty());
    }
    void credentialUrlsNeverReachTransport()
    {
        HttpFixture server; HttpTransport network;
        HttpRequest request; request.url = server.url(); request.url.setUserInfo("user:password");
        HttpOperation operation(network, request, {}, {}, {});
        QSignalSpy finished(&operation, &HttpOperation::finished); operation.start();
        QCOMPARE(finished.size(), 1); QCOMPARE(operation.result().error, "UnsafeUrl");
        QVERIFY(server.requests.isEmpty());
        server.redirects["/start"] = request.url.toEncoded();
        request.url = server.url("/start");
        HttpOperation redirect(network, request, {}, {}, {});
        QSignalSpy redirected(&redirect, &HttpOperation::finished); redirect.start();
        QTRY_COMPARE(redirected.size(), 1); QCOMPARE(redirect.result().error, "UnsafeRedirect");
        QCOMPARE(server.requests.size(), 1);
    }
    void resume_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::newRow("range206") << QString("206");
        QTest::newRow("restart200") << QString("full");
        QTest::newRow("changed-validator") << QString("validator-change");
        QTest::newRow("missing-validator") << QString("missing-validator");
    }
    void resume()
    {
        QFETCH(QString, mode);
        QTemporaryDir directory; auto cache = std::make_unique<CacheStore>(directory.path() + "/cache");
        QVERIFY(cache->valid()); cache->configure(1000000, 0);
        HttpFixture server; server.media = media; server.mode = "interrupted"; HttpTransport transport;
        auto representation = rep(server.url()); representation.checksum = contentDigest(media).toLatin1();
        {
            Transfer transfer(*cache, transport, representation, probe, {}, [] { return 123; });
            QSignalSpy done(&transfer, &Transfer::finished); transfer.start();
            QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 20000);
            QVERIFY(!transfer.error().isEmpty()); QVERIFY(!cache->contains(representation.key));
            QCOMPARE(transfer.received(), media.size() / 2);
        }
        // Reconcile persisted partials with a new owner, not process memory.
        cache.reset(); cache = std::make_unique<CacheStore>(directory.path() + "/cache"); QVERIFY(cache->valid()); cache->configure(1000000, 0);
        server.mode = mode;
        {
            Transfer transfer(*cache, transport, representation, probe, {}, [] { return 124; });
            QSignalSpy done(&transfer, &Transfer::finished); transfer.start();
            QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 20000);
            QVERIFY(server.requests.last().contains("Range: bytes=" + QByteArray::number(media.size() / 2) + '-'));
            QVERIFY(server.requests.last().contains("If-Range: \"fixture-one\""));
            if (mode == "206" || mode == "full") QVERIFY2(transfer.error().isEmpty(), qPrintable(transfer.error()));
            else { QCOMPARE(transfer.error(), "InvalidRange"); QVERIFY(!cache->contains(representation.key)); }
        }
        if (mode != "206" && mode != "full") {
            server.mode = "full";
            Transfer retry(*cache, transport, representation, probe, {}, [] { return 125; });
            QSignalSpy done(&retry, &Transfer::finished); retry.start(); QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 20000);
            QVERIFY2(retry.error().isEmpty(), qPrintable(retry.error())); QVERIFY(!server.requests.last().contains("Range:"));
        }
        QCOMPARE(OwnedDirectory(cache->path()).read("objects/" + representation.key + ".media", 1000000), media);
    }
    void unknownSizeCapAndValidation()
    {
        QTemporaryDir directory; CacheStore cache(directory.path() + "/cache"); QVERIFY(cache.valid());
        const auto baseline = cache.usage().bytes; cache.configure(baseline + 2000, 0);
        HttpFixture server; server.media = QByteArray(100000, 'x'); server.mode = "chunked";
        HttpTransport transport; auto representation = rep(server.url()); representation.bytes = -1;
        Transfer transfer(cache, transport, representation, probe, {}, [] { return 123; });
        QSignalSpy done(&transfer, &Transfer::finished); transfer.start(); QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 20000);
        QCOMPARE(transfer.error(), "CacheFull"); QVERIFY(cache.usage().bytes <= baseline + 2000); QVERIFY(cache.entries().isEmpty());
        server.mode = "full"; cache.configure(1000000, 0);
        Transfer invalid(cache, transport, representation, probe, {}, [] { return 124; });
        QSignalSpy invalidDone(&invalid, &Transfer::finished); invalid.start(); QTRY_COMPARE_WITH_TIMEOUT(invalidDone.size(), 1, 20000);
        QCOMPARE(invalid.error(), "ProbeFailed"); QVERIFY(cache.entries().isEmpty());
        server.media = media;
        representation.checksum = QByteArray(64, '0');
        Transfer checksum(cache, transport, representation, probe, {}, [] { return 124; });
        QSignalSpy checksumDone(&checksum, &Transfer::finished); checksum.start(); QTRY_COMPARE_WITH_TIMEOUT(checksumDone.size(), 1, 20000);
        QCOMPARE(checksum.error(), "ChecksumMismatch"); QVERIFY(cache.entries().isEmpty());
    }
    void completeRange416()
    {
        for (const auto complete : {false, true}) {
            QTemporaryDir directory; CacheStore cache(directory.path() + "/cache"); cache.configure(1000000, 0); QVERIFY(cache.valid());
            HttpFixture server; server.media = media; server.mode = "416"; HttpTransport network;
            const auto representation = rep(server.url());
            const auto bytes = complete ? media : media.left(media.size() / 2);
            const int file = cache.openPartial(representation.key, true); QVERIFY(file >= 0);
            QVERIFY(cache.reserve(bytes.size())); QVERIFY(cache.append(file, bytes)); QCOMPARE(fsync(file), 0); close(file);
            cache.releaseReservation();
            QVERIFY(cache.writeMetadata("partials/" + representation.key + ".json", {{"version", 1}, {"key", representation.key},
                {"url", representation.url.toString(QUrl::FullyEncoded)}, {"effectiveUrl", representation.url.toString(QUrl::FullyEncoded)}, {"validator", "\"fixture-one\""},
                {"received", bytes.size()}, {"total", media.size()}}));
            Transfer transfer(cache, network, representation, probe, {}, [] { return 123; });
            QSignalSpy done(&transfer, &Transfer::finished); transfer.start(); QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 20000);
            QVERIFY(server.requests.last().contains("Range: bytes=" + QByteArray::number(bytes.size()) + '-'));
            if (complete) {
                QVERIFY2(transfer.error().isEmpty(), qPrintable(transfer.error())); QVERIFY(cache.contains(representation.key));
                QCOMPARE(OwnedDirectory(cache.path()).read("objects/" + representation.key + ".media", 1000000), media);
            } else { QCOMPARE(transfer.error(), "InvalidRange"); QVERIFY(cache.entries().isEmpty()); }
        }
    }
    void changedUrlAndLyingLength()
    {
        QTemporaryDir directory; CacheStore cache(directory.path() + "/cache"); cache.configure(1000000, 0); QVERIFY(cache.valid());
        HttpFixture server; server.media = media; server.mode = "interrupted"; HttpTransport network;
        const auto previous = rep(server.url("/old"));
        {
            Transfer transfer(cache, network, previous, probe, {}, [] { return 123; });
            QSignalSpy done(&transfer, &Transfer::finished); transfer.start(); QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 20000);
            QVERIFY(!transfer.error().isEmpty()); QVERIFY(!cache.contains(previous.key));
        }
        server.mode = "full";
        const auto next = rep(server.url("/new")); QVERIFY(next.key != previous.key);
        Transfer changed(cache, network, next, probe, {}, [] { return 124; });
        QSignalSpy done(&changed, &Transfer::finished); changed.start(); QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 20000);
        QVERIFY2(changed.error().isEmpty(), qPrintable(changed.error()));
        QVERIFY(!server.requests.last().contains("Range:"));
        QCOMPARE(OwnedDirectory(cache.path()).read("objects/" + next.key + ".media", 1000000), media);
        QVERIFY(cache.usage().partial > 0); // Old bytes are accounted, never reused for a new URL.
        server.mode = "lying-length";
        auto lying = rep(server.url("/lying")); lying.bytes = -1;
        Transfer mismatch(cache, network, lying, probe, {}, [] { return 125; });
        QSignalSpy mismatchDone(&mismatch, &Transfer::finished); mismatch.start(); QTRY_COMPARE_WITH_TIMEOUT(mismatchDone.size(), 1, 20000);
        QVERIFY(!mismatch.error().isEmpty()); QVERIFY(!cache.contains(lying.key)); QVERIFY(cache.contains(next.key));
    }
    void redirectsAndCancellation()
    {
        QTemporaryDir directory; CacheStore cache(directory.path() + "/cache"); QVERIFY(cache.valid()); cache.configure(1000000, 0);
        HttpFixture server; server.media = media; HttpTransport transport;
        Transfer transfer(cache, transport, rep(server.url("/redirect")), probe, {}, [] { return 123; });
        QSignalSpy done(&transfer, &Transfer::finished); transfer.start(); QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 20000);
        QVERIFY2(transfer.error().isEmpty(), qPrintable(transfer.error())); QCOMPARE(server.requests.size(), 2);
        Transfer unsafe(cache, transport, rep(server.url("/unsafe")), probe, {}, [] { return 123; });
        QSignalSpy unsafeDone(&unsafe, &Transfer::finished); unsafe.start(); QTRY_COMPARE_WITH_TIMEOUT(unsafeDone.size(), 1, 20000);
        QCOMPARE(unsafe.error(), "UnsafeRedirect");
        Transfer empty(cache, transport, rep(server.url("/emptyredirect")), probe, {}, [] { return 123; });
        QSignalSpy emptyDone(&empty, &Transfer::finished); empty.start(); QTRY_COMPARE_WITH_TIMEOUT(emptyDone.size(), 1, 20000);
        QCOMPARE(empty.error(), "UnsafeRedirect");
        server.mode = "hold";
        Transfer held(cache, transport, rep(server.url("/hold")), probe, {}, [] { return 123; });
        QSignalSpy heldDone(&held, &Transfer::finished); held.start(); QTRY_COMPARE(server.requests.size(), 5);
        held.cancel("PolicyDeferred"); QCOMPARE(heldDone.size(), 1); QCOMPARE(held.error(), "PolicyDeferred");
    }
    void probeCrashAndPlaylist()
    {
        QTemporaryDir directory; CacheStore cache(directory.path() + "/cache"); QVERIFY(cache.valid()); cache.configure(1000000, 0);
        HttpFixture server; server.media = media; HttpTransport transport;
        Transfer failed(cache, transport, rep(server.url()), "/missing/probe", {}, [] { return 123; });
        QSignalSpy failedDone(&failed, &Transfer::finished); failed.start(); QTRY_COMPARE_WITH_TIMEOUT(failedDone.size(), 1, 20000);
        QCOMPARE(failed.error(), "ProbeFailed"); QVERIFY(cache.entries().isEmpty());
        QFile crash(directory.path() + "/crash-probe"); QVERIFY(crash.open(QIODevice::WriteOnly));
        crash.write("#!/bin/sh\nulimit -c 0\nkill -SEGV $$\n"); crash.close();
        QVERIFY(crash.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        Transfer crashed(cache, transport, rep(server.url()), crash.fileName(), {}, [] { return 123; });
        QSignalSpy crashedDone(&crashed, &Transfer::finished); crashed.start(); QTRY_COMPARE_WITH_TIMEOUT(crashedDone.size(), 1, 20000);
        QCOMPARE(crashed.error(), "ProbeFailed"); QVERIFY(cache.entries().isEmpty());
        server.media = "#EXTM3U\n#EXTINF:10\nhttp://127.0.0.1:9/must-not-open\n";
        auto representation = rep(server.url()); representation.bytes = -1;
        Transfer playlist(cache, transport, representation, probe, {}, [] { return 123; });
        QSignalSpy done(&playlist, &Transfer::finished); playlist.start(); QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 20000);
        QCOMPARE(playlist.error(), "ProbeFailed"); QVERIFY(cache.entries().isEmpty());
    }
    void resumeThroughChangedRedirect()
    {
        QTemporaryDir directory; CacheStore cache(directory.path() + "/cache"); cache.configure(1000000, 0);
        HttpFixture server; server.media = media; HttpTransport network;
        server.redirects["/origin"] = "/expired-location"; server.modes["/expired-location"] = "interrupted";
        const auto representation = rep(server.url("/origin"));
        {
            Transfer transfer(cache, network, representation, probe, {}, [] { return 123; });
            QSignalSpy done(&transfer, &Transfer::finished); transfer.start(); QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 20000);
            QVERIFY(!transfer.error().isEmpty()); QCOMPARE(transfer.received(), media.size() / 2);
        }
        QCOMPARE(cache.metadata("partials/" + representation.key + ".json").value("url").toString(), representation.url.toString(QUrl::FullyEncoded));
        server.requests.clear(); server.redirects["/origin"] = "/current-location";
        server.modes["/expired-location"] = "missing"; server.modes["/current-location"] = "206";
        const auto marker = server.media.indexOf("Lavf");
        QVERIFY(marker >= 0 && marker < media.size() / 2);
        server.media[marker] = 'Z'; // Same ETag/length, different representation prefix.
        Transfer resumed(cache, network, representation, probe, {}, [] { return 124; });
        QSignalSpy done(&resumed, &Transfer::finished); resumed.start(); QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 20000);
        QVERIFY2(resumed.error().isEmpty(), qPrintable(resumed.error()));
        QCOMPARE(server.requests.size(), 2);
        QVERIFY(server.requests.first().startsWith("GET /origin "));
        QVERIFY(server.requests.last().startsWith("GET /current-location "));
        QVERIFY(!server.requests.first().contains("Range:"));
        QVERIFY(!server.requests.last().contains("Range:"));
        QCOMPARE(OwnedDirectory(cache.path()).read("objects/" + representation.key + ".media", 1000000), server.media);
    }
    void resumeThroughStableRedirect()
    {
        QTemporaryDir directory; CacheStore cache(directory.path() + "/cache"); cache.configure(1000000, 0);
        HttpFixture server; server.media = media; HttpTransport network;
        server.redirects["/origin"] = "/same"; server.modes["/same"] = "interrupted";
        const auto representation = rep(server.url("/origin"));
        {
            Transfer first(cache, network, representation, probe, {}, [] { return 123; });
            QSignalSpy done(&first, &Transfer::finished); first.start(); QTRY_COMPARE(done.size(), 1);
            QCOMPARE(first.received(), media.size() / 2);
        }
        server.redirects.remove("/origin"); server.modes["/origin"] = "retry";
        {
            Transfer throttled(cache, network, representation, probe, {}, [] { return 124; });
            QSignalSpy done(&throttled, &Transfer::finished); throttled.start(); QTRY_COMPARE(done.size(), 1);
            QCOMPARE(throttled.error(), "HttpError");
            QCOMPARE(cache.metadata("partials/" + representation.key + ".json").value("received").toInteger(), media.size() / 2);
            QCOMPARE(OwnedDirectory(cache.path()).read("partials/" + representation.key + ".part", 1000000), media.left(media.size() / 2));
        }
        server.redirects["/origin"] = "/same"; server.modes.remove("/origin");
        server.requests.clear(); server.modes["/same"] = "206";
        Transfer next(cache, network, representation, probe, {}, [] { return 124; });
        QSignalSpy done(&next, &Transfer::finished); next.start(); QTRY_COMPARE(done.size(), 1);
        QVERIFY2(next.error().isEmpty(), qPrintable(next.error()));
        QVERIFY(!server.requests.first().contains("Range:"));
        QVERIFY(server.requests.last().startsWith("GET /same "));
        QVERIFY(server.requests.last().contains("\r\nRange: bytes=" + QByteArray::number(media.size() / 2) + "-\r\n"));
        QVERIFY(server.requests.last().contains("If-Range: \"fixture-one\""));
        QCOMPARE(OwnedDirectory(cache.path()).read("objects/" + representation.key + ".media", 1000000), media);
    }
    void liveCheckpointThresholds_data()
    {
        QTest::addColumn<bool>("age");
        QTest::newRow("bytes") << false;
        QTest::newRow("age") << true;
    }
    void liveCheckpointThresholds()
    {
        QFETCH(bool, age);
        QTemporaryDir directory; CacheStore cache(directory.path() + "/cache"); cache.configure(32000000, 0);
        HttpFixture server; server.media = QByteArray(16000000, 'x'); server.mode = "controlled";
        HttpTransport transport;
        auto representation = rep(server.url()); representation.bytes = server.media.size();
        qint64 checkpointNow = 10000;
        Transfer transfer(cache, transport, representation, probe, {}, [] { return 123; }, nullptr, [&] { return checkpointNow; });
        QSignalSpy done(&transfer, &Transfer::finished); transfer.start();
        const auto metadata = [&] { return cache.metadata("partials/" + representation.key + ".json").value("received").toInteger(-1); };
        QTRY_COMPARE(metadata(), qint64(0)); QVERIFY(server.controlled);
        checkpointNow += 1999;
        server.controlled->write(QByteArray(65536, 'x'));
        QTRY_COMPARE(transfer.received(), qint64(65536));
        QCOMPARE(metadata(), qint64(0)); QCOMPARE(done.size(), 0);
        const qint64 threshold = age ? 65537 : 8 * 1024 * 1024;
        if (age) ++checkpointNow;
        else {
            // Freeze elapsed time below its threshold, even on a slow runner.
            server.controlled->write(QByteArray(threshold - 65536 - 1, 'x'));
            QTRY_COMPARE_WITH_TIMEOUT(transfer.received(), threshold - 1, 5000);
            QCOMPARE(metadata(), qint64(0));
        }
        server.controlled->write("x");
        QTRY_COMPARE_WITH_TIMEOUT(transfer.received(), threshold, 5000);
        // Read durable metadata while HTTP is still open, not cancellation or
        // terminal persistence. The final byte alone crosses this row's gate.
        QCOMPARE(metadata(), threshold);
        QCOMPARE(done.size(), 0);
        checkpointNow += 1999;
        server.controlled->write("x"); QTRY_COMPARE(transfer.received(), threshold + 1);
        QCOMPARE(metadata(), threshold); // Every checkpoint restarts its age.
        ++checkpointNow;
        server.controlled->write("x"); QTRY_COMPARE(transfer.received(), threshold + 2);
        QCOMPARE(metadata(), threshold + 2); QCOMPARE(done.size(), 0);
        transfer.cancel(); QTRY_COMPARE(done.size(), 1);
        QCOMPARE(cache.usage().reserved, quint64(0));
    }
    void backlogAllowsUsageReplies_data()
    {
        QTest::addColumn<bool>("backlogged");
        QTest::addColumn<bool>("cancel");
        QTest::newRow("burst") << true << false;
        QTest::newRow("gated") << false << false;
        QTest::newRow("cancel") << true << true;
    }
    void backlogAllowsUsageReplies()
    {
        QFETCH(bool, backlogged);
        QFETCH(bool, cancel);
        constexpr qint64 chunk = 64 * 1024;
        constexpr quint64 cap = 32 * 1024 * 1024;
        QTemporaryDir directory;
        HttpFixture server;
        const auto paths = queueConfig(directory.path(), {source(server)});
        const auto victim = rep(server.url("/victim.mp4"));
        {
            CacheStore seed(paths.cache);
            seed.configure(cap, 0);
            const int fd = seed.openPartial(victim.key);
            QVERIFY(fd >= 0);
            QVERIFY(seed.append(fd, media));
            seed.closePartial(fd);
            QVERIFY(seed.complete(victim, {{"initialFrameDecoded", true}}, 1));
        }
        for (int i = 0; i < 1024; ++i) {
            const auto key = contentDigest(QByteArray::number(i));
            QFile seedFile(paths.cache + "/objects/" + key + ".media");
            QVERIFY(seedFile.open(QIODevice::WriteOnly));
            QCOMPARE(seedFile.write("seed"), qint64(4));
        }
        const auto beforeBootstrap = enumerations;
        CacheStore cache(paths.cache);
        cache.configure(cap, 0);
        cache.setPlaybackSources({}); // The fixture victim is not a protected fallback.
        QVERIFY(cache.usage().safe);
        QVERIFY(enumerations > beforeBootstrap);
        const auto afterBootstrap = enumerations;

        auto bus = QDBusConnection::sessionBus();
        ConfigRepository config(paths);
        CompanionService service(config, bus);
        service.bind(nullptr, &cache, nullptr, nullptr);
        QVERIFY(service.start());
        const auto cleanup = qScopeGuard([&] {
            bus.unregisterService("org.aeriallock.Aerial1");
            bus.unregisterObject("/org/aeriallock/Aerial1");
        });
        const auto client = QDBusConnection::connectToBus(QDBusConnection::SessionBus, "backlog-usage-client");
        const auto disconnectClient = qScopeGuard([] { QDBusConnection::disconnectFromBus("backlog-usage-client"); });
        QVERIFY(client.isConnected());
        QVERIFY(client.baseService() != bus.baseService());

        // A valid MP4 with enough trailing free space to exercise many chunks.
        QByteArray body = media;
        QVERIFY(media.size() < chunk);
        const auto freeSize = quint32(40 * chunk + 17 - media.size());
        char sizeHeader[4]; qToBigEndian(freeSize, sizeHeader);
        body.append(sizeHeader, sizeof sizeHeader).append("free").append(QByteArray(freeSize - 8, 'x'));
        auto clip = rep(server.url("/clip.mp4"));
        clip.bytes = body.size();
        clip.checksum = contentDigest(body).toLatin1();
        QPointer<ScriptedReply> reply;
        HttpTransport transport([&](QObject *parent) { return new ScriptedNetwork(reply, body, parent); });
        qint64 checkpointNow = 10000;
        Transfer transfer(cache, transport, clip, probe, {}, [] { return 123; }, nullptr, [&] { return checkpointNow; });
        QSignalSpy done(&transfer, &Transfer::finished);
        const auto firstOffer = (backlogged ? 20 : 1) * chunk;
        qint64 atReply = 0, nextProgress = 0, lastProgress = 0;
        connect(&transfer, &Transfer::progress, &transfer, [&] {
            const auto received = transfer.received();
            // The zero-byte headers notification primes the first checkpoint
            // too, so a one-chunk gated stream can be inspected immediately.
            checkpointNow += 2000; // Trigger real metadata checkpoints without waiting on a clock.
            if (!received) return;
            lastProgress = received;
            if (atReply && !nextProgress) nextProgress = received;
            if (received != chunk) return;
            QMetaObject::invokeMethod(&transfer, [&] {
                QVERIFY(reply);
                QCOMPARE(done.size(), 0);
                QVERIFY(transfer.received() <= 4 * chunk);
                if (backlogged) QVERIFY(reply->bytesAvailable() > 0);
                if (cancel) { transfer.cancel(); return; }

                // Remember where dispatch yielded before gating the queued
                // bytes. The real peer must reply before the rest is released.
                reply->gate();
                auto request = QDBusMessage::createMethodCall("org.aeriallock.Aerial1", "/org/aeriallock/Aerial1",
                    "org.freedesktop.DBus.Properties", "GetAll");
                request << "org.aeriallock.Aerial1";
                auto *pending = new QDBusPendingCallWatcher(client.asyncCall(request), &transfer);
                connect(pending, &QDBusPendingCallWatcher::finished, &transfer, [&, pending] {
                    const QDBusPendingReply<QVariantMap> result = *pending;
                    pending->deleteLater();
                    QVERIFY2(result.isValid(), qPrintable(result.error().message()));
                    atReply = transfer.received();
                    QCOMPARE(done.size(), 0);
                    const auto values = result.value();
                    QVERIFY(values.value("UsageKnown").toBool());
                    QCOMPARE(values.value("ReservedBytes").toULongLong(), quint64(body.size() - atReply));
                    const auto checkpoint = cache.metadata("partials/" + clip.key + ".json").value("received").toInteger();
                    QCOMPARE(checkpoint, atReply);
                    QVERIFY(cache.canAcquire(clip, victim.key));
                    QVERIFY(cache.canWrite(1, true));
                    QCOMPARE(enumerations, afterBootstrap);
                    QCOMPARE(QFileInfo(paths.cache + "/partials/" + clip.key + ".part").size(), atReply);
                    QCOMPARE(values.value("PartialBytes").toULongLong(), fixtureBytes(paths.cache + "/partials"));
                    QCOMPARE(values.value("ManagedBytes").toULongLong(), fixtureBytes(paths.cache));
                    QVERIFY(reply);
                    // Wire EOF is now delivered while the reply still holds a
                    // burst; publication must follow consumption of its tail.
                    reply->offer(body.size(), true);
                });
            }, Qt::QueuedConnection);
        });
        transfer.start();
        QVERIFY(reply);
        reply->offer(firstOffer);
        QTRY_COMPARE(done.size(), 1);
        QCoreApplication::sendPostedEvents();
        QCOMPARE(enumerations, afterBootstrap);
        const auto usage = cache.usage();
        QVERIFY(usage.safe);
        QCOMPARE(usage.reserved, quint64(0));
        QCOMPARE(usage.bytes, fixtureBytes(paths.cache));
        if (cancel) {
            QCOMPARE(transfer.error(), "Cancelled");
            QCOMPARE(transfer.received(), lastProgress);
            QCOMPARE(lastProgress, 4 * chunk);
            QVERIFY(!cache.contains(clip.key));
            QVERIFY(usage.partial >= quint64(lastProgress));
        } else {
            QCOMPARE(transfer.error(), QString());
            QCOMPARE(transfer.received(), qint64(body.size()));
            QCOMPARE(nextProgress, atReply + chunk);
            QCOMPARE(usage.partial, quint64(0));
            QVERIFY(cache.contains(clip.key));
        }
        qInfo() << "usage trace: bootstrap/final enumerations" << afterBootstrap << enumerations
                << "reply after bytes" << atReply << "next chunk end" << nextProgress
                << "terminal bytes" << transfer.received();
    }
    void resumeUsesDurablePrefixAfterTail()
    {
        QTemporaryDir directory; CacheStore cache(directory.path() + "/cache"); cache.configure(1000000, 0);
        HttpFixture server; server.media = media; server.mode = "206"; HttpTransport network;
        auto representation = rep(server.url()); representation.checksum = QCryptographicHash::hash(media, QCryptographicHash::Sha256).toHex();
        const auto prefix = media.size() / 2;
        const int file = cache.openPartial(representation.key, true); QVERIFY(file >= 0);
        const auto bytes = media.left(prefix) + QByteArray(17, 'x');
        QVERIFY(cache.reserve(bytes.size())); QVERIFY(cache.append(file, bytes)); close(file); cache.releaseReservation();
        QVERIFY(cache.writeMetadata("partials/" + representation.key + ".json", {{"version", 1}, {"key", representation.key},
            {"url", representation.url.toString(QUrl::FullyEncoded)}, {"effectiveUrl", representation.url.toString(QUrl::FullyEncoded)},
            {"validator", "\"fixture-one\""}, {"received", prefix}, {"total", media.size()}}));
        Transfer transfer(cache, network, representation, probe, {}, [] { return 123; });
        QSignalSpy done(&transfer, &Transfer::finished); transfer.start(); QTRY_COMPARE(done.size(), 1);
        QVERIFY2(transfer.error().isEmpty(), qPrintable(transfer.error()));
        QVERIFY(server.requests.first().contains("\r\nRange: bytes=" + QByteArray::number(prefix) + "-\r\n"));
        QCOMPARE(OwnedDirectory(cache.path()).read("objects/" + representation.key + ".media", 1000000), media);
    }
    void manifestValidatorsAreResourceScoped()
    {
        QTemporaryDir directory; CacheStore cache(directory.path() + "/cache"); cache.configure(1000000, 0);
        HttpFixture server; HttpTransport network;
        const auto configured = source(server);
        server.bodies["/fixture.json"] = manifest({"old"});
        ManifestStore store(cache, network, {}); QSignalSpy done(&store, &ManifestStore::finished);
        store.refresh(configured); QTRY_COMPARE(done.size(), 1); QVERIFY(store.error().isEmpty());
        server.redirects["/fixture.json"] = "/new.json";
        server.bodies["/new.json"] = manifest({"new"}); server.modes["/new.json"] = "conditional";
        server.requests.clear(); store.refresh(configured); QTRY_COMPARE(done.size(), 2);
        QVERIFY(store.error().isEmpty()); QCOMPARE(store.result().first().assetId, "new");
        QVERIFY(!server.requests.last().contains("If-None-Match:"));
        server.requests.clear(); store.refresh(configured); QTRY_COMPARE(done.size(), 3);
        QVERIFY(store.error().isEmpty()); QCOMPARE(store.result().first().assetId, "new");
        QVERIFY(server.requests.last().contains("If-None-Match:"));
        QVERIFY(!server.requests.first().contains("If-None-Match:"));
        server.redirects["/fixture.json"] = "/unsolicited.json";
        server.bodies["/unsolicited.json"] = manifest({"fresh"}); server.modes["/unsolicited.json"] = "unsolicited-304-once";
        server.requests.clear(); store.refresh(configured); QTRY_COMPARE(done.size(), 4);
        QVERIFY(store.error().isEmpty()); QCOMPARE(store.result().first().assetId, "fresh");
        QCOMPARE(server.requests.size(), 3);
        QVERIFY(!server.requests.last().contains("If-None-Match:"));
    }
    void sizingPassConcurrency()
    {
        HttpFixture server; HttpTransport network;
        server.mode = "hold-all";
        QList<Representation> items;
        for (int i = 0; i < 100; ++i) {
            auto value = rep(server.url("/held" + QString::number(i))); value.bytes = -1;
            items.append(value);
        }
        RepresentationSizer sizer(network, {}, nullptr, 30000, 3);
        QSignalSpy done(&sizer, &RepresentationSizer::finished); sizer.start(items);
        QTRY_COMPARE(server.requests.size(), 3);
        QTest::qWait(100);
        QCOMPARE(server.requests.size(), 3); QCOMPARE(done.size(), 0);
        sizer.cancel(); QCOMPARE(done.size(), 1);
    }
    void sizingPassDeadline()
    {
        HttpFixture server; server.mode = "hold-all"; HttpTransport network;
        QList<Representation> items;
        for (int i = 0; i < 100; ++i) {
            auto value = rep(server.url("/stalled" + QString::number(i))); value.bytes = -1;
            items.append(value);
        }
        RepresentationSizer sizer(network, {}, nullptr, 200, 3);
        QSignalSpy done(&sizer, &RepresentationSizer::finished); sizer.start(items);
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 5000);
        const auto result = sizer.result();
        QCOMPARE(result.size(), 100);
        QCOMPARE(std::count_if(result.begin(), result.end(), [](const Representation &value) { return value.bytes >= 0; }), 0);
    }
    void queueRefreshAfterPermanentUrlFailure()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"old"}); server.modes["/old.mp4"] = "missing";
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        qint64 now = 100000;
        PlannerState state(paths.state, [&now] { return now; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [&now] { return now; }); queue.start();
        const auto failed = queue.acquire({}, 1); QTRY_VERIFY_WITH_TIMEOUT(ended(queue, failed), 20000);
        QVERIFY(cache.entries().isEmpty()); QVERIFY(!queue.job(failed).value("errors").toObject().isEmpty());
        const auto old = SourceResolver::parse(source(server), server.url("/fixture.json"), server.bodies["/fixture.json"]).representations.first();
        QVERIFY(!state.eligible(old.key));
        const auto countOldGets = [&] {
            int count = 0;
            for (const auto &request : server.requests) if (request.startsWith("GET /old.mp4 ")) ++count;
            return count;
        };
        const auto initialOldGets = countOldGets(); QVERIFY(initialOldGets > 0);
        // A later ordinary evaluation refreshes metadata, making a changed
        // representation eligible without clearing the permanent old URL retry.
        server.bodies["/fixture.json"] = manifest({"new"}); now += 3600;
        const auto refreshed = queue.acquire({}, 1); QTRY_VERIFY_WITH_TIMEOUT(ended(queue, refreshed), 20000);
        QCOMPARE(queue.job(refreshed).value("state").toString(), "succeeded");
        QCOMPARE(cache.entries().size(), 1); QCOMPARE(cache.entries()[0].toObject().value("assetId").toString(), "new");
        QCOMPARE(countOldGets(), initialOldGets); // Includes the bounded range size probe, not a second payload retry.
    }
    void queueDisabledSourceCannotProtectFallback_data()
    {
        QTest::addColumn<QString>("operation");
        QTest::addColumn<bool>("disabledRecent");
        for (const auto *operation : {"admission", "prune", "lower-cap", "storage-failure"})
            for (bool recent : {false, true}) QTest::newRow(qPrintable(QString(operation) + (recent ? "-disabled-newer" : "-disabled-older"))) << QString(operation) << recent;
    }
    void queueDisabledSourceCannotProtectFallback()
    {
        QFETCH(QString, operation); QFETCH(bool, disabledRecent);
        QTemporaryDir directory; HttpFixture server;
        auto disabledSource = source(server, "disabled"); disabledSource["enabled"] = false;
        const auto paths = queueConfig(directory.path(), {source(server), disabledSource});
        ConfigRepository config(paths); CacheStore cache(paths.cache); cache.configure(1000000, 0);
        auto enabled = rep(server.url("/enabled.mp4")), disabled = rep(server.url("/disabled.mp4"));
        disabled.sourceId = "disabled";
        const auto seed = [&](const Representation &item, qint64 time) {
            const int fd = cache.openPartial(item.key, true);
            if (fd < 0) return false;
            const bool written = cache.reserve(media.size()) && cache.append(fd, media);
            close(fd);
            return written && cache.complete(item, {{"initialFrameDecoded", true}}, time);
        };
        QVERIFY(seed(enabled, disabledRecent ? 1 : 2)); QVERIFY(seed(disabled, disabledRecent ? 2 : 1));
        HttpTransport network; PlannerState state(paths.state, [] { return 123; }, [] { return 0; });
        const auto blockedState = paths.state + "/planner-v1.json";
        if (operation == "storage-failure") QVERIFY(QDir().mkdir(blockedState));
        const auto restoreState = qScopeGuard([&] { if (operation == "storage-failure") QDir().rmdir(blockedState); });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 123; }); queue.start();
        if (operation == "storage-failure") QCOMPARE(queue.deferReason(), QString("StorageError"));
        QCOMPARE(cache.entries().size(), 2); // Disabling alone retains owned bytes.
        if (operation == "admission") {
            auto next = rep(server.url("/next.mp4"));
            QVERIFY(!cache.canAcquire(next, enabled.key));
            QVERIFY(cache.canAcquire(next, disabled.key));
            return;
        }
        if (operation == "lower-cap") QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 0}}}}).ok());
        else {
            QCOMPARE(cache.prune(true).value("removedBytes").toInteger(), media.size());
            QCOMPARE(cache.entries().size(), 2);
            QCOMPARE(cache.prune(false).value("removedBytes").toInteger(), media.size());
        }
        QVERIFY(cache.contains(enabled.key)); QVERIFY(!cache.contains(disabled.key));
        ContentSnapshot snapshot(cache.path()); QVERIFY(snapshot.valid());
        const auto playable = snapshot.forSources(config.document().effective.value("sources").toArray());
        QCOMPARE(playable.size(), 1); QCOMPARE(playable.first().toObject().value("key").toString(), enabled.key);
        QVERIFY(server.requests.isEmpty());
    }
    void manifestsAndSmallestDiscovery()
    {
        QTemporaryDir directory; CacheStore cache(directory.path() + "/cache"); QVERIFY(cache.valid()); cache.configure(1000000, 0);
        HttpFixture server; HttpTransport transport;
        const QJsonObject source{{"id", "fixture"}, {"type", "community"}, {"source", server.url("/manifest.json").toString()}};
        server.bodies["/manifest.json"] = "{\"manifestUrl\":\"entries.json\"}";
        server.bodies["/entries.json"] = "{\"assets\":[{\"id\":\"large\",\"url-1080-H264\":\"large.mp4\"},{\"id\":\"small\",\"url-1080-H264\":\"small.mp4\"}]}";
        server.bodies["/large.mp4"] = QByteArray(9000, 'L'); server.bodies["/small.mp4"] = QByteArray(1000, 'S');
        ManifestStore store(cache, transport, {}); QSignalSpy refreshed(&store, &ManifestStore::finished);
        store.refresh(source); QTRY_COMPARE(refreshed.size(), 1); QVERIFY2(store.error().isEmpty(), qPrintable(store.error()));
        QCOMPARE(store.result().size(), 2); QCOMPARE(store.cached(source).size(), 2);
        const auto selected = SourceResolver::select(store.result(), source, 1080, {1080}, false);
        RepresentationSizer sizes(transport, {}); QSignalSpy sized(&sizes, &RepresentationSizer::finished);
        server.mode = "head-unknown"; sizes.start(selected); QTRY_COMPARE(sized.size(), 1);
        QCOMPARE(sizes.result()[0].assetId, "small"); QCOMPARE(sizes.result()[0].bytes, 1000);
        QCOMPARE(sizes.result()[1].assetId, "large"); QCOMPARE(sizes.result()[1].bytes, 9000);
        QCOMPARE(server.requests.size(), 6); QVERIFY(server.requests.last().contains("Range: bytes=0-0"));
        // A malformed refresh cannot destroy the validated last-good catalogue.
        server.mode = "full"; server.bodies["/entries.json"] = "not a manifest";
        store.refresh(source); QTRY_COMPARE(refreshed.size(), 2); QCOMPARE(store.error(), "InvalidManifest");
        QCOMPARE(store.cached(source).size(), 2);
        auto edited = source; edited["source"] = server.url("/changed.json").toString();
        QVERIFY(store.cached(edited).isEmpty());
    }
    void queueManualReclaimsDisabledCache()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media + QByteArray(32768, 0);
        server.bodies["/fixture.json"] = manifest({"new"}); server.bodies["/new.mp4"] = server.media;
        auto disabledSource = source(server, "disabled"); disabledSource["enabled"] = false;
        const auto paths = queueConfig(directory.path(), {source(server), disabledSource});
        ConfigRepository config(paths); CacheStore cache(paths.cache); cache.configure(1000000, 0);
        const auto enabled = rep(server.url("/enabled.mp4")); auto disabled = rep(server.url("/disabled.mp4")); disabled.sourceId = "disabled";
        const auto seed = [&](const Representation &item, const QByteArray &payload) {
            const int fd = cache.openPartial(item.key, true); if (fd < 0) return false;
            const bool written = cache.reserve(payload.size()) && cache.append(fd, payload); close(fd);
            return written && cache.complete(item, {{"initialFrameDecoded", true}}, 1);
        };
        QVERIFY(seed(enabled, media)); QVERIFY(seed(disabled, media + QByteArray(65536, 0)));
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", qint64(cache.usage().bytes + 16384)}}}}).ok());
        HttpTransport network; PlannerState state(paths.state, [] { return 123; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 123; }); queue.start();
        const auto job = queue.acquire({}, 1); QTRY_VERIFY_WITH_TIMEOUT(ended(queue, job), 20000);
        QCOMPARE(queue.job(job).value("state").toString(), QString("succeeded"));
        QVERIFY(cache.contains(enabled.key)); QVERIFY(!cache.contains(disabled.key)); QCOMPARE(cache.entries().size(), 2);
    }
    void queueManualSmallestAndDurableJobs()
    {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"large", "small"});
        server.bodies["/large.mp4"] = media + QByteArray(5000, 0);
        server.bodies["/small.mp4"] = media;
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        qint64 now = 100000;
        auto state = std::make_unique<PlannerState>(paths.state, [&now] { return now; }, [] { return 0; });
        auto queue = std::make_unique<TransferQueue>(config, cache, *state, network, probe, QByteArray{}, [&now] { return now; });
        queue->setPolicyReason("Metered"); queue->start();
        const auto id = queue->acquire({}, 1); QVERIFY(!id.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(ended(*queue, id), 20000);
        QCOMPARE(queue->job(id).value("state").toString(), "succeeded");
        QCOMPARE(cache.entries().size(), 1); QCOMPARE(cache.entries()[0].toObject().value("assetId").toString(), "small");
        QStringList gets;
        for (const auto &request : server.requests) if (request.startsWith("GET ") && !request.contains(".json ")) gets.append(QString::fromLatin1(request.split(' ')[1]));
        QCOMPARE(gets, QStringList{"/small.mp4"});
        queue.reset(); state.reset();
        state = std::make_unique<PlannerState>(paths.state, [&now] { return now; }, [] { return 0; });
        queue = std::make_unique<TransferQueue>(config, cache, *state, network, probe, QByteArray{}, [&now] { return now; }); queue->start();
        QCOMPARE(queue->job(id).value("state").toString(), "succeeded");
        QCOMPARE(queue->job(id).value("ready").toInt(), 1);
        const auto repeat = queue->acquire({}, 1);
        QTRY_VERIFY_WITH_TIMEOUT(ended(*queue, repeat), 20000);
        QCOMPARE(cache.entries().size(), 1);
        int mediaGets = 0;
        for (const auto &request : server.requests) if (request.startsWith("GET ") && !request.contains(".json ")) ++mediaGets;
        QCOMPARE(mediaGets, 1); // --limit counts already verified eligible media.
    }
    void queuePresentationDetails()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = QJsonDocument(QJsonObject{{"assets", QJsonArray{
            QJsonObject{{"id", "one"}, {"url-1080-H264", "one.mp4"}, {"accessibilityLabel", "<Literal label>"}, {"title", "Ignored"}},
            QJsonObject{{"id", "two"}, {"url-1080-H264", "two.mp4"}, {"title", "Second title"}},
            QJsonObject{{"id", "three"}, {"url-1080-H264", "three.mp4"}}}}}).toJson();
        server.bodies["/two.mp4"] = media + QByteArray(100, 0); server.bodies["/three.mp4"] = media + QByteArray(200, 0);
        server.modes["/one.mp4"] = "hold-partial";
        auto configured = source(server); configured["name"] = "<Source>";
        const auto paths = queueConfig(directory.path(), {configured});
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network; qint64 now = 100000;
        auto state = std::make_unique<PlannerState>(paths.state, [&] { return now; }, [] { return 0; });
        auto queue = std::make_unique<TransferQueue>(config, cache, *state, network, probe, QByteArray{}, [&] { return now; });
        QMap<QString, QString> titles;
        const auto observe = [&] {
            connect(queue.get(), &TransferQueue::jobChanged, &config, [&](const QString &id) {
                const auto job = queue->job(id);
                if (job.value("state") == "downloading") titles[job.value("assetId").toString()] = job.value("assetTitle").toString();
            });
        };
        observe(); queue->start(); const auto id = queue->acquire({});
        QTRY_COMPARE(queue->job(id).value("state"), QJsonValue("downloading"));
        QCOMPARE(queue->job(id).value("assetTitle"), "<Literal label>"); QCOMPARE(queue->job(id).value("sourceName"), "<Source>");
        QCOMPARE(queue->job(id).value("downloaded").toInteger(), 0);
        const auto durable = state->jobs().value(id).toObject();
        QCOMPARE(durable.value("assetTitle"), "<Literal label>"); QCOMPARE(durable.value("sourceName"), "<Source>");
        CompanionService service(config, QDBusConnection::sessionBus()); service.bind(state.get(), &cache, queue.get(), nullptr);
        QCOMPARE(service.ListSources()[0].value("activeDownloads").toUInt(), uint(1));
        service.bind(nullptr, nullptr, nullptr, nullptr);
        queue.reset(); state.reset(); server.modes["/one.mp4"] = "206";
        state = std::make_unique<PlannerState>(paths.state, [&] { return now; }, [] { return 0; });
        QCOMPARE(state->jobs().value(id).toObject().value("assetTitle"), "<Literal label>");
        queue = std::make_unique<TransferQueue>(config, cache, *state, network, probe, QByteArray{}, [&] { return now; });
        observe(); queue->start(); service.bind(state.get(), &cache, queue.get(), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(ended(*queue, id), 20000);
        QCOMPARE(queue->job(id).value("downloaded").toInteger(), 3);
        QCOMPARE(titles.value("one"), "<Literal label>"); QCOMPARE(titles.value("two"), "Second title"); QCOMPARE(titles.value("three"), "three");
        QStringList publishedTitles;
        for (const auto &clip : state->jobs().value(id).toObject().value("downloadedClips").toArray()) {
            publishedTitles << clip.toObject().value("title").toString();
            QCOMPARE(clip.toObject().value("sourceId"), "fixture");
            QCOMPARE(clip.toObject().value("sourceName"), "<Source>");
        }
        QCOMPARE(publishedTitles, (QStringList{"<Literal label>", "Second title", "three"}));
        QCOMPARE(queue->job(id).value("sourceName"), "<Source>");
        QVERIFY(!QJsonDocument(queue->job(id)).toJson().contains("http://"));
        QCOMPARE(service.ListSources()[0].value("activeDownloads").toUInt(), uint(0));
        QCOMPARE(service.lastCheck(), qulonglong(0)); // manual fetch is not the automatic/refresh check clock
        const auto reused = queue->acquire({}); QTRY_VERIFY(ended(*queue, reused));
        QCOMPARE(queue->job(reused).value("downloaded").toInteger(), 0); QCOMPARE(queue->job(reused).value("ready").toInt(), 3);
        server.modes["/fixture.json"] = "missing";
        const auto failed = queue->refresh({}); QTRY_VERIFY(ended(*queue, failed));
        auto row = service.ListSources()[0]; QCOMPARE(row.value("errorCode").toString(), "HttpError"); QCOMPARE(row.value("httpStatus").toInt(), 404);
        QCOMPARE(service.lastCheck(), qulonglong(now));
        server.modes["/fixture.json"] = "full";
        const auto retry = queue->refresh({}); QTRY_VERIFY(ended(*queue, retry));
        row = service.ListSources()[0]; QCOMPARE(row.value("errorCode").toString(), QString()); QCOMPARE(row.value("httpStatus").toInt(), 200);
        QCOMPARE(row.value("checkedAt").toULongLong(), qulonglong(now));
        const auto outcome = queue->job(retry).value("sourceResults").toObject().value("fixture").toObject();
        QCOMPARE(outcome.value("code"), "Success");
        QVERIFY(outcome.value("sequence").toInteger() > queue->job(failed).value("sourceResults").toObject().value("fixture").toObject().value("sequence").toInteger());
        now += 100;
        const auto prune = queue->prune(true); QTRY_VERIFY(ended(*queue, prune));
        QCOMPARE(service.lastCheck(), qulonglong(now - 100));
    }

    void queuePublicationReceiptRestart()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one"});
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        auto state = std::make_unique<PlannerState>(paths.state, [] { return 100000; }, [] { return 0; });
        auto queue = std::make_unique<TransferQueue>(config, cache, *state, network, probe, QByteArray{}, [] { return 100000; });
        bool failing = false;
        SyncFault fault([&](int fd) { return failing && QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd)).startsWith(paths.state + '/'); });
        connect(queue.get(), &TransferQueue::contentChanged, &config, [&] { failing = true; });
        queue->start(); const auto id = queue->acquire({}, 1);
        QTRY_COMPARE_WITH_TIMEOUT(queue->deferReason(), "StorageError", 10000);
        QCOMPARE(cache.entries().size(), 1); QVERIFY(!ended(*queue, id));
        QCOMPARE(cache.metadata("committed.json").value("index").toObject().value("entries").toArray().first().toObject().value("publisherJob").toString(), id);
        QCOMPARE(state->jobs().value(id).toObject().value("downloaded").toInteger(), 0);
        queue.reset(); state.reset(); failing = false;
        state = std::make_unique<PlannerState>(paths.state, [] { return 100000; }, [] { return 0; });
        const auto other = contentDigest("another-job-same-asset");
        QVERIFY(state->saveJob(other, state->jobs().value(id).toObject()));
        queue = std::make_unique<TransferQueue>(config, cache, *state, network, probe, QByteArray{}, [] { return 100000; });
        queue->start(); QTRY_VERIFY_WITH_TIMEOUT(ended(*queue, id), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(ended(*queue, other), 10000);
        QCOMPARE(queue->job(other).value("downloaded").toInteger(), 0);
        QCOMPARE(queue->job(id).value("downloaded").toInteger(), 1);
        QCOMPARE(queue->job(id).value("downloadedClips").toArray().size(), 1);
        QCOMPARE(queue->job(id).value("downloadedClips").toArray().first().toObject().value("title"), "one");
        QCOMPARE(queue->job(id).value("assetTitle"), "one"); QCOMPARE(queue->job(id).value("sourceName"), "fixture");
        QCOMPARE(std::count_if(server.requests.begin(), server.requests.end(), [](const QByteArray &r) { return r.startsWith("GET /one.mp4"); }), 1);
    }

    void queueDisableSource_data()
    {
        QTest::addColumn<QString>("stage"); QTest::addColumn<bool>("automatic"); QTest::addColumn<QString>("type");
        for (const auto *type : {"apple", "community"})
            for (bool automatic : {false, true})
                for (const auto *stage : {"queued", "manifest", "sizing", "transfer"})
                    QTest::newRow(qPrintable(QString(type) + '-' + (automatic ? "automatic-" : "manual-") + stage))
                        << QString(stage) << automatic << QString(type);
    }

    void queueDisableSource()
    {
        QFETCH(QString, stage); QFETCH(bool, automatic); QFETCH(QString, type);
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"clip"});
        auto selectedSource = source(server); selectedSource["type"] = type;
        if (stage == "manifest") server.modes["/fixture.json"] = "hold-all";
        if (stage == "sizing") server.modes["/clip.mp4"] = "hold-all";
        if (stage == "transfer") server.modes["/clip.mp4"] = "hold-partial";
        const auto paths = queueConfig(directory.path(), {selectedSource}, automatic);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; });
        queue.start();
        QString id;
        if (automatic) {
            const auto jobs = queue.jobs(); QVERIFY(!jobs.isEmpty()); id = jobs.begin().key();
        } else id = queue.acquire({"fixture"});
        QVERIFY(!id.isEmpty());
        if (stage == "manifest") QTRY_VERIFY(!server.requests.isEmpty());
        if (stage == "sizing") QTRY_VERIFY(std::any_of(server.requests.begin(), server.requests.end(), [](const QByteArray &r) { return r.startsWith("HEAD /clip.mp4"); }));
        const auto parsed = SourceResolver::parse(selectedSource, server.url("/fixture.json"), server.bodies["/fixture.json"]);
        QCOMPARE(parsed.representations.size(), 1); const auto key = parsed.representations[0].key;
        if (stage == "transfer") {
            QTRY_VERIFY(OwnedDirectory(cache.path()).read("partials/" + key + ".part", 1000000).size() == media.size() / 2);
        }
        // A queued second manual request also has to consult the new selection.
        const auto queued = queue.acquire({"fixture"}); QVERIFY(!queued.isEmpty());
        selectedSource["enabled"] = false;
        QVERIFY(config.update(config.document().revision, {{"sources", QJsonArray{selectedSource}}}).ok());
        QTRY_VERIFY_WITH_TIMEOUT(ended(queue, id) && ended(queue, queued), 10000);
        QCOMPARE(queue.job(id).value("errorCode"), "NoRemoteSources");
        QCOMPARE(queue.job(queued).value("errorCode"), "NoRemoteSources");
        QVERIFY(cache.entries().isEmpty());
        if (stage == "queued") QVERIFY(server.requests.isEmpty());
        const auto count = server.requests.size();
        // Explicit IDs and manual bypass do not bypass source enablement.
        const auto refresh = queue.refresh({"fixture"}), fetch = queue.acquire({"fixture"});
        QTRY_VERIFY(ended(queue, refresh) && ended(queue, fetch));
        QCOMPARE(queue.job(refresh).value("errorCode"), "NoRemoteSources");
        QCOMPARE(server.requests.size(), count);
        if (stage == "transfer") {
            QCOMPARE(OwnedDirectory(cache.path()).read("partials/" + key + ".part", 1000000), media.left(media.size() / 2));
            QCOMPARE(cache.metadata("partials/" + key + ".json").value("received").toInteger(), qint64(media.size() / 2));
            QCOMPARE(queue.job(id).value("assetTitle"), "clip"); QCOMPARE(queue.job(id).value("sourceName"), "fixture");
            QCOMPARE(queue.job(id).value("downloaded").toInteger(), 0);
        }
        server.modes.clear(); server.modes["/clip.mp4"] = "206";
        selectedSource["enabled"] = true;
        QVERIFY(config.update(config.document().revision, {{"sources", QJsonArray{selectedSource}}}).ok());
        const auto enabled = queue.acquire({"fixture"}, 1);
        QTRY_VERIFY_WITH_TIMEOUT(ended(queue, enabled), 20000);
        QCOMPARE(cache.entries().size(), 1);
        if (stage == "transfer") QVERIFY(std::any_of(server.requests.begin(), server.requests.end(), [](const QByteArray &r) { return r.contains("Range: bytes="); }));
        CompanionService service(config, QDBusConnection::sessionBus()); service.bind(&state, &cache, &queue, nullptr);
        QCOMPARE(service.readyClips(), uint(1));
        const auto before = cache.entries();
        selectedSource["enabled"] = false;
        QVERIFY(config.update(config.document().revision, {{"sources", QJsonArray{selectedSource}}}).ok());
        QCOMPARE(service.readyClips(), uint(0));
        const auto disabled = service.ListSources(); QCOMPARE(disabled.size(), 1);
        QCOMPARE(disabled[0].value("enabled").toBool(), false); QCOMPARE(disabled[0].value("state").toString(), "disabled");
        QCOMPARE(disabled[0].value("readyClips").toUInt(), uint(1)); QCOMPARE(cache.entries(), before);
        selectedSource["enabled"] = true;
        QVERIFY(config.update(config.document().revision, {{"sources", QJsonArray{selectedSource}}}).ok());
        const auto reused = queue.acquire({"fixture"}, 1);
        const auto payloads = [](const QList<QByteArray> &requests) {
            return std::count_if(requests.begin(), requests.end(), [](const QByteArray &r) { return r.startsWith("GET /clip.mp4"); });
        };
        const auto oldGets = payloads(server.requests);
        QTRY_VERIFY_WITH_TIMEOUT(ended(queue, reused), 20000);
        QCOMPARE(payloads(server.requests), oldGets); QCOMPARE(cache.entries(), before);
    }

    void unboundQueueDoesNotPublishJobSignals()
    {
        QTemporaryDir directory;
        const auto paths = queueConfig(directory.path(), {}, false);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        PlannerState state(paths.state, [] { return 1000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 1000; });
        CompanionService service(config, QDBusConnection::sessionBus());
        service.bind(&state, &cache, &queue, nullptr);
        service.bind(nullptr, nullptr, nullptr, nullptr);
        QSignalSpy added(&service, &CompanionService::JobAdded);
        emit queue.jobAdded(QStringLiteral("stale"));
        QCOMPARE(added.size(), 0);
        emit queue.jobChanged(QStringLiteral("stale"));
    }

    void inheritedDefaultAcquisition()
    {
        // Use the ordinary shipped descriptor without rewriting it or adding a
        // user config. Only transport routing is injected; no live CDN traffic.
        struct Route {
            QString host;
            QUrl endpoint;
            QList<QUrl> requested;
        } route;
        class RoutedTransport : public QNetworkAccessManager {
        public:
            Route &route;
            RoutedTransport(Route &route, QObject *parent) : QNetworkAccessManager(parent), route(route)
            {
                setProxy(QNetworkProxy::NoProxy);
            }
        protected:
            QNetworkReply *createRequest(Operation operation, const QNetworkRequest &query, QIODevice *data) override
            {
                if (query.url().host() != route.host) qFatal("default fixture refused an unmapped remote host");
                route.requested.append(query.url());
                auto routed = query;
                auto url = query.url(); url.setScheme(route.endpoint.scheme()); url.setHost(route.endpoint.host()); url.setPort(route.endpoint.port());
                routed.setUrl(url);
                return QNetworkAccessManager::createRequest(operation, routed, data);
            }
        };
        HttpTransport network([&](QObject *parent) { return new RoutedTransport(route, parent); });
        QTemporaryDir directory; HttpFixture server; server.media = media;
        const ConfigPaths paths{QStringLiteral(AERIAL_TEST_SOURCE), directory.path() + "/config/config.json",
            directory.path() + "/cache", directory.path() + "/state", directory.path() + "/run"};
        ConfigRepository config(paths); QVERIFY(!config.document().present); QVERIFY(config.document().acquisitionAllowed());
        const auto sources = config.document().effective.value("sources").toArray(); QCOMPARE(sources.size(), 1);
        const auto source = sources.first().toObject(); QCOMPARE(source.value("id").toString(), "apple-tv");
        const auto url = SourceResolver::manifestUrl(source);
        route.host = url.host(); route.endpoint = server.url();
        server.bodies[url.path().toLatin1()] = manifest({"large", "small"});
        const auto large = url.resolved(QUrl("large.mp4")).path().toLatin1();
        const auto small = url.resolved(QUrl("small.mp4")).path().toLatin1();
        server.bodies[large] = media + QByteArray(4096, 0); server.bodies[small] = media;
        CacheStore cache(paths.cache); PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; });
        queue.start();
        QTRY_COMPARE_WITH_TIMEOUT(cache.entries().size(), 2, 20000);
        QTRY_VERIFY(queue.status() != "downloading" && queue.status() != "planning");
        QList<QByteArray> payloads;
        for (const auto &request : server.requests) if (request.startsWith("GET ") && request.split(' ').value(1) != url.path().toLatin1())
            payloads.append(request.split(' ').value(1));
        QCOMPARE(payloads, (QList<QByteArray>{small, large}));
        QVERIFY(!QFileInfo::exists(paths.config));
        ContentSnapshot snapshot(cache.path()); QVERIFY(snapshot.valid()); QCOMPARE(snapshot.entries().size(), 2);
        for (const auto &entry : snapshot.entries()) {
            QCOMPARE(entry.toObject().value("sourceId").toString(), "apple-tv");
            QVERIFY(entry.toObject().value("probe").toObject().value("initialFrameDecoded").toBool());
        }
    }
    void compatibilityFrontend()
    {
        PolicyPeer peer; QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/first.json"] = manifest({"a1", "a2"}); server.bodies["/second.json"] = manifest({"b1", "b2"});
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("PATH", QStringLiteral(AERIAL_TEST_SOURCE) + "/cli:" + environment.value("PATH"));
        environment.insert("AERIAL_LOCK_SHELL", QStringLiteral(AERIAL_TEST_SOURCE));
        environment.insert("DBUS_SYSTEM_BUS_ADDRESS", qEnvironmentVariable("DBUS_SESSION_BUS_ADDRESS"));
        for (const auto *key : {"XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME", "XDG_RUNTIME_DIR"})
            environment.insert(key, directory.path() + '/' + key);
        OwnedDirectory config(environment.value("XDG_CONFIG_HOME") + "/aerial-lock", true);
        const auto raw = QJsonDocument(QJsonObject{{"sources", QJsonArray{source(server, "first"), source(server, "second")}},
            {"acquisition", QJsonObject{{"automatic", QJsonObject{{"enabled", false}}}}}}).toJson();
        QVERIFY(config.replace("config.json", raw));
        for (const auto &args : {QStringList{"--limit"}, QStringList{"--limit", "-1"}, QStringList{"--limit", "1;touch /must-not-exist"},
                 QStringList{"--other"}, QStringList{"source-id"}}) QCOMPARE(cli(environment, args, true).code, 2);
        QCOMPARE(cli(environment, {"--help"}, true).code, 0); QVERIFY(server.requests.isEmpty());
        QProcess process; process.setProcessEnvironment(environment);
        process.start(QStringLiteral(AERIAL_TEST_SOURCE) + "/companion/aerial", {}); QVERIFY(process.waitForStarted(5000));
        struct Retire { QProcess &p; ~Retire() { if (p.state() != QProcess::NotRunning) { p.terminate(); if (!p.waitForFinished(5000)) { p.kill(); p.waitForFinished(5000); } } } } retire{process};
        QTRY_VERIFY(QDBusConnection::sessionBus().interface()->isServiceRegistered("org.aeriallock.Aerial1").value());
        QCOMPARE(cli(environment, {"--limit", "1"}, true).code, 0);
        const auto cache = environment.value("XDG_CACHE_HOME") + "/aerial-lock/managed-v1";
        const auto entries = ContentSnapshot(cache).entries(); QCOMPARE(entries.size(), 2);
        QMap<QString, int> counts;
        for (const auto &entry : entries) ++counts[entry.toObject().value("sourceId").toString()];
        QCOMPARE(counts.value("first"), 1); QCOMPARE(counts.value("second"), 1);
        QCOMPARE(config.read("config.json", 100000), raw); // The frontend never writes preferences.
        const auto before = server.requests.size();
        QCOMPARE(cli(environment, {"--limit", "1"}, true).code, 0);
        for (int i = before; i < server.requests.size(); ++i) QVERIFY(!server.requests[i].startsWith("GET /a") && !server.requests[i].startsWith("GET /b"));
        QCOMPARE(cli(environment, {"config", "set", "cache.maxBytes", "200000"}).code, 0);
        for (const auto *path : {"/a1.mp4", "/a2.mp4", "/b1.mp4", "/b2.mp4"}) server.bodies[path] = QByteArray(300000, 'x');
        const auto partial = cli(environment, {}, true);
        QCOMPARE(partial.code, 0); QVERIFY(partial.out.contains("CacheFull"));
        QCOMPARE(cli(environment, {"config", "set", "sources", "[]"}).code, 0);
        QCOMPARE(cli(environment, {}, true).code, 1);
        QCOMPARE(ContentSnapshot(cache).entries().size(), 2); // Existing managed files are not discarded.
    }
    void resumeChecksumYieldsToCancellation()
    {
        QTemporaryDir directory; CacheStore cache(directory.path() + "/cache"); cache.configure(20000000, 0);
        HttpFixture server; HttpTransport network;
        auto representation = rep(server.url());
        // Four hash chunks still require yielding before HTTP can begin.
        const QByteArray bytes(4 * 65536, 'x');
        representation.bytes = bytes.size(); representation.checksum = contentDigest(bytes).toLatin1();
        const auto file = cache.openPartial(representation.key, true); QVERIFY(file >= 0);
        QVERIFY(cache.reserve(bytes.size())); QVERIFY(cache.append(file, bytes)); close(file); cache.releaseReservation();
        QVERIFY(cache.writeMetadata("partials/" + representation.key + ".json", {{"version", 1}, {"key", representation.key},
            {"url", representation.url.toString(QUrl::FullyEncoded)}, {"effectiveUrl", representation.url.toString(QUrl::FullyEncoded)}, {"validator", "\"fixture-one\""}, {"received", bytes.size()}, {"total", bytes.size()}}));
        Transfer transfer(cache, network, representation, probe, {}, [] { return 123; });
        QSignalSpy finished(&transfer, &Transfer::finished); transfer.start();
        QTimer::singleShot(0, &transfer, [&] { transfer.cancel(); });
        QTRY_COMPARE(finished.size(), 1); QCOMPARE(transfer.error(), "Cancelled");
        QVERIFY(server.requests.isEmpty()); QVERIFY(cache.entries().isEmpty());
        QCOMPARE(cache.metadata("partials/" + representation.key + ".json").value("received").toInteger(), qint64(bytes.size()));
    }
    void queueBackoffSurvivesEnsureAndRestart()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"clip"}); server.modes["/clip.mp4"] = "retry";
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        qint64 now = 100000;
        auto state = std::make_unique<PlannerState>(paths.state, [&now] { return now; }, [] { return 0; });
        auto queue = std::make_unique<TransferQueue>(config, cache, *state, network, probe, QByteArray{}, [&now] { return now; }); queue->start();
        auto id = queue->acquire({}, 1); QTRY_VERIFY_WITH_TIMEOUT(ended(*queue, id), 20000);
        QVERIFY(cache.entries().isEmpty());
        const auto parsed = SourceResolver::parse(source(server), server.url("/fixture.json"), server.bodies["/fixture.json"]);
        QCOMPARE(parsed.representations.size(), 1); const auto key = parsed.representations[0].key;
        QCOMPARE(state->nextAttempt(key), now + 120);
        queue->ensure(); queue->ensure(); queue.reset(); state.reset();
        state = std::make_unique<PlannerState>(paths.state, [&now] { return now; }, [] { return 0; });
        queue = std::make_unique<TransferQueue>(config, cache, *state, network, probe, QByteArray{}, [&now] { return now; }); queue->start();
        server.modes.remove("/clip.mp4");
        id = queue->acquire({}, 1); QTRY_VERIFY_WITH_TIMEOUT(ended(*queue, id), 20000);
        QVERIFY(cache.entries().isEmpty()); QCOMPARE(state->nextAttempt(key), now + 120);
        now += 120;
        id = queue->acquire({}, 1); QTRY_VERIFY_WITH_TIMEOUT(ended(*queue, id), 20000);
        QCOMPARE(queue->job(id).value("state").toString(), "succeeded"); QCOMPARE(cache.entries().size(), 1);
    }
    void queuePerSourceLimitsAndQueuedCancellation()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/first.json"] = manifest({"a1", "a2"});
        server.bodies["/second.json"] = manifest({"b1", "b2"});
        const auto paths = queueConfig(directory.path(), {source(server, "first"), source(server, "second")});
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; }); queue.start();
        const auto id = queue.acquire({}, 1); QTRY_VERIFY_WITH_TIMEOUT(ended(queue, id), 20000);
        QCOMPARE(queue.job(id).value("state").toString(), "succeeded"); QCOMPARE(cache.entries().size(), 2);
        QMap<QString, int> counts;
        for (const auto &entry : cache.entries()) ++counts[entry.toObject().value("sourceId").toString()];
        QCOMPARE(counts.value("first"), 1); QCOMPARE(counts.value("second"), 1);
        for (const auto &path : {"/a1.mp4", "/a2.mp4", "/b1.mp4", "/b2.mp4"}) server.modes[path] = "hold";
        const auto active = queue.acquire({}, 2), queued = queue.acquire({}, 2);
        QVERIFY(queue.cancel(queued)); QCOMPARE(queue.job(queued).value("state").toString(), "cancelled");
        QTRY_COMPARE(queue.status(), "downloading"); QVERIFY(queue.cancel(active));
        QTRY_VERIFY(ended(queue, active)); QCOMPARE(queue.job(active).value("state").toString(), "cancelled");
        QCOMPARE(cache.entries().size(), 2); QVERIFY(!queue.cancel(queued));
    }
    void queuePersistenceRecovery_data()
    {
        QTest::addColumn<QString>("stage");
        for (const auto *stage : {"planning", "completion", "finalization", "finalization-invalidated"}) QTest::newRow(stage) << QString(stage);
    }
    void queuePersistenceRecovery()
    {
        QFETCH(QString, stage);
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one", "two"});
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; }); queue.start();
        QString id;
        bool failing = false, triggered = false, recovering = false;
        SyncFault fault([&](int fd) {
            const auto path = QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd));
            return failing && path.startsWith(paths.state + '/');
        });
        connect(&queue, &TransferQueue::contentChanged, &queue, [&] {
            if (stage == "completion" && !triggered) { failing = true; triggered = true; }
        });
        connect(&queue, &TransferQueue::jobChanged, &queue, [&](const QString &changed) {
            if (changed != id) return;
            const auto record = queue.job(id);
            if (record.value("state") == "recovering") {
                QCOMPARE(record.value("errorCode"), "StorageError");
                recovering = true;
            }
            if (stage.startsWith("finalization") && !triggered && record.value("state") == "downloading"
                && cache.entries().size() == 1) { failing = true; triggered = true; }
        });
        id = queue.acquire({}, 1); QVERIFY(!id.isEmpty());
        const auto queued = queue.acquire({}, 2); QVERIFY(!queued.isEmpty());
        if (stage == "planning") failing = true;
        QTRY_COMPARE_WITH_TIMEOUT(queue.deferReason(), "StorageError", 10000);
        QVERIFY(recovering);
        QVERIFY(!ended(queue, id));
        QTest::qWait(100); QVERIFY(!ended(queue, queued));
        if (stage == "finalization-invalidated")
            QVERIFY(config.update(config.document().revision, {{"language", "fr"}}).ok());
        failing = false;
        QTRY_VERIFY_WITH_TIMEOUT(ended(queue, id), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(ended(queue, queued), 10000);
        QCOMPARE(queue.job(id).value("state"), "succeeded");
        QCOMPARE(queue.job(queued).value("state"), "succeeded");
        QCOMPARE(cache.entries().size(), 2);
    }
    void downloadBudgetRefillAndLiveChange()
    {
        DownloadBudget budget;
        constexpr auto chunk = DownloadBudget::ChunkBytes;
        budget.setLimit(5, 100);
        QCOMPARE(budget.delayFor(2 * chunk, 100), 0);
        budget.consume(2 * chunk);
        QCOMPARE(budget.delayFor(chunk, 100), 13);
        QCOMPARE(budget.delayFor(chunk, 112), 1);
        QCOMPARE(budget.delayFor(chunk, 113), 0);
        budget.consume(chunk);
        // The half tick of extra credit carries to the following read.
        QCOMPARE(budget.delayFor(chunk, 113), 12);
        budget.setLimit(2, 113);
        QCOMPARE(budget.delayFor(chunk, 113), 30);
        QCOMPARE(budget.delayFor(2 * chunk, 1000), 0);
        budget.consume(2 * chunk);
        QCOMPARE(budget.delayFor(1, 1000), 1);
        budget.setLimit(0, 1000);
        QCOMPARE(budget.delayFor(2 * chunk, 1000), 0);
        budget.consume(2 * chunk);
        budget.setLimit(10, 1000);
        QCOMPARE(budget.delayFor(2 * chunk, 1000), 0);
    }

    void speedReloadReevaluatesAcquisitionPermission()
    {
        QTemporaryDir directory;
        const auto paths = queueConfig(directory.path(), {}, false);
        const auto write = [&](const QByteArray &json) {
            return OwnedDirectory(QFileInfo(paths.config).absolutePath()).replace("config.json", json);
        };
        QVERIFY(write(R"({"sources":null,"acquisition":{"automatic":{"enabled":false},"downloadSpeedLimit":2}})"));
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; });
        queue.start();
        QCOMPARE(queue.deferReason(), "InvalidConfig");
        QVERIFY(write(R"({"sources":[],"acquisition":{"automatic":{"enabled":false},"downloadSpeedLimit":5}})"));
        QSignalSpy reevaluated(&queue, &TransferQueue::changed);
        config.reload();
        QVERIFY(config.document().acquisitionAllowed());
        QVERIFY(!reevaluated.isEmpty());
        QTRY_COMPARE(queue.deferReason(), "Paused");
    }

    void liveSpeedDrainsBufferedReply()
    {
        constexpr auto chunk = DownloadBudget::ChunkBytes;
        QTemporaryDir root;
        CacheStore cache(root.path() + "/cache"); cache.configure(1000000, 0);
        QByteArray body = media;
        char freeSize[4]; qToBigEndian(quint32(6 * chunk - body.size()), freeSize);
        body.append(freeSize, sizeof freeSize).append("free").resize(6 * chunk, '\0');
        QPointer<ScriptedReply> reply;
        HttpTransport network([&](QObject *parent) { return new ScriptedNetwork(reply, body, parent); });
        auto clip = rep(QUrl("http://127.0.0.1/clip")); clip.bytes = body.size();
        qint64 now = 100;
        Transfer transfer(cache, network, clip, probe, {}, [] { return 123; }, nullptr, [&] { return now; });
        QSignalSpy done(&transfer, &Transfer::finished);
        transfer.setDownloadSpeedLimit(2);
        transfer.start();
        QVERIFY(reply);
        const auto firstReply = reply;
        reply->offer(3 * chunk);
        QTRY_COMPARE(transfer.received(), 2 * chunk);
        QCOMPARE(reply->bytesAvailable(), chunk);
        transfer.setDownloadSpeedLimit(0);
        QTRY_COMPARE(transfer.received(), 3 * chunk);
        QCOMPARE(reply, firstReply);
        transfer.setDownloadSpeedLimit(2);
        reply->offer(body.size(), true);
        QTRY_COMPARE(transfer.received(), 5 * chunk);
        QCOMPARE(done.size(), 0);
        QCOMPARE(reply, firstReply);
        now += 100;
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(transfer.received(), body.size());
        QVERIFY2(transfer.error().isEmpty(), qPrintable(transfer.error()));
        QVERIFY(cache.contains(clip.key));
    }

    void changingSpeedKeepsTheActiveReply()
    {
        QTemporaryDir directory;
        HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one"});
        server.modes["/one.mp4"] = "controlled";
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; }); queue.start();
        const auto job = queue.acquire({}, 1);
        QTRY_VERIFY(server.controlled);
        const auto socket = server.controlled;
        const auto first = media.size() / 2;
        QCOMPARE(socket->write(media.left(first)), first);
        QTRY_COMPARE(queue.job(job).value("received").toInteger(), first);
        QVERIFY(config.update(config.document().revision, {{"acquisition", QJsonObject{{"downloadSpeedLimit", 0}}}}).ok());
        QVERIFY(socket && socket->state() == QAbstractSocket::ConnectedState);
        QCOMPARE(socket->write(media.mid(first)), media.size() - first);
        socket->disconnectFromHost();
        QTRY_VERIFY(ended(queue, job));
        QCOMPARE(queue.job(job).value("state"), "succeeded");
        QCOMPARE(queue.job(job).value("received").toInteger(), media.size());
        QCOMPARE(std::count_if(server.requests.cbegin(), server.requests.cend(), [](const auto &request) {
            return request.startsWith("GET /one.mp4 ");
        }), 1);
    }

    void progressPublicationCadence()
    {
        ProgressPublication publication;
        QCOMPARE(publication.stage("job", 100), 200);
        QCOMPARE(publication.stage("job", 199), 101);
        QVERIFY(publication.takeDue(299).isEmpty());
        QCOMPARE(publication.takeDue(300), "job");
        QVERIFY(publication.takeDue(300).isEmpty());
        QCOMPARE(publication.stage("job", 301), 200);
        publication.supersede("other");
        QCOMPARE(publication.stage("job", 400), 101);
        publication.supersede("job"); // Publish terminal state immediately instead.
        QVERIFY(publication.takeDue(501).isEmpty());
        QCOMPARE(publication.stage("next", 502), 200);
        QCOMPARE(publication.takeDue(702), "next");
    }

    void appendBatchEnforcesExactCap()
    {
        QTemporaryDir root;
        CacheStore cache(root.path() + "/cache");
        cache.configure(1000000, 0);
        const int fd = cache.openPartial(contentDigest("batch"));
        QVERIFY(fd >= 0);
        const auto close = qScopeGuard([&] { cache.closePartial(fd); });
        const auto before = cache.usage();
        cache.configure(before.bytes + 10, 0);
        QVERIFY(cache.reserve(4));
        diskFixtureRoot = cache.path(); diskFixtureBytes = 1000000; diskFixtureChecks = 0;
        const auto stop = qScopeGuard([] { diskFixtureRoot.clear(); });
        QVERIFY(cache.append(fd, "abcd"));
        QVERIFY(cache.append(fd, "efghi"));
        QVERIFY(!cache.append(fd, "jk"));
        QCOMPARE(cache.usage().bytes, before.bytes + 9);
        QCOMPARE(cache.usage().partial, before.partial + 9);
        QCOMPARE(cache.usage().reserved, 0);
        QVERIFY(cache.append(fd, "j"));
        QVERIFY(!cache.append(fd, "k"));
        QCOMPARE(cache.usage().bytes, before.bytes + 10);
        QCOMPARE(diskFixtureChecks, 1);
    }

    void queueCancelBetweenTransfers()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one", "two"});
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; }); queue.start();
        const auto id = queue.acquire();
        bool queuedCancel = false;
        QStringList unexpectedErrors;
        connect(&queue, &TransferQueue::changed, &queue, [&] {
            if (queue.deferReason() == "StorageError") unexpectedErrors.append(queue.status());
        });
        connect(&queue, &TransferQueue::jobChanged, &queue, [&](const QString &changed) {
            if (changed != id || queuedCancel || cache.entries().size() != 1) return;
            queuedCancel = true;
            // Posted before the next-transfer continuation, but after the
            // completed transfer's durable progress notification.
            QTimer::singleShot(0, &queue, [&] { QVERIFY(queue.cancel(id)); });
        });
        QTRY_VERIFY_WITH_TIMEOUT(ended(queue, id), 20000);
        QCOMPARE(queue.job(id).value("state"), "cancelled");
        QTest::qWait(200);
        QCOMPARE(cache.entries().size(), 1);
        int gets = 0;
        for (const auto &request : server.requests)
            if (request.startsWith("GET ") && request.split(' ').value(1).endsWith(".mp4")) ++gets;
        QCOMPARE(gets, 1);
        QVERIFY(unexpectedErrors.isEmpty());
    }
    void queueStorageFaultRecovery()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one", "two"});
        const auto paths = queueConfig(directory.path(), {source(server)}, true);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        QVERIFY(config.update(config.document().revision, {{"acquisition", QJsonObject{{"checkIntervalSeconds", 1}}}}).ok());
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        bool armed = false, failed = false;
        // Fail the public-pointer directory sync after a durable committed index.
        SyncFault fault([&](int fd) {
            const auto path = QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd));
            struct stat st{};
            if (armed && !failed && path == paths.cache && !fstat(fd, &st) && S_ISDIR(st.st_mode)
                && cache.metadata("committed.json").value("index").toObject().value("entries").toArray().size() == 1) {
                failed = true; return true;
            }
            return false;
        });
        armed = true;
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; });
        QSignalSpy added(&queue, &TransferQueue::jobAdded); queue.start();
        QTRY_VERIFY_WITH_TIMEOUT(failed, 10000);
        QVERIFY(!added.isEmpty());
        const auto firstJob = added.first().first().toString();
        QTRY_VERIFY_WITH_TIMEOUT(ended(queue, firstJob), 5000);
        QCOMPARE(queue.job(firstJob).value("ready").toInt(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(cache.entries().size(), 2, 15000);
        QVERIFY(cache.valid());
        ContentSnapshot snapshot(paths.cache); QVERIFY(snapshot.valid()); QCOMPARE(snapshot.entries().size(), 2);
    }
    void queueRemovedSourceIsNotFallback()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one"});
        server.bodies["/replacement.json"] = manifest({"two"});
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        QVERIFY(config.update(config.document().revision, {{"acquisition", QJsonObject{{"checkIntervalSeconds", 1}}}}).ok());
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; }); queue.start();
        const auto first = queue.acquire({}, 1); QTRY_VERIFY_WITH_TIMEOUT(ended(queue, first), 10000);
        QCOMPARE(cache.entries().size(), 1);
        const auto oldKey = cache.entries()[0].toObject().value("key").toString();
        auto replacement = SourceResolver::parse(source(server, "replacement"), server.url("/replacement.json"), server.bodies["/replacement.json"]).representations.first();
        replacement.bytes = media.size();
        quint64 low = cache.usage().bytes, high = low + 1000000;
        while (high - low > 1) {
            const auto middle = low + (high - low) / 2; cache.configure(middle, 0);
            if (cache.canAcquire(replacement)) high = middle; else low = middle;
        }
        auto reader = std::make_unique<ContentSnapshot>(paths.cache); QVERIFY(reader->valid());
        QVERIFY(config.update(config.document().revision, {{"sources", QJsonArray{source(server, "replacement")}},
            {"cache", QJsonObject{{"maxBytes", qint64(high - media.size() / 2)}}}}).ok());
        const auto pinned = queue.prune(false); QTRY_VERIFY_WITH_TIMEOUT(ended(queue, pinned), 10000);
        QVERIFY(cache.contains(oldKey));
        reader.reset();
        const auto next = queue.acquire({}, 1); QTRY_VERIFY_WITH_TIMEOUT(ended(queue, next), 10000);
        QCOMPARE(queue.job(next).value("state"), "succeeded"); QCOMPARE(cache.entries().size(), 1);
        QVERIFY(!cache.contains(oldKey));
        QCOMPARE(cache.entries()[0].toObject().value("sourceId"), "replacement");
    }
    void queuePruneFaultRearmsMaintenance()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one", "two"});
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        QVERIFY(config.update(config.document().revision, {{"acquisition", QJsonObject{{"checkIntervalSeconds", 1}}}}).ok());
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; }); queue.start();
        const auto job = queue.acquire(); QTRY_VERIFY_WITH_TIMEOUT(ended(queue, job), 10000);
        QCOMPARE(cache.entries().size(), 2);
        bool failed = false;
        {
            SyncFault fault([&](int fd) {
                struct stat st{};
                if (!failed && !fstat(fd, &st) && S_ISDIR(st.st_mode)
                    && QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd)) == paths.cache + "/objects") {
                    failed = true; return true;
                }
                return false;
            });
            QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 0}}}}).ok());
            QTRY_VERIFY(failed);
            QCOMPARE(queue.deferReason(), "StorageError");
        }
        QTRY_VERIFY_WITH_TIMEOUT(cache.valid(), 5000);
        QCOMPARE(cache.entries().size(), 1);
        ContentSnapshot snapshot(paths.cache); QVERIFY(snapshot.valid()); QCOMPARE(snapshot.entries().size(), 1);
    }
    void queueOversizedTransitionTerminatesDurably()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = QJsonDocument(QJsonObject{{"assets", QJsonArray{QJsonObject{
            {"id", QString(1024, 'x')}, {"url-1080-H264", "clip.mp4"},
            {"sizes", QJsonObject{{"url-1080-H264", media.size()}}}}}}}).toJson(QJsonDocument::Compact);
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 100000000}}}}).ok());
        QString id;
        {
            PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
            QVERIFY(state.saveJob(contentDigest("padding"), {{"finishedAt", 100000},
                {"padding", QString(PlannerState::maximumBytes - 1200, 'x')}}));
            TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; }); queue.start();
            id = queue.acquire({}, 1); QVERIFY(!id.isEmpty());
            QTRY_VERIFY_WITH_TIMEOUT(ended(queue, id), 15000);
            QCOMPARE(queue.job(id).value("state"), "failed");
            QCOMPARE(queue.job(id).value("errorCode"), "StorageError");
            QVERIFY(cache.entries().isEmpty());
            for (const auto &request : server.requests) QVERIFY(!request.startsWith("GET /clip.mp4 "));
        }
        PlannerState reopened(paths.state, [] { return 100000; }, [] { return 0; });
        QVERIFY(reopened.valid());
        QCOMPARE(reopened.jobs().value(id).toObject().value("state"), "failed");
        QCOMPARE(reopened.jobs().value(id).toObject().value("errorCode"), "StorageError");
    }
    void queueMissingDurableRecordStopsCapacityRetry()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.modes["/fixture.json"] = "hold-all";
        auto paths = queueConfig(directory.path(), {source(server)});
        const auto oldConfig = paths.config;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("AERIAL_LOCK_SHELL", QStringLiteral(AERIAL_TEST_SOURCE));
        for (const auto &key : {"XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME", "XDG_RUNTIME_DIR"})
            environment.insert(key, directory.path() + "/" + key);
        paths = {QStringLiteral(AERIAL_TEST_SOURCE), environment.value("XDG_CONFIG_HOME") + "/aerial-lock/config.json",
            environment.value("XDG_CACHE_HOME") + "/aerial-lock/managed-v1", environment.value("XDG_STATE_HOME") + "/aerial-lock",
            environment.value("XDG_RUNTIME_DIR") + "/aerial-lock"};
        QVERIFY(QDir().mkpath(QFileInfo(paths.config).absolutePath())); QVERIFY(QFile::rename(oldConfig, paths.config));
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        const qint64 now = 1000000;
        PlannerState state(paths.state, [=] { return now; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [=] { return now; }); queue.start();
        auto bus = QDBusConnection::sessionBus();
        CompanionService service(config, bus); service.bind(&state, &cache, &queue, nullptr); QVERIFY(service.start());
        const auto cleanup = qScopeGuard([&] { bus.unregisterService("org.aeriallock.Aerial1"); bus.unregisterObject("/org/aeriallock/Aerial1", QDBusConnection::UnregisterTree); });
        QString id;
        connect(&queue, &TransferQueue::jobAdded, this, [&](const QString &accepted) { id = accepted; });
        QProcess waiter; waiter.setProcessEnvironment(environment);
        waiter.start(QStringLiteral(AERIAL_TEST_SOURCE) + "/cli/aerialctl", {"fetch", "--wait", "--json"});
        QVERIFY(waiter.waitForStarted(5000)); QTRY_VERIFY(!id.isEmpty());
        QTRY_COMPARE(server.requests.size(), 1);
        const auto jobPath = "/org/aeriallock/Aerial1/jobs/j" + id;
        QVERIFY(bus.objectRegisteredAt(jobPath));
        // Simulate loss of this accepted record through the state's real
        // receipt-expiry boundary, without reaching into queue internals.
        QVERIFY(state.saveJob(id, {{"finishedAt", 1}}));
        const auto paddingKey = contentDigest("padding");
        QJsonObject padding{{"finishedAt", now}, {"padding", ""}};
        QVERIFY(state.saveJob(paddingKey, padding));
        QVERIFY(!state.jobs().contains(id));
        QFile stored(paths.state + "/planner-v1.json"); QVERIFY(stored.open(QIODevice::ReadOnly));
        const auto size = stored.size(); stored.close();
        padding["padding"] = QString(PlannerState::maximumBytes - size, 'x');
        QVERIFY(state.saveJob(paddingKey, padding));
        QVERIFY(queue.cancel(id));
        QCOMPARE(queue.status(), "error"); QCOMPARE(queue.deferReason(), "StorageError");
        QVERIFY(!queue.jobs().contains(id));
        QVERIFY(!bus.objectRegisteredAt(jobPath));
        QTRY_COMPARE_WITH_TIMEOUT(waiter.state(), QProcess::NotRunning, 5000);
        QCOMPARE(waiter.exitStatus(), QProcess::NormalExit); QCOMPARE(waiter.exitCode(), 1);
        QTest::qWait(50);
        QCOMPARE(server.requests.size(), 1);
    }
    void policySampleFailurePreservesObservation()
    {
        PolicyPeer peer;
        PolicyMonitor monitor(QDBusConnection::sessionBus()); monitor.start();
        QTRY_VERIFY(monitor.ready());
        peer.hold = peer.manager;
        peer.update(peer.manager, {{"Metered", uint(1)}});
        QTRY_COMPARE(monitor.observations().value("metering"), "metered");
        QTRY_VERIFY_WITH_TIMEOUT(!peer.held.isEmpty(), 5000);
        QVERIFY(monitor.ready());
        QSignalSpy sampled(&monitor, &PolicyMonitor::changed);
        QVERIFY(sampled.wait(3000)); // Observe the real GetAll timeout completion.
        QCOMPARE(monitor.observations().value("metering"), "metered");
        QCOMPARE(monitor.observations().value("connectionType"), "ethernet");
        const auto before = peer.calls.size();
        peer.hold.clear();
        QTRY_VERIFY_WITH_TIMEOUT(peer.calls.size() > before, 5000);
        QTRY_VERIFY(monitor.ready());
        QCOMPARE(monitor.observations().value("metering"), "metered");
    }
    void policyUnavailableBusIsUnknown()
    {
        QTemporaryDir directory;
        const auto bus = QDBusConnection::connectToBus("unix:path=" + directory.path() + "/absent", "absent-policy-bus");
        QVERIFY(!bus.isConnected());
        PolicyMonitor monitor(bus); monitor.start();
        QTRY_VERIFY_WITH_TIMEOUT(monitor.ready(), 3000);
        QCOMPARE(monitor.observations().value("network"), "unknown");
        QCOMPARE(monitor.observations().value("metering"), "unknown");
        QCOMPARE(monitor.observations().value("power"), "unknown");
        QDBusConnection::disconnectFromBus("absent-policy-bus");
    }
    void policySecondaryDefaultRouteAndInvalidation()
    {
        PolicyPeer peer;
        const auto secondDevice = peer.manager + "/Devices/2";
        peer.data[peer.vpn] = {{"Type", "802-11-wireless"}, {"Default6", true}, {"State", uint(2)},
            {"Devices", QVariant::fromValue(QList<QDBusObjectPath>{QDBusObjectPath(secondDevice)})}};
        peer.data[secondDevice] = {{"Metered", uint(1)}};
        peer.data[peer.manager]["ActiveConnections"] = QVariant::fromValue(QList<QDBusObjectPath>{QDBusObjectPath(peer.primary), QDBusObjectPath(peer.vpn)});
        PolicyMonitor monitor(QDBusConnection::sessionBus()); monitor.start();
        QTRY_VERIFY(monitor.ready());
        QTemporaryDir directory; HttpFixture server;
        ConfigRepository config(queueConfig(directory.path(), {source(server)}, true));
        QCOMPARE(monitor.deferReason(config.document().effective), "Metered");
        peer.hold = secondDevice;
        peer.update(secondDevice, {}, {"Metered"});
        QTRY_VERIFY(!peer.held.isEmpty());
        QVERIFY(!monitor.ready() || monitor.observations().value("metering") == "metered");
        QVERIFY(!monitor.deferReason(config.document().effective).isEmpty());
        peer.data[secondDevice]["Metered"] = uint(2); peer.hold.clear();
        peer.bus.send(peer.held.takeFirst().createReply(QVariantList{peer.data[secondDevice]}));
        QTRY_VERIFY(monitor.ready());
        QTRY_COMPARE(monitor.observations().value("metering"), "unmetered");
        QTRY_VERIFY(monitor.deferReason(config.document().effective).isEmpty());
        QVERIFY(config.update(config.document().revision, {{"acquisition", QJsonObject{{"automatic", QJsonObject{
            {"connectionTypes", QJsonObject{{"wifi", false}}}}}}}}).ok());
        QCOMPARE(monitor.deferReason(config.document().effective), "ConnectionTypeDisallowed");
        peer.update(peer.vpn, {{"Default6", false}});
        QTRY_VERIFY(monitor.deferReason(config.document().effective).isEmpty());
    }
    void queuePolicyPauseManualBypassAndRestart()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"clip"}); server.modes["/clip.mp4"] = "hold";
        const auto paths = queueConfig(directory.path(), {source(server)}, true);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        qint64 now = 100000;
        auto state = std::make_unique<PlannerState>(paths.state, [&now] { return now; }, [] { return 0; });
        auto queue = std::make_unique<TransferQueue>(config, cache, *state, network, probe, QByteArray{}, [&now] { return now; });
        queue->start(); QTRY_COMPARE(queue->status(), "downloading");
        queue->setPolicyReason("Metered");
        QTRY_COMPARE(queue->status(), "deferred"); QVERIFY(cache.entries().isEmpty());
        const auto manual = queue->acquire({}, 1); QTRY_COMPARE(queue->status(), "downloading");
        QVERIFY(!ended(*queue, manual));
        queue.reset(); state.reset(); // Accepted work survives its process owner.
        server.modes.remove("/clip.mp4");
        state = std::make_unique<PlannerState>(paths.state, [&now] { return now; }, [] { return 0; });
        queue = std::make_unique<TransferQueue>(config, cache, *state, network, probe, QByteArray{}, [&now] { return now; });
        queue->setPolicyReason("Metered"); queue->start();
        QTRY_VERIFY_WITH_TIMEOUT(ended(*queue, manual), 20000);
        QCOMPARE(queue->job(manual).value("state").toString(), "succeeded"); QCOMPARE(cache.entries().size(), 1);
    }
    void policyQueue_data()
    {
        QTest::addColumn<QString>("kind");
        for (const auto *kind : {"ethernet", "wifi", "cellular", "bluetooth", "vpn", "other", "unknown",
                 "ac", "battery", "power-unknown", "metered", "offline", "enabled", "resolution"})
            QTest::newRow(kind) << QString::fromLatin1(kind);
    }
    void serviceCliPolicy_data() { policyQueue_data(); }
    void serviceCliRestart_data()
    {
        QTest::addColumn<bool>("differentProfile");
        QTest::newRow("same-profile") << false;
        QTest::newRow("different-profile") << true;
    }
    void serviceCliRestart()
    {
        QFETCH(bool, differentProfile);
        PolicyPeer peer; QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"clip"});
        server.modes["/clip.mp4"] = "hold-partial";
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("AERIAL_LOCK_SHELL", QStringLiteral(AERIAL_TEST_SOURCE));
        environment.insert("DBUS_SYSTEM_BUS_ADDRESS", qEnvironmentVariable("DBUS_SESSION_BUS_ADDRESS"));
        for (const auto *key : {"XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME", "XDG_RUNTIME_DIR"})
            environment.insert(key, directory.path() + '/' + key);
        OwnedDirectory config(environment.value("XDG_CONFIG_HOME") + "/aerial-lock", true);
        QVERIFY(config.replace("config.json", QJsonDocument(QJsonObject{{"sources", QJsonArray{source(server)}},
            {"acquisition", QJsonObject{{"automatic", QJsonObject{{"enabled", false}}}}}}).toJson()));
        QProcess process, caller;
        process.setProcessEnvironment(environment); caller.setProcessEnvironment(environment);
        struct Retire {
            QProcess &process;
            ~Retire() {
                if (process.state() == QProcess::NotRunning) return;
                ::kill(pid_t(process.processId()), SIGCONT);
                process.terminate(); if (!process.waitForFinished(5000)) { process.kill(); process.waitForFinished(5000); }
            }
        } retireOwner{process}, retireCaller{caller};
        const auto binary = QStringLiteral(AERIAL_TEST_SOURCE) + "/companion/aerial";
        process.start(binary, {}); QVERIFY(process.waitForStarted(5000));
        auto bus = QDBusConnection::sessionBus();
        QTRY_VERIFY(bus.interface()->isServiceRegistered("org.aeriallock.Aerial1").value());
        const auto oldOwner = bus.interface()->serviceOwner("org.aeriallock.Aerial1").value();
        caller.start(QStringLiteral(AERIAL_TEST_SOURCE) + "/cli/aerialctl", {"fetch", "--limit", "1", "--wait", "--json"});
        QVERIFY(caller.waitForStarted(5000));
        const auto cache = environment.value("XDG_CACHE_HOME") + "/aerial-lock/managed-v1";
        QTRY_VERIFY_WITH_TIMEOUT(!QDir(cache + "/partials").entryList({"*.part"}, QDir::Files).isEmpty(), 10000);
        // Freeze only the CLI observer, not accepted service work. Replace the
        // real owner while it sleeps, then require a durable-result resnapshot.
        QCOMPARE(::kill(pid_t(caller.processId()), SIGSTOP), 0);
        process.terminate(); QVERIFY(process.waitForFinished(5000));
        QTRY_VERIFY(!bus.interface()->isServiceRegistered("org.aeriallock.Aerial1").value());
        server.modes.remove("/clip.mp4");
        if (differentProfile) {
            const auto bundle = directory.path() + "/different-bundle";
            QVERIFY(QDir().mkpath(bundle + "/Config"));
            for (const auto *file : {"defaults.json", "settings-schema.json"})
                QVERIFY(QFile::copy(QStringLiteral(AERIAL_TEST_SOURCE) + "/Config/" + file, bundle + "/Config/" + file));
            auto changed = environment; changed.insert("AERIAL_LOCK_SHELL", bundle);
            process.setProcessEnvironment(changed);
        }
        process.start(binary, {}); QVERIFY(process.waitForStarted(5000));
        QTRY_VERIFY(bus.interface()->isServiceRegistered("org.aeriallock.Aerial1").value());
        QVERIFY(bus.interface()->serviceOwner("org.aeriallock.Aerial1").value() != oldOwner);
        QTRY_COMPARE_WITH_TIMEOUT(ContentSnapshot(cache).entries().size(), 1, 20000);
        QCOMPARE(::kill(pid_t(caller.processId()), SIGCONT), 0);
        QTRY_COMPARE_WITH_TIMEOUT(caller.state(), QProcess::NotRunning, 10000);
        const auto error = caller.readAllStandardError();
        QVERIFY2(caller.exitCode() == (differentProfile ? 1 : 0), error.constData());
        if (differentProfile) { QVERIFY(error.contains("ProfileMismatch")); return; }
        const auto result = QJsonDocument::fromJson(caller.readAllStandardOutput()).object();
        QCOMPARE(result.value("State").toString(), "succeeded");
        QCOMPARE(result.value("ReadyClips").toInt(), 1);
    }
    void serviceCliTransactions()
    {
        PolicyPeer peer; QTemporaryDir directory; HttpFixture server; server.media = media;
        // Manifest order and preferred quality differ from the automatic ceiling.
        server.bodies["/fixture.json"] = QJsonDocument(QJsonObject{{"assets", QJsonArray{
            QJsonObject{{"id", "one"}, {"url-1080-H264", "one1080.mp4"}, {"url-4K-SDR", "one2160.mp4"}},
            QJsonObject{{"id", "two"}, {"url-1080-H264", "two.mp4"}}}}}).toJson();
        auto selectedSource = source(server); selectedSource["maxResolution"] = 1080;
        // Token-bearing settings may be inspected explicitly, never in status.
        selectedSource["source"] = server.url("/fixture.json?token=private-token").toString();
        server.bodies["/fixture.json?token=private-token"] = server.bodies["/fixture.json"];
        server.bodies["/two.mp4"] = media + QByteArray(5000, '\0');
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("AERIAL_LOCK_SHELL", QStringLiteral(AERIAL_TEST_SOURCE));
        environment.insert("DBUS_SYSTEM_BUS_ADDRESS", qEnvironmentVariable("DBUS_SESSION_BUS_ADDRESS"));
        for (const auto *key : {"XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME", "XDG_RUNTIME_DIR"}) environment.insert(key, directory.path() + '/' + key);
        OwnedDirectory config(environment.value("XDG_CONFIG_HOME") + "/aerial-lock", true);
        QVERIFY(config.replace("config.json", QJsonDocument(QJsonObject{{"sources", QJsonArray{selectedSource}},
            {"cache", QJsonObject{{"maxBytes", 1000000}}}, {"acquisition", QJsonObject{{"automatic", QJsonObject{{"enabled", false}}}}}}).toJson()));
        QProcess process; process.setProcessEnvironment(environment);
        process.start(QStringLiteral(AERIAL_TEST_SOURCE) + "/companion/aerial", {}); QVERIFY(process.waitForStarted(5000));
        struct Retire { QProcess &p; ~Retire() { if (p.state() != QProcess::NotRunning) { p.terminate(); if (!p.waitForFinished(5000)) { p.kill(); p.waitForFinished(5000); } } } } retire{process};
        auto bus = QDBusConnection::sessionBus();
        QTRY_VERIFY(bus.interface()->isServiceRegistered("org.aeriallock.Aerial1").value());
        auto result = cli(environment, {"config", "show", "--json"}); QCOMPARE(result.code, 0); QVERIFY(result.out.contains("private-token"));
        result = cli(environment, {"status", "--json"}); QCOMPARE(result.code, 0); QVERIFY(!result.out.contains("private-token"));
        const auto presentation = QJsonDocument::fromJson(result.out).object();
        QVERIFY(presentation.value("SettingsDiagnostics").isArray()); QVERIFY(presentation.value("DefaultSources").isArray());
        QCOMPARE(presentation.value("DefaultSources").toArray().size(), 1); QVERIFY(presentation.contains("LastCheck"));
        QCOMPARE(cli(environment, {"config", "set", "cache.maxBytes", "-1"}).code, 1);
        const auto getConfig = [&](bool effective) {
            QStringList args{"config", "show", "--json"};
            if (effective) args.append("--effective");
            return QJsonDocument::fromJson(cli(environment, args).out).object();
        };
        const QString spaces = QStringLiteral("ignoreLeadingSpaces");
        QCOMPARE(getConfig(true).value(spaces), QJsonValue(false));
        QVERIFY(!getConfig(false).contains(spaces));
        const QString speed = "downloadSpeedLimit", speedPath = "acquisition." + speed;
        QCOMPARE(getConfig(true).value("acquisition").toObject().value(speed), QJsonValue(5));
        QCOMPARE(cli(environment, {"config", "set", speedPath, "0"}).code, 0);
        QCOMPARE(getConfig(false).value("acquisition").toObject().value(speed), QJsonValue(0));
        QCOMPARE(getConfig(true).value("acquisition").toObject().value(speed), QJsonValue(0));
        QCOMPARE(cli(environment, {"config", "set", speedPath, "-1"}).code, 1);
        QCOMPARE(cli(environment, {"config", "set", speedPath, "0.5"}).code, 1);
        QCOMPARE(cli(environment, {"config", "reset", speedPath}).code, 0);
        QVERIFY(!getConfig(false).value("acquisition").toObject().contains(speed));
        QCOMPARE(getConfig(true).value("acquisition").toObject().value(speed), QJsonValue(5));
        QCOMPARE(cli(environment, {"config", "set", spaces, "true"}).code, 0);
        QCOMPARE(getConfig(false).value(spaces), QJsonValue(true));
        QCOMPARE(getConfig(true).value(spaces), QJsonValue(true));
        QCOMPARE(cli(environment, {"config", "set", spaces, "\"false\""}).code, 1);
        QCOMPARE(getConfig(true).value(spaces), QJsonValue(true));
        QCOMPARE(cli(environment, {"config", "reset", spaces}).code, 0);
        QCOMPARE(getConfig(true).value(spaces), QJsonValue(false));
        QVERIFY(!getConfig(false).contains(spaces));
        QCOMPARE(cli(environment, {"config", "set", "language", "\"fr\""}).code, 0);
        QCOMPARE(cli(environment, {"config", "reset", "language"}).code, 0);
        result = cli(environment, {"config", "show", "--json"}); QVERIFY(!QJsonDocument::fromJson(result.out).object().contains("language"));
        auto mismatch = environment; mismatch.insert("XDG_STATE_HOME", directory.path() + "/different-state");
        QCOMPARE(cli(mismatch, {"config", "set", "language", "\"de\""}).code, 1);
        QCOMPARE(cli(environment, {"fetch", "--limit", "-1"}).code, 2);
        QCOMPARE(cli(environment, {"config", "set", "cache.maxBytes", "not-json"}).code, 2);

        // Kill a waiting client while the service owns a resumable partial.
        server.modes["/one1080.mp4"] = "hold-partial";
        QProcess caller; caller.setProcessEnvironment(environment);
        caller.start(QStringLiteral(AERIAL_TEST_SOURCE) + "/cli/aerialctl", {"fetch", "--limit", "1", "--wait"});
        QVERIFY(caller.waitForStarted(5000));
        const auto cache = environment.value("XDG_CACHE_HOME") + "/aerial-lock/managed-v1";
        QTRY_VERIFY_WITH_TIMEOUT(!QDir(cache + "/partials").entryList({"*.part"}, QDir::Files).isEmpty(), 10000);
        QTest::qWait(50); caller.terminate(); QVERIFY(caller.waitForFinished(5000));
        result = cli(environment, {"jobs", "--json"}); QCOMPARE(result.code, 0);
        QString active;
        for (const auto &row : QJsonDocument::fromJson(result.out).array())
            if (row.toObject().value("State") == "downloading") active = row.toObject().value("path").toString();
        QVERIFY(!active.isEmpty()); QCOMPARE(process.state(), QProcess::Running);
        QCOMPARE(cli(environment, {"cancel", active}).code, 0);
        result = cli(environment, {"jobs", "--json"}); QVERIFY(result.out.contains("cancelled"));
        const auto partials = QDir(cache + "/partials").entryList({"*.part"}, QDir::Files); QVERIFY(!partials.isEmpty());
        QFile partial(cache + "/partials/" + partials.first()); QVERIFY(partial.open(QIODevice::ReadOnly)); QCOMPARE(partial.readAll(), media.left(media.size() / 2)); partial.close();
        server.modes.remove("/one1080.mp4");
        result = cli(environment, {"content", "fetch", "--limit", "1", "--wait", "--json"}); QCOMPARE(result.code, 0);
        QVERIFY(!result.out.contains("private-token")); QCOMPARE(ContentSnapshot(cache).entries().size(), 1);
        const auto receipt = QJsonDocument::fromJson(result.out).object().value("Details").toObject();
        QCOMPARE(receipt.value("downloaded").toInt(), 1); QCOMPARE(receipt.value("assetTitle"), "one"); QCOMPARE(receipt.value("sourceName"), "fixture");
        const auto jsonClips = cli(environment, {"content", "clips", "--json"});
        QCOMPARE(jsonClips.code, 0);
        result = cli(environment, {"content", "clips"});
        QCOMPARE(result.code, 0);
        const auto clips = QJsonDocument::fromJson(result.out).array();
        QCOMPARE(clips.size(), 1);
        QCOMPARE(QJsonDocument::fromJson(jsonClips.out).array(), clips);
        QCOMPARE(clips.first().toObject().value("daylight").toString(), "unknown");
        for (const auto &request : server.requests) QVERIFY(!request.startsWith("GET /one2160.mp4"));
        // Remove the explicit source band: manual fetch bypasses automatic1080.
        selectedSource.remove("maxResolution");
        QCOMPARE(cli(environment, {"config", "set", "sources", QString::fromUtf8(QJsonDocument(QJsonArray{selectedSource}).toJson(QJsonDocument::Compact))}).code, 0);
        result = cli(environment, {"fetch", "--limit", "1", "--wait", "--json"}); QCOMPARE(result.code, 0);
        bool higher = false; for (const auto &request : server.requests) higher |= request.startsWith("GET /one2160.mp4"); QVERIFY(higher);
        result = cli(environment, {"content", "refresh", "fixture", "--json"}); QCOMPARE(result.code, 0); QVERIFY(result.out.contains("accepted"));
        result = cli(environment, {"cache", "prune", "--dry-run", "--json"}); QCOMPARE(result.code, 0);
        result = cli(environment, {"jobs", "--watch", "--json"}); QCOMPARE(result.code, 0); QVERIFY(result.out.contains("prune"));
        QVERIFY(result.out.contains("removedBytes")); // Nested a{sv} details survive JSON output.
        selectedSource["enabled"] = false;
        QCOMPARE(cli(environment, {"config", "set", "sources", QString::fromUtf8(QJsonDocument(QJsonArray{selectedSource}).toJson(QJsonDocument::Compact))}).code, 0);
        const auto requestsBeforeDisable = server.requests.size();
        QCOMPARE(cli(environment, {"fetch", "fixture", "--wait"}).code, 1);
        QCOMPARE(cli(environment, {"content", "refresh", "fixture"}).code, 0); // accepted, terminal failure is durable
        result = cli(environment, {"jobs", "--watch", "--json"}); QCOMPARE(result.code, 0); QVERIFY(result.out.contains("NoRemoteSources"));
        QCOMPARE(server.requests.size(), requestsBeforeDisable);
        result = cli(environment, {"status", "--json"}); QCOMPARE(QJsonDocument::fromJson(result.out).object().value("ReadyClips").toInt(), 0);
        QCOMPARE(cli(environment, {"config", "set", "sources", "[]"}).code, 0);
        QCOMPARE(cli(environment, {"fetch", "--wait"}).code, 1);
        result = cli(environment, {"status", "--json"}); QCOMPARE(QJsonDocument::fromJson(result.out).object().value("ReadyClips").toInt(), 0);
        QCOMPARE(cli(environment, {"config", "set", "cache.maxBytes", "0"}).code, 0);
        QCOMPARE(cli(environment, {"fetch", "--wait"}).code, 1);
        process.terminate(); QVERIFY(process.waitForFinished(5000));
        QTRY_VERIFY(!bus.interface()->isServiceRegistered("org.aeriallock.Aerial1").value());
        process.start(QStringLiteral(AERIAL_TEST_SOURCE) + "/companion/aerial", {}); QVERIFY(process.waitForStarted(5000));
        QTRY_VERIFY(bus.interface()->isServiceRegistered("org.aeriallock.Aerial1").value());
        result = cli(environment, {"status", "--json"}); QCOMPARE(result.code, 0);
        QVERIFY(QJsonDocument::fromJson(result.out).object().value("ManagedBytes").toInteger() > 0);
        QVERIFY(!process.readAllStandardError().contains("private-token"));
    }
    void serviceCliPolicy()
    {
        QFETCH(QString, kind);
        PolicyPeer peer;
        const QMap<QString, QString> types{{"ethernet", "802-3-ethernet"}, {"wifi", "802-11-wireless"},
            {"cellular", "gsm"}, {"bluetooth", "bluetooth"}, {"vpn", "vpn"}, {"other", "bridge"}, {"unknown", ""}};
        if (types.contains(kind)) peer.data[peer.primary]["Type"] = types.value(kind);
        if (kind == "battery") peer.data[peer.power]["OnBattery"] = true;
        if (kind == "power-unknown") peer.data[peer.power].clear();
        if (kind == "metered") {
            peer.data[peer.vpn] = {{"Type", "vpn"}, {"Vpn", true}, {"Default", true}, {"State", uint(2)}};
            peer.data[peer.manager]["ActiveConnections"] = QVariant::fromValue(QList<QDBusObjectPath>{QDBusObjectPath(peer.primary), QDBusObjectPath(peer.vpn)});
            peer.data[peer.device]["Metered"] = uint(1);
        }
        if (kind == "offline") peer.data[peer.manager]["State"] = uint(20);
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one", "two"});
        const auto sources = QJsonArray{source(server)};
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("AERIAL_LOCK_SHELL", QStringLiteral(AERIAL_TEST_SOURCE));
        environment.insert("DBUS_SYSTEM_BUS_ADDRESS", qEnvironmentVariable("DBUS_SESSION_BUS_ADDRESS"));
        for (const auto *key : {"XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME", "XDG_RUNTIME_DIR"})
            environment.insert(key, directory.path() + '/' + key);
        OwnedDirectory config(environment.value("XDG_CONFIG_HOME") + "/aerial-lock", true);
        QVERIFY(config.replace("config.json", QJsonDocument(QJsonObject{{"sources", sources},
            {"cache", QJsonObject{{"maxBytes", 1000000}}}, {"acquisition", QJsonObject{{"automatic", QJsonObject{{"enabled", false}}}}}}).toJson()));
        QProcess process; process.setProcessEnvironment(environment);
        const auto binary = QStringLiteral(AERIAL_TEST_SOURCE) + "/companion/aerial";
        process.start(binary, {}); QVERIFY(process.waitForStarted(5000));
        struct Retire { QProcess &process; ~Retire() { if (process.state() != QProcess::NotRunning) { process.terminate(); if (!process.waitForFinished(5000)) { process.kill(); process.waitForFinished(5000); } } } } retire{process};
        auto bus = QDBusConnection::sessionBus();
        QTRY_VERIFY(bus.interface()->isServiceRegistered("org.aeriallock.Aerial1").value());
        auto result = cli(environment, {"status", "--json"}); QCOMPARE(result.code, 0);
        QVERIFY2(result.error.isEmpty(), result.error.constData());
        const auto initial = QJsonDocument::fromJson(result.out).object();
        QCOMPARE(initial.value("Profile").toString().size(), 64);
        QString setting, value = "false", allowed = "true";
        if (types.contains(kind)) setting = "connectionTypes." + kind;
        else if (kind == "ac" || kind == "battery" || kind == "power-unknown") setting = "power." + (kind == "power-unknown" ? QString("unknown") : kind);
        else if (kind == "metered") setting = "allowMetered";
        else if (kind == "enabled") setting = "enabled";
        else if (kind == "resolution") { setting = "allowedResolutions"; value = "[]"; allowed = "[1080]"; }
        const auto set = [&](const QString &key, const QString &value) { return cli(environment, {"config", "set", "acquisition.automatic." + key, value}); };
        if (!setting.isEmpty()) QCOMPARE(set(setting, value).code, 0);
        if (kind != "enabled") QCOMPARE(set("enabled", "true").code, 0);
        QTest::qWait(100);
        QCOMPARE(cli(environment, {"content", "ensure"}).code, 3);
        QVERIFY(server.requests.isEmpty());
        // The manual CLI bypasses every automatic predicate, not hard bands or
        // integrity. Its terminal result is the actual decoded local object.
        result = cli(environment, {"fetch", "fixture", "--limit", "1", "--wait", "--json"});
        QCOMPARE(result.code, 0); QVERIFY2(result.error.isEmpty(), result.error.constData());
        const auto receipt = QJsonDocument::fromJson(result.out).object();
        QCOMPARE(receipt.value("ReadyClips").toInt(), 1); QCOMPARE(receipt.value("State").toString(), "succeeded");
        const auto cache = environment.value("XDG_CACHE_HOME") + "/aerial-lock/managed-v1";
        { ContentSnapshot snapshot(cache); QVERIFY(snapshot.valid()); QCOMPARE(snapshot.entries().size(), 1);
            const auto entry = snapshot.entries()[0].toObject();
            QVERIFY(entry.value("probe").toObject().value("initialFrameDecoded").toBool());
            QFile file(entry.value("path").toString()); QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), media); }
        if (kind == "offline") peer.update(peer.manager, {{"State", uint(70)}});
        else QCOMPARE(set(setting, allowed).code, 0);
        QTRY_COMPARE_WITH_TIMEOUT(ContentSnapshot(cache).entries().size(), 2, 20000);
        result = cli(environment, {"cache", "status", "--json"}); QCOMPARE(result.code, 0);
        const auto status = QJsonDocument::fromJson(result.out).object();
        QCOMPARE(status.value("ReadyClips").toInt(), 2); QVERIFY(status.value("ManagedBytes").toInteger() > media.size() * 2);
        // A new service exports terminal objects from the durable job store.
        process.terminate(); QVERIFY(process.waitForFinished(5000));
        QTRY_VERIFY(!bus.interface()->isServiceRegistered("org.aeriallock.Aerial1").value());
        process.start(binary, {}); QVERIFY(process.waitForStarted(5000));
        QTRY_VERIFY(bus.interface()->isServiceRegistered("org.aeriallock.Aerial1").value());
        result = cli(environment, {"jobs", "--json"}); QCOMPARE(result.code, 0);
        bool retained = false;
        for (const auto &row : QJsonDocument::fromJson(result.out).array()) {
            const auto job = row.toObject();
            if (job.value("Kind") == "manual" && job.value("State") == "succeeded") retained = true;
        }
        QVERIFY(retained);
        for (const auto &call : peer.calls) QCOMPARE(call, "org.freedesktop.DBus.Properties.GetAll");
    }
    void policyQueue()
    {
        QFETCH(QString, kind);
        PolicyPeer peer;
        const QMap<QString, QString> types{{"ethernet", "802-3-ethernet"}, {"wifi", "802-11-wireless"},
            {"cellular", "gsm"}, {"bluetooth", "bluetooth"}, {"vpn", "vpn"}, {"other", "bridge"}, {"unknown", ""}};
        if (types.contains(kind)) peer.data[peer.primary]["Type"] = types.value(kind);
        if (kind == "battery") peer.data[peer.power]["OnBattery"] = true;
        if (kind == "power-unknown") peer.data[peer.power].clear();
        if (kind == "metered") {
            // NM's manager says unmetered, but the VPN's underlying device says
            // metered. Only a real graph read discovers that restriction.
            peer.data[peer.vpn] = {{"Type", "vpn"}, {"Vpn", true}, {"Default", true}, {"State", uint(2)}};
            peer.data[peer.manager]["ActiveConnections"] = QVariant::fromValue(QList<QDBusObjectPath>{QDBusObjectPath(peer.primary), QDBusObjectPath(peer.vpn)});
            peer.data[peer.device]["Metered"] = uint(1);
        }
        if (kind == "offline") peer.data[peer.manager]["State"] = uint(20);
        PolicyMonitor monitor(QDBusConnection::sessionBus()); monitor.start();
        QTRY_VERIFY(monitor.ready());
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one", "two"});
        const auto paths = queueConfig(directory.path(), {source(server)}, true);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        QJsonObject disallowed, allowed;
        if (types.contains(kind)) {
            disallowed = {{"connectionTypes", QJsonObject{{kind, false}}}};
            allowed = {{"connectionTypes", QJsonObject{{kind, true}}}};
        } else if (kind == "ac" || kind == "battery" || kind == "power-unknown") {
            const auto key = kind == "power-unknown" ? QString("unknown") : kind;
            disallowed = {{"power", QJsonObject{{key, false}}}}; allowed = {{"power", QJsonObject{{key, true}}}};
        } else if (kind == "metered") allowed = {{"allowMetered", true}};
        else if (kind == "enabled") { disallowed = {{"enabled", false}}; allowed = {{"enabled", true}}; }
        else if (kind == "resolution") { disallowed = {{"allowedResolutions", QJsonArray{}}}; allowed = {{"allowedResolutions", QJsonArray{1080}}}; }
        const auto patch = [&](const QJsonObject &automatic) {
            return config.update(config.document().revision, {{"acquisition", QJsonObject{{"automatic", automatic}}}}).ok();
        };
        QVERIFY(patch(disallowed));
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; });
        const auto update = [&] { queue.setPolicyReason(monitor.deferReason(config.document().effective)); };
        connect(&monitor, &PolicyMonitor::changed, &queue, update);
        connect(&config, &ConfigRepository::changed, &queue, update);
        update(); queue.start();
        QTRY_VERIFY(queue.status() == "deferred" || queue.status() == "paused");
        QVERIFY(server.requests.isEmpty());
        const auto manual = queue.acquire({}, 1);
        QTRY_VERIFY_WITH_TIMEOUT(ended(queue, manual), 20000);
        QCOMPARE(queue.job(manual).value("state").toString(), "succeeded");
        QCOMPARE(cache.entries().size(), 1);
        // Config changes and observer changes must trigger the same production
        // planner. Resume fills the second clip, not just a reported status.
        if (kind == "offline") peer.update(peer.manager, {{"State", uint(70)}});
        else QVERIFY(patch(allowed));
        QTRY_COMPARE_WITH_TIMEOUT(cache.entries().size(), 2, 20000);
        for (const auto &call : peer.calls) QCOMPARE(call, "org.freedesktop.DBus.Properties.GetAll");
    }
    void policySnapshotsAndOwnerReplacement()
    {
        PolicyPeer peer;
        peer.hold = peer.manager;
        PolicyMonitor monitor(QDBusConnection::sessionBus()); monitor.start();
        QTRY_COMPARE(peer.held.size(), 1); QVERIFY(!monitor.ready());
        const auto old = peer.data[peer.manager];
        peer.update(peer.manager, {{"Metered", uint(1)}});
        QTRY_COMPARE(monitor.observations().value("metering"), "metered");
        peer.hold.clear();
        peer.bus.send(peer.held.takeFirst().createReply(QVariantList{old}));
        QTRY_VERIFY(monitor.ready());
        QCOMPARE(monitor.observations().value("metering").toString(), "metered");
        peer.update(peer.power, {{"OnBattery", true}});
        QTRY_COMPARE(monitor.observations().value("power").toString(), "battery");
        peer.update(peer.power, {}, {"OnBattery"});
        QTRY_COMPARE(monitor.observations().value("power").toString(), "unknown");
        QVERIFY(peer.bus.unregisterService(peer.nm));
        QTRY_COMPARE(monitor.observations().value("network").toString(), "unknown");
        QCOMPARE(monitor.observations().value("metering").toString(), "unknown");
        peer.data[peer.manager]["State"] = uint(20);
        QVERIFY(peer.bus.registerService(peer.nm));
        QTRY_COMPARE(monitor.observations().value("network").toString(), "offline");
        QTRY_VERIFY(monitor.ready());
        peer.update(peer.manager, {{"Connectivity", uint(2)}, {"State", uint(70)}});
        QTRY_COMPARE(monitor.observations().value("network").toString(), "offline");
    }
    void policyTransferPauseAndResume()
    {
        PolicyPeer peer; PolicyMonitor monitor(QDBusConnection::sessionBus()); monitor.start();
        QTRY_VERIFY(monitor.ready());
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"clip"}); server.modes["/clip.mp4"] = "hold-partial";
        const auto paths = queueConfig(directory.path(), {source(server)}, true);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; });
        connect(&monitor, &PolicyMonitor::changed, &queue, [&] { queue.setPolicyReason(monitor.deferReason(config.document().effective)); });
        queue.setPolicyReason(monitor.deferReason(config.document().effective)); queue.start();
        QTRY_COMPARE(queue.status(), "downloading");
        const auto parsed = SourceResolver::parse(source(server), server.url("/fixture.json"), server.bodies["/fixture.json"]);
        QCOMPARE(parsed.representations.size(), 1);
        const auto key = parsed.representations[0].key;
        const auto received = [&] {
            struct stat file{};
            return OwnedDirectory(cache.path()).identity("partials/" + key + ".part", file) ? file.st_size : -1;
        };
        QTRY_COMPARE(received(), qint64(media.size() / 2));
        peer.update(peer.device, {{"Metered", uint(1)}});
        QTRY_COMPARE(queue.status(), "deferred");
        QCOMPARE(queue.deferReason(), "Metered"); QVERIFY(cache.entries().isEmpty());
        QCOMPARE(cache.metadata("partials/" + key + ".json").value("received").toInteger(), qint64(media.size() / 2));
        const auto requests = server.requests.size();
        QTest::qWait(50); QCOMPARE(server.requests.size(), requests);
        server.modes["/clip.mp4"] = "206";
        peer.update(peer.device, {{"Metered", uint(2)}});
        QTRY_COMPARE_WITH_TIMEOUT(cache.entries().size(), 1, 20000);
        QVERIFY(server.requests.last().contains("Range: bytes=" + QByteArray::number(media.size() / 2) + '-'));
        QCOMPARE(OwnedDirectory(cache.path()).read("objects/" + key + ".media", 1000000), media);
    }
    void queueRotationRecordsFetchedReplacement()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"old-one", "old-two"});
        server.bodies["/old-one.mp4"] = media + QByteArray(200000, 'x');
        server.bodies["/old-two.mp4"] = media + QByteArray(200000, 'x');
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); HttpTransport network;
        qint64 now = 100000;
        PlannerState state(paths.state, [&now] { return now; }, [] { return 0; });
        QString recorded;
        CacheStore cache(paths.cache, std::nullopt, [&](const QString &step) {
            if (step == "removed" && recorded.isEmpty()) recorded = state.rotation().value("replacement").toString();
        });
        TransferQueue queue(config, cache, state, network, probe, {}, [&now] { return now; }); queue.start();
        const auto seed = queue.acquire(); QTRY_VERIFY_WITH_TIMEOUT(ended(queue, seed), 10000);
        QCOMPARE(cache.entries().size(), 2);
        server.bodies["/large.mp4"] = media + QByteArray(600000, 'x');
        server.bodies["/small.mp4"] = media + QByteArray(40000, 'x');
        server.bodies["/fixture.json"] = QJsonDocument(QJsonObject{{"assets", QJsonArray{
            QJsonObject{{"id", "large"}, {"scene", "featured"}, {"url-1080-H264", "large.mp4"}},
            QJsonObject{{"id", "small"}, {"url-1080-H264", "small.mp4"}}}}}).toJson();
        const auto catalogue = SourceResolver::parse(source(server), server.url("/fixture.json"), server.bodies["/fixture.json"]).representations;
        QString smallKey;
        for (const auto &rep : catalogue) if (rep.assetId == "small") smallKey = rep.key;
        QVERIFY(!smallKey.isEmpty());
        const auto cap = cache.usage().bytes + 20000;
        queue.ensure({"featured"}); // The too-large candidate has higher topic priority.
        now += 7 * 86400;
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", qint64(cap)}}},
            {"acquisition", QJsonObject{{"automatic", QJsonObject{{"enabled", true}}}}}}).ok());
        QTRY_VERIFY_WITH_TIMEOUT(!recorded.isEmpty(), 10000);
        QCOMPARE(recorded, smallKey);
        QTRY_VERIFY_WITH_TIMEOUT(cache.contains(smallKey), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(state.rotation().isEmpty(), 10000);
        ContentSnapshot snapshot(paths.cache); QVERIFY(snapshot.valid()); QCOMPARE(snapshot.entries().size(), 2);
        const auto next = queue.acquire({}, 1); QTRY_VERIFY_WITH_TIMEOUT(ended(queue, next), 10000);
        QCOMPARE(queue.job(next).value("state"), "succeeded");
        for (const auto &request : server.requests) QVERIFY(!request.startsWith("GET /large.mp4 "));
    }
    void queueRotationExits_data()
    {
        QTest::addColumn<QString>("exit");
        for (const auto &exit : {"published", "partial", "metadata-fit", "no-fit", "permanent", "transient",
                 "cancelled", "cancelled-state-fault", "policy", "unconfigured", "protected", "restart"})
            QTest::newRow(exit) << QString(exit);
    }
    void queueRotationExits()
    {
        QFETCH(QString, exit);
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"old-one", "old-two"});
        server.bodies["/old-one.mp4"] = media + QByteArray(300000, 'x');
        server.bodies["/old-two.mp4"] = media + QByteArray(300000, 'x');
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); HttpTransport network;
        qint64 now = 100000;
        PlannerState state(paths.state, [&now] { return now; }, [] { return 0; });
        QString victim, bound;
        CacheStore cache(paths.cache, std::nullopt, [&](const QString &step) {
            if (step == "removed" && victim.isEmpty()) {
                victim = state.rotation().value("victim").toString();
                bound = state.rotation().value("replacement").toString();
            }
        });
        auto queue = std::make_unique<TransferQueue>(config, cache, state, network, probe, QByteArray{}, [&now] { return now; });
        queue->start();
        const auto seed = queue->acquire(); QTRY_VERIFY_WITH_TIMEOUT(ended(*queue, seed), 10000);
        QCOMPARE(cache.entries().size(), 2);
        auto entries = QJsonDocument::fromJson(manifest({"old-one", "old-two"})).object().value("assets").toArray();
        server.bodies["/first.mp4"] = media + QByteArray(exit == "no-fit" ? 900000 : 40000, 'x');
        server.bodies["/second.mp4"] = media + QByteArray(exit == "no-fit" ? 950000 : 60000, 'x');
        entries.append(QJsonObject{{"id", "first"}, {"url-1080-H264", "first.mp4"},
            {"sizes", QJsonObject{{"url-1080-H264", server.bodies["/first.mp4"].size()}}},
            {"pointsOfInterest", QJsonObject{{"0", exit == "metadata-fit" ? QString(180000, 'm') : QString("first")}}}});
        entries.append(QJsonObject{{"id", "second"}, {"url-1080-H264", "second.mp4"},
            {"sizes", QJsonObject{{"url-1080-H264", server.bodies["/second.mp4"].size()}}}});
        server.bodies["/fixture.json"] = QJsonDocument(QJsonObject{{"assets", entries}}).toJson();
        const auto parsed = SourceResolver::parse(source(server), server.url("/fixture.json"), server.bodies["/fixture.json"]);
        QString first, second;
        for (const auto &rep : parsed.representations) {
            if (rep.assetId == "first") first = rep.key;
            if (rep.assetId == "second") second = rep.key;
        }
        QVERIFY(!first.isEmpty() && !second.isEmpty());
        if (exit == "partial") {
            // Admit the new catalogue first: startup reconciliation deliberately
            // removes partials absent from every durable configured manifest.
            const auto refresh = queue->refresh(); QTRY_VERIFY(ended(*queue, refresh));
            server.media = server.bodies["/first.mp4"]; server.modes["/first.mp4"] = "206";
            const int file = cache.openPartial(first, true); QVERIFY(file >= 0);
            QVERIFY(cache.reserve(20000)); QVERIFY(cache.append(file, server.media.left(20000)));
            close(file); cache.releaseReservation();
            QVERIFY(cache.writeMetadata("partials/" + first + ".json", {{"version", 1}, {"key", first},
                {"url", server.url("/first.mp4").toString(QUrl::FullyEncoded)},
                {"effectiveUrl", server.url("/first.mp4").toString(QUrl::FullyEncoded)},
                {"validator", "\"fixture-one\""}, {"received", 20000}, {"total", server.media.size()}}));
        }
        const bool held = exit.startsWith("cancelled") || exit == "policy" || exit == "unconfigured" || exit == "restart";
        if (held) server.modes["/first.mp4"] = "hold-partial";
        if (exit == "permanent") server.modes["/first.mp4"] = "missing";
        if (exit == "transient") server.modes["/first.mp4"] = "retry";
        std::unique_ptr<ContentSnapshot> reader;
        if (exit == "protected") { reader = std::make_unique<ContentSnapshot>(paths.cache); QVERIFY(reader->valid()); }
        const auto cap = cache.usage().bytes + (exit == "partial" ? 0 : server.bodies["/fixture.json"].size()) + 20000;
        QString automatic;
        bool stateFault = false;
        SyncFault fault([&](int fd) {
            return stateFault && QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd)).startsWith(paths.state + '/');
        });
        connect(queue.get(), &TransferQueue::jobAdded, this, [&](const QString &id) {
            if (queue->job(id).value("kind") == "automatic") automatic = id;
        });
        now += 7 * 86400;
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", qint64(cap)}}},
            {"acquisition", QJsonObject{{"automatic", QJsonObject{{"enabled", true}}}}}}).ok());
        QTRY_VERIFY(!automatic.isEmpty());
        if (held) {
            QTRY_VERIFY_WITH_TIMEOUT(!victim.isEmpty() && queue->job(automatic).value("received").toInteger() > 0, 10000);
            QCOMPARE(bound, first);
            if (exit.startsWith("cancelled")) {
                stateFault = exit == "cancelled-state-fault";
                QVERIFY(queue->cancel(automatic));
                if (stateFault) {
                    QTRY_COMPARE(queue->deferReason(), "StorageError");
                    QVERIFY(!ended(*queue, automatic)); QVERIFY(!state.rotation().isEmpty());
                    QCOMPARE(cache.usage().reserved, quint64(0)); stateFault = false;
                }
            }
            else if (exit == "policy") queue->setPolicyReason("Metered");
            else if (exit == "unconfigured") {
                QVERIFY(config.update(config.document().revision, {{"sources", QJsonArray{}}}).ok());
            } else {
                queue.reset();
                server.modes["/first.mp4"] = "full";
                queue = std::make_unique<TransferQueue>(config, cache, state, network, probe, QByteArray{}, [&now] { return now; });
                queue->start();
            }
        }
        if (exit == "policy") {
            QTRY_COMPARE(queue->status(), "deferred");
            QCOMPARE(state.rotation().value("replacement").toString(), first);
            QCOMPARE(cache.usage().reserved, quint64(0));
            server.modes["/first.mp4"] = "full"; queue->setPolicyReason({});
            QTRY_VERIFY_WITH_TIMEOUT(cache.contains(first) && state.rotation().isEmpty(), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(ended(*queue, automatic), 10000);
        } else {
            QTRY_VERIFY_WITH_TIMEOUT(ended(*queue, automatic), 15000);
            if (exit == "transient") {
                QCOMPARE(state.rotation().value("replacement").toString(), first);
                QCOMPARE(state.lastRotation(), qint64(100000));
                QVERIFY(!state.eligible(first)); QCOMPARE(cache.usage().reserved, quint64(0));
                const auto failedAttempt = automatic;
                server.modes["/first.mp4"] = "full"; now += 121; queue->evaluate();
                QTRY_VERIFY(!automatic.isEmpty() && automatic != failedAttempt);
                const auto retry = automatic;
                QTRY_VERIFY_WITH_TIMEOUT(cache.contains(first) && state.rotation().isEmpty(), 10000);
                // A committed rotation does not end the retry job: it can
                // immediately reserve room for the second clip. Assert the
                // reservation is gone after the same job's durable terminal receipt.
                QTRY_VERIFY_WITH_TIMEOUT(ended(*queue, retry), 10000);
            } else {
                QVERIFY2(state.rotation().isEmpty(), qPrintable(exit));
                if (exit == "no-fit" || exit == "protected") {
                    QVERIFY(victim.isEmpty()); QCOMPARE(cache.entries().size(), 2);
                    QCOMPARE(state.lastRotation(), qint64(100000));
                } else {
                    QVERIFY(!victim.isEmpty()); QVERIFY(state.retired(victim)); QVERIFY(!cache.contains(victim));
                    if (exit == "metadata-fit" || exit == "permanent") QVERIFY(cache.contains(second));
                    else if (!exit.startsWith("cancelled") && exit != "unconfigured") QVERIFY(cache.contains(first));
                    if (exit == "metadata-fit") QCOMPARE(bound, second);
                    if (exit == "permanent") QVERIFY(!state.eligible(first));
                    if (exit == "partial") {
                        bool resumed = false;
                        for (const auto &request : server.requests)
                            if (request.startsWith("GET /first.mp4 ") && request.contains("Range: bytes=20000-")) resumed = true;
                        QVERIFY(resumed);
                    }
                }
            }
        }
        QCOMPARE(cache.usage().reserved, quint64(0));
        QVERIFY(cache.usage().safe); QVERIFY(cache.usage().bytes <= quint64(cap));
        reader.reset();
        // No live operation owns the queue after any exit. A subsequent request
        // must complete, even when its result is NoRemoteSources/CacheFull.
        const auto next = queue->acquire({}, 1); QVERIFY(!next.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(ended(*queue, next), 10000);
        ContentSnapshot snapshot(paths.cache); QVERIFY(snapshot.valid()); QVERIFY(!snapshot.entries().isEmpty());
    }
    void queueDelayedRotationEligibility_data()
    {
        QTest::addColumn<QString>("change");
        for (const auto *change : {"eligible", "source-removed", "source-band", "restart-source-removed", "last-fallback"})
            QTest::newRow(change) << QString(change);
    }
    void queueDelayedRotationEligibility()
    {
        QFETCH(QString, change);
        QTemporaryDir directory; HttpFixture server; server.media = media;
        const auto fallback = source(server, "fallback"), replacement = source(server, "replacement");
        const int fallbackCount = change == "last-fallback" ? 1 : 2;
        server.bodies["/fallback.json"] = manifest(fallbackCount == 1 ? QStringList{"old"} : QStringList{"old", "sibling"});
        server.bodies["/replacement.json"] = manifest({"new"});
        const auto paths = queueConfig(directory.path(), {fallback}, true);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        qint64 now = 100000;
        PlannerState state(paths.state, [&now] { return now; }, [] { return 0; });
        auto queue = std::make_unique<TransferQueue>(config, cache, state, network, probe, QByteArray{}, [&now] { return now; });
        queue->start(); QTRY_COMPARE_WITH_TIMEOUT(cache.entries().size(), fallbackCount, 20000);
        QTRY_COMPARE(queue->status(), "idle");
        QSet<QString> fallbacks;
        for (const auto &entry : cache.entries()) fallbacks.insert(entry.toObject().value("key").toString());
        auto reader = std::make_unique<ContentSnapshot>(paths.cache); QVERIFY(reader->valid());
        now += 7 * 86400;
        QVERIFY(config.update(config.document().revision, {{"sources", QJsonArray{fallback, replacement}}}).ok());
        QTRY_COMPARE_WITH_TIMEOUT(cache.entries().size(), fallbackCount + 1, 20000);
        QTRY_COMPARE(queue->deferReason(), "PlaybackProtected");
        const auto old = state.rotation().value("victim").toString();
        QVERIFY(fallbacks.contains(old));
        const auto bound = state.rotation().value("replacement").toString();
        QVERIFY(!bound.isEmpty()); QVERIFY(cache.contains(bound)); QVERIFY(cache.contains(old));
        QCOMPARE(state.lastRotation(), qint64(100000));
        if (change != "eligible") {
            QJsonArray sources{fallback};
            if (change == "source-band") {
                auto excluded = replacement; excluded["minResolution"] = 2160;
                sources.append(excluded);
            }
            if (change.startsWith("restart")) queue.reset();
            QVERIFY(config.update(config.document().revision, {{"sources", sources}}).ok());
            if (!queue) {
                queue = std::make_unique<TransferQueue>(config, cache, state, network, probe, QByteArray{}, [&now] { return now; });
                queue->start();
            }
        }
        reader.reset(); now += 3600; queue->evaluate();
        QTRY_VERIFY_WITH_TIMEOUT(state.rotation().isEmpty(), 20000);
        QTRY_COMPARE(queue->status(), "idle");
        ContentSnapshot snapshot(paths.cache); QVERIFY(snapshot.valid());
        QSet<QString> visible;
        for (const auto &entry : snapshot.entries()) visible.insert(entry.toObject().value("key").toString());
        QVERIFY(visible.contains(bound));
        for (const auto &key : fallbacks) if (key != old) QVERIFY(visible.contains(key));
        if (change == "eligible") {
            QVERIFY(!visible.contains(old)); QVERIFY(state.retired(old)); QCOMPARE(state.lastRotation(), now);
        } else {
            // The old configured clip is still the playback fallback. Completed
            // bytes from an excluded replacement cannot authorize its eviction.
            QVERIFY(visible.contains(old)); QVERIFY(!state.retired(old)); QCOMPARE(state.lastRotation(), qint64(100000));
        }
        QCOMPARE(cache.usage().reserved, quint64(0));
    }
    void queueCapacityDeferralAndManifestWake()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one", "too-large"});
        server.bodies["/too-large.mp4"] = media + QByteArray(300000, 'x');
        const auto paths = queueConfig(directory.path(), {source(server)}, true);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        qint64 now = 100000;
        PlannerState state(paths.state, [&now] { return now; }, [] { return 0; });
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 220000}}}}).ok());
        TransferQueue queue(config, cache, state, network, probe, {}, [&now] { return now; });
        QSignalSpy jobs(&queue, &TransferQueue::jobAdded);
        queue.start(); QTRY_COMPARE(queue.deferReason(), "CacheFull");
        QCOMPARE(queue.status(), "deferred"); QCOMPARE(cache.entries().size(), 1); QCOMPARE(jobs.size(), 1);
        const auto first = jobs.first().first().toString();
        QCOMPARE(queue.job(first).value("state"), "deferred"); QCOMPARE(queue.job(first).value("downloaded"), 1);
        QCOMPARE(queue.job(first).value("outcome"), "cache-full");
        QCOMPARE(queue.outcome(), "cache-full");
        ActivityLog log(paths.state);
        int downloaded = 0;
        for (const auto &value : log.page(0, 500).rows) {
            QVERIFY(value.toObject().value("severity") != "action");
            if (value.toObject().value("outcome") == "downloaded") ++downloaded;
        }
        QCOMPARE(downloaded, 1);
        const auto beforeObservation = log.page(0, 500).rows;
        const auto full = server.requests.size();
        for (int i = 0; i < 20; ++i) { ++now; queue.ensure({QString::number(i)}); queue.evaluate(); }
        queue.setPolicyReason("Metered"); QCOMPARE(queue.deferReason(), "Metered");
        queue.setPolicyReason({}); QCOMPARE(queue.deferReason(), "CacheFull");
        QCOMPARE(jobs.size(), 1); QCOMPARE(server.requests.size(), full);

        server.modes["/fixture.json"] = "conditional";
        now = 103600; queue.evaluate(); QTRY_COMPARE(state.lastCheck(), now);
        QCOMPARE(server.requests.size(), full + 1); QVERIFY(server.requests.last().contains("If-None-Match:"));
        QCOMPARE(jobs.size(), 1); QCOMPARE(queue.deferReason(), "CacheFull");
        QCOMPARE(log.page(0, 500).rows, beforeObservation);
        server.modes["/fixture.json"] = "full";
        now += 3600; queue.evaluate(); QTRY_COMPARE(state.lastCheck(), now);
        QCOMPARE(server.requests.size(), full + 2); QCOMPARE(jobs.size(), 1);

        const auto manual = queue.acquire({}, 1);
        QTRY_VERIFY(ended(queue, manual)); QCOMPARE(queue.job(manual).value("state"), "succeeded");
        QCOMPARE(jobs.size(), 2); QCOMPARE(cache.entries().size(), 1);

        server.bodies["/fixture.json"] = manifest({"one", "two", "too-large"});
        now += 3600; queue.evaluate();
        QTRY_COMPARE(cache.entries().size(), 2); QTRY_COMPARE(queue.deferReason(), "CacheFull");
        QCOMPARE(jobs.size(), 3);
        int newGets = 0, manifestGets = 0;
        for (const auto &request : server.requests) {
            if (request.startsWith("GET /two.mp4 ")) ++newGets;
            if (request.startsWith("GET /fixture.json ")) ++manifestGets;
            QVERIFY(!request.startsWith("GET /too-large.mp4 "));
        }
        QCOMPARE(newGets, 1); QCOMPARE(manifestGets, 5);
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 1000000}}}}).ok());
        QTRY_COMPARE(cache.entries().size(), 3); QTRY_COMPARE(queue.status(), "idle");
        QCOMPARE(jobs.size(), 4);
        qInfo() << "CAPACITY_WAKES" << "firstRequests" << full << "quietChecks" << 2
                << "jobsAfterManualCatalogueAndCap" << jobs.size();
    }

    void queueObservationRetryRecordsAndClosesIncident()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one", "too-large"});
        server.bodies["/too-large.mp4"] = media + QByteArray(300000, 'x');
        auto remote = source(server); remote["name"] = "Apple TV";
        const auto paths = queueConfig(directory.path(), {remote}, true);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        qint64 now = 100000;
        PlannerState state(paths.state, [&now] { return now; }, [] { return 0; });
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 220000}}}}).ok());
        TransferQueue queue(config, cache, state, network, probe, {}, [&now] { return now; });
        QSignalSpy jobs(&queue, &TransferQueue::jobAdded);
        queue.start(); QTRY_COMPARE(queue.outcome(), "cache-full");
        ActivityLog log(paths.state);
        const auto incidents = [&] {
            QJsonArray rows;
            for (const auto &value : log.page(0, 500).rows)
                if (value.toObject().value("severity") == "action") rows.append(value);
            return rows;
        };
        const auto sweep = [&] {
            now += 3600;
            queue.evaluate();
        };
        server.modes["/fixture.json"] = "retry";
        sweep(); QTRY_COMPARE(state.lastCheck(), now);
        QCOMPARE(queue.outcome(), "waiting");
        QVERIFY(incidents().isEmpty());
        sweep(); QTRY_COMPARE(state.lastCheck(), now);
        QCOMPARE(queue.outcome(), "connection-failed");
        QCOMPARE(queue.outcomeScope(), QStringList{"fixture"});
        QCOMPARE(queue.outcomeOperation(), "observation");
        QCOMPARE(incidents().size(), 1);
        const auto first = incidents().at(0).toObject();
        QCOMPARE(first.value("actionId"), "retry-check");
        QCOMPARE(first.value("sourceNames"), QJsonValue(QJsonArray{"Apple TV"}));
        QCOMPARE(first.value("count"), 1);
        sweep(); QTRY_COMPARE(state.lastCheck(), now);
        QCOMPARE(incidents().size(), 1);
        QCOMPARE(incidents().at(0).toObject().value("id"), first.value("id"));
        QCOMPARE(incidents().at(0).toObject().value("count"), 2);
        server.modes["/fixture.json"] = "conditional";
        sweep(); QTRY_COMPARE(state.lastCheck(), now);
        QCOMPARE(queue.outcome(), "cache-full");
        QCOMPARE(incidents().at(0).toObject().value("open"), false);
        server.modes["/fixture.json"] = "missing";
        sweep(); QTRY_COMPARE(state.lastCheck(), now);
        QCOMPARE(queue.outcome(), "connection-failed");
        QCOMPARE(incidents().size(), 2);
        QCOMPARE(incidents().at(0).toObject().value("count"), 1);
        QVERIFY(incidents().at(0).toObject().value("id") != first.value("id"));
        QCOMPARE(jobs.size(), 1);
    }

    void queueForgetsFailureOfSourceThatAnswered_data()
    {
        QTest::addColumn<bool>("job");
        QTest::newRow("observation") << false;
        QTest::newRow("refresh-job") << true;
    }

    void queueForgetsFailureOfSourceThatAnswered()
    {
        QFETCH(bool, job);
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one", "too-large"});
        server.bodies["/too-large.mp4"] = media + QByteArray(300000, 'x');
        const auto paths = queueConfig(directory.path(), {source(server)}, true);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        qint64 now = 100000;
        PlannerState state(paths.state, [&now] { return now; }, [] { return 0; });
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 220000}}}}).ok());
        TransferQueue queue(config, cache, state, network, probe, {}, [&now] { return now; });
        queue.start(); QTRY_COMPARE(queue.outcome(), "cache-full");
        server.modes["/fixture.json"] = "retry";
        for (int i = 0; i < 2; ++i) { now += 3600; queue.evaluate(); QTRY_COMPARE(state.lastCheck(), now); }
        QCOMPARE(queue.outcome(), "connection-failed");

        // The source is back, with a catalogue that the full cache cannot take.
        auto assets = QJsonDocument::fromJson(manifest({"one", "too-large"})).object().value("assets").toArray();
        assets.append(QJsonObject{{"id", "excluded"}, {"url-4K-SDR", "excluded.mp4"},
            {"pointsOfInterest", QJsonObject{{"0", QString(230000, 'x')}}}});
        server.bodies["/fixture.json"] = QJsonDocument(QJsonObject{{"assets", assets}}).toJson();
        server.modes["/fixture.json"] = "full";
        now += 3600;
        if (job) {
            const auto id = queue.refresh(); QTRY_VERIFY(ended(queue, id));
            QCOMPARE(queue.job(id).value("sourceResults").toObject().value("fixture").toObject().value("code"), "CacheFull");
        }
        queue.evaluate(); QTRY_COMPARE(state.lastCheck(), now);
        QCOMPARE(queue.outcome(), "cache-full");
        QCOMPARE(queue.deferReason(), "CacheFull");

        // Its next failure is a first one again, which may pass by itself.
        server.modes["/fixture.json"] = "retry";
        now += 3600; queue.evaluate(); QTRY_COMPARE(state.lastCheck(), now);
        QVERIFY(queue.outcome() != "connection-failed");
        now += 3600; queue.evaluate(); QTRY_COMPARE(state.lastCheck(), now);
        QCOMPARE(queue.outcome(), "connection-failed");
    }

    void queueAnsweredFullCacheClosesOnlySourceIncident_data()
    {
        QTest::addColumn<bool>("job");
        QTest::newRow("observation") << false;
        QTest::newRow("next-manifest") << true;
    }

    void queueAnsweredFullCacheClosesOnlySourceIncident()
    {
        QFETCH(bool, job);
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one", "too-large"});
        server.bodies["/too-large.mp4"] = media + QByteArray(300000, 'x');
        const auto paths = queueConfig(directory.path(), {source(server)}, true);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        qint64 now = 100000;
        PlannerState state(paths.state, [&now] { return now; }, [] { return 0; });
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 220000}}}}).ok());
        TransferQueue queue(config, cache, state, network, probe, {}, [&now] { return now; });
        queue.start(); QTRY_COMPARE(queue.outcome(), "cache-full");
        ActivityLog log(paths.state);
        const auto incident = [&](const QString &scope) {
            for (const auto &value : log.page(0, 500).rows) {
                const auto row = value.toObject();
                if (row.value("scope") == QJsonArray{scope} && row.value("severity") == "action") return row;
            }
            return QJsonObject{};
        };
        // An independent source's incident must not be recovered by this source.
        for (const auto &row : ActivityLog::fromJob("other-outage", {{"kind", "observation"}, {"finishedAt", now},
                 {"scopedResults", QJsonObject{{"other-manifest", QJsonObject{{"sourceId", "other"}, {"code", "HttpError"},
                     {"outcome", "connection-failed"}}}}}}))
            QVERIFY(log.append(row.toObject()));
        const auto other = incident("other");
        QVERIFY(other.value("open").toBool());
        server.modes["/fixture.json"] = "retry";
        for (int i = 0; i < 2; ++i) { now += 3600; queue.evaluate(); QTRY_COMPARE(state.lastCheck(), now); }
        const auto first = incident("fixture");
        QVERIFY(first.value("open").toBool());
        QCOMPARE(first.value("count"), 1);

        auto assets = QJsonDocument::fromJson(manifest({"one", "too-large"})).object().value("assets").toArray();
        assets.append(QJsonObject{{"id", "excluded"}, {"url-4K-SDR", "excluded.mp4"},
            {"pointsOfInterest", QJsonObject{{"0", QString(230000, 'x')}}}});
        server.bodies["/fixture.json"] = QJsonDocument(QJsonObject{{"assets", assets}}).toJson();
        server.modes["/fixture.json"] = "full";
        now += 3600;
        if (job) {
            const auto id = queue.refresh(); QTRY_VERIFY(ended(queue, id));
            QCOMPARE(queue.job(id).value("sourceResults").toObject().value("fixture").toObject().value("code"), "CacheFull");
        }
        queue.evaluate(); QTRY_COMPARE(state.lastCheck(), now);
        QCOMPARE(incident("fixture").value("id"), first.value("id"));
        QCOMPARE(incident("fixture").value("open"), false);
        QCOMPARE(incident("other"), other);
        // A manual request records the independent cache failure as actionable.
        const auto full = queue.acquire({}, 1); QTRY_VERIFY(ended(queue, full));
        QVERIFY(incident("cache").value("open").toBool());
        QCOMPARE(incident("fixture").value("open"), false);
        QCOMPARE(incident("other"), other);

        server.modes["/fixture.json"] = "retry";
        for (int i = 0; i < 2; ++i) { now += 3600; queue.evaluate(); QTRY_COMPARE(state.lastCheck(), now); }
        const auto next = incident("fixture");
        QVERIFY(next.value("open").toBool());
        QVERIFY(next.value("id") != first.value("id"));
        QCOMPARE(next.value("count"), 1);
        QVERIFY(incident("cache").value("open").toBool());
        QCOMPARE(incident("other"), other);
    }

    void queueAcquisitionAnswerResetsEarlierRetry()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one"});
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        qint64 now = 100000;
        PlannerState state(paths.state, [&now] { return now; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [&now] { return now; });
        queue.start();
        server.modes["/fixture.json"] = "retry";
        const auto failed = queue.acquire(); QTRY_VERIFY(ended(queue, failed));
        const auto scoped = queue.job(failed).value("scopedResults").toObject();
        QCOMPARE(scoped.size(), 1);
        const auto key = scoped.keys().first();
        QCOMPARE(state.failureAttempts(key), 1);
        now += 3600;
        server.modes["/fixture.json"] = "full";
        const auto answered = queue.acquire(); QTRY_VERIFY(ended(queue, answered));
        QCOMPARE(queue.job(answered).value("state"), "succeeded");
        QCOMPARE(state.failureAttempts(key), 0);
        server.modes["/fixture.json"] = "retry";
        const auto again = queue.acquire(); QTRY_VERIFY(ended(queue, again));
        QCOMPARE(state.failureAttempts(key), 1);
        QCOMPARE(queue.job(again).value("sourceResults").toObject().value("fixture").toObject().value("outcome"), "connection-failed");
    }

    void queueRetiresManifestObservation_data()
    {
        QTest::addColumn<QString>("change");
        QTest::newRow("metered") << QString("policy");
        QTest::newRow("stale-source") << QString("source");
        QTest::newRow("still-eligible") << QString("language");
    }

    void queueRetiresManifestObservation()
    {
        QFETCH(QString, change);
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one", "too-large"});
        server.bodies["/too-large.mp4"] = media + QByteArray(300000, 'x');
        const auto paths = queueConfig(directory.path(), {source(server)}, true);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        qint64 now = 100000;
        PlannerState state(paths.state, [&] { return now; }, [] { return 0; });
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 220000}}}}).ok());
        TransferQueue queue(config, cache, state, network, probe, {}, [&] { return now; });
        queue.start(); QTRY_COMPARE(queue.deferReason(), "CacheFull");
        const auto before = server.requests.size();
        const auto lastCheck = state.lastCheck();
        server.modes["/fixture.json"] = "controlled";
        now += 3600; queue.evaluate(); QTRY_VERIFY(server.controlled);
        const auto manual = queue.prune(true); QVERIFY(!manual.isEmpty());
        if (change == "policy") {
            queue.setPolicyReason("Metered");
            QCOMPARE(queue.deferReason(), "Metered");
        } else if (change == "source") {
            QVERIFY(config.update(config.document().revision, {{"sources", QJsonArray{}}}).ok());
        } else {
            QVERIFY(config.update(config.document().revision, {{"language", "fr"}}).ok());
            QCoreApplication::processEvents();
            QVERIFY(server.controlled); QVERIFY(!ended(queue, manual));
            server.controlled->write(server.bodies["/fixture.json"]);
            server.controlled->disconnectFromHost();
        }
        QTRY_VERIFY_WITH_TIMEOUT(ended(queue, manual), 3000);
        QCOMPARE(queue.job(manual).value("state"), "succeeded");
        QTRY_VERIFY(!server.controlled);
        QCOMPARE(state.lastCheck(), change == "language" ? now : lastCheck);
        QCOMPARE(server.requests.size(), before + 1);
    }

    void queueManifestShrinkReopensCapacity()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/two.mp4"] = media + QByteArray(100000, 'x');
        const auto assets = QJsonDocument::fromJson(manifest({"one", "two"})).object().value("assets").toArray();
        const auto padded = [assets](qsizetype padding) {
            auto entries = assets;
            if (padding > 0) entries.append(QJsonObject{{"id", "excluded"}, {"url-4K-SDR", "excluded.mp4"},
                {"pointsOfInterest", QJsonObject{{"0", QString(padding, 'x')}}}});
            return QJsonDocument(QJsonObject{{"assets", entries}}).toJson();
        };
        server.bodies["/fixture.json"] = padded(55000);
        const auto fixture = source(server);
        const auto paths = queueConfig(directory.path(), {fixture}, true);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        qint64 now = 100000;
        PlannerState state(paths.state, [&] { return now; }, [] { return 0; });
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 150000}}},
            {"acquisition", QJsonObject{{"automatic", QJsonObject{{"allowedResolutions", QJsonArray{1080}}}}}}}).ok());
        TransferQueue queue(config, cache, state, network, probe, {}, [&] { return now; });
        QSignalSpy jobs(&queue, &TransferQueue::jobAdded);
        queue.start(); QTRY_COMPARE(queue.deferReason(), "CacheFull");
        QCOMPARE(cache.entries().size(), 1); QCOMPARE(jobs.size(), 1);
        ManifestStore stored(cache, network, {});
        const auto storedItems = stored.cached(fixture);
        QCOMPARE(storedItems.size(), 3);
        auto candidate = storedItems[1]; QCOMPARE(candidate.assetId, "two");
        candidate.bytes = server.bodies["/two.mp4"].size();
        QCOMPARE(cache.acquisitionFit(candidate), WriteFit::ManagedCap);
        const auto before = server.requests.size();
        const auto initialManifestBytes = cache.usage().manifestBytes;

        server.bodies["/fixture.json"] = padded(54800);
        now += 3600; queue.evaluate(); QTRY_COMPARE(state.lastCheck(), now);
        QCOMPARE(cache.usage().manifestBytes, initialManifestBytes - 200);
        QCOMPARE(cache.acquisitionFit(candidate), WriteFit::ManagedCap);
        QCOMPARE(jobs.size(), 1); QCOMPARE(server.requests.size(), before + 1);
        QCOMPARE(queue.deferReason(), "CacheFull");

        server.bodies["/fixture.json"] = padded(0);
        now += 3600; queue.evaluate(); QTRY_COMPARE(state.lastCheck(), now);
        QTRY_COMPARE_WITH_TIMEOUT(cache.entries().size(), 2, 3000);
        QCOMPARE(jobs.size(), 2);
        QCOMPARE(server.requests.size(), before + 4); // Two observations, then HEAD and GET for two.
        QCOMPARE(server.requests[before + 2].split(' ').value(1), "/two.mp4");
        QCOMPARE(server.requests[before + 3].split(' ').value(1), "/two.mp4");
    }

    void queueCatalogueWakeSurvivesCheckTimeFailure()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one", "too-large"});
        server.bodies["/too-large.mp4"] = media + QByteArray(300000, 'x');
        const auto fixture = source(server);
        const auto paths = queueConfig(directory.path(), {fixture}, true);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        qint64 now = 100000;
        PlannerState state(paths.state, [&] { return now; }, [] { return 0; });
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 220000}}}}).ok());
        TransferQueue queue(config, cache, state, network, probe, {}, [&] { return now; });
        QSignalSpy jobs(&queue, &TransferQueue::jobAdded);
        queue.start(); QTRY_COMPARE(queue.deferReason(), "CacheFull");
        const auto lastCheck = state.lastCheck();
        const auto requests = server.requests.size();
        server.bodies["/fixture.json"] = manifest({"one", "two", "too-large"});
        bool failed = false;
        {
            SyncFault fault([&](int fd) {
                if (!QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd)).startsWith(paths.state + "/.write-"))
                    return false;
                failed = true; return true;
            });
            now += 3600; queue.evaluate(); QTRY_COMPARE(queue.deferReason(), "StorageError");
            QCOMPARE(queue.status(), "error"); QVERIFY(failed); QCOMPARE(state.lastCheck(), lastCheck);
            ManifestStore stored(cache, network, {});
            QCOMPARE(stored.cached(fixture).size(), 3); // The catalogue has already committed.
            queue.ensure(); queue.evaluate();
            QCOMPARE(queue.deferReason(), "StorageError"); QCOMPARE(jobs.size(), 1);
            QCOMPARE(server.requests.size(), requests + 1);
        }
        ++now; queue.evaluate(); QTRY_COMPARE(state.lastCheck(), now);
        QTRY_COMPARE_WITH_TIMEOUT(cache.entries().size(), 2, 3000);
        QCOMPARE(jobs.size(), 2);
        QCOMPARE(std::count_if(server.requests.cbegin() + requests, server.requests.cend(), [](const QByteArray &request) {
            return request.startsWith("GET /fixture.json ");
        }), 1);
    }

    void finalCheckpointKeepsItsFailure_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<bool>("oneBlock");
        QTest::newRow("disk") << QString("DiskPressure") << false;
        QTest::newRow("allocation-unit") << QString("DiskPressure") << true;
        QTest::newRow("cap") << QString("CacheFull") << false;
        QTest::newRow("fsync") << QString("StorageError") << false;
    }

    void finalCheckpointKeepsItsFailure()
    {
        QFETCH(QString, kind);
        QFETCH(bool, oneBlock);
        QTemporaryDir directory; HttpFixture server;
        server.media = oneBlock ? media : QByteArray("fixture");
        CacheStore cache(directory.path() + "/cache"); cache.configure(1000000, 0);
        HttpTransport network;
        Representation candidate; candidate.key = contentDigest("checkpoint"); candidate.url = server.url("/clip.mp4");
        Transfer transfer(cache, network, candidate, probe, {}, [] { return 1000; }, nullptr, [] { return 0; });
        bool received = false;
        const auto reserve = oneBlock ? quint64(1) : cache.diskAvailable() + 1024 * 1024;
        const auto reset = qScopeGuard([] { diskFixtureRoot.clear(); diskFixtureAllocationUnit = 1; });
        connect(&transfer, &Transfer::progress, this, [&] {
            if (transfer.received() != server.media.size()) return;
            received = true;
            if (oneBlock) {
                diskFixtureRoot = cache.path();
                diskFixtureBytes = 4096;
                diskFixtureAllocationUnit = 4096;
            }
            if (kind == "DiskPressure") cache.configure(1000000, reserve);
            else if (kind == "CacheFull") cache.configure(cache.usage().bytes, 0);
        });
        SyncFault fault([&](int fd) {
            return received && kind == "StorageError"
                && QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd)).endsWith(".part");
        });
        QSignalSpy done(&transfer, &Transfer::finished); transfer.start(); QTRY_COMPARE(done.size(), 1);
        QVERIFY(received); QCOMPARE(transfer.error(), kind);
        if (oneBlock) QCOMPARE(transfer.requiredDiskBytes(), reserve + 4096);
        else if (kind == "DiskPressure") QVERIFY(transfer.requiredDiskBytes() > reserve);
        else QCOMPARE(transfer.requiredDiskBytes(), quint64(0));
        QVERIFY(cache.entries().isEmpty());
    }

    void publicationKeepsItsDiskPressure()
    {
        QTemporaryDir directory;
        HttpFixture server;
        server.media = media;
        CacheStore cache(directory.path() + "/cache", std::nullopt, [](const QString &step) {
            if (step == "generation") diskFixtureBytes = 4096;
        });
        cache.configure(1000000, 0);
        diskFixtureRoot = cache.path();
        diskFixtureBytes = 1000000;
        diskFixtureAllocationUnit = 4096;
        const auto reset = qScopeGuard([] { diskFixtureRoot.clear(); diskFixtureAllocationUnit = 1; });
        HttpTransport network;
        Representation candidate;
        candidate.key = contentDigest("publication");
        candidate.url = server.url("/clip.mp4");
        Transfer transfer(cache, network, candidate, probe, {}, [] { return 1000; });
        QSignalSpy done(&transfer, &Transfer::finished);
        transfer.start();
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(transfer.error(), QString("DiskPressure"));
        QCOMPARE(transfer.requiredDiskBytes(), quint64(4 * 4096)); // Every file of the publication.
        QVERIFY(cache.usage().safe);
        QVERIFY(cache.entries().isEmpty());
    }

    void queueRetriesPublicationWhenAllOfItFits()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one"});
        const auto paths = queueConfig(directory.path(), {source(server)}, true);
        const quint64 unit = 8192;
        const auto allocated = [&] {
            quint64 total = 0;
            QDirIterator files(paths.cache, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
            while (files.hasNext()) { files.next(); total += allocatedBytes(files.fileInfo().size(), unit); }
            return total;
        };
        quint64 disk = 1000 * unit;
        bool taken = false;
        ConfigRepository config(paths); HttpTransport network;
        CacheStore cache(paths.cache, std::nullopt, [&](const QString &step) {
            if (step != "prepared" || std::exchange(taken, true)) return;
            // Another program leaves room for the receipt and two of the three index files.
            disk = allocated() + 2 * unit;
        });
        diskFixtureRoot = paths.cache;
        diskFixtureAllocationUnit = unit;
        diskFixtureAvailable = [&] { return disk - std::min(disk, allocated()); };
        const auto reset = qScopeGuard([] { diskFixtureRoot.clear(); diskFixtureAllocationUnit = 1; diskFixtureAvailable = {}; });
        const qint64 now = 100000;
        PlannerState state(paths.state, [now] { return now; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [now] { return now; });
        QSignalSpy jobs(&queue, &TransferQueue::jobAdded);
        queue.start(); QCOMPARE(jobs.size(), 1);
        const auto first = jobs.first().first().toString();
        QTRY_VERIFY(ended(queue, first));
        QVERIFY(taken);
        QCOMPARE(queue.job(first).value("errorCode"), "DiskPressure");
        QCOMPARE(cache.diskAvailable(), 3 * unit); // The rollback returned the receipt and the index.
        const auto requests = server.requests.size();
        for (const auto space : {3 * unit, 4 * unit - 1}) {
            disk = allocated() + space;
            for (int i = 0; i < 5; ++i) { queue.evaluate(); queue.ensure(); }
            QCOMPARE(jobs.size(), 1); QCOMPARE(server.requests.size(), requests);
            QCOMPARE(queue.deferReason(), "DiskPressure");
        }
        disk = allocated() + 4 * unit;
        queue.evaluate();
        QTRY_COMPARE(cache.entries().size(), 1);
        QTRY_COMPARE(queue.status(), "idle");
        QCOMPARE(jobs.size(), 2);
    }

    void queueRetriesStorageFailureWithCapacity_data()
    {
        QTest::addColumn<bool>("checkpoint");
        QTest::newRow("partial-checkpoint") << true;
        QTest::newRow("publication") << false;
    }

    void queueRetriesStorageFailureWithCapacity()
    {
        QFETCH(bool, checkpoint);
        QTemporaryDir directory; HttpFixture server;
        server.media = checkpoint ? media + QByteArray(9 * 1024 * 1024, '\0') : media;
        server.bodies["/fixture.json"] = manifest({"one"});
        const auto fixture = source(server);
        const auto paths = queueConfig(directory.path(), {fixture}, true);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 16 * 1024 * 1024}}}}).ok());
        qint64 now = 100000;
        PlannerState state(paths.state, [&] { return now; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [&] { return now; });
        QSignalSpy jobs(&queue, &TransferQueue::jobAdded);
        bool failed = false, received = false;
        connect(&queue, &TransferQueue::jobProgress, this, [&](const QString &id) {
            received |= queue.job(id).value("received").toInteger() == server.media.size();
        });
        SyncFault fault([&](int fd) {
            if (failed) return false;
            const auto path = QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd));
            struct stat st{};
            failed = checkpoint ? path.startsWith(paths.cache + "/partials/") && path.endsWith(".part") && !fstat(fd, &st)
                && st.st_size >= 8 * 1024 * 1024 && st.st_size < server.media.size()
                : received && path.startsWith(paths.cache + "/.write-");
            return failed;
        });
        queue.start(); QCOMPARE(jobs.size(), 1);
        const auto job = jobs.first().first().toString();
        QTRY_VERIFY(ended(queue, job)); QVERIFY(failed); QVERIFY(cache.entries().isEmpty());
        ManifestStore stored(cache, network, {});
        const auto items = stored.cached(fixture); QCOMPARE(items.size(), 1);
        auto candidate = items.first(); candidate.bytes = server.media.size();
        QCOMPARE(cache.acquisitionFit(candidate), WriteFit::Fits);
        QCOMPARE(queue.job(job).value("sourceResults").toObject().value("fixture").toObject().value("code"), "StorageError");
        QCOMPARE(state.nextAttempt(candidate.key), now + 30);
        QCOMPARE(queue.nextCheck(), now + 30);
        const auto requests = server.requests.size();
        now += 30; queue.evaluate();
        QTRY_COMPARE(cache.entries().size(), 1);
        QCOMPARE(jobs.size(), 2);
        QCOMPARE(std::count_if(server.requests.cbegin() + requests, server.requests.cend(), [](const QByteArray &request) {
            return request.startsWith("GET /one.mp4 ");
        }), 1);
    }

    void manualPruneReportsFailuresAndProgress_data()
    {
        QTest::addColumn<QString>("stage");
        for (const auto *stage : {"reserve", "index", "receipt", "later-removal", "reader", "dry-run"})
            QTest::newRow(stage) << QString(stage);
    }

    void manualPruneReportsFailuresAndProgress()
    {
        QFETCH(QString, stage);
        QTemporaryDir directory; HttpFixture server;
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); HttpTransport network;
        bool armed = false; int removed = 0;
        CacheStore cache(paths.cache, std::nullopt, [&](const QString &step) {
            if (!armed) return;
            if (stage == "index" && step == "prepared") diskFixtureBytes = 0;
            if (step != "removed") return;
            ++removed;
            if (stage == "later-removal" && removed == 1) diskFixtureBytes = 0;
            if (stage == "receipt") {
                QVERIFY(QFile::remove(paths.cache + "/pending.json"));
                QVERIFY(QDir().mkdir(paths.cache + "/pending.json"));
            }
        });
        cache.configure(1000000, 0);
        cache.setDetailsConfig(config.document().effective.value("language").toString(), {source(server)});
        const auto first = rep(server.url("/first.mp4")), second = rep(server.url("/second.mp4")), last = rep(server.url("/last.mp4"));
        QVERIFY(seedQueueClip(cache, first, 1)); QVERIFY(seedQueueClip(cache, second, 2)); QVERIFY(seedQueueClip(cache, last, 3));
        QVERIFY(cache.publishDetails());
        diskFixtureRoot = paths.cache; diskFixtureBytes = stage == "reserve" ? 0 : 1000000;
        const auto clearDiskFixture = qScopeGuard([] { diskFixtureRoot.clear(); });
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; });
        auto reader = stage == "reader" ? std::make_unique<ContentSnapshot>(paths.cache) : nullptr;
        if (reader) QVERIFY(reader->valid());
        queue.start(); armed = true;
        const auto id = queue.prune(stage == "dry-run"); QVERIFY(!id.isEmpty());
        QTRY_VERIFY(ended(queue, id));
        const auto job = queue.job(id), result = job.value("prune").toObject();
        const bool successful = stage == "reader" || stage == "dry-run";
        const auto error = successful ? QString() : stage == "receipt" ? QString("StorageError") : QString("DiskPressure");
        QCOMPARE(job.value("state").toString(), successful ? QString("succeeded") : QString("failed"));
        QCOMPARE(job.value("errorCode").toString(), error); QCOMPARE(result.value("error").toString(), error);
        const int count = stage == "dry-run" ? 2 : stage == "receipt" || stage == "later-removal" ? 1 : 0;
        QCOMPARE(result.value("removedFiles").toInt(), count);
        QCOMPARE(result.value("removedBytes").toInteger(), qint64(count * media.size()));
        QCOMPARE(result.value("removed").toArray().size(), count);
        QCOMPARE(result.value("protected").toBool(), stage == "reader");
        if (error == "DiskPressure") QVERIFY(result.value("diskNeeded").toDouble() > 0);
        const bool physicallyRemoved = stage == "receipt" || stage == "later-removal";
        QCOMPARE(QFileInfo::exists(paths.cache + "/objects/" + first.key + ".media"), !physicallyRemoved);
        if (stage == "reserve" || stage == "index" || stage == "later-removal") {
            armed = false; diskFixtureBytes = 1000000;
            const auto retry = queue.prune(false); QVERIFY(!retry.isEmpty()); QTRY_VERIFY(ended(queue, retry));
            const auto retried = queue.job(retry);
            QCOMPARE(retried.value("state").toString(), QString("succeeded"));
            QCOMPARE(retried.value("prune").toObject().value("removedFiles").toInt(), 2 - count);
            QVERIFY(cache.contains(last.key)); QVERIFY(!cache.contains(first.key)); QVERIFY(!cache.contains(second.key));
        }
    }

    void acquisitionReclaimKeepsConcreteError_data()
    {
        QTest::addColumn<QString>("error");
        QTest::newRow("disk") << QString("DiskPressure");
        QTest::newRow("storage") << QString("StorageError");
    }

    void acquisitionReclaimKeepsConcreteError()
    {
        QFETCH(QString, error);
        QTemporaryDir directory; HttpFixture server;
        server.bodies["/fixture.json"] = manifest({"replacement"});
        server.bodies["/replacement.mp4"] = media + QByteArray(300000, 'x');
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); HttpTransport network;
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 100000}}}}).ok());
        bool armed = false, attempted = false;
        CacheStore cache(paths.cache, std::nullopt, [&](const QString &step) {
            if (!armed || step != "prepared") return;
            attempted = true;
            if (error == "DiskPressure") diskFixtureBytes = 0;
            else {
                QVERIFY(QFile::remove(paths.cache + "/pending.json"));
                QVERIFY(QDir().mkdir(paths.cache + "/pending.json"));
            }
        });
        cache.configure(1000000, 0);
        auto obsolete = rep(server.url("/obsolete.mp4")); obsolete.sourceId = "removed-source";
        QVERIFY(seedQueueClip(cache, obsolete, 1));
        diskFixtureRoot = paths.cache; diskFixtureBytes = 1000000;
        const auto clearDiskFixture = qScopeGuard([] { diskFixtureRoot.clear(); });
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; });
        queue.start(); armed = true;
        const auto id = queue.acquire(); QVERIFY(!id.isEmpty()); QTRY_VERIFY(ended(queue, id));
        QVERIFY(attempted);
        QCOMPARE(queue.job(id).value("state").toString(), QString("failed"));
        QCOMPARE(queue.job(id).value("errorCode").toString(), error);
        QVERIFY(QFileInfo::exists(paths.cache + "/objects/" + obsolete.key + ".media"));
        QVERIFY(std::none_of(server.requests.cbegin(), server.requests.cend(), [](const QByteArray &request) {
            return request.startsWith("GET /replacement.mp4 ");
        }));
    }

    void queuePruneUsesDurablePlaybackRecency_data()
    {
        QTest::addColumn<bool>("automatic");
        QTest::newRow("bounded-maintenance") << true;
        QTest::newRow("manual") << false;
    }

    void queuePruneUsesDurablePlaybackRecency()
    {
        QFETCH(bool, automatic);
        QTemporaryDir directory; HttpFixture server;
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        cache.configure(1000000, 0);
        cache.setDetailsConfig(config.document().effective.value("language").toString(), {source(server)});
        const auto old = rep(server.url("/old.mp4")), newer = rep(server.url("/newer.mp4")), fallback = rep(server.url("/fallback.mp4"));
        QVERIFY(seedQueueClip(cache, old, 1)); QVERIFY(seedQueueClip(cache, newer, 2)); QVERIFY(seedQueueClip(cache, fallback, 3));
        QVERIFY(cache.publishDetails());
        {
            PlannerState seed(paths.state, [] { return 100000; }, [] { return 0; });
            QVERIFY(seed.recordPlayback(old.key, 99999)); QVERIFY(seed.recordPlayback(newer.key, 1));
        }
        PlannerState state(paths.state, [] { return 100000; }, [] { return 0; });
        QCOMPARE(state.playedAt(old.key), qint64(99999)); QCOMPARE(state.playedAt(newer.key), qint64(1));
        if (automatic) {
            const auto cap = cache.usage().bytes - media.size() / 2;
            QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", qint64(cap)}}}}).ok());
        }
        auto reader = std::make_unique<ContentSnapshot>(paths.cache); QVERIFY(reader->valid());
        TransferQueue queue(config, cache, state, network, probe, {}, [] { return 100000; });
        queue.start();
        if (!automatic) {
            const auto pinned = queue.prune(false); QVERIFY(!pinned.isEmpty()); QTRY_VERIFY(ended(queue, pinned));
            QCOMPARE(queue.job(pinned).value("state").toString(), QString("succeeded"));
            QVERIFY(queue.job(pinned).value("prune").toObject().value("protected").toBool());
        }
        for (const auto &clip : {old, newer, fallback}) QVERIFY(QFileInfo::exists(paths.cache + "/objects/" + clip.key + ".media"));
        reader.reset();
        if (automatic) {
            queue.evaluate(); QTRY_COMPARE(cache.entries().size(), 2);
            QVERIFY(cache.contains(fallback.key));
        } else {
            const auto preview = queue.prune(true); QVERIFY(!preview.isEmpty()); QTRY_VERIFY(ended(queue, preview));
            QCOMPARE(queue.job(preview).value("prune").toObject().value("removed").toArray().first().toObject().value("key").toString(), newer.key);
            const auto id = queue.prune(false); QVERIFY(!id.isEmpty()); QTRY_VERIFY(ended(queue, id));
            QCOMPARE(queue.job(id).value("state").toString(), QString("succeeded"));
            QCOMPARE(cache.entries().size(), 1);
        }
        QVERIFY(cache.contains(old.key)); QVERIFY(!cache.contains(newer.key));
        QVERIFY(QFileInfo::exists(paths.cache + "/objects/" + old.key + ".media"));
        QVERIFY(!QFileInfo::exists(paths.cache + "/objects/" + newer.key + ".media"));
    }

    void overCapPruneWakesWhenOnlyFreeSpaceChanges()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one", "two"});
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        qint64 now = 100000;
        PlannerState state(paths.state, [&] { return now; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [&] { return now; });
        QSignalSpy jobs(&queue, &TransferQueue::jobAdded);
        queue.start(); const auto seed = queue.acquire(); QTRY_VERIFY(ended(queue, seed));
        QCOMPARE(cache.entries().size(), 2);
        const auto cap = cache.usage().bytes - media.size() / 2;
        const auto before = cache.entries();
        diskFixtureRoot = paths.cache; diskFixtureBytes = 4096;
        const auto clearDiskFixture = qScopeGuard([] { diskFixtureRoot.clear(); });
        QCOMPARE(cache.diskAvailable(), quint64(4096));
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", qint64(cap)}, {"minFreeBytes", 4096}}},
            {"acquisition", QJsonObject{{"automatic", QJsonObject{{"enabled", true}}}}}}).ok());
        QTRY_COMPARE(queue.deferReason(), "OverCap");
        QCOMPARE(queue.outcome(), "storage-limit");
        ActivityLog log(paths.state);
        const auto overCap = [&] {
            for (const auto &value : log.page(0, 500).rows)
                if (value.toObject().value("reason") == "OverCap") return value.toObject();
            return QJsonObject{};
        };
        QCOMPARE(overCap().value("open"), true);
        QCOMPARE(cache.entries(), before);
        // The storage result remains an explicit failure, while this automatic
        // maintenance caller retains its existing OverCap presentation.
        EvictionBlock block;
        const auto refused = cache.prune(false, {}, cache.usage().bytes - cap, &block);
        QCOMPARE(refused.value("error").toString(), QString("DiskPressure"));
        QCOMPARE(refused.value("removedFiles").toInt(), 0);
        QCOMPARE(block.error, QString("DiskPressure"));
        QVERIFY(block.diskNeeded > 4096);
        QCOMPARE(quint64(refused.value("diskNeeded").toInteger()), block.diskNeeded);
        const auto jobsBefore = jobs.size(), requests = server.requests.size();
        queue.evaluate(); queue.ensure(); QCOMPARE(jobs.size(), jobsBefore); QCOMPARE(server.requests.size(), requests);
        diskFixtureBytes = block.diskNeeded - 1;
        queue.evaluate(); queue.ensure();
        QCOMPARE(queue.deferReason(), QString("OverCap"));
        QCOMPARE(queue.outcome(), QString("storage-limit"));
        QCOMPARE(overCap().value("open"), true);
        QCOMPARE(cache.entries(), before);
        QCOMPARE(jobs.size(), jobsBefore); QCOMPARE(server.requests.size(), requests);
        diskFixtureBytes = 1000000;
        queue.evaluate();
        QTRY_COMPARE(cache.entries().size(), 1);
        QVERIFY(cache.usage().bytes <= cap);
        QCOMPARE(overCap().value("open"), false);
    }

    void queueCapDeferralOutlastsFreeSpaceChanges()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one", "large"});
        server.bodies["/large.mp4"] = media + QByteArray(300000, 'x');
        const auto paths = queueConfig(directory.path(), {source(server)}, true);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        const qint64 now = 100000;
        PlannerState state(paths.state, [now] { return now; }, [] { return 0; });
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 220000}}}}).ok());
        TransferQueue queue(config, cache, state, network, probe, {}, [now] { return now; });
        QSignalSpy jobs(&queue, &TransferQueue::jobAdded);
        queue.start(); QTRY_COMPARE(queue.deferReason(), "CacheFull");
        QCOMPARE(cache.entries().size(), 1); QCOMPARE(jobs.size(), 1);
        const auto requests = server.requests.size();
        diskFixtureRoot = paths.cache;
        const auto clearDiskFixture = qScopeGuard([] { diskFixtureRoot.clear(); });
        // The cap blocks the clip, so free space alone changes nothing.
        for (const quint64 space : {1000000, 0, 1000000, 4096}) {
            diskFixtureBytes = space;
            queue.evaluate(); queue.ensure();
            QCOMPARE(queue.deferReason(), "CacheFull"); QCOMPARE(queue.outcome(), "cache-full");
            QCOMPARE(jobs.size(), 1); QCOMPARE(server.requests.size(), requests);
        }
        // Once the cap allows it, the drive is what blocks it.
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 1000000}}}}).ok());
        QTRY_COMPARE(queue.deferReason(), "DiskPressure"); QCOMPARE(queue.outcome(), "disk-full");
        QCOMPARE(jobs.size(), 2);
        for (const quint64 space : {4096, 100000}) {
            diskFixtureBytes = space;
            queue.evaluate(); queue.ensure();
            QCOMPARE(queue.deferReason(), "DiskPressure"); QCOMPARE(jobs.size(), 2);
        }
        diskFixtureBytes = 1000000;
        queue.evaluate();
        QTRY_COMPARE(cache.entries().size(), 2); QTRY_COMPARE(queue.status(), "idle");
        QCOMPARE(jobs.size(), 3);
    }

    void queueDefersUnknownLengthOverflowOnce()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one"});
        server.bodies["/one.mp4"] = QByteArray(300000, 'x');
        server.modes["/one.mp4"] = "chunked"; // No request tells its length.
        const auto paths = queueConfig(directory.path(), {source(server)}, true);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        const qint64 now = 100000;
        PlannerState state(paths.state, [now] { return now; }, [] { return 0; });
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 100000}}}}).ok());
        TransferQueue queue(config, cache, state, network, probe, {}, [now] { return now; });
        QSignalSpy jobs(&queue, &TransferQueue::jobAdded);
        queue.start(); QTRY_COMPARE(queue.deferReason(), "CacheTooSmall");
        QCOMPARE(queue.status(), "deferred"); QCOMPARE(queue.outcome(), "storage-limit");
        QCOMPARE(jobs.size(), 1);
        QCOMPARE(queue.job(jobs.first().first().toString()).value("totalKnown"), false);
        QVERIFY(cache.usage().bytes <= 100000); QVERIFY(cache.entries().isEmpty());
        const auto requests = server.requests.size();
        for (int i = 0; i < 10; ++i) { queue.evaluate(); queue.ensure(); }
        QCOMPARE(jobs.size(), 1); QCOMPARE(server.requests.size(), requests);
        const auto rows = ActivityLog(paths.state).page(0, 10).rows;
        QCOMPARE(std::count_if(rows.begin(), rows.end(), [](const QJsonValue &row) {
            return row.toObject().value("outcome") == "storage-limit" && row.toObject().value("count") == 1;
        }), 1);

        server.bodies["/one.mp4"] = media;
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 1000000}}}}).ok());
        QTRY_COMPARE(cache.entries().size(), 1); QTRY_COMPARE(queue.status(), "idle");
        QCOMPARE(jobs.size(), 2);
    }

    void queueCapacityReaderWake()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one", "two"});
        server.bodies["/one.mp4"] = media + QByteArray(90000, 'x');
        server.bodies["/two.mp4"] = server.bodies["/one.mp4"];
        server.bodies["/replacement.mp4"] = media + QByteArray(110000, 'x');
        const auto paths = queueConfig(directory.path(), {source(server)});
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        qint64 now = 100000;
        PlannerState state(paths.state, [&now] { return now; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [&now] { return now; });
        QSignalSpy jobs(&queue, &TransferQueue::jobAdded);
        queue.start(); const auto seed = queue.acquire(); QTRY_VERIFY(ended(queue, seed));
        QCOMPARE(cache.entries().size(), 2);
        const auto old = cache.entries();
        auto reader = std::make_unique<ContentSnapshot>(paths.cache); QVERIFY(reader->valid());
        server.bodies["/fixture.json"] = manifest({"one", "two", "replacement"});
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 275000}}},
            {"acquisition", QJsonObject{{"automatic", QJsonObject{{"enabled", true}}}}}}).ok());
        QTRY_COMPARE(queue.deferReason(), "CacheFull"); QCOMPARE(jobs.size(), 2);
        now += 7 * 86400; queue.evaluate();
        QTRY_COMPARE(queue.deferReason(), "PlaybackProtected"); QCOMPARE(jobs.size(), 3);
        QCOMPARE(cache.entries(), old);
        const auto blocked = server.requests.size();
        for (int i = 0; i < 20; ++i) { ++now; queue.evaluate(); queue.ensure(); }
        QCOMPARE(jobs.size(), 3); QCOMPARE(server.requests.size(), blocked); QCOMPARE(cache.entries(), old);
        reader.reset(); queue.evaluate();
        QTRY_VERIFY(state.lastRotation() == now); QTRY_COMPARE(queue.status(), "idle");
        QCOMPARE(jobs.size(), 4); QCOMPARE(cache.entries().size(), 2);
        QCOMPARE(cache.entries().last().toObject().value("assetId"), "replacement");
        qInfo() << "CAPACITY_ROTATION" << "blockedRequests" << blocked << "jobsAfterRelease" << jobs.size();
    }

    void queueCapacityWithoutFallback_data()
    {
        QTest::addColumn<qint64>("cap"); QTest::addColumn<QString>("reason");
        QTest::newRow("off") << qint64(0) << QString("CacheOff");
        QTest::newRow("too-small") << qint64(2) << QString("CacheTooSmall");
        QTest::newRow("disk-reserve") << qint64(1000000) << QString("DiskPressure");
    }

    void queueCapacityWithoutFallback()
    {
        QFETCH(qint64, cap); QFETCH(QString, reason);
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one"});
        const auto paths = queueConfig(directory.path(), {source(server)}, true);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        const qint64 now = 100000;
        PlannerState state(paths.state, [now] { return now; }, [] { return 0; });
        const auto reserve = reason == "DiskPressure" ? qint64(cache.diskAvailable() + 1048576) : 0;
        const auto maxBytes = reason == "CacheTooSmall" ? qint64(cache.usage().bytes) + cap : cap;
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", maxBytes}, {"minFreeBytes", reserve}}}}).ok());
        TransferQueue queue(config, cache, state, network, probe, {}, [now] { return now; });
        QSignalSpy jobs(&queue, &TransferQueue::jobAdded);
        queue.start(); QTRY_COMPARE(queue.deferReason(), reason);
        QCOMPARE(queue.status(), reason == "DiskPressure" ? "error" : "deferred");
        const int initial = cap == 0 ? 0 : 1;
        for (int i = 0; i < 10; ++i) queue.ensure();
        QCOMPARE(jobs.size(), initial); QCOMPARE(server.requests.size(), initial);
        QVERIFY(config.update(config.document().revision, {{"cache", QJsonObject{{"maxBytes", 1000000}, {"minFreeBytes", 0}}}}).ok());
        QTRY_COMPARE(cache.entries().size(), 1); QTRY_COMPARE(queue.status(), "idle");
        QCOMPARE(jobs.size(), initial + 1);
    }

    void queueRotationCadenceAndPins()
    {
        QTemporaryDir directory; HttpFixture server; server.media = media;
        server.bodies["/fixture.json"] = manifest({"one"});
        const auto paths = queueConfig(directory.path(), {source(server)}, true);
        ConfigRepository config(paths); CacheStore cache(paths.cache); HttpTransport network;
        qint64 now = 100000;
        PlannerState state(paths.state, [&now] { return now; }, [] { return 0; });
        TransferQueue queue(config, cache, state, network, probe, {}, [&now] { return now; });
        queue.start(); QTRY_COMPARE_WITH_TIMEOUT(cache.entries().size(), 1, 20000);
        QTRY_COMPARE(queue.status(), "idle");
        const auto old = cache.entries()[0].toObject().value("key").toString();
        auto reader = std::make_unique<ContentSnapshot>(paths.cache); QVERIFY(reader->valid());
        server.bodies["/fixture.json"] = manifest({"one", "two"});
        now += 7 * 86400; queue.evaluate();
        QTRY_COMPARE_WITH_TIMEOUT(cache.entries().size(), 2, 20000);
        QTRY_VERIFY(!state.rotation().isEmpty()); QVERIFY(cache.contains(old));
        QCOMPARE(state.lastRotation(), qint64(100000));
        reader.reset(); now += 3600; queue.evaluate();
        QTRY_VERIFY_WITH_TIMEOUT(state.rotation().isEmpty(), 20000);
        QCOMPARE(cache.entries().size(), 1); QVERIFY(!cache.contains(old)); QVERIFY(state.retired(old));
        QCOMPARE(state.lastRotation(), now);
        const auto requests = server.requests.size(); now += 3600; queue.evaluate();
        QTRY_COMPARE(queue.status(), "idle");
        QCOMPARE(cache.entries().size(), 1); QVERIFY(!cache.contains(old));
        for (qsizetype i = requests; i < server.requests.size(); ++i) QVERIFY(!server.requests[i].startsWith("GET /one.mp4"));
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc == 2 && QByteArray(argv[1]) == "--policy-peer") {
        // Separate private-bus peer for installed-executable VM acceptance.
        // The product sees only standard read-only NM/UPower properties.
        PolicyPeer peer;
        QByteArray pending;
        QSocketNotifier input(STDIN_FILENO, QSocketNotifier::Read);
        QObject::connect(&input, &QSocketNotifier::activated, &app, [&] {
            char buffer[4096]; const auto length = ::read(STDIN_FILENO, buffer, sizeof(buffer));
            if (length <= 0) { app.quit(); return; }
            pending.append(buffer, length);
            while (pending.contains('\n')) {
                const auto line = pending.left(pending.indexOf('\n')); pending.remove(0, line.size() + 1);
                const auto patch = QJsonDocument::fromJson(line).object();
                QVariantMap manager;
                for (const auto &name : {"State", "Connectivity", "Metered"})
                    if (patch.contains(name)) manager[name] = uint(patch.value(name).toInt());
                if (!manager.isEmpty()) peer.update(peer.manager, manager);
                if (patch.contains("Type")) peer.update(peer.primary, {{"Type", patch.value("Type").toString()}});
                if (patch.contains("DeviceMetered")) peer.update(peer.device, {{"Metered", uint(patch.value("DeviceMetered").toInt())}});
                if (patch.contains("DefaultVpn")) {
                    auto active = QList<QDBusObjectPath>{QDBusObjectPath(peer.primary)};
                    if (patch.value("DefaultVpn").toBool()) {
                        peer.update(peer.vpn, {{"Type", "vpn"}, {"Vpn", true}, {"Default", true}, {"State", uint(2)},
                            {"Devices", QVariant::fromValue(QList<QDBusObjectPath>{})}});
                        active.append(QDBusObjectPath(peer.vpn));
                    }
                    peer.update(peer.manager, {{"ActiveConnections", QVariant::fromValue(active)}});
                }
                if (patch.contains("OnBattery")) {
                    if (patch.value("OnBattery").isNull()) peer.update(peer.power, {}, {"OnBattery"});
                    else peer.update(peer.power, {{"OnBattery", patch.value("OnBattery").toBool()}});
                }
                fprintf(stdout, "POLICY_PEER_UPDATED\n"); fflush(stdout);
            }
        });
        fprintf(stdout, "POLICY_PEER_READY\n"); fflush(stdout);
        return app.exec();
    }
    if (argc == 3 && QByteArray(argv[1]) == "--size-apple-catalogue") {
        // VM-only bounded live-provider evidence. The service must be stopped:
        // this takes the real cache owner lock, but never requests clip bodies.
        const auto paths = ConfigPaths::environment("/usr/share/aerial-lock");
        const auto document = readConfig(paths);
        const auto sources = document.effective.value("sources").toArray();
        if (!document.acquisitionAllowed() || sources.size() != 1) return 2;
        const auto source = sources[0].toObject();
        if (source.value("type") != "apple" || source.value("maxResolution").toInt() != 1080
            || QUrl(source.value("source").toString()).host() != "sylvan.apple.com") return 2;
        class TraceTransport : public QNetworkAccessManager {
        public:
            QJsonArray &requests;
            TraceTransport(QJsonArray &requests, QObject *parent) : QNetworkAccessManager(parent), requests(requests) {}
            QNetworkReply *createRequest(Operation operation, const QNetworkRequest &request, QIODevice *body) override
            {
                requests.append(QJsonObject{{"method", operation == HeadOperation ? "HEAD" : "GET"},
                    {"url", request.url().toString(QUrl::FullyEncoded)},
                    {"range", QString::fromLatin1(request.rawHeader("Range"))}});
                return QNetworkAccessManager::createRequest(operation, request, body);
            }
        };
        QJsonArray requests;
        HttpTransport network([&](QObject *parent) { return new TraceTransport(requests, parent); });
        CacheStore cache(paths.cache); if (!cache.valid()) return 1;
        QFile certificate(paths.bundle + "/Config/apple-root.pem");
        if (!certificate.open(QIODevice::ReadOnly)) return 1;
        const auto appleRoot = certificate.readAll();
        ManifestStore store(cache, network, appleRoot);
        const auto catalogue = store.cached(source);
        const auto candidates = SourceResolver::select(catalogue, source,
            document.effective.value("preferredResolution").toInt(), {1080}, true);
        if (candidates.isEmpty()) return 1;
        RepresentationSizer sizer(network, appleRoot);
        QObject::connect(&sizer, &RepresentationSizer::finished, &app, [&] {
            QJsonArray sizes;
            for (const auto &rep : sizer.result()) sizes.append(QJsonObject{{"key", rep.key}, {"assetId", rep.assetId},
                {"url", rep.url.toString(QUrl::FullyEncoded)}, {"height", rep.height}, {"bytes", rep.bytes}});
            QFile output(QString::fromLocal8Bit(argv[2]));
            if (!output.open(QIODevice::WriteOnly)) { app.exit(1); return; }
            const auto bytes = QJsonDocument(QJsonObject{{"candidates", sizes}, {"requests", requests}}).toJson();
            app.exit(output.write(bytes) == bytes.size() ? 0 : 1);
        });
        QTimer::singleShot(900000, &app, [&] { sizer.cancel(); app.exit(1); });
        sizer.start(candidates);
        return app.exec();
    }
    if (argc == 4 && QByteArray(argv[1]) == "--export") {
        const auto root = QString::fromLocal8Bit(argv[2]);
        if (!root.startsWith('/') || !QDir().mkpath(root)) return 2;
        const auto mediaPath = root + "/fixture.mp4";
        QProcess encoder;
        encoder.start("ffmpeg", {"-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i", "testsrc2=size=96x64:rate=10",
            "-frames:v", "12", "-c:v", "libx264", "-movflags", "+faststart", "-y", mediaPath});
        if (!encoder.waitForFinished(20000) || encoder.exitCode()) return 1;
        QFile media(mediaPath); if (!media.open(QIODevice::ReadOnly)) return 1;
        HttpFixture server; server.media = media.readAll(); HttpTransport network;
        CacheStore cache(root + "/cache/aerial-lock/managed-v1"); if (!cache.valid()) return 1;
        cache.configure(1000000, 0);
        Representation rep; rep.sourceId = "fixture"; rep.assetId = "opaque/asset";
        rep.key = contentDigest("export-fixture"); rep.height = 1080; rep.url = server.url(); rep.bytes = server.media.size();
        rep.metadata = {{"title", "Mountain fixture"}, {"pointsOfInterest", QJsonObject{{"0", "Summit"}}}};
        Transfer transfer(cache, network, rep, QString::fromLocal8Bit(argv[3]), {}, [] { return 123; });
        QSignalSpy done(&transfer, &Transfer::finished); transfer.start();
        if (done.isEmpty() && !done.wait(20000)) return 1;
        if (!transfer.error().isEmpty()) return 1;
        OwnedDirectory config(root + "/config/aerial-lock", true);
        const QJsonObject source{{"id", "fixture"}, {"type", "community"}, {"name", "Fixture"}, {"source", server.url("/manifest.json").toString()}};
        return config.replace("config.json", QJsonDocument(QJsonObject{{"sources", QJsonArray{source}}}).toJson()) ? 0 : 1;
    }
    if (argc < 2) return 2;
    TransferTests tests; tests.probe = QString::fromLocal8Bit(argv[1]);
    QList<char *> arguments{argv[0]}; for (int i = 2; i < argc; ++i) arguments.append(argv[i]);
    return QTest::qExec(&tests, arguments.size(), arguments.data());
}
#include "companion-transfer-probe.moc"
