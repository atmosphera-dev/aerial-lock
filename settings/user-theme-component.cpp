#include "user-theme-component.h"
#include "theme-runtime.h"
#include <QFile>
#include <QQmlEngine>
#include <QUrlQuery>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace Aerial::Settings {
namespace {
bool readRegularFile(const QString &path, QByteArray &bytes)
{
    const auto fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat info{};
    QFile file;
    if (::fstat(fd, &info) != 0 || !S_ISREG(info.st_mode)
        || !file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
        ::close(fd);
        return false;
    }
    bytes = file.readAll();
    return file.error() == QFileDevice::NoError;
}
}

bool UserThemeComponent::isAuthoredEntry(const QUrl &source)
{
    return source.isLocalFile() && QUrlQuery(source).hasQueryItem("aerialPreview");
}

void UserThemeComponent::observeWarnings(const QList<QQmlError> &warnings)
{
    if (!url.isEmpty() && firstError.isEmpty() && !warnings.isEmpty())
        setError(warnings.first().description());
}

UserThemeComponent::~UserThemeComponent() { retire(); }

void UserThemeComponent::retire()
{
    // A preview item can unregister its editor during destruction. Its
    // composition owns the fixture and outlives the theme.
    theme.reset();
    compiled.reset();
    composition.reset();
    previewEngine.reset();
}

void UserThemeComponent::close()
{
    if (url.isEmpty()) return;
    url.clear();
    retire();
    emit itemChanged();
    emit contextChanged();
    setError({});
}

void UserThemeComponent::setError(const QString &error)
{
    const auto first = error.section('\n', 0, 0);
    if (firstError == first) return;
    firstError = first;
    emit errorChanged();
}

void UserThemeComponent::fitComposition()
{
    if (!composition || !stage) return;
    composition->setSize(stage->size());
}

void UserThemeComponent::finishLoading()
{
    if (!compiled || !stage || theme || !fixture) return;
    if (compiled->isError()) {
        setError(compiled->errors().first().description());
        return;
    }
    if (!compiled->isReady()) return;
    std::unique_ptr<QObject> created(compiled->createWithInitialProperties(
        {{"context", QVariant::fromValue(fixture.data())}}));
    auto *visual = qobject_cast<QQuickItem *>(created.get());
    if (!visual) {
        setError(compiled->errors().isEmpty() ? tr("Theme must provide a visual item.") : compiled->errors().first().description());
        return;
    }
    theme.reset(static_cast<QQuickItem *>(created.release()));
    composition->setProperty("theme", QVariant::fromValue(theme.get()));
    emit itemChanged();
}

void UserThemeComponent::load(const QUrl &source, const QUrl &compositionUrl, QQuickItem *mount, QQuickItem *backdrop,
                              const QVariantMap &projection, const QVariantList &fonts)
{
    if (source == url && mount == stage) {
        if (composition) {
            composition->setProperty("fixture", projection);
            composition->setProperty("catalogue", fonts);
            composition->setProperty("backdrop", QVariant::fromValue(backdrop));
        }
        return;
    }
    close();
    if (mount != stage) {
        if (stage) disconnect(stage, nullptr, this, nullptr);
        stage = mount;
        if (stage) {
            connect(stage, &QObject::destroyed, this, &UserThemeComponent::close);
            connect(stage, &QQuickItem::widthChanged, this, &UserThemeComponent::fitComposition);
            connect(stage, &QQuickItem::heightChanged, this, &UserThemeComponent::fitComposition);
        }
    }
    auto *engine = qmlEngine(this);
    if (!stage || source.isEmpty() || !engine) return;
    url = source;
    const bool authored = isAuthoredEntry(url);
    previewEngine = std::make_unique<QQmlEngine>();
    configurePreviewRuntime(*previewEngine, *engine, authored);
    connect(previewEngine.get(), &QQmlEngine::warnings, this, &UserThemeComponent::observeWarnings);
    // Keep JS-valued theme and context properties in one engine. Only the
    // data projection and the outer scene's backdrop item cross this boundary.
    QQmlComponent contents(previewEngine.get(), compositionUrl);
    std::unique_ptr<QObject> created(contents.createWithInitialProperties(
        {{"fixture", projection}, {"catalogue", fonts}, {"backdrop", QVariant::fromValue(backdrop)}}));
    auto *visual = qobject_cast<QQuickItem *>(created.get());
    if (visual) fixture = visual->property("context").value<QObject *>();
    if (!fixture) {
        setError(tr("Could not prepare the preview context."));
        return;
    }
    composition.reset(static_cast<QQuickItem *>(created.release()));
    fitComposition();
    composition->setParentItem(stage);
    emit contextChanged();

    compiled = std::make_unique<QQmlComponent>(previewEngine.get());
    if (authored) {
        QByteArray bytes;
        if (!readRegularFile(url.toLocalFile(), bytes)) { setError(tr("Could not read the theme file.")); return; }
        // Bypass Qt's cached directory listing but retain normal relative imports.
        compiled->setData(bytes, url);
    } else {
        compiled->loadUrl(url);
    }

    connect(compiled.get(), &QQmlComponent::statusChanged, this, &UserThemeComponent::finishLoading);
    finishLoading();
}
}
