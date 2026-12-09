#include "console.h"
#include "activityicons.h"
#include "appearance.h"
#include "gitlogpanel.h"
#include "logview.h"
#include "processsupervisor.h"
#include "systemmessages.h"
#ifdef Q_OS_UNIX
#include <signal.h>
#include <unistd.h>
#endif

Console::Console(QWidget *parent) : QWidget(parent) {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    tabs = new QTabWidget;
    tabs->setTabsClosable(true);
    layout->addWidget(tabs);
    connect(tabs, &QTabWidget::tabCloseRequested, this, [this](int n) {
        auto page = tabs->widget(n);
        cancelRestart(page);
        if (auto d = debuggers.take(page)) {
            d->processHandle()->setProperty("userStopped", true);
            d->stop();
        }
        auto p = sessions.value(page);
        if (p && processes::active(p)) {
            stopProcess(p);
            return;
        }
        plans.remove(page);
        sessions.remove(page);
        tabs->removeTab(n);
        page->deleteLater();
        if (!tabs->count())
            hide();
    });
    hide();
}
QProcess *Console::launch(const QString &root, const QString &title, const QString &program, QStringList args,
                          QProcessEnvironment environment) {
    return launchOnPage(root, title, program, args, environment, nullptr);
}
QProcess *Console::launchOnPage(const QString &root, const QString &title, const QString &program,
                                QStringList args, QProcessEnvironment environment, QWidget *page) {
    bool opening = isHidden();
    show();
    if (!page)
        page = new QWidget;
    auto layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    auto log = new LogView;
    log->setReadOnly(true);
    log->setMaximumBlockCount(6000);
    log->setFont(appearance::codeFont());
    layout->addWidget(log);
    log->lineClicked = [this, root](QString line) {
        static QRegularExpression re(R"(([^\s()]+?):(\d+)(?::\d+)?)");
        auto m = re.match(line);
        if (m.hasMatch() && openLocation)
            openLocation(QDir(root).absoluteFilePath(m.captured(1)), m.captured(2).toInt());
    };
    auto search = new QLineEdit;
    search->setPlaceholderText("搜索此进程的输出，回车查找下一处");
    layout->addWidget(search);
    connect(search, &QLineEdit::returnPressed, log, [log, search] {
        if (search->text().isEmpty())
            return;
        if (!log->find(search->text())) {
            log->moveCursor(QTextCursor::Start);
            log->find(search->text());
        }
    });
    auto input = new QLineEdit;
    input->setPlaceholderText("输入命令或程序输入，回车发送");
    layout->addWidget(input);
    auto p = processes::create(page);
    sessions[page] = p;
    p->setWorkingDirectory(root);
    if (!environment.isEmpty())
        p->setProcessEnvironment(environment);
    p->setProcessChannelMode(QProcess::MergedChannels);
    auto buffer = std::make_shared<QByteArray>();
    auto decoder = std::make_shared<QStringDecoder>(QStringDecoder::Utf8);
    auto flush = [log, buffer, decoder] {
        if (buffer->isEmpty())
            return;
        bool tail = log->verticalScrollBar()->value() >= log->verticalScrollBar()->maximum() - 2;
        QTextCursor c(log->document());
        c.movePosition(QTextCursor::End);
        c.insertText(QString((*decoder)(*buffer)));
        constexpr int maximumCharacters = 2 * 1024 * 1024;
        if (log->document()->characterCount() > maximumCharacters) {
            QTextCursor trim(log->document());
            trim.setPosition(0);
            trim.setPosition(log->document()->characterCount() - maximumCharacters, QTextCursor::KeepAnchor);
            trim.removeSelectedText();
            trim.insertText("[较早输出已截断]\n");
        }
        buffer->clear();
        if (tail)
            log->verticalScrollBar()->setValue(log->verticalScrollBar()->maximum());
    };
    auto timer = new QTimer(page);
    timer->setInterval(75);
    connect(timer, &QTimer::timeout, page, flush);
    timer->start();
    connect(p, &QProcess::readyRead, page, [p, buffer] {
        buffer->append(p->readAll());
        if (buffer->size() > 512 * 1024)
            *buffer = "[输出过快，已截断]\n" + buffer->right(256 * 1024);
    });
    connect(p, &QProcess::finished, page, [=](int code, QProcess::ExitStatus) {
        flush();
        timer->stop();
        log->appendPlainText(p->property("userStopped").toBool() ? "\n[已停止]"
                                                                 : QString("\n[进程结束 · %1]").arg(code));
        input->setEnabled(false);
    });
    connect(p, &QProcess::errorOccurred, page, [=](QProcess::ProcessError error) {
        if (error != QProcess::Crashed || !p->property("userStopped").toBool())
            log->appendPlainText(p->errorString());
    });
    connect(input, &QLineEdit::returnPressed, page, [=] {
        auto s = input->text();
        p->write(s.toLocal8Bit() + "\n");
        input->clear();
    });
    if (tabs->indexOf(page) < 0)
        tabs->addTab(page, title);
    else
        tabs->setTabText(tabs->indexOf(page), title);
    tabs->setCurrentWidget(page);
    log->appendPlainText("$ " + program + " " + args.join(' '));
    sizeNewPanel(opening);
    launches::Config config;
    config.id = "console:" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    config.name = title;
    config.type = "builtin.command";
    launches::Plan plan;
    plan.program = program;
    plan.arguments = args;
    plan.cwd = root;
    plan.environment = environment;
    plans[page] = {config, plan};
    addSessionControls(page, layout, log, p);
    p->start(program, args);
    return p;
}
void Console::terminal(const QString &root) {
#ifdef Q_OS_WIN
    launch(root, "终端", "cmd.exe", {"/Q"});
#elif defined(Q_OS_MACOS)
    launch(root, "终端", "/usr/bin/script",
           {"-q", "/dev/null", qEnvironmentVariable("SHELL", "/bin/zsh"), "-i"});
#else
    launch(root, "终端", qEnvironmentVariable("SHELL", "/bin/sh"), {"-i"});
#endif
}
QProcess *Console::startDebug(const launches::Config &config, const launches::Plan &plan, QWidget *page) {
    bool opening = isHidden();
    show();
    if (!page)
        page = new QWidget;
    auto layout = new QVBoxLayout(page);
    auto d = new DebugSession(page);
    debuggers.insert(page, d);
    layout->setContentsMargins(0, 0, 0, 0);
    auto log = new LogView;
    log->setFont(appearance::codeFont());
    log->setReadOnly(true);
    log->setMaximumBlockCount(4000);
    layout->addWidget(log);
    auto input = new QLineEdit;
    input->setObjectName("debugExpression");
    input->setEnabled(false);
    input->setPlaceholderText("暂停时输入表达式");
    layout->addWidget(input);
    connect(input, &QLineEdit::returnPressed, d, [d, input] {
        d->evaluate(input->text());
        input->clear();
    });
    d->output = [log](QString text) { log->appendPlainText(text.trimmed()); };
    d->ended = [log, input] {
        log->appendPlainText("[调试结束]");
        input->setEnabled(false);
    };
    d->location = openLocation;
    for (auto it = breakpoints.begin(); it != breakpoints.end(); ++it)
        d->setBreakpoints(it.key(), it.value());
    if (tabs->indexOf(page) < 0)
        tabs->addTab(page, "Debug · " + config.name);
    else
        tabs->setTabText(tabs->indexOf(page), "Debug · " + config.name);
    tabs->setCurrentWidget(page);
    sizeNewPanel(opening);
    addSessionControls(page, layout, log, d->processHandle());
    d->startConfigured(plan.program, plan.arguments, plan.cwd, plan.adapterId, plan.debugArguments,
                       plan.environment, plan.debugTransport);
    return d->processHandle();
}
void Console::stopProcess(QProcess *process) {
    if (process)
        process->setProperty("userStopped", true);
    processes::stop(process);
}
bool Console::hasRunningSessions() const {
    for (auto process : sessions)
        if (processes::active(process))
            return true;
    for (auto debug : debuggers)
        if (debug->running())
            return true;
    return false;
}
void Console::toggleBreakpoint(const QString &path, int line) {
    auto &lines = breakpoints[path];
    if (!lines.removeOne(line))
        lines << line;
    for (auto d : debuggers)
        d->setBreakpoints(path, lines);
}
bool Console::canStop() const {
    auto page = tabs->currentWidget();
    auto p = sessions.value(page);
    auto d = debuggers.value(page);
    return (page && page->property("restartPending").toBool()) || (p && processes::active(p)) ||
           (d && d->running());
}
void Console::stop() {
    cancelRestart(tabs->currentWidget());
    if (auto d = debuggers.value(tabs->currentWidget())) {
        d->processHandle()->setProperty("userStopped", true);
        d->stop();
    }
    stopProcess(sessions.value(tabs->currentWidget()));
    refreshSessionControls(tabs->currentWidget());
}
void Console::stopAll() {
    for (auto timer : findChildren<QTimer *>("runRestartTimer")) {
        if (auto page = qobject_cast<QWidget *>(timer->parent()))
            page->setProperty("restartPending", false);
        timer->stop();
        timer->deleteLater();
    }
    for (auto d : debuggers) {
        d->processHandle()->setProperty("userStopped", true);
        d->stop();
    }
    for (auto p : sessions)
        stopProcess(p);
}

