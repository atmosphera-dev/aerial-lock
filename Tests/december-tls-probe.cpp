#include "../companion/http-operation.h"

#include <QAuthenticator>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QTest>
#include <atomic>
#include <cstdio>
#include <memory>
#include <thread>
#include <vector>

using namespace Aerial;

namespace {
struct Scenario {
    QString host, path, error;
    bool normal;
    int attempts;
};

Scenario scenarioFor(int index)
{
    switch (index % 5) {
    case 0: return {"custom.test", "/clip", {}, true, 1};
    case 1: return {"sylvan.apple.com", "/clip", {}, false, 2};
    case 2: return {"sylvan.apple.com", "/redirect", {}, false, 4};
    case 3: return {"custom.test", "/clip", "TlsError", false, 1};
    default: return {"custom.test", "/auth", "HttpError", true, 1};
    }
}

bool validOutcome(const Scenario &scenario, const HttpResult &result, const QByteArray &body, int attempts)
{
    return result.error == scenario.error && attempts == scenario.attempts
        && (scenario.error.isEmpty() ? result.status == 200 && body == QByteArray(4096, 'v')
            : body.isEmpty() && result.status == (scenario.error == "HttpError" ? 401 : 0));
}

bool sameTrust(const QSslConfiguration &actual, const QSslConfiguration &expected)
{
    return actual.caCertificates() == expected.caCertificates()
        && actual.protocol() == expected.protocol()
        && actual.peerVerifyMode() == expected.peerVerifyMode()
        && actual.peerVerifyDepth() == expected.peerVerifyDepth();
}

int batchWidth(int round, int concurrency)
{
    return round % 2 == 0 ? 1 : concurrency;
}

bool continueRun(int round, int rounds, qint64 elapsedMs, int seconds)
{
    return seconds > 0 ? elapsedMs < qint64(seconds) * 1000 : round < rounds;
}

QByteArray readFixture(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) qFatal("cannot read TLS fixture");
    return file.readAll();
}

struct Counters {
    int managers = 0, replies = 0, attempts = 0, fallback = 0, auth = 0;
};

// Replace only DNS/TCP routing. Verification still uses the original hostname
// and the production request's CA set. There is no ignoreSslErrors seam.
class LoopbackManager : public QNetworkAccessManager {
public:
    LoopbackManager(Counters &counts, int port, int normalCaCount, QObject *parent)
        : QNetworkAccessManager(parent), counts(counts), port(port), normalCaCount(normalCaCount)
    {
        setProxy(QNetworkProxy::NoProxy);
        ++counts.managers;
        connect(this, &QObject::destroyed, [&counts] { --counts.managers; });
        connect(this, &QNetworkAccessManager::authenticationRequired, this,
            [&counts](QNetworkReply *, QAuthenticator *auth) {
                ++counts.auth;
                auth->setUser("fixture"); auth->setPassword("fixture");
            });
    }
protected:
    QNetworkReply *createRequest(Operation operation, const QNetworkRequest &request, QIODevice *data) override
    {
        const auto host = request.url().host();
        if (host != "sylvan.apple.com" && host != "custom.test") qFatal("unmapped TLS fixture host");
        ++counts.attempts;
        if (request.sslConfiguration().caCertificates().size() == normalCaCount + 1) ++counts.fallback;
        auto routed = request;
        auto url = request.url(); url.setHost("127.0.0.1"); url.setPort(port);
        routed.setUrl(url); routed.setPeerVerifyName(host);
        routed.setRawHeader("Host", host.toLatin1());
        auto *reply = QNetworkAccessManager::createRequest(operation, routed, data);
        ++counts.replies;
        auto *counter = &counts;
        connect(reply, &QObject::destroyed, [counter] { --counter->replies; });
        return reply;
    }
private:
    Counters &counts;
    int port, normalCaCount;
};

void hashWorker(std::atomic<bool> &stop, std::atomic<unsigned long long> &hashes)
{
    do {
        const auto sha = QCryptographicHash::hash("fixture", QCryptographicHash::Sha256);
        const auto md5 = QCryptographicHash::hash("fixture", QCryptographicHash::Md5);
        QAuthenticator auth; auth.setUser("fixture"); auth.setPassword("fixture");
        if (sha.size() != 32 || md5.size() != 16 || auth.user() != "fixture") qFatal("hash fixture failed");
        ++hashes;
    } while (!stop.load());
}

