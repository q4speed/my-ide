// SPDX-License-Identifier: GPL-3.0-only
#include "changedfilesview.h"
#include "latesttask.h"
#include "treeappearance.h"
namespace {
QThreadPool &pool() {
    static QThreadPool pool;
    static bool configured = [] {
        pool.setMaxThreadCount(2);
        return true;
    }();
    Q_UNUSED(configured);
    return pool;
}
class Model final : public QAbstractItemModel {
  public:
    filetree::TreePtr tree;
    int columns;
    bool checkable = false;
    QString label = "Changed files";
    std::function<void()> changed;
    explicit Model(int count, QObject *parent) : QAbstractItemModel(parent), columns(count) {}
    int id(const QModelIndex &i) const { return i.isValid() ? int(i.internalId()) - 1 : -1; }
    QModelIndex node(int id, int column = 0) const {
        if (!tree || id < 0 || id >= tree->nodes.size())
            return {};
        return createIndex(tree->nodes[id].row, column, quintptr(id + 1));
    }
    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override {
        if (!tree || row < 0 || column < 0 || column >= columns || parent.column() > 0)
            return {};
        if (!parent.isValid())
            return row == 0 ? node(0, column) : QModelIndex{};
        auto &children = tree->nodes[id(parent)].children;
        return row < children.size() ? node(children[row], column) : QModelIndex{};
    }
    QModelIndex parent(const QModelIndex &index) const override {
        if (!index.isValid() || !tree)
            return {};
        return node(tree->nodes[id(index)].parent);
    }
    int rowCount(const QModelIndex &parent = {}) const override {
        if (!tree || parent.column() > 0)
            return 0;
        return parent.isValid() ? tree->nodes[id(parent)].children.size() : 1;
    }
    int columnCount(const QModelIndex & = {}) const override { return columns; }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        return orientation == Qt::Horizontal && role == Qt::DisplayRole
                   ? (section == 0 ? label : QString("Status"))
                   : QVariant{};
    }
    QVariant data(const QModelIndex &index, int role) const override {
        if (!tree || !index.isValid())
            return {};
        const auto &n = tree->nodes[id(index)];
        if (role == Qt::DisplayRole)
            return index.column() == 0 ? n.name : n.detail;
        if (role == Qt::UserRole)
            return n.file ? QVariant(n.path) : QVariant{};
        if (role == Qt::UserRole + 1)
            return n.path;
        if (role == Qt::ToolTipRole)
            return n.path;
        if (index.column() == 0 && role == Qt::DecorationRole)
            return projectIcon(n.path.isEmpty() ? n.name : n.path, !n.file);
        if (index.column() == 0 && role == Qt::ForegroundRole && n.file)
            return theme::gitFileColor(n.status);
        if (index.column() == 0 && role == Qt::CheckStateRole && checkable)
            return n.checked == 0          ? Qt::Unchecked
                   : n.checked == n.leaves ? Qt::Checked
                                           : Qt::PartiallyChecked;
        return {};
    }
    Qt::ItemFlags flags(const QModelIndex &index) const override {
        auto flags = QAbstractItemModel::flags(index);
        if (index.column() == 0 && checkable)
            flags |= Qt::ItemIsUserCheckable;
        return flags;
    }
    bool setData(const QModelIndex &index, const QVariant &value, int role) override {
        if (!tree || !index.isValid() || !checkable || index.column() != 0 || role != Qt::CheckStateRole)
            return false;
        bool checked = value.toInt() == Qt::Checked;
        int root = id(index), delta = (checked ? tree->nodes[root].leaves : 0) - tree->nodes[root].checked;
        QVector<int> pending{root};
        QSet<int> parents;
        while (!pending.isEmpty()) {
            int current = pending.takeLast();
            auto &n = tree->nodes[current];
            n.checked = checked ? n.leaves : 0;
            if (n.file) {
                if (checked)
                    tree->selected.insert(n.path);
                else
                    tree->selected.remove(n.path);
            } else
                pending += n.children;
            parents.insert(n.parent);
        }
        for (int ancestor = tree->nodes[root].parent; ancestor >= 0;
             ancestor = tree->nodes[ancestor].parent) {
            tree->nodes[ancestor].checked += delta;
            emit dataChanged(node(ancestor), node(ancestor), {Qt::CheckStateRole});
        }
        for (int p : parents) {
            if (p < 0)
                emit dataChanged(node(0), node(0), {Qt::CheckStateRole});
            else if (!tree->nodes[p].children.isEmpty()) {
                const auto &c = tree->nodes[p].children;
                emit dataChanged(node(c.first()), node(c.last()), {Qt::CheckStateRole});
            }
        }
        if (changed)
            changed();
        return true;
    }
    void reset(filetree::TreePtr value) {
        beginResetModel();
        tree = std::move(value);
        endResetModel();
    }
};
} // namespace
struct ChangedFilesView::Impl {
    ChangedFilesView *view;
    Model *model;
    LatestTask<filetree::Input, filetree::TreePtr> *task;
    bool loading = false, updating = false;
    QString preferred;
    QSet<QString> expanded;
    int scroll = 0;
    explicit Impl(ChangedFilesView *v, int columns)
        : view(v), model(new Model(columns, v)),
          task(new LatestTask<filetree::Input, filetree::TreePtr>(v, &pool(), filetree::build)) {
        view->setModel(model);
        view->setUniformRowHeights(true);
        view->setIndentation(18);
        view->setFrameShape(QFrame::NoFrame);
        view->setProperty("role", "panelView");
        view->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        if (columns > 1)
            view->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        model->changed = [this] { emit view->checksChanged(model->tree->selected); };
        QObject::connect(view, &QTreeView::expanded, view, [this](auto index) {
            if (!updating)
                expanded.insert(index.data(Qt::UserRole + 1).toString());
        });
        QObject::connect(view, &QTreeView::collapsed, view, [this](auto index) {
            if (!updating)
                expanded.remove(index.data(Qt::UserRole + 1).toString());
        });
        task->completed = [this](auto tree) {
            if (!tree)
                return;
            updating = true;
            model->reset(std::move(tree));
            loading = false;
            view->setEnabled(true);
            view->setExpanded(model->node(0), true);
            for (const auto &path : expanded)
                if (model->tree->paths.contains(path))
                    view->setExpanded(model->node(model->tree->paths.value(path)), true);
            int selected = model->tree->paths.value(preferred, -1);
            if (selected < 0) {
                selected = 0;
                while (!model->tree->nodes[selected].file && !model->tree->nodes[selected].children.isEmpty())
                    selected = model->tree->nodes[selected].children.first();
            }
            if (selected >= 0) {
                for (int p = model->tree->nodes[selected].parent; p >= 0; p = model->tree->nodes[p].parent)
                    view->setExpanded(model->node(p), true);
                view->setCurrentIndex(model->node(selected));
            }
            if (scroll > 0)
                view->verticalScrollBar()->setValue(scroll);
            updating = false;
            emit view->ready();
        };
    }
};
ChangedFilesView::ChangedFilesView(int columns, QWidget *parent)
    : QTreeView(parent), impl(std::make_unique<Impl>(this, columns)) {}