void Console::showGitLog(const QString &root, const QString &path) {
    GitLogPanel *panel = nullptr;
    for (int i = 0; i < tabs->count(); ++i)
        if ((panel = dynamic_cast<GitLogPanel *>(tabs->widget(i))))
            break;
    if (!panel) {
        panel = new GitLogPanel(root, path, tabs);
        panel->openFile = [this](QString path) {
            if (openLocation)
                openLocation(path, 0);
        };
        tabs->addTab(panel, "Git · Log");
    } else
        panel->setPath(path);
    tabs->setCurrentWidget(panel);
    show();
    if (auto splitter = qobject_cast<QSplitter *>(parentWidget())) {
        auto sizes = splitter->sizes();
        if (sizes.size() == 2 && sizes[1] < 300) {
            int total = sizes[0] + sizes[1];
            splitter->setSizes({qMax(180, total - 340), 340});
        }
    }
}

void Console::refreshGitLog() {
    for (int i = 0; i < tabs->count(); ++i)
        if (auto panel = dynamic_cast<GitLogPanel *>(tabs->widget(i)))
            panel->refresh();
}

void Console::start(const launches::Config &config, const launches::Plan &plan) {
    startSession(config, plan);
}
void Console::startSession(const launches::Config &config, const launches::Plan &plan, QWidget *page) {
    auto active = runningConfigs.value(config.id);
    for (auto it = active.begin(); it != active.end();)
        if (!*it || !processes::active(it->data()))
            it = active.erase(it);
        else
            ++it;
    if (!config.multiple && !active.isEmpty()) {
        if (auto page = runPages.value(active.first()))
            tabs->setCurrentWidget(page);
        show();
        systemmessages::center().publish("Run", config.name + " · 已在运行", systemmessages::State::Info,
                                         "可使用 Restart 重启，或在配置中启用 Allow multiple instances。",
                                         plan.cwd);
        return;
    }
    if (page && !clearSession(page))
        return;
    auto process = plan.debug ? startDebug(config, plan, page)
                              : launchOnPage(plan.cwd, config.name, plan.program, plan.arguments,
                                             plan.environment, page);
    if (!process)
        return;
    runningConfigs[config.id] = active;
    runningConfigs[config.id] << process;
    page = tabs->currentWidget();
    runPages[process] = page;
    plans[page] = {config, plan};
    refreshSessionControls(page);
    connect(process, &QProcess::errorOccurred, page, [this, config, plan, process](auto error) {
        if (error == QProcess::Crashed && process->property("userStopped").toBool())
            return;
        systemmessages::center().publish("Run", config.name, systemmessages::State::Error,
                                         process->errorString(), plan.cwd);
    });
    connect(process, &QProcess::finished, page,
            [config, plan, process](int exit, QProcess::ExitStatus status) {
                systemmessages::center().publish(
                    "Run", config.name + " · exit " + QString::number(exit),
                    process->property("userStopped").toBool()     ? systemmessages::State::Canceled
                    : status == QProcess::NormalExit && exit == 0 ? systemmessages::State::Success
                                                                  : systemmessages::State::Error,
                    {}, plan.cwd);
            });
}
bool Console::canRestart() const { return plans.contains(tabs->currentWidget()); }
void Console::restartCurrent() {
    auto page = tabs->currentWidget();
    if (!plans.contains(page) || page->property("restartPending").toBool())
        return;
    auto pair = plans.value(page);
    auto old = debuggers.contains(page) ? debuggers.value(page)->processHandle() : sessions.value(page);
    stop();
    page->setProperty("restartPending", true);
    auto timer = new QTimer(page);
    timer->setObjectName("runRestartTimer");
    auto elapsed = std::make_shared<QElapsedTimer>();
    elapsed->start();
    QPointer<QProcess> previous = old;
    QPointer<QWidget> target = page;
    timer->setInterval(40);
    connect(timer, &QTimer::timeout, this, [this, timer, elapsed, previous, target, pair] {
        if (!target || tabs->indexOf(target) < 0) {
            timer->stop();
            timer->deleteLater();
            return;
        }
        if (!previous || !processes::active(previous)) {
            timer->stop();
            // The page contents are rebuilt below; keep the currently emitting timer alive until return.
            timer->setParent(this);
            timer->deleteLater();
            target->setProperty("restartPending", false);
            startSession(pair.first, pair.second, target);
        } else if (elapsed->elapsed() > 4000) {
            timer->stop();
            timer->deleteLater();
            target->setProperty("restartPending", false);
            refreshSessionControls(target);
            systemmessages::center().publish("Run", pair.first.name + " · 未重启",
                                             systemmessages::State::Error, "旧进程尚未退出。",
                                             pair.second.cwd);
        }
    });
    timer->start();
    refreshSessionControls(page);
}
bool Console::clearSession(QWidget *page) {
    if (tabs->indexOf(page) < 0)
        return false;
    auto debug = debuggers.value(page);
    QPointer<QProcess> process = debug ? debug->processHandle() : sessions.value(page);
    if (process && processes::active(process))
        return false;
    for (auto timer : page->findChildren<QTimer *>())
        timer->stop();
    if (process)
        QObject::disconnect(process, nullptr, page, nullptr);
    debuggers.remove(page);
    sessions.remove(page);
    plans.remove(page);
    for (auto it = runPages.begin(); it != runPages.end();) {
        if (it.value() == page)
            it = runPages.erase(it);
        else
            ++it;
    }
    for (const auto &key : runningConfigs.keys()) {
        auto &list = runningConfigs[key];
        for (auto it = list.begin(); it != list.end();) {
            if (!*it || it->data() == process)
                it = list.erase(it);
            else
                ++it;
        }
        if (list.isEmpty())
            runningConfigs.remove(key);
    }
    qDeleteAll(page->children());
    if (process)
        delete process.data();
    return true;
}
void Console::cancelRestart(QWidget *page) {
    if (!page)
        return;
    for (auto timer : page->findChildren<QTimer *>("runRestartTimer")) {
        timer->stop();
        timer->deleteLater();
    }
    page->setProperty("restartPending", false);
}

