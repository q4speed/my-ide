#include "editor.h"
#include "markdownpreview.h"
#include "appearance.h"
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
class CodeView : public QsciScintilla {
  public:
    std::function<void(int)> annotationClick;

  protected:
    void mousePressEvent(QMouseEvent *event) override {
        int height = SendScintilla(SCI_TEXTHEIGHT, 0);
        if (height > 0) {
            int visual = firstVisibleLine() + event->position().toPoint().y() / height;
            int line = SendScintilla(SCI_DOCLINEFROMVISIBLE, visual);
            if (line < 0 || line >= lines()) {
                QsciScintilla::mousePressEvent(event);
                return;
            }
            int start = SendScintilla(SCI_VISIBLEFROMDOCLINE, line);
            int wraps = SendScintilla(SCI_WRAPCOUNT, line);
            int annotations = SendScintilla(SCI_ANNOTATIONGETLINES, line);
            if (visual >= start + wraps && visual < start + wraps + annotations && annotationClick) {
                annotationClick(line + 1);
                return;
            }
        }
        QsciScintilla::mousePressEvent(event);
    }
};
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
    first = new QToolButton;
    firstOld = new QPlainTextEdit;
    firstOld->setReadOnly(true);
    firstOld->setMaximumHeight(100);
    layout->addWidget(first);
    layout->addWidget(firstOld);
    auto split = new QSplitter;
    layout->addWidget(split);
    leftCode = new QsciScintilla;
    leftCode->setFrameShape(QFrame::NoFrame);
    leftCode->setReadOnly(true);
    leftCode->setPaper(QColor("#232a30"));
    leftCode->setColor(QColor("#aab5c1"));
    leftCode->setUtf8(true);
    split->addWidget(leftCode);
    leftCode->hide();
    auto view = new CodeView;
    code = view;
    code->setFrameShape(QFrame::NoFrame);
    split->addWidget(code);
    view->annotationClick = [this](int anchor) {
        for (int i = 0; i < hunks.size(); ++i)
            if (hunks[i].line == anchor) {
                selected = i;
                toggleOriginal();
                break;
            }
    };
    connect(code->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (leftCode->isVisible())
            leftCode->verticalScrollBar()->setValue(value);
    });
    code->setUtf8(true);
    code->setEolMode(QsciScintilla::EolUnix);
    code->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    code->setMarginType(0, QsciScintilla::NumberMargin);
    code->setMarginLineNumbers(0, true);
    code->setMarginWidth(0, "00000");
    code->setMarginType(1, QsciScintilla::SymbolMargin);
    code->setMarginMarkerMask(1, (1 << 1) | (1 << 2));
    code->setMarginWidth(1, 18);
    code->setMarginSensitivity(1, true);
    code->markerDefine(QsciScintilla::Background, 3);
    code->setMarkerBackgroundColor(QColor("#20303d"), 3);
    code->markerDefine(QsciScintilla::Circle, 2);
    code->setMarkerBackgroundColor(QColor("#ff7777"), 2);
    code->markerDefine(QsciScintilla::RightTriangle, 1);
    code->setMarkerBackgroundColor(QColor("#70b7fa"), 1);
    code->setAnnotationDisplay(QsciScintilla::AnnotationBoxed);
    code->setCaretForegroundColor(Qt::white);
    code->setCaretLineVisible(true);
    code->setCaretLineBackgroundColor(QColor("#202831"));
    code->setIndentationsUseTabs(false);
    code->setTabWidth(4);
    code->setAutoIndent(true);
    connect(first, &QToolButton::clicked, this, [this] {
        if (!hunks.isEmpty()) {
            selected = 0;
            toggleOriginal();
        }
    });
    connect(code, &QsciScintilla::marginClicked, this, [this](int margin, int line, Qt::KeyboardModifiers) {
        if (margin != 1)
            return;
        for (int i = 0; i < hunks.size(); ++i)
            if (qBound(0, hunks[i].line, code->lines() - 1) == line) {
                selected = i;
                toggleOriginal();
                break;
            }
    });
    previewTimer.setSingleShot(true);previewTimer.setInterval(180);
    connect(code,&QsciScintilla::textChanged,this,[this]{if(markdown)previewTimer.start();});
    connect(&previewTimer,&QTimer::timeout,this,[this]{if(markdownPreview->isVisible())updateMarkdown();});
    debounce.setSingleShot(true);
    debounce.setInterval(250);
    connect(code, &QsciScintilla::textChanged, this, [this] {
        ++revision;
        debounce.start();
    });
    connect(&debounce, &QTimer::timeout, this, [this] { schedule(); });
    first->hide();
    firstOld->hide();
}
void Editor::highlight(const QString &path) {
    languagePath = path;
    auto ext = QFileInfo(path).suffix().toLower();
    auto old = code->lexer();
    QsciLexer *lex = nullptr;
    for (auto dir : QSettings().value("languages").toStringList()) {
        auto pack = readJson(dir + "/language.json");
        if (!pack["extensions"].toArray().contains("." + ext))
            continue;
        auto spec = pack["syntax"].toObject();
        if (spec["kind"] == "textmate")
            lex = new GrammarLexer(readJson(dir + "/" + spec["path"].toString())["patterns"].toArray(), code);
        else if (spec["kind"] == "lexilla")
            ext = spec["lexer"].toString();
        break;
    }
    if (!lex) {
        if (QStringList{"c", "h", "cpp", "hpp", "cc", "cxx", "go", "rs", "cpp"}.contains(ext))
            lex = new QsciLexerCPP(code);
        else if (ext == "py" || ext == "python")
            lex = new QsciLexerPython(code);
        else if (ext == "java")
            lex = new QsciLexerJava(code);
        else if (QStringList{"js", "ts", "tsx", "jsx", "mjs", "javascript"}.contains(ext))
            lex = new QsciLexerJavaScript(code);
        else if (QStringList{"sh", "bash", "zsh"}.contains(ext))
            lex = new QsciLexerBash(code);
        else if (ext == "sql")
            lex = new QsciLexerSQL(code);
        else if (ext == "html" || ext == "htm")
            lex = new QsciLexerHTML(code);
        else if (ext == "css")
            lex = new QsciLexerCSS(code);
        else if (ext == "json")
            lex = new QsciLexerJSON(code);
        else if (ext == "yaml" || ext == "yml")
            lex = new QsciLexerYAML(code);
        else if (ext == "xml")
            lex = new QsciLexerXML(code);
        else if (ext == "md" || ext == "markdown")
            lex = new QsciLexerMarkdown(code);
    }
    QColor paper("#171c22"), ink("#e5e9ef");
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
            lex->setColor(color, i);
        }
    }
    code->setLexer(lex);
    if (old)
        old->deleteLater();
    if (!lex) {
        code->setPaper(paper);
        code->setColor(ink);
        code->setFont(font);
    }
    code->setMarginsBackgroundColor(paper);
    code->setMarginsForegroundColor(QColor("#818c9b"));
}
void Editor::applyFont() {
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
    firstOld->setFont(font);
    leftCode->setFont(font);
    auto ui=QApplication::font();markdownPreview->document()->setDefaultFont(ui);
    if(markdown&&markdownPreview->isVisible())updateMarkdown();
    paintHunks();
}
void Editor::refreshLanguages() { highlight(languagePath); }
void Editor::load(const QString &path, const QString &text, bool ro) {
    clearBaseline();
    highlight(path);
    applyFont();
    code->setText(text);
    code->setModified(false);
    code->setReadOnly(ro);
    auto ext=QFileInfo(path).suffix().toLower();
    markdown=ext=="md"||ext=="markdown"||ext=="mdown";
    if(markdown){
        markdownPreview->document()->setBaseUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()+"/"));
        setMarkdownMode(qBound(0,QSettings().value("editor/markdownMode",2).toInt(),2));
    }else{sourcePane->show();markdownPreview->hide();}
}
void Editor::clearBaseline() {
    leftCode->hide();
    ++revision;
    baseline.reset();
    hunks.clear();
    expanded.clear();
    selected = -1;
    paintHunks();
    if(viewChanged)viewChanged();
}
void Editor::setBaseline(QString text) {
    baseline = std::move(text);
    if (leftCode->isVisible())
        leftCode->setText(*baseline);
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
            expanded.clear();
            selected = -1;
            paintHunks();
            if(viewChanged)viewChanged();
        }
        watcher->deleteLater();
    });
    watcher->setFuture(QtConcurrent::run(compareText, *baseline, code->text()));
}
void Editor::paintHunks() {
    code->clearAnnotations();
    code->markerDeleteAll(1);
    code->markerDeleteAll(3);
    first->hide();
    firstOld->hide();
    QsciStyle faded(240, "original", QColor("#a0aab3"), QColor("#232a30"), code->font());
    for (int i = 0; i < hunks.size(); ++i) {
        auto &h = hunks[i];
        for (int n = 0; n < h.count; ++n)
            code->markerAdd(h.line + n, 3);
        code->markerAdd(qBound(0, h.line, code->lines() - 1), 1);
        if (h.old.isEmpty())
            continue;
        QString label = QString("%1 修改前 · %2 行").arg(expanded.contains(i) ? "▾" : "▸").arg(h.old.size());
        if (h.line == 0) {
            first->setText(label);
            first->show();
            if (expanded.contains(i)) {
                firstOld->setPlainText(h.old.join('\n'));
                firstOld->show();
            }
        } else
            code->annotate(h.line - 1, expanded.contains(i) ? label + "\n" + h.old.join('\n') : label, faded);
    }
}
void Editor::toggleOriginal() {
    if (hunks.isEmpty())
        return;
    if (selected < 0) {
        int line, col;
        code->getCursorPosition(&line, &col);
        selected = 0;
        for (int i = 0; i < hunks.size(); ++i)
            if (hunks[i].line <= line)
                selected = i;
    }
    if (expanded.contains(selected))
        expanded.remove(selected);
    else
        expanded.insert(selected);
    paintHunks();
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
    leftCode->setFirstVisibleLine(code->firstVisibleLine());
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
    QSettings().setValue("editor/markdownMode",mode);
    currentMarkdownMode=mode;
    sourcePane->setVisible(mode!=1);markdownPreview->setVisible(mode!=0);
    if(mode!=0)updateMarkdown();
    if(mode==2)markdownSplit->setSizes({width()/2,width()/2});
    if(viewChanged)viewChanged();
}
void Editor::updateMarkdown(){
    auto text=code->text();
    if(text.size()>1024*1024){markdownPreview->setPlainText("文档较大，请使用编辑视图。预览支持 1 MiB 以内的文本。");return;}
    auto scroll=markdownPreview->verticalScrollBar()->value();
    markdownPreview->setMarkdown(text);
    markdownPreview->verticalScrollBar()->setValue(scroll);
}
