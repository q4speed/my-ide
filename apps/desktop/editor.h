#pragma once
#include "workspace.h"
#include <Qsci/qsciscintilla.h>
#include <QtWidgets>
#include <optional>

class Editor : public QWidget {
  public:
    Editor();
    QsciScintilla *code;
    std::function<void(QString)> openLocal;
    std::function<void()> viewChanged;
    bool hasChanges()const{return !hunks.isEmpty();}
    bool hasOriginalChanges()const{for(const auto& h:hunks)if(!h.old.isEmpty())return true;return false;}
    bool isMarkdown()const{return markdown;}
    int markdownMode()const{return currentMarkdownMode;}
    void setMarkdownMode(int mode);
    void load(const QString &path, const QString &text, bool readOnly);
    void setBaseline(QString text);
    void clearBaseline();
    void showFind();
    void navigate(int delta);
    void applyFont();
    void refreshLanguages();
    void toggleOriginal();
    void toggleSideBySide();

  private:
    QWidget* sourcePane;
    QSplitter* markdownSplit;
    QTextBrowser* markdownPreview;
    QTimer previewTimer;
    bool markdown=false;
    int currentMarkdownMode=2;
    void updateMarkdown();
    void highlight(const QString &path);
    void schedule();
    void paintHunks();
    QsciScintilla *leftCode;
    QWidget* findBar;QLineEdit* findInput;
    QToolButton *first;
    QPlainTextEdit *firstOld;
    QList<Hunk> hunks;
    QSet<int> expanded;
    std::optional<QString> baseline;
    quint64 revision = 0;
    QTimer debounce;
    QString languagePath;
    int selected = -1;
};
