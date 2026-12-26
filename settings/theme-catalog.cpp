#include "theme-catalog.h"
#include "common/bundled-themes.h"
#include "common/owned-directory.h"
#include "viewfinder-fonts.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace Aerial::Settings {
namespace {
QVariantMap bundledRow(const QString &name)
{
    QString title = QFileInfo(name).completeBaseName();
    if (name == "Windows7.qml") title = "Windows 7";
    if (name == "MaterialYou.qml") title = "Material You";
    return {{"name", name}, {"title", title}};
}

// The directory itself, or the closest one above it that still exists: that is
// where a missing directory is seen coming back.
QString existingDirectory(QString path)
{
    while (!QFileInfo(path).isDir() && path != "/") path = QFileInfo(path).absolutePath();
    return path;
}
}

ThemeCatalog::ThemeCatalog(Client::ServiceConnection &service, QObject *parent) : QObject(parent), service(service)
{
    connect(&service, &Client::ServiceConnection::changed, this, &ThemeCatalog::sample);
    connect(&watcher, &QFileSystemWatcher::directoryChanged, this, &ThemeCatalog::resample);
    connect(&watcher, &QFileSystemWatcher::fileChanged, this, &ThemeCatalog::resample);
    sample();
}

void ThemeCatalog::resample(const QString &path)
{
    // Remember notifications even while the service cannot supply a snapshot.
    // Directory events include same-name replacements and directory recreation.
    if (revisions.contains(path)) pendingFiles.insert(path);
    else pendingDirectory = true;
    sample();
}

ThemeCatalog::FileIdentity ThemeCatalog::fileIdentity(const struct stat &file)
{
    return {qint64(file.st_dev), qint64(file.st_ino), qint64(file.st_mode), file.st_size,
            file.st_mtim.tv_sec, file.st_mtim.tv_nsec, file.st_ctim.tv_sec, file.st_ctim.tv_nsec};
}

// Unlike a revision, this does not change when a notification arrives late.
QString ThemeCatalog::fileVersion(const FileIdentity &identity)
{
    QStringList parts;
    for (const auto part : identity) parts << QString::number(part);
    return parts.join('.');
}

ThemeCatalog::FileRevision ThemeCatalog::observeFile(const QString &path, const FileRevision &previous,
                                                     bool notified, quint64 &nextRevision)
{
    FileRevision observed;
    struct stat file{};
    if (::stat(QFile::encodeName(path).constData(), &file) == 0) observed.identity = fileIdentity(file);
    // A parent-directory event requests discovery, but does not identify a
    // changed entry. Compare the file itself, including same-name replacement.
    observed.revision = notified || !previous.revision || observed.identity != previous.identity
        ? ++nextRevision : previous.revision;
    return observed;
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

bool ThemeCatalog::removeUserTheme(const QString &name, const QString &version)
{
    if (!isInstalledBuiltin(name)) return false;
    OwnedDirectory themesDir(user);
    struct stat identity{};
    if (!themesDir.identity(name, identity)) return false;
    // Edited or replaced since the user was asked: keep it.
    const auto current = fileVersion(fileIdentity(identity));
    if (version != current) {
        resample();
        refreshVersion(name, current);
        return false;
    }
    themesDir.remove(name, identity);
    const bool applied = themesDir.lastMutation() != OwnedDirectory::Mutation::NotApplied;
    resample();
    return applied;
}

// Asking again must cover the file that is there now, even while the service
// cannot supply a snapshot. The revision, and so the preview, waits for one.
void ThemeCatalog::refreshVersion(const QString &name, const QString &version)
{
    for (auto &theme : themes) {
        auto row = theme.toMap();
        if (row.value("name") != name || !row.contains("version") || row.value("version") == version) continue;
        row["version"] = version;
        theme = row;
        emit changed();
        return;
    }
}

void ThemeCatalog::sample()
{
    if (!service.ready()) return;
    const auto paths = service.snapshot().properties.value("Paths").toMap();
    const auto bundleRoot = paths.value("bundle").toString(), config = paths.value("config").toString();
    if (bundleRoot.isEmpty() || config.isEmpty()) return;
    const bool bundleChanged = bundle != bundleRoot + "/Themes";
    const bool pathsChanged = bundleChanged || user != QFileInfo(config).absolutePath() + "/themes";
    if (!pathsChanged && pendingFiles.isEmpty() && !pendingDirectory) return;
    if (pathsChanged) revisions.clear();
    bundle = bundleRoot + "/Themes"; user = QFileInfo(config).absolutePath() + "/themes";
    if (bundleChanged) {
        fonts = readClockFontCatalogue(bundleRoot);
        emit clockFontsChanged();
    }
    // Watch before listing, so a file added in between still counts as a change.
    QStringList watches{existingDirectory(bundle), existingDirectory(user), existingDirectory(QFileInfo(user).absolutePath())};
    watches.removeDuplicates();
    for (const auto &path : watches) if (!watcher.directories().contains(path)) watcher.addPath(path);
    QMap<QString, QString> files;
    const auto installed = installedBundledThemes(bundleRoot);
    for (const auto &name : installed) files[name] = bundle;
    for (const auto &name : userThemeNames(QFileInfo(config).absolutePath())) files[name] = user;
    auto order = bundledThemeIds();
    for (const auto &name : files.keys()) if (!order.contains(name)) order << name;
    QVariantList next;
    QMap<QString, FileRevision> nextRevisions;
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
        const auto path = root + '/' + name;
        const auto observed = observeFile(path, revisions.value(path), pendingFiles.contains(path), nextRevision);
        nextRevisions.insert(path, observed);
        row["revision"] = QString::number(observed.revision);
        row["version"] = fileVersion(observed.identity);
        next << row;
        watches << path;
    }
    revisions = std::move(nextRevisions);
    pendingFiles.clear();
    pendingDirectory = false;
    const auto old = watcher.directories() + watcher.files();
    for (const auto &path : old) if (!watches.contains(path)) watcher.removePath(path);
    for (const auto &path : watches) if (!old.contains(path)) watcher.addPath(path);
    if (next != themes) {
        themes = next;
        emit changed();
    }
}
}
