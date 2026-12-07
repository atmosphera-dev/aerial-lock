#include "sources-controller.h"
#include "common/acquisition-outcome.h"
#include <algorithm>
#include "service-text.h"
#include "portal-client.h"
#include <QJsonDocument>
#include <QUrl>
#include <QUuid>
#include <QFileInfo>
#include <QSet>

namespace Aerial::Settings {
namespace {
int indexOf(const QJsonArray &array, const QString &id)
{
    for (int i = 0; i < array.size(); ++i) if (array[i].toObject().value("id").toString() == id) return i;
    return -1;
}
bool changedSource(const QJsonArray &before, const QJsonArray &after, const QString &id)
{
    const int oldIndex = indexOf(before, id), newIndex = indexOf(after, id);
    return oldIndex != newIndex || (oldIndex >= 0 && before[oldIndex] != after[newIndex]);
}
}
QVariant SourceRows::data(const QModelIndex &index, int role) const
{
    return index.isValid() && index.row() >= 0 && index.row() < entries.size() && role == Qt::UserRole ? entries[index.row()] : QVariant();
}
void SourceRows::synchronize(const QVariantList &next)
{
    const auto id = [](const QVariant &entry) { return entry.toMap().value("id").toString(); };
    QSet<QString> retained;
    for (const auto &entry : next) retained.insert(id(entry));
    for (int i = entries.size() - 1; i >= 0; --i) if (!retained.contains(id(entries[i]))) {
        beginRemoveRows({}, i, i); entries.removeAt(i); endRemoveRows();
    }
    for (int i = 0; i < next.size(); ++i) {
        int at = i;
        while (at < entries.size() && id(entries[at]) != id(next[i])) ++at;
        if (at == entries.size()) {
            beginInsertRows({}, i, i); entries.insert(i, next[i]); endInsertRows();
        } else {
            if (at != i) { beginMoveRows({}, at, at, {}, i); entries.move(at, i); endMoveRows(); }
            if (entries[i] != next[i]) { entries[i] = next[i]; emit dataChanged(index(i), index(i), {Qt::UserRole}); }
        }
    }
}
SourcesController::SourcesController(Client::ServiceConnection &service, PortalClient &portal, QObject *parent) : QObject(parent), service(service), portal(portal)
{
    connect(&portal, &PortalClient::finished, this, [this](quint64 id, const QString &path, bool cancelled, const QString &error) {
        if (id != chooser) return;
        chooser = 0;
        if (!opened || cancelled) return;
        if (!error.isEmpty()) { problem = error; emit changed(); }
        else field("source", path);
    });
    connect(&service, &Client::ServiceConnection::changed, this, &SourcesController::updateRows);
    connect(&service, &Client::ServiceConnection::mutationFinished, this, [this](quint64 id, const QVariant &, const QString &error) {
        if (id == refresh) { refresh = 0; actionProblem = error.isEmpty() ? QString() : error.endsWith(".AcceptedResultUnavailable")
            ? "The previous service accepted the retry. Check Recent activity before trying again." : "Couldn't check this source. Try again."; emit changed(); }
    });
    shown = computeRows();
    stableRows.synchronize(shown);
}
QJsonArray SourcesController::sources() const
{
    auto array = pending ? attempted : editBase().effective.toArray();
    for (int i = 0; i < array.size(); ++i) { auto item = array[i].toObject(); item.remove("safeName"); array[i] = item; }
    return array;
}
EditBase SourcesController::editBase() const
{
    return {service.snapshot().user.value("sources"), service.snapshot().effective.value("sources")};
}
void SourcesController::bindEdits(Submit submit) { submitEdit = std::move(submit); }
void SourcesController::projectEdit(const QVariantMap &projection)
{
    pending = projection.value("pending").toBool();
    editError = projection.value("error").toString();
    attempted = QJsonArray::fromVariantList(projection.value("value").toList());
    if (savingSheet && !pending) {
        savingSheet = false;
        if (editError.isEmpty()) { opened = false; fields = {}; captured = {}; emit sheetOpenChanged(); }
        else problem = editError;
    }
    updateRows();
}
void SourcesController::updateRows()
{
    auto next = computeRows();
    if (next != shown) { shown = std::move(next); stableRows.synchronize(shown); emit rowsChanged(); }
    emit changed();
}
QString SourcesController::checkReason() const
{
    if (!service.ready()) return "Service is reconnecting.";
    return service.sourcesFresh() ? QString() : "Source status is not up to date.";
}
QString SourcesController::error() const
{
    if (!problem.isEmpty()) return problem;
    if (!editError.isEmpty() && indexOf(sources(), target) < 0) return editError;
    return actionProblem;
}
QVariantList SourcesController::computeRows() const
{
    QVariantList result;
    QMap<QString, QString> localPaths;
    const auto configured = sources();
    for (const auto &entry : configured) { const auto item = entry.toObject(); localPaths[item.value("id").toString()] = item.value("source").toString(); }
    auto entries = service.snapshot().sources;
    if (pending || !service.snapshot().sourcesCurrent) {
        QMap<QString, QVariantMap> facts;
        for (const auto &entry : entries) facts[entry.toMap().value("id").toString()] = entry.toMap();
        entries.clear();
        const auto before = intentBase.effective.toArray();
        auto display = configured;
        if (pending) for (int i = 0; i < before.size(); ++i) {
            const auto id = before[i].toObject().value("id").toString();
            if (indexOf(configured, id) < 0) display.insert(qMin(i, display.size()), before[i]);
        }
        for (const auto &entry : display) {
            const auto item = entry.toObject();
            const auto id = item.value("id").toString();
            auto row = facts.value(id);
            for (const auto &key : {"id", "type", "name", "enabled"})
                row[key] = item.value(key).toVariant();
            if (!item.contains("enabled")) row["enabled"] = true;
            if (!row.contains("readyClips")) row["readyClips"] = 0;
            entries << row;
        }
    }
    for (const auto &entry : entries) {
        auto row = entry.toMap();
        const auto type = row.value("type").toString();
        const bool remote = type == "apple" || type == "community";
        const auto error = row.value("errorCode").toString();
        QString description = type == "apple" ? "Apple aerials" : type == "community" ? "Community pack" : type == "folder" ? "Folder" : "Video file";
        if (remote) {
            description += ", " + row.value("readyClips").toString() + " downloaded";
            if (row.value("activeDownloads").toUInt()) description += ", " + row.value("activeDownloads").toString() + " downloading";
        } else {
            const auto id = row.value("id").toString();
            if (localPaths.contains(id)) description += ", " + localPaths.value(id);
        }
        const auto outcome = ServiceText::classify(error);
        const bool classified = !row.value("outcome").toString().isEmpty();
        const auto descriptor = describeOutcome(outcomeFromId(row.value("outcome").toString()), error, {}, 0, false, true);
        const bool failing = row.value("enabled", true).toBool()
            && (classified ? descriptor.severity == OutcomeSeverity::Action : ServiceText::isProblem(outcome));
        if (failing) description = classified ? descriptor.title : ServiceText::reason(error);
        row["description"] = description; row["canRetry"] = remote && failing && outcome != ServiceText::Outcome::Storage; row["problem"] = failing;
        row["pathDetail"] = !remote && !failing && localPaths.contains(row.value("id").toString());
        row["canMoveUp"] = !result.isEmpty(); row["canMoveDown"] = result.size() + 1 < entries.size();
        const auto id = row.value("id").toString();
        const bool affected = id == target || changedSource(intentBase.effective.toArray(), attempted, id);
        row["pending"] = pending && affected;
        row["editError"] = affected ? editError : QString();
        row["removing"] = pending && affected && indexOf(configured, id) < 0;
        row["glyph"] = type == "apple" ? "tv" : type == "folder" ? "folder" : type == "file" ? "movie" : "world";
        result << row;
    }
    return result;
}
bool SourcesController::appleAvailable() const
{
    for (const auto &entry : sources()) if (entry.toObject().value("type") == "apple") return false;
    return !service.snapshot().properties.value("DefaultSources").toList().isEmpty();
}
QVariantMap SourcesController::draft() const
{
    auto result = fields.toVariantMap();
    result["editing"] = !editing.isEmpty(); result["pending"] = savingSheet;
    result["error"] = problem;
    QVariantList qualities{QVariantMap{{"label", "Same as Downloads"}, {"value", 0}},
        QVariantMap{{"label", "1080p"}, {"value", 1080}}, QVariantMap{{"label", "4K"}, {"value", 2160}}};
    const int quality = fields.value("maxResolution").toInt();
    if (quality && quality != 1080 && quality != 2160) qualities.append(QVariantMap{{"label", QString::number(quality) + "p"}, {"value", quality}});
    result["qualityChoices"] = qualities;
    result["qualitySelected"] = !quality ? 0 : quality == 1080 ? 1 : quality == 2160 ? 2 : 3;
    result["qualityInherited"] = !fields.contains("maxResolution");
    return result;
}
void SourcesController::begin(const QString &id)
{
    if (busy() || savingSheet) return;
    const auto next = sources(); const auto i = indexOf(next, id);
    if (!id.isEmpty() && i < 0) return;
    captured = next; capturedBase = editBase(); editing = id;
    fields = i < 0 ? QJsonObject{{"type", "community"}, {"name", ""}, {"source", ""}, {"id", QUuid::createUuid().toString(QUuid::WithoutBraces)}} : captured[i].toObject();
    problem.clear();
    if (!opened) { opened = true; emit sheetOpenChanged(); }
    emit changed();
}
void SourcesController::field(const QString &key, const QVariant &value)
{
    if (!opened || savingSheet || !QStringList{"name", "source", "type", "maxResolution"}.contains(key)) return;
    if (key == "type" && chooser) { const auto id = chooser; chooser = 0; portal.cancel(id); }
    if (key == "type" && value.toString() == "defaultApple") {
        if (!appleAvailable() || !editing.isEmpty() || fields.value("type") == "apple") return;
        const auto defaults = service.snapshot().properties.value("DefaultSources").toList();
        for (const auto &entry : defaults) {
            const auto item = QJsonObject::fromVariantMap(entry.toMap());
            if (item.value("type") == "apple") {
                const auto generated = fields.value("id"); fields = item; fields.remove("safeName");
                if (indexOf(sources(), fields.value("id").toString()) >= 0) fields["id"] = generated;
                break;
            }
        }
    } else if (key == "maxResolution" && (!value.isValid() || value.toInt() == 0)) fields.remove(key);
    else fields[key] = QJsonValue::fromVariant(value);
    problem.clear(); emit changed();
}
void SourcesController::dismiss()
{
    if (savingSheet || (!opened && !chooser)) return;
    const bool wasOpen = opened;
    opened = false;
    if (chooser) { const auto id = chooser; chooser = 0; portal.cancel(id); }
    fields = {}; captured = {}; problem.clear();
    if (wasOpen) emit sheetOpenChanged();
    emit changed();
}
void SourcesController::choosePath()
{
    if (!opened || chooser || !QStringList{"folder", "file"}.contains(fields.value("type").toString())) return;
    chooser = portal.choose(fields.value("type") == "folder");
}
void SourcesController::submit(const QJsonArray &array, EditBase base, const QString &id, bool sheet)
{
    if (busy() || !submitEdit) return;
    auto &issue = sheet ? problem : actionProblem;
    // The effective list is a lossy read projection when normalization drops
    // invalid raw entries. Never use it as a replacement write in that state.
    if (!base.user.isUndefined() && (!base.user.isArray() || base.user.toArray().size() != base.effective.toArray().size())) {
        issue = "Some configured sources were omitted as invalid. Repair the sources in your config file before editing this list. No entries were changed."; emit changed(); return;
    }
    savingSheet = sheet; target = id;
    if (!pending) intentBase = base;
    issue.clear();
    const auto rejected = submitEdit(array, std::move(base));
    if (!rejected.isEmpty()) {
        savingSheet = false; issue = rejected; emit changed();
    }
}
void SourcesController::save()
{
    if (!opened || busy() || savingSheet || chooser) return;
    problem.clear();
    const auto type = fields.value("type").toString(); const auto address = fields.value("source").toString();
    const auto existing = indexOf(captured, editing);
    const bool unchangedPath = existing >= 0 && captured[existing].toObject().value("type") == fields.value("type")
        && captured[existing].toObject().value("source") == fields.value("source");
    const QUrl url(address, QUrl::TolerantMode);
    if (fields.value("name").toString().trimmed().isEmpty()) problem = "Enter a name.";
    else if (type == "apple" || type == "community") {
        if (!remoteContentUrl(url)) problem = "Enter an HTTP or HTTPS address without a username/password prefix or fragment.";
    } else if ((type != "folder" && type != "file") || address.isEmpty() || (!unchangedPath && !address.startsWith('/'))) problem = "Choose a local folder or video file.";
    else if (!unchangedPath && !(type == "folder" ? QFileInfo(address).isDir() : QFileInfo(address).isFile())) problem = type == "folder" ? "Choose an existing local folder." : "Choose an existing local video file.";
    if (fields.contains("minResolution") && fields.contains("maxResolution") && fields["minResolution"].toInt() > fields["maxResolution"].toInt()) problem = "Highest quality must not be below this source's minimum quality.";
    if (!problem.isEmpty()) { emit changed(); return; }
    if (pending && captured != sources()) {
        problem = "The source list has another pending change. Review it before saving this draft."; emit changed(); return;
    }
    auto list = captured; const auto index = indexOf(list, editing);
    if (index < 0) list.append(fields); else list[index] = fields;
    submit(list, capturedBase, fields.value("id").toString(), true);
}
void SourcesController::toggle(const QString &id, bool enabled)
{
    auto list = sources(); const auto index = indexOf(list, id); if (index < 0) return;
    auto item = list[index].toObject(); item["enabled"] = enabled; list[index] = item;
    submit(list, editBase(), id, false);
}
void SourcesController::remove(const QString &id)
{
    auto list = sources(); const auto index = indexOf(list, id); if (index < 0) return;
    list.removeAt(index); submit(list, editBase(), id, false);
}
void SourcesController::removeDraft()
{
    if (!opened || savingSheet || chooser || editing.isEmpty()) return;
    auto list = captured;
    const auto index = indexOf(list, editing);
    if (index < 0) return;
    list.removeAt(index);
    submit(list, capturedBase, editing, true);
}
void SourcesController::retry(const QString &id) { if (checkReason().isEmpty() && !refresh) { actionProblem.clear(); refresh = service.refreshSources({id}); emit changed(); } }
QStringList SourcesController::validatedOutcomeRetryScope(const QVariantList &current, QStringList scope)
{
    scope.removeDuplicates();
    for (const auto &id : scope) {
        if (id.isEmpty()) return {};
        const auto found = std::find_if(current.cbegin(), current.cend(), [&](const QVariant &value) {
            const auto row = value.toMap();
            return row.value("id") == id && row.value("enabled").toBool()
                && (row.value("type") == "apple" || row.value("type") == "community");
        });
        if (found == current.cend()) return {};
    }
    return scope;
}
bool SourcesController::runOutcomeRetry(const QString &action, const QStringList &scope)
{
    if (!checkReason().isEmpty() || pending || refresh) return false;
    const auto ids = validatedOutcomeRetryScope(service.snapshot().sources, scope);
    if (ids.isEmpty()) return false;
    actionProblem.clear();
    refresh = action == "retry-check" ? service.refreshSources(ids) : service.acquire(ids);
    emit changed();
    return refresh != 0;
}
void SourcesController::beginReorder(const QString &id)
{
    if (busy()) return;
    dragId = id; dragBase = editBase();
}
void SourcesController::reorderTo(QJsonArray list, int to)
{
    const auto from = indexOf(list, dragId);
    const auto id = dragId; const auto base = dragBase;
    dragId.clear(); dragBase = {};
    if (busy() || from < 0 || to < 0 || to >= list.size() || from == to) return;
    const auto moved = list.takeAt(from); list.insert(to, moved);
    submit(list, base, id, false);
}
void SourcesController::dropBefore(const QString &id)
{
    auto list = sources();
    const auto from = indexOf(list, dragId); const auto to = id.isEmpty() ? list.size() : indexOf(list, id);
    reorderTo(std::move(list), to > from ? to - 1 : to);
}
void SourcesController::move(const QString &id, int delta)
{
    if (busy() || (delta != -1 && delta != 1)) return;
    if (dragId != id) beginReorder(id);
    auto list = sources();
    const auto from = indexOf(list, id);
    reorderTo(std::move(list), from < 0 ? -1 : from + delta);
}
}
