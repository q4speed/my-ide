// SPDX-License-Identifier: GPL-3.0-only
#include "processgroup.h"
#ifdef Q_OS_UNIX
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#endif
#ifdef Q_OS_WIN
#define NOMINMAX
#include <tlhelp32.h>
#include <windows.h>
#endif
namespace processes {
struct Group::Native {
#ifdef Q_OS_UNIX
    qint64 id = 0;
#endif
#ifdef Q_OS_WIN
    HANDLE job = nullptr;
#endif
};
Group::Group() : native(std::make_unique<Native>()) {
#ifdef Q_OS_WIN
    native->job = CreateJobObjectW(nullptr, nullptr);
    if (native->job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(native->job, JobObjectExtendedLimitInformation, &info, sizeof(info))) {
            CloseHandle(native->job);
            native->job = nullptr;
        }
    }
#endif
}
Group::~Group() {
#ifdef Q_OS_UNIX
    if (native->id > 1)
        ::kill(-pid_t(native->id), SIGKILL);
#endif
#ifdef Q_OS_WIN
    if (native->job)
        CloseHandle(native->job);
#endif
}
void Group::configure(QProcess &process) {
#ifdef Q_OS_UNIX
    process.setChildProcessModifier([] {
        if (::setsid() < 0)
            ::_exit(127);
    });
#endif
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
        args->flags |= CREATE_SUSPENDED | CREATE_NEW_PROCESS_GROUP;
    });
#endif
}
QString Group::started(QProcess &process) {
#ifdef Q_OS_UNIX
    native->id = process.processId();
#endif
#ifdef Q_OS_WIN
    HANDLE handle = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE | PROCESS_QUERY_INFORMATION, FALSE,
                                DWORD(process.processId()));
    bool assigned = handle && native->job && AssignProcessToJobObject(native->job, handle);
    if (handle)
        CloseHandle(handle);
    bool resumed = false;
    if (assigned) {
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        THREADENTRY32 entry{};
        entry.dwSize = sizeof(entry);
        if (snapshot != INVALID_HANDLE_VALUE) {
            if (Thread32First(snapshot, &entry))
                do {
                    if (entry.th32OwnerProcessID == DWORD(process.processId())) {
                        HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME, FALSE, entry.th32ThreadID);
                        if (thread) {
                            resumed = ResumeThread(thread) != DWORD(-1);
                            CloseHandle(thread);
                        }
                        if (resumed)
                            break;
                    }
                } while (Thread32Next(snapshot, &entry));
            CloseHandle(snapshot);
        }
    }
    if (!assigned || !resumed) {
        process.kill();
        return "无法建立 Windows 进程 Job，已取消启动。";
    }
#endif
    return {};
}
bool Group::alive() const {
#ifdef Q_OS_UNIX
    return native->id > 1 && (::kill(-pid_t(native->id), 0) == 0 || errno == EPERM);
#endif
#ifdef Q_OS_WIN
    if (native->job) {
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info{};
        if (QueryInformationJobObject(native->job, JobObjectBasicAccountingInformation, &info, sizeof(info),
                                      nullptr))
            return info.ActiveProcesses > 0;
    }
#endif
    return false;
}
void Group::terminate(QProcess &process) {
#ifdef Q_OS_UNIX
    if (native->id > 1)
        ::kill(-pid_t(native->id), SIGTERM);
#endif
    process.terminate();
}
void Group::force(QProcess &process) {
#ifdef Q_OS_UNIX
    if (native->id > 1)
        ::kill(-pid_t(native->id), SIGKILL);
#endif
#ifdef Q_OS_WIN
    if (native->job)
        TerminateJobObject(native->job, 1);
#endif
    if (process.state() != QProcess::NotRunning)
        process.kill();
}
void Group::forget() {
#ifdef Q_OS_UNIX
    native->id = 0;
#endif
}
} // namespace processes
