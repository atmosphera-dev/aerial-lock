#include "theme-catalog.h"
#include "common/bundled-themes.h"
#include "common/owned-directory.h"
#include "viewfinder-fonts.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QBuffer>
#include <QCryptographicHash>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace Aerial::Settings {
namespace {
QVariantMap bundledRow(const QString &name)
{
    QString title = QFileInfo(name).completeBaseName();
    if (name == "Windows7.qml") title = "Windows 7";
    if (name == "MaterialYou.qml") title = "Material You";
    return {{"name", name}, {"title", title}, {"preview", QString()}, {"user", false}};
}
}

ThemeCatalog::ThemeCatalog(Client::ServiceConnection &service, QObject *parent) : QObject(parent), service(service)
{
    connect(&service, &Client::ServiceConnection::changed, this, &ThemeCatalog::sample);
    connect(&watcher, &QFileSystemWatcher::directoryChanged, this, &ThemeCatalog::resample);
    connect(&watcher, &QFileSystemWatcher::fileChanged, this, &ThemeCatalog::resample);
    sample();
}

void ThemeCatalog::resample()
{
    if (!service.ready()) return;
    user.clear();
    sample();
}

bool ThemeCatalog::isInstalledBuiltin(const QString &name) const
{
    return !bundle.isEmpty() && !user.isEmpty() && bundledThemeIds().contains(name)
        && QFileInfo(bundle + '/' + name).isFile();
}

bool ThemeCatalog::copyBuiltinTheme(const QString &name)
{
    if (!isInstalledBuiltin(name)) return false;
    QFile source(bundle + '/' + name);
    if (!source.open(QIODevice::ReadOnly)) return false;
    const auto bytes = source.readAll();
    if (source.error() != QFileDevice::NoError || bytes.isEmpty()) return false;
    OwnedDirectory themesDir(user, true);
    themesDir.createFile(name, bytes);
    const bool applied = themesDir.lastMutation() != OwnedDirectory::Mutation::NotApplied;
    resample();
    return applied;
}

bool ThemeCatalog::removeUserTheme(const QString &name)
{
    if (!isInstalledBuiltin(name)) return false;
    OwnedDirectory themesDir(user);
    struct stat identity{};
    if (!themesDir.identity(name, identity)) return false;
    themesDir.remove(name, identity);
    const bool applied = themesDir.lastMutation() != OwnedDirectory::Mutation::NotApplied;
    resample();
    return applied;
}

void ThemeCatalog::sample()
{
    if (!service.ready()) return;
    const auto paths = service.snapshot().properties.value("Paths").toMap();
    const auto bundleRoot = paths.value("bundle").toString(), config = paths.value("config").toString();
    if (bundleRoot.isEmpty() || config.isEmpty()) return;
    const bool bundleChanged = bundle != bundleRoot + "/Themes";
    if (!bundleChanged && user == QFileInfo(config).absolutePath() + "/themes") return;
    bundle = bundleRoot + "/Themes"; user = QFileInfo(config).absolutePath() + "/themes";
    if (bundleChanged) {
        fonts = readClockFontCatalogue(bundleRoot);
        emit clockFontsChanged();
    }
    QMap<QString, QString> files;
    for (const auto &root : {bundle, user}) for (const auto &name : QDir(root).entryList({"*.qml"}, QDir::Files, QDir::Name)) files[name] = root;
    QVariantList nextBundled;
    const auto installed = installedBundledThemes(bundleRoot);
    for (const auto &name : installed) {
        auto row = bundledRow(name);
        row.insert("bundled", true);
        row.insert("userCopy", files.value(name) == user);
        row.insert("userOnly", false);
        row.insert("path", bundle + '/' + name);
        nextBundled << row;
    }
    auto order = bundledThemeIds();
    for (const auto &name : files.keys()) if (!order.contains(name)) order << name;
    QVariantList next; QStringList watches;
    // QString URLs use UTF-16. Old and new catalogs can coexist during a
    // rescan, so each catalog owns at most 8 MiB of encoded preview text.
    qint64 remaining = 8 * 1024 * 1024;
    QMap<QByteArray, bool> nextValidated;
    for (const auto &root : {bundle, user, QFileInfo(user).absolutePath()}) if (QFileInfo::exists(root)) watches << root;
    QString ancestor = user;
    while (!QFileInfo(ancestor).isDir() && ancestor != "/") ancestor = QFileInfo(ancestor).absolutePath();
    watches << ancestor;
    for (const auto &name : order) {
        if (!files.contains(name)) continue;
        const auto root = files.value(name);
        auto row = bundledRow(name);
        const bool bundled = installed.contains(name);
        row.insert("bundled", bundled);
        row.insert("userCopy", bundled && root == user);
        row.insert("userOnly", !bundled && root == user);
        row.insert("path", root + '/' + name);
        if (root != user) {
            next << row;
            continue;
        }
        const auto preview = user + "/previews/" + QFileInfo(name).completeBaseName() + ".png";
        // Opening a FIFO must not block; validate the opened inode, not a
        // pathname check that can race replacement. All rows remain selectable.
        QFile file;
        const auto fd = ::open(QFile::encodeName(preview).constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        struct stat info{};
        const bool regular = fd >= 0 && ::fstat(fd, &info) == 0 && S_ISREG(info.st_mode);
        if (fd >= 0 && (!regular || !file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle))) ::close(fd);
        const QString prefix = "data:image/png;base64,";
        const qint64 maxBytes = qMax<qint64>(0, (remaining / 2 - prefix.size()) / 4 * 3);
        QByteArray bytes;
        if (file.isOpen() && info.st_size > 0 && info.st_size <= maxBytes) bytes = file.read(maxBytes + 1);
        QBuffer buffer(&bytes); buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer, "png");
        const bool readable = !bytes.isEmpty() && bytes.size() <= maxBytes && reader.canRead();
        const auto size = readable ? reader.size() : QSize();
        // PNG does not support scaled decoding in Qt: setScaledSize alone
        // still allocates the full image. Bound pixels before any decode.
        const bool bounded = readable && size.width() > 0 && size.height() > 0
            && size.width() <= 8192 && size.height() <= 8192 && qint64(size.width()) * size.height() <= 1024 * 1024;
        const auto hash = bounded ? QCryptographicHash::hash(bytes, QCryptographicHash::Sha256) : QByteArray();
        const bool valid = bounded && (validatedPreviews.contains(hash) ? validatedPreviews.value(hash) : !reader.read().isNull());
        if (bounded) nextValidated[hash] = valid;
        const auto url = valid ? prefix + QString::fromLatin1(bytes.toBase64()) : QString();
        remaining -= url.size() * 2;
        row["preview"] = url;
        row["user"] = true;
        next << row;
        watches << root + '/' + name;
        if (QFileInfo::exists(user + "/previews")) watches << user + "/previews";
        if (QFileInfo::exists(preview)) watches << preview;
    }
    watches.removeDuplicates();
    validatedPreviews = std::move(nextValidated);
    const auto old = watcher.directories() + watcher.files();
    for (const auto &path : old) if (!watches.contains(path)) watcher.removePath(path);
    for (const auto &path : watches) if (!old.contains(path)) watcher.addPath(path);
    if (next != themes || nextBundled != bundledThemes) {
        themes = next;
        bundledThemes = nextBundled;
        emit changed();
    }
}
}
