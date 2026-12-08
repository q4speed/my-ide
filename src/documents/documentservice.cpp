// SPDX-License-Identifier: GPL-3.0-only
#include "documentservice.h"
namespace documents {
Decoded decode(const QByteArray &bytes) {
    QStringDecoder decoder(QStringDecoder::Utf8);
    Decoded value;
    value.text = decoder(bytes);
    value.format = {!decoder.hasError(), bytes.startsWith("\xef\xbb\xbf"), bytes.contains("\r\n")};
    value.text.replace("\r\n", "\n");
    return value;
}
QByteArray encode(QString text, const Format &format) {
    if (!format.utf8)
        return {};
    if (format.crlf)
        text.replace("\n", "\r\n");
    auto bytes = text.toUtf8();
    if (format.bom)
        bytes.prepend("\xef\xbb\xbf");
    return bytes;
}
DiskVersion read(const QString &path, qint64 limit) {
    DiskVersion value;
    QFileInfo info(path);
    value.exists = info.exists();
    if (!value.exists)
        return value;
    if (info.isSymLink() || !info.isFile()) {
        value.error = "不支持写入符号链接或非普通文件。";
        return value;
    }
    if (info.size() > limit) {
        value.error = "文件超过读取上限。";
        return value;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        value.error = file.errorString();
        return value;
    }
    auto expected = file.size();
    if (expected > limit) {
        value.error = "文件超过读取上限。";
        return value;
    }
    value.bytes = file.read(expected + 1);
    value.bytes.squeeze();
    if (file.error() != QFile::NoError || value.bytes.size() != expected || file.size() != expected)
        value.error = "文件读取失败或读取期间超过上限。";
    return value;
}
WriteResult write(const QString &path, const QByteArray &bytes, const DiskVersion &expected) {
    if (!expected.error.isEmpty())
        return {WriteStatus::Failed, expected.error};
    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size())
        return {WriteStatus::Failed, output.errorString()};
    // Recheck after serialization and temporary-file writing, immediately before publishing.
    auto current = read(path, qMax<qint64>(16 * 1024 * 1024, expected.bytes.size()));
    if (!current.error.isEmpty())
        return {WriteStatus::Failed, current.error};
    if (current.exists != expected.exists || current.bytes != expected.bytes)
        return {WriteStatus::Changed, "磁盘再次变化，请重新核对后保存。"};
    if (!output.commit())
        return {WriteStatus::Failed, output.errorString()};
    return {WriteStatus::Saved, {}};
}
} // namespace documents
