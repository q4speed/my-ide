#include "workspace.h"
#include <optional>
#include <sqlite3.h>

namespace {
QByteArray runGit(const QString &root, QStringList args, int &code) {
    QProcess p;
    p.setWorkingDirectory(root);
    p.start("git", args);
    if (!p.waitForFinished(8000)) {
        p.kill();
        p.waitForFinished();
        code = -1;
        return {};
    }
    code = p.exitCode();
    return p.readAllStandardOutput();
}
struct Db {
    sqlite3 *handle = nullptr;
    explicit Db(const QString &path) {
        if (sqlite3_open(path.toUtf8(), &handle) != SQLITE_OK) {
            sqlite3_close(handle);
            handle = nullptr;
        } else
            sqlite3_busy_timeout(handle, 100);
    }
    ~Db() { sqlite3_close(handle); }
    bool exec(const char *sql) {
        return handle && sqlite3_exec(handle, sql, nullptr, nullptr, nullptr) == SQLITE_OK;
    }
};
struct Statement {
    sqlite3_stmt *s = nullptr;
    Statement(Db &db, const char *sql) {
        if (db.handle)
            sqlite3_prepare_v2(db.handle, sql, -1, &s, nullptr);
    }
    ~Statement() { sqlite3_finalize(s); }
};
QStringList pathsFromGit(const QByteArray &data) {
    QStringList paths;
    for (auto p : data.split('\0'))
        if (!p.isEmpty())
            paths << QString::fromUtf8(p);
    return paths;
}
constexpr qint64 retention = 72 * 60 * 60;
constexpr qint64 maxBytes = 1024 * 1024;
constexpr qint64 memoryBudget = 32 * 1024 * 1024;
} // namespace

Workspace::Workspace(QString directory, QString storageDirectory) : root(QDir(directory).absolutePath()) {
    auto data = storageDirectory.isEmpty()
                    ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                    : storageDirectory;
    QDir().mkpath(data);
    database =
        data + "/" + QCryptographicHash::hash(root.toUtf8(), QCryptographicHash::Sha256).toHex() + ".db";
}

