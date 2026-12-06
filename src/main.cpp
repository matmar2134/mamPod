#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "device/ChangeSet.h"
#include "library/SyncPlan.h"
#include "device/DeviceSession.h"
#include "library/LibrarySession.h"
#include "library/Track.h"

#include <QApplication>
#include <QDir>
#include <QIcon>
#include <QImage>
#include <QLockFile>
#include <QMessageBox>
#include <QStandardPaths>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("mamPod"));
    QApplication::setApplicationVersion(QStringLiteral(MAMPOD_VERSION));
    QApplication::setOrganizationName(QStringLiteral("mamPod"));
    QApplication::setStyle(QStringLiteral("fusion"));
    QIcon icon;
    for (int size : {16, 32, 48, 64, 128, 256})
        icon.addFile(QStringLiteral(":/icons/mamPod-%1.png").arg(size), QSize(size, size));
    QApplication::setWindowIcon(icon);

    // Two copies saving to the same iPod could corrupt its database.
    QLockFile lock(QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                       .filePath(QStringLiteral("mamPod.lock")));
    if (!lock.tryLock(100)) {
        QMessageBox::information(nullptr, QStringLiteral("mamPod"),
                                 QStringLiteral("mamPod is already running."));
        return 0;
    }

    // Types passed between the UI and the device thread.
    qRegisterMetaType<mampod::SnapshotPtr>();
    qRegisterMetaType<mampod::ChangeSet>();
    qRegisterMetaType<mampod::ChangeResult>();
    qRegisterMetaType<mampod::RebuildPlan>();
    qRegisterMetaType<mampod::LibraryScanResult>();
    qRegisterMetaType<mampod::LibraryImportResult>();
    qRegisterMetaType<mampod::SyncSettings>();
    qRegisterMetaType<mampod::SyncPlan>();
    qRegisterMetaType<mampod::SyncJob>();
    qRegisterMetaType<QList<mampod::SyncLink>>();
    qRegisterMetaType<QList<mampod::SyncPlaylistLink>>();

    mampod::Preferences::load().applyTheme();

    mampod::MainWindow window;
    window.show();

    // Optional: mamPod.exe <folder> opens an iPod or a copied iPod_Control folder.
    const QStringList args = QApplication::arguments();
    if (args.size() > 1) window.openPath(args.at(1));
    return QApplication::exec();
}
