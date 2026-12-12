#include "theme-runtime.h"
#include "user-theme-component.h"
#include <QDir>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QQmlAbstractUrlInterceptor>
#include <QQmlEngine>
#include <QQmlNetworkAccessManagerFactory>

namespace Aerial::Settings {
namespace {
QUrl bundleUrl(const QDir &bundle, const QUrl &url)
{
    if (url.scheme() != "root") return url;
    const auto path = url.path();
    if (!url.authority().isEmpty() || !path.startsWith('/') || path.startsWith("//")) return url;
    const auto relative = QDir::cleanPath(path.mid(1));
    if (relative == ".." || relative.startsWith("../")) return url;
    QUrl local = QUrl::fromLocalFile(bundle.absoluteFilePath(relative));
    local.setQuery(url.query(QUrl::FullyEncoded), QUrl::StrictMode);
    local.setFragment(url.fragment(QUrl::FullyEncoded), QUrl::StrictMode);
    return local;
}

class ThemeRequests final : public QNetworkAccessManager {
public:
    ThemeRequests(const QDir &bundle, QObject *parent) : QNetworkAccessManager(parent), bundle(bundle) {}
private:
    QNetworkReply *createRequest(Operation operation, const QNetworkRequest &request, QIODevice *outgoing) override
    {
        if (request.url().scheme() != "root") return QNetworkAccessManager::createRequest(operation, request, outgoing);
        auto local = request;
        local.setUrl(bundleUrl(bundle, request.url()));
        return QNetworkAccessManager::createRequest(operation, local, outgoing);
    }
    const QDir bundle;
};

class ThemeUrls final : public QObject, public QQmlAbstractUrlInterceptor, public QQmlNetworkAccessManagerFactory {
public:
    ThemeUrls(const QString &bundle, QObject *parent) : QObject(parent), bundle(bundle) {}
private:
    QUrl intercept(const QUrl &url, DataType type) override
    {
        // Keep the custom URL through Qt's directory-import bookkeeping. A
        // synchronous file rewrite here loses the original module identity.
        if (type == QmldirFile) return url;
        return bundleUrl(bundle, url);
    }
    QNetworkAccessManager *create(QObject *parent) override { return new ThemeRequests(bundle, parent); }
    const QDir bundle;
};
}

void configureThemeRuntime(QQmlEngine &engine, const QString &bundle)
{
    engine.addImportPath(bundle);
    auto *urls = new ThemeUrls(bundle, &engine);
    engine.addUrlInterceptor(urls);
    engine.setNetworkAccessManagerFactory(urls);
    // Authored-theme errors are displayed on their own preview; maintain
    // Qt's warning path for unrelated application and bundled-theme errors.
    engine.setOutputWarningsToStandardError(false);
    QObject::connect(&engine, &QQmlEngine::warnings, &engine, [](const QList<QQmlError> &errors) {
        for (const auto &error : errors)
            if (!UserThemeComponent::ownsWarning(error.url())) qWarning().noquote() << error.toString();
    });
}
}
