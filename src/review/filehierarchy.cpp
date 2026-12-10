// SPDX-License-Identifier: GPL-3.0-only
#include "filehierarchy.h"
namespace filetree {
TreePtr build(Input input, std::shared_ptr<std::atomic_bool> cancel) {
    auto tree = std::make_shared<Tree>();
    tree->nodes.reserve(input.files.size() + 1);
    tree->nodes.append(Node{.name = input.title, .path = {}, .status = ' ', .parent = -1});
    tree->paths[{}] = 0;
    for (const auto &file : input.files) {
        if (cancel && cancel->load())
            return {};
        auto parts = file.path.split('/');
        int parent = 0;
        QString path;
        if (parts.isEmpty() || QDir::isAbsolutePath(file.path) || parts.contains("..") ||
            parts.contains(QString{}))
            continue;
        for (int i = 0; i < parts.size(); ++i) {
            path += (path.isEmpty() ? QString{} : "/") + parts[i];
            bool leaf = i == parts.size() - 1;
            if (!tree->paths.contains(path)) {
                int id = tree->nodes.size();
                Node node;
                node.name = parts[i];
                node.path = path;
                node.parent = parent;
                node.file = leaf;
                node.status = leaf ? file.status : ' ';
                node.detail = leaf ? file.detail : QString{};
                tree->nodes.append(std::move(node));
                tree->paths[path] = id;
                tree->nodes[parent].children << id;
            }
            parent = tree->paths.value(path);
        }
        if (input.selected.contains(file.path))
            tree->selected.insert(file.path);
    }
    for (int i = tree->nodes.size() - 1; i >= 0; --i) {
        if (cancel && cancel->load())
            return {};
        auto &node = tree->nodes[i];
        if (node.file) {
            node.leaves = 1;
            node.checked = tree->selected.contains(node.path) ? 1 : 0;
        } else {
            std::sort(node.children.begin(), node.children.end(), [&](int a, int b) {
                const auto &x = tree->nodes[a], &y = tree->nodes[b];
                if (x.file != y.file)
                    return !x.file;
                auto order = QString::compare(x.name, y.name, Qt::CaseInsensitive);
                return order ? order < 0 : x.name < y.name;
            });
            for (int row = 0; row < node.children.size(); ++row) {
                auto &child = tree->nodes[node.children[row]];
                child.row = row;
                node.leaves += child.leaves;
                node.checked += child.checked;
            }
        }
    }
    return tree;
}
} // namespace filetree
