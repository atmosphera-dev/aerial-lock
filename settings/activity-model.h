#pragma once

#include "../common/format-settings.h"
#include "clips-model.h"
#include <QVariantMap>

namespace Aerial::Settings {
class ActivityModel {
public:
    static QVariantMap project(const QVariantList &records, const ClipsModel &clips, const FormatSettings &formats,
                               const QString &filter, const QDateTime &now);
    static QVariantList projectJobs(QVariantList jobs);
};
}
