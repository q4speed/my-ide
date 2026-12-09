// SPDX-License-Identifier: GPL-3.0-only
#include "gitactions.h"
#include "gitadddialog.h"
#include "gitlogpanel.h"
#include "appearance.h"
#include "gitquery.h"
#include "processsupervisor.h"
#include "theme.h"
#include "systemmessages.h"
#include <QtConcurrent>
namespace {
using gitui::query;
bool validBranch(QWidget* parent,const QString& root,const QString& name){
    if(name.isEmpty()||name.startsWith('-')||query(root,{"check-ref-format","--branch",name}).code){
        QMessageBox::warning(parent,"branch","请输入有效的 Git branch。");return false;
    }
    return true;
}
QString targetPath(const QString& path){return path.isEmpty()?QString("."):path;}

}

gitui::Branches gitui::readBranches(const QString& root){
    auto result=query(root,{"for-each-ref","--sort=refname","--format=%(refname)%00%(HEAD)%00%(upstream:short)%00%(symref)","refs/heads/","refs/remotes/"});
    Branches branches;
    if(result.code){branches.error=QString::fromUtf8(result.err);return branches;}
    for(const auto& line:result.out.split('\n')){
        auto fields=line.split('\0');if(fields.size()<4||!fields[3].isEmpty())continue;
        Branch branch;branch.ref=QString::fromUtf8(fields[0]);branch.remote=branch.ref.startsWith("refs/remotes/");
        branch.name=branch.ref.mid(branch.remote?13:11);branch.current=fields[1].trimmed()=="*";
        branch.upstream=QString::fromUtf8(fields[2]);branches.items<<branch;
    }
    auto current=query(root,{"symbolic-ref","--quiet","--short","HEAD"}).text();
    bool found=false;for(const auto& branch:branches.items)found|=!branch.remote&&branch.name==current;
    if(!current.isEmpty()&&!found)branches.items.prepend({current,"refs/heads/"+current,{},false,true,true});
    return branches;
}
bool gitui::stagePath(QWidget* parent,const QString& root,const QString& path,bool unstage){
    auto clean=QDir::cleanPath(path);
    if(QDir::isAbsolutePath(path)||clean==".."||clean.startsWith("../")){
        QMessageBox::warning(parent,"Git 路径","请选择项目内的路径。");return false;
    }
    if(!unstage)return addWithPreview(parent,root,path);
    QStringList args{"--literal-pathspecs"};
    if(!query(root,{"rev-parse","--verify","HEAD"}).code)args<<"restore"<<"--staged";
    else args<<"rm"<<"--cached"<<"-r"<<"--ignore-unmatch";
    args<<"--"<<targetPath(path);
    return !runOperation(parent,root,unstage?"restore --staged":"add",args).code;
}
bool gitui::fetch(QWidget* parent,const QString& root){
    if(query(root,{"remote"}).text().isEmpty()){QMessageBox::information(parent,"fetch","当前仓库没有配置远程地址。");return false;}
    return !runOperation(parent,root,"fetch",{"fetch","--all"}).code;
}
bool gitui::push(QWidget* parent,const QString& root){
    auto branch=query(root,{"symbolic-ref","--quiet","--short","HEAD"}).text();
    auto head=query(root,{"rev-parse","--verify","HEAD"});
    if(branch.isEmpty()||head.code){QMessageBox::information(parent,"push","请先切换到有提交的本地分支。");return false;}
    auto names=query(root,{"remote"}).text().split('\n',Qt::SkipEmptyParts);
    if(names.isEmpty()){systemmessages::center().publish("Git","push · 无远程地址",systemmessages::State::Warning,"当前仓库没有配置 remote，push 未执行。",root);QMessageBox::information(parent,"push","当前仓库没有配置远程地址，可在终端使用 git remote add 添加。");return false;}
    QDialog dialog(parent);dialog.setWindowTitle("push");dialog.setObjectName("gitPush");dialog.resize(520,240);
    QFormLayout layout(&dialog);layout.setContentsMargins(24,24,24,24);layout.setSpacing(14);
    QComboBox remotes;remotes.setObjectName("gitPushRemote");remotes.addItems(names);layout.addRow("远程仓库",&remotes);
    auto configured=query(root,{"config","--get","branch."+branch+".remote"}).text();
    auto selected=remotes.findText(configured.isEmpty()?"origin":configured);if(selected>=0)remotes.setCurrentIndex(selected);
    QLabel source(branch+" · "+head.text().left(8));source.setWordWrap(true);layout.addRow("当前分支",&source);
    QLabel destination(remotes.currentText()+"/"+branch);destination.setWordWrap(true);layout.addRow("目标分支",&destination);
    QObject::connect(&remotes,&QComboBox::currentTextChanged,&dialog,[&](const QString& name){destination.setText(name+"/"+branch);});
    QLabel note("仅push已有提交，未提交的编辑不会包含在内。不会使用强制push。");note.setWordWrap(true);layout.addRow(&note);
    QDialogButtonBox buttons(QDialogButtonBox::Cancel);auto submit=buttons.addButton("push",QDialogButtonBox::AcceptRole);
    submit->setProperty("primary",true);buttons.button(QDialogButtonBox::Cancel)->setText("取消");layout.addRow(&buttons);
    QObject::connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    QObject::connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if(dialog.exec()!=QDialog::Accepted)return false;
    if(query(root,{"symbolic-ref","--quiet","--short","HEAD"}).text()!=branch||query(root,{"rev-parse","HEAD"}).text()!=head.text()){
        QMessageBox::warning(parent,"分支已变化","当前分支或提交已发生变化，请重新打开push窗口确认。");return false;
    }
    auto remote=remotes.currentText();
    if(runOperation(parent,root,"push "+branch,{"push","--",remote,head.text()+":refs/heads/"+branch}).code)return false;
    auto current=query(root,{"rev-parse","HEAD"}).text();
    if(current==head.text()&&query(root,{"symbolic-ref","--quiet","--short","HEAD"}).text()==branch){
        auto track=query(root,{"branch","--set-upstream-to="+remote+"/"+branch,"--",branch});
        if(track.code)systemmessages::center().publish("Git","push · upstream 未设置",systemmessages::State::Warning,QString::fromUtf8(track.err),root);
    }else systemmessages::center().publish("Git","push · 本地分支已变化",systemmessages::State::Warning,"已 push 确认窗口显示的提交 "+head.text()+"；之后的本地提交未包含。",root);
    return true;
}
bool gitui::createBranch(QWidget* parent,const QString& root,const std::function<bool()>& beforeChange){
    bool ok=false;auto name=QInputDialog::getText(parent,"switch -c","Branch name（创建后 switch）",QLineEdit::Normal,{},&ok).trimmed();
    if(!ok||!validBranch(parent,root,name))return false;
    if(beforeChange&&!beforeChange())return false;
    return !runOperation(parent,root,"switch -c "+name,{"switch","-c",name}).code;
}
bool gitui::checkout(QWidget* parent,const QString& root,const Branch& branch,const std::function<bool()>& beforeChange){
    if(!branch.remote&&query(root,{"symbolic-ref","--quiet","--short","HEAD"}).text()==branch.name)return false;
    QString name;
    if(branch.remote){
        bool ok=false;name=QInputDialog::getText(parent,"switch --track","Local branch name",QLineEdit::Normal,branch.name.section('/',1),&ok).trimmed();
        if(!ok||!validBranch(parent,root,name))return false;
    }
    if(beforeChange&&!beforeChange())return false;
    QStringList args{"switch"};
    if(branch.remote)args<<"--track"<<"-c"<<name<<branch.ref;
    else args<<"--no-guess"<<branch.name;
    return !runOperation(parent,root,"switch "+branch.name,args).code;
}
void gitui::history(QWidget* parent,const QString& root,const QString& path,std::function<void(QString)> openFile){
    QDialog dialog(parent);dialog.setObjectName("gitHistory");dialog.setWindowTitle("Git log");dialog.resize(1180,680);QVBoxLayout layout(&dialog);layout.setContentsMargins(8,8,8,8);auto panel=new GitLogPanel(root,path,&dialog);panel->openFile=std::move(openFile);layout.addWidget(panel);QDialogButtonBox buttons(QDialogButtonBox::Close);layout.addWidget(&buttons);QObject::connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);dialog.exec();
}

