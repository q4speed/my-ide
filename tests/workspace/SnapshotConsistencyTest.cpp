// SPDX-License-Identifier: GPL-3.0-only
#include "workspace.h"
#include <sqlite3.h>
#include <stdexcept>
void check(bool value, const char *text) {
    if (!value)
        throw std::runtime_error(text);
}
void put(QString path, QByteArray bytes) {
    QSaveFile f(path);
    check(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() && f.commit(), "write fixture");
}
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    try {
        QTemporaryDir root, storage;
        Workspace workspace(root.path(), storage.path());
        put(root.filePath("one.txt"), "alpha");
        put(root.filePath("large.txt"), QByteArray(2 * 1024 * 1024, 'a'));
        workspace.scan();
        workspace.captureRequested = true;
        auto first = workspace.scan();
        check(first.head.startsWith("snapshot:"), "capture version");
        put(root.filePath("large.txt"), QByteArray(2 * 1024 * 1024 + 1, 'b'));
        check(workspace.scan().changes.value("large.txt") == 'M',
              "metadata-only files are detected in snapshots");
        put(root.filePath("one.txt"), "beta");
        workspace.captureRequested = true;
        auto second = workspace.scan();
        bool ok = false;
        workspace.original(first.head, "one.txt", ok);
        check(!ok, "old token must not read newer baseline");
        check(workspace.original(second.head, "one.txt", ok) == "beta" && ok,
              "current version returns correct body");
        auto database = QDir(storage.path()).entryList({"*.db"}, QDir::Files).first();
        sqlite3 *reader = nullptr;
        check(sqlite3_open(storage.filePath(database).toUtf8(), &reader) == SQLITE_OK, "open reader");
        check(sqlite3_exec(reader, "PRAGMA journal_mode=DELETE; BEGIN; SELECT count(*) FROM events", nullptr,
                           nullptr, nullptr) == SQLITE_OK,
              "hold read transaction");
        put(root.filePath("one.txt"), "gamma");
        workspace.captureRequested = true;
        auto failed = workspace.scan();
        check(!failed.error.isEmpty() && failed.head == second.head,
              "failed commit retains published snapshot");
        check(workspace.original(second.head, "one.txt", ok) == "beta" && ok,
              "failed capture retains old data");
        sqlite3_exec(reader, "ROLLBACK", nullptr, nullptr, nullptr);
        sqlite3_close(reader);
        QTemporaryDir tinyRoot, tinyStorage;
        Workspace tiny(tinyRoot.path(), tinyStorage.path());
        for (int i = 0; i < 1000; ++i)
            put(tinyRoot.filePath(QString::number(i) + ".txt"), "small");
        tiny.scan();
        tiny.captureRequested = true;
        auto tinySnapshot = tiny.scan();
        check(tiny.cachedBytes() <= 64000, "small-file cache does not retain oversized allocations");
        for (int i = 0; i < 1000; ++i) {
            tiny.original(tinySnapshot.head, QString::number(i) + ".txt", ok);
            check(ok, "small files all fit the actual allocation budget");
        }
        QTemporaryDir cacheRoot, cacheStorage;
        Workspace cache(cacheRoot.path(), cacheStorage.path());
        for (int round = 0; round < 3; ++round) {
            for (int i = 0; i < 32; ++i)
                put(cacheRoot.filePath(QString(QChar('z' - round)) + QString::number(i) + ".txt"),
                    QByteArray(1024 * 1024, 'a' + round));
            cache.scan();
            check(cache.cachedBytes() <= 32 * 1024 * 1024,
                  "retained cache obeys budget including reused entries");
        }
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