struct Transaction {
    std::unique_ptr<HttpTransport> transport;
    std::unique_ptr<HttpOperation> operation;
    QByteArray body;
    Scenario scenario;
    int attempts = 0;
};

bool performBatch(const QJsonObject &fixture, const QByteArray &root, int offset, int width,
                  const QSslConfiguration &normalTrust, Counters &counts)
{
    QEventLoop loop;
    std::vector<std::unique_ptr<Transaction>> transactions;
    int remaining = width;
    for (int i = 0; i < width; ++i) {
        auto task = std::make_unique<Transaction>();
        auto *entry = task.get();
        entry->scenario = scenarioFor(offset + i);
        const int port = fixture.value(entry->scenario.normal ? "normalPort" : "fallbackPort").toInt();
        entry->transport = std::make_unique<HttpTransport>([&, entry, port](QObject *parent) {
            ++entry->attempts;
            return new LoopbackManager(counts, port, normalTrust.caCertificates().size(), parent);
        });
        HttpRequest request;
        request.url = QUrl("https://" + entry->scenario.host + entry->scenario.path);
        request.totalTimeoutMs = 15000;
        request.inactivityTimeoutMs = 15000;
        entry->operation = std::make_unique<HttpOperation>(*entry->transport, request, root,
            HttpOperation::HeaderConsumer{}, [entry](const QByteArray &bytes) {
                entry->body += bytes; return QString();
            });
        QObject::connect(entry->operation.get(), &HttpOperation::finished, &loop, [&] {
            if (--remaining == 0) loop.quit();
        });
        transactions.push_back(std::move(task));
    }
    for (const auto &entry : transactions) entry->operation->start();
    if (remaining) loop.exec();
    bool valid = sameTrust(QSslConfiguration::defaultConfiguration(), normalTrust);
    if (!valid) {
        const auto actual = QSslConfiguration::defaultConfiguration();
        fprintf(stderr, "default trust differs: ca=%d protocol=%d verify=%d depth=%d\n",
            int(actual.caCertificates() == normalTrust.caCertificates()), int(actual.protocol() == normalTrust.protocol()),
            int(actual.peerVerifyMode() == normalTrust.peerVerifyMode()), int(actual.peerVerifyDepth() == normalTrust.peerVerifyDepth()));
    }
    for (const auto &entry : transactions) {
        if (!validOutcome(entry->scenario, entry->operation->result(), entry->body, entry->attempts)) {
            fprintf(stderr, "invalid outcome: %s %s status=%d attempts=%d bytes=%lld\n",
                qPrintable(entry->scenario.path), qPrintable(entry->operation->result().error), entry->operation->result().status,
                entry->attempts, static_cast<long long>(entry->body.size()));
            valid = false;
        }
    }
    transactions.clear();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    if (counts.managers || counts.replies) fprintf(stderr, "deferred cleanup: managers=%d replies=%d\n", counts.managers, counts.replies);
    return valid && counts.managers == 0 && counts.replies == 0;
}

int stress(const QString &path, int rounds, int concurrency, int seconds)
{
    const auto fixture = QJsonDocument::fromJson(readFixture(path)).object();
    auto normal = QSslConfiguration::defaultConfiguration();
    normal.addCaCertificates(QSslCertificate::fromData(readFixture(fixture.value("normalRoot").toString())));
    QSslConfiguration::setDefaultConfiguration(normal);
    const auto root = readFixture(fixture.value("fallbackRoot").toString());
    std::atomic<bool> stop{false};
    std::atomic<unsigned long long> hashes{0};
    std::vector<std::thread> workers;
    for (int i = 0; i < 2; ++i) workers.emplace_back(hashWorker, std::ref(stop), std::ref(hashes));
    Counters counts;
    int completed = 0;
    int batches = 0, serial = 0, parallel = 0;
    bool valid = true;
    QElapsedTimer elapsed;
    elapsed.start();
    printf("TLS_LANE qt=%s tls=%s backend=%s\n", qVersion(),
        qPrintable(QSslSocket::sslLibraryVersionString()), qPrintable(QSslSocket::activeBackend()));
    fflush(stdout);
    for (int round = 0; continueRun(round, rounds, elapsed.elapsed(), seconds); ++round) {
        const int width = batchWidth(round, concurrency);
        if (!performBatch(fixture, root, completed, width, normal, counts)) { valid = false; break; }
        completed += width;
        ++batches;
        if (width == 1) ++serial; else ++parallel;
        if ((round + 1) % 100 == 0) {
            printf("TLS_PROGRESS completed=%d attempts=%d fallback=%d auth=%d hashes=%llu\n",
                completed, counts.attempts, counts.fallback, counts.auth, hashes.load());
            fflush(stdout);
        }
    }
    stop = true;
    for (auto &worker : workers) worker.join();
    printf("TLS_RESULT valid=%d completed=%d batches=%d serial=%d parallel=%d attempts=%d fallback=%d auth=%d hashes=%llu managers=%d replies=%d elapsed_ms=%lld\n",
        int(valid), completed, batches, serial, parallel, counts.attempts, counts.fallback, counts.auth,
        hashes.load(), counts.managers, counts.replies, static_cast<long long>(elapsed.elapsed()));
    return valid && completed > 0 && (seconds > 0 || batches == rounds) && hashes.load() > 0 ? 0 : 1;
}
}

