// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
#include "gitprocess.h"

namespace gitui {
gitprocess::Result runOperation(QWidget*,const QString& root,const QString& title,const QStringList& args,const QProcessEnvironment& overrides={},const QByteArray& input={});
void settings(QWidget *parent, const QString &root, std::function<void(int)> applyFont);
void commit(QWidget *parent, const QString &root);
bool pull(QWidget *parent, const QString &root);
QString clone(QWidget *parent);
void applyStyle(QApplication &app);
} // namespace gitui
