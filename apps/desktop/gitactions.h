// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "gitui.h"

namespace gitui {
struct Branch {QString name,ref,upstream;bool remote=false,current=false,unborn=false;};
struct Branches {QList<Branch> items;QString error;};
Branches readBranches(const QString& root);
bool stagePath(QWidget*,const QString& root,const QString& path,bool unstage=false);
bool fetch(QWidget*,const QString& root);
bool push(QWidget*,const QString& root);
bool createBranch(QWidget*,const QString& root,const std::function<bool()>& beforeChange);
bool checkout(QWidget*,const QString& root,const Branch&,const std::function<bool()>& beforeChange);
void history(QWidget*,const QString& root,const QString& path,std::function<void(QString)> openFile={});
}

class GitBranchMenu final:public QMenu {
    QMenu *local,*remote;
    QString root;
    quint64 generation=0;
    std::function<bool()> beforeChange;
    std::function<void()> changed;
    void refresh();
public:
    GitBranchMenu(QWidget* parent,QList<QAction*> commands,std::function<bool()> before,std::function<void()> after);
    void setWorkspace(QString directory){root=std::move(directory);++generation;}
};
