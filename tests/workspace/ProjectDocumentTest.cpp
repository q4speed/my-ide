// SPDX-License-Identifier: GPL-3.0-only
#include "projectwindow_p.h"
#include <QtTest>
#include <stdexcept>
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
void put(QString path, QByteArray bytes) {
    QSaveFile file(path);
    check(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit(),
          "write fixture");
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName("SimpleIDE.HealthTests");
    QTemporaryDir settings, root;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    try {
        put(root.filePath("code.py"), "value = 1\n");
        QDir().mkpath(root.filePath("one/two/three"));
        put(root.filePath("one/two/three/deep.py"), "pass\n");
        ProjectWindow window(root.path());
        window.show();
        window.open("code.py");
        auto editor = static_cast<Editor *>(window.tabs->currentWidget());
        check(editor && !editor->code->isReadOnly(), "valid document editable");
        QTest::qWait(500);
        window.tree->findChild<QToolButton *>("expandAll")->click();
        QTest::qWait(200);
        bool deep = false;
        for (QTreeWidgetItemIterator it(window.tree); *it; ++it)
            if ((*it)->data(0, Qt::UserRole).toString() == "one/two/three/deep.py")
                deep = true;
        check(deep, "expand all traverses lazily loaded tracked directories");
        put(root.filePath("code.py"), QByteArray::fromHex("76616c7565203d20ff0a"));
        QTest::qWait(2800);
        check(editor->code->isReadOnly(), "external invalid UTF8 reload stays readonly");
        put(root.filePath("code.py"), "value = 2\n");
        QTest::qWait(2800);
        check(!editor->code->isReadOnly() && editor->code->text().contains("2"),
              "valid UTF8 reload restores editing");
        editor->code->append("# draft\n");
        put(root.filePath("code.py"), "value = 3\n");
        QTest::qWait(2800);
        check(editor->code->isModified() && editor->code->text().contains("draft") &&
                  !editor->code->text().contains("3"),
              "external reload preserves dirty draft");
        editor->code->setModified(false);
        window.stopProject();
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
