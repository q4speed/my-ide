// SPDX-License-Identifier: GPL-3.0-only
#include "runcontroller.h"
#include "activityicons.h"
#include "latesttask.h"
#include "runconfigurationdialog.h"
#include "systemmessages.h"
namespace {
QThreadPool &preparePool() {
    static QThreadPool p;
    static bool set = [] {
        p.setMaxThreadCount(2);
        return true;
    }();
    Q_UNUSED(set);
    return p;
}
launches::Registry providers() {
    return launches::Registry(QSettings().value("launchProviders").toStringList());
}
} // namespace
struct RunController::Impl {
    RunController *api;
    QWidget *owner;
    QComboBox *combo;
    QString root, currentFile, lastSelected = "@file";
    launches::Registry registry;
    QList<launches::Config> configs;
    std::optional<launches::Config> temporary;
    bool updating = false;
    quint64 revision = 0;
    struct Input {
        launches::Registry registry;
        QString root;
        launches::Config config;
        bool debug;
        quint64 revision;
    };
    struct Output {
        launches::Plan plan;
        launches::Config config;
        quint64 revision;
    };
    LatestTask<Input, Output> *task;
    Impl(RunController *controller, QWidget *widget) : api(controller), owner(widget) {
        combo = new QComboBox(widget);
        combo->setObjectName("runConfigurationSelector");
        combo->setMinimumWidth(160);
        combo->setMaximumWidth(260);
        combo->setToolTip("Run / Debug configuration");
        task = new LatestTask<Input, Output>(api, &preparePool(), [](auto input, auto token) {
            return Output{input.registry.resolve(input.root, input.config, input.debug, token), input.config,
                          input.revision};
        });
        task->completed = [this](Output out) {
            combo->setEnabled(true);
            if (out.revision != revision)
                return;
            if (!out.plan.error.isEmpty()) {
                systemmessages::center().publish("Run", out.config.name, systemmessages::State::Error,
                                                 out.plan.error, root);
                QMessageBox::warning(owner, "Run / Debug", out.plan.error);
                return;
            }
            if (api->execute)
                api->execute(out.config, out.plan);
        };
        QObject::connect(combo, &QComboBox::activated, api, [this](int row) {
            if (updating)
                return;
            if (combo->itemData(row).toString() == "@edit") {
                combo->setCurrentIndex(qMax(0, combo->findData(lastSelected)));
                api->edit();
                return;
            }
            task->invalidate();
            ++revision;
            auto id = combo->currentData().toString();
            lastSelected = id;
            if (api->stateChanged)
                api->stateChanged();
            if (!id.startsWith('@'))
                QSettings().setValue(selectionKey(), id);
        });
    }
    QString selectionKey() const {
        return "launchSelected/" +
               QString(QCryptographicHash::hash(root.toUtf8(), QCryptographicHash::Sha256).toHex());
    }
    launches::Config current() const {
        auto id = combo->currentData().toString();
        if (id == "@temporary" && temporary)
            return *temporary;
        if (id == "@file")
            return fileConfig();
        for (auto c : configs)
            if (c.id == id)
                return c;
        return {};
    }
    launches::Config fileConfig() const {
        launches::Config c;
        c.id = "current-file:" +
               QString(QCryptographicHash::hash(currentFile.toUtf8(), QCryptographicHash::Sha256).toHex());
        c.name = QFileInfo(currentFile).fileName();
        if (currentFile.isEmpty())
            return {};
        if (currentFile.endsWith(".py", Qt::CaseInsensitive)) {
            c.type = "builtin.python";
            c.options = {{"interpreter", "python3"}, {"targetKind", "script"}, {"target", currentFile}};
        } else if (currentFile.endsWith(".sh", Qt::CaseInsensitive)) {
#ifdef Q_OS_WIN
            return {};
#else
            c.type = "builtin.command";
            c.options = {{"command", "/bin/sh"}};
            c.arguments = {currentFile};
#endif
        } else if (QFileInfo(currentFile).isExecutable()) {
            c.type = "builtin.executable";
            c.options = {{"program", currentFile}, {"adapter", "lldb-dap"}};
        }
        return c;
    }
    void reload(QString chosen = {}) {
        auto candidate = providers();
        if (candidate.errors().isEmpty())
            registry = std::move(candidate);
        else
            systemmessages::center().publish("Run", "运行扩展加载失败", systemmessages::State::Warning,
                                             candidate.errors().join("\n"), root);
        updating = true;
        auto stored = launches::Store(root).load();
        configs = stored.configs;
        auto old = chosen.isEmpty() ? combo->currentData().toString() : chosen;
        if (old.isEmpty())
            old = QSettings().value(selectionKey()).toString();
        combo->clear();
        combo->addItem("Current File", "@file");
        for (auto c : configs)
            combo->addItem(c.name, c.id);
        if (temporary)
            combo->addItem(temporary->name + " · temporary", "@temporary");
        combo->insertSeparator(combo->count());
        combo->addItem("Edit Configurations…", "@edit");
        auto i = combo->findData(old);
        combo->setCurrentIndex(i < 0 ? 0 : i);
        lastSelected = combo->currentData().toString();
        updating = false;
        if (api->stateChanged)
            api->stateChanged();
        combo->setToolTip(stored.error.isEmpty() ? "Run / Debug configuration" : stored.error);
    }
    void start(launches::Config c, bool debug) {
        if (root.isEmpty())
            return;
        if (c.type.isEmpty()) {
            api->edit();
            return;
        }
        task->invalidate();
        ++revision;
        combo->setEnabled(true);
        if (api->beforeRun && !api->beforeRun())
            return;
        combo->setEnabled(false);
        task->submit({registry, root, c, debug, revision});
    }
};
RunController::RunController(QWidget *owner) : QObject(owner), impl(std::make_unique<Impl>(this, owner)) {}
RunController::~RunController() = default;
QWidget *RunController::selector() const { return impl->combo; }
void RunController::setProject(QString root) {
    impl->task->invalidate();
    ++impl->revision;
    impl->root = root;
    impl->temporary.reset();
    impl->reload();
}
void RunController::setCurrentFile(QString path) {
    if (impl->currentFile == path)
        return;
    impl->currentFile = path;
    if (stateChanged)
        stateChanged();
}
void RunController::run(bool debug) { impl->start(impl->current(), debug); }
void RunController::edit() {
    impl->task->invalidate();
    ++impl->revision;
    impl->combo->setEnabled(true);
    auto previous = impl->combo->currentData().toString();
    auto add = previous == "@temporary" ? impl->temporary : std::optional<launches::Config>{};
    auto result = editRunConfigurations(impl->owner, impl->root, impl->registry, impl->current().id, add);
    impl->reload(result.saved ? result.selected : previous);
}
void RunController::entry(const launches::Entry &entry, launches::EntryAction action) {
    launches::Config c;
    c.id = "entry:" + QString(QCryptographicHash::hash((entry.type + entry.file + entry.id).toUtf8(),
                                                       QCryptographicHash::Sha256)
                                  .toHex());
    c.name = entry.name;
    c.type = entry.type;
    c.options = entry.options;
    for (auto field : impl->registry.type(c.type).fields)
        if (field.kind == "file" || field.kind == "directory") {
            auto value = c.options[field.key].toString();
            if (QDir::isAbsolutePath(value)) {
                auto relative = QDir(impl->root).relativeFilePath(value);
                if (!relative.startsWith("../"))
                    c.options[field.key] = relative;
            }
        }

    if (action == launches::EntryAction::Save) {
        auto previous = impl->combo->currentData().toString();
        auto result = editRunConfigurations(impl->owner, impl->root, impl->registry, {}, c);
        impl->reload(result.saved ? result.selected : previous);
        return;
    }
    impl->temporary = c;
    impl->reload("@temporary");
    impl->start(c, action == launches::EntryAction::Debug);
}

bool RunController::canRun() const { return !impl->registry.type(impl->current().type).id.isEmpty(); }
bool RunController::canDebug() const { return impl->registry.type(impl->current().type).debug; }
void RunController::refreshProviders() {
    impl->task->invalidate();
    ++impl->revision;
    impl->combo->setEnabled(true);
    impl->reload();
}

QString RunController::selectedId() const { return impl->current().id; }