ChangedFilesView::~ChangedFilesView() = default;
void ChangedFilesView::setEntries(QString title, QList<filetree::Entry> entries, bool checkable,
                                  QSet<QString> checked, QString preferred) {
    if (impl->model->tree) {
        impl->scroll = verticalScrollBar()->value();
        if (preferred.isEmpty())
            preferred = currentPath();
    }
    if (!preferred.isEmpty())
        impl->preferred = std::move(preferred);
    impl->loading = true;
    setEnabled(false);
    impl->model->checkable = checkable;
    impl->task->submit({std::move(title), std::move(entries), std::move(checked)});
}
void ChangedFilesView::clear() {
    if (impl->model->tree) {
        impl->scroll = verticalScrollBar()->value();
        impl->preferred = currentPath();
    }
    impl->task->invalidate();
    impl->loading = false;
    setEnabled(true);
    impl->updating = true;
    impl->model->reset({});
    impl->updating = false;
}
void ChangedFilesView::setHeaderLabel(QString value) {
    impl->model->label = std::move(value);
    emit impl->model->headerDataChanged(Qt::Horizontal, 0, 0);
}
bool ChangedFilesView::loading() const { return impl->loading; }
QModelIndex ChangedFilesView::findPath(const QString &path) const {
    return impl->model->tree ? impl->model->node(impl->model->tree->paths.value(path, -1)) : QModelIndex{};
}
QString ChangedFilesView::currentPath() const { return currentIndex().data(Qt::UserRole).toString(); }
QSet<QString> ChangedFilesView::checkedPaths() const {
    return impl->model->tree ? impl->model->tree->selected : QSet<QString>{};
}
void ChangedFilesView::checkPath(const QString &path, bool checked) {
    if (loading())
        return;
    auto index = findPath(path);
    if (index.isValid())
        model()->setData(index, checked ? Qt::Checked : Qt::Unchecked, Qt::CheckStateRole);
}