class DriverTest : public QObject {
    Q_OBJECT
private slots:
    void scenarios()
    {
        QCOMPARE(scenarioFor(0).attempts, 1);
        QCOMPARE(scenarioFor(1).attempts, 2);
        QCOMPARE(scenarioFor(2).attempts, 4);
        QCOMPARE(scenarioFor(3).error, QString("TlsError"));
        QCOMPARE(scenarioFor(4).path, QString("/auth"));
        QCOMPARE(scenarioFor(5).host, scenarioFor(0).host);
    }
    void outcomes()
    {
        HttpResult result; result.status = 200;
        QVERIFY(validOutcome(scenarioFor(0), result, QByteArray(4096, 'v'), 1));
        QVERIFY(!validOutcome(scenarioFor(0), result, QByteArray(4095, 'v'), 1));
        QVERIFY(!validOutcome(scenarioFor(1), result, QByteArray(4096, 'v'), 1));
        result.error = "TlsError";
        result.status = 0;
        QVERIFY(validOutcome(scenarioFor(3), result, {}, 1));
        QVERIFY(!validOutcome(scenarioFor(3), result, "leak", 1));
        result.error = "HttpError";
        QVERIFY(!validOutcome(scenarioFor(4), result, {}, 1));
        result.status = 401;
        QVERIFY(validOutcome(scenarioFor(4), result, {}, 1));
    }
    void hashing()
    {
        std::atomic<bool> stop{true}; std::atomic<unsigned long long> hashes{0};
        hashWorker(stop, hashes);
        QCOMPARE(hashes.load(), 1ULL);
    }
    void trust()
    {
        const auto original = QSslConfiguration::defaultConfiguration();
        auto changed = original;
        QVERIFY(sameTrust(changed, original));
        changed.setCaCertificates({});
        QVERIFY(!sameTrust(changed, original));
        changed = original;
        changed.setPeerVerifyMode(QSslSocket::VerifyNone);
        QVERIFY(!sameTrust(changed, original));
        changed = original;
        changed.setPeerVerifyDepth(original.peerVerifyDepth() + 1);
        QVERIFY(!sameTrust(changed, original));
        changed = original;
        changed.setProtocol(QSsl::TlsV1_2);
        QVERIFY(!sameTrust(changed, original));
    }
    void schedule()
    {
        QCOMPARE(batchWidth(0, 8), 1);
        QCOMPARE(batchWidth(1, 8), 8);
        QCOMPARE(batchWidth(2, 8), 1);
        QVERIFY(continueRun(9, 10, 999999, 0));
        QVERIFY(!continueRun(10, 10, 0, 0));
        QVERIFY(continueRun(100, 10, 999, 1));
        QVERIFY(!continueRun(0, 10, 1000, 1));
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc == 6 && QString::fromLocal8Bit(argv[1]) == "--stress") {
        bool roundsOk = false, widthOk = false;
        bool secondsOk = false;
        const int rounds = QString::fromLocal8Bit(argv[3]).toInt(&roundsOk);
        const int width = QString::fromLocal8Bit(argv[4]).toInt(&widthOk);
        const int seconds = QString::fromLocal8Bit(argv[5]).toInt(&secondsOk);
        if (!roundsOk || !widthOk || !secondsOk || rounds <= 0 || width <= 0 || seconds < 0) return 2;
        return stress(QString::fromLocal8Bit(argv[2]), rounds, width, seconds);
    }
    DriverTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "december-tls-probe.moc"
