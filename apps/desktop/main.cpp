#include "activityicons.h"
#include "appearance.h"
#include "console.h"
#include "draft.h"
#include "editor.h"
#include "editortabs.h"
#include "gitui.h"
#include "review/ChangeTree.h"
#include "searchpanel.h"
#include "treeappearance.h"
#include <QtConcurrent>

namespace {
QString readText(const QByteArray &data) { return QString::fromUtf8(data).replace("\r\n", "\n"); }
QColor statusColor(char c) {
    return c == 'A'   ? QColor("#8fd0a1")
           : c == 'D' ? QColor("#f18c90")
           : c == 'M' ? QColor("#80baff")
                      : QColor("#e5e9ef");
}
struct Document {
    QString path;
    QByteArray disk;
    bool existed = true, deleted = false, bom = false, crlf = false;
};
class Window : public QMainWindow {
  public:
    explicit Window(const QString &root) {
        resize(1190, 790);
        setWindowTitle("Sample IDE");
        setAcceptDrops(false);
        auto bar = new QToolBar("活动栏", this);
        addToolBar(Qt::LeftToolBarArea, bar);
        bar->setToolButtonStyle(Qt::ToolButtonIconOnly);
        bar->setIconSize(QSize(23, 23));
        bar->setFloatable(false);
        bar->setFixedWidth(48);
        bar->setProperty("role","activity");
        bar->setMovable(false);
        auto fileMenu = menuBar()->addMenu("文件");
        auto editMenu = menuBar()->addMenu("编辑");
        auto reviewMenu = menuBar()->addMenu("审阅");
        auto gitMenu = menuBar()->addMenu("Git");
        auto runMenu = menuBar()->addMenu("运行");
        extensions = menuBar()->addMenu("扩展");
        rebuildExtensions();
        fileMenu->addAction("打开项目…", QKeySequence::Open, this, [this] {
            auto dir = QFileDialog::getExistingDirectory(this, "打开项目", ws->root);
            if (!dir.isEmpty() && canClose())
                openRoot(dir);
        });
        fileMenu->addAction("克隆仓库…", this, [this] {
            auto dir = gitui::clone(this);
            if (!dir.isEmpty() && canClose())
                openRoot(dir);
        });
        fileMenu->addSeparator();
        fileMenu->addAction("保存", QKeySequence::Save, this, [this] { save(active()); });
        fileMenu->addAction("关闭标签页",QKeySequence::Close,this,[this]{static_cast<EditorTabs*>(tabs)->closePage(tabs->currentWidget());});
        auto recent = reviewMenu->addAction("最近修改…", this, [this] { history(false); });
        auto bases = reviewMenu->addMenu("比较基线");
        bases->addAction("记录当前磁盘快照", this, [this] {
            ws->captureRequested = true;
            scan();
        });
        bases->addAction("使用最近的快照", this, [this] {
            ws->useSnapshot = true;
            scan();
        });
        bases->addAction("使用 Git HEAD", this, [this] {
            ws->useSnapshot = false;
            scan();
        });
        gitMenu->addAction("拉取当前分支", this, [this] {
            if (gitui::pull(this, ws->root))
                scan();
        });
        gitMenu->addAction("提交更改…", this, [this] {
            gitui::commit(this, ws->root);
            scan();
        });
        auto run = runMenu->addAction("运行…", this, [this] {
            if (canRun())
                console->run(ws->root);
        });
        auto stop = runMenu->addAction("停止", this, [this] { console->stop(); });
        runMenu->addAction("打开终端", this, [this] { console->terminal(ws->root); });
        runMenu->addAction("启动调试…", this, [this] {
            if (canRun())
                console->debug(ws->root, ws->root + "/" + docs.value(active()).path);
        });
        auto fonts = reviewMenu->addMenu("字号");
        auto changeFont = [this](int size) {
            QSettings().setValue("appearance/fontPoints", qBound(10, size, 32));
            appearance::applyUiFont();
            for (int i = 0; i < tabs->count(); ++i)
                static_cast<Editor *>(tabs->widget(i))->applyFont();
            for (auto view : console->findChildren<QPlainTextEdit *>())
                view->setFont(appearance::codeFont());
            tree->setIconSize(QSize(appearance::points() + 5, appearance::points() + 5));
            if(searchAction)searchAction->setShortcut(QKeySequence(QSettings().value("shortcuts/projectSearch","Ctrl+Shift+F").toString(),QKeySequence::PortableText));
            message(QString("字号：%1 pt").arg(appearance::points()));
        };
        fileMenu->addSeparator();
        auto prefs = fileMenu->addAction("设置…", QKeySequence::Preferences, this,
                                         [this, changeFont] { gitui::settings(this, ws->root, changeFont); });
        prefs->setMenuRole(QAction::PreferencesRole);

        auto larger = fonts->addAction("放大", this, [changeFont] { changeFont(appearance::points() + 1); });
        larger->setShortcuts({QKeySequence("Ctrl++"), QKeySequence("Ctrl+=")});
        fonts->addAction(
            "缩小", this, [changeFont] { changeFont(appearance::points() - 1); }, QKeySequence("Ctrl+-"));
        fonts->addAction(
            "恢复默认（15 pt）", this, [changeFont] { changeFont(appearance::defaultPoints); },
            QKeySequence("Ctrl+0"));
        fonts->addAction("设置字号…", this, [this, changeFont] {
            bool ok = false;
            auto n = QInputDialog::getInt(this, "字号", "界面和代码字号（pt）", appearance::points(), 10, 32,
                                          1, &ok);
            if (ok)
                changeFont(n);
        });
        auto h = new QSplitter;
        setCentralWidget(h);

        auto left = new QWidget;
        auto l = new QVBoxLayout(left);
        l->setContentsMargins(0, 0, 0, 0);
        tree = new ProjectTree;
        tree->setHeaderHidden(true);
        tree->setFrameShape(QFrame::NoFrame);
        tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        tree->setIndentation(18);
        tree->setIconSize(QSize(appearance::points() + 5, appearance::points() + 5));
        tree->setUniformRowHeights(true);
        l->addWidget(tree);

        searchPanel = new SearchPanel;
        auto searchDialog=new QDialog(this);searchDialog->setWindowTitle("在文件中查找");searchDialog->resize(780,550);
        auto searchLayout=new QVBoxLayout(searchDialog);searchLayout->setContentsMargins(6,6,6,6);searchLayout->addWidget(searchPanel);
        h->addWidget(left);
        searchPanel->scope = [this] {
            SearchScope s{ws->root,{},{}};
            for(const auto& path:snapshot.paths)if(!snapshot.isIgnored(path))s.files<<path;
            for (auto e : docs.keys())
                if (!snapshot.isIgnored(docs[e].path)&&e->code->isModified())
                    s.drafts.insert(docs[e].path, e->code->text());
            return s;
        };
        searchPanel->jump = [this,searchDialog](QString path, int line, int col, QString query) {
            open(path);
            auto e = active();
            if (!e || docs.value(e).path != path)
                return;
            e->code->setCursorPosition(line, 0);
            e->code->ensureLineVisible(line);
            auto text = e->code->text(line);
            if (text.mid(col, query.size()).compare(query, Qt::CaseInsensitive) == 0) {
                auto start = e->code->positionFromLineIndex(line, 0) + text.left(col).toUtf8().size();
                e->code->SendScintilla(QsciScintilla::SCI_SETSEL, start,
                                       start + text.mid(col, query.size()).toUtf8().size());
            }
            searchDialog->hide();e->code->setFocus();
        };
        auto files = bar->addAction(activityIcon(Activity::Files), "项目文件");
        auto search = editMenu->addAction("在文件中查找…");searchAction=search;
        search->setShortcut(QKeySequence(QSettings().value("shortcuts/projectSearch","Ctrl+Shift+F").toString(),QKeySequence::PortableText));

        files->setShortcut(QKeySequence("Ctrl+Shift+E"));
        connect(files,&QAction::triggered,this,[left]{left->setVisible(!left->isVisible());});
        connect(search,&QAction::triggered,this,[this,searchDialog]{
            QString path;
            auto selected=tree->currentItem();
            if(selected){
                path=selected->data(0,Qt::UserRole+1).toString();
                if(selected->data(0,Qt::UserRole).isValid())path=QFileInfo(path).path();
            }else if(active()&&docs.contains(active()))path=QFileInfo(docs[active()].path).path();
            if(path==".")path.clear();
            searchPanel->setFolder(path);searchDialog->show();searchDialog->raise();searchDialog->activateWindow();searchPanel->focusSearch();
        });
        recent->setIcon(activityIcon(Activity::History));
        bar->addAction(recent);
        run->setIcon(activityIcon(Activity::Run));
        bar->addAction(run);
        auto spacer = new QWidget;
        spacer->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
        bar->addWidget(spacer);
        prefs->setIcon(activityIcon(Activity::Settings));
        bar->addAction(prefs);
        auto v = new QSplitter(Qt::Vertical);
        h->addWidget(v);
        h->setStretchFactor(1, 1);
        h->setSizes({265, 925});
        auto pane = new QWidget;
        auto m = new QVBoxLayout(pane);
        m->setContentsMargins(0, 0, 0, 0);
        auto controls = new QHBoxLayout;
        mode = new QLabel;
        controls->addWidget(mode, 1);
        auto reviewAction=[&](QString title,auto callback){
            auto action=reviewMenu->addAction(title,this,callback);
            reviewActions<<action;
        };
        reviewAction("上一处改动",[this]{if(active())active()->navigate(-1);});
        reviewAction("下一处改动",[this]{if(active())active()->navigate(1);});
        reviewAction("展开原文",[this]{if(active())active()->toggleOriginal();});
        reviewAction("左右对比",[this]{if(active())active()->toggleSideBySide();});
        reviewAction("文件历史",[this]{history(true);});

        auto editorTabs=new EditorTabs;
        tabs=editorTabs;
        editorTabs->confirmClose=[this](QWidget* page){return confirm(static_cast<Editor*>(page));};
        editorTabs->isModified=[](QWidget* page){return static_cast<Editor*>(page)->code->isModified();};
        editorTabs->release=[this](QWidget* page){docs.remove(static_cast<Editor*>(page));refreshTreeColors();};
        tabs->setTabsClosable(true);
        tabs->setDocumentMode(true);
        tabs->setMovable(true);
        tabs->tabBar()->setDrawBase(false);
        auto context = new QWidget;
        context->setLayout(controls);
        controls->setContentsMargins(3, 0, 3, 0);
        controls->removeWidget(mode);
        statusBar()->setSizeGripEnabled(false);
        statusBar()->setContentsMargins(0,0,0,0);
        statusBar()->addPermanentWidget(mode);
        markdownActions=new QWidget(context);auto markdownRow=new QHBoxLayout(markdownActions);
        markdownRow->setContentsMargins(0,0,0,0);markdownRow->setSpacing(2);
        markdownModeGroup=new QButtonGroup(this);
        const QList<Activity> icons{Activity::Source,Activity::Preview,Activity::Split};
        const QStringList labels{"编辑","预览","对比"};
        for(int i=0;i<icons.size();++i){
            auto button=new QToolButton;button->setCheckable(true);button->setAutoRaise(true);
            button->setIcon(activityIcon(icons[i]));button->setIconSize(QSize(18,18));
            button->setToolTip(labels[i]);button->setAccessibleName(labels[i]);
            markdownModeGroup->addButton(button,i);markdownRow->addWidget(button);
        }
        controls->addWidget(markdownActions);markdownActions->hide();
        connect(markdownModeGroup,&QButtonGroup::idClicked,this,[this](int mode){if(active())active()->setMarkdownMode(mode);});
        tabs->setCornerWidget(context);
        m->addWidget(tabs);
        v->addWidget(pane);
        console = new Console;
        stop->setEnabled(false);
        auto syncStop = new QTimer(this);
        syncStop->setInterval(300);
        connect(syncStop, &QTimer::timeout, this, [this, stop] { stop->setEnabled(console->canStop()); });
        syncStop->start();
        v->addWidget(console);
        v->setStretchFactor(0, 4);
        v->setStretchFactor(1, 1);
        console->openLocation = [this](QString path, int line) {
            auto rel = QDir(ws->root).relativeFilePath(path);
            if (!rel.startsWith("../") && QFileInfo::exists(path)) {
                open(rel);
                if (active())
                    active()->code->setCursorPosition(line - 1, 0);
            }
        };
        connect(tabs, &QTabWidget::currentChanged, this, [this] { updateMode(); });
        connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](auto item, int) {
            auto path = item->data(0, Qt::UserRole).toString();
            if (!path.isEmpty())
                open(path);
        });

