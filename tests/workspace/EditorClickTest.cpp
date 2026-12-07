#include "editor.h"
#include <QTest>
#include <stdexcept>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());
    QCoreApplication::setOrganizationName("SampleIDE.MarkdownTests");
    Editor editor;
    editor.resize(600, 450);
    editor.show();
    for (const QString &body : {QString(), QString("one line"), QString("a\nb\nc\n")}) {
        editor.load("test.cpp", body, false);
        app.processEvents();
        auto *viewport = editor.code->viewport();
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, QPoint(110, viewport->height() - 6));
        if (editor.code->text() != body)
            return 1;
    }    editor.load("README.md","# Heading\n\n**Bold** and 中文\n",false);
    app.processEvents();
    auto preview=editor.findChild<QTextBrowser*>("markdownPreview");
    auto source=editor.findChild<QWidget*>("markdownSource");
    if(!preview||!preview->isVisible()||!source->isVisible()||preview->toPlainText().contains("# Heading"))return 2;
    editor.code->append("\nLive update");
    editor.code->setModified(true);
    QTest::qWait(250);
    if(!preview->toPlainText().contains("Live update"))return 3;
    editor.setMarkdownMode(1);
    if(source->isVisible()||!preview->isVisible()||!editor.code->isModified())return 4;
    editor.setMarkdownMode(0);
    if(!source->isVisible()||preview->isVisible())return 5;
    editor.load("file.cpp","int x;",false);
    if(editor.isMarkdown()||preview->isVisible())return 6;

    auto waitDiff=[&]{
        QElapsedTimer timer;timer.start();
        while(!editor.hasChanges()&&timer.elapsed()<3000)QTest::qWait(20);
        if(!editor.hasChanges())throw std::runtime_error("missing diff");
    };
    editor.load("test.cpp","/* header\nnew comment\n*/\nint count = 2;\n",false);
    editor.setBaseline("/* header\nold comment\n*/\nint count = 1;\n");waitDiff();
    if(!(editor.code->markersAtLine(1)&(1<<1))||editor.code->SendScintilla(QsciScintilla::SCI_ANNOTATIONGETLINES,0)!=0)return 7;
    editor.navigate(1);editor.toggleOriginal();
    auto popup=editor.findChild<QFrame*>("changeReview");
    auto old=editor.findChild<QsciScintilla*>("originalContent");
    if(!popup->isVisible()||old->text()!="old comment")return 8;
    if(old->SendScintilla(QsciScintilla::SCI_STYLEGETSIZEFRACTIONAL,0)!=1500)return 9;
    editor.navigate(1);editor.toggleOriginal();
    if(old->text()!="int count = 1;")return 10;
    QSet<int> colours;
    for(int i=0;i<old->text().size();++i){
        auto style=old->SendScintilla(QsciScintilla::SCI_GETSTYLEAT,i);
        colours.insert(old->SendScintilla(QsciScintilla::SCI_STYLEGETFORE,style));
    }
    if(colours.size()<3||!(old->markersAtLine(0)&(1<<3)))return 11;
    popup->hide();
    editor.load("test.cpp","keep\nnew line\n",false);editor.setBaseline("keep\n");waitDiff();
    if(!(editor.code->markersAtLine(1)&(1<<4)))return 12;
    editor.navigate(1);editor.toggleOriginal();
    if(popup->isVisible())return 13;
    editor.load("test.cpp","keep\n",false);editor.setBaseline("deleted\nkeep\n");waitDiff();
    if(!(editor.code->markersAtLine(0)&(1<<5)))return 14;
    editor.navigate(1);editor.toggleOriginal();
    if(!popup->isVisible()||old->text()!="deleted"||!(old->markersAtLine(0)&(1<<7)))return 15;
    editor.load("test.cpp","",false);editor.setBaseline("all deleted\n");waitDiff();
    editor.navigate(1);editor.toggleOriginal();
    if(old->text()!="all deleted"||!popup->isVisible())return 16;
    if(argc>1)popup->grab().save(QString::fromLocal8Bit(argv[1]));
}
