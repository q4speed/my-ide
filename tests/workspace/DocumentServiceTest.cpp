// SPDX-License-Identifier: GPL-3.0-only
#include "documentservice.h"
#include <stdexcept>
void check(bool value, const char *text) {
    if (!value)
        throw std::runtime_error(text);
}
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    try {
        auto invalid = documents::decode(QByteArray::fromHex("8081616263"));
        check(!invalid.format.utf8 && invalid.text.contains(QChar(0xfffd)),
              "invalid UTF8 remains marked unsupported");
        check(documents::encode(invalid.text, invalid.format).isNull(),
              "unsupported encoding cannot serialize replacement text");
        auto original = QByteArray::fromHex("efbbbf") + "first\r\n中文\r\n";
        auto value = documents::decode(original);
        check(value.format.utf8 && value.format.bom && value.format.crlf && !value.text.contains('\r'),
              "decode BOM CRLF and unicode");
        check(documents::encode(value.text, value.format) == original, "format roundtrip");
        QTemporaryDir temp;
        auto path = temp.filePath("one.txt");
        auto missing = documents::read(path);
        check(!missing.exists && missing.error.isEmpty(), "missing disk state");
        check(documents::write(path, "initial", missing).status == documents::WriteStatus::Saved,
              "new file save");
        auto expected = documents::read(path);
        check(expected.bytes.capacity() < 64, "small file read retains only its actual allocation");
        check(documents::write(path, "external", expected).status == documents::WriteStatus::Saved,
              "external fixture change");
        check(documents::write(path, "must not overwrite", expected).status ==
                      documents::WriteStatus::Changed &&
                  documents::read(path).bytes == "external",
              "stale disk revision never overwritten");
        check(!documents::read(path, 2).error.isEmpty(), "bounded read");
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