bool Console::canStopConfiguration(const QString &id) const {
    if (id.isEmpty())
        return canStop();
    for (auto process : runningConfigs.value(id))
        if (process && processes::active(process))
            return true;
    return canStop();
}
bool Console::canRestartConfiguration(const QString &id) const {
    if (id.isEmpty())
        return canRestart();
    for (auto value : plans)
        if (value.first.id == id)
            return true;
    return canRestart();
}
void Console::stopConfiguration(const QString &id) {
    for (auto timer : findChildren<QTimer *>("runRestartTimer")) {
        auto page = qobject_cast<QWidget *>(timer->parent());
        if (!page || (!id.isEmpty() && plans.value(page).first.id != id))
            continue;
        page->setProperty("restartPending", false);
        timer->stop();
        timer->deleteLater();
    }
    if (id.isEmpty()) {
        stop();
        return;
    }
    bool stopped = false;
    for (auto process : runningConfigs.value(id))
        if (process && processes::active(process)) {
            stopped = true;
            bool debug = false;
            for (auto session : debuggers)
                if (session->processHandle() == process) {
                    session->processHandle()->setProperty("userStopped", true);
                    session->stop();
                    debug = true;
                    break;
                }
            if (!debug)
                stopProcess(process);
        }
    if (!stopped)
        stop();
}
void Console::restartConfiguration(const QString &id) {
    auto current = tabs->currentWidget();
    if (plans.contains(current) && plans.value(current).first.id == id) {
        restartCurrent();
        return;
    }
    if (id.isEmpty()) {
        restartCurrent();
        return;
    }
    for (int i = tabs->count() - 1; i >= 0; --i) {
        auto page = tabs->widget(i);
        if (plans.contains(page) && plans.value(page).first.id == id) {
            tabs->setCurrentWidget(page);
            restartCurrent();
            return;
        }
    }
    restartCurrent();
}

