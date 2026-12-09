// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
#include <functional>
// UI-only persistence. Domain services must not depend on this module.
namespace layoutstate {
using Defaults = std::function<QList<int>(const QSplitter &)>;
void splitter(QSplitter *, const QString &id, Defaults defaults, const QString &scope = {});
void header(QHeaderView *, const QString &id, const QString &scope = {}, int initialFillSection = -1);
bool customized(const QObject *);
void dock(QDockWidget *, const QString &id);
} // namespace layoutstate
