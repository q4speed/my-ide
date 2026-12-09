// SPDX-License-Identifier: GPL-3.0-only
#include "gitactions.h"
#include "appearance.h"
#include "gitadddialog.h"
#include "gitlogpanel.h"
#include "gitquery.h"
#include "processsupervisor.h"
#include "systemmessages.h"
#include "theme.h"
#include <QtConcurrent>
namespace {
using gitui::query;
bool validBranch(QWidget *parent, const QString &root, const QString &name) {
    if (name.isEmpty() || name.startsWith('-') || query(root, {"check-ref-format", "--branch", name}).code) {
        QMessageBox::warning(parent, "branch", "请输入有效的 Git branch。");
        return false;
    }
    return true;
}
QString targetPath(const QString &path) { return path.isEmpty() ? QString(".") : path; }
} // namespace

gitui::Branches gitui::readBranches(const QString &root) {
    auto result = query(root, {"for-each-ref", "--sort=refname",
                               "--format=%(refname)%00%(HEAD)%00%(upstream:short)%00%(symref)", "refs/heads/",
                               "refs/remotes/"});
    Branches branches;
    auto remotes = query(root, {"remote"}).text().split('\n', Qt::SkipEmptyParts);
    std::sort(remotes.begin(), remotes.end(),
              [](const QString &a, const QString &b) { return a.size() > b.size(); });
    if (result.code) {
        branches.error = QString::fromUtf8(result.err);
        return branches;
    }
    for (const auto &line : result.out.split('\n')) {
        auto fields = line.split('\0');
        if (fields.size() < 4 || !fields[3].isEmpty())
            continue;
        Branch branch;
        branch.ref = QString::fromUtf8(fields[0]);
        branch.remote = branch.ref.startsWith("refs/remotes/");
        branch.name = branch.ref.mid(branch.remote ? 13 : 11);
        branch.current = fields[1].trimmed() == "*";
        branch.upstream = QString::fromUtf8(fields[2]);
        if (branch.remote) {
            for (const auto &remote : remotes)
                if (branch.name.startsWith(remote + "/")) {
                    branch.remoteName = remote;
                    break;
                }
            if (branch.remoteName.isEmpty())
                branch.remoteName = branch.name.section('/', 0, 0);
        }
        branches.items << branch;
    }
    auto current = query(root, {"symbolic-ref", "--quiet", "--short", "HEAD"}).text();
    bool found = false;
    for (const auto &branch : branches.items)
        found |= !branch.remote && branch.name == current;
    if (!current.isEmpty() && !found)
        branches.items.prepend({current, "refs/heads/" + current, {}, false, true, true});
    return branches;
}
bool gitui::stagePath(QWidget *parent, const QString &root, const QString &path, bool unstage) {
    auto clean = QDir::cleanPath(path);
    if (QDir::isAbsolutePath(path) || clean == ".." || clean.startsWith("../")) {
        QMessageBox::warning(parent, "Git 路径", "请选择项目内的路径。");
        return false;
    }
    if (!unstage)
        return addWithPreview(parent, root, path);
    QStringList args{"--literal-pathspecs"};
    if (!query(root, {"rev-parse", "--verify", "HEAD"}).code)
        args << "restore" << "--staged";
    else
        args << "rm" << "--cached" << "-r" << "--ignore-unmatch";
    args << "--" << targetPath(path);
    return !runOperation(parent, root, unstage ? "restore --staged" : "add", args).code;
}
bool gitui::fetch(QWidget *parent, const QString &root) {
    if (query(root, {"remote"}).text().isEmpty()) {
        QMessageBox::information(parent, "fetch", "当前仓库没有配置远程地址。");
        return false;
    }
    return !runOperation(parent, root, "fetch", {"fetch", "--all"}).code;
}
bool gitui::push(QWidget *parent, const QString &root) {
    auto branch = query(root, {"symbolic-ref", "--quiet", "--short", "HEAD"}).text();
    auto head = query(root, {"rev-parse", "--verify", "HEAD"});
    if (branch.isEmpty() || head.code) {
        QMessageBox::information(parent, "push", "请先切换到有提交的本地分支。");
        return false;
    }
    auto names = query(root, {"remote"}).text().split('\n', Qt::SkipEmptyParts);
    if (names.isEmpty()) {
        systemmessages::center().publish("Git", "push · 无远程地址", systemmessages::State::Warning,
                                         "当前仓库没有配置 remote，push 未执行。", root);
        QMessageBox::information(parent, "push",
                                 "当前仓库没有配置远程地址，可在终端使用 git remote add 添加。");
        return false;
    }
    QDialog dialog(parent);
    dialog.setWindowTitle("push");
    dialog.setObjectName("gitPush");
    dialog.resize(520, 240);
    QFormLayout layout(&dialog);
    layout.setContentsMargins(24, 24, 24, 24);
    layout.setSpacing(14);
    QComboBox remotes;
    remotes.setObjectName("gitPushRemote");
    remotes.addItems(names);
    layout.addRow("远程仓库", &remotes);
    auto configured = query(root, {"config", "--get", "branch." + branch + ".remote"}).text();
    auto selected = remotes.findText(configured.isEmpty() ? "origin" : configured);
    if (selected >= 0)
        remotes.setCurrentIndex(selected);
    QLabel source(branch + " · " + head.text().left(8));
    source.setWordWrap(true);
    layout.addRow("当前分支", &source);
    QLabel destination(remotes.currentText() + "/" + branch);
    destination.setWordWrap(true);
    layout.addRow("目标分支", &destination);
    QObject::connect(&remotes, &QComboBox::currentTextChanged, &dialog,
                     [&](const QString &name) { destination.setText(name + "/" + branch); });
    QLabel note("仅push已有提交，未提交的编辑不会包含在内。不会使用强制push。");
    note.setWordWrap(true);
    layout.addRow(&note);
    QDialogButtonBox buttons(QDialogButtonBox::Cancel);
    auto submit = buttons.addButton("push", QDialogButtonBox::AcceptRole);
    submit->setProperty("primary", true);
    buttons.button(QDialogButtonBox::Cancel)->setText("取消");
    layout.addRow(&buttons);
    QObject::connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    if (query(root, {"symbolic-ref", "--quiet", "--short", "HEAD"}).text() != branch ||
        query(root, {"rev-parse", "HEAD"}).text() != head.text()) {
        QMessageBox::warning(parent, "分支已变化", "当前分支或提交已发生变化，请重新打开push窗口确认。");
        return false;
    }
    auto remote = remotes.currentText();
    if (runOperation(parent, root, "push " + branch,
                     {"push", "--", remote, head.text() + ":refs/heads/" + branch})
            .code)
        return false;
    auto current = query(root, {"rev-parse", "HEAD"}).text();
    if (current == head.text() &&
        query(root, {"symbolic-ref", "--quiet", "--short", "HEAD"}).text() == branch) {
        auto track = query(root, {"branch", "--set-upstream-to=" + remote + "/" + branch, "--", branch});
        if (track.code)
            systemmessages::center().publish("Git", "push · upstream 未设置", systemmessages::State::Warning,
                                             QString::fromUtf8(track.err), root);
    } else
        systemmessages::center().publish(
            "Git", "push · 本地分支已变化", systemmessages::State::Warning,
            "已 push 确认窗口显示的提交 " + head.text() + "；之后的本地提交未包含。", root);
    return true;
}
bool gitui::createBranch(QWidget *parent, const QString &root, const std::function<bool()> &beforeChange,
                         const QString &startRef) {
    QString start;
    if (!startRef.isEmpty()) {
        auto source = query(root, {"rev-parse", "--verify", "--end-of-options", startRef + "^{commit}"});
        if (source.code) {
            QMessageBox::warning(parent, "switch -c", "来源分支已不存在，请刷新后重试。");
            return false;
        }
        start = source.text();
    }
    bool ok = false;
    auto name = QInputDialog::getText(parent, "switch -c",
                                      startRef.isEmpty()
                                          ? "Branch name（创建后 switch）"
                                          : QString("Branch name（from %1）").arg(startRef.section('/', 2)),
                                      QLineEdit::Normal, {}, &ok)
                    .trimmed();
    if (!ok || !validBranch(parent, root, name))
        return false;
    if (beforeChange && !beforeChange())
        return false;
    QStringList args{"switch", "-c", name};
    if (!start.isEmpty())
        args << "--no-track" << start;
    return !runOperation(parent, root, "switch -c " + name, args).code;
}
bool gitui::deleteBranch(QWidget *parent, const QString &root, const Branch &branch) {
    if (branch.remote || branch.unborn || branch.ref != "refs/heads/" + branch.name)
        return false;
    auto current = query(root, {"symbolic-ref", "--quiet", "--short", "HEAD"}).text();
    if (current == branch.name) {
        QMessageBox::information(parent, "branch -d", "不能删除当前分支，请先 switch 到其他分支。");
        return false;
    }
    auto before = query(root, {"rev-parse", "--verify", branch.ref});
    if (before.code) {
        QMessageBox::warning(parent, "branch -d", "分支已不存在，请刷新分支列表。");
        return false;
    }
    QMessageBox confirm(
        QMessageBox::Question, "branch -d",
        QString("确认删除本地分支“%1”？\nCommit: %2").arg(branch.name, before.text().left(12)),
        QMessageBox::Yes | QMessageBox::Cancel, parent);
    confirm.setObjectName("gitDeleteBranch");
    confirm.setTextFormat(Qt::PlainText);
    confirm.button(QMessageBox::Yes)->setText("branch -d");
    confirm.button(QMessageBox::Cancel)->setText("取消");
    confirm.setDefaultButton(QMessageBox::Cancel);
    confirm.setEscapeButton(QMessageBox::Cancel);
    if (confirm.exec() != QMessageBox::Yes)
        return false;
    auto after = query(root, {"rev-parse", "--verify", branch.ref});
    if (after.code || after.text() != before.text() ||
        query(root, {"symbolic-ref", "--quiet", "--short", "HEAD"}).text() == branch.name) {
        QMessageBox::warning(parent, "branch -d", "分支状态已变化，请刷新后重新确认。");
        return false;
    }
    return !runOperation(parent, root, "branch -d " + branch.name, {"branch", "-d", "--", branch.name}).code;
}
bool gitui::checkout(QWidget *parent, const QString &root, const Branch &branch,
                     const std::function<bool()> &beforeChange) {
    if (!branch.remote && query(root, {"symbolic-ref", "--quiet", "--short", "HEAD"}).text() == branch.name)
        return false;
    QString name;
    if (branch.remote) {
        bool ok = false;
        name =
            QInputDialog::getText(parent, "switch --track", "Local branch name", QLineEdit::Normal,
                                  branch.remoteName.isEmpty() ? branch.name.section('/', 1)
                                                              : branch.name.mid(branch.remoteName.size() + 1),
                                  &ok)
                .trimmed();
        if (!ok || !validBranch(parent, root, name))
            return false;
    }
    if (beforeChange && !beforeChange())
        return false;
    QStringList args{"switch"};
    if (branch.remote)
        args << "--track" << "-c" << name << branch.ref;
    else
        args << "--no-guess" << branch.name;
    return !runOperation(parent, root, "switch " + branch.name, args).code;
}
void gitui::history(QWidget *parent, const QString &root, const QString &path,
                    std::function<void(QString)> openFile) {
    QDialog dialog(parent);
    dialog.setObjectName("gitHistory");
    dialog.setWindowTitle("Git log");
    dialog.resize(1180, 680);
    QVBoxLayout layout(&dialog);
    layout.setContentsMargins(8, 8, 8, 8);
    auto panel = new GitLogPanel(root, path, &dialog);
    panel->openFile = std::move(openFile);
    layout.addWidget(panel);
    QDialogButtonBox buttons(QDialogButtonBox::Close);
    layout.addWidget(&buttons);
    QObject::connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.exec();
}