        connect(tree,&QTreeWidget::itemExpanded,this,[this](QTreeWidgetItem* item){
            auto path=item->data(0,Qt::UserRole+1).toString();
            if(snapshot.isIgnored(path)&&!item->data(0,Qt::UserRole).isValid())populateIgnored(item);
        });
        auto breakpoint = new QShortcut(QKeySequence(Qt::Key_F9), this);
        connect(breakpoint, &QShortcut::activated, this, [this] {
            auto e = active();
            if (!e || !docs.contains(e))
                return;
            int line, col;
            e->code->getCursorPosition(&line, &col);
            auto path = ws->root + "/" + docs[e].path;
            console->toggleBreakpoint(path, line + 1);
            e->code->markerDeleteAll(2);
            for (int n : console->breakpointLines(path))
                e->code->markerAdd(n - 1, 2);
        });
        auto find = editMenu->addAction("查找…");
        find->setShortcut(QKeySequence::Find);
        connect(find, &QAction::triggered, this, [this] {
            if (!active())
                return;
            active()->showFind();
        });
        auto jump = editMenu->addAction("跳到行…");
        jump->setShortcut(QKeySequence("Ctrl+L"));
        connect(jump, &QAction::triggered, this, [this] {
            if (!active())
                return;
            bool ok;
            auto row = QInputDialog::getInt(this, "跳到行", "行号", 1, 1, active()->code->lines(), 1, &ok);
            if (ok) {
                active()->code->setCursorPosition(row - 1, 0);
                active()->code->ensureLineVisible(row - 1);
            }
        });
        auto replace = editMenu->addAction("替换…");
        replace->setShortcut(QKeySequence("Ctrl+H"));
        connect(replace, &QAction::triggered, this, [this] {
            auto e = active();
            if (!e || e->code->isReadOnly())
                return;
            bool ok = false;
            auto needle =
                QInputDialog::getText(this, "替换", "查找", QLineEdit::Normal, e->code->selectedText(), &ok);
            if (!ok || needle.isEmpty())
                return;
            auto replacement = QInputDialog::getText(this, "替换", "替换为", QLineEdit::Normal, {}, &ok);
            if (ok && e->code->findFirst(needle, false, false, false, true))
                e->code->replace(replacement);
        });
        auto quick = editMenu->addAction("快速定位文件");
        quick->setShortcut(QKeySequence("Ctrl+P"));
        connect(quick, &QAction::triggered, this, [this] {
            QDialog picker(this);
            picker.setWindowTitle("快速打开文件");
            picker.resize(540, 400);
            QVBoxLayout layout(&picker);
            QLineEdit input;
            input.setPlaceholderText("输入文件名或路径");
            QListWidget list;
            layout.addWidget(&input);
            layout.addWidget(&list);
            auto fill = [&] {
                list.clear();
                for (auto &path : snapshot.paths)
                    if (path.contains(input.text(), Qt::CaseInsensitive)) {
                        list.addItem(path);
                        if (list.count() == 150)
                            break;
                    }
                list.setCurrentRow(0);
            };
            fill();
            connect(&input, &QLineEdit::textChanged, &picker, fill);
            connect(&input, &QLineEdit::returnPressed, &picker, &QDialog::accept);
            connect(&list, &QListWidget::itemActivated, &picker, &QDialog::accept);
            if (picker.exec() == QDialog::Accepted && list.currentItem())
                open(list.currentItem()->text());
        });
        auto next = editMenu->addAction("下一个匹配");
        next->setShortcut(QKeySequence::FindNext);
        connect(next, &QAction::triggered, this, [this] {
            if (active())
                active()->code->findNext();
        });
        auto changedOnDisk = [this](const QString &) {
            if (!wake.isActive())
                wake.start();
        };
        wake.setSingleShot(true);
        wake.setInterval(120);
        connect(&wake, &QTimer::timeout, this, [this] { scan(); });
        connect(&watcher, &QFileSystemWatcher::directoryChanged, this, changedOnDisk);
        connect(&watcher, &QFileSystemWatcher::fileChanged, this, changedOnDisk);
        connect(&poll, &QTimer::timeout, this, [this] { scan(); });
        poll.start(2000);
        openRoot(root);
    }
    QTreeWidget *tree;
    QTabWidget *tabs;
    void open(const QString &path) {
        for (auto e : docs.keys())
            if (docs[e].path == path) {
                tabs->setCurrentWidget(e);
                return;
            }
        auto abs = ws->root + "/" + path;
        QFileInfo info(abs);
        if (info.isSymLink() || info.size() > 16 * 1024 * 1024) {
            message("符号链接或超过 16 MiB 的文件仅支持在系统应用中查看");
            return;
        }
        bool deleted = !info.exists();
        QByteArray data;
        if (deleted) {
            bool ok = false;
            data = ws->original(snapshot.head, path, ok);
            if (!ok)
                return;
        } else {
            QFile f(abs);
            if (!f.open(QIODevice::ReadOnly)) {
                message(f.errorString());
                return;
            }
            data = f.readAll();
        }
        if (data.contains('\0')) {
            QImageReader reader(abs);
            auto size = reader.size();
            if (reader.canRead() && size.isValid() && qint64(size.width()) * size.height() < 40000000) {
                QDialog dlg(this);
                dlg.setWindowTitle(path);
                auto l = new QVBoxLayout(&dlg);
                auto image = new QLabel;
                image->setPixmap(QPixmap::fromImage(reader.read())
                                     .scaled(900, 650, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                l->addWidget(image);
                dlg.exec();
            } else
                message("二进制文件 · " + QString::number(data.size()) + " 字节");
            return;
        }
        QStringDecoder decoder(QStringDecoder::Utf8);
        QString decoded = decoder.decode(data);
        if (decoder.hasError()) {
            message("此文件不是 UTF-8 文本，已只读打开");
            deleted = true;
        }
        if (!deleted && !watcher.files().contains(abs))
            watcher.addPath(abs);
        auto e = new Editor;
        e->viewChanged=[this]{updateMode();};
        docs.insert(e,
                    {path, data, !deleted, deleted, data.startsWith("\xef\xbb\xbf"), data.contains("\r\n")});
        e->openLocal=[this](QString abs){auto rel=QDir(ws->root).relativeFilePath(abs);if(!rel.startsWith("../")&&QFileInfo(abs).isFile())open(rel);};
        e->load(ws->root+"/"+path, readText(data), deleted);
        tabs->setCurrentIndex(tabs->addTab(e, projectIcon(path,false), QFileInfo(path).fileName()));
        tabs->setTabToolTip(tabs->indexOf(e), path);
        connect(e->code, &QsciScintilla::modificationChanged, this, [this, e](bool dirty) {
            if (docs.contains(e)) {
                tabs->setTabText(tabs->indexOf(e), QFileInfo(docs[e].path).fileName() + (dirty ? " •" : ""));
                refreshTreeColors();updateMode();
            }
        });
        auto backup = draftFile(ws->root, path);
        auto timer = new QTimer(e);
        timer->setSingleShot(true);
        timer->setInterval(900);
        connect(e->code, &QsciScintilla::textChanged, timer, [timer] { timer->start(); });
        connect(timer, &QTimer::timeout, e, [this, e, backup] {
            if (docs.contains(e) && e->code->isModified() &&
                !storeDraft(backup, {docs[e].disk, e->code->text()}))
                message("草稿恢复副本写入失败");
        });
        if (auto draft = restoreDraft(backup); draft && !deleted) {
            auto reply = QMessageBox::question(this, "恢复编辑", "恢复上次未保存的草稿？",
                                               QMessageBox::Yes | QMessageBox::No);
            if (reply == QMessageBox::Yes) {
                docs[e].disk = draft->base;
                e->code->setText(draft->text);
                e->code->setModified(true);
            } else
                QFile::remove(backup);
        }
        baseline(e);
    }

  protected:
    void closeEvent(QCloseEvent *event) override {
        if (!canClose()) {
            event->ignore();
            return;
        }
        console->stopAll();
        event->accept();
    }

  private:
    Editor *active() const { return static_cast<Editor *>(tabs->currentWidget()); }
    void message(QString s) { statusBar()->showMessage(s, 6000); }
    void updateMode() {
        if (!ws)
            return;
        auto e = active();
        markdownActions->setVisible(e&&e->isMarkdown());
        if(e&&e->isMarkdown())markdownModeGroup->button(e->markdownMode())->setChecked(true);
        for(auto action:reviewActions){
            bool usable=e&&e->hasChanges();
            if(action->text()=="文件历史")usable=e&&docs.contains(e);
            else if(action->text()=="展开原文")usable=e&&e->hasOriginalChanges();
            action->setVisible(usable);
        }
        if (e && !docs.contains(e)) {
            mode->setText("  最近修改 · 只读");
            return;
        }
        QString base = snapshot.head.startsWith("snapshot:") ? "手动快照"
                       : snapshot.head.isEmpty()             ? "本地工作区"
                                                             : "Git HEAD · " + snapshot.head.left(8);
        mode->setText("  " + base + (e ? "   /   " + docs[e].path : ""));
    }
    void openRoot(const QString &root) {
        searchPanel->reset();
        welcomePending = true;
        console->stopAll();
        while (tabs->count()) {
            auto w = tabs->widget(0);
            tabs->removeTab(0);
            w->deleteLater();
        }
        docs.clear();
        snapshot = {};pendingSavedColors.clear();
        tree->clear();
        if (!watcher.directories().isEmpty())
            watcher.removePaths(watcher.directories());
        if (!watcher.files().isEmpty())
            watcher.removePaths(watcher.files());
        watcher.addPath(root);
        ws = std::make_shared<Workspace>(root);
        QSettings().setValue("workspace", ws->root);
        setWindowTitle(QFileInfo(root).fileName() + " — Sample IDE");
        updateMode();
        scan();
    }
    void scan() {
        if (scanning)
            return;
        scanning = true;
        auto owner = ws;
        auto watch = new QFutureWatcher<Snapshot>(this);
        connect(watch, &QFutureWatcherBase::finished, this, [this, watch, owner] {
            scanning = false;
            auto next = watch->result();
            watch->deleteLater();
            if (owner != ws) {
                scan();
                return;
            }
            bool changed = next.paths != snapshot.paths || next.changes != snapshot.changes || next.ignored!=snapshot.ignored;
            auto oldHead = snapshot.head;
            auto previousRevisions = std::move(snapshot.revisions);
            snapshot = std::move(next);
            for(auto it=pendingSavedColors.begin();it!=pendingSavedColors.end();)
                if(snapshot.revisions.value(it.key())==it.value())it=pendingSavedColors.erase(it);else ++it;
            if (changed || tree->topLevelItemCount()==0)
                drawTree();
            if (!snapshot.error.isEmpty())
                message(snapshot.error);
            for (auto e : docs.keys()) {
                auto &d = docs[e];
                if (previousRevisions.value(d.path) == snapshot.revisions.value(d.path) &&
                    oldHead == snapshot.head)
                    continue;
                auto abs = ws->root + "/" + d.path;
                QFile f(abs);
                bool exists = f.exists();
                if (!exists) {
                    if (!d.deleted) {
                        d.deleted = true;
                        if (!e->code->isModified())
                            e->code->setReadOnly(true);
                        message(d.path + " 已从磁盘删除");
                    }
                    continue;
                }
                if (!f.open(QIODevice::ReadOnly) || f.size() > 16 * 1024 * 1024)
                    continue;
                auto bytes = f.readAll();
                if (bytes != d.disk || d.deleted) {
                    if (e->code->isModified()) {
                        message(d.path + " 外部已修改，保存时可比较");
                        continue;
                    }
                    int line, col;
                    e->code->getCursorPosition(&line, &col);
                    int first = e->code->firstVisibleLine();
                    d.disk = bytes;
                    d.existed = true;
                    d.deleted = false;
                    d.bom = bytes.startsWith("\xef\xbb\xbf");
                    d.crlf = bytes.contains("\r\n");
                    e->load(ws->root+"/"+d.path, readText(bytes), false);
                    e->code->setCursorPosition(qMin(line, e->code->lines() - 1), col);
                    e->code->setFirstVisibleLine(first);
                    baseline(e);
                } else if (oldHead != snapshot.head)
                    baseline(e);
            }
            refreshTreeColors();updateMode();
            if (welcomePending && !snapshot.paths.isEmpty()) {
                welcomePending = false;
                for (QString preferred : {"README.md", "DESIGN.md"})
                    if (snapshot.paths.contains(preferred)) {
                        open(preferred);
                        break;
                    }
            }
        });
        watch->setFuture(QtConcurrent::run([owner] { return owner->scan(); }));
    }
    void baseline(Editor *e) {
        auto d = docs.value(e);
        if (d.deleted || snapshot.head.isEmpty()) {
            e->clearBaseline();
            return;
        }
        auto owner = ws;
        auto head = snapshot.head;
        if (snapshot.changes.value(d.path) == 'A') {
            e->setBaseline({});
            return;
        }
        auto w = new QFutureWatcher<std::optional<QByteArray>>(e);
        connect(w, &QFutureWatcherBase::finished, e, [this, w, e, head, owner] {
            auto data = w->result();
            w->deleteLater();
            if (ws == owner && head == snapshot.head) {
                if (data)
                    e->setBaseline(readText(*data));
                else {
                    e->clearBaseline();
                    message("无法读取该基线版本");
                }
            }
        });
        w->setFuture(QtConcurrent::run([owner, head, d] {
            bool ok;
            auto bytes = owner->original(head, d.path, ok);
            return ok ? std::optional(bytes) : std::nullopt;
        }));
    }
    void populateIgnored(QTreeWidgetItem* item){
        if(item->data(0,Qt::UserRole+3).toBool())return;
        item->setData(0,Qt::UserRole+3,true);
        auto path=item->data(0,Qt::UserRole+1).toString();
        auto owner=ws;auto generation=treeGeneration;
        auto watcher=new QFutureWatcher<QFileInfoList>(this);
        connect(watcher,&QFutureWatcherBase::finished,this,[this,watcher,path,owner,generation]{
            auto children=watcher->result();watcher->deleteLater();
            if(owner!=ws||generation!=treeGeneration)return;
            QTreeWidgetItem* target=nullptr;
            for(QTreeWidgetItemIterator it(tree);*it;++it)
                if((*it)->data(0,Qt::UserRole+1).toString()==path){target=*it;break;}
            if(!target)return;
            for(const auto& child:children){
                auto relative=path+"/"+child.fileName();
                bool directory=child.isDir()&&!child.isSymLink();
                auto node=new ProjectTreeItem(target,{child.fileName()});
                node->setIcon(0,projectIcon(child.fileName(),directory));
                node->setData(0,Qt::UserRole+1,relative);
                node->setForeground(0,QColor(theme::gitIgnored));
                node->setToolTip(0,"Git 已忽略 · "+relative);
                if(directory)node->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
                else node->setData(0,Qt::UserRole,relative);
            }
            target->sortChildren(0,Qt::AscendingOrder);
            if(children.isEmpty())target->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicatorWhenChildless);
        });
        watcher->setFuture(QtConcurrent::run([owner,path]{
            auto abs=QDir(owner->root).filePath(path);
            if(QFileInfo(abs).isSymLink())return QFileInfoList{};
            return QDir(abs).entryInfoList(QDir::AllEntries|QDir::NoDotAndDotDot|QDir::Hidden,QDir::DirsFirst|QDir::Name);
        }));
    }
    void drawTree() {
        ++treeGeneration;
        QSet<QString> expanded;
        QString selected;
        bool initial = !tree->topLevelItemCount();
        for (QTreeWidgetItemIterator it(tree); *it; ++it) {
            auto key = (*it)->data(0, Qt::UserRole + 1).toString();
            if ((*it)->isExpanded())
                expanded.insert(key);
            if ((*it)->isSelected())
                selected = key;
        }
        bool rootSelected=tree->currentItem() && tree->currentItem()==tree->topLevelItem(0);
        tree->setUpdatesEnabled(false);
        tree->clear();
        auto name=QFileInfo(ws->root).fileName();
        if(name.isEmpty())name=QDir::toNativeSeparators(ws->root);
        auto project=new ProjectTreeItem(tree,{name});
        project->setData(0,Qt::UserRole+1,QString{});
        project->setIcon(0,projectIcon(name,true));
        project->setToolTip(0,QDir::toNativeSeparators(ws->root));
        auto font=project->font(0);font.setWeight(QFont::DemiBold);project->setFont(0,font);
        project->setForeground(0,statusColor(snapshot.changes.isEmpty()?' ':'M'));
        project->setExpanded(initial||expanded.contains(QString{}));
        if(rootSelected)tree->setCurrentItem(project);
        QHash<QString, QTreeWidgetItem *> dirs;
        ide::review::ChangeTree states;
        using ide::review::Change;
        for (auto &p : snapshot.paths) {
            char c = snapshot.changes.value(p, ' ');
            if(!snapshot.isIgnored(p))states.setFile(p.toStdString(), c == 'A'   ? Change::added
                                            : c == 'D' ? Change::removed
                                            : c == ' ' ? Change::unchanged
                                                       : Change::modified);
            auto parts = p.split('/');
            QString key;
            QTreeWidgetItem* parent = project;
            for (int i = 0; i < parts.size(); ++i) {
                key += (key.isEmpty() ? "" : "/") + parts[i];
                bool file = i == parts.size() - 1 && !snapshot.directories.contains(key);
                auto item = dirs.value(key);
                if (!item) {
                    item = new ProjectTreeItem(parent, {parts[i]});
                    item->setIcon(0, projectIcon(parts[i], !file));
                    item->setData(0, Qt::UserRole + 1, key);
                    if (file) {
                        item->setData(0, Qt::UserRole, p);
                        item->setForeground(0, statusColor(c == 'A' || c == 'D' || c == ' ' ? c : 'M'));
                    } else {
                        dirs.insert(key, item);
                        if(snapshot.isIgnored(key))item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
                        item->setExpanded(expanded.contains(key) || (initial && i == 0 && !snapshot.isIgnored(key)));
                    }
                    if (key == selected)
                        tree->setCurrentItem(item);
                }
                parent = item;
            }
        }
        for (auto it = dirs.begin(); it != dirs.end(); ++it) {
            auto s = states.directoryStatus(it.key().toStdString());
            it.value()->setForeground(0, statusColor(s == Change::added      ? 'A'
                                                     : s == Change::removed  ? 'D'
                                                     : s == Change::modified ? 'M'
                                                                             : ' '));
        }
        tree->sortItems(0, Qt::AscendingOrder);
        refreshTreeColors();
        tree->setUpdatesEnabled(true);
    }
    void refreshTreeColors(){
        QSet<QString> dirty;
        for(auto e:docs.keys())if(e->code->isModified())dirty.insert(docs[e].path);
        for(auto it=pendingSavedColors.cbegin();it!=pendingSavedColors.cend();++it)dirty.insert(it.key());
        auto status=[&](const QString& path){
            char c=snapshot.changes.value(path,' ');
            return dirty.contains(path)&&c!='A'&&c!='D'?'M':c;
        };
        using ide::review::Change;
        ide::review::ChangeTree states;
        for(const auto& path:snapshot.paths){
            if(snapshot.isIgnored(path))continue;
            auto c=status(path);
            states.setFile(path.toStdString(),c=='A'?Change::added:c=='D'?Change::removed:c==' '?Change::unchanged:Change::modified);
        }
        for(QTreeWidgetItemIterator it(tree);*it;++it){
            auto item=*it;auto path=item->data(0,Qt::UserRole+1).toString();
            if(snapshot.isIgnored(path)){
                item->setForeground(0,QColor(theme::gitIgnored));
                item->setToolTip(0,"Git 已忽略 · "+path);continue;
            }
            char c=' ';
            if(item->data(0,Qt::UserRole).isValid())c=status(path);
            else{
                auto change=states.directoryStatus(path.toStdString());
                c=change==Change::unchanged?' ':path.isEmpty()?'M':change==Change::added?'A':change==Change::removed?'D':'M';
            }
            item->setForeground(0,statusColor(c));
        }
    }
    bool save(Editor *e) {
        if (!e || !docs.contains(e) || !e->code->isModified())
            return true;
        auto &d = docs[e];
        QString path = ws->root + "/" + d.path;
        QFile f(path);
        auto exists = f.exists();
        QByteArray current;
        if (exists) {
            if (!f.open(QIODevice::ReadOnly)) {
                message(f.errorString());
                return false;
            }
            current = f.readAll();
            f.close();
        }
        if (exists != d.existed || current != d.disk) {
            QMessageBox box(QMessageBox::Warning, "磁盘版本已变化", "外部程序修改了 " + d.path,
                            QMessageBox::Cancel, this);
            box.setDetailedText("当前磁盘内容：\n" + readText(current));
            auto copy = box.addButton("另存草稿", QMessageBox::ActionRole);
            auto over = box.addButton("覆盖此版本", QMessageBox::DestructiveRole);
            box.exec();
            if (box.clickedButton() == copy) {
                path = QFileDialog::getSaveFileName(this, "另存草稿", path + ".copy");
                if (path.isEmpty())
                    return false;
            } else if (box.clickedButton() != over)
                return false;
            else {
                QFile verify(path);
                if (verify.exists() != exists ||
                    (exists && (!verify.open(QIODevice::ReadOnly) || verify.readAll() != current))) {
                    message("磁盘再次变化，请重新保存");
                    return false;
                }
            }
        }
        auto text = e->code->text();
        if (d.crlf)
            text.replace("\n", "\r\n");
        auto bytes = text.toUtf8();
        if (d.bom)
            bytes.prepend("\xef\xbb\xbf");
        QSaveFile dest(path);
        if (!dest.open(QIODevice::WriteOnly) || dest.write(bytes) != bytes.size() || !dest.commit()) {
            QMessageBox::warning(this, "保存失败", dest.errorString());
            return false;
        }
        if (path == ws->root + "/" + d.path) {
            d.disk = bytes;
            d.deleted = false;
            d.existed = true;
            if(snapshot.isIgnored(d.path))pendingSavedColors.remove(d.path);
            else if(bytes.size()<=1024*1024)pendingSavedColors[d.path]=QCryptographicHash::hash(bytes,QCryptographicHash::Sha256);
            else{QFileInfo info(path);pendingSavedColors[d.path]=QByteArray::number(info.lastModified().toMSecsSinceEpoch())+":"+QByteArray::number(info.size());}
            e->code->setModified(false);refreshTreeColors();
            QFile::remove(draftFile(ws->root, d.path));
        } else {
            message("草稿副本已保存");
            return false;
        }
        message("已保存 " + d.path);
        scan();
        return true;
    }
    bool confirm(Editor *e) {
        if (!e || !e->code->isModified())
            return true;
        auto r = QMessageBox::question(this, "未保存的更改", "保存 " + docs.value(e).path + "？",
                                       QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
        if (r == QMessageBox::Discard) {
            QFile::remove(draftFile(ws->root, docs[e].path));
            return true;
        }
        return r == QMessageBox::Save && save(e);
    }
    bool canClose() {
        for (auto e : docs.keys())
            if (!confirm(e))
                return false;
        return true;
    }
    bool canRun() {
        for (auto e : docs.keys())
            if (e->code->isModified()) {
                auto r = QMessageBox::question(this, "运行项目", "保存草稿并运行？选择 No 使用磁盘版本。",
                                               QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);
                if (r == QMessageBox::Cancel)
                    return false;
                if (r == QMessageBox::Yes && !save(e))
                    return false;
            }
        return true;
    }
    void history(bool file) {
        auto path = file ? docs.value(active()).path : QString();
        QDialog dlg(this);
        dlg.setWindowTitle("最近修改 · 72 小时");
        dlg.resize(690, 430);
        auto l = new QVBoxLayout(&dlg);
        auto scope = new QCheckBox("只看 " + path);
        scope->setChecked(!path.isEmpty());
        scope->setVisible(!path.isEmpty());
        l->addWidget(scope);
        auto list = new QListWidget;
        l->addWidget(list);
        auto more = new QPushButton("加载更早记录");
        l->addWidget(more);
        auto owner = ws;
        int generation = 0;
        qint64 cursor = 0;
        auto fill = [&](bool reset) {
            if (reset) {
                list->clear();
                cursor = std::numeric_limits<qint64>::max();
                ++generation;
            }
            more->setEnabled(false);
            auto request = generation;
            auto w = new QFutureWatcher<QList<Record>>(&dlg);
            connect(w, &QFutureWatcherBase::finished, &dlg, [&, w, request] {
                auto rows = w->result();
                w->deleteLater();
                if (request != generation)
                    return;
                for (const auto &r : rows) {
                    auto item =
                        new QListWidgetItem(QDateTime::fromSecsSinceEpoch(r.time).toString("MM-dd HH:mm:ss") +
                                                "    " + r.kind + "    " + r.path,
                                            list);
                    item->setData(Qt::UserRole, r.id);
                    item->setData(Qt::UserRole + 1, r.path);
                    cursor = r.id;
                }
                if (!list->count()) {
                    auto item = new QListWidgetItem("暂无记录 · 工作区打开后的文件变化会显示在这里", list);
                    item->setFlags(Qt::NoItemFlags);
                }
                more->setVisible(rows.size() == 200);
                more->setEnabled(true);
            });
            auto query = scope->isChecked() ? path : QString{};
            w->setFuture(QtConcurrent::run([owner, query, cursor] { return owner->history(query, cursor); }));
        };
        fill(true);
        connect(more, &QPushButton::clicked, &dlg, [&] { fill(false); });
        connect(scope, &QCheckBox::toggled, &dlg, [&] { fill(true); });
        auto viewRecord = [&](QListWidgetItem *item) {
            if (!item || !item->data(Qt::UserRole).isValid() || !list->isEnabled())
                return;
            list->setEnabled(false);
            auto w = new QFutureWatcher<HistoryVersion>(&dlg);
            auto path = item->data(Qt::UserRole + 1).toString();
            auto id = item->data(Qt::UserRole).toLongLong();
            connect(w, &QFutureWatcherBase::finished, &dlg, [&, w, path] {
                auto r = w->result();
                w->deleteLater();
                list->setEnabled(true);
                if (!r.available) {
                    QMessageBox::information(&dlg, "历史预览", "此版本已过期或没有可预览的正文");
                    return;
                }
                auto e = new Editor;
        e->viewChanged=[this]{updateMode();};
                e->load(ws->root+"/"+path, readText(r.after), true);
                e->setBaseline(readText(r.before));
                tabs->setCurrentIndex(tabs->addTab(e, projectIcon(path,false), "历史 · " + QFileInfo(path).fileName()));
                dlg.accept();
            });
            w->setFuture(QtConcurrent::run([owner, id] { return owner->record(id); }));
        };
        connect(list, &QListWidget::itemClicked, &dlg, viewRecord);
        connect(list, &QListWidget::itemActivated, &dlg, viewRecord);
        dlg.exec();
    }
    void rebuildExtensions() {
        extensions->clear();
        extensions->addAction("加载扩展目录…", this, [this] {
            auto dir = QFileDialog::getExistingDirectory(this, "选择受信任的命令插件或语言包");
            if (dir.isEmpty())
                return;
            QString type = QFile::exists(dir + "/language.json") ? "languages" : "plugins";
            if (type == "plugins" && !QFile::exists(dir + "/plugin.json")) {
                message("没有找到扩展清单");
                return;
            }
            auto list = QSettings().value(type).toStringList();
            if (!list.contains(dir))
                list << dir;
            QSettings().setValue(type, list);
            rebuildExtensions();
            for (auto e : docs.keys())
                e->refreshLanguages();
        });
        extensions->addAction("刷新扩展", this, [this] {
            rebuildExtensions();
            for (auto e : docs.keys())
                e->refreshLanguages();
        });
        for (auto dir : QSettings().value("plugins").toStringList()) {
            QFile f(dir + "/plugin.json");
            if (!f.open(QIODevice::ReadOnly))
                continue;
            auto o = QJsonDocument::fromJson(f.readAll()).object();
            if (o["apiVersion"].toInt() != 1)
                continue;
            for (auto v : o["commands"].toArray()) {
                auto cmd = v.toObject();
                extensions->addAction(cmd["title"].toString(), this, [this, dir, o, cmd] {
                    auto p = new QProcess(this);
                    p->setWorkingDirectory(dir);
                    auto data =
                        QJsonDocument(
                            QJsonObject{{"command", cmd["id"]},
                                        {"selection", active() ? active()->code->selectedText() : QString()}})
                            .toJson(QJsonDocument::Compact) +
                        "\n";
                    connect(p, &QProcess::started, p, [p, data] {
                        p->write(data);
                        p->closeWriteChannel();
                    });
                    connect(p, &QProcess::finished, this, [this, p](int exit, QProcess::ExitStatus) {
                        message(exit ? QString::fromUtf8(p->readAllStandardError())
                                     : QJsonDocument::fromJson(p->readAllStandardOutput())
                                           .object()["message"]
                                           .toString());
                        p->deleteLater();
                    });
                    connect(p, &QProcess::errorOccurred, this,
                            [this, p](auto) { message(p->errorString()); });
                    p->start(o["runtime"].toString(), {o["entry"].toString()});
                    QTimer::singleShot(10000, p, [p] {
                        if (p->state() != QProcess::NotRunning)
                            p->kill();
                    });
                });
            }
        }
    }
    QFileSystemWatcher watcher;
    QTimer wake, poll;
    bool scanning = false, welcomePending = true;
    quint64 treeGeneration=0;
    Snapshot snapshot;
    QHash<QString,QByteArray> pendingSavedColors;
    std::shared_ptr<Workspace> ws;
    QHash<Editor *, Document> docs;
    QLabel *mode;
    QAction* searchAction=nullptr;
    SearchPanel *searchPanel;
    Console *console;
    QMenu *extensions;
    QWidget* markdownActions;
    QButtonGroup* markdownModeGroup;
    QList<QAction*> reviewActions;
    QString lastFind;
};
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("SampleIDE");
    QCoreApplication::setApplicationName("Sample IDE");
    gitui::applyStyle(app);
    appearance::applyUiFont();
    QString root = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QSettings().value("workspace").toString();
    if (root.isEmpty() || !QFileInfo(root).isDir())
        root = QFileDialog::getExistingDirectory(nullptr, "选择项目文件夹");
    if (root.isEmpty())
        return 0;
    Window w(root);
    w.show();
    if (argc > 2 && QString::fromLocal8Bit(argv[2]) == "--smoke-test") {
        QTimer::singleShot(1400, &w, [&] {
            if (!w.tree->topLevelItemCount()) {
                app.exit(2);
                return;
            }
            w.open("DESIGN.md");
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="search"){
                for(auto action:w.findChildren<QAction*>())if(action->text()=="在文件中查找…"){action->trigger();break;}
                if(argc>3)QApplication::activeWindow()->grab().save(QString::fromLocal8Bit(argv[3]));
            }
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="window")w.grab().save(QString::fromLocal8Bit(argv[3]));
            if (argc > 3 && argc <= 4) w.tabs->grab().save(QString::fromLocal8Bit(argv[3]));
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="oldcode"){
                w.open("README.md");
                auto editor=static_cast<Editor*>(w.tabs->currentWidget());editor->setMarkdownMode(0);
                QTimer::singleShot(1100,&app,[&,editor]{
                    if(!editor->hasOriginalChanges()){app.exit(6);return;}
                    editor->navigate(1);editor->toggleOriginal();
                    editor->navigate(1);editor->toggleOriginal();
                    w.grab().save(QString::fromLocal8Bit(argv[3]));
                    for(auto popup:editor->findChildren<QFrame*>())if(popup->objectName()=="changeReview"&&popup->isVisible())popup->grab().save(QString::fromLocal8Bit(argv[3])+".popup.png");
                    app.exit(0);
                });return;
            }
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="editcolors"){
                w.open("src/review/ChangeTree.h");
                auto editor=static_cast<Editor*>(w.tabs->currentWidget());
                editor->code->insert("// colour check");
                for(QTreeWidgetItemIterator it(w.tree);*it;++it){
                    auto path=(*it)->data(0,Qt::UserRole+1).toString();
                    if(QStringList{"","src","src/review","src/review/ChangeTree.h"}.contains(path)&&(*it)->foreground(0).color()!=statusColor('M')){app.exit(4);return;}
                }
                if(argc>3)w.grab().save(QString::fromLocal8Bit(argv[3]));
                editor->code->undo();
                for(QTreeWidgetItemIterator it(w.tree);*it;++it)
                    if((*it)->data(0,Qt::UserRole).toString()=="src/review/ChangeTree.h"&&(*it)->foreground(0).color()!=statusColor(' ')){app.exit(5);return;}
                app.exit(0);return;
            }
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="tabmenu"){
                auto menu=static_cast<EditorTabs*>(w.tabs)->closeMenu(w.tabs->currentIndex(),&w);
                menu->popup(w.tabs->tabBar()->mapToGlobal(w.tabs->tabBar()->tabRect(w.tabs->currentIndex()).bottomLeft()));
                QTimer::singleShot(150,&app,[&,menu]{menu->grab().save(QString::fromLocal8Bit(argv[3]));app.exit(0);});
                return;
            }
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="tooltip"){
                auto target=w.tree->findChild<QToolButton*>("expandAll");
                QToolTip::showText(target->mapToGlobal(QPoint(0,target->height()+4)),target->toolTip(),target);
                QTimer::singleShot(150,&app,[&]{
                    for(auto widget:QApplication::topLevelWidgets())if(widget->inherits("QTipLabel"))widget->grab().save(QString::fromLocal8Bit(argv[3]));
                    app.exit(0);
                });
                return;
            }
            app.exit(
                w.tabs->currentWidget() && w.tabs->tabToolTip(w.tabs->currentIndex()) == "DESIGN.md" ? 0 : 3);
        });
    }
    return app.exec();
}
