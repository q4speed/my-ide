#include "editor.h"
#include <QTest>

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
}
