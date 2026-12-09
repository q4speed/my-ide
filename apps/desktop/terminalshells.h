// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
namespace terminals {
struct Shell {
    QString name, program;
    QStringList arguments;
};
struct Invocation {
    QString program;
    QStringList arguments;
    QProcessEnvironment environment;
};
QList<Shell> shells();
Shell preferred();
Invocation invocation(const Shell &);
// A stream filter for shell decoration, not a screen/VT emulator.
class TextFilter {
    QString pending;

  public:
    QString feed(QString text);
};
} // namespace terminals
