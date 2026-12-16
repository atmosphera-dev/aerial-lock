#include "recent-colors.h"
#include "common/owned-directory.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

namespace Aerial::Settings {
namespace {
const QString fileName = QStringLiteral("settings-recent-colors.json");
constexpr qsizetype limit = 8;

QString canonical(const QString &hex)
{
    static const QRegularExpression rgb("^#[0-9a-fA-F]{6}$");
    return rgb.match(hex).hasMatch() ? hex.toUpper() : QString();
}
}

RecentColors::RecentColors(QString statePath, QObject *parent)
    : QObject(parent), m_statePath(std::move(statePath))
{
    const OwnedDirectory state(m_statePath);
    const auto stored = QJsonDocument::fromJson(state.read(fileName, 4096)).array();
    for (const auto &entry : stored) {
        const auto hex = canonical(entry.toString());
        if (!hex.isEmpty() && !m_colors.contains(hex)) m_colors.append(hex);
        if (m_colors.size() == limit) break;
    }
}

void RecentColors::record(const QString &hex)
{
    const auto color = canonical(hex);
    if (color.isEmpty()) return;
    auto next = m_pending.isEmpty() ? m_colors : m_pending;
    next.removeAll(color);
    next.prepend(color);
    if (next.size() > limit) next.removeLast();
    if (m_pending.isEmpty() && next == m_colors) return;
    m_pending = std::move(next);
    retry();
}

void RecentColors::retry()
{
    if (m_pending.isEmpty()) return;
    const OwnedDirectory state(m_statePath, true);
    if (!state.replace(fileName, QJsonDocument(QJsonArray::fromStringList(m_pending)).toJson(QJsonDocument::Compact))) return;
    m_colors.swap(m_pending);
    const bool changedVisibleColors = m_colors != m_pending;
    m_pending.clear();
    if (changedVisibleColors) emit changed();
}
}
