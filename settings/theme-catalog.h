#pragma once
#include "common/client/service-connection.h"
#include <QFileSystemWatcher>

namespace Aerial::Settings {
class ThemeCatalog : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(QVariantList bundledRows READ bundledRows NOTIFY changed)
    Q_PROPERTY(QVariantList clockFonts READ clockFonts NOTIFY clockFontsChanged)
public:
    explicit ThemeCatalog(Client::ServiceConnection &service, QObject *parent = nullptr);
    QVariantList rows() const { return themes; }
    QVariantList bundledRows() const { return bundledThemes; }
    QVariantList clockFonts() const { return fonts; }
    bool copyBuiltinTheme(const QString &name);
    bool removeUserTheme(const QString &name);
signals:
    void changed();
    void clockFontsChanged();
private:
    bool isInstalledBuiltin(const QString &name) const;
    void resample(const QString &path = {});
    void sample();
    Client::ServiceConnection &service;
    QFileSystemWatcher watcher;
    QVariantList themes, bundledThemes, fonts;
    QString bundle, user;
    QMap<QString, quint64> revisions;
    quint64 nextRevision = 0;
};
}
