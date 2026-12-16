#include "decode-warning.h"
#include "common/owned-directory.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSet>
#include <algorithm>

namespace Aerial::Settings {
namespace {
const QString receiptName = QStringLiteral("last-decode.json");
const QString dismissalName = QStringLiteral("settings-decode-dismissed.json");

QJsonObject decodeRecord(const OwnedDirectory &state, const QString &name)
{
    const auto object = QJsonDocument::fromJson(state.read(name, 4096)).object();
    if (object.value("observedAt").toInteger() <= 0 || object.value("codec").toString().isEmpty()
            || object.value("hwdecCurrent").toString().isEmpty())
        return {};
    return {{"observedAt", object.value("observedAt")}, {"codec", object.value("codec")},
        {"hwdecCurrent", object.value("hwdecCurrent")}};
}

bool changedDecode(const QJsonObject &receipt, const QJsonObject &dismissal)
{
    return receipt.value("observedAt").toInteger() > dismissal.value("observedAt").toInteger()
        && (receipt.value("codec") != dismissal.value("codec")
            || receipt.value("hwdecCurrent") != dismissal.value("hwdecCurrent"));
}

qint64 changedAt(const QString &path, bool packageFile)
{
    const QFileInfo file(path);
    if (!file.isFile()) return 0;
    const auto change = file.metadataChangeTime();
    return packageFile && change.isValid()
        ? std::max(file.lastModified(), change).toMSecsSinceEpoch() : file.lastModified().toMSecsSinceEpoch();
}
} // namespace

DecodeWarning::DecodeWarning(ConfigPaths paths) : m_paths(std::move(paths))
{
    connect(&m_watch, &QFileSystemWatcher::directoryChanged, this, &DecodeWarning::refresh);
    connect(&m_watch, &QFileSystemWatcher::fileChanged, this, &DecodeWarning::refresh);
    refresh();
}

void DecodeWarning::watchPaths()
{
    // Watch existing parents as well as files so atomic replacements and the
    // first creation of the state/config directory both get picked up.
    QSet<QString> wanted;
    for (const auto &path : {m_paths.state + '/' + receiptName, m_paths.state + '/' + dismissalName,
                            m_paths.config, m_paths.bundle + "/VERSION", QCoreApplication::applicationFilePath()}) {
        const QFileInfo info(path);
        if (info.isFile()) wanted.insert(path);
        auto parent = info.absolutePath();
        while (parent != "/" && !QFileInfo(parent).isDir()) parent = QFileInfo(parent).absolutePath();
        if (parent != "/" && QFileInfo(parent).isDir()) wanted.insert(parent);
    }
    const auto watched = m_watch.files() + m_watch.directories();
    const QSet<QString> current(watched.cbegin(), watched.cend());
    const auto removed = (current - wanted).values();
    const auto added = (wanted - current).values();
    if (!removed.isEmpty()) m_watch.removePaths(removed);
    if (!added.isEmpty()) m_watch.addPaths(added);
}

void DecodeWarning::refresh()
{
    watchPaths();
    const OwnedDirectory state(m_paths.state);
    const auto receipt = decodeRecord(state, receiptName);
    auto dismissal = decodeRecord(state, dismissalName);
    if (!dismissal.isEmpty() && changedDecode(receipt, dismissal)) {
        struct stat expected{};
        if (state.identity(dismissalName, expected)) state.remove(dismissalName, expected);
        dismissal = {};
    }
    const auto freshSince = std::max({changedAt(m_paths.config, false), changedAt(m_paths.bundle + "/VERSION", true),
        changedAt(QCoreApplication::applicationFilePath(), true)});
    const bool failedDismissal = !m_error.isEmpty() && !changedDecode(receipt, m_current);
    m_current = receipt;
    const bool next = receipt.value("hwdecCurrent").toString() == "no"
        && receipt.value("observedAt").toInteger() >= freshSince && (dismissal.isEmpty() || failedDismissal);
    const bool clearError = !m_error.isEmpty() && (!next || !failedDismissal);
    if (clearError) m_error.clear();
    if (m_visible != next || clearError) {
        m_visible = next;
        emit changed();
    }
}

void DecodeWarning::dismiss()
{
    if (!m_visible) return;
    const OwnedDirectory state(m_paths.state, true);
    if (!state.replace(dismissalName, QJsonDocument(m_current).toJson(QJsonDocument::Compact))) {
        const auto failure = tr("Couldn't dismiss the warning. Check that the state folder is writable, then try again.");
        if (m_error != failure) {
            m_error = failure;
            emit changed();
        }
        return;
    }
    const bool clearedError = !m_error.isEmpty();
    m_error.clear();
    refresh();
    // A newer receipt can keep the banner visible, so refresh may not notify.
    if (clearedError && m_visible) emit changed();
}
} // namespace Aerial::Settings
