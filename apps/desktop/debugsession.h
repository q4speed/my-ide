// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
#include <functional>

class DebugSession : public QObject {
  public:
    using QObject::QObject;
    void start(QString adapter, QStringList arguments, QString root, QString program, QString adapterId);
    void setBreakpoints(const QString &path, const QList<int> &lines);
    void resume(bool step);
    void evaluate(const QString &expression);
    bool running() const { return process.state() != QProcess::NotRunning; }
    void stop();
    std::function<void(QString)> output;
    std::function<void(QString, int)> location;
    std::function<void()> ended;

  private:
    using Reply = std::function<void(QJsonObject)>;
    void request(const QString &command, QJsonObject arguments, Reply reply = {});
    void dispatch(QJsonObject packet);
    void drain();
    void sendBreakpoints(const QString &path);
    QProcess process;
    QByteArray buffer;
    QHash<int, Reply> replies;
    QHash<QString, QList<int>> breakpoints;
    int sequence = 0, thread = 0, frame = 0;
    bool configured = false;
};
