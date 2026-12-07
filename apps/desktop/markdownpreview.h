// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>

class MarkdownPreview final : public QTextBrowser {
protected:
    QVariant loadResource(int type,const QUrl& name) override {
        auto url=document()->baseUrl().resolved(name);
        if(type!=QTextDocument::ImageResource||!url.isLocalFile())return {};
        QFileInfo file(url.toLocalFile());
        if(file.size()>16*1024*1024)return {};
        QImageReader reader(file.filePath());
        auto size=reader.size();
        if(!size.isValid()||qint64(size.width())*size.height()>40000000)return {};
        return reader.read();
    }
public:
    explicit MarkdownPreview(QWidget* parent=nullptr):QTextBrowser(parent){
        setObjectName("markdownPreview");setFrameShape(QFrame::NoFrame);
        setOpenLinks(false);setReadOnly(true);
        document()->setDocumentMargin(24);
        document()->setDefaultStyleSheet(
            "h1,h2,h3{color:#e5e9ef;} p,li{line-height:145%;}"
            "a{color:#8dbbed;} pre{background-color:#252d38;white-space:pre-wrap;}"
            "code{background-color:#252d38;} blockquote{color:#a9b5c2;}"
            "th{background-color:#293442;} td,th{padding:6px;}");
        connect(this,&QTextBrowser::anchorClicked,this,[this](QUrl url){
            if(url.toString().startsWith('#')){scrollToAnchor(url.fragment());return;}
            auto resolved=document()->baseUrl().resolved(url);
            if(resolved.isLocalFile()){if(openLocal)openLocal(resolved.toLocalFile());}
            else if(resolved.scheme()=="https"||resolved.scheme()=="http")QDesktopServices::openUrl(resolved);
        });
    }
    std::function<void(QString)> openLocal;
};
