// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "processrunner.h"
#include <QtConcurrent>
#include <QtWidgets>
namespace background {
// A modal interaction boundary keeps commands serialized while worker I/O leaves painting responsive.
// The worker must capture values only. The stack stays alive until it completes, including cancellation.
template <class Work> auto wait(QWidget *parent, const QString &title, Work work, bool showProgress = true) {
    using Result = decltype(work(processes::Cancellation{}));
    auto cancel = std::make_shared<std::atomic_bool>(false);
    QProgressDialog progress(title, "取消", 0, 0, parent);
    progress.setObjectName("backgroundWork");
    progress.setWindowModality(Qt::ApplicationModal);
    progress.setMinimumDuration(showProgress ? 150 : std::numeric_limits<int>::max());
    progress.setAutoClose(false);
    QObject::connect(&progress, &QProgressDialog::canceled, &progress, [cancel] { cancel->store(true); });
    QFutureWatcher<Result> watcher;
    QEventLoop loop;
    QObject::connect(&watcher, &QFutureWatcherBase::finished, &loop, &QEventLoop::quit);
    watcher.setFuture(QtConcurrent::run([work, cancel] { return work(cancel); }));
    if (!watcher.isFinished())
        loop.exec();
    progress.close();
    return watcher.result();
}
} // namespace background
