// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
namespace documents {
struct Format {
    bool utf8 = true, bom = false, crlf = false;
};
struct Decoded {
    QString text;
    Format format;
};
Decoded decode(const QByteArray &);
QByteArray encode(QString, const Format &);
struct DiskVersion {
    bool exists = false;
    QByteArray bytes;
    QString error;
};
DiskVersion read(const QString &, qint64 limit = 16 * 1024 * 1024);
enum class WriteStatus { Saved, Changed, Failed };
struct WriteResult {
    WriteStatus status = WriteStatus::Failed;
    QString error;
};
WriteResult write(const QString &, const QByteArray &, const DiskVersion &expected);
} // namespace documents
