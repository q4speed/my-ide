// SPDX-License-Identifier: GPL-3.0-only
#include "historyrepository.h"
#include <sqlite3.h>
#include <stdexcept>
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
void sql(QString path, const char *statement) {
    sqlite3 *db = nullptr;
    check(sqlite3_open(path.toUtf8(), &db) == SQLITE_OK, "open fixture");
    auto result = sqlite3_exec(db, statement, nullptr, nullptr, nullptr);
    sqlite3_close(db);
    check(result == SQLITE_OK, "execute fixture");
}
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    try {
        QTemporaryDir dir;
        auto path = dir.filePath("history.db");
        sql(path, "CREATE TABLE baseline(path TEXT PRIMARY KEY,digest BLOB,body BLOB); INSERT INTO baseline "
                  "VALUES('one','revision','original');");
        history::Repository repository(path, {72 * 60 * 60, 4096, 5});
        check(repository.publish({}).error.isEmpty(), "migrate legacy schema");
        auto baseline = repository.baseline();
        bool ok = false;
        check(!baseline.id.isEmpty() && repository.original(baseline.id, "one", ok) == "original" && ok,
              "legacy snapshot gains persistent version");
        for (int i = 0; i < 15; ++i) {
            history::Event event{"one", "修改", {true, QByteArray(128, 'a')}, {true, QByteArray(128, 'b')}};
            check(repository.publish({event}).error.isEmpty(), "publish");
        }
        check(repository.page({}, std::numeric_limits<qint64>::max()).size() == 5, "event count retention");
        sql(path, "UPDATE events SET t=0;");
        check(repository.publish({}).error.isEmpty() &&
                  repository.page({}, std::numeric_limits<qint64>::max()).isEmpty(),
              "age retention");
        sql(path, "PRAGMA user_version=999;");
        check(!repository.publish({}).error.isEmpty(), "future schema is never overwritten");
        check(repository.baseline().id.isEmpty(), "future schema is not interpreted");
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
