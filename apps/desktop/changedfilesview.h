// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "filehierarchy.h"
#include <QtWidgets>
#include <memory>
// Shared lightweight adapter: hierarchical data is built off-thread; Qt indexes are created on demand.
class ChangedFilesView final : public QTreeView {
    Q_OBJECT
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    explicit ChangedFilesView(int columns = 1, QWidget *parent = nullptr);
    ~ChangedFilesView() override;
    void setEntries(QString title, QList<filetree::Entry>, bool checkable = false, QSet<QString> checked = {},
                    QString preferred = {});
    void clear();
    void setHeaderLabel(QString);
    bool loading() const;
    QModelIndex findPath(const QString &) const;
    QString currentPath() const;
    QSet<QString> checkedPaths() const;
    void checkPath(const QString &, bool);
  signals:
    void ready();
    void checksChanged(QSet<QString>);
};
