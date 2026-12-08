// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
inline void whenModal(QString marker,std::function<void()> run){
    auto timer=new QTimer(qApp);timer->setInterval(10);auto elapsed=std::make_shared<QElapsedTimer>();elapsed->start();
    QObject::connect(timer,&QTimer::timeout,timer,[timer,elapsed,marker,run]{
        auto widget=QApplication::activeModalWidget();
        if(widget&&(widget->objectName()==marker||widget->inherits(marker.toUtf8().constData())||widget->findChild<QObject*>(marker))){timer->stop();timer->deleteLater();run();}
        else if(elapsed->elapsed()>10000){qFatal("Expected modal not shown: %s",qPrintable(marker));}
    });timer->start();
}
