#include "app/BackupsDialog.h"

#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace mampod {

BackupsDialog::BackupsDialog(const QString& deviceKey, bool canRestore, QWidget* parent)
    : QDialog(parent), m_deviceKey(deviceKey), m_canRestore(canRestore), m_table(new QTableWidget(this)) {
    setWindowTitle(tr("iPod Database Backups"));
    resize(720, 420);

    auto* intro = new QLabel(tr("mamPod backs up the iPod's database (song list, playlists, play counts and artwork) "
                                "before every change. Music files are not included."),
                             this);
    intro->setWordWrap(true);

    m_table->setColumnCount(4);
    m_table->setHorizontalHeaderLabels({tr("Date"), tr("Reason"), tr("Songs"), tr("Size")});
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto* backupNow = buttons->addButton(tr("Back Up Now"), QDialogButtonBox::ActionRole);
    m_restore = buttons->addButton(tr("Restore…"), QDialogButtonBox::ActionRole);
    m_open = buttons->addButton(tr("Show Folder"), QDialogButtonBox::ActionRole);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    backupNow->setEnabled(canRestore);

    connect(backupNow, &QPushButton::clicked, this, &BackupsDialog::backupRequested);
    connect(m_open, &QPushButton::clicked, this, [this] {
        const int row = m_table->currentRow();
        const QString path = row >= 0 ? m_backups[row].path : BackupManager::rootDirectory();
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    });
    connect(m_restore, &QPushButton::clicked, this, [this] {
        const int row = m_table->currentRow();
        if (row < 0) return;
        const BackupInfo& b = m_backups[row];
        const QString when = QLocale().toString(b.created, QLocale::LongFormat);
        const auto answer = QMessageBox::warning(
            this, tr("Restore Backup"),
            tr("Replace the iPod's database with the backup from %1?\n\n"
               "Songs added since then will no longer be listed (their files stay on the iPod), and songs deleted "
               "since then will be listed but cannot play. The current database is backed up first.")
                .arg(when),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer == QMessageBox::Yes) Q_EMIT restoreRequested(b.path, when);
    });
    connect(m_table, &QTableWidget::itemSelectionChanged, this, [this] {
        m_restore->setEnabled(m_canRestore && m_table->currentRow() >= 0);
    });

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addWidget(m_table);
    layout->addWidget(buttons);
    reload();
}

void BackupsDialog::reload() {
    const QLocale locale;
    m_backups = BackupManager::list(m_deviceKey);
    m_table->setRowCount(static_cast<int>(m_backups.size()));
    for (int i = 0; i < m_backups.size(); ++i) {
        const BackupInfo& b = m_backups[i];
        m_table->setItem(i, 0, new QTableWidgetItem(locale.toString(b.created, QLocale::ShortFormat)));
        m_table->setItem(i, 1, new QTableWidgetItem(b.label));
        auto* songs = new QTableWidgetItem(locale.toString(b.trackCount));
        songs->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_table->setItem(i, 2, songs);
        auto* size = new QTableWidgetItem(locale.formattedDataSize(b.bytes, 1));
        size->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_table->setItem(i, 3, size);
    }
    m_table->resizeColumnToContents(0);
    m_restore->setEnabled(false);
}

}  // namespace mampod
