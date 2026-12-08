// SPDX-License-Identifier: GPL-3.0-only
#include "gitlogpanel.h"
#include "activityicons.h"
#include "appearance.h"
#include "latesttask.h"
#include "logmodel.h"
#include "theme.h"
#include "treeappearance.h"
namespace {
QThreadPool &pool() {
    static QThreadPool p;
    static const bool setup = [] {
        p.setMaxThreadCount(2);
        return true;
    }();
    Q_UNUSED(setup);
    return p;
}
struct DetailQuery {
    QString root, oid;
};
} // namespace
struct GitLogPanel::Impl {
    GitLogPanel *view;
    QString root, path, ref;
    int limit = 200;
    bool updating = false;
    gitlog::Detail selected;
    QTreeWidget *branches, *commits, *files;
    QLineEdit *filter;
    QLabel *status, *details, *scope;
    QToolButton *more;
    LatestTask<gitlog::Query, gitlog::Log> *logTask;
    LatestTask<DetailQuery, gitlog::Detail> *detailTask;
    explicit Impl(GitLogPanel *widget, QString directory) : view(widget), root(std::move(directory)) {
        view->setObjectName("gitLogPanel");
        auto layout = new QVBoxLayout(view);
        layout->setContentsMargins(8, 6, 8, 6);
        layout->setSpacing(6);
        auto toolbar = new QHBoxLayout;
        filter = new QLineEdit;
        filter->setObjectName("gitLogFilter");
        filter->setPlaceholderText("Text, hash or author");
        filter->setClearButtonEnabled(true);
        toolbar->addWidget(filter, 1);
        scope = new QLabel;
        scope->setProperty("role", "muted");
        scope->setMaximumWidth(300);
        toolbar->addWidget(scope);
        auto refresh = new QToolButton;
        refresh->setObjectName("gitLogRefresh");
        refresh->setAutoRaise(true);
        refresh->setIcon(activityIcon(Activity::Refresh));
        refresh->setToolTip("Refresh Git log");
        toolbar->addWidget(refresh);
        more = new QToolButton;
        more->setText("Load more");
        more->setToolTip("加载更早的提交（最多 2000 条）");
        toolbar->addWidget(more);
        layout->addLayout(toolbar);
        auto columns = new QSplitter;
        layout->addWidget(columns, 1);
        branches = new QTreeWidget;
        branches->setObjectName("gitLogBranches");
        branches->setHeaderHidden(true);
        branches->setUniformRowHeights(true);
        branches->setMinimumWidth(110);
        commits = new QTreeWidget;
        commits->setObjectName("gitCommits");
        commits->setRootIsDecorated(false);
        commits->setUniformRowHeights(true);
        commits->setHeaderLabels({"Commit", "Author", "Date", "Hash"});
        commits->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        commits->setColumnWidth(1, 85);
        commits->setColumnWidth(2, 110);
        commits->hideColumn(3);
        files = new QTreeWidget;
        files->setObjectName("gitLogFiles");
        files->setHeaderLabel("Changed files");
        files->setUniformRowHeights(true);
        columns->addWidget(branches);
        columns->addWidget(commits);
        columns->addWidget(files);
        columns->setSizes({150, 620, 240});
        columns->setStretchFactor(1, 1);
        details = new QLabel;
        details->setProperty("role", "muted");
        details->setTextFormat(Qt::PlainText);
        details->setWordWrap(true);
        details->setTextInteractionFlags(Qt::TextSelectableByMouse);
        details->setObjectName("gitLogDetails");
        layout->addWidget(details);
        status = new QLabel;
        status->setProperty("role", "muted");
        layout->addWidget(status);
        logTask = new LatestTask<gitlog::Query, gitlog::Log>(
            view, &pool(), [](auto q, auto token) { return gitlog::read(q, token); });
        detailTask = new LatestTask<DetailQuery, gitlog::Detail>(
            view, &pool(), [](auto q, auto token) { return gitlog::detail(q.root, q.oid, token); });
        logTask->completed = [this](auto result) { showLog(std::move(result)); };
        detailTask->completed = [this](auto result) { showDetail(std::move(result)); };
        QObject::connect(refresh, &QToolButton::clicked, view, [this] { load(); });
        QObject::connect(more, &QToolButton::clicked, view, [this] {
            limit = qMin(2000, limit + 200);
            load();
        });
        QObject::connect(filter, &QLineEdit::textChanged, view, [this] { applyFilter(); });
        QObject::connect(branches, &QTreeWidget::currentItemChanged, view, [this](auto item) {
            if (updating || !item || !item->data(0, Qt::UserRole).isValid())
                return;
            ref = item->data(0, Qt::UserRole).toString();
            limit = 200;
            load();
        });
        QObject::connect(commits, &QTreeWidget::currentItemChanged, view, [this](auto item) {
            if (updating || !item)
                return;
            selected = {};
            files->clear();
            details->clear();
            detailTask->submit({root, item->data(0, Qt::UserRole).toString()});
        });
        QObject::connect(files, &QTreeWidget::itemDoubleClicked, view, [this](QTreeWidgetItem *item, int) {
            if (!item || !item->data(0, Qt::UserRole).isValid())
                return;
            auto relative = item->data(0, Qt::UserRole).toString();
            auto absolute = QDir::cleanPath(QDir(root).absoluteFilePath(relative));
            if (relative.isEmpty() || QDir::isAbsolutePath(relative) || relative == ".." ||
                relative.startsWith("../"))
                return;
            if (!QFileInfo(absolute).isFile()) {
                status->setText("当前工作区中不存在此文件：" + relative);
                return;
            }
            if (view->openFile)
                view->openFile(absolute);
        });
    }
    void load() {
        status->setText("Loading Git log…");
        more->setEnabled(false);
        detailTask->invalidate();
        selected = {};
        files->clear();
        details->clear();
        commits->setEnabled(false);
        logTask->submit({root, ref, path, limit});
    }
    void showLog(gitlog::Log result) {
        updating = true;
        QString previous =
            commits->currentItem() ? commits->currentItem()->data(0, Qt::UserRole).toString() : QString{};
        branches->clear();
        commits->clear();
        commits->setEnabled(true);
        auto all = new QTreeWidgetItem(branches, {"All branches"});
        all->setData(0, Qt::UserRole, QString{});
        auto head = new QTreeWidgetItem(branches, {"HEAD"});
        head->setData(0, Qt::UserRole, "HEAD");
        QHash<QString, QTreeWidgetItem *> groups;
        QTreeWidgetItem *branchItem = ref.isEmpty() ? all : ref == "HEAD" ? head : nullptr;
        for (const auto &entry : result.refs) {
            if (!groups.contains(entry.group)) {
                auto group = new QTreeWidgetItem(branches, {entry.group});
                group->setFlags(group->flags() & ~Qt::ItemIsSelectable);
                groups[entry.group] = group;
                group->setExpanded(true);
            }
            auto item = new QTreeWidgetItem(groups[entry.group], {entry.name});
            item->setData(0, Qt::UserRole, entry.value);
            item->setToolTip(0, entry.value);
            if (entry.value == ref)
                branchItem = item;
        }
        branches->setCurrentItem(branchItem);
        QTreeWidgetItem *chosen = nullptr;
        for (const auto &commit : result.commits) {
            auto date = QDateTime::fromString(commit.date, Qt::ISODate).toLocalTime().toString("MM-dd HH:mm");
            auto title = commit.subject.left(300) +
                         (commit.refs.isEmpty() ? QString{} : "   [" + commit.refs.left(200) + "]");
            auto item = new QTreeWidgetItem(commits, {title, commit.author, date, commit.oid.left(8)});
            item->setData(0, Qt::UserRole, commit.oid);
            item->setToolTip(0,
                             commit.subject.left(4096) + "\n" + commit.refs.left(4096) + "\n" + commit.oid);
            if (commit.oid == previous)
                chosen = item;
        }
        updating = false;
        more->setEnabled(result.more && limit < 2000);
        status->setText(result.error.isEmpty() ? QString("%1 commits · %2")
                                                     .arg(result.commits.size())
                                                     .arg(ref.isEmpty() ? "All branches" : ref)
                                               : result.error);
        applyFilter();
        if (!chosen || chosen->isHidden())
            for (int i = 0; i < commits->topLevelItemCount(); ++i)
                if (!commits->topLevelItem(i)->isHidden()) {
                    chosen = commits->topLevelItem(i);
                    break;
                }
        if (chosen)
            commits->setCurrentItem(chosen);
    }
    void applyFilter() {
        auto needle = filter->text().trimmed();
        for (int i = 0; i < commits->topLevelItemCount(); ++i) {
            auto item = commits->topLevelItem(i);
            bool matches = needle.isEmpty();
            for (int c = 0; c < 4; ++c)
                matches |= item->text(c).contains(needle, Qt::CaseInsensitive);
            matches |= item->data(0, Qt::UserRole).toString().contains(needle, Qt::CaseInsensitive);
            item->setHidden(!matches);
        }
        auto current = commits->currentItem();
        if (!current || current->isHidden()) {
            QTreeWidgetItem *visible = nullptr;
            for (int i = 0; i < commits->topLevelItemCount(); ++i)
                if (!commits->topLevelItem(i)->isHidden()) {
                    visible = commits->topLevelItem(i);
                    break;
                }
            commits->setCurrentItem(visible);
            if (!visible) {
                detailTask->invalidate();
                selected = {};
                files->clear();
                details->clear();
            }
        }
        filter->setToolTip("筛选已加载提交的说明、作者和 hash");
    }
    void showDetail(gitlog::Detail value) {
        selected = std::move(value);
        updating = true;
        files->clear();
        QHash<QString, QTreeWidgetItem *> folders;
        for (const auto &file : selected.files) {
            if (!path.isEmpty() && file.path != path && !file.path.startsWith(path + "/"))
                continue;
            auto parts = file.path.split('/');
            QString key;
            QTreeWidgetItem *parent = nullptr;
            for (int i = 0; i + 1 < parts.size(); ++i) {
                key += (key.isEmpty() ? QString{} : "/") + parts[i];
                if (!folders.contains(key)) {
                    auto item = parent ? new ProjectTreeItem(parent, {parts[i]})
                                       : new ProjectTreeItem(files, {parts[i]});
                    item->setIcon(0, projectIcon(parts[i], true));
                    folders[key] = item;
                }
                parent = folders[key];
            }
            auto item = parent ? new ProjectTreeItem(parent, {parts.last()})
                               : new ProjectTreeItem(files, {parts.last()});
            item->setData(0, Qt::UserRole, file.path);
            item->setToolTip(0, file.path);
            item->setIcon(0, projectIcon(file.path, false));
            item->setForeground(0, theme::gitFileColor(file.status));
        }
        files->sortItems(0, Qt::AscendingOrder);
        files->expandAll();
        updating = false;
        auto message = selected.message.left(600);
        if (selected.message.size() > 600)
            message += "…";
        details->setText(selected.oid.left(12) + " · " + message);
        details->setToolTip(selected.message.left(16384));
        if (!selected.error.isEmpty())
            status->setText(selected.error);
    }
};
GitLogPanel::GitLogPanel(QString root, QString path, QWidget *parent)
    : QWidget(parent), impl(std::make_unique<Impl>(this, std::move(root))) {
    setPath(path);
}
GitLogPanel::~GitLogPanel() = default;
void GitLogPanel::setPath(const QString &path) {
    impl->path = path;
    impl->scope->setText(path.isEmpty() ? "Project" : path);
    impl->scope->setToolTip(path.isEmpty() ? impl->root : path);
    impl->limit = 200;
    impl->load();
}

void GitLogPanel::refresh() { impl->load(); }
