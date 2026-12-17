#include "owned-directory.h"

#include <QDir>
#include <QFile>
#include <QUuid>
#include <dirent.h>
#include <fcntl.h>
#include <limits>
#include <sys/statvfs.h>
#include <unistd.h>

namespace Aerial {
namespace {
bool ownedFile(const struct stat &st)
{
    return S_ISREG(st.st_mode) && st.st_uid == getuid() && st.st_nlink == 1;
}

bool ownedDirectory(const struct stat &st)
{
    return S_ISDIR(st.st_mode) && st.st_uid == getuid() && !(st.st_mode & 0022);
}
}

struct OwnedDirectory::Scan::Cursor {
    DIR *dir;
    QString prefix;
    std::unique_ptr<Cursor> parent;
    ~Cursor() { closedir(dir); }
};

OwnedDirectory::Scan::Scan(int fd, Watch watch) : watch(std::move(watch))
{
    push(openat(fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC), {});
}

OwnedDirectory::Scan::~Scan() = default;

bool OwnedDirectory::Scan::push(int fd, const QString &prefix)
{
    if (fd < 0) return false;
    struct stat st{};
    DIR *dir = !fstat(fd, &st) && ownedDirectory(st) && (!watch || watch(prefix, fd)) ? fdopendir(fd) : nullptr;
    if (!dir) { close(fd); return false; }
    cursor.reset(new Cursor{dir, prefix, std::move(cursor)});
    return true;
}

OwnedDirectory::Scan::Result OwnedDirectory::Scan::advance(int entries, const std::function<bool(const QString &, const struct stat &)> &file)
{
    if (!cursor) return Result::Unsafe;
    while (cursor && entries-- > 0) {
        errno = 0;
        const auto *entry = readdir(cursor->dir);
        if (!entry) {
            if (errno) return Result::Unsafe;
            auto parent = std::move(cursor->parent);
            cursor = std::move(parent);
            continue;
        }
        const QByteArray name(entry->d_name);
        if (name == "." || name == "..") continue;
        struct stat st{};
        const int fd = dirfd(cursor->dir);
        const auto decoded = QFile::decodeName(name);
        const auto relative = cursor->prefix + decoded;
        if (QFile::encodeName(decoded) != name || fstatat(fd, name.constData(), &st, AT_SYMLINK_NOFOLLOW)) return Result::Unsafe;
        if (S_ISDIR(st.st_mode)) {
            const int child = openat(fd, name.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (!push(child, relative + '/')) return Result::Unsafe;
        } else if (!ownedFile(st) || !file(relative, st)) return Result::Unsafe;
    }
    return cursor ? Result::More : Result::Done;
}

OwnedDirectory::OwnedDirectory(const QString &path, bool create) : root(QDir::cleanPath(path))
{
    if (!path.startsWith('/') || path.contains(QChar(0))) return;
    int current = ::open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    const auto parts = root.split('/', Qt::SkipEmptyParts);
    for (const auto &part : parts) {
        if (current < 0 || part == "." || part == "..") { if (current >= 0) close(current); return; }
        const auto name = QFile::encodeName(part);
        if (create) {
            const int made = mkdirat(current, name.constData(), 0700);
            // EEXIST may be a retry after an earlier failed synchronization.
            if ((made && errno != EEXIST) || fsync(current)) { close(current); return; }
        }
        const int next = openat(current, name.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        close(current);
        current = next;
    }
    struct stat st{};
    if (current < 0) return;
    if (fstat(current, &st) || st.st_uid != getuid() || (st.st_mode & 0022)) { close(current); return; }
    fd = current;
}

OwnedDirectory::~OwnedDirectory() { if (fd >= 0) close(fd); }

int OwnedDirectory::parent(const QString &relative, bool create, QByteArray &name) const
{
    errno = EINVAL;
    if (fd < 0 || relative.isEmpty() || relative.startsWith('/') || relative.contains(QChar(0))) return -1;
    const auto parts = relative.split('/');
    for (const auto &part : parts) if (part.isEmpty() || part == "." || part == "..") return -1;
    int current = fcntl(fd, F_DUPFD_CLOEXEC, 3);
    for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
        const auto component = QFile::encodeName(parts[i]);
        if (create) {
            const int made = mkdirat(current, component.constData(), 0700);
            if ((made && errno != EEXIST) || fsync(current)) { close(current); return -1; }
        }
        const int next = openat(current, component.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        const auto error = errno;
        close(current);
        errno = error;
        if (next < 0) return -1;
        struct stat st{};
        if (fstat(next, &st) || !ownedDirectory(st)) { close(next); errno = EACCES; return -1; }
        current = next;
    }
    name = QFile::encodeName(parts.last());
    return current;
}

int OwnedDirectory::open(const QString &relative, int flags, bool createParents) const
{
    QByteArray name;
    const int dir = parent(relative, createParents, name);
    if (dir < 0) return -1;
    // O_TRUNC is delayed until after link/ownership checks.
    const int file = openat(dir, name.constData(), (flags & ~O_TRUNC) | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0600);
    close(dir);
    if (file < 0) return -1;
    struct stat st{};
    if (fstat(file, &st) || !ownedFile(st) || ((flags & O_TRUNC) && ftruncate(file, 0))) { close(file); return -1; }
    return file;
}

QByteArray OwnedDirectory::read(const QString &relative, qint64 maximum, bool *ok) const
{
    if (ok) *ok = false;
    const int file = open(relative, O_RDONLY);
    if (file < 0) return {};
    QFile input;
    if (!input.open(file, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) { close(file); return {}; }
    if (input.size() > maximum) return {};
    const auto bytes = input.read(maximum + 1);
    if (bytes.size() > maximum || input.error() != QFileDevice::NoError) return {};
    if (ok) *ok = true;
    return bytes;
}

bool OwnedDirectory::replace(const QString &relative, const QByteArray &bytes) const
{
    return publish(relative, bytes, true);
}

bool OwnedDirectory::createFile(const QString &relative, const QByteArray &bytes) const
{
    return publish(relative, bytes, false);
}

bool OwnedDirectory::publish(const QString &relative, const QByteArray &bytes, bool overwrite) const
{
    mutation = Mutation::NotApplied;
    QByteArray name;
    const int dir = parent(relative, true, name);
    if (dir < 0) return false;
    struct stat before{};
    const bool exists = fstatat(dir, name.constData(), &before, AT_SYMLINK_NOFOLLOW) == 0;
    if (exists && (!overwrite || !S_ISREG(before.st_mode) || before.st_uid != getuid() || before.st_nlink != 1)) { close(dir); return false; }
    const auto temporary = ".write-" + QUuid::createUuid().toByteArray(QUuid::Id128);
    const int file = openat(dir, temporary.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (file < 0) { close(dir); return false; }
    qsizetype offset = 0;
    while (offset < bytes.size()) {
        const auto count = ::write(file, bytes.constData() + offset, bytes.size() - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) break;
        offset += count;
    }
    const bool synced = offset == bytes.size() && fsync(file) == 0;
    close(file);
    const bool applied = synced && (overwrite ? renameat(dir, temporary.constData(), dir, name.constData())
                                              : renameat2(dir, temporary.constData(), dir, name.constData(), RENAME_NOREPLACE)) == 0;
    if (!applied) unlinkat(dir, temporary.constData(), 0);
    else mutation = fsync(dir) == 0 ? Mutation::Durable : Mutation::Unsynchronized;
    close(dir);
    return mutation == Mutation::Durable;
}

bool OwnedDirectory::same(const struct stat &a, const struct stat &b)
{
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino && a.st_uid == b.st_uid
        && a.st_size == b.st_size && a.st_mtim.tv_sec == b.st_mtim.tv_sec && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec;
}

bool OwnedDirectory::identity(const QString &relative, struct stat &out) const
{
    const int file = open(relative, O_RDONLY);
    if (file < 0) return false;
    const bool ok = fstat(file, &out) == 0;
    close(file);
    return ok;
}

bool OwnedDirectory::remove(const QString &relative, const struct stat &expected) const
{
    mutation = Mutation::NotApplied;
    QByteArray name;
    const int dir = parent(relative, false, name);
    if (dir < 0) return false;
    struct stat current{};
    const bool ok = fstatat(dir, name.constData(), &current, AT_SYMLINK_NOFOLLOW) == 0
        && S_ISREG(current.st_mode) && current.st_uid == getuid() && current.st_nlink == 1
        && same(current, expected) && unlinkat(dir, name.constData(), 0) == 0;
    if (ok) mutation = fsync(dir) == 0 ? Mutation::Durable : Mutation::Unsynchronized;
    close(dir);
    return mutation == Mutation::Durable;
}

bool OwnedDirectory::rename(const QString &from, const QString &to, const struct stat *expected) const
{
    mutation = Mutation::NotApplied;
    QByteArray source, destination;
    const int a = parent(from, false, source), b = parent(to, true, destination);
    struct stat st{};
    const bool ok = a >= 0 && b >= 0 && fstatat(a, source.constData(), &st, AT_SYMLINK_NOFOLLOW) == 0
        && ownedFile(st) && (!expected || same(st, *expected))
        && renameat2(a, source.constData(), b, destination.constData(), RENAME_NOREPLACE) == 0;
    if (ok) {
        const bool sourceSynced = fsync(a) == 0;
        const bool destinationSynced = fsync(b) == 0;
        mutation = sourceSynced && destinationSynced ? Mutation::Durable : Mutation::Unsynchronized;
    }
    if (a >= 0) close(a);
    if (b >= 0) close(b);
    return mutation == Mutation::Durable;
}

bool OwnedDirectory::synchronizeParent(const QString &relative) const
{
    QByteArray name;
    const int dir = parent(relative, false, name);
    if (dir < 0) return false;
    const bool ok = fsync(dir) == 0;
    close(dir);
    return ok;
}

OwnedDirectory::Entry OwnedDirectory::inspect(const QString &relative, struct stat &out) const
{
    QByteArray name;
    const int dir = parent(relative, false, name);
    if (dir < 0) return errno == ENOENT ? Entry::Absent : Entry::Unsafe;
    const int result = fstatat(dir, name.constData(), &out, AT_SYMLINK_NOFOLLOW);
    const auto error = errno;
    close(dir);
    if (result) return error == ENOENT ? Entry::Absent : Entry::Unsafe;
    return ownedFile(out) ? Entry::File : Entry::Unsafe;
}

bool OwnedDirectory::ensureDirectory(const QString &relative) const
{
    QByteArray name;
    const int dir = parent(relative + "/entry", true, name);
    if (dir < 0) return false;
    close(dir);
    return true;
}

bool OwnedDirectory::attached() const
{
    const OwnedDirectory current(root);
    struct stat a{}, b{};
    return current.valid() && !fstat(fd, &a) && !fstat(current.fd, &b) && a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

std::unique_ptr<OwnedDirectory::Scan> OwnedDirectory::scan(Scan::Watch watch) const
{
    return std::unique_ptr<Scan>(new Scan(fd, std::move(watch)));
}

SpaceInfo OwnedDirectory::spaceInfo() const
{
    struct statvfs st{};
    if (fd < 0 || fstatvfs(fd, &st)) return {};
    const quint64 unit = st.f_frsize ? st.f_frsize : st.f_bsize;
    if (!unit) return {};
    const auto maximum = std::numeric_limits<quint64>::max();
    return {st.f_bavail > maximum / unit ? maximum : quint64(st.f_bavail) * unit, unit, true};
}

quint64 OwnedDirectory::available() const { return spaceInfo().available; }
}
