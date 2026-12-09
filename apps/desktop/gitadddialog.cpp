// SPDX-License-Identifier: GPL-3.0-only
#include "gitadddialog.h"
#include "backgroundwait.h"
#include "gitprocess.h"
#include "gitui.h"
#include "theme.h"
namespace {
struct File {
    QByteArray path;
};
struct Preview {
    QList<File> files;
    QByteArray state, prefix;
    QString error;
    bool canceled = false;
};
Preview readPreview(QWidget *parent, const QString &root, const QString &path) {
    return background::wait(parent, "正在读取待 add 文件…", [root, path](processes::Cancellation cancel) {
        Preview preview;
        QProcessEnvironment env;
        env.insert("GIT_OPTIONAL_LOCKS", "0");
        auto prefix = gitprocess::execute(root, {"rev-parse", "--show-prefix"}, env, {}, cancel);
        auto status = gitprocess::execute(root,
                                          {"--literal-pathspecs", "status", "--porcelain=v1", "-z",
                                           "--no-renames", "--untracked-files=all",
                                           "--ignore-submodules=dirty", "--", path.isEmpty() ? "." : path},
                                          env, {}, cancel);
        if (cancel && cancel->load()) {
            preview.canceled = true;
            return preview;
        }
        if (prefix.code || status.code) {
            preview.error = QString::fromUtf8(prefix.code ? prefix.err : status.err);
            if (preview.error.isEmpty())
                preview.error = "无法读取待 add 文件。";
            return preview;
        }
        preview.prefix = prefix.out;
        if (preview.prefix.endsWith('\n'))
            preview.prefix.chop(1);
        for (const auto &entry : status.out.split('\0')) {
            if (entry.size() < 4 || !entry.startsWith("?? "))
                continue; // This UI action only adds files not yet tracked by Git.
            preview.state += entry + '\0';
            auto file = entry.mid(3);
            if (!file.startsWith(preview.prefix)) {
                preview.error = "Git 返回了项目范围外的路径。";
                return preview;
            }
            file.remove(0, preview.prefix.size());
            if (file.isEmpty() || file.startsWith("../") || file.startsWith('/')) {
                preview.error = "Git 返回了无效的文件路径。";
                return preview;
            }
            preview.files << File{file};
        }
        return preview;
    });
}
class FilesModel : public QAbstractTableModel {
    const QList<File> &files;

  public:
    FilesModel(const QList<File> &items, QObject *parent) : QAbstractTableModel(parent), files(items) {}
    int rowCount(const QModelIndex &parent = {}) const override {
        return parent.isValid() ? 0 : files.size();
    }
    int columnCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : 2; }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (orientation == Qt::Horizontal && role == Qt::DisplayRole)
            return section == 0 ? "文件" : "状态";
        return {};
    }
    QVariant data(const QModelIndex &index, int role) const override {
        if (!index.isValid() || index.row() >= files.size())
            return {};
        const auto &file = files[index.row()];
        if (role == Qt::DisplayRole)
            return index.column() == 0 ? QString::fromUtf8(file.path) : QString("??");
        if (role == Qt::ToolTipRole)
            return QString::fromUtf8(file.path);
        if (role == Qt::ForegroundRole && index.column() == 0)
            return theme::gitFileColor('?');
        return {};
    }
};
} // namespace
bool gitui::addWithPreview(QWidget *parent, const QString &root, const QString &path) {
    const auto preview = readPreview(parent, root, path);
    if (preview.canceled)
        return false;
    if (!preview.error.isEmpty()) {
        QMessageBox::warning(parent, "add", preview.error);
        return false;
    }
    if (preview.files.isEmpty()) {
        QMessageBox::information(parent, "add", "没有尚未跟踪的新文件。");
        return false;
    }
    QDialog dialog(parent);
    dialog.setObjectName("gitAddPreview");
    dialog.setWindowTitle("Git add");
    dialog.resize(680, 460);
    QVBoxLayout layout(&dialog);
    layout.setContentsMargins(24, 24, 24, 24);
    layout.setSpacing(12);
    QLabel heading(QString("确认 add 以下 %1 个新文件？").arg(preview.files.size()));
    layout.addWidget(&heading);
    QLabel scope(path.isEmpty() ? root : QDir(root).filePath(path));
    scope.setTextFormat(Qt::PlainText);
    scope.setWordWrap(true);
    scope.setProperty("role", "muted");
    layout.addWidget(&scope);
    QTreeView list;
    list.setObjectName("gitAddFiles");
    list.setRootIsDecorated(false);
    list.setUniformRowHeights(true);
    FilesModel model(preview.files, &dialog);
    list.setModel(&model);
    list.header()->setSectionResizeMode(0, QHeaderView::Stretch);
    list.header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    layout.addWidget(&list, 1);
    QDialogButtonBox buttons(QDialogButtonBox::Cancel);
    buttons.button(QDialogButtonBox::Cancel)->setText("取消");
    buttons.button(QDialogButtonBox::Cancel)->setDefault(true);
    auto submit = buttons.addButton("add", QDialogButtonBox::AcceptRole);
    submit->setObjectName("gitAddConfirm");
    submit->setProperty("primary", true);
    submit->setAutoDefault(false);
    layout.addWidget(&buttons);
    QObject::connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    const auto current = readPreview(parent, root, path);
    if (current.canceled)
        return false;
    if (!current.error.isEmpty()) {
        QMessageBox::warning(parent, "add", current.error);
        return false;
    }
    if (current.state != preview.state || current.prefix != preview.prefix) {
        QMessageBox::warning(parent, "add", "待 add 的文件列表已变化，请重新打开对话框确认。");
        return false;
    }
    QByteArray paths;
    for (const auto &file : preview.files) {
        paths += file.path;
        paths += '\0';
    }
    return !runOperation(parent, root, "add",
                         {"--literal-pathspecs", "add", "--pathspec-from-file=-", "--pathspec-file-nul"}, {},
                         paths)
                .code;
}
