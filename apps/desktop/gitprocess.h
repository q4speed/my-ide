// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
namespace gitprocess {
struct Result {
    int code;
    QByteArray out,err;
    QString text()const{return QString::fromUtf8(out).trimmed();}
};
Result execute(QString root,QStringList args,const QProcessEnvironment& overrides={},const QByteArray& input={});
}
