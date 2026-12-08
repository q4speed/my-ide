#include "editor.h"
#include "markdownpreview.h"
#include "appearance.h"
#include "editorcommands.h"
#include <Qsci/qscilexerbash.h>
#include <Qsci/qscilexercpp.h>
#include <Qsci/qscilexercss.h>
#include <Qsci/qscilexercustom.h>
#include <Qsci/qscilexerhtml.h>
#include <Qsci/qscilexerjava.h>
#include <Qsci/qscilexerjavascript.h>
#include <Qsci/qscilexerjson.h>
#include <Qsci/qscilexermarkdown.h>
#include <Qsci/qscilexerpython.h>
#include <Qsci/qscilexersql.h>
#include <Qsci/qscilexerxml.h>
#include <Qsci/qscilexeryaml.h>
#include <Qsci/qscistyle.h>
#include <QtConcurrent>

namespace {
struct Rule {
    QString scope;
    QRegularExpression start, end;
    QList<Rule> children;
};
QList<Rule> parseRules(QJsonArray list) {
    QList<Rule> rules;
    for (auto v : list) {
        auto o = v.toObject();
        Rule r{o["name"].toString(),
               QRegularExpression(o.contains("match") ? o["match"].toString() : o["begin"].toString()),
               QRegularExpression(o["end"].toString()),
               {}};
        if (!r.start.pattern().isEmpty() && r.start.isValid() && r.end.isValid()) {
            r.children = parseRules(o["patterns"].toArray());
            rules << r;
        }
    }
    return rules;
}
class GrammarLexer final : public QsciLexerCustom {
    QList<Rule> rules;

  public:
    GrammarLexer(QJsonArray patterns, QObject *parent)
        : QsciLexerCustom(parent), rules(parseRules(patterns)) {}
    const char *language() const override { return "Language pack"; }
    QString description(int style) const override {
        return QStringList{"text", "keyword", "string", "comment", "number", "escape"}.value(style);
    }
    void styleText(int, int end) override {
        if (!editor())
            return;
        auto data = editor()->bytes(0, end);
        if (data.endsWith('\0'))
            data.chop(1);
        QString text = QString::fromUtf8(data);
        auto style = [](QString s) {
            return s.startsWith("keyword")   ? 1
                   : s.startsWith("string")  ? 2
                   : s.startsWith("comment") ? 3
                   : s.contains("escape")    ? 5
                   : s.contains("numeric")   ? 4
                                             : 0;
        };
        QList<const Rule *> stack;
        startStyling(0);
        qsizetype pos = 0;
        while (pos < text.size()) {
            const Rule *active = stack.isEmpty() ? nullptr : stack.last();
            const auto &candidates = active ? active->children : rules;
            qsizetype at = text.size(), len = 0;
            const Rule *next = nullptr;
            bool closing = false;
            auto consider = [&](const QRegularExpression &re, const Rule *r, bool close) {
                auto m = re.match(text, pos);
                if (m.hasMatch() && m.capturedLength() > 0 && m.capturedStart() < at) {
                    at = m.capturedStart();
                    len = m.capturedLength();
                    next = r;
                    closing = close;
                }
            };
            if (active)
                consider(active->end, active, true);
            for (auto &r : candidates)
                consider(r.start, &r, false);
            if (at > pos)
                setStyling(text.mid(pos, at - pos).toUtf8().size(), active ? style(active->scope) : 0);
            if (!next)
                break;
            setStyling(text.mid(at, len).toUtf8().size(), style(next->scope));
            if (closing)
                stack.removeLast();
            else if (!next->end.pattern().isEmpty())
                stack << next;
            pos = at + len;
        }
    }
};
QJsonObject readJson(QString file) {
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}
} // namespace

