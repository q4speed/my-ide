// SPDX-License-Identifier: GPL-3.0-only
#include "console.h"
#include "logview.h"
#include "processsupervisor.h"
#include "theme.h"
#include <QtTest>
#include <stdexcept>
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
bool await(std::function<bool()> test) {
    QElapsedTimer t;
    t.start();
    while (!test() && t.elapsed() < 12000)
        QTest::qWait(20);
    return test();
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    if (argc > 1 && QString(argv[1]) == "--stay") {
        QTimer::singleShot(20000, &app, &QCoreApplication::quit);
        return app.exec();
    }
    app.setPalette(theme::palette());
    app.setStyleSheet(theme::stylesheet());
    QTemporaryDir root;
    Console console;
    console.resize(950, 400);
    console.show();
    auto tabs = console.findChild<QTabWidget *>();
    auto button = [&](const char *id) {
        auto b = tabs->currentWidget()->findChild<QToolButton *>(id);
        check(b, id);
        return b;
    };
    try {
        launches::Config first;
        first.id = "first";
        first.name = "First process";
        first.type = "builtin.command";
        launches::Plan plan;
        plan.program = app.applicationFilePath();
        plan.arguments = {"--stay"};
        plan.cwd = root.path();
        plan.environment = QProcessEnvironment::systemEnvironment();
        console.start(first, plan);
        check(await([&] { return button("sessionStop")->isEnabled(); }), "run stop enabled");
        auto firstPage = tabs->currentWidget();
        check(button("sessionStop")->text().isEmpty() && !button("sessionStop")->toolTip().isEmpty(),
              "icon and tooltip");
        launches::Config second = first;
        second.id = "second";
        second.name = "Second process";
        console.start(second, plan);
        check(await([&] { return console.canStopConfiguration("second"); }), "second process running");
        tabs->setCurrentWidget(firstPage);
        button("sessionStop")->click();
        check(!button("sessionStop")->isEnabled(), "stop disables while stopping");
        check(await([&] { return !console.canStop() && console.hasRunningSessions(); }),
              "stop affects only selected session");
        check(button("sessionRestart")->isEnabled(), "ended session can restart");
        button("sessionRestart")->click();
        check(await([&] { return tabs->count() == 3 && button("sessionStop")->isEnabled(); }),
              "toolbar restarts stopped session");
        auto log = tabs->currentWidget()->findChild<QPlainTextEdit *>();
        check(log, "run log");
        log->appendPlainText("clear fixture");
        button("sessionClear")->click();
        check(log->toPlainText().isEmpty() && console.canStop(), "clear preserves running process");
        console.stopAll();
        check(await([&] { return !console.hasRunningSessions(); }), "run processes reaped");
        if (argc > 2) {
            auto put = [&](QString path, QByteArray text) {
                QFile file(root.filePath(path));
                check(file.open(QIODevice::WriteOnly), "fixture file");
                file.write(text);
            };
            put("package.json", R"({"scripts":{"dev":"node debug.cjs"}})");
            put("debug.cjs",
                "let value = 40;\nvalue += 2;\nconsole.log('RESULT:'+value);\nsetInterval(()=>{},100);\n");
            auto path = root.filePath("debug.cjs");
            launches::Config config;
            config.id = "debug";
            config.name = "dev";
            config.type = "builtin.npm";
            config.options = {{"packageJson", "package.json"},
                              {"script", "dev"},
                              {"manager", "npm"},
                              {"node", QString::fromLocal8Bit(argv[1])},
                              {"managerPath", QString::fromLocal8Bit(argv[2])}};
            auto debugPlan = launches::Registry{}.resolve(root.path(), config, true);
            check(debugPlan.error.isEmpty(), qPrintable(debugPlan.error));
            console.toggleBreakpoint(path, 2);
            int line = 0;
            console.openLocation = [&](QString file, int where) {
                if (QFileInfo(file).canonicalFilePath() == QFileInfo(path).canonicalFilePath())
                    line = where;
            };
            console.start(config, debugPlan);
            check(!button("sessionContinue")->isEnabled(), "continue disabled before pause");
            check(await([&] { return line == 2 && button("sessionContinue")->isEnabled(); }),
                  "breakpoint enables continue");
            check(button("sessionStepOver")->isEnabled(), "paused step enabled");
            button("sessionStepOver")->click();
            check(await([&] { return line == 3 && button("sessionStepOver")->isEnabled(); }),
                  "step toolbar advances real debugger");
            if (argc > 3)
                console.grab().save(QString::fromLocal8Bit(argv[3]));
            button("sessionContinue")->click();
            check(await([&] { return !button("sessionContinue")->isEnabled(); }),
                  "continue disabled while running");
            log = tabs->currentWidget()->findChild<QPlainTextEdit *>();
            check(await([&] { return log->toPlainText().contains("RESULT:42"); }),
                  "continue runs real program");
            button("sessionStop")->click();
            check(await([&] { return !console.hasRunningSessions(); }),
                  "debug stop reaps adapter and debuggee");
            check(!button("sessionContinue")->isEnabled() && !button("sessionStepOver")->isEnabled(),
                  "ended debug controls disabled");
        }
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        console.stopAll();
        return 1;
    }
}