void Console::sizeNewPanel(bool opening) {
    if (!opening)
        return;
    if (auto split = qobject_cast<QSplitter *>(parentWidget())) {
        auto sizes = split->sizes();
        if (sizes.size() == 2) {
            int total = sizes[0] + sizes[1];
            int output = qMin(280, qMax(200, total / 3));
            split->setSizes({qMax(180, total - output), output});
        }
    }
}

void Console::addSessionControls(QWidget *page, QVBoxLayout *layout, QPlainTextEdit *log, QProcess *process) {
    auto bar = new QFrame(page);
    bar->setObjectName("sessionToolbar");
    auto row = new QHBoxLayout(bar);
    row->setContentsMargins(6, 3, 8, 3);
    row->setSpacing(4);
    auto button = [&](QString id, QString tip, Activity icon, std::function<void()> clicked) {
        auto b = new QToolButton(bar);
        b->setObjectName(id);
        b->setIcon(activityIcon(icon));
        b->setIconSize(QSize(20, 20));
        b->setFixedSize(30, 30);
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        row->addWidget(b);
        connect(b, &QToolButton::clicked, page, std::move(clicked));
    };
    button("sessionRestart", "Restart · 重新运行此会话", Activity::Refresh, [this, page] {
        tabs->setCurrentWidget(page);
        restartCurrent();
    });
    button("sessionStop", "Stop · 停止此会话", Activity::Stop, [this, page] {
        tabs->setCurrentWidget(page);
        stop();
    });
    if (auto debug = debuggers.value(page)) {
        button("sessionContinue", "Continue · 继续执行", Activity::Continue,
               [debug] { debug->resume(false); });
        button("sessionStepOver", "Step Over · 单步跳过", Activity::StepOver,
               [debug] { debug->resume(true); });
        debug->stateChanged = [this, page] { refreshSessionControls(page); };
    }
    button("sessionClear", "Clear · 清空此会话日志", Activity::Clear, [log] { log->clear(); });
    row->addStretch();
    auto status = new QLabel(bar);
    status->setObjectName("sessionStatus");
    status->setProperty("role", "muted");
    row->addWidget(status);
    layout->insertWidget(0, bar);
    // A parent process can exit before its supervised child group is reaped.
    // Poll only during that short cleanup phase, never for an idle console.
    auto cleanup = new QTimer(page);
    cleanup->setInterval(100);
    connect(cleanup, &QTimer::timeout, page, [this, page, process, cleanup] {
        refreshSessionControls(page);
        if (!processes::active(process))
            cleanup->stop();
    });
    connect(process, &QProcess::stateChanged, page, [this, page, process, cleanup](auto state) {
        refreshSessionControls(page);
        if (state == QProcess::NotRunning && processes::active(process))
            cleanup->start();
    });
    connect(process, &QProcess::errorOccurred, page, [this, page](auto) { refreshSessionControls(page); });
    refreshSessionControls(page);
}
void Console::refreshSessionControls(QWidget *page) {
    if (!page)
        return;
    const auto debug = debuggers.value(page);
    const auto process = debug ? debug->processHandle() : sessions.value(page);
    const bool active = process && processes::active(process);
    const bool stopping = active && process->property("userStopped").toBool();
    const bool pending = page->property("restartPending").toBool();
    const bool paused = active && !stopping && !pending && debug && debug->paused();
    auto enable = [&](const char *id, bool value) {
        if (auto b = page->findChild<QToolButton *>(id))
            b->setEnabled(value);
    };
    enable("sessionStop", pending || (active && !stopping));
    enable("sessionRestart", plans.contains(page) && !pending);
    enable("sessionContinue", paused);
    enable("sessionStepOver", paused);
    if (auto input = page->findChild<QLineEdit *>("debugExpression"))
        input->setEnabled(paused);
    if (auto status = page->findChild<QLabel *>("sessionStatus"))
        status->setText(pending                                  ? "重启中…"
                        : !active                                ? "已结束"
                        : stopping                               ? "停止中…"
                        : process->state() == QProcess::Starting ? "启动中…"
                        : paused                                 ? "已暂停"
                                                                 : "运行中");
}