Editor::Editor() {
    auto outer=new QVBoxLayout(this);outer->setContentsMargins(0,0,0,0);outer->setSpacing(0);
    markdownSplit=new QSplitter;outer->addWidget(markdownSplit,1);
    sourcePane=new QWidget;sourcePane->setObjectName("markdownSource");markdownSplit->addWidget(sourcePane);
    auto preview=new MarkdownPreview;markdownPreview=preview;markdownSplit->addWidget(preview);
    markdownSplit->setStretchFactor(0,1);markdownSplit->setStretchFactor(1,1);preview->hide();
    preview->openLocal=[this](QString path){if(openLocal)openLocal(path);};
    auto layout = new QVBoxLayout(sourcePane);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    findBar = new QWidget;
    auto row = new QHBoxLayout(findBar);
    row->setContentsMargins(4, 2, 6, 2);
    row->addStretch();
    findInput = new QLineEdit;
    findInput->setPlaceholderText("在当前文件中查找");
    findInput->setClearButtonEnabled(true);
    row->addWidget(findInput);
    auto feedback = new QLabel;
    row->addWidget(feedback);
    auto find = [this, feedback](bool forward) {
        auto text = findInput->text();
        feedback->setText(
            !text.isEmpty() && !code->findFirst(text, false, false, false, true, forward) ? "未找到" : "");
    };
    connect(findInput, &QLineEdit::returnPressed, this, [find] { find(true); });
    for (auto label : {QString("上一处"), QString("下一处"), QString("关闭")}) {
        auto b = new QToolButton;
        b->setText(label);
        row->addWidget(b);
        connect(b, &QToolButton::clicked, this, [this, find, label] {
            if (label == "关闭") {
                findBar->hide();
                code->setFocus();
            } else
                find(label == "下一处");
        });
    }
    auto escape = new QShortcut(QKeySequence(Qt::Key_Escape), findBar);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, this, [this] {
        findBar->hide();
        code->setFocus();
    });
    layout->addWidget(findBar);
    findBar->hide();
    reviewPopup=new QFrame(this,Qt::Popup);
    reviewPopup->setObjectName("changeReview");reviewPopup->setProperty("role","changeReview");
    reviewPopup->installEventFilter(this);
    auto popupLayout=new QVBoxLayout(reviewPopup);popupLayout->setContentsMargins(1,1,1,1);popupLayout->setSpacing(0);
    auto header=new QHBoxLayout;header->setContentsMargins(10,4,6,4);
    reviewTitle=new QLabel;header->addWidget(reviewTitle,1);
    auto close=new QToolButton;close->setText("×");close->setToolTip("关闭改动预览（Esc）");close->setAccessibleName(close->toolTip());
    header->addWidget(close);popupLayout->addLayout(header);
    connect(close,&QToolButton::clicked,reviewPopup,&QWidget::hide);
    auto dismiss=new QShortcut(QKeySequence(Qt::Key_Escape),reviewPopup);dismiss->setContext(Qt::WidgetWithChildrenShortcut);
    connect(dismiss,&QShortcut::activated,reviewPopup,&QWidget::hide);
    originalView=new QsciScintilla(reviewPopup);originalView->setObjectName("originalContent");
    originalView->setUtf8(true);originalView->setReadOnly(true);originalView->setFrameShape(QFrame::NoFrame);
    originalView->setMarginWidth(0,0);originalView->setMarginWidth(1,0);originalView->setMarginWidth(2,0);
    originalView->setScrollWidth(1);originalView->setScrollWidthTracking(true);
    popupLayout->addWidget(originalView);
    reviewPopup->hide();
    auto split = new QSplitter;
    layout->addWidget(split);
    leftCode = new QsciScintilla;
    leftCode->setFrameShape(QFrame::NoFrame);
    leftCode->setObjectName("originalDocument");
    leftCode->setReadOnly(true);
    leftCode->setPaper(QColor("#232a30"));
    leftCode->setColor(QColor("#aab5c1"));
    leftCode->setUtf8(true);
    split->addWidget(leftCode);
    leftCode->hide();
    auto view = new QsciScintilla;
    code = view;
    code->setFrameShape(QFrame::NoFrame);
    split->addWidget(code);
    // UPDATEUI may run inside Scintilla's paint event. Scrolling another native
    // widget there re-enters Cocoa's backing store while it is being painted.
    // Coalesce notifications and perform all cross-pane scrolling on a later turn.
    scrollSyncTimer.setSingleShot(true);
    scrollSyncTimer.setInterval(0);
    connect(&scrollSyncTimer,&QTimer::timeout,this,[this] {
        auto source=pendingScrollSource;
        pendingScrollSource.reset();
        if(!source)return;
        if(markdownGeometryDirty){
            QScopedValueRollback<bool> guard(syncingScroll,true);
            markdownGeometryDirty=false;
            rebuildMarkdownGeometry();
        }
        switch(*source){
        case ScrollSource::Current: syncCodeScroll(true);syncMarkdownScroll(true);break;
        case ScrollSource::Original: syncCodeScroll(false);break;
        case ScrollSource::Preview: syncMarkdownScroll(false);break;
        }
    });
    connect(code, &QsciScintilla::SCN_UPDATEUI, this, [this](int updated) {
        if (!(updated & QsciScintilla::SC_UPDATE_V_SCROLL)) return;
        int row=code->firstVisibleLine();
        if(row==lastCodeRow)return;
        lastCodeRow=row;
        requestScrollSync(ScrollSource::Current);
    });
    connect(leftCode, &QsciScintilla::SCN_UPDATEUI, this, [this](int updated) {
        if (!(updated & QsciScintilla::SC_UPDATE_V_SCROLL)) return;
        int row=leftCode->firstVisibleLine();
        if(row==lastOriginalRow)return;
        lastOriginalRow=row;
        requestScrollSync(ScrollSource::Original);
    });
    // User scroll input must not depend on when Cocoa next paints Scintilla.
    connect(code->verticalScrollBar(), &QScrollBar::valueChanged, this,
            [this]{requestScrollSync(ScrollSource::Current);});
    connect(leftCode->verticalScrollBar(), &QScrollBar::valueChanged, this,
            [this]{requestScrollSync(ScrollSource::Original);});
    code->viewport()->installEventFilter(this);
    leftCode->viewport()->installEventFilter(this);
    connect(markdownPreview->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { requestScrollSync(ScrollSource::Preview); });
    connect(markdownPreview->document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged,
            this, [this] {
        if (!syncingScroll && markdown && markdownRevision == contentRevision) {
            markdownGeometryDirty=true;
            if(!pendingScrollSource)
                requestScrollSync(markdownScrollFromSource ? ScrollSource::Current : ScrollSource::Preview);
        }
    });
    code->setUtf8(true);
    code->setEolMode(QsciScintilla::EolUnix);
    code->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    code->setMarginType(0, QsciScintilla::NumberMargin);
    code->setMarginLineNumbers(0, true);
    code->setMarginWidth(0, "00000");
    code->setMarginType(1, QsciScintilla::SymbolMargin);
    code->setMarginMarkerMask(1,(1<<1)|(1<<4)|(1<<5));
    code->setMarginWidth(1,theme::diffMarkerWidth);
    code->setMarginType(2,QsciScintilla::SymbolMargin);
    code->setMarginMarkerMask(2,1<<2);code->setMarginWidth(2,8);
    code->setMarginSensitivity(1, true);
    configureChangeMarkers();
    for(auto [id,color]:{std::pair{3,theme::diffModifiedBackground},std::pair{6,theme::diffAddedBackground}}){
        code->markerDefine(QsciScintilla::Background,id);code->setMarkerBackgroundColor(QColor(color),id);
    }
    code->markerDefine(QsciScintilla::Circle,2);code->setMarkerBackgroundColor(QColor("#ff7777"),2);
    for(auto [id,color]:{std::pair{3,theme::diffModifiedBackground},std::pair{7,theme::diffRemovedBackground}}){
        originalView->markerDefine(QsciScintilla::Background,id);originalView->setMarkerBackgroundColor(QColor(color),id);
    }
    code->setCaretForegroundColor(Qt::white);
    code->setCaretLineVisible(true);
    code->setCaretLineBackgroundColor(QColor("#202831"));
    code->setIndentationsUseTabs(false);
    code->setTabWidth(4);
    code->setAutoIndent(true);
    connect(code,&QsciScintilla::marginClicked,this,[this](int margin,int line,Qt::KeyboardModifiers){
        if(margin!=1)return;
        // Deletions have no current row; anchor them before the next row or at EOF.
        for(int i=0;i<hunks.size();++i){
            const auto& h=hunks[i];
            bool inside=h.count?line>=h.line&&line<h.line+h.count:line==qBound(0,h.line,code->lines()-1);
            if(inside&&!h.old.isEmpty()){selected=i;showOriginal(i);break;}
        }
    });
    previewTimer.setSingleShot(true);previewTimer.setInterval(180);
    connect(code,&QsciScintilla::textChanged,this,[this]{if(markdown)previewTimer.start();});
    connect(&previewTimer,&QTimer::timeout,this,[this]{if(markdownPreview->isVisible())updateMarkdown();});
    debounce.setSingleShot(true);
    debounce.setInterval(250);
    connect(code, &QsciScintilla::textChanged, this, [this] {
        reviewPopup->hide();++revision;++contentRevision;
        debounce.start();
    });
    connect(&debounce, &QTimer::timeout, this, [this] { schedule(); });
}
void Editor::highlight(const QString& path){
    languagePath=path;
    configureSyntax(code,path,false);
    configureSyntax(leftCode,path,true);
}
void Editor::configureSyntax(QsciScintilla* target,const QString& path,bool original) {
    auto ext = QFileInfo(path).suffix().toLower();
    auto old = target->lexer();
    QsciLexer *lex = nullptr;
    for (auto dir : QSettings().value("languages").toStringList()) {
        auto pack = readJson(dir + "/language.json");
        if (!pack["extensions"].toArray().contains("." + ext))
            continue;
        auto spec = pack["syntax"].toObject();
        if (spec["kind"] == "textmate")
            lex = new GrammarLexer(readJson(dir + "/" + spec["path"].toString())["patterns"].toArray(), target);
        else if (spec["kind"] == "lexilla")
            ext = spec["lexer"].toString();
        break;
    }
    if (!lex) {
        if (QStringList{"c", "h", "cpp", "hpp", "cc", "cxx", "go", "rs", "cpp"}.contains(ext))
            lex = new QsciLexerCPP(target);
        else if (ext == "py" || ext == "python")
            lex = new QsciLexerPython(target);
        else if (ext == "java")
            lex = new QsciLexerJava(target);
        else if (QStringList{"js", "ts", "tsx", "jsx", "mjs", "javascript"}.contains(ext))
            lex = new QsciLexerJavaScript(target);
        else if (QStringList{"sh", "bash", "zsh"}.contains(ext))
            lex = new QsciLexerBash(target);
        else if (ext == "sql")
            lex = new QsciLexerSQL(target);
        else if (ext == "html" || ext == "htm")
            lex = new QsciLexerHTML(target);
        else if (ext == "css")
            lex = new QsciLexerCSS(target);
        else if (ext == "json")
            lex = new QsciLexerJSON(target);
        else if (ext == "yaml" || ext == "yml")
            lex = new QsciLexerYAML(target);
        else if (ext == "xml")
            lex = new QsciLexerXML(target);
        else if (ext == "md" || ext == "markdown")
            lex = new QsciLexerMarkdown(target);
    }
    QColor paper(original?"#232a32":"#171c22"), ink("#e5e9ef");
    auto tone=[original](QColor color){
        if(!original)return color;
        QColor grey("#9ba6b2");
        return QColor(qRound(color.red()*.72+grey.red()*.28),qRound(color.green()*.72+grey.green()*.28),qRound(color.blue()*.72+grey.blue()*.28));
    };
    auto font = appearance::codeFont();
    if (lex) {
        lex->setDefaultPaper(paper);
        lex->setPaper(paper);
        lex->setFont(font);
        for (int i = 0; i < 128; ++i) {
            auto name = lex->description(i).toLower();
            auto color = name.contains("comment")                              ? QColor("#85988d")
                         : name.contains("string") || name.contains("quote")   ? QColor("#b3d79a")
                         : name.contains("keyword") || name.contains("header") ? QColor("#aebcfc")
                         : name.contains("number")                             ? QColor("#e7b48d")
                                                                               : ink;
            lex->setColor(tone(color), i);
        }
    }
    target->setLexer(lex);
    if (old)
        old->deleteLater();
    if (!lex) {
        target->setPaper(paper);
        target->setColor(tone(ink));
        target->setFont(font);
    }
    target->setMarginsBackgroundColor(paper);
    target->setMarginsForegroundColor(QColor("#818c9b"));
}
void Editor::configureChangeMarkers(){
    const int lineHeight=qMax(8,int(code->SendScintilla(QsciScintilla::SCI_TEXTHEIGHT,0)));
    for(auto [id,color]:{std::pair{1,theme::diffModified},std::pair{4,theme::diffAdded},std::pair{5,theme::diffRemoved}}){
        QPixmap marker(theme::diffMarkerWidth,lineHeight);marker.fill(Qt::transparent);
        QPainter painter(&marker);painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);painter.setBrush(QColor(color));
        const qreal x=(theme::diffMarkerWidth-theme::diffBarWidth)/2.0;
        painter.drawRoundedRect(QRectF(x,theme::diffBarInset,theme::diffBarWidth,lineHeight-2*theme::diffBarInset),
                                theme::diffBarRadius,theme::diffBarRadius);
        painter.end();
        code->markerDefine(marker,id);
    }
}
void Editor::applyShortcuts(QWidget* commandsOwner){
    for(auto view:{code,leftCode,originalView})editorcommands::apply(view,commandsOwner?commandsOwner:window());
}
void Editor::applyFont() {
    applyShortcuts();
    auto wrapping =
        QSettings().value("editor/wrap", false).toBool() ? QsciScintilla::WrapWord : QsciScintilla::WrapNone;
    for (auto view : {code, leftCode}) {
        view->setTabWidth(QSettings().value("editor/tabWidth", 4).toInt());
        view->setWrapMode(wrapping);
    }
    auto font = appearance::codeFont();
    if (auto lex = code->lexer())
        lex->setFont(font);
    code->setFont(font);
    code->setMarginsFont(font);
    code->setMarginWidth(0, "00000");
    originalView->setFont(font);
    leftCode->setFont(font);
    if(leftCode->lexer())leftCode->lexer()->setFont(font);
    configureOriginalStyles();
    for(auto view:{code,leftCode,originalView}){
        view->SendScintilla(QsciScintilla::SCI_SETEXTRAASCENT,0);
        view->SendScintilla(QsciScintilla::SCI_SETEXTRADESCENT,0);
        const int natural=view->SendScintilla(QsciScintilla::SCI_TEXTHEIGHT,0);
        const int extra=qRound(natural*(appearance::lineSpacing()-1.0));
        view->SendScintilla(QsciScintilla::SCI_SETEXTRAASCENT,extra/2);
        view->SendScintilla(QsciScintilla::SCI_SETEXTRADESCENT,extra-extra/2);
    }
    configureChangeMarkers();
    auto ui=QApplication::font();markdownPreview->document()->setDefaultFont(ui);
    if(markdown&&markdownPreview->isVisible())updateMarkdown();
    paintHunks();
}
void Editor::refreshLanguages() { highlight(languagePath);configureOriginalStyles();paintHunks(); }
void Editor::load(const QString &path, const QString &text, bool ro,bool allowMarkdown) {
    clearBaseline();
    highlight(path);
    applyFont();
    code->setText(text);
    code->setModified(false);
    code->setReadOnly(ro);
    auto ext=QFileInfo(path).suffix().toLower();
    markdown=allowMarkdown&&(ext=="md"||ext=="markdown"||ext=="mdown");
    if(markdown){
        markdownPreview->document()->setBaseUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()+"/"));
        setMarkdownMode(qBound(0,QSettings().value("editor/markdownMode",2).toInt(),2));
    }else{sourcePane->show();markdownPreview->hide();}
}
void Editor::clearBaseline() {
    scrollSyncTimer.stop();
    pendingScrollSource.reset();
    leftCode->hide();
    ++revision;
    baseline.reset();
    hunks.clear();
    reviewPopup->hide();
    selected = -1;
    paintHunks();
    if(viewChanged)viewChanged();
}
void Editor::setBaseline(QString text) {
    baseline = std::move(text);
    leftCode->setText(*baseline);
    leftCode->SendScintilla(QsciScintilla::SCI_COLOURISE,0,-1);
    ++revision;
    debounce.start();
}
void Editor::schedule() {
    if (!baseline)
        return;
    auto watcher = new QFutureWatcher<QList<Hunk>>(this);
    auto rev = revision;
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, rev] {
        if (rev == revision) {
            hunks = watcher->result();
            diffMapping = diffScrollMapping(hunks, leftCode->lines(), code->lines());
            diffRevision = revision;
            requestScrollSync(ScrollSource::Current);
            reviewPopup->hide();
            selected = -1;
            paintHunks();
            if(viewChanged)viewChanged();
        }
        watcher->deleteLater();
    });
    watcher->setFuture(QtConcurrent::run(compareText, *baseline, code->text()));
}
Editor::~Editor(){reviewPopup->removeEventFilter(this);}
bool Editor::eventFilter(QObject* watched,QEvent* event){
    // Observe before delivery, but read the resulting position on the queued
    // turn, after Scintilla has processed the wheel. Never scroll during paint.
    if(event->type()==QEvent::Wheel){
        if(watched==code->viewport())requestScrollSync(ScrollSource::Current);
        else if(watched==leftCode->viewport())requestScrollSync(ScrollSource::Original);
    }
    if(watched==reviewPopup&&event->type()==QEvent::Hide){popupHunk=-1;paintHunks();}
    return QWidget::eventFilter(watched,event);
}
void Editor::configureOriginalStyles(){
    auto font=appearance::codeFont();auto family=font.family().toUtf8();
    QColor back(theme::diffRemovedBackground);int background=back.red()|(back.green()<<8)|(back.blue()<<16);
    for(int style=0;style<128;++style){
        originalView->SendScintilla(QsciScintilla::SCI_STYLESETFONT,style,family.constData());
        originalView->SendScintilla(QsciScintilla::SCI_STYLESETSIZEFRACTIONAL,style,appearance::points()*100);
        originalView->SendScintilla(QsciScintilla::SCI_STYLESETFORE,style,leftCode->SendScintilla(QsciScintilla::SCI_STYLEGETFORE,style));
        originalView->SendScintilla(QsciScintilla::SCI_STYLESETBACK,style,background);
        originalView->SendScintilla(QsciScintilla::SCI_STYLESETBOLD,style,leftCode->SendScintilla(QsciScintilla::SCI_STYLEGETBOLD,style));
        originalView->SendScintilla(QsciScintilla::SCI_STYLESETITALIC,style,leftCode->SendScintilla(QsciScintilla::SCI_STYLEGETITALIC,style));
    }
    originalView->setPaper(back);
}
QByteArray Editor::originalStyles(const Hunk& h)const{
    auto bytes=h.old.join('\n').toUtf8();QByteArray styles(bytes.size(),0);
    int start=leftCode->positionFromLineIndex(h.oldLine,0);
    for(int i=0;i<bytes.size();++i)styles[i]=char(leftCode->SendScintilla(QsciScintilla::SCI_GETSTYLEAT,start+i)&127);
    return styles;
}
void Editor::paintHunks(){
    for(int id:{1,3,4,5,6})code->markerDeleteAll(id);
    for(int i=0;i<hunks.size();++i){
        const auto& h=hunks[i];
        int marker=h.old.isEmpty()?4:h.count==0?5:1;
        if(!h.count)code->markerAdd(qBound(0,h.line,code->lines()-1),marker);
        for(int n=0;n<h.count;++n){
            code->markerAdd(h.line+n,marker);
            if(popupHunk==i)code->markerAdd(h.line+n,n<h.old.size()?3:6);
        }
    }
}
void Editor::showOriginal(int index){
    if(index<0||index>=hunks.size()||hunks[index].old.isEmpty())return;
    if(reviewPopup->isVisible()&&popupHunk==index){reviewPopup->hide();return;}
    reviewPopup->hide();popupHunk=index;
    const auto& h=hunks[index];bool deleted=h.count==0;
    reviewTitle->setText(QString("%1 · 修改前 %2–%3 行").arg(deleted?"删除":"修改").arg(h.oldLine+1).arg(h.oldLine+h.old.size()));
    configureOriginalStyles();
    originalView->setText(h.old.join('\n'));
    auto styles=originalStyles(h);
    originalView->SendScintilla(QsciScintilla::SCI_STARTSTYLING,0);
    originalView->SendScintilla(QsciScintilla::SCI_SETSTYLINGEX,styles.size(),styles.constData());
    originalView->markerDeleteAll(3);originalView->markerDeleteAll(7);
    for(int n=0;n<h.old.size();++n)originalView->markerAdd(n,n<h.count?3:7);
    originalView->setFirstVisibleLine(0);originalView->setCursorPosition(0,0);
    int height=originalView->SendScintilla(QsciScintilla::SCI_TEXTHEIGHT,0);
    int line=qBound(0,h.line,code->lines()-1);
    int pos=code->positionFromLineIndex(line,0);
    int y=code->SendScintilla(QsciScintilla::SCI_POINTYFROMPOSITION,0,pos)+height;
    auto location=code->mapToGlobal(QPoint(code->marginWidth(0)+code->marginWidth(1),y));
    auto screen=QGuiApplication::screenAt(location);
    QRect available=screen?screen->availableGeometry():QRect(location,QSize(900,600));
    reviewPopup->resize(qMin(qMax(420,code->width()-code->marginWidth(0)),available.width()-24),
                        qMin(qMax(95,height*h.old.size()+54),qMin(440,available.height()-32)));
    location.setX(qBound(available.left()+8,location.x(),available.right()-reviewPopup->width()-8));
    if(location.y()+reviewPopup->height()>available.bottom()-8)location.setY(qMax(available.top()+8,location.y()-height-reviewPopup->height()));
    reviewPopup->move(location);paintHunks();reviewPopup->show();originalView->setFocus();
}
void Editor::toggleOriginal(){
    if(hunks.isEmpty())return;
    if(selected<0){
        int line,col;code->getCursorPosition(&line,&col);selected=0;
        for(int i=0;i<hunks.size();++i)if(hunks[i].line<=line)selected=i;
    }
    showOriginal(selected);
}
void Editor::navigate(int delta) {
    if (hunks.isEmpty())
        return;
    selected =
        selected < 0 ? (delta > 0 ? 0 : hunks.size() - 1) : (selected + delta + hunks.size()) % hunks.size();
    int line = qBound(0, hunks[selected].line, code->lines() - 1);
    code->setCursorPosition(line, 0);
    code->ensureLineVisible(line);
    code->setFocus();
}

