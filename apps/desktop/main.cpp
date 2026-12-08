// SPDX-License-Identifier: GPL-3.0-only
#include "projectwindow_p.h"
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
    ProjectHost *shell = nullptr;
    ProjectHost host([&](const QString &path, QWidget *parent) {
        auto page = new ProjectWindow(path, parent);
        page->openProjectRequested = [&](const QString &target) { shell->openProject(target); };
        page->closeProjectRequested = [&, path] { shell->closeProject(shell->projectPaths().indexOf(path)); };
        return ProjectHost::Page{
            page, page->menuBar(), [page] { return page->confirmProjectClose(); },
            [page] { page->stopProject(); },
            [page](bool active, const QStringList &paths) { page->setSessionActive(active, paths); }};
    });
    shell = &host;
    host.restore(root);
    host.show();
    return app.exec();
}
