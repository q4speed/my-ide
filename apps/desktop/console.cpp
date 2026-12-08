#include "console.h"
#include "gitlogpanel.h"
#include "appearance.h"
#include "processsupervisor.h"
#ifdef Q_OS_UNIX
#include <signal.h>
#include <unistd.h>
#endif

namespace {
class LogView : public QPlainTextEdit {
  public:
    std::function<void(QString)> lineClicked;
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        QPlainTextEdit::mouseDoubleClickEvent(e);
        if (lineClicked)
            lineClicked(cursorForPosition(e->position().toPoint()).block().text());
    }
};
} // namespace
Console::Console(QWidget *parent) : QWidget(parent) {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    tabs = new QTabWidget;
    tabs->setTabsClosable(true);
    layout->addWidget(tabs);
    connect(tabs, &QTabWidget::tabCloseRequested, this, [this](int n) {
        auto page = tabs->widget(n);
        if (auto d = debuggers.take(page))
            d->stop();
        auto p = sessions.value(page);
        if (p && processes::active(p)) {
            stopProcess(p);
            return;
        }
        sessions.remove(page);
        tabs->removeTab(n);
        page->deleteLater();
        if (!tabs->count())
            hide();
    });
    hide();
}
void Console::launch(const QString &root, const QString &title, const QString &program, QStringList args) {
    show();
    auto page = new QWidget;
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
    p->setProcessChannelMode(QProcess::MergedChannels);
    auto buffer = std::make_shared<QByteArray>();
    auto decoder=std::make_shared<QStringDecoder>(QStringDecoder::Utf8);
    auto flush = [log, buffer,decoder] {
        if (buffer->isEmpty())
            return;
        bool tail = log->verticalScrollBar()->value() >= log->verticalScrollBar()->maximum() - 2;
        QTextCursor c(log->document());
        c.movePosition(QTextCursor::End);
        c.insertText(QString((*decoder)(*buffer)));
        constexpr int maximumCharacters=2*1024*1024;
        if(log->document()->characterCount()>maximumCharacters){QTextCursor trim(log->document());trim.setPosition(0);trim.setPosition(log->document()->characterCount()-maximumCharacters,QTextCursor::KeepAnchor);trim.removeSelectedText();trim.insertText("[较早输出已截断]\n");}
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
        log->appendPlainText(QString("\n[进程结束 · %1]").arg(code));
        input->setEnabled(false);
    });
    connect(p, &QProcess::errorOccurred, page,
            [=](QProcess::ProcessError) { log->appendPlainText(p->errorString()); });
    connect(input, &QLineEdit::returnPressed, page, [=] {
        auto s = input->text();
        p->write(s.toLocal8Bit() + "\n");
        input->clear();
    });
    tabs->setCurrentIndex(tabs->addTab(page, title));
    log->appendPlainText("$ " + program + " " + args.join(' '));
    p->start(program, args);
}
void Console::run(const QString &root) {
    QString key =
        "run/" + QString(QCryptographicHash::hash(root.toUtf8(), QCryptographicHash::Sha256).toHex());
    QString command = QSettings().value(key).toString();
    if (command.isEmpty() && QFileInfo::exists(root + "/CMakeLists.txt"))
        command = "cmake -S . -B build && cmake --build build";
    if (command.isEmpty() && QFileInfo::exists(root + "/package.json")) {
        QFile f(root + "/package.json");
        if (f.open(QIODevice::ReadOnly)) {
            auto scripts = QJsonDocument::fromJson(f.readAll()).object()["scripts"].toObject();
            if (scripts.contains("dev"))
                command = "npm run dev";
            else if (scripts.contains("start"))
                command = "npm start";
        }
    }
    bool ok = false;
    command = QInputDialog::getText(this, "运行项目", "启动命令 · " + root, QLineEdit::Normal, command, &ok);
    if (!ok || command.trimmed().isEmpty())
        return;
    QSettings().setValue(key, command);
#ifdef Q_OS_WIN
    launch(root, "运行", "cmd.exe", {"/c", command});
#else
    launch(root, "运行", qEnvironmentVariable("SHELL", "/bin/sh"), {"-lc", command});
#endif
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
void Console::debug(const QString &root, const QString &file) {
    bool python = file.endsWith(".py");
    QString program = file;
    if (!python) {
        program = QFileDialog::getOpenFileName(this, "选择要调试的可执行文件", root);
        if (program.isEmpty())
            return;
    }
    auto key = python ? "debug/python" : "debug/lldb";
    QString adapter = QSettings().value(key, python ? "python3" : "lldb-dap").toString();
    bool ok = false;
    adapter = QInputDialog::getText(this, "启动调试器",
                                    python ? "Python 解释器（已安装 debugpy）" : "LLDB DAP 适配器",
                                    QLineEdit::Normal, adapter, &ok);
    if (!ok || adapter.isEmpty())
        return;
    QSettings().setValue(key, adapter);
    show();
    auto page = new QWidget;
    auto layout = new QVBoxLayout(page);
    auto controls = new QHBoxLayout;
    auto d = new DebugSession(page);
    debuggers.insert(page, d);
    for (bool step : {false, true}) {
        auto b = new QPushButton(step ? "单步" : "继续");
        controls->addWidget(b);
        connect(b, &QPushButton::clicked, d, [d, step] { d->resume(step); });
    }
    layout->addLayout(controls);
    auto log = new QPlainTextEdit;
    log->setFont(appearance::codeFont());
    log->setReadOnly(true);
    log->setMaximumBlockCount(4000);
    layout->addWidget(log);
    auto input = new QLineEdit;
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
    tabs->setCurrentIndex(tabs->addTab(page, "调试 · " + QFileInfo(program).fileName()));
    d->start(adapter, python ? QStringList{"-m", "debugpy.adapter"} : QStringList{}, root, program,
             python ? "python" : "lldb");
}
void Console::stopProcess(QProcess* process){processes::stop(process);}
bool Console::hasRunningSessions()const{for(auto process:sessions)if(processes::active(process))return true;for(auto debug:debuggers)if(debug->running())return true;return false;}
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
    return (p && processes::active(p)) || (d && d->running());
}
void Console::stop() {
    if (auto d = debuggers.value(tabs->currentWidget()))
        d->stop();
    stopProcess(sessions.value(tabs->currentWidget()));
}
void Console::stopAll() {
    for (auto d : debuggers)
        d->stop();
    for (auto p : sessions)
        stopProcess(p);
}

void Console::showGitLog(const QString& root,const QString& path){
    GitLogPanel* panel=nullptr;for(int i=0;i<tabs->count();++i)if((panel=dynamic_cast<GitLogPanel*>(tabs->widget(i))))break;
    if(!panel){panel=new GitLogPanel(root,path,tabs);panel->openFile=[this](QString path){if(openLocation)openLocation(path,0);};tabs->addTab(panel,"Git · Log");}else panel->setPath(path);tabs->setCurrentWidget(panel);show();
    if(auto splitter=qobject_cast<QSplitter*>(parentWidget())){auto sizes=splitter->sizes();if(sizes.size()==2&&sizes[1]<300){int total=sizes[0]+sizes[1];splitter->setSizes({qMax(180,total-340),340});}}
}

void Console::refreshGitLog(){for(int i=0;i<tabs->count();++i)if(auto panel=dynamic_cast<GitLogPanel*>(tabs->widget(i)))panel->refresh();}
