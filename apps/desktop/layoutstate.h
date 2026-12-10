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
// Directory items expose a stable relative path through pathRole. Restores lazy children as they arrive.
// Delete the returned binding before rebinding the same view to a different project.
QObject *tree(QTreeWidget *, const QString &id, const QString &scope, int pathRole = Qt::UserRole + 1);
} // namespace layoutstate