Snapshot Workspace::scan() {
    Snapshot result;
    int code;
    runGit(root, {"rev-parse", "--show-prefix"}, code);
    bool repo = code == 0;
    QStringList paths;
    if (repo) {
        result.gitRepository=true;
        result.branch=QString::fromUtf8(runGit(root,{"symbolic-ref","--quiet","--short","HEAD"},code)).trimmed();
        result.head = QString::fromLatin1(runGit(root, {"rev-parse", "--verify", "HEAD"}, code)).trimmed();
        if (code)
            result.head.clear();
        result.gitHead=result.head;
        result.staged=QSet<QString>();
        for(const auto& path:pathsFromGit(runGit(root,{"diff","--cached","--name-only","--relative","--no-renames","-z","--","."},code)))result.staged.insert(path);
        paths = pathsFromGit(
            runGit(root, {"ls-files", "-z", "--cached", "--others", "--exclude-standard", "--", "."}, code));
        if (code) {
            result.error = "Git 文件列表读取失败";
            return result;
        }
        auto ignored=pathsFromGit(runGit(root,{"ls-files","--others","--ignored","--exclude-standard","--directory","-z","--","."},code));
        if(!code)for(auto path:ignored){
            bool directory=path.endsWith('/');
            if(directory)path.chop(1);
            result.ignored.insert(path);
            if(directory)result.directories.insert(path);
        }
        if (!result.head.isEmpty()) {
            auto fields = runGit(root,
                                 {"diff", "--no-ext-diff", "--relative", "--name-status", "--no-renames",
                                  "-z", result.head, "--", "."},
                                 code)
                              .split('\0');
            if (!code)
                for (int i = 0; i + 1 < fields.size() && !fields[i].isEmpty(); i += 2) {
                    auto path = QString::fromUtf8(fields[i + 1]);
                    result.changes[path] = fields[i][0];
                    if(fields[i][0]=='A')result.gitAdded.insert(path);
                    paths << path;
                }
            for (auto &p : pathsFromGit(
                     runGit(root, {"ls-files", "--others", "--exclude-standard", "-z", "--", "."}, code)))
                {result.changes[p] = 'A';result.gitAdded.insert(p);}
        }
    } else {
        QList<QString> dirs{root};
        while (!dirs.isEmpty()) {
            QDir dir(dirs.takeLast());
            for (const auto &f :
                 dir.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot, QDir::NoSort)) {
                if (f.isSymLink())
                    continue;
                auto name = f.fileName();
                if (f.isDir()) {
                    static const QSet<QString> skip = {".git",  "node_modules", ".venv", "dist",
                                                       "build", "__pycache__",  ".idea"};
                    if (!skip.contains(name) && !name.endsWith(".app") && !name.startsWith("build-"))
                        dirs << f.absoluteFilePath();
                } else
                    paths << QDir(root).relativeFilePath(f.absoluteFilePath());
            }
        }
    }
    paths.removeDuplicates();
    paths.sort();
    result.paths = paths;
    QHash<QString, Entry> next;
    Db db(database);
    bool writable =
        db.exec("CREATE TABLE IF NOT EXISTS events(id INTEGER PRIMARY KEY,t INTEGER,path TEXT,kind TEXT,b "
                "BLOB,a BLOB,available INTEGER); CREATE INDEX IF NOT EXISTS events_t ON events(t);");
    writable = writable && db.exec("BEGIN IMMEDIATE");
    Statement insert(db, "INSERT INTO events(t,path,kind,b,a,available) VALUES(?,?,?,?,?,?)");
    auto save = [&](const QString &path, const QString &kind, const Entry *old, const Entry *now) {
        if (!initialized || !writable || !insert.s)
            return;
        sqlite3_reset(insert.s);
        sqlite3_bind_int64(insert.s, 1, QDateTime::currentSecsSinceEpoch());
        sqlite3_bind_text(insert.s, 2, path.toUtf8(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(insert.s, 3, kind.toUtf8(), -1, SQLITE_TRANSIENT);
        bool available = (!old || !old->bytes.isNull()) && (!now || !now->bytes.isNull());
        for (auto [index, e] : {std::pair{4, old}, std::pair{5, now}}) {
            if (available && e)
                sqlite3_bind_blob(insert.s, index, e->bytes.constData(), e->bytes.size(), SQLITE_TRANSIENT);
            else
                sqlite3_bind_null(insert.s, index);
        }
        sqlite3_bind_int(insert.s, 6, available);
        if (sqlite3_step(insert.s) != SQLITE_DONE)
            writable = false;
    };
    qint64 cached = 0;
    for (auto &path : paths) {
        QFileInfo info(QDir(root).filePath(path));
        if (!info.isFile() || info.isSymLink())
            continue;
        auto it = previous.constFind(path);
        Entry e{info.size(), info.lastModified().toMSecsSinceEpoch(), {}, {}};
        if (it != previous.cend() && it->size == e.size && it->stamp == e.stamp)
            e = *it;
        else {
            if (e.size <= maxBytes) {
                QFile f(info.filePath());
                if (f.open(QIODevice::ReadOnly)) {
                    auto bytes = f.read(maxBytes + 1);
                    e.digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
                    if (!bytes.contains('\0') && cached + bytes.size() <= memoryBudget)
                        e.bytes = bytes.isEmpty() ? QByteArray("") : bytes;
                }
            }
            if (it == previous.cend())
                save(path, "新增", nullptr, &e);
            else if (it->digest != e.digest || e.digest.isEmpty())
                save(path, "修改", &*it, &e);
        }
        result.revisions[path] =
            e.digest.isEmpty() ? QByteArray::number(e.stamp) + ":" + QByteArray::number(e.size) : e.digest;
        cached += e.bytes.size();
        next.insert(path, e);
    }
    for (auto it = previous.cbegin(); it != previous.cend(); ++it)
        if (!next.contains(it.key()))
            save(it.key(), "删除", &it.value(), nullptr);
    if(!repo){
        if(!initialized)sessionBaseline=result.revisions;
        for(auto it=result.revisions.cbegin();it!=result.revisions.cend();++it){
            if(!sessionBaseline.contains(it.key()))result.changes[it.key()]='A';
            else if(sessionBaseline.value(it.key())!=it.value())result.changes[it.key()]='M';
        }
        for(auto it=sessionBaseline.cbegin();it!=sessionBaseline.cend();++it)
            if(!result.revisions.contains(it.key())){result.changes[it.key()]='D';result.paths<<it.key();}
        result.paths.removeDuplicates();result.paths.sort();
    }else if(result.head.isEmpty()){
        for(auto it=result.revisions.cbegin();it!=result.revisions.cend();++it)result.changes[it.key()]='A';
    }
    if (captureRequested.exchange(false)) {
        bool captured = writable && db.exec("CREATE TABLE IF NOT EXISTS baseline(path TEXT PRIMARY "
                                            "KEY,digest BLOB,body BLOB); DELETE FROM baseline;");
        Statement put(db, "INSERT INTO baseline VALUES(?,?,?)");
        captured = captured && put.s;
        for (auto it = next.cbegin(); captured && it != next.cend(); ++it) {
            sqlite3_reset(put.s);
            sqlite3_bind_text(put.s, 1, it.key().toUtf8(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_blob(put.s, 2, it->digest.constData(), it->digest.size(), SQLITE_TRANSIENT);
            if (it->bytes.isNull())
                sqlite3_bind_null(put.s, 3);
            else
                sqlite3_bind_blob(put.s, 3, it->bytes.constData(), it->bytes.size(), SQLITE_TRANSIENT);
            captured = sqlite3_step(put.s) == SQLITE_DONE;
        }
        if (captured) {
            useSnapshot = true;
            snapshotId = QUuid::createUuid().toString();
        } else {
            writable = false;
            result.error = "快照未完成";
        }
    }
    if (useSnapshot.load()) {
        result.head = "snapshot:" + snapshotId;
        result.changes.clear();
        result.paths = next.keys();
        QSet<QString> known;
        Statement rows(db, "SELECT path,digest FROM baseline");
        if (!rows.s) {
            useSnapshot = false;
            result.error = "请先记录当前磁盘快照";
        }
        while (rows.s && sqlite3_step(rows.s) == SQLITE_ROW) {
            QString path = QString::fromUtf8((const char *)sqlite3_column_text(rows.s, 0));
            known.insert(path);
            auto it = next.constFind(path);
            if (it == next.cend()) {
                result.changes[path] = 'D';
                result.paths << path;
            } else if (it->digest != QByteArray((const char *)sqlite3_column_blob(rows.s, 1),
                                                sqlite3_column_bytes(rows.s, 1)))
                result.changes[path] = 'M';
        }
        for (auto it = next.cbegin(); it != next.cend(); ++it)
            if (!known.contains(it.key()))
                result.changes[it.key()] = 'A';
        result.paths.sort();
    }
    if (writable)
        writable =
            db.exec("DELETE FROM events WHERE t<=CAST(strftime('%s','now') AS INTEGER)-259200; COMMIT");
    if (!writable)
        result.error = "最近修改暂不可写，文件浏览仍可用";
    result.paths.append(result.ignored.values());result.paths.removeDuplicates();result.paths.sort();
    previous = std::move(next);
    initialized = true;
    return result;
}
QList<Record> Workspace::history(const QString &path, qint64 beforeId) const {
    Db db(database);
    Statement st(db, "SELECT id,path,kind,t FROM events WHERE t>? AND (?='' OR path=?) AND id<? ORDER BY id "
                     "DESC LIMIT 200");
    QList<Record> out;
    if (!st.s)
        return out;
    sqlite3_bind_int64(st.s, 1, QDateTime::currentSecsSinceEpoch() - retention);
    for (int i : {2, 3})
        sqlite3_bind_text(st.s, i, path.toUtf8(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st.s, 4, beforeId);
    while (sqlite3_step(st.s) == SQLITE_ROW)
        out.append(
            {sqlite3_column_int64(st.s, 0), QString::fromUtf8((const char *)sqlite3_column_text(st.s, 1)),
             QString::fromUtf8((const char *)sqlite3_column_text(st.s, 2)), sqlite3_column_int64(st.s, 3)});
    return out;
}
HistoryVersion Workspace::record(qint64 id) const {
    Db db(database);
    Statement st(db, "SELECT b,a,available FROM events WHERE id=? AND t>?");
    HistoryVersion v;
    if (!st.s)
        return v;
    sqlite3_bind_int64(st.s, 1, id);
    sqlite3_bind_int64(st.s, 2, QDateTime::currentSecsSinceEpoch() - retention);
    if (sqlite3_step(st.s) == SQLITE_ROW) {
        auto bytes = [&](int i) {
            return QByteArray((const char *)sqlite3_column_blob(st.s, i), sqlite3_column_bytes(st.s, i));
        };
        v = {bytes(0), bytes(1), bool(sqlite3_column_int(st.s, 2))};
    }
    return v;
}
QByteArray Workspace::original(const QString &head, const QString &path, bool &ok) const {
    if (head.startsWith("snapshot:")) {
        Db db(database);
        Statement row(db, "SELECT body FROM baseline WHERE path=?");
        ok = false;
        if (!row.s)
            return {};
        sqlite3_bind_text(row.s, 1, path.toUtf8(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(row.s) != SQLITE_ROW || sqlite3_column_type(row.s, 0) == SQLITE_NULL)
            return {};
        ok = true;
        return QByteArray((const char *)sqlite3_column_blob(row.s, 0), sqlite3_column_bytes(row.s, 0));
    }
    int code;
    auto bytes = runGit(root, {"show", head + ":./" + path}, code);
    ok = code == 0;
    return bytes;
}
QList<Hunk> compareText(const QString &before, const QString &after) {
    QList<Hunk> hunks;
    if (before == after)
        return hunks;
    QTemporaryDir tmp;
    if (!tmp.isValid())
        return hunks;
    for (auto [name, body] : {std::pair{"old", &before}, std::pair{"new", &after}}) {
        QFile f(tmp.filePath(name));
        if (!f.open(QIODevice::WriteOnly))
            return hunks;
        f.write(body->toUtf8());
    }
    int code;
    auto patch = runGit(
        tmp.path(),
        {"diff", "--no-index", "--no-color", "--no-ext-diff", "--text", "-U0", "--", "old", "new"}, code);
    if (code != 1)
        return hunks;
    static const QRegularExpression header(R"(^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@)");
    for (auto &line : QString::fromUtf8(patch).split('\n')) {
        auto m = header.match(line);
        if (m.hasMatch()) {
            int count = m.captured(4).isEmpty() ? 1 : m.captured(4).toInt();
            int oldCount = m.captured(2).isEmpty() ? 1 : m.captured(2).toInt();
            hunks.append({m.captured(3).toInt() - (count ? 1 : 0), count, {},
                          m.captured(1).toInt() - (oldCount ? 1 : 0)});
        } else if (!hunks.isEmpty() && line.startsWith('-'))
            hunks.last().old << line.mid(1);
    }
    return hunks;
}