GitBranchMenu::GitBranchMenu(QWidget* parent,QList<QAction*> commands,std::function<bool()> before,std::function<void()> after)
    :QMenu(parent),beforeChange(std::move(before)),changed(std::move(after)){
    setObjectName("gitBranchMenu");
    for(auto action:commands)addAction(action);
    addSeparator();local=addMenu("Local");remote=addMenu("Remote");
    connect(this,&QMenu::aboutToShow,this,[this]{refresh();});
}
void GitBranchMenu::refresh(){
    auto request=++generation;auto directory=root;
    for(auto menu:{local,remote}){menu->clear();menu->addAction("正在读取…")->setEnabled(false);}
    auto watcher=new QFutureWatcher<gitui::Branches>(this);
    connect(watcher,&QFutureWatcherBase::finished,this,[this,watcher,request,directory]{
        auto branches=watcher->result();watcher->deleteLater();if(request!=generation||directory!=root)return;
        local->clear();remote->clear();
        if(!branches.error.isEmpty()){local->addAction("读取失败")->setEnabled(false);local->setToolTip(branches.error);return;}
        for(const auto& branch:branches.items){
            auto menu=branch.remote?remote:local;
            auto title=branch.name+(branch.unborn?"（尚无提交）":QString{})+(branch.upstream.isEmpty()?QString{}:"  →  "+branch.upstream);
            auto action=menu->addAction(title);action->setToolTip(branch.ref);action->setCheckable(true);action->setChecked(branch.current);
            connect(action,&QAction::triggered,this,[this,directory,branch]{if(gitui::checkout(parentWidget(),directory,branch,beforeChange)&&changed)changed();});
        }
        for(auto menu:{local,remote})if(menu->isEmpty())menu->addAction("暂无分支")->setEnabled(false);
    });
    watcher->setFuture(QtConcurrent::run(gitui::readBranches,directory));
}
