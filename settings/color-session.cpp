#include "color-session.h"
#include <QStringList>
#include <utility>

namespace Aerial::Settings {
namespace {
const QStringList channels{"hex", "rgbRed", "rgbGreen", "rgbBlue"};
}
ColorSession::ColorSession(QObject *parent, std::function<bool(const QString &)> acceptor)
    : QObject(parent), acceptor(std::move(acceptor))
{
    editor.setOpaque(true);
    editor.setPlaneModel(InterActive::ColorEditState::Hsv);
    editor.synchronize(baseline);
    connect(&editor, &InterActive::ColorEditState::colorEdited, this, &ColorSession::acceptColorEdit);
    connect(&editor, &InterActive::ColorEditState::changed, this, &ColorSession::changed);
}
bool ColorSession::dirty() const
{
    if (!editing) return false;
    if (draft().rgb() != baseline.rgb()) return true;
    for (const auto &channel : channels) if (editor.pending(channel)) return true;
    return false;
}
void ColorSession::begin(const QColor &saved, const QVariantMap &preview, int reason)
{
    if (editing || !saved.isValid()) return;
    baseline = saved;
    baseline.setAlphaF(1);
    fixture = preview;
    fixture["backdrop"] = QString();
    focusReason = reason;
    selectColor(baseline);
    editing = true;
    emit changed();
}
void ColorSession::acceptColorEdit(const QColor &color)
{
    // ColorEditState reconciles against its authority after this synchronous
    // callback. Accept the full QColor, never a formatted RGB8 projection.
    editor.synchronize(color);
}
void ColorSession::clearFields()
{
    for (const auto &channel : channels) editor.revert(channel);
}
void ColorSession::selectColor(const QColor &color)
{
    clearFields();
    editor.synchronize(color);
}
void ColorSession::cancel()
{
    if (!editing) return;
    editing = false;
    selectColor(baseline);
    emit changed();
}
bool ColorSession::apply()
{
    if (!editing) return false;
    bool valid = true;
    // Done can precede native focus-out. Commit every editable field, including
    // validation of later channels when an earlier one is invalid.
    for (const auto &channel : channels) if (!editor.commit(channel)) valid = false;
    if (!valid) return false;
    const auto hex = draft().name(QColor::HexRgb).toUpper();
    if (acceptor && !acceptor(hex)) return false;
    emit chosen(hex);
    editing = false;
    emit changed();
    return true;
}
void ColorSession::attachView()
{
    if (viewAttached) return;
    viewAttached = true;
    emit changed();
}
void ColorSession::detachView()
{
    if (!viewAttached) return;
    viewAttached = false;
    emit changed();
}
}
