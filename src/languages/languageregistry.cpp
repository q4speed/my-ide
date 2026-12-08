// SPDX-License-Identifier: GPL-3.0-only
#include "languageregistry.h"
namespace languages {
namespace {
QJsonObject json(const QString &path, QString &error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 256 * 1024) {
        error = "无法读取或清单超过256KiB：" + path;
        return {};
    }
    QJsonParseError parse;
    auto doc = QJsonDocument::fromJson(file.readAll(), &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject())
        error = "JSON 无效：" + path;
    return doc.object();
}
QStringList strings(QJsonArray array) {
    QStringList values;
    for (auto value : array)
        values << value.toString();
    return values;
}
QList<Definition> builtins() {
    return {
        {"cpp", "C/C++", "cpp", {}, {".c", ".h", ".cpp", ".hpp", ".cc", ".cxx", ".go", ".rs"}, {}, {}, {}},
        {"python", "Python", "python", {}, {".py"}, {}, {}, {}},
        {"java", "Java", "java", {}, {".java"}, {}, {}, {}},
        {"javascript",
         "JavaScript/TypeScript",
         "javascript",
         {},
         {".js", ".ts", ".tsx", ".jsx", ".mjs"},
         {},
         {},
         {}},
        {"bash", "Shell", "bash", {}, {".sh", ".bash", ".zsh"}, {}, {}, {}},
        {"sql", "SQL", "sql", {}, {".sql"}, {}, {}, {}},
        {"html", "HTML", "html", {}, {".html", ".htm"}, {}, {}, {}},
        {"css", "CSS", "css", {}, {".css"}, {}, {}, {}},
        {"json", "JSON", "json", {}, {".json"}, {}, {}, {}},
        {"yaml", "YAML", "yaml", {}, {".yaml", ".yml"}, {}, {}, {}},
        {"xml", "XML", "xml", {}, {".xml"}, {}, {}, {}},
        {"markdown", "Markdown", "markdown", {}, {".md", ".markdown", ".mdown"}, {}, {}, {}},
        {"cmake", "CMake", "cmake", {}, {".cmake"}, {"CMakeLists.txt"}, {}, {}}};
}
} // namespace
QStringList Registry::reload(const QStringList &directories, bool force) {
    if (initialized && attempted == directories && !force)
        return errors;
    attempted = directories;
    initialized = true;
    errors.clear();
    QList<Definition> next;
    QSet<QString> ids;
    for (const auto &directory : directories) {
        QString error;
        auto root = QFileInfo(directory).canonicalFilePath();
        auto manifest = json(directory + "/language.json", error);
        Definition item;
        item.source = directory;
        item.id = manifest["id"].toString();
        item.name = manifest["name"].toString();
        item.extensions = strings(manifest["extensions"].toArray());
        item.filenames = strings(manifest["filenames"].toArray());
        if (manifest["apiVersion"].toInt() != 1 ||
            !QRegularExpression("^[A-Za-z0-9][A-Za-z0-9_.-]{0,127}$").match(item.id).hasMatch() ||
            ids.contains(item.id) || item.name.isEmpty() ||
            (item.extensions.isEmpty() && item.filenames.isEmpty()))
            error = "语言包版本、ID、名称或文件识别规则无效：" + directory;
        for (const auto &filename : item.filenames)
            if (filename.isEmpty() || filename.contains('/') || filename.contains('\\'))
                error = "filenames 必须是完整文件名，不含目录。";
        for (const auto &extension : item.extensions)
            if (!extension.startsWith('.') || extension.contains('/') || extension.size() > 64)
                error = "无效语言后缀：" + extension;
        auto spec = manifest["syntax"].toObject();
        if (spec.contains("regexEngine") && spec["regexEngine"].toString() != "qt")
            error = "当前仅支持 Qt 正则表达式语法。";
        if (spec["kind"] == "textmate") {
            auto grammarPath =
                QFileInfo(QDir(directory).filePath(spec["path"].toString())).canonicalFilePath();
            if (root.isEmpty() || !grammarPath.startsWith(root + "/") || !QFileInfo(grammarPath).isFile())
                error = "语法文件必须位于语言包目录内。";
            else {
                auto grammar = json(grammarPath, error);
                item.grammar = syntax::compile(grammar);
                if (!item.grammar->error.isEmpty())
                    error = item.grammar->error;
            }
        } else if (spec["kind"] == "lexilla") {
            item.lexer = spec["lexer"].toString();
            if (!QStringList{"cpp", "python", "java", "javascript", "bash", "sql", "html", "css", "json",
                             "yaml", "xml", "markdown", "cmake"}
                     .contains(item.lexer))
                error = "不支持的内置 lexer：" + item.lexer;
            auto keywords = spec["keywordSets"].toObject();
            for (auto it = keywords.begin(); it != keywords.end(); ++it) {
                bool ok = false;
                auto set = it.key().toInt(&ok);
                if (!ok || set < 0 || set > 8 || !it.value().isArray()) {
                    error = "keywordSets 无效。";
                    break;
                }
                item.keywords[set] = strings(it.value().toArray());
            }
        } else
            error = "不支持的语法提供者。";
        if (!error.isEmpty())
            errors << error;
        else {
            ids.insert(item.id);
            next << item;
        }
    }
    if (errors.isEmpty()) {
        custom = std::move(next);
        ++version;
    }
    return errors;
}
Definition Registry::match(const QString &path) const {
    auto all = custom;
    all.append(builtins());
    auto filename = QFileInfo(path).fileName();
    for (const auto &item : all)
        if (item.filenames.contains(filename))
            return item;
    Definition picked;
    int length = 0;
    for (const auto &item : all)
        for (const auto &suffix : item.extensions)
            if (suffix.size() > length && filename.endsWith(suffix, Qt::CaseInsensitive)) {
                picked = item;
                length = suffix.size();
            }
    return picked;
}
Registry &registry() {
    static Registry value;
    return value;
}
QStringList reload(bool force) {
    return registry().reload(QSettings().value("languages").toStringList(), force);
}
} // namespace languages
