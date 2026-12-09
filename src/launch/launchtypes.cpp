// SPDX-License-Identifier: GPL-3.0-only
#include "launchtypes.h"
namespace launches {
QJsonObject encode(const Config &c) {
    return {{"id", c.id},
            {"name", c.name},
            {"type", c.type},
            {"cwd", c.cwd},
            {"arguments", QJsonArray::fromStringList(c.arguments)},
            {"environment", c.environment},
            {"options", c.options},
            {"allowMultiple", c.multiple}};
}
Config decode(const QJsonObject &o) {
    Config c;
    c.id = o["id"].toString();
    c.name = o["name"].toString();
    c.type = o["type"].toString();
    c.cwd = o["cwd"].toString();
    for (auto v : o["arguments"].toArray())
        c.arguments << v.toString();
    c.environment = o["environment"].toObject();
    c.options = o["options"].toObject();
    c.multiple = o["allowMultiple"].toBool();
    return c;
}
QString projectPath(const QString &root, const QString &value) {
    return QDir::cleanPath(QDir::isAbsolutePath(value) ? value : QDir(root).absoluteFilePath(value));
}
} // namespace launches
