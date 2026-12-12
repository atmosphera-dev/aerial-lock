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
    auto next = m_colors;
    next.removeAll(color);
    next.prepend(color);
    if (next.size() > limit) next.removeLast();
    if (next == m_colors) return;
    const OwnedDirectory state(m_statePath, true);
    state.replace(fileName, QJsonDocument(QJsonArray::fromStringList(next)).toJson(QJsonDocument::Compact));
    m_colors = std::move(next);
    emit changed();
}
}
