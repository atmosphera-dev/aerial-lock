#pragma once

#include <QByteArrayView>
#include <QHash>
#include <QString>
#include <optional>

namespace Aerial::CatalogueStrings {
using Strings = QHash<QString, QString>;
constexpr qsizetype maximumBytes = 4 * 1024 * 1024;

// Read the string-to-string dictionary subset of an untrusted bplist00.
std::optional<Strings> parse(QByteArrayView bytes);
}
