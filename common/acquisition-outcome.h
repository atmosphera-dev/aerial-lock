#pragma once

#include <QString>
#include <QStringList>
#include <QtGlobal>

namespace Aerial {
enum class Outcome { Ready, Downloaded, CleanedUp, CatalogueChecked, CacheFull, Waiting,
                     StorageLimit, DiskFull, StorageError, StorageOff, ConfigInvalid, NoSources,
                     SourceIncompatible, SourceUntrusted, ConnectionFailed, VideoInvalid, UnknownFailure, Unrecognized };
enum class OutcomeSeverity { Normal, Info, Action };
enum class OutcomeAction { None, OpenDownloads, OpenCacheFolder, OpenSources, RetryCheck,
                           FetchAgain, OpenAbout, OpenConfiguration };

struct OutcomeText {
    OutcomeSeverity severity;
    bool activity;
    QString title, guidance, glyph;
    OutcomeAction action;
};

QString outcomeId(Outcome kind);
Outcome outcomeFromId(const QString &id);
QString outcomeSeverityId(OutcomeSeverity severity);
OutcomeText describeOutcome(Outcome kind, const QString &blocker = {}, const QString &name = {},
                            quint64 count = 0, bool catalogueChanged = false, bool refresh = false);
QString outcomeActionId(OutcomeAction action);
QString outcomeActionLabel(OutcomeAction action);
QStringList canonicalOutcomeScope(QStringList ids);
// Whether the outcome concerns the whole cache, whichever source met it. The
// scope alone cannot tell: a configured source may have the ID "cache".
bool cacheOutcome(Outcome kind);
}
