// SPDX-License-Identifier: GPL-3.0-only
#include "console.h"
#include "projectwindow_p.h"
#include "terminalshells.h"
#include "terminalview.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *why) {
    if (!ok)
        throw std::runtime_error(why);
}
bool await(std::function<bool()> done, int limit = 8000) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < limit)
        QTest::qWait(10);
    return done();
}
class TimerCounter : public QObject {
  public:
    int count = 0;
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() == QEvent::Timer)
            ++count;
        return false;
    }
};
void command(TerminalView *view, const QString &text) {
    view->setFocus();
    QTest::keyClicks(view, text);
    QTest::keyClick(view, Qt::Key_Return);
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir root, config;
    QCoreApplication::setOrganizationName("SimpleIDE.TerminalTest");
    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    gitui::applyStyle(app);
    appearance::applyUiFont();
    Console console;
    console.resize(1000, 450);
    console.show();
    try {
        auto shells = terminals::shells();
        check(!shells.isEmpty(), "available shell");
#ifndef Q_OS_WIN
        for (auto shell : shells)
            if (shell.name == "sh")
                QSettings().setValue("terminal/defaultShell", shell.program);
#endif
        {
            TerminalView parser;
            parser.resize(800, 300);
            parser.show();
            parser.receive("old\rsun");
            check(parser.screenText().trimmed() == "sun", "carriage return overwrites screen");
            parser.receive("\x1b"
                           "cabc\bZ");
            check(parser.screenText().trimmed() == "abZ", "backspace moves screen cursor");
            parser.receive("\x1b"
                           "cMAIN\x1b[?1049hALT");
            check(parser.screenText().trimmed() == "ALT", "alternate screen");
            parser.receive("\x1b[?1049l");
            check(parser.screenText().trimmed() == "MAIN", "main screen restored");
            parser.receive("\x1b"
                           "c");
            parser.receive(QString::fromUtf8("中文终端").toUtf8());
            check(parser.screenText().trimmed() == QString::fromUtf8("中文终端"), "wide UTF-8 cells");
            QSignalSpy sent(&parser, &TerminalView::inputGenerated);
            QTest::keyClick(&parser, Qt::Key_C, Qt::ControlModifier);
            check(!sent.isEmpty() && sent.last()[0].toByteArray() == QByteArray(1, char(3)),
                  "Ctrl+C generates terminal interrupt byte");
            QTest::keyClick(&parser, Qt::Key_Up);
            check(sent.last()[0].toByteArray() == QByteArray("\x1b[A"), "arrow key protocol");
        }
        console.terminal(root.path());
        auto tabs = console.findChild<QTabWidget *>();
        check(tabs->count() == 1, "one local session");
        auto page = tabs->currentWidget();
        auto terminal = page->findChild<TerminalView *>();
        check(terminal && !page->findChild<QLineEdit *>("terminalInput"),
              "real terminal replaces command input box");
        check(await([&] { return terminal->session()->process()->state() == QProcess::Running; }),
              "shell started");
        QTest::qWait(100);
#ifdef Q_OS_WIN
        command(terminal, "echo READY:%CD%");
        check(await([&] {
                  return terminal->screenText().contains(
                      "READY:" + QDir::toNativeSeparators(QFileInfo(root.path()).canonicalFilePath()));
              }),
              "working directory");
#else
        command(terminal, "test -t 0 && test -t 1 && printf 'PTY:%s\\n' alive");
        check(await([&] { return terminal->screenText().contains("PTY:alive"); }),
              "real controlling terminal on stdin/stdout");
        command(terminal, "sleep 30; printf 'SLEEP:%s\\n' completed");
        QTest::qWait(100);
        QTest::keyClick(terminal, Qt::Key_C, Qt::ControlModifier);
        command(terminal, "printf 'PING:%s\\n' pong");
        check(await([&] { return terminal->screenText().contains("PING:pong"); }, 2500),
              "Ctrl+C interrupts foreground command and preserves shell");
        console.resize(1100, 500);
        QTest::qWait(50);
        terminal->session()->resize(48, 132);
        command(terminal, "printf 'SIZE:'; stty size");
        check(await([&] { return terminal->screenText().contains("SIZE:48 132"); }),
              "PTY receives resized rows and columns");
#endif
        console.terminal(root.path());
        check(tabs->count() == 1 && tabs->currentWidget() == page, "activity reuses active terminal");
        auto plus = console.findChild<QToolButton *>("terminalNew");
        plus->click();
        check(tabs->count() == 2, "plus creates session");
        auto selector = console.findChild<QToolButton *>("terminalShells");
        selector->menu()->popup(console.mapToGlobal(QPoint(80, 30)));
        QTest::qWait(20);
        check(selector->menu()->actions().size() == shells.size(), "actual shell choices");
        auto selected = selector->menu()->actions().first();
        for (auto a : selector->menu()->actions())
            if (a->data().toString() == terminals::preferred().program)
                selected = a;
        selector->menu()->close();
        selected->trigger();
        check(tabs->count() == 3, "selected shell creates separate session");
        if (argc > 1) {
            QTest::qWait(200);
            console.grab().save(QString::fromLocal8Bit(argv[1]));
        }
        int count = tabs->count();
        QMetaObject::invokeMethod(tabs, "tabCloseRequested", Qt::DirectConnection,
                                  Q_ARG(int, tabs->currentIndex()));
        check(tabs->count() == count - 1, "single-click session close");
        for (int i = tabs->count(); i < 10; ++i)
            plus->click();
        check(await([&] {
                  for (auto v : console.findChildren<TerminalView *>())
                      if (!v->session()->running())
                          return false;
                  return true;
              }),
              "ten shells running");
        QTest::qWait(400);
        TimerCounter counter;
        app.installEventFilter(&counter);
        QEventLoop idle;
        QTimer::singleShot(2000, &idle, &QEventLoop::quit);
        idle.exec();
        app.removeEventFilter(&counter);
        qInfo() << "IDLE_TERMINAL_BENCH sessions=10 duration_ms=2000 timer_events=" << counter.count;
        check(counter.count < 40, "idle shells have no continuous polling");
#ifdef Q_OS_UNIX
        // Foreground/background jobs may use process groups different from the shell.
        command(terminal,
                "set -m; (trap '' TERM; while :; do printf x >> terminal-heartbeat; sleep 0.05; done) &");
        check(await([&] { return QFileInfo(root.filePath("terminal-heartbeat")).size() > 2; }),
              "background job produces heartbeat");
#endif
        console.stopAll();
        check(await([&] { return !console.hasRunningSessions(); }), "all shell groups reaped");
#ifdef Q_OS_UNIX
        auto stoppedSize = QFileInfo(root.filePath("terminal-heartbeat")).size();
        QTest::qWait(150);
        check(QFileInfo(root.filePath("terminal-heartbeat")).size() == stoppedSize,
              "stop reaps terminal job-control groups");
#endif
        ProjectWindow window(root.path());
        window.show();
        check(await([&] { return window.tree->topLevelItemCount() > 0; }), "project tree");
        std::unique_ptr<QMenu> menu(window.createProjectMenu(""));
        for (auto a : menu->actions()) {
            check(!a->text().contains("展开") && !a->text().contains("收起"),
                  "no expansion actions in tree menu");
            check(a->property("commandId") != "terminal", "terminal not in tree menu");
        }
        QAction *action = nullptr;
        for (auto a : shortcuts::commands(&window))
            if (a->property("commandId") == "terminal")
                action = a;
        bool installed = false;
        for (auto bar : window.findChildren<QToolBar *>())
            if (bar->property("role") == "activity")
                installed = bar->actions().contains(action);
        check(action && installed, "activity bar terminal");
        action->trigger();
        Console *integrated = nullptr;
        for (auto widget : window.findChildren<QWidget *>())
            if (auto c = dynamic_cast<Console *>(widget))
                integrated = c;
        check(integrated && await([&] { return integrated->hasRunningSessions(); }),
              "integrated terminal running");
        if (argc > 1) {
            QTest::qWait(150);
            window.grab().save(QString::fromLocal8Bit(argv[1]) + ".window.png");
        }
        integrated->stopAll();
        check(await([&] { return !integrated->hasRunningSessions(); }), "integrated cleanup");
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        console.stopAll();
        return 1;
    }
}
