// SPDX-License-Identifier: GPL-3.0-only
#include "terminalshells.h"
namespace terminals {
QList<Shell> shells() {
    QList<Shell> result;
    QSet<QString> seen;
    auto add = [&](QString program, QString name, QStringList args) {
        if (!QDir::isAbsolutePath(program))
            program = QStandardPaths::findExecutable(program);
        QFileInfo file(program);
        if (!file.isFile() || !file.isExecutable())
            return;
        auto canonical = file.canonicalFilePath();
        if (seen.contains(canonical))
            return;
        seen.insert(canonical);
        result << Shell{name, program, args};
    };
#ifdef Q_OS_WIN
    add(qEnvironmentVariable("COMSPEC", "cmd.exe"), "cmd", {"/Q"});
    add("pwsh.exe", "PowerShell", {"-NoLogo"});
    add("powershell.exe", "Windows PowerShell", {"-NoLogo"});
#else
    add(qEnvironmentVariable("SHELL", "/bin/sh"),
        QFileInfo(qEnvironmentVariable("SHELL", "/bin/sh")).fileName(), {"-i"});
    for (auto name : {"zsh", "bash", "fish", "sh"})
        add(name, name, {"-i"});
#endif
    return result;
}
Shell preferred() {
    auto available = shells();
    auto selected = QSettings().value("terminal/defaultShell").toString();
    for (auto shell : available)
        if (shell.program == selected)
            return shell;
    return available.isEmpty() ? Shell{} : available.first();
}
Invocation invocation(const Shell &shell) {
    Invocation result{shell.program, shell.arguments, QProcessEnvironment::systemEnvironment()};
    // zsh normally erases this marker using terminal cursor control. The current
    // stream view cannot perform that redraw; suppress only the optional marker,
    // preserving the actual prompt and ordinary percent signs in command output.
    if (QFileInfo(shell.program).fileName() == "zsh")
        result.environment.insert("PROMPT_EOL_MARK", "");
#ifdef Q_OS_MACOS
    result.program = "/usr/bin/script";
    result.arguments = {"-q", "/dev/null", shell.program};
    result.arguments << shell.arguments;
#endif
    return result;
}
QString TextFilter::feed(QString text) {
    pending += text;
    QString out;
    int i = 0;
    while (i < pending.size()) {
        auto c = pending[i];
        if (c == QChar(27)) {
            if (i + 1 >= pending.size())
                break;
            if (pending[i + 1] == '[') {
                int end = i + 2;
                while (end < pending.size() &&
                       (pending[end].unicode() < 0x40 || pending[end].unicode() > 0x7e))
                    ++end;
                if (end == pending.size())
                    break;
                i = end + 1;
                continue;
            }
            if (pending[i + 1] == ']') {
                int end = i + 2;
                while (end < pending.size() && pending[end] != QChar(7) &&
                       !(pending[end] == QChar(27) && end + 1 < pending.size() && pending[end + 1] == '\\'))
                    ++end;
                if (end == pending.size())
                    break;
                i = end + (pending[end] == QChar(7) ? 1 : 2);
                continue;
            }
            i += 2;
            continue;
        }
        if (c != '\r' && c != QChar(7) && c != QChar(8))
            out += c;
        ++i;
    }
    pending = pending.mid(i);
    if (pending.size() > 8192)
        pending.clear();
    return out;
}
} // namespace terminals
