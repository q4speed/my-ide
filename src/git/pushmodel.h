// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "logmodel.h"
namespace gitpush {
struct Selection {
    QString root, branch, remote, target;
    bool upstream = false;
};
struct Plan {
    Selection selection;
    QString sourceOid, targetOid, pushUrl, error;
    QList<gitlog::Commit> commits;
    QList<gitlog::File> files;
    int count = 0;
};
Plan prepare(const Selection &, processes::Cancellation = {});
QString validate(const Plan &, processes::Cancellation = {});
QStringList arguments(const Plan &);
} // namespace gitpush
