// SPDX-License-Identifier: GPL-3.0-only
#include "gitactions.h"
#include "appearance.h"
#include "theme.h"
#include "systemmessages.h"
#include <QtConcurrent>
namespace {
using gitprocess::execute;
bool validBranch(QWidget* parent,const QString& root,const QString& name){
    if(name.isEmpty()||name.startsWith('-')||execute(root,{"check-ref-format","--branch",name}).code){
        QMessageBox::warning(parent,"branch","请输入有效的 Git branch。");return false;
    }
    return true;
}
QString targetPath(const QString& path){return path.isEmpty()?QString("."):path;}
class PatchHighlighter final:public QSyntaxHighlighter {
    void highlightBlock(const QString& text)override{
        QColor color;
        if(text.startsWith('+'))color=QColor("#8fd0a1");
        else if(text.startsWith('-'))color=QColor("#f18c90");
        else if(text.startsWith("@@")||text.startsWith("commit ")||text.startsWith("diff --git"))color=QColor("#80baff");
        else return;
        QTextCharFormat format;format.setForeground(color);setFormat(0,text.size(),format);
    }
public:using QSyntaxHighlighter::QSyntaxHighlighter;
};
}

gitui::Branches gitui::readBranches(const QString& root){
    auto result=execute(root,{"for-each-ref","--sort=refname","--format=%(refname)%00%(HEAD)%00%(upstream:short)%00%(symref)","refs/heads/","refs/remotes/"});
    Branches branches;
    if(result.code){branches.error=QString::fromUtf8(result.err);return branches;}
    for(const auto& line:result.out.split('\n')){
        auto fields=line.split('\0');if(fields.size()<4||!fields[3].isEmpty())continue;
        Branch branch;branch.ref=QString::fromUtf8(fields[0]);branch.remote=branch.ref.startsWith("refs/remotes/");
        branch.name=branch.ref.mid(branch.remote?13:11);branch.current=fields[1].trimmed()=="*";
        branch.upstream=QString::fromUtf8(fields[2]);branches.items<<branch;
    }
    auto current=execute(root,{"symbolic-ref","--quiet","--short","HEAD"}).text();
    bool found=false;for(const auto& branch:branches.items)found|=!branch.remote&&branch.name==current;
    if(!current.isEmpty()&&!found)branches.items.prepend({current,"refs/heads/"+current,{},false,true,true});
    return branches;
}
bool gitui::stagePath(QWidget* parent,const QString& root,const QString& path,bool unstage){
    auto clean=QDir::cleanPath(path);
    if(QDir::isAbsolutePath(path)||clean==".."||clean.startsWith("../")){
        QMessageBox::warning(parent,"Git 路径","请选择项目内的路径。");return false;
    }
    QStringList args{"--literal-pathspecs"};
    if(!unstage)args<<"add"<<"-A";
    else if(!execute(root,{"rev-parse","--verify","HEAD"}).code)args<<"restore"<<"--staged";
    else args<<"rm"<<"--cached"<<"-r"<<"--ignore-unmatch";
    args<<"--"<<targetPath(path);
    return !runOperation(parent,root,unstage?"restore --staged":"add",args).code;
}
bool gitui::fetch(QWidget* parent,const QString& root){
    if(execute(root,{"remote"}).text().isEmpty()){QMessageBox::information(parent,"fetch","当前仓库没有配置远程地址。");return false;}
    return !runOperation(parent,root,"fetch",{"fetch","--all"}).code;
}
bool gitui::push(QWidget* parent,const QString& root){
    auto branch=execute(root,{"symbolic-ref","--quiet","--short","HEAD"}).text();
    auto head=execute(root,{"rev-parse","--verify","HEAD"});
    if(branch.isEmpty()||head.code){QMessageBox::information(parent,"push","请先切换到有提交的本地分支。");return false;}
    auto names=execute(root,{"remote"}).text().split('\n',Qt::SkipEmptyParts);
    if(names.isEmpty()){systemmessages::center().publish("Git","push · 无远程地址",systemmessages::State::Warning,"当前仓库没有配置 remote，push 未执行。",root);QMessageBox::information(parent,"push","当前仓库没有配置远程地址，可在终端使用 git remote add 添加。");return false;}
    QDialog dialog(parent);dialog.setWindowTitle("push");dialog.setObjectName("gitPush");dialog.resize(520,240);
    QFormLayout layout(&dialog);layout.setContentsMargins(24,24,24,24);layout.setSpacing(14);
    QComboBox remotes;remotes.setObjectName("gitPushRemote");remotes.addItems(names);layout.addRow("远程仓库",&remotes);
    auto configured=execute(root,{"config","--get","branch."+branch+".remote"}).text();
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
    if(execute(root,{"symbolic-ref","--quiet","--short","HEAD"}).text()!=branch||execute(root,{"rev-parse","HEAD"}).text()!=head.text()){
        QMessageBox::warning(parent,"分支已变化","当前分支或提交已发生变化，请重新打开push窗口确认。");return false;
    }
    return !runOperation(parent,root,"push "+branch,{"push","--set-upstream","--",remotes.currentText(),"refs/heads/"+branch+":refs/heads/"+branch}).code;
}
bool gitui::createBranch(QWidget* parent,const QString& root,const std::function<bool()>& beforeChange){
    bool ok=false;auto name=QInputDialog::getText(parent,"switch -c","Branch name（创建后 switch）",QLineEdit::Normal,{},&ok).trimmed();
    if(!ok||!validBranch(parent,root,name))return false;
    if(beforeChange&&!beforeChange())return false;
    return !runOperation(parent,root,"switch -c "+name,{"switch","-c",name}).code;
}
bool gitui::checkout(QWidget* parent,const QString& root,const Branch& branch,const std::function<bool()>& beforeChange){
    if(!branch.remote&&execute(root,{"symbolic-ref","--quiet","--short","HEAD"}).text()==branch.name)return false;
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
void gitui::history(QWidget* parent,const QString& root,const QString& path){
    QDialog dialog(parent);dialog.setWindowTitle("git log · "+targetPath(path));dialog.setObjectName("gitHistory");dialog.resize(850,600);
    QVBoxLayout layout(&dialog);QLabel status("正在读取提交记录…");layout.addWidget(&status);
    QSplitter split(Qt::Vertical);QTreeWidget commits;commits.setObjectName("gitCommits");commits.setRootIsDecorated(false);
    commits.setHeaderLabels({"提交","日期","作者","说明"});commits.header()->setSectionResizeMode(3,QHeaderView::Stretch);
    QPlainTextEdit patch;patch.setReadOnly(true);patch.setLineWrapMode(QPlainTextEdit::NoWrap);patch.setFont(appearance::codeFont());patch.setFrameShape(QFrame::NoFrame);new PatchHighlighter(patch.document());
    split.addWidget(&commits);split.addWidget(&patch);split.setSizes({210,340});layout.addWidget(&split,1);
    QDialogButtonBox buttons(QDialogButtonBox::Close);buttons.button(QDialogButtonBox::Close)->setText("关闭");layout.addWidget(&buttons);
    QObject::connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    quint64 generation=0;
    QObject::connect(&commits,&QTreeWidget::currentItemChanged,&dialog,[&](QTreeWidgetItem* item){
        if(!item)return;auto request=++generation;auto hash=item->data(0,Qt::UserRole).toString();patch.setPlainText("正在读取提交内容…");
        auto watcher=new QFutureWatcher<gitprocess::Result>(&dialog);
        QObject::connect(watcher,&QFutureWatcherBase::finished,&dialog,[&,watcher,request]{
            auto result=watcher->result();watcher->deleteLater();if(request!=generation)return;
            constexpr qsizetype previewLimit=2*1024*1024;
            auto bytes=result.code?result.err:result.out.left(previewLimit);
            bool truncated=!result.code&&result.out.size()>previewLimit;
            int end=0;
            for(int line=0;line<10000;++line){auto next=bytes.indexOf('\n',end);if(next<0){end=-1;break;}end=next+1;}
            if(end>=0&&end<bytes.size()){bytes.truncate(end);truncated=true;}
            auto text=QString::fromUtf8(bytes);
            if(truncated)text+="\n\n预览已截断（最多 2 MiB／10000 行），完整提交可在终端使用 git show 查看。";
            patch.setPlainText(text);
        });
        watcher->setFuture(QtConcurrent::run([root,path,hash]{return execute(root,{"--literal-pathspecs","show","--no-color","--no-ext-diff","--no-textconv","--format=fuller",hash,"--",targetPath(path)});}));
    });
    auto watcher=new QFutureWatcher<gitprocess::Result>(&dialog);
    QObject::connect(watcher,&QFutureWatcherBase::finished,&dialog,[&,watcher]{
        auto result=watcher->result();watcher->deleteLater();
        if(result.code){status.setText("无法读取提交记录");patch.setPlainText(QString::fromUtf8(result.err));return;}
        auto fields=result.out.split('\0');int count=0;
        for(int i=0;i+4<fields.size();i+=5){
            auto full=QString::fromLatin1(fields[i]).trimmed();if(full.isEmpty())continue;
            auto item=new QTreeWidgetItem(&commits,{QString::fromUtf8(fields[i+1]),QString::fromUtf8(fields[i+2]),QString::fromUtf8(fields[i+3]),QString::fromUtf8(fields[i+4])});
            item->setData(0,Qt::UserRole,full);++count;
        }
        status.setText(count?QString("最近 %1 条提交").arg(count):"此路径暂无提交记录");
        if(count)commits.setCurrentItem(commits.topLevelItem(0));
    });
    watcher->setFuture(QtConcurrent::run([root,path]{return execute(root,{"--literal-pathspecs","log","-n","100","--date=short","--format=%H%x00%h%x00%ad%x00%an%x00%s%x00","--",targetPath(path)});}));
    dialog.exec();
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
