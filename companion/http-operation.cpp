#include "http-operation.h"
#include "source-resolver.h"

#include <QCoreApplication>
#include <QEvent>
#include <QNetworkReply>
#include <QSslCertificate>
#include <QSslConfiguration>

namespace Aerial {
namespace {
QEvent::Type drainEventType()
{
    static const auto type = static_cast<QEvent::Type>(QEvent::registerEventType());
    return type;
}
}
HttpOperation::HttpOperation(HttpTransport &transport, HttpRequest request, const QByteArray &appleRoot,
                             HeaderConsumer headers, ChunkConsumer chunk, QObject *parent,
                             std::function<qint64()> monotonicClock)
    : QObject(parent), transport(transport), original(std::move(request)), appleRoot(appleRoot),
      onHeaders(std::move(headers)), onChunk(std::move(chunk)), monotonicClock(std::move(monotonicClock)), current(original.url)
{
    if (original.validatorUrl.isEmpty()) original.validatorUrl = original.url;
    deadline.setSingleShot(true);
    connect(&deadline, &QTimer::timeout, this, [this] { cancel("Timeout"); });
    if (original.downloadSpeedLimit) {
        pacingClock.start();
        budget.setLimit(*original.downloadSpeedLimit, pacingNow());
        pacingTimer.setSingleShot(true);
        pacingTimer.setTimerType(Qt::PreciseTimer);
        connect(&pacingTimer, &QTimer::timeout, this, &HttpOperation::scheduleDrain);
    }
}

HttpOperation::~HttpOperation()
{
    if (reply) { disconnect(reply, nullptr, this, nullptr); reply->abort(); reply->deleteLater(); }
}

qint64 HttpOperation::pacingNow() const
{
    return monotonicClock ? monotonicClock() : pacingClock.elapsed();
}

void HttpOperation::start()
{
    if (started) return;
    started = true;
    if (original.totalTimeoutMs > 0) deadline.start(original.totalTimeoutMs);
    if (!SourceResolver::remoteUrl(current)) { complete("UnsafeUrl"); return; }
    request();
}

void HttpOperation::request(bool appleTrust)
{
    clearDrain();
    deliveredHeaders = false;
    response = {};
    response.url = current;
    QNetworkRequest query(current);
    query.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    query.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    query.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    query.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    query.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    // Qt's HTTP/2 worker acknowledges DATA without waiting for the application
    // to drain the reply. HTTP/1.1 propagates the reply buffer cap to the socket.
    // Use it for media even at 0 so changing the rate in flight needs no restart.
    if (original.downloadSpeedLimit) query.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    query.setRawHeader("Accept-Encoding", "identity");
    query.setRawHeader("User-Agent", "aerial-lock-companion/1");
    query.setTransferTimeout(original.inactivityTimeoutMs);
    for (auto it = original.headers.cbegin(); it != original.headers.cend(); ++it) {
        const auto name = it.key().toLower();
        const bool conditional = name == "if-range" || name == "if-none-match" || name == "if-modified-since";
        const bool resumeRange = name == "range" && original.headers.contains("If-Range");
        if ((conditional || resumeRange) && current != original.validatorUrl) continue;
        query.setRawHeader(it.key(), it.value());
        if (conditional) response.conditionallyRequested = true;
    }
    if (appleTrust) {
        auto ssl = QSslConfiguration::defaultConfiguration();
        ssl.addCaCertificates(QSslCertificate::fromData(appleRoot));
        query.setSslConfiguration(ssl);
    }
    // Qt < 6.12 interprets a negative cache expiry as the default timeout,
    // not isolation. A manager-owned pool must never cross trust attempts.
    // Defer retirement until the prior reply's signal stack has unwound.
    if (attempt) attempt->deleteLater();
    attempt = transport.create(this);
    reply = original.head ? attempt->head(query) : attempt->get(query);
    reply->setReadBufferSize(DownloadBudget::ChunkBytes);
    connect(reply, &QNetworkReply::metaDataChanged, this, &HttpOperation::metadata);
    connect(reply, &QNetworkReply::readyRead, this, &HttpOperation::scheduleDrain);
    connect(reply, &QNetworkReply::finished, this, &HttpOperation::scheduleDrain);
}

void HttpOperation::finishReply()
{
    const auto status = response.status;
    const auto error = reply->error();
    if (status >= 300 && status <= 399 && status != 304) {
        const auto next = SourceResolver::resolveRemote(current, reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl());
        if (++redirects > 10 || next.isEmpty()) { complete("UnsafeRedirect"); return; }
        disconnect(reply, nullptr, this, nullptr);
        reply->deleteLater(); reply = nullptr;
        current = next;
        trustRetried = false;
        // Rebuild normal trust on every redirect. Apple-only CA never
        // enters the manager's shared SSL configuration or another host.
        request(); return;
    }
    if (error == QNetworkReply::SslHandshakeFailedError && !trustRetried
        && current.scheme() == "https" && current.host() == "sylvan.apple.com" && !appleRoot.isEmpty()) {
        trustRetried = true;
        disconnect(reply, nullptr, this, nullptr);
        reply->deleteLater(); reply = nullptr;
        request(true); return;
    }
    if (status >= 400) complete("HttpError");
    else if (error != QNetworkReply::NoError) complete(error == QNetworkReply::SslHandshakeFailedError ? "TlsError" : "TransportError");
    else if (!status) complete("InvalidResponse");
    else complete();
}

void HttpOperation::metadata()
{
    if (terminal || deliveredHeaders || !reply) return;
    response.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (!response.status || (response.status >= 300 && response.status <= 399 && response.status != 304)) return;
    response.headers.clear();
    for (const auto &header : reply->rawHeaderPairs()) response.headers.insert(header.first.toLower(), header.second);
    deliveredHeaders = true;
    if (onHeaders) {
        const auto error = onHeaders(response);
        if (!error.isEmpty()) cancel(error);
    }
}

void HttpOperation::drain()
{
    metadata();
    if (terminal || !reply) return;
    if (deliveredHeaders && !original.head && response.status < 400) {
        int chunks = 0;
        for (; chunks < 4 && reply->bytesAvailable() > 0; ++chunks) {
            const auto count = std::min(DownloadBudget::ChunkBytes, reply->bytesAvailable());
            if (original.downloadSpeedLimit) {
                const auto delay = budget.delayFor(count, pacingNow());
                if (delay > 0) { pacingTimer.start(delay); return; }
            }
            const auto bytes = reply->read(count);
            if (bytes.isEmpty()) break;
            budget.consume(bytes.size());
            if (!onChunk) continue;
            const auto error = onChunk(bytes);
            if (!error.isEmpty()) cancel(error);
            if (terminal) return;
        }
        if (chunks == 4 && reply->bytesAvailable() > 0) { scheduleDrain(); return; }
    }
    if (reply->isFinished()) finishReply();
}

void HttpOperation::scheduleDrain()
{
    if (terminal || drainQueued || pacingTimer.isActive()) return;
    drainQueued = true;
    QCoreApplication::postEvent(this, new QEvent(drainEventType()), Qt::LowEventPriority);
}

void HttpOperation::clearDrain()
{
    pacingTimer.stop();
    if (!drainQueued) return;
    QCoreApplication::removePostedEvents(this, drainEventType());
    drainQueued = false;
}

void HttpOperation::setDownloadSpeedLimit(double mebibytesPerSecond)
{
    if (terminal || !original.downloadSpeedLimit || *original.downloadSpeedLimit == mebibytesPerSecond) return;
    original.downloadSpeedLimit = mebibytesPerSecond;
    budget.setLimit(mebibytesPerSecond, pacingNow());
    pacingTimer.stop();
    if (reply) scheduleDrain();
}

bool HttpOperation::event(QEvent *event)
{
    if (event->type() != drainEventType()) return QObject::event(event);
    drainQueued = false;
    if (!terminal) drain();
    return true;
}

void HttpOperation::cancel(const QString &reason)
{
    if (terminal) return;
    // Mark terminal before abort(): QNetworkReply may emit finished inline.
    complete(reason);
}

void HttpOperation::complete(const QString &error)
{
    if (terminal) return;
    terminal = true;
    clearDrain();
    deadline.stop();
    response.error = error;
    if (reply) {
        disconnect(reply, nullptr, this, nullptr);
        if (!reply->isFinished()) reply->abort();
        reply->deleteLater(); reply = nullptr;
    }
    emit finished();
}
}

#include "http-operation.moc"
