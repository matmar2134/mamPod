#pragma once

#include "device/BackupManager.h"

#include <QDialog>

class QTableWidget;
class QPushButton;
class QWidget;

namespace mampod {

// Lists the database backups for one iPod and lets the user restore one.
class BackupsDialog : public QDialog {
    Q_OBJECT
public:
    BackupsDialog(const QString& deviceKey, bool canRestore, QWidget* parent = nullptr);

    void reload();

Q_SIGNALS:
    void backupRequested();
    void restoreRequested(const QString& backupPath, const QString& description);

private:
    QString m_deviceKey;
    bool m_canRestore;
    QTableWidget* m_table;
    QWidget* m_empty;
    QPushButton* m_restore;
    QPushButton* m_open;
    QList<BackupInfo> m_backups;
};

}  // namespace mampod
