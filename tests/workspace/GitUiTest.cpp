#include "gitui.h"
#include <stdexcept>
namespace {
QByteArray git(QString dir, QStringList args) {
    QProcess p;
    p.setWorkingDirectory(dir);
    p.start("git", args);
    if (!p.waitForFinished(5000) || p.exitCode())
        throw std::runtime_error("git fixture failed");
    return p.readAllStandardOutput().trimmed();
}
void write(QString path) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write("new\n") != 4)
        throw std::runtime_error("fixture write");
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    gitui::applyStyle(app);
    QTemporaryDir config;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,config.path());
    QCoreApplication::setOrganizationName("SampleIDE.Tests");
    QTemporaryDir temp;
    QString root = temp.path(), peer = root + "/peer";
    qputenv("GIT_CONFIG_GLOBAL", QFile::encodeName(root + "/test.gitconfig"));
    qputenv("GIT_CONFIG_NOSYSTEM", "1");
    git(root, {"init", "-b", "main"});
    git(root, {"config", "user.name", "Fixture"});
    git(root, {"config", "user.email", "fixture@example.invalid"});
    git(root, {"commit", "--allow-empty", "-m", "base"});
    git(root, {"clone", ".", peer});
    write(root + "/include.txt");
    write(root + "/skip.txt");
    QTimer::singleShot(0, &app, [&] {
        auto dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if(argc>1)dlg->grab().save(QString::fromLocal8Bit(argv[1]));
        auto ui=dlg->findChild<QComboBox*>("uiFont");
        auto code=dlg->findChild<QComboBox*>("codeFont");
        if(ui->count()<2||code->count()<2)throw std::runtime_error("font choices missing");
        ui->setCurrentIndex(1);code->setCurrentIndex(1);
        auto fields = dlg->findChildren<QLineEdit *>();
        for (auto field : fields)
            if (field->text() == "Fixture") {
                field->setText("IDE Author");
                field->setModified(true);
            }
        dlg->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
    });
    gitui::settings(nullptr, root, [](int) {});
    if (git(root, {"config", "--local", "user.name"}) != "IDE Author")
        return 3;
    if(QSettings().value("appearance/uiFamily").toString().isEmpty()||QSettings().value("appearance/codeFamily").toString().isEmpty())return 4;
    QTimer::singleShot(0,&app,[&]{
        auto dlg=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        for(auto key:{"uiFont","codeFont"})if(dlg->findChild<QComboBox*>(key)->currentIndex()!=1)throw std::runtime_error("font not restored");
        dlg->reject();
    });
    gitui::settings(nullptr,root,[](int){});
    QTimer::singleShot(0, &app, [&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        auto list = dialog->findChild<QListWidget *>();
        for (int i = 0; i < list->count(); ++i)
            if (list->item(i)->text().endsWith("include.txt"))
                list->item(i)->setSelected(true);
        auto buttons = dialog->findChildren<QPushButton *>();
        for (auto b : buttons)
            if (b->text() == "暂存选中文件")
                b->click();
        dialog->findChild<QLineEdit *>()->setText("from IDE");
        for (auto b : buttons)
            if (b->text() == "提交暂存内容")
                b->click();
    });
    gitui::commit(nullptr, root);
    if (git(root, {"log", "-1", "--format=%s"}) != "from IDE" ||
        git(root, {"ls-tree", "--name-only", "HEAD"}) != "include.txt")
        return 1;
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, &app, [] {
        if (auto box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
            box->accept();
    });
    timer.start(20);
    if (!gitui::pull(nullptr, peer) || git(peer, {"rev-parse", "HEAD"}) != git(root, {"rev-parse", "HEAD"}))
        return 2;
    return 0;
}
