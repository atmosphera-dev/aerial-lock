#include "user-theme-component.h"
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

bool UserThemeComponent::ownsWarning(const QUrl &source)
{
    return source.isLocalFile() && QUrlQuery(source).hasQueryItem("aerialPreview");
}

void UserThemeComponent::observeWarnings(const QList<QQmlError> &warnings)
{
    if (!firstError.isEmpty()) return;
    for (const auto &warning : warnings) {
        if (warning.url() != url) continue;
        setError(warning.description());
        break;
    }
}

UserThemeComponent::~UserThemeComponent() { retire(); }

void UserThemeComponent::retire()
{
    // A preview item can unregister its editor during destruction. Its
    // fixture lives in an independent QML creation context and outlives it.
    theme.reset();
    compiled.reset();
    fixture.reset();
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

void UserThemeComponent::fitTheme()
{
    if (!theme || !stage) return;
    theme->setSize(stage->size());
}

void UserThemeComponent::finishLoading()
{
    if (!compiled || !stage || theme || !fixture) return;
    if (compiled->isError()) {
        setError(compiled->errors().first().description());
        return;
    }
    if (!compiled->isReady()) return;
    std::unique_ptr<QObject> created(compiled->createWithInitialProperties({{"context", QVariant::fromValue(fixture.get())}}));
    auto *visual = qobject_cast<QQuickItem *>(created.get());
    if (!visual) {
        setError(compiled->errors().isEmpty() ? tr("Theme must provide a visual item.") : compiled->errors().first().description());
        return;
    }
    theme.reset(static_cast<QQuickItem *>(created.release()));
    fitTheme();
    theme->setParentItem(stage);
    emit itemChanged();
}

void UserThemeComponent::load(const QUrl &source, const QUrl &fixtureUrl, QQuickItem *mount,
                             const QVariantMap &projection, const QVariantList &fonts)
{
    if (source == url && mount == stage) {
        if (fixture) {
            fixture->setProperty("fixture", projection);
            fixture->setProperty("catalogue", fonts);
        }
        return;
    }
    close();
    if (mount != stage) {
        if (stage) disconnect(stage, nullptr, this, nullptr);
        stage = mount;
        if (stage) {
            connect(stage, &QObject::destroyed, this, &UserThemeComponent::close);
            connect(stage, &QQuickItem::widthChanged, this, &UserThemeComponent::fitTheme);
            connect(stage, &QQuickItem::heightChanged, this, &UserThemeComponent::fitTheme);
        }
    }
    auto *engine = qmlEngine(this);
    if (!stage || source.isEmpty() || !engine) return;
    url = source;
    QQmlComponent contextComponent(engine, fixtureUrl);
    fixture.reset(contextComponent.createWithInitialProperties({{"fixture", projection}, {"catalogue", fonts}}));
    if (!fixture) { setError(tr("Could not prepare the preview context.")); return; }
    emit contextChanged();

    compiled = std::make_unique<QQmlComponent>(engine);
    if (!observing) {
        connect(engine, &QQmlEngine::warnings, this, &UserThemeComponent::observeWarnings);
        observing = true;
    }
    if (ownsWarning(url)) {
        QByteArray bytes;
        if (!readRegularFile(url.toLocalFile(), bytes)) { setError(tr("Could not read the theme file.")); return; }
        // Bypass Qt's cached directory listing but retain normal relative imports.
        compiled->setData(bytes, url);
    } else compiled->loadUrl(url);

    connect(compiled.get(), &QQmlComponent::statusChanged, this, &UserThemeComponent::finishLoading);
    finishLoading();
}
}
