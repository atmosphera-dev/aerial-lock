#include "acquisition-outcome.h"

#include <QCoreApplication>
#include <QLocale>
#include <algorithm>
#include <array>

namespace Aerial {
namespace {
QString text(const char *value, int n = -1) { return QCoreApplication::translate("AcquisitionOutcome", value, nullptr, n); }
using S = OutcomeSeverity;
using A = OutcomeAction;
constexpr std::array ids{"ready", "downloaded", "cleaned-up", "catalogue-checked", "cache-full", "waiting",
                         "storage-limit", "disk-full", "storage-error", "storage-off", "config-invalid", "no-sources",
                         "source-incompatible", "source-untrusted", "connection-failed", "video-invalid", "unknown-failure"};
constexpr std::array actions{"", "open-downloads", "open-cache-folder", "open-sources", "retry-check",
                             "fetch-videos-again", "open-about", "open-configuration"};

QString waitTitle(const QString &reason)
{
    if (reason == "Paused") return text("Paused");
    if (reason == "Initializing") return text("Checking the network connection");
    if (reason == "Offline") return text("Offline");
    if (reason == "Metered") return text("Waiting for an unmetered connection");
    if (reason == "ConnectionTypeDisallowed") return text("Downloads aren't allowed on this connection");
    if (reason == "PowerDisallowed") return text("Downloads aren't allowed on this power source");
    if (reason == "PlaybackProtected") return text("Videos in use can't be replaced yet");
    if (reason == "Backoff" || reason == "Timeout" || reason == "TransportError" || reason == "HttpError"
        || reason == "TransferFailed" || reason == "StorageError") return text("Waiting before trying again");
    return text("Waiting");
}
}

QString outcomeId(Outcome kind) { return kind == Outcome::Unrecognized ? QString() : QString::fromLatin1(ids.at(size_t(kind))); }
Outcome outcomeFromId(const QString &id)
{
    for (size_t i = 0; i < ids.size(); ++i) if (id == QLatin1String(ids[i])) return Outcome(i);
    return id.isEmpty() ? Outcome::Ready : Outcome::Unrecognized;
}
QString outcomeSeverityId(OutcomeSeverity severity)
{
    switch (severity) {
    case S::Normal: return "normal";
    case S::Info: return "info";
    case S::Action: return "action";
    }
    return "normal";
}
QString outcomeActionId(OutcomeAction action) { return QString::fromLatin1(actions.at(size_t(action))); }
QString outcomeActionLabel(OutcomeAction action)
{
    switch (action) {
    case A::OpenDownloads: return text("Open Downloads");
    case A::OpenCacheFolder: return text("Open Cache Folder");
    case A::OpenSources: return text("Open Sources");
    case A::RetryCheck: return text("Retry check");
    case A::FetchAgain: return text("Fetch videos again");
    case A::OpenConfiguration:
    case A::OpenAbout: return text("Open About");
    case A::None: return {};
    }
    return {};
}

QStringList canonicalOutcomeScope(QStringList ids)
{
    ids.removeAll(QString());
    ids.removeDuplicates();
    std::sort(ids.begin(), ids.end());
    return ids.isEmpty() ? QStringList{"cache"} : ids;
}

bool cacheOutcome(Outcome kind)
{
    return kind == Outcome::DiskFull || kind == Outcome::StorageError || kind == Outcome::StorageLimit
        || kind == Outcome::CacheFull || kind == Outcome::StorageOff;
}

OutcomeText describeOutcome(Outcome kind, const QString &blocker, const QString &name,
                            quint64 count, bool catalogueChanged, bool refresh)
{
    const auto n = QLocale().toString(count);
    const bool single = count == 1;
    switch (kind) {
    case Outcome::Ready:
        return {S::Normal, false, text("Up to date"), {}, "check", A::None};
    case Outcome::Downloaded:
        return {S::Normal, count > 0, single ? text("Downloaded one video") : text("Downloaded %1 videos").arg(n), {}, "download", A::None};
    case Outcome::CleanedUp:
        return {S::Normal, count > 0, single ? text("Cleaned up one video") : text("Cleaned up %1 videos").arg(n), {}, "trash-2", A::None};
    case Outcome::CatalogueChecked:
        return {S::Info, true, name.isEmpty() ? text("Checked sources") : text("Checked %1").arg(name),
                catalogueChanged ? text("Catalogue updated") : text("No new videos"), "refresh-cw", A::None};
    case Outcome::CacheFull:
        return {S::Normal, false, text("Storage full: %1 videos ready").arg(n), {}, "check", A::None};
    case Outcome::Waiting:
        return {S::Info, false, waitTitle(blocker), {}, "clock", A::None};
    case Outcome::StorageLimit:
        return {S::Action, true, text("Video storage limit reached"),
                blocker == "CacheTooSmall"
                    ? text("Raise the video storage limit or select a lower download quality.")
                    : text("Raise the video storage limit or use Clean up."), "circle-alert", A::OpenDownloads};
    case Outcome::DiskFull:
        return {S::Action, true, text("The video cache drive is full"),
                text("Free space on the drive holding the video cache. Raising the storage limit won't free disk space."),
                "circle-alert", A::OpenCacheFolder};
    case Outcome::StorageError:
        return {S::Action, true, text("Cache needs attention"),
                text("Check that the cache drive is mounted and the folder is writable, then try again."),
                "circle-alert", A::OpenCacheFolder};
    case Outcome::StorageOff:
        return {S::Action, true, blocker == "NoAllowedResolution" ? text("No download quality selected") : text("Video storage is off"),
                text("Turn storage on or select a supported download quality."), "circle-alert", A::OpenDownloads};
    case Outcome::ConfigInvalid:
        return {S::Action, true, text("Settings need attention"), text("Review the invalid setting, then try again."),
                "circle-alert", A::OpenConfiguration};
    case Outcome::NoSources:
    case Outcome::SourceIncompatible:
        return {S::Action, true, kind == Outcome::NoSources ? text("No online sources enabled") : text("A source can't be used"),
                text("Enable a source or correct its address or video list."), "circle-alert", A::OpenSources};
    case Outcome::SourceUntrusted:
        return {S::Action, true, text("Couldn't connect securely"),
                text("Check the source address and system clock. Use a trusted source; don't bypass certificate or address checks."),
                "circle-alert", A::OpenSources};
    case Outcome::ConnectionFailed:
        return {S::Action, true, text("Couldn't reach the source"),
                text("Check your connection and try the operation again."), "circle-alert", refresh ? A::RetryCheck : A::FetchAgain};
    case Outcome::VideoInvalid:
        return {S::Action, true, text("Couldn't use the downloaded video"),
                text("Try another video or source. If the same video repeatedly fails, report it."), "circle-alert", A::OpenSources};
    case Outcome::UnknownFailure:
        return {S::Action, true, text("The operation couldn't finish"),
                 text("Review the service details and provide feedback if it happens again."), "circle-alert", A::OpenAbout};
    case Outcome::Unrecognized:
        return {S::Info, false, text("Unknown outcome"), {}, "history", A::None};
    }
    return {};
}
}
