// SPDX-License-Identifier: GPL-3.0-only
#include "projectwindow_p.h"
void ProjectWindow::history(bool file, const QString &explicitPath) {
    auto path = !explicitPath.isNull() ? explicitPath : file ? docs.value(active()).path : QString();
    QDialog dlg(this);
    dlg.setWindowTitle("最近修改 · 72 小时");
    dlg.resize(690, 430);
    auto l = new QVBoxLayout(&dlg);
    auto scope = new QCheckBox("只看 " + path);
    scope->setChecked(!path.isEmpty());
    scope->setVisible(!path.isEmpty());
    l->addWidget(scope);
    auto list = new QListWidget;
    l->addWidget(list);
    auto more = new QPushButton("加载更早记录");
    l->addWidget(more);
    auto owner = ws;
    int generation = 0;
    qint64 cursor = 0;
    auto fill = [&](bool reset) {
        if (reset) {
            list->clear();
            cursor = std::numeric_limits<qint64>::max();
            ++generation;
        }
        more->setEnabled(false);
        auto request = generation;
        auto w = new QFutureWatcher<QList<Record>>(&dlg);
        connect(w, &QFutureWatcherBase::finished, &dlg, [&, w, request] {
            auto rows = w->result();
            w->deleteLater();
            if (request != generation)
                return;
            for (const auto &r : rows) {
                auto item =
                    new QListWidgetItem(QDateTime::fromSecsSinceEpoch(r.time).toString("MM-dd HH:mm:ss") +
                                            "    " + r.kind + "    " + r.path,
                                        list);
                item->setData(Qt::UserRole, r.id);
                item->setData(Qt::UserRole + 1, r.path);
                cursor = r.id;
            }
            if (!list->count()) {
                auto item = new QListWidgetItem("暂无记录 · 工作区打开后的文件变化会显示在这里", list);
                item->setFlags(Qt::NoItemFlags);
            }
            more->setVisible(rows.size() == 200);
            more->setEnabled(true);
        });
        auto query = scope->isChecked() ? path : QString{};
        w->setFuture(QtConcurrent::run([owner, query, cursor] { return owner->history(query, cursor); }));
    };
    fill(true);
    connect(more, &QPushButton::clicked, &dlg, [&] { fill(false); });
    connect(scope, &QCheckBox::toggled, &dlg, [&] { fill(true); });
    auto viewRecord = [&](QListWidgetItem *item) {
        if (!item || !item->data(Qt::UserRole).isValid() || !list->isEnabled())
            return;
        list->setEnabled(false);
        auto w = new QFutureWatcher<HistoryVersion>(&dlg);
        auto path = item->data(Qt::UserRole + 1).toString();
        auto id = item->data(Qt::UserRole).toLongLong();
        connect(w, &QFutureWatcherBase::finished, &dlg, [&, w, path] {
            auto r = w->result();
            w->deleteLater();
            list->setEnabled(true);
            if (!r.available) {
                QMessageBox::information(&dlg, "历史预览", "此版本已过期或没有可预览的正文");
                return;
            }
            auto e = new Editor;
            e->syntaxDiagnostic = [this, path](QString error) {
                message("语法着色 · " + path + " · " + error, systemmessages::State::Warning);
            };
            e->viewChanged = [this] { updateMode(); };
            e->load(ws->root + "/" + path, readText(r.after), true);
            e->setBaseline(readText(r.before));
            tabs->setCurrentIndex(
                tabs->addTab(e, projectIcon(path, false), "历史 · " + QFileInfo(path).fileName()));
            e->applyShortcuts();
            dlg.accept();
        });
        w->setFuture(QtConcurrent::run([owner, id] { return owner->record(id); }));
    };
    connect(list, &QListWidget::itemClicked, &dlg, viewRecord);
    connect(list, &QListWidget::itemActivated, &dlg, viewRecord);
    dlg.exec();
}

void ProjectWindow::rebuildExtensions(bool force) {
    auto issues = languages::reload(force);
    issues.append(plugins::reload(force));
    auto diagnostic = issues.join("\n");
    if (!diagnostic.isEmpty() && diagnostic != lastExtensionError)
        message("扩展配置未更新，保留上一有效版本：" + diagnostic, systemmessages::State::Warning);
    lastExtensionError = diagnostic;
    languageVersion = languages::registry().generation();
    pluginVersion = plugins::registry().generation();
    extensions->clear();
    extensions->addAction("加载扩展目录…", this, [this] {
        auto directory = QFileDialog::getExistingDirectory(this, "选择命令插件、语言包或运行类型扩展");
        if (directory.isEmpty())
            return;
        auto type = QFileInfo::exists(directory + "/launch.json")     ? QString("launchProviders")
                    : QFileInfo::exists(directory + "/language.json") ? QString("languages")
                                                                      : QString("plugins");
        auto list = QSettings().value(type).toStringList();
        if (!list.contains(directory))
            list << directory;
        auto errors = type == "launchProviders" ? launches::Registry(list).errors()
                      : type == "languages"     ? languages::registry().reload(list, true)
                                                : plugins::registry().reload(list, true);
        if (!errors.isEmpty()) {
            QMessageBox::warning(this, "扩展加载失败", errors.join("\n"));
            return;
        }
        QSettings().setValue(type, list);
        rebuildExtensions();
        if (runController)
            runController->refreshProviders();
        for (auto editor : docs.keys())
            editor->refreshLanguages();
    });
    extensions->addAction("刷新扩展", this, [this] {
        rebuildExtensions(true);
        if (runController)
            runController->refreshProviders();
        for (auto editor : docs.keys())
            editor->refreshLanguages();
    });
    auto remove = extensions->addMenu("移除扩展");
    for (auto type : {QString("languages"), QString("plugins"), QString("launchProviders")})
        for (auto directory : QSettings().value(type).toStringList()) {
            auto action = remove->addAction(QFileInfo(directory).fileName());
            action->setToolTip(directory);
            connect(action, &QAction::triggered, this, [this, type, directory] {
                auto list = QSettings().value(type).toStringList();
                list.removeAll(directory);
                QSettings().setValue(type, list);
                rebuildExtensions(true);
                if (runController)
                    runController->refreshProviders();
                for (auto editor : docs.keys())
                    editor->refreshLanguages();
            });
        }
    remove->setEnabled(!remove->actions().isEmpty());
    extensions->addSeparator();
    for (const auto &command : plugins::registry().commands()) {
        auto action = extensions->addAction(command.title, this, [this, command] {
            auto selection = active() ? active()->code->selectedText() : QString{};
            auto root = ws->root;
            auto accepted = extensionTasks->run(
                [command, selection](processes::Cancellation token) {
                    return plugins::invoke(command, selection, token);
                },
                [this, command, root](processes::Result result) {
                    auto response = plugins::response(result);
                    systemmessages::center().publish(
                        "扩展", command.title,
                        response.error.isEmpty() ? systemmessages::State::Success
                                                 : systemmessages::State::Error,
                        response.error.isEmpty() ? response.message : response.error, root);
                });
            if (!accepted)
                message("扩展任务已达到并发上限，请等待当前任务结束。", systemmessages::State::Warning);
        });
        shortcuts::bind(action, "plugin/" + command.id, "扩展");
        addAction(action);
    }
}
