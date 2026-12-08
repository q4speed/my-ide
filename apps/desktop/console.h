#pragma once
#include "debugsession.h"
#include <QProcess>
#include <QtWidgets>

class Console : public QWidget {
  public:
    explicit Console(QWidget *parent = nullptr);
    void launch(const QString &root, const QString &title, const QString &program, QStringList args);
    void refreshGitLog();
    void showGitLog(const QString& root,const QString& path={});
    void run(const QString &root);
    void terminal(const QString &root);
    void debug(const QString &root, const QString &file);
    bool canStop() const;
    bool hasRunningSessions()const;
    void stop();
    void toggleBreakpoint(const QString &path, int line);
    QList<int> breakpointLines(const QString &path) const { return breakpoints.value(path); }
    void stopAll();
    std::function<void(QString, int)> openLocation;

  private:
    QTabWidget *tabs;
    QHash<QWidget *, DebugSession *> debuggers;
    QHash<QString, QList<int>> breakpoints;
    QHash<QWidget *, QProcess *> sessions;
    void stopProcess(QProcess *);
};
