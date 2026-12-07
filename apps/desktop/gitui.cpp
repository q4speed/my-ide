// SPDX-License-Identifier: GPL-3.0-only
#include "gitui.h"
#include "appearance.h"
#include "theme.h"

namespace {
struct Result {
    int code;
    QByteArray out, err;
    QString text() const { return QString::fromUtf8(out).trimmed(); }
};
Result execute(QString root, QStringList args) {
    QProcess p;
    p.setWorkingDirectory(root);
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("GIT_TERMINAL_PROMPT", "0");
    p.setProcessEnvironment(env);
    p.start("git", args);
    if (!p.waitForStarted(2000))
        return {-1, {}, p.errorString().toUtf8()};
    if (!p.waitForFinished(4000)) {
        p.kill();
        p.waitForFinished();
        return {-1, {}, "Git 操作超时"};
    }
    return {p.exitCode(), p.readAllStandardOutput(), p.readAllStandardError()};
}
// Interactive operations (network, hooks, staging) run via the event loop.
Result operation(QWidget *parent, QString root, QString title, QStringList args) {
    QProgressDialog progress(title, "取消", 0, 0, parent);
    progress.setWindowTitle("Git");
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(250);
    progress.setAutoClose(false);
    QProcess process;
    process.setWorkingDirectory(root);
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("GIT_TERMINAL_PROMPT", "0");
    process.setProcessEnvironment(env);
    QEventLoop loop;
    QObject::connect(&process, &QProcess::finished, &loop, &QEventLoop::quit);
    QObject::connect(&process, &QProcess::errorOccurred, &loop, [&](auto e) {
        if (e == QProcess::FailedToStart)
            loop.quit();
    });
    QObject::connect(&progress, &QProgressDialog::canceled, &process, &QProcess::kill);
    process.start("git", args);
    if (process.state() != QProcess::NotRunning)
        loop.exec();
    progress.close();
    Result r{process.error() == QProcess::FailedToStart || process.exitStatus() == QProcess::CrashExit
                 ? -1
                 : process.exitCode(),
             process.readAllStandardOutput(), process.readAllStandardError()};
    if (r.code) {
        QString reason = QString::fromUtf8(r.err).trimmed();
        QMessageBox::warning(parent, title, reason.isEmpty() ? process.errorString() : reason);
    }
    return r;
}
QString repo(QWidget *parent, QString root) {
    auto r = execute(root, {"rev-parse", "--show-toplevel"});
    if (r.code) {
        QMessageBox::information(parent, "Git",
                                 "当前目录没有可用的 Git 仓库。可从“文件 → 克隆仓库”打开远程项目。");
        return {};
    }
    return r.text();
}
class WorkbenchStyle : public QProxyStyle {
  public:
    WorkbenchStyle() : QProxyStyle("Fusion") {}
    void drawPrimitive(PrimitiveElement element, const QStyleOption *opt, QPainter *p,
                       const QWidget *w = nullptr) const override {
        if(element==PE_IndicatorCheckBox){
            p->save();p->setRenderHint(QPainter::Antialiasing);
            auto rect=QRectF(opt->rect).adjusted(1.5,1.5,-1.5,-1.5);bool checked=opt->state&State_On;
            p->setPen(QPen(QColor(checked?"#8db2e4":"#627185"),1));
            p->setBrush(QColor(checked?"#5b85bc":"#171c22"));p->drawRoundedRect(rect,3,3);
            if(checked){p->setPen(QPen(Qt::white,1.5,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
                p->drawPolyline(QPolygonF{QPointF(rect.left()+3,rect.center().y()),QPointF(rect.center().x()-1,rect.bottom()-3),QPointF(rect.right()-2,rect.top()+3)});}
            p->restore();return;
        }
        if (element != PE_IndicatorTabClose) {
            QProxyStyle::drawPrimitive(element, opt, p, w);
            return;
        }
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        auto c = QRectF(opt->rect).center();
        bool hover = opt->state & State_MouseOver;
        if (hover) {
            p->setPen(Qt::NoPen);
            p->setBrush(QColor("#40474f"));
            p->drawRoundedRect(QRectF(c.x() - 8, c.y() - 8, 16, 16), 4, 4);
        }
        p->setPen(QPen(QColor(hover ? "#eef0f2" : "#9aa3ad"), 1.45, Qt::SolidLine, Qt::RoundCap));
        p->drawLine(c - QPointF(3, 3), c + QPointF(3, 3));
        p->drawLine(c + QPointF(3, -3), c + QPointF(-3, 3));
        p->restore();
    }
};
} // namespace
void gitui::applyStyle(QApplication &app) {
    app.setStyle(new WorkbenchStyle);
    app.setPalette(theme::palette());
    app.setStyleSheet(theme::stylesheet());
}
void gitui::settings(QWidget *parent, const QString &root, std::function<void(int)> applyFont) {
    QDialog dlg(parent);
    dlg.setWindowTitle("设置");
    dlg.resize(800,590);
    dlg.setMinimumWidth(680);
    QVBoxLayout layout(&dlg);layout.setContentsMargins(0,0,0,0);layout.setSpacing(0);
    QWidget content;QHBoxLayout contentLayout(&content);contentLayout.setContentsMargins(0,0,0,0);contentLayout.setSpacing(0);
    QListWidget navigation;navigation.setProperty("role","settingsNav");navigation.setFixedWidth(148);
    navigation.addItems({"外观","Git","快捷键"});for(int i=0;i<navigation.count();++i)navigation.item(i)->setSizeHint(QSize(120,40));contentLayout.addWidget(&navigation);
    QTabWidget pages;pages.tabBar()->hide();contentLayout.addWidget(&pages,1);layout.addWidget(&content,1);
    QObject::connect(&navigation,&QListWidget::currentRowChanged,&pages,&QTabWidget::setCurrentIndex);
    navigation.setCurrentRow(0);
    QWidget appearancePage, gitPage, shortcutPage;
    pages.addTab(&appearancePage, "外观");
    pages.addTab(&gitPage, "Git");
    pages.addTab(&shortcutPage,"快捷键");
    QFormLayout shortcutLayout(&shortcutPage);
    QKeySequenceEdit searchShortcut(QKeySequence(QSettings().value("shortcuts/projectSearch","Ctrl+Shift+F").toString(),QKeySequence::PortableText));
    searchShortcut.setMaximumSequenceLength(1);
    shortcutLayout.addRow("在文件中查找",&searchShortcut);
    QPushButton resetShortcut("恢复默认");
    shortcutLayout.addRow(&resetShortcut);
    QObject::connect(&resetShortcut,&QPushButton::clicked,&dlg,[&]{searchShortcut.setKeySequence(QKeySequence("Ctrl+Shift+F"));});
    QFormLayout visual(&appearancePage);
    auto configureForm=[](QFormLayout& form){
        form.setContentsMargins(theme::pagePadding,theme::pagePadding,theme::pagePadding,theme::pagePadding);
        form.setVerticalSpacing(14);form.setHorizontalSpacing(18);
        form.setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        form.setFormAlignment(Qt::AlignTop);
        form.setLabelAlignment(Qt::AlignLeft|Qt::AlignVCenter);
    };
    configureForm(visual);configureForm(shortcutLayout);
    QLabel visualTitle("字体与编辑器");visualTitle.setProperty("role","heading");visual.addRow(&visualTitle);
    QComboBox uiFont,codeFont;
    uiFont.setObjectName("uiFont");codeFont.setObjectName("codeFont");
    auto populate=[](QComboBox& box,const QString& key,bool code){
        box.setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box.setMinimumContentsLength(20);box.addItem("系统默认",QString{});
        auto families=QFontDatabase::families();
        if(code)std::stable_sort(families.begin(),families.end(),[](const QString& a,const QString& b){return QFontDatabase::isFixedPitch(a)>QFontDatabase::isFixedPitch(b);});
        for(auto family:families)box.addItem(family,family);
        auto selected=box.findData(QSettings().value(key).toString());box.setCurrentIndex(qMax(0,selected));
        box.setToolTip(code?"本机已安装字体，等宽字体优先排列":"本机已安装字体");
    };
    populate(uiFont,"appearance/uiFamily",false);populate(codeFont,"appearance/codeFamily",true);
    visual.addRow("界面字体",&uiFont);visual.addRow("代码与终端字体",&codeFont);
    QSpinBox size;
    size.setRange(10, 32);
    size.setSuffix(" pt");
    size.setValue(appearance::points());
    visual.addRow("界面与代码字号", &size);
    QFrame previewBox;previewBox.setProperty("role","preview");
    QLabel preview("界面预览  文件 · 搜索 · Settings"),codePreview("代码预览  const value = 42; // 中文注释");
    preview.setWordWrap(true);codePreview.setWordWrap(true);
    QVBoxLayout previewLayout(&previewBox);previewLayout.setContentsMargins(12,10,12,10);previewLayout.setSpacing(8);
    previewLayout.addWidget(&preview);previewLayout.addWidget(&codePreview);
    visual.addRow(&previewBox);
    auto updatePreview=[&]{
        auto ui=appearance::systemUiFont();
        if(!uiFont.currentData().toString().isEmpty())ui.setFamily(uiFont.currentData().toString());
        ui.setPointSize(size.value());preview.setFont(ui);
        auto code=QFontDatabase::systemFont(QFontDatabase::FixedFont);
        if(!codeFont.currentData().toString().isEmpty())code.setFamily(codeFont.currentData().toString());
        code.setPointSize(size.value());codePreview.setFont(code);
    };
    QObject::connect(&uiFont,&QComboBox::currentIndexChanged,&dlg,updatePreview);
    QObject::connect(&codeFont,&QComboBox::currentIndexChanged,&dlg,updatePreview);
    QObject::connect(&size,&QSpinBox::valueChanged,&dlg,updatePreview);updatePreview();
    QSpinBox indent;
    indent.setRange(1, 12);
    indent.setValue(QSettings().value("editor/tabWidth", 4).toInt());
    visual.addRow("Tab 宽度（空格）", &indent);
    QCheckBox wrap("自动换行");
    wrap.setChecked(QSettings().value("editor/wrap", false).toBool());
    visual.addRow("长行显示", &wrap);
    QFormLayout form(&gitPage);configureForm(form);
    QLabel gitTitle("提交与远程仓库");gitTitle.setProperty("role","heading");form.addRow(&gitTitle);
    bool local = !execute(root, {"rev-parse", "--show-toplevel"}).code;
    QComboBox scope;
    if (local)
        scope.addItem("仅当前仓库", "--local");
    scope.addItem("当前用户的所有仓库", "--global");
    form.addRow("署名范围", &scope);
    QLineEdit name, email;
    form.addRow("提交姓名", &name);
    form.addRow("提交邮箱", &email);
    auto reload = [&] {
        for (auto [key, field] : {std::pair{"user.name", &name}, std::pair{"user.email", &email}}) {
            auto r = execute(root, {"config", scope.currentData().toString(), "--get", key});
            field->setText(r.text());
            field->setModified(false);
            field->setPlaceholderText(scope.currentData() == "--local"
                                          ? execute(root, {"config", "--global", "--get", key}).text()
                                          : QString{});
        }
    };
    reload();
    QObject::connect(&scope, &QComboBox::currentIndexChanged, &dlg, reload);
    QLabel auth("HTTPS 使用 Git 已配置的凭据助手，SSH 使用系统密钥。提交署名与远程登录分别管理。");
    auth.setWordWrap(true);
    form.addRow("远程认证", &auth);
    QComboBox remotes;
    QPushButton probe("测试连接");
    QHBoxLayout row;
    if (local) {
        remotes.addItems(execute(root, {"remote"}).text().split('\n', Qt::SkipEmptyParts));
        row.addWidget(&remotes);
        row.addWidget(&probe);
        form.addRow("远程仓库", &row);
        probe.setEnabled(remotes.count() > 0);
        QObject::connect(&probe, &QPushButton::clicked, &dlg, [&] {
            if (!operation(&dlg, root, "测试远程读取权限", {"ls-remote", "--", remotes.currentText(), "HEAD"})
                     .code)
                QMessageBox::information(&dlg, "连接成功", "当前凭据可以读取该远程仓库。");
        });
    }
    QWidget footer;footer.setProperty("role","settingsFooter");
    QDialogButtonBox buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    buttons.button(QDialogButtonBox::Save)->setText("保存");
    buttons.button(QDialogButtonBox::Save)->setProperty("primary",true);
    buttons.button(QDialogButtonBox::Cancel)->setText("取消");
    QHBoxLayout footerLayout(&footer);
    footerLayout.setContentsMargins(16,12,16,12);footerLayout.addStretch();footerLayout.addWidget(&buttons);layout.addWidget(&footer);
    QObject::connect(&buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    QObject::connect(&buttons, &QDialogButtonBox::accepted, &dlg, [&] {
        auto chosen=searchShortcut.keySequence();
        if(chosen.isEmpty()){QMessageBox::warning(&dlg,"快捷键","请为项目搜索指定一个快捷键。");return;}
        for(auto action:parent?parent->findChildren<QAction*>():QList<QAction*>{}){
            if(action->text()=="在文件中查找…")continue;
            for(auto existing:action->shortcuts())if(existing==chosen){QMessageBox::warning(&dlg,"快捷键冲突","此快捷键已用于："+action->text());return;}
        }
        QSettings().setValue("shortcuts/projectSearch",chosen.toString(QKeySequence::PortableText));
        for (auto [key, field] : {std::pair{"user.name", &name}, std::pair{"user.email", &email}}) {
            if (!field->isModified())
                continue;
            auto val = field->text().trimmed();
            QStringList args{"config", scope.currentData().toString()};
            if (val.isEmpty())
                args << "--unset-all" << key;
            else
                args << "--replace-all" << key << val;
            auto r = execute(root, args);
            if (r.code && !(val.isEmpty() && r.code == 5)) {
                QMessageBox::warning(&dlg, "保存 Git 设置失败", QString::fromUtf8(r.err));
                return;
            }
            field->setModified(false);
        }
        QSettings().setValue("editor/tabWidth", indent.value());
        QSettings().setValue("editor/wrap", wrap.isChecked());
        QSettings().setValue("appearance/uiFamily",uiFont.currentData().toString());
        QSettings().setValue("appearance/codeFamily",codeFont.currentData().toString());
        applyFont(size.value());
        dlg.accept();
    });
    dlg.exec();
}
bool gitui::pull(QWidget *parent, const QString &root) {
    auto dir = repo(parent, root);
    if (dir.isEmpty())
        return false;
    auto upstream = execute(dir, {"rev-parse", "--abbrev-ref", "--symbolic-full-name", "@{upstream}"});
    if (upstream.code) {
        QMessageBox::information(parent, "拉取",
                                 "当前分支没有跟踪远程分支。请先在终端设置 upstream，或克隆已有远程仓库。");
        return false;
    }
    auto r = operation(parent, dir, "正在拉取 " + upstream.text(), {"pull", "--ff-only"});
    if (!r.code)
        QMessageBox::information(parent, "拉取完成", r.text());
    return !r.code;
}
QString gitui::clone(QWidget *parent) {
    auto url = QInputDialog::getText(parent, "克隆仓库", "远程仓库地址（HTTPS 或 SSH）").trimmed();
    if (url.isEmpty())
        return {};
    if (!url.startsWith("https://") && !url.startsWith("ssh://") &&
        !QRegularExpression(R"(^[\w.-]+@[\w.-]+:[\w./-]+$)").match(url).hasMatch()) {
        QMessageBox::warning(parent, "克隆仓库", "请输入 HTTPS 或 SSH 地址。");
        return {};
    }
    auto folder = QFileDialog::getExistingDirectory(parent, "选择存放仓库的父目录");
    if (folder.isEmpty())
        return {};
    auto name = url.section('/', -1).section(':', -1);
    if (name.endsWith(".git"))
        name.chop(4);
    bool ok = false;
    name = QInputDialog::getText(parent, "克隆仓库", "本地目录名", QLineEdit::Normal, name, &ok);
    if (!ok || name.isEmpty())
        return {};
    if (name == "." || name == ".." || name.contains('/') || name.contains('\\') ||
        QFileInfo::exists(QDir(folder).filePath(name))) {
        QMessageBox::warning(parent, "克隆仓库", "请选择一个尚不存在的本地目录名。");
        return {};
    }
    auto dest = QDir(folder).filePath(name);
    return operation(parent, folder, "正在克隆仓库", {"clone", "--", url, dest}).code ? QString{} : dest;
}
void gitui::commit(QWidget *parent, const QString &root) {
    auto dir = repo(parent, root);
    if (dir.isEmpty())
        return;
    QDialog dlg(parent);
    dlg.setWindowTitle("提交更改");
    dlg.resize(640, 510);
    QVBoxLayout layout(&dlg);
    QLabel branch("分支  " + execute(dir, {"branch", "--show-current"}).text());
    layout.addWidget(&branch);
    QListWidget files;
    files.setSelectionMode(QAbstractItemView::ExtendedSelection);
    layout.addWidget(&files);
    QHBoxLayout staging;
    QPushButton stage("暂存选中文件"), unstage("取消暂存");
    staging.addWidget(&stage);
    staging.addWidget(&unstage);
    staging.addStretch();
    layout.addLayout(&staging);
    stage.setEnabled(false);
    unstage.setEnabled(false);
    QLabel staged("将提交的暂存差异");
    layout.addWidget(&staged);
    QPlainTextEdit preview;
    preview.setReadOnly(true);
    layout.addWidget(&preview);
    QLineEdit msg;
    msg.setPlaceholderText("提交说明");
    layout.addWidget(&msg);
    QDialogButtonBox buttons(QDialogButtonBox::Cancel);
    auto submit = buttons.addButton("提交暂存内容", QDialogButtonBox::AcceptRole);
    layout.addWidget(&buttons);
    QString expected;
    auto refresh = [&] {
        files.clear();
        auto status =
            execute(dir, {"status", "--porcelain=v1", "-z", "--no-renames", "--untracked-files=all"});
        for (auto entry : status.out.split('\0'))
            if (entry.size() > 3) {
                auto path = QString::fromUtf8(entry.mid(3));
                bool staged = entry[0] != ' ' && entry[0] != '?';
                bool pending = entry[1] != ' ';
                QString label =
                    staged ? (pending ? "部分暂存" : "已暂存") : (entry[0] == '?' ? "新文件" : "未暂存");
                auto item = new QListWidgetItem(label + "    " + path, &files);
                item->setData(Qt::UserRole, path);
                item->setData(Qt::UserRole + 1, staged);
                item->setData(Qt::UserRole + 2, pending);
            }
        auto tree = execute(dir, {"write-tree"});
        auto diff = execute(dir, {"diff", "--cached", "--no-color", "--no-ext-diff", "--no-textconv"});
        expected = tree.code || diff.code ? QString{} : tree.text();
        preview.setPlainText(QString::fromUtf8(diff.out));
        submit->setEnabled(!expected.isEmpty() && !diff.out.isEmpty() && !msg.text().trimmed().isEmpty());
        if (status.code || tree.code || diff.code)
            preview.setPlainText(QString::fromUtf8(status.err + tree.err + diff.err));
    };
    refresh();
    QObject::connect(&files, &QListWidget::itemSelectionChanged, &dlg, [&] {
        bool canStage = false, canUnstage = false;
        for (auto item : files.selectedItems()) {
            canStage |= item->data(Qt::UserRole + 2).toBool();
            canUnstage |= item->data(Qt::UserRole + 1).toBool();
        }
        stage.setEnabled(canStage);
        unstage.setEnabled(canUnstage);
    });
    QObject::connect(&unstage, &QPushButton::clicked, &dlg, [&] {
        QStringList args{"--literal-pathspecs"};
        if (execute(dir, {"rev-parse", "--verify", "HEAD"}).code)
            args << "rm" << "--cached";
        else
            args << "restore" << "--staged";
        args << "--";
        for (auto item : files.selectedItems())
            if (item->data(Qt::UserRole + 1).toBool())
                args << item->data(Qt::UserRole).toString();
        operation(&dlg, dir, "取消暂存", args);
        refresh();
    });
    QObject::connect(&stage, &QPushButton::clicked, &dlg, [&] {
        QStringList args{"--literal-pathspecs", "add", "--"};
        for (auto item : files.selectedItems())
            args << item->data(Qt::UserRole).toString();
        if (args.size() > 3) {
            operation(&dlg, dir, "暂存选中文件", args);
            refresh();
        }
    });
    QObject::connect(&msg, &QLineEdit::textChanged, &dlg, [&] {
        submit->setEnabled(!expected.isEmpty() && !preview.toPlainText().isEmpty() &&
                           !msg.text().trimmed().isEmpty());
    });
    QObject::connect(&buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    QObject::connect(submit, &QPushButton::clicked, &dlg, [&] {
        if (execute(dir, {"write-tree"}).text() != expected) {
            refresh();
            QMessageBox::information(&dlg, "暂存内容已变化", "请核对更新后的差异再提交。");
            return;
        }
        if (!operation(&dlg, dir, "提交暂存内容", {"commit", "-m", msg.text().trimmed()}).code)
            dlg.accept();
    });
    dlg.exec();
}
