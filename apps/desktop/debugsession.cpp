// SPDX-License-Identifier: GPL-3.0-only
#include "debugsession.h"
#include "processsupervisor.h"
DebugSession::DebugSession(QObject* parent):QObject(parent),process(processes::create(this)){}
bool DebugSession::running()const{return processes::active(process);}

void DebugSession::start(QString adapter, QStringList arguments, QString root, QString program,
                         QString adapterId) {
    process->setWorkingDirectory(root);
    connect(process, &QProcess::readyReadStandardOutput, this, [this] {
        buffer += process->readAllStandardOutput();
        drain();
    });
    connect(process, &QProcess::readyReadStandardError, this, [this] {
        if (output)
            output(QString::fromUtf8(process->readAllStandardError()));
    });
    connect(process, &QProcess::errorOccurred, this, [this](auto) {
        if (output)
            output(process->errorString());
    });
    connect(process, &QProcess::finished, this, [this] {
        if (ended)
            ended();
    });
    connect(process, &QProcess::started, this, [=, this] {
        request("initialize",
                {{"adapterID", adapterId},
                 {"clientID", "sample-ide"},
                 {"linesStartAt1", true},
                 {"columnsStartAt1", true},
                 {"pathFormat", "path"}},
                [=, this](auto) {
                    QJsonObject launch{{"name", "Sample IDE"}, {"type", adapterId},
                                       {"request", "launch"},  {"program", program},
                                       {"cwd", root},          {"console", "internalConsole"},
                                       {"stopOnEntry", true}};
                    if (adapterId == "python")
                        launch.insert("python", adapter);
                    request("launch", launch);
                });
    });
    process->start(adapter, arguments);
}
void DebugSession::request(const QString &command, QJsonObject args, Reply reply) {
    if (process->state() != QProcess::Running)
        return;
    int id = ++sequence;
    if (reply)
        replies.insert(id, std::move(reply));
    auto payload =
        QJsonDocument(
            QJsonObject{{"seq", id}, {"type", "request"}, {"command", command}, {"arguments", args}})
            .toJson(QJsonDocument::Compact);
    process->write("Content-Length: " + QByteArray::number(payload.size()) + "\r\n\r\n" + payload);
}
void DebugSession::drain() {
    while (true) {
        auto end = buffer.indexOf("\r\n\r\n");
        if (end < 0) {
            if (buffer.size() > 8192)
                process->kill();
            return;
        }
        static QRegularExpression length("(?im)^Content-Length:\\s*(\\d+)\\s*$");
        auto m = length.match(QString::fromLatin1(buffer.left(end)));
        bool ok = false;
        int size = m.captured(1).toInt(&ok);
        if (!ok || size < 0 || size > 16 * 1024 * 1024) {
            process->kill();
            return;
        }
        if (buffer.size() < end + 4 + size)
            return;
        auto doc = QJsonDocument::fromJson(buffer.mid(end + 4, size));
        buffer.remove(0, end + 4 + size);
        dispatch(doc.object());
    }
}
void DebugSession::dispatch(QJsonObject packet) {
    auto body = packet["body"].toObject();
    if (packet["type"] == "response") {
        auto reply = replies.take(packet["request_seq"].toInt());
        if (!packet["success"].toBool()) {
            if (output)
                output(packet["command"].toString() + " · " + packet["message"].toString());
        } else if (reply)
            reply(body);
        return;
    }
    auto event = packet["event"].toString();
    if (event == "initialized") {
        configured = true;
        for (const auto &path : breakpoints.keys())
            sendBreakpoints(path);
        request("configurationDone", {});
    } else if (event == "output") {
        if (output)
            output(body["output"].toString());
    } else if (event == "stopped") {
        thread = body["threadId"].toInt();
        request("stackTrace", {{"threadId", thread}, {"startFrame", 0}, {"levels", 1}},
                [this](auto response) {
                    auto frames = response["stackFrames"].toArray();
                    if (frames.isEmpty())
                        return;
                    auto top = frames.first().toObject();
                    frame = top["id"].toInt();
                    auto path = top["source"].toObject()["path"].toString();
                    int line = top["line"].toInt();
                    if (output)
                        output(QString("暂停 · %1:%2").arg(path).arg(line));
                    if (location && !path.isEmpty())
                        location(path, line);
                });
    } else if (event == "terminated") {
        request("disconnect", {{"terminateDebuggee", false}}, [this](auto) { process->closeWriteChannel(); });
    }
}
void DebugSession::sendBreakpoints(const QString &path) {
    QJsonArray entries;
    for (auto line : breakpoints.value(path))
        entries.append(QJsonObject{{"line", line}});
    request("setBreakpoints", {{"source", QJsonObject{{"path", path}}}, {"breakpoints", entries}});
}
void DebugSession::setBreakpoints(const QString &path, const QList<int> &lines) {
    breakpoints[path] = lines;
    if (configured)
        sendBreakpoints(path);
}
void DebugSession::resume(bool step) {
    if (thread)
        request(step ? "next" : "continue", {{"threadId", thread}});
}
void DebugSession::evaluate(const QString &expression) {
    request("evaluate", {{"frameId", frame}, {"context", "repl"}, {"expression", expression}},
            [this](auto body) {
                if (output)
                    output(body["result"].toString());
            });
}
void DebugSession::stop() {
    request("disconnect", {{"terminateDebuggee", true}});
    processes::stop(process,1200,false);
}
