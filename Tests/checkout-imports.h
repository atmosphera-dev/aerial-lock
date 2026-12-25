#pragma once

#include <QQmlEngine>

// The roots CI puts on QML_IMPORT_PATH. Adding them here lets a probe also run
// on its own, and from a checkout whose path contains a colon.
inline void addCheckoutImports(QQmlEngine &engine)
{
    engine.addImportPath(QStringLiteral(AERIAL_TEST_SOURCE));
    engine.addImportPath(QStringLiteral(AERIAL_TEST_SOURCE) + "/Tests/imports");
}
