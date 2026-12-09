// SPDX-License-Identifier: GPL-3.0-only
#include "processsupervisor.h"
#include "processgroup.h"
namespace processes {
namespace {
class Managed;
class Supervisor final : public QObject {
  public:
    QSet<Managed *> all;
    explicit Supervisor(QObject *parent) : QObject(parent) {}
    ~Supervisor() override;
};
Supervisor &supervisor() {
    static auto value = new Supervisor(qApp);
    return *value;
}
class Managed final : public QProcess {
    Group group;
    QTimer timer;
    QElapsedTimer deadline;
    bool stopping = false, orphan = false;
    int grace = 900;

  public:
    explicit Managed(QObject *owner) : QProcess(&supervisor()) {
        supervisor().all.insert(this);
        connect(this, &QObject::destroyed, &supervisor(), [this] { supervisor().all.remove(this); });
        group.configure(*this);
        timer.setInterval(50);
        connect(&timer, &QTimer::timeout, this, [this] { poll(); });
        connect(this, &QProcess::started, this, [this] {
            auto error = group.started(*this);
            if (!error.isEmpty())
                setProperty("supervisionError", error);
            timer.start();
            if (stopping)
                group.terminate(*this);
        });
        connect(this, &QProcess::finished, this, [this] { poll(); });
        connect(owner, &QObject::destroyed, this, [this] {
            orphan = true;
            requestStop(900, true);
            poll();
        });
    }
    ~Managed() override {
        // QProcess can emit finished while its base destructor reaps the child.
        // Disconnect derived callbacks before the Managed vtable/lifetime ends.
        timer.stop();
        disconnect(this, nullptr, this, nullptr);
        disconnect(&timer, nullptr, this, nullptr);
        force();
        if (state() != NotRunning)
            waitForFinished(200);
    }
    bool alive() const { return state() != NotRunning || group.alive(); }
    void force() { group.force(*this); }
    void requestStop(int ms, bool polite) {
        if (!alive()) {
            poll();
            return;
        }
        if (!stopping) {
            stopping = true;
            grace = ms;
            deadline.start();
            if (polite)
                group.terminate(*this);
        }
        timer.start();
    }
    void poll() {
        if (stopping && deadline.elapsed() >= grace)
            force();
        bool live = alive();
        if (stopping && deadline.elapsed() > grace + 1000 && state() == NotRunning)
            live = false;
        if (!live) {
            timer.stop();
            stopping = false;
            group.forget();
            if (orphan)
                deleteLater();
        }
    }
};
Supervisor::~Supervisor() {
    for (auto process : all) {
        disconnect(process, nullptr, this, nullptr);
        delete process;
    }
    all.clear();
}
} // namespace
QProcess *create(QObject *owner) {
    Q_ASSERT(QThread::currentThread() == qApp->thread());
    static bool connected = false;
    if (!connected) {
        connected = true;
        QObject::connect(qApp, &QCoreApplication::aboutToQuit, qApp, [] { shutdown(); });
    }
    return new Managed(owner);
}
void stop(QProcess *process, int graceMs, bool sendTerminate) {
    if (auto managed = dynamic_cast<Managed *>(process))
        managed->requestStop(graceMs, sendTerminate);
    else if (process)
        process->terminate();
}
bool active(const QProcess *process) {
    auto managed = dynamic_cast<const Managed *>(process);
    return managed ? managed->alive() : process && process->state() != QProcess::NotRunning;
}
void shutdown() {
    auto &service = supervisor();
    QList<QPointer<QProcess>> processes;
    for (auto process : service.all) {
        processes << process;
        process->requestStop(300, true);
    }
    QElapsedTimer elapsed;
    elapsed.start();
    while (elapsed.elapsed() < 1800) {
        bool remaining = false;
        for (auto &value : processes)
            if (auto process = dynamic_cast<Managed *>(value.data())) {
                process->poll();
                remaining |= process->alive();
            }
        if (!remaining)
            break;
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 20);
        QThread::msleep(10);
    }
    for (auto &value : processes)
        if (auto process = dynamic_cast<Managed *>(value.data())) {
            process->force();
            if (process->state() != QProcess::NotRunning)
                process->waitForFinished(200);
        }
}
} // namespace processes
