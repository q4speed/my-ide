// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "processrunner.h"
#include <QtConcurrent>
#include <optional>
// One executing request plus one replaceable latest request per owner.
template <class Input, class Output> class LatestTask final : public QObject {
    std::function<Output(Input, processes::Cancellation)> work;
    std::optional<Input> pending;
    processes::Cancellation cancel;
    bool running = false;
    QThreadPool *pool;
    void launch() {
        if (running || !pending)
            return;
        auto input = std::move(*pending);
        pending.reset();
        running = true;
        auto token = std::make_shared<std::atomic_bool>(false);
        cancel = token;
        auto watcher = new QFutureWatcher<Output>(this);
        QObject::connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token] {
            auto result = watcher->result();
            watcher->deleteLater();
            running = false;
            if (!token->load() && completed)
                completed(std::move(result));
            if (pending)
                launch();
        });
        watcher->setFuture(QtConcurrent::run(pool, [work = work, input = std::move(input), token]() mutable {
            return work(std::move(input), token);
        }));
    }

  public:
    std::function<void(Output)> completed;
    LatestTask(QObject *owner, QThreadPool *executor,
               std::function<Output(Input, processes::Cancellation)> fn)
        : QObject(owner), work(std::move(fn)), pool(executor) {}
    ~LatestTask() override {
        if (cancel)
            cancel->store(true);
    }
    void submit(Input input) {
        pending = std::move(input);
        if (cancel)
            cancel->store(true);
        launch();
    }
    void invalidate() {
        pending.reset();
        if (cancel)
            cancel->store(true);
    }
    bool busy() const { return running; }
};
