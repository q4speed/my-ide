// SPDX-License-Identifier: GPL-3.0-only
#include "review/ChangeTree.h"

#include <stdexcept>
using namespace ide::review;

int main() {
    ChangeTree tree;
    auto expect = [&](const char* path, Change status) {
        if (tree.directoryStatus(path) != status) throw std::runtime_error(path);
    };
    tree.setFile("src/current.cpp", Change::unchanged);
    tree.setFile("src/new/main.cpp", Change::added);
    tree.setFile("src/new/main.cpp", Change::added);
    expect("src/new", Change::added);
    expect("src", Change::modified);
    tree.forgetFile("src/new/main.cpp");
    expect("src", Change::unchanged);
    tree.setFile("src/current.cpp", Change::removed);
    expect("src", Change::removed);
    tree.setFile("src/current.cpp", Change::unchanged);
    expect("", Change::unchanged);
}
