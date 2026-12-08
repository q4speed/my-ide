// SPDX-License-Identifier: GPL-3.0-only
#include "latesttask.h"
#include <stdexcept>
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QThreadPool pool;
    pool.setMaxThreadCount(2);
    std::atomic_int active{0}, peak{0}, executed{0};
    QList<int> completed;
    LatestTask<int, int> task(&app, &pool, [&](int input, processes::Cancellation cancel) {
        auto concurrent = ++active;
        peak = qMax(peak.load(), concurrent);
        ++executed;
        for (int i = 0; i < 30 && !cancel->load(); ++i)
            QThread::msleep(5);
        --active;
        return input;
    });
    task.completed = [&](int value) { completed << value; };
    task.submit(1);
    for (int i = 2; i <= 20; ++i)
        task.submit(i);
    QTimer::singleShot(500, &app,
                       [&] { app.exit(peak == 1 && executed <= 2 && completed == QList<int>{20} ? 0 : 1); });
    return app.exec();
}
