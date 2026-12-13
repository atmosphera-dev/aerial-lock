#include "theme-runtime.h"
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
    QString bundlePath() const { return bundle.path(); }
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

void installThemeUrls(QQmlEngine &engine, const QString &bundle)
{
    auto *urls = new ThemeUrls(bundle, &engine);
    engine.addUrlInterceptor(urls);
    engine.setNetworkAccessManagerFactory(urls);
}
}

void configureThemeRuntime(QQmlEngine &engine, const QString &bundle)
{
    engine.addImportPath(bundle);
    installThemeUrls(engine, bundle);
}

void configurePreviewRuntime(QQmlEngine &preview, const QQmlEngine &window, bool authored)
{
    preview.setImportPathList(window.importPathList());
    preview.setPluginPathList(window.pluginPathList());
    for (const auto *interceptor : window.urlInterceptors()) {
        if (const auto *urls = dynamic_cast<const ThemeUrls *>(interceptor)) {
            installThemeUrls(preview, urls->bundlePath());
            break;
        }
    }
    // The preview owns all of this engine's diagnostics, including Qt's
    // objectless signal-handler exceptions from imported components.
    preview.setOutputWarningsToStandardError(!authored);
}
}
