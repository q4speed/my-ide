#pragma once
#include <QtCore>
#include <memory>

struct Snapshot {
    QStringList paths;
    QHash<QString, QByteArray> revisions;
    QHash<QString, char> changes;
    QSet<QString> ignored, directories;
    bool isIgnored(QString path)const {
        while(!path.isEmpty()){
            if(ignored.contains(path))return true;
            auto slash=path.lastIndexOf('/');
            if(slash<0)break;
            path.truncate(slash);
        }
        return false;
    }
    bool gitRepository=false;
    QString branch,gitHead;
    QSet<QString> staged,gitAdded;
    QString head;
    QString error;
};
struct Record {
    qint64 id;
    QString path, kind;
    qint64 time;
};
struct HistoryVersion {
    QByteArray before, after;
    bool available = false;
};
class Workspace {
  public:
    explicit Workspace(QString directory, QString storageDirectory = {});
    Snapshot scan(); // Invoked serially on a worker.
    QList<Record> history(const QString &path, qint64 beforeId = std::numeric_limits<qint64>::max()) const;
    HistoryVersion record(qint64 id) const;
    QByteArray original(const QString &head, const QString &path, bool &ok) const;
    QString root;
    std::atomic_bool captureRequested{false};
    std::atomic_bool useSnapshot{false};

  private:
    struct Entry {
        qint64 size, stamp;
        QByteArray digest, bytes;
    };
    QHash<QString, Entry> previous;
    bool initialized = false;
    QHash<QString,QByteArray> sessionBaseline;
    QString database, snapshotId;
};
struct Hunk {
    int line, count;
    QStringList old;
    int oldLine = 0;
};
QList<Hunk> compareText(const QString &before, const QString &after);