void Editor::toggleSideBySide() {
    if(markdown)setMarkdownMode(0);
    if (leftCode->isVisible()) {
        leftCode->hide();
        return;
    }
    if (!baseline)
        return;
    leftCode->setText(*baseline);
    leftCode->show();
    requestScrollSync(ScrollSource::Current);
}

void Editor::showFind() {
    if(markdown&&!sourcePane->isVisible())setMarkdownMode(2);
    auto selection = code->selectedText();
    if (!selection.isEmpty() && !selection.contains('\n'))
        findInput->setText(selection);
    findBar->show();
    findInput->setFocus();
    findInput->selectAll();
}


void Editor::setMarkdownMode(int mode){
    if(!markdown)return;
    reviewPopup->hide();
    QSettings().setValue("editor/markdownMode",mode);
    currentMarkdownMode=mode;
    sourcePane->setVisible(mode!=1);markdownPreview->setVisible(mode!=0);
    if(mode!=0)updateMarkdown();
    if(mode==2){
        markdownSplit->setSizes({width()/2,width()/2});
        markdownGeometryDirty=true;
        requestScrollSync(ScrollSource::Current);
    }
    if(viewChanged)viewChanged();
}
namespace {
// Scintilla scrollbars count display rows, including wrapped lines. Map through
// document lines so differently wrapped panes still refer to the same content.
double scrollDocumentLine(QsciScintilla* view) {
    int row = view->firstVisibleLine();
    int line = view->SendScintilla(QsciScintilla::SCI_DOCLINEFROMVISIBLE, row);
    int start = view->SendScintilla(QsciScintilla::SCI_VISIBLEFROMDOCLINE, line);
    int wraps = qMax(1, int(view->SendScintilla(QsciScintilla::SCI_WRAPCOUNT, line)));
    return line + double(row-start)/wraps;
}
void scrollToDocumentLine(QsciScintilla* view, double position) {
    int line = qBound(0, int(position), view->lines()-1);
    int row = view->SendScintilla(QsciScintilla::SCI_VISIBLEFROMDOCLINE, line);
    int wraps = qMax(1, int(view->SendScintilla(QsciScintilla::SCI_WRAPCOUNT, line)));
    view->setFirstVisibleLine(row + qBound(0, qRound((position-line)*wraps), wraps-1));
}
}
void Editor::requestScrollSync(ScrollSource source) {
    if(syncingScroll)return;
    pendingScrollSource=source;
    if(!scrollSyncTimer.isActive())scrollSyncTimer.start();
}
void Editor::syncCodeScroll(bool fromCurrent) {
    if (syncingScroll || !leftCode->isVisible() || diffRevision != revision) return;
    QScopedValueRollback<bool> guard(syncingScroll, true);
    auto from = fromCurrent ? code : leftCode;
    auto to = fromCurrent ? leftCode : code;
    scrollToDocumentLine(to, diffMapping.map(scrollDocumentLine(from), fromCurrent));
    (fromCurrent ? lastOriginalRow : lastCodeRow) = to->firstVisibleLine();
}
void Editor::rebuildMarkdownGeometry() {
    markdownMapping.anchors.clear();
    markdownMapping.anchors.append({0,0});
    auto document = markdownPreview->document();
    for (auto [line, position] : markdownBlocks) {
        auto block = document->findBlock(position);
        auto y = document->documentLayout()->blockBoundingRect(block).top();
        // Table cells can share a source line. Keep one anchor for the row.
        if (line <= markdownMapping.anchors.last().x()) continue;
        if (y < markdownMapping.anchors.last().y()) continue;
        markdownMapping.anchors.append({double(line), y});
    }
    markdownMapping.anchors.append({double(qMax(1,code->lines())), document->size().height()});
}
void Editor::syncMarkdownScroll(bool fromSource) {
    if (syncingScroll || !markdown || currentMarkdownMode != 2 || markdownRevision != contentRevision
        || previewTimer.isActive() || markdownMapping.anchors.isEmpty()) return;
    QScopedValueRollback<bool> guard(syncingScroll, true);
    markdownScrollFromSource = fromSource;
    if (fromSource) {
        markdownPreview->verticalScrollBar()->setValue(qRound(markdownMapping.map(scrollDocumentLine(code))));
    } else {
        scrollToDocumentLine(code, markdownMapping.map(markdownPreview->verticalScrollBar()->value(), true));
        lastCodeRow=code->firstVisibleLine();
    }
}
void Editor::updateMarkdown(){
    auto text=code->text();
    if(text.size()>1024*1024){
        QScopedValueRollback<bool> guard(syncingScroll,true);
        markdownMapping.anchors.clear();markdownBlocks.clear();
        markdownPreview->setPlainText("文档较大，请使用编辑视图。预览支持 1 MiB 以内的文本。");return;
    }
    {
        QScopedValueRollback<bool> guard(syncingScroll,true);
        auto scroll=markdownPreview->verticalScrollBar()->value();
        markdownPreview->setMarkdown(text);
        markdownPreview->verticalScrollBar()->setValue(scroll);
        markdownBlocks=markdownSourceBlocks(text,markdownPreview->document());
        markdownRevision=contentRevision;
        rebuildMarkdownGeometry();
    }
    requestScrollSync(ScrollSource::Current);
}
