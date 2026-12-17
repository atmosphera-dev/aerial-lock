#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>
#include <sys/stat.h>

namespace Aerial {
struct SpaceInfo { quint64 available = 0; quint64 unit = 0; bool valid = false; };

// Directory-FD relative access. Never follow symlinks, including in parent
// components, and never adopt multiply-linked or foreign-owned files.
class OwnedDirectory {
public:
    enum class Mutation { NotApplied, Unsynchronized, Durable };
    enum class Entry { Absent, Unsafe, File };
    class Scan {
    public:
        enum class Result { More, Done, Unsafe };
        ~Scan();
        Result advance(int entries, const std::function<bool(const QString &, const struct stat &)> &file);
    private:
        friend class OwnedDirectory;
        struct Cursor;
        using Watch = std::function<bool(const QString &, int)>;
        Scan(int fd, Watch watch);
        bool push(int fd, const QString &prefix);
        std::unique_ptr<Cursor> cursor;
        Watch watch;
    };
    explicit OwnedDirectory(const QString &path, bool create = false);
    ~OwnedDirectory();
    OwnedDirectory(const OwnedDirectory &) = delete;
    OwnedDirectory &operator=(const OwnedDirectory &) = delete;
    bool valid() const { return fd >= 0; }
    QString path() const { return root; }
    int open(const QString &relative, int flags, bool createParents = false) const;
    QByteArray read(const QString &relative, qint64 maximum, bool *ok = nullptr) const;
    bool replace(const QString &relative, const QByteArray &bytes) const;
    bool createFile(const QString &relative, const QByteArray &bytes) const;
    bool remove(const QString &relative, const struct stat &expected) const;
    bool rename(const QString &from, const QString &to, const struct stat *expected = nullptr) const;
    Mutation lastMutation() const { return mutation; }
    bool synchronizeParent(const QString &relative) const;
    bool identity(const QString &relative, struct stat &out) const;
    Entry inspect(const QString &relative, struct stat &out) const;
    bool ensureDirectory(const QString &relative) const;
    bool attached() const;
    std::unique_ptr<Scan> scan(Scan::Watch watch = {}) const;
    SpaceInfo spaceInfo() const;
    quint64 available() const;
    static bool same(const struct stat &a, const struct stat &b);
private:
    bool publish(const QString &relative, const QByteArray &bytes, bool overwrite) const;
    int parent(const QString &relative, bool create, QByteArray &name) const;
    QString root;
    int fd = -1;
    mutable Mutation mutation = Mutation::NotApplied;
};
}
