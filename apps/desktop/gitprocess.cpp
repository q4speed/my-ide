// SPDX-License-Identifier: GPL-3.0-only
#include "gitprocess.h"
namespace gitprocess {
Result execute(QString root, QStringList args,const QProcessEnvironment& overrides,const QByteArray& input) {
    QProcess p;
    p.setWorkingDirectory(root);
    auto env = QProcessEnvironment::systemEnvironment();
    for(const auto& key:overrides.keys())env.insert(key,overrides.value(key));
    env.insert("GIT_TERMINAL_PROMPT", "0");
    p.setProcessEnvironment(env);
    p.start("git", args);
    if (!p.waitForStarted(2000))
        return {-1, {}, p.errorString().toUtf8()};
    if(!input.isEmpty())p.write(input);
    p.closeWriteChannel();
    if (!p.waitForFinished(4000)) {
        p.kill();
        p.waitForFinished();
        return {-1, {}, "Git 操作超时"};
    }
    return {p.exitCode(), p.readAllStandardOutput(), p.readAllStandardError()};
}
}
