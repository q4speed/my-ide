// SPDX-License-Identifier: GPL-3.0-only
#include "console.h"
#include "projectwindow_p.h"
#include "terminalshells.h"
#include "theme.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
bool await(std::function<bool()> ready) {
    QElapsedTimer t;
    t.start();
    while (!ready() && t.elapsed() < 8000)
        QTest::qWait(20);
    return ready();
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
    console.resize(950, 450);
    console.show();
    try {
        auto available = terminals::shells();
        check(!available.isEmpty(), "available local shell");
        for (auto shell : available)
            check(QFileInfo(shell.program).isExecutable(), "only executable shells offered");
#ifndef Q_OS_WIN
        for (auto shell : available)
            if (shell.name == "sh")
                QSettings().setValue("terminal/defaultShell", shell.program);
#endif
        terminals::TextFilter filter;
        check(filter.feed("before\x1b[") == "before", "split ANSI prefix is buffered");
        check(filter.feed("32mgreen\x1b[0m\r\n") == "green\n", "shell escape decorations removed");
        check(filter.feed("\x1b]0;title").isEmpty(), "split terminal title buffered");
        check(filter.feed(QString(QChar(7)) + "text") == "text", "title does not leak into output");
        console.terminal(root.path());
        auto tabs = console.findChild<QTabWidget *>();
        check(tabs->count() == 1, "activity opens one local session");
        auto page = tabs->currentWidget();
        check(page->findChild<QLineEdit *>("terminalInput"), "terminal input exists");
        check(!page->findChild<QToolButton *>("sessionRestart"), "no Run toolbar in terminal");
        check(await([&] { return console.hasRunningSessions(); }), "local shell running");
        QTest::qWait(100);
        auto input = page->findChild<QLineEdit *>("terminalInput");
        auto log = page->findChild<QPlainTextEdit *>("terminalOutput");
#ifdef Q_OS_WIN
        input->setText("echo __TERMINAL__:%CD%");
#else
        input->setText("printf '__TERMINAL__:%s\\n' \"$PWD\"");
#endif
        QTest::keyClick(input, Qt::Key_Return);
        check(await([&] {
                  return log->toPlainText().contains(
                      "__TERMINAL__:" + QDir::toNativeSeparators(QFileInfo(root.path()).canonicalFilePath()));
              }),
              "shell executes in selected project directory");
        console.terminal(root.path());
        check(tabs->count() == 1 && tabs->currentWidget() == page, "reopening activity reuses live terminal");
        auto plus = console.findChild<QToolButton *>("terminalNew");
        check(plus && plus->isVisible() && !plus->toolTip().isEmpty(), "new terminal icon with tooltip");
        plus->click();
        check(tabs->count() == 2 && tabs->currentWidget() != page, "plus creates a separate session");
        auto selector = console.findChild<QToolButton *>("terminalShells");
        auto menu = selector->menu();
        menu->popup(console.mapToGlobal(QPoint(100, 30)));
        QTest::qWait(30);
        check(menu->actions().size() == available.size(), "shell selector lists actual shells");
        auto action = menu->actions().first();
        for (auto candidate : menu->actions())
            if (candidate->data().toString() == terminals::preferred().program)
                action = candidate;
        auto chosen = action->data().toString();
        menu->close();
        action->trigger();
        check(tabs->count() == 3 && tabs->currentWidget()->property("terminalShell").toString() == chosen,
              "shell selection creates chosen session");
        check(QSettings().value("terminal/defaultShell") == chosen, "shell preference retained");
        if (argc > 1) {
            QTest::qWait(200);
            console.grab().save(QString::fromLocal8Bit(argv[1]));
        }
        auto count = tabs->count();
        QMetaObject::invokeMethod(tabs, "tabCloseRequested", Qt::DirectConnection,
                                  Q_ARG(int, tabs->currentIndex()));
        check(tabs->count() == count - 1, "active terminal closes in one click");
        console.stopAll();
        check(await([&] { return !console.hasRunningSessions(); }), "stop and close reap shell processes");
#ifndef Q_OS_WIN
        for (auto shell : available)
            if (shell.name == "zsh") {
                auto invocation = terminals::invocation(shell);
                check(invocation.environment.contains("PROMPT_EOL_MARK") &&
                          invocation.environment.value("PROMPT_EOL_MARK").isEmpty(),
                      "zsh optional EOL marker suppressed only in child environment");
                QFile rc(config.filePath(".zshrc"));
                check(rc.open(QIODevice::WriteOnly), "create zsh prompt fixture");
                rc.write("PROMPT='TEST_PROMPT> '\n");
                rc.close();
                auto previousDirectory = qgetenv("ZDOTDIR");
                bool hadDirectory = qEnvironmentVariableIsSet("ZDOTDIR");
                auto previousShell = QSettings().value("terminal/defaultShell");
                qputenv("ZDOTDIR", QFile::encodeName(config.path()));
                QSettings().setValue("terminal/defaultShell", shell.program);
                console.terminal(root.path());
                if (hadDirectory)
                    qputenv("ZDOTDIR", previousDirectory);
                else
                    qunsetenv("ZDOTDIR");
                QSettings().setValue("terminal/defaultShell", previousShell);
                auto zshPage = tabs->currentWidget();
                auto output = zshPage->findChild<QPlainTextEdit *>("terminalOutput");
                auto command = zshPage->findChild<QLineEdit *>("terminalInput");
                check(await([&] { return output->toPlainText().contains("TEST_PROMPT>"); }),
                      "real zsh prompt initialized");
                check(output->toPlainText().trimmed().startsWith("TEST_PROMPT>"),
                      "no standalone percent before real zsh prompt");
                command->setText("printf 'VALUE:%s\\n' '100%'");
                QTest::keyClick(command, Qt::Key_Return);
                check(await([&] { return output->toPlainText().contains("VALUE:100%"); }),
                      "literal percentage in command output retained");
                console.stopAll();
                check(await([&] { return !console.hasRunningSessions(); }), "zsh fixture cleanup");
                break;
            }
#endif
        ProjectWindow window(root.path());
        window.show();
        check(await([&] { return window.tree->topLevelItemCount() > 0; }), "project tree ready");
        std::unique_ptr<QMenu> context(window.createProjectMenu(""));
        for (auto item : context->actions()) {
            check(!item->text().contains("展开") && !item->text().contains("收起"),
                  "tree menu has no expansion actions");
            check(item->property("commandId") != "terminal", "tree menu has no terminal action");
        }
        QAction *terminal = nullptr;
        for (auto action : shortcuts::commands(&window))
            if (action->property("commandId") == "terminal")
                terminal = action;
        check(terminal && !terminal->icon().isNull(), "terminal action uses activity icon");
        bool onBar = false;
        for (auto bar : window.findChildren<QToolBar *>())
            if (bar->property("role") == "activity")
                onBar = bar->actions().contains(terminal);
        check(onBar, "terminal action installed in left activity bar");
        terminal->trigger();
        Console *integrated = nullptr;
        for (auto widget : window.findChildren<QWidget *>())
            if (auto candidate = dynamic_cast<Console *>(widget))
                integrated = candidate;
        check(integrated && await([&] { return integrated->hasRunningSessions(); }),
              "activity action starts integrated terminal");
        if (argc > 1) {
            QTest::qWait(250);
            window.grab().save(QString::fromLocal8Bit(argv[1]) + ".window.png");
        }
        integrated->stopAll();
        check(await([&] { return !integrated->hasRunningSessions(); }), "integrated terminal cleanup");
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        console.stopAll();
        return 1;
    }
}
