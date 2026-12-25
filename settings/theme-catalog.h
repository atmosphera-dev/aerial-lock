#pragma once
#include "common/client/service-connection.h"
#include <QFileSystemWatcher>
#include <QSet>
#include <array>
#include <sys/stat.h>

namespace Aerial::Settings {
class ThemeCatalog : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(QVariantList clockFonts READ clockFonts NOTIFY clockFontsChanged)
public:
    explicit ThemeCatalog(Client::ServiceConnection &service, QObject *parent = nullptr);
    QVariantList rows() const { return themes; }
    QVariantList clockFonts() const { return fonts; }
    bool copyBuiltinTheme(const QString &name);
    // Deletes the copy only while it is still the version its row showed.
    bool removeUserTheme(const QString &name, const QString &version);
signals:
    void changed();
    void clockFontsChanged();
private:
    using FileIdentity = std::array<qint64, 8>;
    struct FileRevision {
        FileIdentity identity{};
        quint64 revision = 0;
    };
    static FileIdentity fileIdentity(const struct stat &file);
    static QString fileVersion(const FileIdentity &identity);
    static FileRevision observeFile(const QString &path, const FileRevision &previous, bool notified,
                                    quint64 &nextRevision);
    bool isInstalledBuiltin(const QString &name) const;
    void refreshVersion(const QString &name, const QString &version);
    void resample(const QString &path = {});
    void sample();
    Client::ServiceConnection &service;
    QFileSystemWatcher watcher;
    QVariantList themes, fonts;
    QString bundle, user;
    QMap<QString, FileRevision> revisions;
    QSet<QString> pendingFiles;
    bool pendingDirectory = false;
    quint64 nextRevision = 0;
};
}
